<?php
// Cross-connection sync API: schema comparison & safe apply of recorded operations.
// Endpoint: api/db-sync.php
// Actions:
//  - compare_schema   (POST) : compare source/target table structures
//  - apply_operations (POST) : safely replay recorded CRUD operations on target DB
//  - get_target       (GET)  : get configured target profile (safe — no passwords)
//  - save_target      (POST) : persist target profile
//  - list_profiles    (GET)  : list available DB profiles (safe — no passwords)
//  - sync_map        (GET)  : table map (push/pull directions per table)
//  - pull_preview    (POST) : reverse sync dry-run (target → current DB)
//  - pull_from_target(POST) : reverse sync — overwrite current DB from target (no accounts)

declare(strict_types=1);

require_once __DIR__ . '/db-core.php';
// Сравнение значений «было → станет» (NULL = '' = 0) — то же, что в db-crud.php.
require_once __DIR__ . '/db-resources.php';

bootstrap_editor_api(true);

// ── Target profiles storage ─────────────────────────────────────────────────

// Профили синхронизации хранятся в SQLite вместе с остальными настройками
// (ключ sync_config). Пароли в ответах API не возвращаются.

function load_sync_cfg(): array
{
    try {
        $cfg = store_settings_load()['sync_config'] ?? null;
        if (is_array($cfg)) {
            return $cfg + ['target_profile_id' => '', 'profiles' => []];
        }
    } catch (Throwable $e) {
        editor_log_error($e);
    }
    return ['target_profile_id' => '', 'profiles' => []];
}

function save_sync_cfg(array $cfg): bool
{
    // Validate config structure
    if (!isset($cfg['profiles']) || !is_array($cfg['profiles'])) {
        $cfg['profiles'] = [];
    }
    if (!isset($cfg['target_profile_id'])) {
        $cfg['target_profile_id'] = '';
    }

    // Sanitize profile data
    foreach ($cfg['profiles'] as &$profile) {
        if (!is_array($profile)) continue;
        $profile['id'] = trim((string)($profile['id'] ?? ''));
        $profile['name'] = trim((string)($profile['name'] ?? ''));
        $profile['host'] = trim((string)($profile['host'] ?? ''));
        $profile['port'] = max(1, min(65535, (int)($profile['port'] ?? 3306)));
        $profile['database'] = trim((string)($profile['database'] ?? ''));
        $profile['user'] = trim((string)($profile['user'] ?? ''));
        // password is kept as-is (already validated on save)
    }
    unset($profile);

    try {
        store_settings_set('sync_config', $cfg);
        return true;
    } catch (Throwable $e) {
        editor_log_error($e);
        return false;
    }
}

// ── Connect to an arbitrary profile ─────────────────────────────────────────

function db_connect_profile(array $profile): mysqli
{
    $host = (string)($profile['host']     ?? '127.0.0.1');
    $port = (int)($profile['port']        ?? 3306);
    $user = (string)($profile['user']     ?? 'root');
    $pass = (string)($profile['password'] ?? '');
    $db   = (string)($profile['database'] ?? '');

    mysqli_report(MYSQLI_REPORT_OFF);
    $mysqli = @new mysqli($host, $user, $pass, '', $port);
    if ($mysqli->connect_errno) {
        throw new RuntimeException('Target DB connection failed: ' . $mysqli->connect_error);
    }
    $mysqli->set_charset('utf8mb4');
    if ($db !== '' && !$mysqli->select_db($db)) {
        $err = $mysqli->error;
        $mysqli->close();
        throw new RuntimeException('Ошибка выборки из целевой базы: ' . $err);
    }
    return $mysqli;
}

// ── Schema comparison ───────────────────────────────────────────────────────

/**
 * Fetch table schema as normalized column definitions.
 * Returns [table_name => [column_name => ['type'=>..., 'nullable'=>..., 'default'=>..., 'key'=>...], ...]]
 */
function fetch_schema(mysqli $mysqli): array
{
    $schema = [];

    // Fast path: 2 batched metadata queries instead of 2N SHOW queries per table.
    $colSql = "SELECT t.TABLE_NAME AS tbl, c.COLUMN_NAME AS col, c.COLUMN_TYPE AS col_type,
                      c.IS_NULLABLE AS nullable, c.COLUMN_DEFAULT AS col_default,
                      c.COLUMN_KEY AS col_key, c.EXTRA AS extra
               FROM information_schema.TABLES t
               LEFT JOIN information_schema.COLUMNS c
                 ON c.TABLE_SCHEMA = t.TABLE_SCHEMA AND c.TABLE_NAME = t.TABLE_NAME
               WHERE t.TABLE_SCHEMA = DATABASE() AND t.TABLE_TYPE = 'BASE TABLE'
               ORDER BY t.TABLE_NAME ASC, c.ORDINAL_POSITION ASC";
    $colsRes = @$mysqli->query($colSql);
    if ($colsRes) {
        while ($row = $colsRes->fetch_assoc()) {
            $table = (string)($row['tbl'] ?? '');
            if ($table === '') {
                continue;
            }
            if (!isset($schema[$table])) {
                $schema[$table] = ['columns' => [], 'pk' => []];
            }
            $colName = $row['col'] ?? null;
            if ($colName !== null && $colName !== '') {
                $schema[$table]['columns'][(string)$colName] = [
                    'type'     => normalize_type((string)($row['col_type'] ?? '')),
                    'nullable' => (($row['nullable'] ?? '') === 'YES'),
                    'default'  => $row['col_default'],
                    'key'      => (string)($row['col_key'] ?? ''),
                    'extra'    => (string)($row['extra'] ?? ''),
                ];
            }
        }
        $colsRes->free();

        if ($schema !== []) {
            $pkSql = "SELECT TABLE_NAME AS tbl, COLUMN_NAME AS col
                      FROM information_schema.STATISTICS
                      WHERE TABLE_SCHEMA = DATABASE() AND INDEX_NAME = 'PRIMARY'
                      ORDER BY TABLE_NAME ASC, SEQ_IN_INDEX ASC";
            $pkRes = @$mysqli->query($pkSql);
            if ($pkRes) {
                while ($idx = $pkRes->fetch_assoc()) {
                    $t = (string)($idx['tbl'] ?? '');
                    $c = (string)($idx['col'] ?? '');
                    if ($t !== '' && $c !== '' && isset($schema[$t])) {
                        $schema[$t]['pk'][] = $c;
                    }
                }
                $pkRes->free();
                return $schema;
            }
            $schema = [];
        }
    }

    $tablesRes = $mysqli->query("SHOW FULL TABLES WHERE Table_type = 'BASE TABLE'");
    if (!$tablesRes) {
        return $schema;
    }

    $tables = [];
    while ($row = $tablesRes->fetch_array(MYSQLI_NUM)) {
        $tables[] = $row[0];
    }
    $tablesRes->free();

    foreach ($tables as $table) {
        $escaped = $mysqli->real_escape_string($table);
        $colsRes = $mysqli->query("SHOW COLUMNS FROM `{$escaped}`");
        if (!$colsRes) {
            continue;
        }

        $cols = [];
        while ($col = $colsRes->fetch_assoc()) {
            $cols[$col['Field']] = [
                'type'     => normalize_type((string)$col['Type']),
                'nullable' => ($col['Null'] === 'YES'),
                'default'  => $col['Default'],
                'key'      => (string)($col['Key'] ?? ''),
                'extra'    => (string)($col['Extra'] ?? ''),
            ];
        }
        $colsRes->free();

        // Fetch primary key columns
        $pkRes = $mysqli->query("SHOW INDEX FROM `{$escaped}` WHERE Key_name = 'PRIMARY'");
        $pkCols = [];
        if ($pkRes) {
            while ($idx = $pkRes->fetch_assoc()) {
                $pkCols[] = $idx['Column_name'];
            }
            $pkRes->free();
        }

        $schema[$table] = [
            'columns' => $cols,
            'pk'      => $pkCols,
        ];
    }

    return $schema;
}

/**
 * Normalize MySQL type to a comparable canonical form.
 * e.g. "int(11) unsigned" → "int unsigned"
 */
function normalize_type(string $raw): string
{
    $t = strtolower(trim($raw));
    // Remove display widths: int(11) → int, varchar(255) stays
    $t = preg_replace('/(tinyint|smallint|mediumint|int|bigint)\(\d+\)/', '$1', $t);
    // Collapse whitespace
    $t = preg_replace('/\s+/', ' ', $t);
    return $t;
}

/**
 * Compare source and target schemas for the given set of whitelisted tables.
 * Returns ['compatible' => bool, 'issues' => [...], 'tables_ok' => [...], 'tables_missing' => [...], 'tables_mismatch' => [...]]
 */
function compare_schemas(array $sourceSchema, array $targetSchema, array $whitelistedTables): array
{
    $issues = [];
    $tablesOk = [];
    $tablesMissing = [];
    $tablesMismatch = [];

    foreach ($whitelistedTables as $tableName) {
        if (!isset($sourceSchema[$tableName])) {
            // Source doesn't have this table — skip silently (it's not in source, nothing to sync)
            continue;
        }

        if (!isset($targetSchema[$tableName])) {
            $tablesMissing[] = $tableName;
            $issues[] = [
                'table'   => $tableName,
                'level'   => 'critical',
                'message' => "Таблица '{$tableName}' отсутствует в целевой БД.",
            ];
            continue;
        }

        $srcCols = $sourceSchema[$tableName]['columns'] ?? [];
        $tgtCols = $targetSchema[$tableName]['columns'] ?? [];
        $tableOk = true;

        // Check that all source columns exist in target with compatible types
        foreach ($srcCols as $colName => $srcDef) {
            if (!isset($tgtCols[$colName])) {
                $tableOk = false;
                $issues[] = [
                    'table'   => $tableName,
                    'column'  => $colName,
                    'level'   => 'critical',
                    'message' => "Колонка '{$colName}' отсутствует в таблице '{$tableName}' целевой БД.",
                ];
                continue;
            }

            $tgtDef = $tgtCols[$colName];

            // Compare normalized types
            if ($srcDef['type'] !== $tgtDef['type']) {
                // Check if they're at least in the same family
                $srcBase = preg_replace('/\s.*/', '', $srcDef['type']);
                $tgtBase = preg_replace('/\s.*/', '', $tgtDef['type']);

                if ($srcBase !== $tgtBase) {
                    $tableOk = false;
                    $issues[] = [
                        'table'   => $tableName,
                        'column'  => $colName,
                        'level'   => 'critical',
                        'message' => "Несовместимый тип колонки '{$colName}' в '{$tableName}': "
                            . "источник='{$srcDef['type']}', цель='{$tgtDef['type']}'.",
                    ];
                } else {
                    // Same base type, different size — warning
                    $issues[] = [
                        'table'   => $tableName,
                        'column'  => $colName,
                        'level'   => 'warning',
                        'message' => "Размер типа колонки '{$colName}' в '{$tableName}' отличается: "
                            . "источник='{$srcDef['type']}', цель='{$tgtDef['type']}'.",
                    ];
                }
            }

            // Check nullable compatibility
            if (!$srcDef['nullable'] && $tgtDef['nullable']) {
                // Source is NOT NULL but target allows NULL — OK, no data loss
            } elseif ($srcDef['nullable'] && !$tgtDef['nullable']) {
                // Source allows NULL but target doesn't — potential issue
                $issues[] = [
                    'table'   => $tableName,
                    'column'  => $colName,
                    'level'   => 'warning',
                    'message' => "Колонка '{$colName}' в '{$tableName}': источник допускает NULL, цель — нет.",
                ];
            }
        }

        // Check PK compatibility
        $srcPk = $sourceSchema[$tableName]['pk'] ?? [];
        $tgtPk = $targetSchema[$tableName]['pk'] ?? [];
        if ($srcPk !== $tgtPk) {
            $issues[] = [
                'table'   => $tableName,
                'level'   => 'warning',
                'message' => "Первичный ключ таблицы '{$tableName}' отличается: "
                    . "источник=[" . implode(',', $srcPk) . "], цель=[" . implode(',', $tgtPk) . "].",
            ];
        }

        if ($tableOk) {
            $tablesOk[] = $tableName;
        } else {
            $tablesMismatch[] = $tableName;
        }
    }

    $criticalIssues = array_filter($issues, fn($i) => $i['level'] === 'critical');
    $compatible = count($criticalIssues) === 0;

    return [
        'compatible'     => $compatible,
        'issues'         => array_values($issues),
        'tables_ok'      => $tablesOk,
        'tables_missing' => $tablesMissing,
        'tables_mismatch' => $tablesMismatch,
    ];
}

// ── Operation validation & application ──────────────────────────────────────

// Derived from editor_resources() (db-resources.php) so schemas/columns stay in sync.
function get_resource_whitelist(): array
{
    static $editorMap = [
        'vouchers'          => 'vouchers-editor.html',
        'bots_mobs'         => 'mobs-editor.html',
        'bots_info'         => 'bots-info-editor.html',
        'bots_npc'          => 'bots-npc-editor.html',
        'crafts'            => 'crafts-editor.html',
        'warehouses'        => 'warehouse-editor.html',
        'worlds'            => 'worlds-editor.html',
        'nodes_collecting'  => 'nodes-collecting-editor.html',
        'aethers'           => 'aethers-editor.html',
        'items'             => 'items-editor.html',
        'dungeons'          => 'dungeons-editor.html',
        'quests'            => 'quests-editor.html',
        'quest_boards'      => 'quest-boards-editor.html',
        'quest_board_links' => 'quest-boards-editor.html',
        'quest_bots'        => 'quests-editor.html',
    ];
    $out = [];
    foreach (editor_resources() as $key => $res) {
        $out[$key] = [
            'table'   => $res['table'],
            'pk'      => $res['pk'],
            'columns' => $res['columns'],
            'json'    => $res['json'] ?? [],
            'editor'  => $editorMap[$key] ?? '',
        ];
    }
    return $out;
}

function validate_operation(array $op, array $whitelist): ?string
{
    $action   = (string)($op['action'] ?? '');
    $resource = (string)($op['resource'] ?? '');

    if (!in_array($action, ['create', 'update', 'delete'], true)) {
        return "Недопустимая операция: '{$action}'";
    }

    if (!isset($whitelist[$resource])) {
        return "Недопустимый ресурс: '{$resource}'";
    }

    $R = $whitelist[$resource];

    if ($action === 'update' || $action === 'delete') {
        $idRaw = $op['id'] ?? null;
        $validId = $idRaw !== null
            && (is_int($idRaw) || (is_string($idRaw) && preg_match('/^\d+$/D', $idRaw) === 1))
            && crud_record_id((string)$idRaw, $resource) !== null;
        if (!$validId) {
            return "Недопустимый ID для операции '{$action}': " . var_export($idRaw, true);
        }
    }

    if ($action === 'create' || $action === 'update') {
        $data = $op['data'] ?? null;
        if (!is_array($data) || empty($data)) {
            return "Пустые данные для операции '{$action}'";
        }
        // Check that all data keys are in the whitelist
        $allowedCols = $R['columns'];
        foreach (array_keys($data) as $col) {
            if (!in_array($col, $allowedCols, true)) {
                return "Недопустимая колонка '{$col}' для ресурса '{$resource}'";
            }
        }
    }

    return null; // valid
}

function encode_json_cols_sync(array $data, array $jsonCols): array
{
    return encode_json_cols($data, $jsonCols);
}

/** Текущая строка цели сравнения (только чтение, prepared statement). */
function sync_fetch_row(mysqli $mysqli, array $R, int $id): ?array
{
    $colSql = '`' . $R['pk'] . '`, ' . implode(', ', array_map(fn($c) => '`' . $c . '`', $R['columns']));
    $stmt = $mysqli->prepare("SELECT {$colSql} FROM `{$R['table']}` WHERE `{$R['pk']}` = ? LIMIT 1");
    if ($stmt === false) return null;
    $stmt->bind_param('i', $id);
    $stmt->execute();
    $res = $stmt->get_result();
    $row = $res ? $res->fetch_assoc() : null;
    $stmt->close();
    return $row ?: null;
}

function bind_type_for_value_sync(mixed $value): string
{
    return bind_type_for_value($value);
}

function normalize_bind_value_sync(mixed $value, string $type): mixed
{
    return normalize_bind_value($value, $type);
}

function apply_operations(mysqli $mysqli, array $operations, array $whitelist): array
{
    $results = [];
    $successCount = 0;
    $failCount = 0;

    // Use transaction for atomicity
    $mysqli->begin_transaction(MYSQLI_TRANS_START_READ_WRITE);

    try {
        foreach ($operations as $idx => $op) {
            $action   = (string)($op['action'] ?? '');
            $resource = (string)($op['resource'] ?? '');
            $R = $whitelist[$resource];
            $table = $R['table'];
            $pk = $R['pk'];
            $cols = $R['columns'];
            $jsonCols = $R['json'] ?? [];

            try {
                if ($action === 'create') {
                    $data = $op['data'] ?? [];
                    // Sanitize: only whitelisted columns
                    $data = array_intersect_key($data, array_flip($cols));
                    $data = encode_json_cols_sync($data, $jsonCols);

                    if (empty($data)) {
                        throw new RuntimeException("Пустые данные для создания");
                    }

                    if ($table === 'tw_nodes_collecting') validate_collecting_node($data);
                    if ($table === 'tw_quests_board_list') validate_quest_board_link($mysqli, $data);
                    $keys = array_keys($data);
                    $placeholders = implode(',', array_fill(0, count($keys), '?'));
                    $colSql = implode(',', array_map(fn($c) => '`' . $c . '`', $keys));
                    $sql = "INSERT INTO `{$table}` ({$colSql}) VALUES ({$placeholders})";
                    $stmt = $mysqli->prepare($sql);
                    if (!$stmt) throw new RuntimeException("Ошибка подготовки запроса к базе: " . $mysqli->error);

                    $types = '';
                    $vals = [];
                    foreach ($keys as $k) {
                        $v = $data[$k];
                        $t = bind_type_for_value_sync($v);
                        $types .= $t;
                        $vals[] = normalize_bind_value_sync($v, $t);
                    }
                    $stmt->bind_param($types, ...$vals);
                    if (!$stmt->execute()) {
                        throw new RuntimeException("Не удалось добавить запись: " . $stmt->error);
                    }
                    $newId = (int)$mysqli->insert_id;
                    $stmt->close();

                    $results[] = [
                        'index'    => $idx,
                        'action'   => $action,
                        'resource' => $resource,
                        'ok'       => true,
                        'new_id'   => $newId,
                    ];
                    $successCount++;

                } elseif ($action === 'update') {
                    $id = (int)$op['id'];
                    $data = $op['data'] ?? [];
                    $data = array_intersect_key($data, array_flip($cols));
                    $data = encode_json_cols_sync($data, $jsonCols);

                    if (empty($data)) {
                        throw new RuntimeException("Пустые данные для обновления");
                    }

                    // Форма записывает в историю весь набор полей, где NULL уже
                    // заменён на '' или 0. Пишем только реально отличающиеся
                    // колонки, иначе NULL в целевой базе станет пустой строкой.
                    $current = sync_fetch_row($mysqli, $R, $id);
                    if ($table === 'tw_nodes_collecting') validate_collecting_node(array_replace($current ?? [], $data));
                    if ($table === 'tw_quests_board_list') validate_quest_board_link($mysqli, array_replace($current ?? [], $data), $id);
                    if ($current) {
                        $currentValues = decode_json_cols($current, $jsonCols);
                        $data = array_filter(
                            $data,
                            fn($val, $col) => !editor_values_equal($currentValues[$col] ?? null, $val, in_array($col, $jsonCols, true)),
                            ARRAY_FILTER_USE_BOTH
                        );
                        if (empty($data)) {
                            $results[] = ['index' => $idx, 'action' => $action, 'resource' => $resource, 'ok' => true, 'unchanged' => true];
                            $successCount++;
                            continue;
                        }
                    }

                    $keys = array_keys($data);
                    $setSql = implode(', ', array_map(fn($c) => '`' . $c . '` = ?', $keys));
                    $sql = "UPDATE `{$table}` SET {$setSql} WHERE `{$pk}` = ? LIMIT 1";
                    $stmt = $mysqli->prepare($sql);
                    if (!$stmt) throw new RuntimeException("Ошибка подготовки запроса к базе: " . $mysqli->error);

                    $types = '';
                    $vals = [];
                    foreach ($keys as $k) {
                        $v = $data[$k];
                        $t = bind_type_for_value_sync($v);
                        $types .= $t;
                        $vals[] = normalize_bind_value_sync($v, $t);
                    }
                    $types .= 'i';
                    $vals[] = $id;

                    $stmt->bind_param($types, ...$vals);
                    if (!$stmt->execute()) {
                        throw new RuntimeException("Не удалось сохранить изменения: " . $stmt->error);
                    }
                    $affected = $stmt->affected_rows;
                    $stmt->close();

                    $results[] = [
                        'index'    => $idx,
                        'action'   => $action,
                        'resource' => $resource,
                        'id'       => $id,
                        'ok'       => true,
                        'affected' => $affected,
                    ];
                    $successCount++;

                } elseif ($action === 'delete') {
                    $id = (int)$op['id'];
                    $sql = "DELETE FROM `{$table}` WHERE `{$pk}` = ? LIMIT 1";
                    $stmt = $mysqli->prepare($sql);
                    if (!$stmt) throw new RuntimeException("Ошибка подготовки запроса к базе: " . $mysqli->error);
                    $stmt->bind_param('i', $id);
                    if (!$stmt->execute()) {
                        throw new RuntimeException("Не удалось удалить запись: " . $stmt->error);
                    }
                    $affected = $stmt->affected_rows;
                    $stmt->close();

                    $results[] = [
                        'index'    => $idx,
                        'action'   => $action,
                        'resource' => $resource,
                        'id'       => $id,
                        'ok'       => true,
                        'affected' => $affected,
                    ];
                    $successCount++;
                }

            } catch (Throwable $e) {
                $results[] = [
                    'index'    => $idx,
                    'action'   => $action,
                    'resource' => $resource,
                    'id'       => $op['id'] ?? null,
                    'ok'       => false,
                    'error'    => editor_safe_message($e),
                ];
                $failCount++;
            }
        }

        if ($failCount > 0) {
            // Rollback on any failure
            $mysqli->rollback();
            return [
                'ok'        => false,
                'error'     => "Применение прервано: {$failCount} из " . count($operations) . " операций завершились ошибкой. Все изменения откачены.",
                'results'   => $results,
                'success'   => $successCount,
                'failed'    => $failCount,
                'committed' => false,
            ];
        }

        $mysqli->commit();
        return [
            'ok'        => true,
            'results'   => $results,
            'success'   => $successCount,
            'failed'    => 0,
            'committed' => true,
        ];

    } catch (Throwable $e) {
        $mysqli->rollback();
        return [
            'ok'        => false,
            'error'     => 'Критическая ошибка: ' . editor_safe_message($e),
            'results'   => $results,
            'success'   => $successCount,
            'failed'    => $failCount,
            'committed' => false,
        ];
    }
}

// ── Action handlers ─────────────────────────────────────────────────────────

function handle_list_profiles(): never
{
    $syncCfg = load_sync_cfg();

    // Also load main profiles from the settings (stored client-side, but we
    // store target profile data server-side for security).
    $profiles = [];
    foreach (($syncCfg['profiles'] ?? []) as $p) {
        $profiles[] = [
            'id'       => $p['id'] ?? '',
            'name'     => $p['name'] ?? '',
            'host'     => $p['host'] ?? '',
            'port'     => (int)($p['port'] ?? 3306),
            'database' => $p['database'] ?? '',
            'user'     => $p['user'] ?? '',
            // NO password
        ];
    }

    respond([
        'ok'                  => true,
        'profiles'            => $profiles,
        'target_profile_id'   => (string)($syncCfg['target_profile_id'] ?? ''),
    ]);
}

function handle_save_target(): never
{
    $body = read_json_body();

    $profileId   = trim((string)($body['profile_id'] ?? ''));
    $profileName = trim((string)($body['profile_name'] ?? ''));
    $host        = trim((string)($body['host'] ?? ''));
    $port        = max(1, min(65535, (int)($body['port'] ?? 3306)));
    $database    = trim((string)($body['database'] ?? ''));
    $user        = trim((string)($body['user'] ?? ''));
    $password    = (string)($body['password'] ?? '');
    $isRemove    = (bool)($body['remove'] ?? false);

    $syncCfg = load_sync_cfg();

    if ($isRemove) {
        // Remove profile
        $syncCfg['profiles'] = array_values(array_filter(
            ($syncCfg['profiles'] ?? []),
            fn($p) => ($p['id'] ?? '') !== $profileId
        ));
        if (($syncCfg['target_profile_id'] ?? '') === $profileId) {
            $syncCfg['target_profile_id'] = '';
        }
        save_sync_cfg($syncCfg);
        respond(['ok' => true]);
    }

    if ($profileId === '' || $host === '' || $database === '' || $user === '') {
        respond(['ok' => false, 'error' => 'Заполните обязательные поля: host, database, user'], 400);
    }

    // Check if profile already exists
    $profiles = $syncCfg['profiles'] ?? [];
    $existingProfile = null;
    foreach ($profiles as $p) {
        if (($p['id'] ?? '') === $profileId) {
            $existingProfile = $p;
            break;
        }
    }

    // If password not provided and profile exists, use stored password for testing
    if ($password === '' && $existingProfile !== null) {
        $password = (string)($existingProfile['password'] ?? '');
    }

    // Test connection before saving
    $testProfile = [
        'host'     => $host,
        'port'     => $port,
        'user'     => $user,
        'password' => $password,
        'database' => $database,
    ];

    try {
        $testConn = db_connect_profile($testProfile);
        $serverInfo = $testConn->server_info;
        $testConn->close();
    } catch (Throwable $e) {
        respond(['ok' => false, 'error' => 'Не удалось подключиться: ' . editor_safe_message($e)], 400);
    }

    // Update or create profile
    $found = false;
    foreach ($profiles as &$p) {
        if (($p['id'] ?? '') === $profileId) {
            $p['name']     = $profileName ?: $p['name'];
            $p['host']     = $host;
            $p['port']     = $port;
            $p['database'] = $database;
            $p['user']     = $user;
            if ($password !== '') {
                $p['password'] = $password;
            }
            $found = true;
            break;
        }
    }
    unset($p);

    if (!$found) {
        $profiles[] = [
            'id'       => $profileId,
            'name'     => $profileName ?: 'Target',
            'host'     => $host,
            'port'     => $port,
            'database' => $database,
            'user'     => $user,
            'password' => $password,
        ];
    }

    $syncCfg['profiles'] = $profiles;

    // Set as active target if requested
    if (!empty($body['set_as_target'])) {
        $syncCfg['target_profile_id'] = $profileId;
    }

    save_sync_cfg($syncCfg);

    respond([
        'ok'     => true,
        'server' => $serverInfo ?? '',
    ]);
}

function handle_get_target(): never
{
    $syncCfg = load_sync_cfg();
    $targetId = (string)($syncCfg['target_profile_id'] ?? '');

    if ($targetId === '') {
        respond(['ok' => true, 'target' => null]);
    }

    $profiles = $syncCfg['profiles'] ?? [];
    foreach ($profiles as $p) {
        if (($p['id'] ?? '') === $targetId) {
            respond(['ok' => true, 'target' => [
                'id'       => $p['id'],
                'name'     => $p['name'] ?? '',
                'host'     => $p['host'] ?? '',
                'port'     => (int)($p['port'] ?? 3306),
                'database' => $p['database'] ?? '',
            ]]);
        }
    }

    respond(['ok' => true, 'target' => null]);
}

function handle_set_as_target(): never
{
    $body = read_json_body();
    $profileId = trim((string)($body['profile_id'] ?? ''));

    if ($profileId === '') {
        respond(['ok' => false, 'error' => 'Profile ID is required'], 400);
    }

    $syncCfg = load_sync_cfg();

    // Verify profile exists
    $found = false;
    foreach (($syncCfg['profiles'] ?? []) as $p) {
        if (($p['id'] ?? '') === $profileId) {
            $found = true;
            break;
        }
    }

    if (!$found) {
        respond(['ok' => false, 'error' => 'Профиль не найден'], 404);
    }

    $syncCfg['target_profile_id'] = $profileId;
    save_sync_cfg($syncCfg);

    respond(['ok' => true]);
}

function handle_compare_schema(): never
{
    $body = read_json_body();

    // Get target profile - use provided ID or fall back to configured target
    $syncCfg = load_sync_cfg();
    $targetId = trim((string)($body['target_profile_id'] ?? ''));
    
    // If empty string provided, use configured target
    if ($targetId === '') {
        $targetId = (string)($syncCfg['target_profile_id'] ?? '');
    }

    if ($targetId === '') {
        respond(['ok' => false, 'error' => 'Целевое подключение не настроено.'], 400);
    }

    $targetProfile = null;
    foreach (($syncCfg['profiles'] ?? []) as $p) {
        if (($p['id'] ?? '') === $targetId) {
            $targetProfile = $p;
            break;
        }
    }

    if (!$targetProfile) {
        respond(['ok' => false, 'error' => 'Целевой профиль не найден.'], 404);
    }

    // Get whitelisted tables
    $whitelist = get_resource_whitelist();
    $tableNames = array_unique(array_map(fn($r) => $r['table'], $whitelist));

    // Fetch source schema
    try {
        $sourceConn = db_connect();
        $sourceSchema = fetch_schema($sourceConn);
        $sourceConn->close();
    } catch (Throwable $e) {
        respond(['ok' => false, 'error' => 'Ошибка подключения к исходной БД: ' . editor_safe_message($e)], 500);
    }

    // Fetch target schema
    try {
        $targetConn = db_connect_profile($targetProfile);
        $targetSchema = fetch_schema($targetConn);
        $targetConn->close();
    } catch (Throwable $e) {
        respond(['ok' => false, 'error' => 'Ошибка подключения к целевой БД: ' . editor_safe_message($e)], 500);
    }

    $comparison = compare_schemas($sourceSchema, $targetSchema, $tableNames);

    respond([
        'ok'         => true,
        'comparison' => $comparison,
        'target'     => [
            'name'     => $targetProfile['name'] ?? '',
            'database' => $targetProfile['database'] ?? '',
        ],
    ]);
}

function handle_apply_operations(): never
{
    $body = read_json_body();

    // Get target profile - use provided ID or fall back to configured target
    $syncCfg = load_sync_cfg();
    $targetId = trim((string)($body['target_profile_id'] ?? ''));
    
    // If empty string provided, use configured target
    if ($targetId === '') {
        $targetId = (string)($syncCfg['target_profile_id'] ?? '');
    }

    if ($targetId === '') {
        respond(['ok' => false, 'error' => 'Целевое подключение не настроено.'], 400);
    }

    $targetProfile = null;
    foreach (($syncCfg['profiles'] ?? []) as $p) {
        if (($p['id'] ?? '') === $targetId) {
            $targetProfile = $p;
            break;
        }
    }

    if (!$targetProfile) {
        respond(['ok' => false, 'error' => 'Целевой профиль не найден.'], 404);
    }

    $operations = $body['operations'] ?? [];
    if (!is_array($operations) || empty($operations)) {
        respond(['ok' => false, 'error' => 'Нет операций для применения.'], 400);
    }

    // Safety limit
    if (count($operations) > 1000) {
        respond(['ok' => false, 'error' => 'Слишком много операций (максимум 1000 за раз).'], 400);
    }

    // Confirmation required
    $confirmPhrase = trim((string)($body['confirm_phrase'] ?? ''));
    if (mb_strtoupper($confirmPhrase) !== 'ПРИМЕНИТЬ' && mb_strtoupper($confirmPhrase) !== 'APPLY') {
        respond(['ok' => false, 'error' => 'Требуется подтверждение: введите "Применить".'], 400);
    }

    $whitelist = get_resource_whitelist();

    // Validate ALL operations first (before any execution)
    $validationErrors = [];
    foreach ($operations as $idx => $op) {
        $err = validate_operation($op, $whitelist);
        if ($err !== null) {
            $validationErrors[] = ['index' => $idx, 'error' => $err];
        }
    }

    if (!empty($validationErrors)) {
        respond([
            'ok'    => false,
            'error' => 'Обнаружены недопустимые операции. Применение отменено.',
            'validation_errors' => $validationErrors,
        ], 400);
    }

    // Pre-check: compare schemas for involved tables
    $involvedTables = [];
    foreach ($operations as $op) {
        $resource = (string)($op['resource'] ?? '');
        if (isset($whitelist[$resource])) {
            $involvedTables[] = $whitelist[$resource]['table'];
        }
    }
    $involvedTables = array_unique($involvedTables);

    try {
        $sourceConn = db_connect();
        $sourceSchema = fetch_schema($sourceConn);
        $sourceConn->close();

        $targetConn = db_connect_profile($targetProfile);
        $targetSchema = fetch_schema($targetConn);

        $comparison = compare_schemas($sourceSchema, $targetSchema, $involvedTables);
        if (!$comparison['compatible']) {
            $targetConn->close();
            respond([
                'ok'         => false,
                'error'      => 'Структуры БД несовместимы. Применение невозможно.',
                'comparison' => $comparison,
            ], 400);
        }

        // Apply operations
        $result = apply_operations($targetConn, $operations, $whitelist);
        $targetConn->close();

        $result['comparison'] = $comparison;
        $result['target'] = [
            'name'     => $targetProfile['name'] ?? '',
            'database' => $targetProfile['database'] ?? '',
        ];

        respond($result);

    } catch (Throwable $e) {
        editor_internal_error($e);
    }
}

// ── Reverse sync: target → current DB ───────────────────────────────────────
//
// Overwrites the data of the CURRENT (editor) database with the data of the
// TARGET profile. Everything is copied except account data:
//  - tw_accounts and tw_accounts_* are never touched;
//  - tables that reference account tables via FK (e.g. tw_dungeons_records, tw_voucher_redeemed)
//    are skipped too, otherwise they would point at accounts that stay local.
// Copy runs in one transaction. FK checks are disabled for the session, so
// DELETE does not cascade into the untouched account tables.
// The client creates a full DB dump (db-maintenance.php) right before the call.

const PULL_CONFIRM_PHRASES = ['ПЕРЕЗАПИСАТЬ', 'OVERWRITE'];
const PULL_BATCH_ROWS      = 500;
const PULL_BATCH_BYTES     = 4194304;

function sync_is_account_table(string $table): bool
{
    return $table === 'tw_accounts' || str_starts_with($table, 'tw_accounts_');
}

/**
 * Foreign keys of the connected DB: [table => [referenced tables...]].
 */
function fetch_fk_parents(mysqli $mysqli): array
{
    $parents = [];
    $res = $mysqli->query(
        'SELECT DISTINCT TABLE_NAME, REFERENCED_TABLE_NAME FROM information_schema.KEY_COLUMN_USAGE '
        . 'WHERE TABLE_SCHEMA = DATABASE() AND REFERENCED_TABLE_NAME IS NOT NULL'
    );
    if (!$res) {
        throw new RuntimeException('Не удалось прочитать внешние ключи: ' . $mysqli->error);
    }
    while ($row = $res->fetch_assoc()) {
        $parents[(string)$row['TABLE_NAME']][] = (string)$row['REFERENCED_TABLE_NAME'];
    }
    $res->free();
    return $parents;
}

/**
 * Decide which tables are overwritten by the reverse sync.
 * Returns [table => ['pull' => bool, 'reason' => string]] for every given table.
 */
function build_pull_policy(array $tables, array $fkParents): array
{
    $policy   = [];
    $excluded = [];

    foreach ($tables as $t) {
        if (sync_is_account_table($t)) {
            $policy[$t]   = ['pull' => false, 'reason' => 'аккаунты'];
            $excluded[$t] = true;
        }
    }

    // A table referencing an excluded table is excluded too (fixpoint).
    do {
        $changed = false;
        foreach ($tables as $t) {
            if (isset($excluded[$t])) {
                continue;
            }
            foreach (($fkParents[$t] ?? []) as $parent) {
                if (isset($excluded[$parent])) {
                    $excluded[$t] = true;
                    $policy[$t]   = ['pull' => false, 'reason' => "ссылается на аккаунты: '{$parent}'"];
                    $changed      = true;
                    break;
                }
            }
        }
    } while ($changed);

    foreach ($tables as $t) {
        if (!isset($policy[$t])) {
            $policy[$t] = ['pull' => true, 'reason' => ''];
        }
    }
    return $policy;
}

function fetch_auto_increments(mysqli $mysqli): array
{
    $values = [];
    $res = $mysqli->query(
        'SELECT TABLE_NAME, AUTO_INCREMENT FROM information_schema.TABLES '
        . 'WHERE TABLE_SCHEMA = DATABASE() AND AUTO_INCREMENT IS NOT NULL'
    );
    if ($res) {
        while ($row = $res->fetch_assoc()) {
            $values[(string)$row['TABLE_NAME']] = (int)$row['AUTO_INCREMENT'];
        }
        $res->free();
    }
    return $values;
}

function count_table_rows(mysqli $mysqli, string $table): int
{
    $res = $mysqli->query('SELECT COUNT(*) AS c FROM `' . str_replace('`', '``', $table) . '`');
    if (!$res) {
        throw new RuntimeException("Не удалось посчитать строки '{$table}': " . $mysqli->error);
    }
    $row = $res->fetch_assoc();
    $res->free();
    return (int)($row['c'] ?? 0);
}

function quote_ident(string $name): string
{
    return '`' . str_replace('`', '``', $name) . '`';
}

/**
 * Reverse-sync plan: tables to overwrite, skipped tables, schema comparison.
 * $remote is the source (target profile), $local is the destination (current DB).
 */
function build_pull_plan(mysqli $local, mysqli $remote): array
{
    $localSchema  = fetch_schema($local);
    $remoteSchema = fetch_schema($remote);

    $fkParents = fetch_fk_parents($local);
    foreach (fetch_fk_parents($remote) as $t => $refs) {
        $fkParents[$t] = array_values(array_unique(array_merge($fkParents[$t] ?? [], $refs)));
    }

    $allTables = array_values(array_unique(array_merge(array_keys($localSchema), array_keys($remoteSchema))));
    sort($allTables);
    $policy = build_pull_policy($allTables, $fkParents);

    $pullTables = [];
    $skipped    = [];
    foreach (array_keys($remoteSchema) as $t) {
        if ($policy[$t]['pull']) {
            $pullTables[] = $t;
        } else {
            $skipped[] = ['table' => $t, 'reason' => $policy[$t]['reason']];
        }
    }

    return [
        'tables'     => $pullTables,
        'skipped'    => $skipped,
        'local_only' => array_values(array_diff(array_keys($localSchema), array_keys($remoteSchema))),
        'comparison' => compare_schemas($remoteSchema, $localSchema, $pullTables),
        'remote_schema' => $remoteSchema,
    ];
}

/**
 * Columns to copy for a table: all remote columns except generated ones.
 */
function pull_copy_columns(array $remoteSchema, string $table): array
{
    $cols = [];
    foreach (($remoteSchema[$table]['columns'] ?? []) as $name => $def) {
        if (stripos((string)($def['extra'] ?? ''), 'generated') !== false) {
            continue;
        }
        $cols[] = (string)$name;
    }
    return $cols;
}

function sync_insert_rows(mysqli $mysqli, string $table, array $cols, array $rows): void
{
    $colSql = implode(',', array_map('quote_ident', $cols));
    $values = [];
    foreach ($rows as $row) {
        $parts = [];
        foreach ($cols as $c) {
            $v = $row[$c] ?? null;
            $parts[] = $v === null ? 'NULL' : "'" . $mysqli->real_escape_string((string)$v) . "'";
        }
        $values[] = '(' . implode(',', $parts) . ')';
    }
    $sql = 'INSERT INTO ' . quote_ident($table) . " ({$colSql}) VALUES " . implode(',', $values);
    if (!$mysqli->query($sql)) {
        throw new RuntimeException("Вставка в '{$table}' не удалась: " . $mysqli->error);
    }
}

/**
 * Stream all rows of $table from $remote into $local (table must be emptied before).
 * Returns number of copied rows.
 */
function sync_copy_table(mysqli $remote, mysqli $local, string $table, array $cols): int
{
    $colSql = implode(',', array_map('quote_ident', $cols));
    $res = $remote->query("SELECT {$colSql} FROM " . quote_ident($table), MYSQLI_USE_RESULT);
    if (!$res) {
        throw new RuntimeException("Чтение '{$table}' из целевой БД не удалось: " . $remote->error);
    }

    $copied = 0;
    $batch  = [];
    $bytes  = 0;
    try {
        while ($row = $res->fetch_assoc()) {
            $batch[] = $row;
            $copied++;
            foreach ($row as $v) {
                $bytes += $v === null ? 0 : strlen((string)$v);
            }
            if (count($batch) >= PULL_BATCH_ROWS || $bytes >= PULL_BATCH_BYTES) {
                sync_insert_rows($local, $table, $cols, $batch);
                $batch = [];
                $bytes = 0;
            }
        }
        if ($batch !== []) {
            sync_insert_rows($local, $table, $cols, $batch);
        }
    } finally {
        $res->free();
    }
    return $copied;
}

/**
 * Resolve the target profile from the request (or the configured target).
 */
function require_target_profile(array $body): array
{
    $syncCfg  = load_sync_cfg();
    $targetId = trim((string)($body['target_profile_id'] ?? ''));
    if ($targetId === '') {
        $targetId = (string)($syncCfg['target_profile_id'] ?? '');
    }
    if ($targetId === '') {
        respond(['ok' => false, 'error' => 'Целевое подключение не настроено.'], 400);
    }
    foreach (($syncCfg['profiles'] ?? []) as $p) {
        if (($p['id'] ?? '') === $targetId) {
            return $p;
        }
    }
    respond(['ok' => false, 'error' => 'Целевой профиль не найден.'], 404);
}

/**
 * Refuse reverse sync when the target is the very same database (it would be wiped).
 */
function assert_target_is_not_current_db(array $targetProfile): void
{
    $cfg = load_cfg();
    $normHost = static function (string $h): string {
        $h = strtolower(trim($h));
        return $h === 'localhost' ? '127.0.0.1' : $h;
    };

    $sameHost = $normHost((string)($cfg['host'] ?? '127.0.0.1')) === $normHost((string)($targetProfile['host'] ?? ''));
    $samePort = (int)($cfg['port'] ?? 3306) === (int)($targetProfile['port'] ?? 3306);
    $sameDb   = (string)($cfg['database'] ?? '') === (string)($targetProfile['database'] ?? '');

    if ($sameHost && $samePort && $sameDb) {
        respond([
            'ok'    => false,
            'error' => 'Целевая БД совпадает с текущей. Обратная синхронизация заблокирована, иначе данные будут стёрты.',
        ], 400);
    }
}

function connect_pull_pair(array $targetProfile): array
{
    try {
        $local = db_connect();
    } catch (Throwable $e) {
        respond(['ok' => false, 'error' => 'Ошибка подключения к текущей БД: ' . editor_safe_message($e)], 500);
    }
    try {
        $remote = db_connect_profile($targetProfile);
    } catch (Throwable $e) {
        $local->close();
        respond(['ok' => false, 'error' => 'Ошибка подключения к целевой БД: ' . editor_safe_message($e)], 500);
    }
    return [$local, $remote];
}

// ── Action handlers: sync map & reverse sync ────────────────────────────────

function handle_sync_map(): never
{
    try {
        $local = db_connect();
        try {
            $schema = fetch_schema($local);
            $fk     = fetch_fk_parents($local);
        } finally {
            $local->close();
        }
    } catch (Throwable $e) {
        respond(['ok' => false, 'error' => 'Ошибка подключения к текущей БД: ' . editor_safe_message($e)], 500);
    }

    $byTable = [];
    foreach (get_resource_whitelist() as $resource => $R) {
        $byTable[$R['table']] = ['resource' => $resource, 'editor' => (string)($R['editor'] ?? '')];
    }

    $tables = array_values(array_unique(array_merge(array_keys($schema), array_keys($byTable))));
    sort($tables);
    $policy = build_pull_policy($tables, $fk);

    $rows = [];
    foreach ($tables as $t) {
        $inWhitelist = isset($byTable[$t]);
        $exists      = isset($schema[$t]);
        $rows[] = [
            'table'       => $t,
            'exists'      => $exists,
            'resource'    => $inWhitelist ? $byTable[$t]['resource'] : null,
            'editor'      => $inWhitelist ? $byTable[$t]['editor'] : '',
            'push'        => $inWhitelist && $exists,
            'pull'        => $exists && $policy[$t]['pull'],
            'pull_reason' => $policy[$t]['reason'],
        ];
    }

    respond([
        'ok'       => true,
        'database' => (string)(load_cfg()['database'] ?? ''),
        'tables'   => $rows,
    ]);
}

function handle_pull_preview(): never
{
    $body   = read_json_body();
    $target = require_target_profile($body);
    assert_target_is_not_current_db($target);

    [$local, $remote] = connect_pull_pair($target);
    try {
        $plan = build_pull_plan($local, $remote);

        $tables = [];
        foreach ($plan['tables'] as $t) {
            $tables[] = [
                'table'       => $t,
                'rows_local'  => count_table_rows($local, $t),
                'rows_target' => count_table_rows($remote, $t),
            ];
        }
        $payload = [
            'ok'         => true,
            'comparison' => $plan['comparison'],
            'local_database' => (string)(load_cfg()['database'] ?? ''),
            'target'     => [
                'name'     => $target['name'] ?? '',
                'database' => $target['database'] ?? '',
            ],
            'tables'     => $tables,
            'skipped'    => $plan['skipped'],
            'local_only' => $plan['local_only'],
        ];
    } catch (Throwable $e) {
        $payload = ['ok' => false, 'error' => editor_safe_message($e)];
    } finally {
        $local->close();
        $remote->close();
    }

    respond($payload, $payload['ok'] ? 200 : 500);
}

function handle_pull_from_target(): never
{
    $body    = read_json_body();
    $confirm = mb_strtoupper(trim((string)($body['confirm_phrase'] ?? '')), 'UTF-8');
    if (!in_array($confirm, PULL_CONFIRM_PHRASES, true)) {
        respond(['ok' => false, 'error' => 'Требуется подтверждение: введите «Перезаписать».'], 400);
    }

    $target = require_target_profile($body);
    assert_target_is_not_current_db($target);

    [$local, $remote] = connect_pull_pair($target);

    $result = null;
    try {
        $plan = build_pull_plan($local, $remote);
        if (!$plan['comparison']['compatible']) {
            respond([
                'ok'         => false,
                'error'      => 'Структуры БД несовместимы. Загрузка невозможна.',
                'comparison' => $plan['comparison'],
            ], 400);
        }
        if ($plan['tables'] === []) {
            respond(['ok' => false, 'error' => 'Нет таблиц для загрузки.'], 400);
        }

        @set_time_limit(900);

        // Session settings: strict types on the copy, preserve ID=0 (tw_worlds), no FK cascades into account tables.
        $local->query("SET SESSION FOREIGN_KEY_CHECKS = 0");
        $local->query("SET SESSION sql_mode = CONCAT_WS(',', NULLIF(@@SESSION.sql_mode, ''), 'STRICT_TRANS_TABLES', 'NO_AUTO_VALUE_ON_ZERO')");

        $tablesResult = [];
        $totalRows    = 0;
        $local->begin_transaction();
        try {
            foreach ($plan['tables'] as $t) {
                $cols = pull_copy_columns($plan['remote_schema'], $t);
                if ($cols === []) {
                    continue;
                }
                if (!$local->query('DELETE FROM ' . quote_ident($t))) {
                    throw new RuntimeException("Очистка '{$t}' не удалась: " . $local->error);
                }
                $rows = sync_copy_table($remote, $local, $t, $cols);
                $tablesResult[] = ['table' => $t, 'rows' => $rows];
                $totalRows += $rows;
            }
            $local->commit();
        } catch (Throwable $e) {
            $local->rollback();
            respond([
                'ok'        => false,
                'error'     => 'Загрузка прервана, все изменения откачены: ' . editor_safe_message($e),
                'committed' => false,
            ], 500);
        }

        // Keep AUTO_INCREMENT in line with the target so new records do not collide later.
        $warnings = [];
        $remoteAi = fetch_auto_increments($remote);
        $localAi  = fetch_auto_increments($local);
        foreach ($tablesResult as $item) {
            $t = $item['table'];
            $want = $remoteAi[$t] ?? 0;
            if ($want > ($localAi[$t] ?? 0)) {
                if (!$local->query('ALTER TABLE ' . quote_ident($t) . ' AUTO_INCREMENT = ' . (int)$want)) {
                    $warnings[] = "AUTO_INCREMENT для '{$t}' не обновлён: " . $local->error;
                }
            }
        }

        $result = [
            'ok'             => true,
            'committed'      => true,
            'tables'         => $tablesResult,
            'total_rows'     => $totalRows,
            'skipped'        => $plan['skipped'],
            'local_database' => (string)(load_cfg()['database'] ?? ''),
            'target'         => [
                'name'     => $target['name'] ?? '',
                'database' => $target['database'] ?? '',
            ],
            'warnings'       => $warnings,
        ];
    } catch (Throwable $e) {
        $result = ['ok' => false, 'error' => editor_safe_message($e)];
    } finally {
        $local->query('SET SESSION FOREIGN_KEY_CHECKS = 1');
        $local->close();
        $remote->close();
    }

    respond($result, $result['ok'] ? 200 : 500);
}

// ── Router ──────────────────────────────────────────────────────────────────

$action = (string)($_GET['action'] ?? '');

// Синхронизация пишет в целевую базу — только JSON-POST своего узла.
guard_write_actions($action, ['save_target', 'set_as_target', 'apply_operations', 'pull_from_target']);
editor_release_session_lock();

$handlers = [
    'list_profiles'    => 'handle_list_profiles',
    'save_target'      => 'handle_save_target',
    'get_target'       => 'handle_get_target',
    'set_as_target'    => 'handle_set_as_target',
    'compare_schema'   => 'handle_compare_schema',
    'apply_operations' => 'handle_apply_operations',
    'sync_map'         => 'handle_sync_map',
    'pull_preview'     => 'handle_pull_preview',
    'pull_from_target' => 'handle_pull_from_target',
];

try {
    if (isset($handlers[$action])) {
        $handlers[$action]();
    } else {
        respond(['ok' => false, 'error' => 'Неизвестное действие'], 400);
    }
} catch (Throwable $e) {
    editor_internal_error($e);
}
