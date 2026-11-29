<?php
// Editor Studio — единое хранилище (SQLite).
//
// Всё состояние редактора, кроме самой игровой базы, лежит в одном файле
// data/editor-studio.sqlite: настройки подключения, гостевые аккаунты,
// запросы гостей, переписка по ним, счётчики попыток входа и лимиты.
//
// Почему SQLite, а не JSON-файлы:
//  * одна транзакция вместо набора файлов — нет «полузаписанного» состояния;
//  * запросы и переписка выбираются по индексам (статус, автор, непрочитанное),
//    а не полным перебором каталога;
//  * блокировки и целостность обеспечивает сама СУБД (WAL + busy_timeout).
//
// Игровая БД (MySQL/MariaDB) остаётся отдельным подключением: SQLite хранит
// только служебные данные редактора.

declare(strict_types=1);

const EDITOR_STORE_SCHEMA = 6;
const EDITOR_STORE_FILE = 'editor-studio.sqlite';

/** Путь к файлу базы редактора (можно переопределить переменной окружения). */
function store_path(): string
{
    $custom = getenv('EDITOR_STUDIO_SQLITE');
    if (is_string($custom) && $custom !== '') {
        return $custom;
    }
    return dirname(__DIR__) . '/data/' . EDITOR_STORE_FILE;
}

function store_dir(): string
{
    $dir = dirname(store_path());
    if (!is_dir($dir) && !@mkdir($dir, 0775, true) && !is_dir($dir)) {
        throw new RuntimeException('Не удалось создать каталог данных: ' . $dir);
    }
    // Defense in depth: data/ никогда не должен отдаваться веб-сервером.
    $ht = $dir . '/.htaccess';
    if (!is_file($ht)) {
        @file_put_contents($ht, "<IfModule mod_authz_core.c>\n    Require all denied\n</IfModule>\n<IfModule !mod_authz_core.c>\n    Order allow,deny\n    Deny from all\n</IfModule>\n");
    }
    return $dir;
}

/** Единственное подключение на запрос (при смене EDITOR_STUDIO_SQLITE в тестах переоткрывается). */
function store_db(): PDO
{
    static $pdo = null;
    static $pdoPath = '';
    $path = store_path();
    if ($pdo instanceof PDO && $pdoPath === $path) {
        return $pdo;
    }

    if (!extension_loaded('pdo_sqlite')) {
        throw new RuntimeException('Не найдено расширение pdo_sqlite: хранилище Editor Studio требует SQLite.');
    }

    store_dir();
    $fresh = !is_file($path);

    $pdo = new PDO('sqlite:' . $path, null, null, [
        PDO::ATTR_ERRMODE => PDO::ERRMODE_EXCEPTION,
        PDO::ATTR_DEFAULT_FETCH_MODE => PDO::FETCH_ASSOC,
    ]);
    $pdoPath = $path;
    store_settings_cache_clear();
    // WAL лучше для параллельных чтений (несколько воркеров PHP). В тестах
    // каждый запрос — отдельный процесс с копией файла, поэтому там обычный
    // журнал: база остаётся одним самодостаточным файлом.
    $journal = getenv('EDITOR_STUDIO_TEST') === '1' ? 'DELETE' : 'WAL';
    try {
        $pdo->exec('PRAGMA journal_mode = ' . $journal);
    } catch (Throwable) {
        // ignore
    }
    $pdo->exec('PRAGMA foreign_keys = ON');
    $pdo->exec('PRAGMA busy_timeout = 5000');
    try {
        $pdo->exec('PRAGMA synchronous = NORMAL');
    } catch (Throwable) {
        // ignore
    }

    store_schema($pdo);
    store_init_network_rules($pdo);
    if ($fresh) {
        @chmod($path, 0640);
    }
    store_import_legacy($pdo);

    return $pdo;
}

/**
 * Одноразовая инициализация сетевых правил при запуске редактора.
 *
 * Ключи создаются только если их ещё нет (INSERT OR IGNORE): если значения
 * уже заданы в БД, они остаются неприкосновенными. Дальше этими правилами
 * управляет только база — API конфига и страницы редактора их не читают
 * на запись и не изменяют.
 */
function store_init_network_rules(PDO $pdo): void
{
    $now = store_now();
    $stmt = $pdo->prepare('INSERT OR IGNORE INTO settings(key, value, updated_at) VALUES(?, ?, ?)');
    $stmt->execute(['allow_remote_editor', 'false', $now]);
    $stmt->execute(['allowed_editor_ips', '[]', $now]);
    // Прокси, которым разрешено передавать реальный IP клиента заголовками
    // X-Forwarded-For / X-Real-IP. Пустой список = заголовки игнорируются,
    // клиентом считается REMOTE_ADDR (см. get_request_ip в db-core.php).
    $stmt->execute(['trusted_proxies', '[]', $now]);
}

/** Схема создаётся идемпотентно; версия хранится в PRAGMA user_version. */
function store_schema(PDO $pdo): void
{
    $version = (int)$pdo->query('PRAGMA user_version')->fetchColumn();
    if ($version >= EDITOR_STORE_SCHEMA) {
        return;
    }

    store_tx(function () use ($pdo): void {
        $pdo->exec(<<<'SQL'
            CREATE TABLE IF NOT EXISTS meta (
                key   TEXT PRIMARY KEY,
                value TEXT
            );

            -- Настройки подключения и правила: одна строка на параметр,
            -- значение — JSON. Так видно, что именно изменилось.
            CREATE TABLE IF NOT EXISTS settings (
                key        TEXT PRIMARY KEY,
                value      TEXT NOT NULL,
                updated_at TEXT NOT NULL
            );

            CREATE TABLE IF NOT EXISTS guest_users (
                id              TEXT PRIMARY KEY,
                login           TEXT NOT NULL,
                name            TEXT NOT NULL DEFAULT '',
                enabled         INTEGER NOT NULL DEFAULT 1,
                pages           TEXT NOT NULL DEFAULT '[]',
                password_hash   TEXT NOT NULL DEFAULT '',
                session_version INTEGER NOT NULL DEFAULT 1,
                created_at      TEXT NOT NULL DEFAULT '',
                updated_at      TEXT NOT NULL DEFAULT '',
                last_login_at   TEXT NOT NULL DEFAULT ''
            );
            CREATE UNIQUE INDEX IF NOT EXISTS idx_guest_login ON guest_users(login COLLATE NOCASE);

            -- Запрос гостя. payload — исходный JSON документа (его читают
            -- анализ и применение), отдельные колонки — для выборок и фильтров.
            CREATE TABLE IF NOT EXISTS change_requests (
                id          TEXT PRIMARY KEY,
                status      TEXT NOT NULL,
                guest_id    TEXT NOT NULL DEFAULT '',
                guest_login TEXT NOT NULL DEFAULT '',
                nickname    TEXT NOT NULL DEFAULT '',
                message     TEXT NOT NULL DEFAULT '',
                created_at  TEXT NOT NULL,
                updated_at  TEXT NOT NULL,
                payload     TEXT NOT NULL
            );
            CREATE INDEX IF NOT EXISTS idx_cr_status ON change_requests(status, created_at DESC);
            CREATE INDEX IF NOT EXISTS idx_cr_guest ON change_requests(guest_id, created_at DESC);

            -- Переписка по запросу: гость и администратор видят один диалог.
            CREATE TABLE IF NOT EXISTS request_messages (
                id              INTEGER PRIMARY KEY AUTOINCREMENT,
                request_id      TEXT NOT NULL,
                author_role     TEXT NOT NULL,
                author_id       TEXT NOT NULL DEFAULT '',
                author_name     TEXT NOT NULL DEFAULT '',
                body            TEXT NOT NULL,
                created_at      TEXT NOT NULL,
                read_by_admin_at TEXT NOT NULL DEFAULT '',
                read_by_guest_at TEXT NOT NULL DEFAULT '',
                FOREIGN KEY (request_id) REFERENCES change_requests(id) ON DELETE CASCADE
            );
            CREATE INDEX IF NOT EXISTS idx_msg_request ON request_messages(request_id, id);
            CREATE INDEX IF NOT EXISTS idx_msg_reader ON request_messages(read_by_admin_at, read_by_guest_at);

            -- Счётчики неудачных попыток входа (подбор пароля).
            CREATE TABLE IF NOT EXISTS auth_throttle (
                key      TEXT PRIMARY KEY,
                count    INTEGER NOT NULL DEFAULT 0,
                first_at INTEGER NOT NULL DEFAULT 0,
                until_at INTEGER NOT NULL DEFAULT 0
            );

            -- Простые ограничения частоты (отправка запросов, preview).
            CREATE TABLE IF NOT EXISTS rate_limits (
                key TEXT PRIMARY KEY,
                ts  INTEGER NOT NULL
            );

            -- Журнал аудита: кто, когда и что сделал (входы, запросы гостей,
            -- решения администратора, изменения аккаунтов и настроек).
            CREATE TABLE IF NOT EXISTS audit_log (
                id         INTEGER PRIMARY KEY AUTOINCREMENT,
                ts         TEXT NOT NULL,
                actor_role TEXT NOT NULL DEFAULT '',
                actor_id   TEXT NOT NULL DEFAULT '',
                actor_name TEXT NOT NULL DEFAULT '',
                action     TEXT NOT NULL,
                request_id TEXT NOT NULL DEFAULT '',
                detail     TEXT NOT NULL DEFAULT '{}',
                ip         TEXT NOT NULL DEFAULT ''
            );
            CREATE INDEX IF NOT EXISTS idx_audit_ts ON audit_log(ts DESC, id DESC);
            CREATE INDEX IF NOT EXISTS idx_audit_request ON audit_log(request_id, id DESC);
            CREATE INDEX IF NOT EXISTS idx_audit_actor ON audit_log(actor_role, actor_id, id DESC);

            -- Ключи идемпотентности отправки запросов: повторная отправка того
            -- же черновика (двойной клик, потерянный ответ сети) возвращает уже
            -- созданный запрос вместо дубликата.
            CREATE TABLE IF NOT EXISTS submit_keys (
                key        TEXT PRIMARY KEY,
                request_id TEXT NOT NULL,
                guest_id   TEXT NOT NULL DEFAULT '',
                created_at TEXT NOT NULL
            );
            CREATE INDEX IF NOT EXISTS idx_submit_keys_created ON submit_keys(created_at);

            CREATE INDEX IF NOT EXISTS idx_cr_guest_status ON change_requests(guest_id, status, created_at DESC);

            -- История изменений игровой БД: по одной записи на каждый элемент
            -- (создание, изменение, удаление). before/after — JSON с колонками
            -- записи, поэтому любое изменение можно отменить из вкладки
            -- «История»: удаление восстанавливает строку, изменение возвращает
            -- прежние значения, создание удаляет добавленную запись.
            CREATE TABLE IF NOT EXISTS db_history (
                id          INTEGER PRIMARY KEY AUTOINCREMENT,
                at          TEXT NOT NULL,
                actor_role  TEXT NOT NULL DEFAULT '',
                actor_id    TEXT NOT NULL DEFAULT '',
                actor_name  TEXT NOT NULL DEFAULT '',
                approved_by TEXT NOT NULL DEFAULT '',
                source      TEXT NOT NULL DEFAULT 'editor',
                request_id  TEXT NOT NULL DEFAULT '',
                resource    TEXT NOT NULL,
                table_name  TEXT NOT NULL DEFAULT '',
                pk_col      TEXT NOT NULL DEFAULT 'ID',
                record_id   INTEGER NOT NULL DEFAULT 0,
                op          TEXT NOT NULL,
                label       TEXT NOT NULL DEFAULT '',
                before      TEXT NOT NULL DEFAULT '{}',
                after       TEXT NOT NULL DEFAULT '{}',
                revert_of   INTEGER NOT NULL DEFAULT 0,
                reverted_at TEXT NOT NULL DEFAULT '',
                reverted_by INTEGER NOT NULL DEFAULT 0,
                revertable  INTEGER NOT NULL DEFAULT 1,
                ip          TEXT NOT NULL DEFAULT ''
            );
            CREATE INDEX IF NOT EXISTS idx_history_at ON db_history(at DESC, id DESC);
            CREATE INDEX IF NOT EXISTS idx_history_record ON db_history(resource, record_id, id DESC);
            CREATE INDEX IF NOT EXISTS idx_history_request ON db_history(request_id, id DESC);
            CREATE INDEX IF NOT EXISTS idx_history_revert ON db_history(revert_of);
            SQL);

        // Схема v4: индивидуальные лимиты и срок действия гостевого аккаунта.
        // Колонки добавляются только если их ещё нет (базы схемы v3).
        $guestColumns = [];
        foreach ($pdo->query('PRAGMA table_info(guest_users)') as $column) {
            $guestColumns[(string)$column['name']] = true;
        }
        if (!isset($guestColumns['limits'])) {
            $pdo->exec("ALTER TABLE guest_users ADD COLUMN limits TEXT NOT NULL DEFAULT ''");
        }
        if (!isset($guestColumns['expires_at'])) {
            $pdo->exec("ALTER TABLE guest_users ADD COLUMN expires_at TEXT NOT NULL DEFAULT ''");
        }

        // Схема v6: scoped Bearer-токены AI/MCP, привязанные к гостевому аккаунту.
        $pdo->exec(<<<'SQL'
            CREATE TABLE IF NOT EXISTS ai_tokens (
                id           TEXT PRIMARY KEY,
                token_hash   TEXT NOT NULL UNIQUE,
                token_prefix TEXT NOT NULL DEFAULT '',
                guest_id     TEXT NOT NULL,
                name         TEXT NOT NULL DEFAULT '',
                scopes       TEXT NOT NULL DEFAULT '["read","create","update","delete"]',
                pages        TEXT NOT NULL DEFAULT '[]',
                created_at   TEXT NOT NULL,
                expires_at   TEXT NOT NULL DEFAULT '',
                last_used_at TEXT NOT NULL DEFAULT '',
                revoked_at   TEXT NOT NULL DEFAULT '',
                FOREIGN KEY (guest_id) REFERENCES guest_users(id) ON DELETE CASCADE
            );
            CREATE INDEX IF NOT EXISTS idx_ai_tokens_guest ON ai_tokens(guest_id, created_at DESC);
            CREATE UNIQUE INDEX IF NOT EXISTS idx_ai_tokens_hash ON ai_tokens(token_hash);
            SQL);

        $pdo->exec('PRAGMA user_version = ' . EDITOR_STORE_SCHEMA);
    });
}

function store_meta_get(string $key, ?string $default = null): ?string
{
    $stmt = store_db()->prepare('SELECT value FROM meta WHERE key = ?');
    $stmt->execute([$key]);
    $value = $stmt->fetchColumn();
    return $value === false ? $default : (string)$value;
}

function store_meta_set(string $key, string $value): void
{
    $stmt = store_db()->prepare(
        'INSERT INTO meta(key, value) VALUES(?, ?) ON CONFLICT(key) DO UPDATE SET value = excluded.value'
    );
    $stmt->execute([$key, $value]);
}

function store_now(): string
{
    return gmdate('Y-m-d\TH:i:s\Z');
}

/**
 * Транзакция с поддержкой вложенности: внутренние вызовы (например,
 * сохранение настроек внутри mutate_cfg) не открывают вторую BEGIN.
 */
function store_tx(callable $fn, bool $writer = true): mixed
{
    static $depth = 0;
    $pdo = store_db();
    if ($depth > 0) {
        return $fn();
    }
    $pdo->exec($writer ? 'BEGIN IMMEDIATE' : 'BEGIN');
    $depth++;
    try {
        $result = $fn();
        $pdo->exec('COMMIT');
        return $result;
    } catch (Throwable $e) {
        try { $pdo->exec('ROLLBACK'); } catch (Throwable) {}
        if ($writer) {
            store_settings_cache_clear();
        }
        throw $e;
    } finally {
        $depth--;
    }
}

// ── Настройки (key → JSON value) ─────────────────────────────────────────────

/**
 * In-request settings cache keyed by store_path(), avoiding repeated SELECT * FROM settings
 * across bootstrap, network checks, DB connection and auth status checks.
 *
 * @return array<string, mixed>|null
 */
function store_settings_cache_access(?string $op = null, ?array $next = null): ?array
{
    static $cached = null;
    static $cachedPath = '';
    if ($op === 'clear') {
        $cached = null;
        $cachedPath = '';
        return null;
    }
    $path = store_path();
    if ($op === 'set') {
        $cached = $next;
        $cachedPath = $path;
        return $cached;
    }
    if ($cached !== null && $cachedPath === $path) {
        return $cached;
    }
    return null;
}

function store_settings_cache_clear(): void
{
    store_settings_cache_access('clear');
}

/** @return array<string, mixed> */
function store_settings_load(): array
{
    $cached = store_settings_cache_access('get');
    if ($cached !== null) {
        return $cached;
    }
    $out = [];
    foreach (store_db()->query('SELECT key, value FROM settings') as $row) {
        $decoded = json_decode((string)$row['value'], true);
        $out[(string)$row['key']] = $decoded;
    }
    return store_settings_cache_access('set', $out) ?? $out;
}

/**
 * Полная замена набора настроек в одной транзакции.
 * Гостевые аккаунты живут в отдельной таблице и здесь не сохраняются.
 */
function store_settings_save(array $cfg): bool
{
    unset($cfg['guest_users']);
    $pdo = store_db();
    $now = store_now();
    $ok = store_tx(function () use ($pdo, $cfg, $now): bool {
        $existing = [];
        foreach ($pdo->query('SELECT key FROM settings') as $row) {
            $existing[(string)$row['key']] = true;
        }
        $upsert = $pdo->prepare(
            'INSERT INTO settings(key, value, updated_at) VALUES(?, ?, ?)
             ON CONFLICT(key) DO UPDATE SET value = excluded.value, updated_at = excluded.updated_at'
        );
        foreach ($cfg as $key => $value) {
            $key = (string)$key;
            $upsert->execute([$key, json_encode($value, JSON_UNESCAPED_UNICODE), $now]);
            unset($existing[$key]);
        }
        if ($existing) {
            $del = $pdo->prepare('DELETE FROM settings WHERE key = ?');
            foreach (array_keys($existing) as $key) {
                $del->execute([$key]);
            }
        }
        return true;
    });
    store_settings_cache_clear();
    return $ok;
}

function store_settings_set(string $key, mixed $value): void
{
    $stmt = store_db()->prepare(
        'INSERT INTO settings(key, value, updated_at) VALUES(?, ?, ?)
         ON CONFLICT(key) DO UPDATE SET value = excluded.value, updated_at = excluded.updated_at'
    );
    $stmt->execute([$key, json_encode($value, JSON_UNESCAPED_UNICODE), store_now()]);
    store_settings_cache_clear();
}

// ── Гостевые аккаунты ───────────────────────────────────────────────────────

function store_guest_user_from_row(array $row): array
{
    $limitsRaw = trim((string)($row['limits'] ?? ''));
    $limits = $limitsRaw !== '' ? json_decode($limitsRaw, true) : null;
    return [
        'id'             => (string)$row['id'],
        'login'          => (string)$row['login'],
        'name'           => (string)$row['name'],
        'enabled'        => (bool)(int)$row['enabled'],
        'pages'          => json_decode((string)$row['pages'], true) ?: [],
        'passwordHash'   => (string)$row['password_hash'],
        'sessionVersion' => (int)$row['session_version'],
        'createdAt'      => (string)$row['created_at'],
        'updatedAt'      => (string)$row['updated_at'],
        'lastLoginAt'    => (string)$row['last_login_at'],
        // Индивидуальные лимиты аккаунта (null — действуют глобальные правила).
        'limits'         => is_array($limits) ? $limits : null,
        // Срок действия аккаунта (ISO, '' — бессрочно).
        'expiresAt'      => (string)($row['expires_at'] ?? ''),
    ];
}

/** @return list<array> строки таблицы в том же виде, что и раньше в конфиге */
function store_guest_users_all(): array
{
    $rows = [];
    foreach (store_db()->query('SELECT * FROM guest_users ORDER BY created_at, id') as $row) {
        $rows[] = store_guest_user_from_row($row);
    }
    return $rows;
}

function store_guest_user_get(string $id): ?array
{
    $stmt = store_db()->prepare('SELECT * FROM guest_users WHERE id = ? LIMIT 1');
    $stmt->execute([strtolower(trim($id))]);
    $row = $stmt->fetch();
    return is_array($row) ? store_guest_user_from_row($row) : null;
}

function store_guest_user_by_login(string $login): ?array
{
    $login = strtolower(trim($login));
    if ($login === '') {
        return null;
    }
    $stmt = store_db()->prepare('SELECT * FROM guest_users WHERE login = ? COLLATE NOCASE LIMIT 1');
    $stmt->execute([$login]);
    $row = $stmt->fetch();
    return is_array($row) ? store_guest_user_from_row($row) : null;
}

function store_guest_user_insert(array $user): bool
{
    $stmt = store_db()->prepare(
        'INSERT INTO guest_users(id, login, name, enabled, pages, password_hash, session_version, created_at, updated_at, last_login_at, limits, expires_at)
         VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)'
    );
    return $stmt->execute([
        (string)$user['id'],
        strtolower((string)$user['login']),
        (string)($user['name'] ?? ''),
        !empty($user['enabled']) ? 1 : 0,
        json_encode(array_values($user['pages'] ?? []), JSON_UNESCAPED_UNICODE),
        (string)($user['passwordHash'] ?? ''),
        (int)($user['sessionVersion'] ?? 1),
        (string)($user['createdAt'] ?? store_now()),
        (string)($user['updatedAt'] ?? store_now()),
        (string)($user['lastLoginAt'] ?? ''),
        isset($user['limits']) && is_array($user['limits'])
            ? (string)json_encode($user['limits'], JSON_UNESCAPED_UNICODE) : '',
        (string)($user['expiresAt'] ?? ''),
    ]);
}

/** Частичное обновление: передавайте только те поля, которые нужно изменить. */
function store_guest_user_update(string $id, array $fields): bool
{
    $id = strtolower(trim($id));
    $map = [
        'login'          => 'login',
        'name'           => 'name',
        'enabled'        => 'enabled',
        'pages'          => 'pages',
        'passwordHash'   => 'password_hash',
        'sessionVersion' => 'session_version',
        'updatedAt'      => 'updated_at',
        'lastLoginAt'    => 'last_login_at',
        'limits'         => 'limits',
        'expiresAt'      => 'expires_at',
    ];
    $sets = [];
    $values = [];
    foreach ($map as $field => $column) {
        if (!array_key_exists($field, $fields)) {
            continue;
        }
        $value = $fields[$field];
        if ($field === 'pages') {
            $value = json_encode(array_values((array)$value), JSON_UNESCAPED_UNICODE);
        } elseif ($field === 'limits') {
            $value = is_array($value) ? (string)json_encode($value, JSON_UNESCAPED_UNICODE) : '';
        } elseif ($field === 'enabled') {
            $value = $value ? 1 : 0;
        }
        $sets[] = $column . ' = ?';
        $values[] = $value;
    }
    if (!$sets) {
        return true;
    }
    $values[] = $id;
    $stmt = store_db()->prepare('UPDATE guest_users SET ' . implode(', ', $sets) . ' WHERE id = ?');
    $stmt->execute($values);
    return $stmt->rowCount() > 0;
}

function store_guest_user_delete(string $id): bool
{
    $stmt = store_db()->prepare('DELETE FROM guest_users WHERE id = ?');
    $stmt->execute([strtolower(trim($id))]);
    return $stmt->rowCount() > 0;
}

function store_guest_users_count(bool $enabledOnly = false): int
{
    $sql = 'SELECT COUNT(*) FROM guest_users' . ($enabledOnly ? ' WHERE enabled = 1' : '');
    return (int)store_db()->query($sql)->fetchColumn();
}

// ── Персональные AI-токены (scoped Bearer access) ───────────────────────────

function store_ai_token_from_row(array $row): array
{
    $scopes = json_decode((string)($row['scopes'] ?? '[]'), true);
    $pages = json_decode((string)($row['pages'] ?? '[]'), true);
    return [
        'id'           => (string)$row['id'],
        'tokenHash'    => (string)$row['token_hash'],
        'tokenPrefix'  => (string)($row['token_prefix'] ?? ''),
        'guestId'      => (string)$row['guest_id'],
        'name'         => (string)($row['name'] ?? ''),
        'scopes'       => is_array($scopes) ? array_values($scopes) : ['read'],
        'pages'        => is_array($pages) ? array_values($pages) : [],
        'createdAt'    => (string)($row['created_at'] ?? ''),
        'expiresAt'    => (string)($row['expires_at'] ?? ''),
        'lastUsedAt'   => (string)($row['last_used_at'] ?? ''),
        'revokedAt'    => (string)($row['revoked_at'] ?? ''),
    ];
}

function store_ai_token_insert(array $token): bool
{
    $stmt = store_db()->prepare(
        'INSERT INTO ai_tokens(id, token_hash, token_prefix, guest_id, name, scopes, pages, created_at, expires_at, last_used_at, revoked_at)
         VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)'
    );
    return $stmt->execute([
        (string)$token['id'],
        (string)$token['tokenHash'],
        (string)($token['tokenPrefix'] ?? ''),
        strtolower(trim((string)$token['guestId'])),
        (string)($token['name'] ?? ''),
        json_encode(array_values($token['scopes'] ?? ['read']), JSON_UNESCAPED_UNICODE),
        json_encode(array_values($token['pages'] ?? []), JSON_UNESCAPED_UNICODE),
        (string)($token['createdAt'] ?? store_now()),
        (string)($token['expiresAt'] ?? ''),
        (string)($token['lastUsedAt'] ?? ''),
        (string)($token['revokedAt'] ?? ''),
    ]);
}

function store_ai_token_find_by_hash(string $hash): ?array
{
    $stmt = store_db()->prepare('SELECT * FROM ai_tokens WHERE token_hash = ? LIMIT 1');
    $stmt->execute([$hash]);
    $row = $stmt->fetch();
    return is_array($row) ? store_ai_token_from_row($row) : null;
}

function store_ai_token_get(string $id): ?array
{
    $stmt = store_db()->prepare('SELECT * FROM ai_tokens WHERE id = ? LIMIT 1');
    $stmt->execute([strtolower(trim($id))]);
    $row = $stmt->fetch();
    return is_array($row) ? store_ai_token_from_row($row) : null;
}

/** @return list<array> */
function store_ai_token_list(?string $guestId = null): array
{
    if ($guestId !== null && $guestId !== '') {
        $stmt = store_db()->prepare('SELECT * FROM ai_tokens WHERE guest_id = ? ORDER BY created_at DESC, id DESC');
        $stmt->execute([strtolower(trim($guestId))]);
        $rows = $stmt->fetchAll();
    } else {
        $rows = store_db()->query('SELECT * FROM ai_tokens ORDER BY created_at DESC, id DESC')->fetchAll();
    }
    return array_map('store_ai_token_from_row', is_array($rows) ? $rows : []);
}

function store_ai_token_touch(string $id, string $ts): void
{
    $stmt = store_db()->prepare('UPDATE ai_tokens SET last_used_at = ? WHERE id = ?');
    $stmt->execute([$ts, strtolower(trim($id))]);
}

function store_ai_token_revoke(string $id, string $ts): bool
{
    $stmt = store_db()->prepare('UPDATE ai_tokens SET revoked_at = ? WHERE id = ? AND revoked_at = ""');
    $stmt->execute([$ts, strtolower(trim($id))]);
    return $stmt->rowCount() > 0;
}

function store_ai_token_delete(string $id): bool
{
    $stmt = store_db()->prepare('DELETE FROM ai_tokens WHERE id = ?');
    $stmt->execute([strtolower(trim($id))]);
    return $stmt->rowCount() > 0;
}

// ── Счётчики входа ──────────────────────────────────────────────────────────

/** Point reads/writes keep login throttling O(1), even with many remote clients. */
function store_throttle_get(string $key): ?array
{
    $stmt = store_db()->prepare('SELECT count, first_at, until_at FROM auth_throttle WHERE key = ?');
    $stmt->execute([$key]);
    $row = $stmt->fetch();
    return is_array($row) ? [
        'n' => (int)$row['count'],
        'first' => (int)$row['first_at'],
        'until' => (int)$row['until_at'],
    ] : null;
}

function store_throttle_set(string $key, array $row): void
{
    $stmt = store_db()->prepare(
        'INSERT INTO auth_throttle(key, count, first_at, until_at) VALUES(?, ?, ?, ?)
         ON CONFLICT(key) DO UPDATE SET count = excluded.count, first_at = excluded.first_at, until_at = excluded.until_at'
    );
    $stmt->execute([$key, (int)$row['n'], (int)$row['first'], (int)$row['until']]);
}

function store_throttle_clear(string $key): void
{
    $stmt = store_db()->prepare('DELETE FROM auth_throttle WHERE key = ?');
    $stmt->execute([$key]);
}

/** Bounded table maintenance; called inside the same write transaction. */
function store_throttle_prune(int $now): void
{
    $pdo = store_db();
    $stmt = $pdo->prepare('DELETE FROM auth_throttle WHERE until_at < ? AND first_at < ?');
    $stmt->execute([$now - 3600, $now - 86400]);
    $count = (int)$pdo->query('SELECT COUNT(*) FROM auth_throttle')->fetchColumn();
    if ($count > 800) {
        // Keep the newest 400 identities, matching the previous map-based policy.
        $pdo->exec('DELETE FROM auth_throttle WHERE key IN (
            SELECT key FROM auth_throttle ORDER BY first_at DESC LIMIT -1 OFFSET 400
        )');
    }
}

// ── Ограничение частоты (cooldown отправки запросов) ─────────────────────────

function store_rate_touch(string $key, int $ts): void
{
    $stmt = store_db()->prepare(
        'INSERT INTO rate_limits(key, ts) VALUES(?, ?) ON CONFLICT(key) DO UPDATE SET ts = excluded.ts'
    );
    $stmt->execute([$key, $ts]);
}

function store_rate_get(string $key): int
{
    $stmt = store_db()->prepare('SELECT ts FROM rate_limits WHERE key = ?');
    $stmt->execute([$key]);
    $ts = $stmt->fetchColumn();
    return $ts === false ? 0 : (int)$ts;
}

function store_rate_prune(int $olderThan): void
{
    $stmt = store_db()->prepare('DELETE FROM rate_limits WHERE ts < ?');
    $stmt->execute([$olderThan]);
}

// ── Журнал аудита ────────────────────────────────────────────────────────────
//
// Каждая значимая операция оставляет запись: кто (роль, аккаунт), что сделал,
// с каким запросом и с какого адреса. Журнал ограничен по размеру: храним
// последние STORE_AUDIT_KEEP записей, обрезка — вероятностная, чтобы не
// платить полным COUNT(*) на каждой вставке.

const STORE_AUDIT_KEEP = 5000;

function store_audit_add(
    string $actorRole,
    string $actorId,
    string $actorName,
    string $action,
    string $requestId = '',
    array $detail = [],
    string $ip = ''
): void {
    $stmt = store_db()->prepare(
        'INSERT INTO audit_log(ts, actor_role, actor_id, actor_name, action, request_id, detail, ip)
         VALUES(?, ?, ?, ?, ?, ?, ?, ?)'
    );
    $stmt->execute([
        store_now(),
        $actorRole,
        $actorId,
        $actorName,
        $action,
        $requestId,
        (string)json_encode($detail, JSON_UNESCAPED_UNICODE),
        $ip,
    ]);
    if (random_int(1, 50) === 1) {
        $count = (int)store_db()->query('SELECT COUNT(*) FROM audit_log')->fetchColumn();
        if ($count > STORE_AUDIT_KEEP + 500) {
            store_db()->exec('DELETE FROM audit_log WHERE id IN (
                SELECT id FROM audit_log ORDER BY id DESC LIMIT -1 OFFSET ' . STORE_AUDIT_KEEP . '
            )');
        }
    }
}

/**
 * Выборка журнала с фильтрами и постраничной навигацией.
 * @param array{q?:string, action?:string, request_id?:string, actor_id?:string} $filters
 * @return array{rows:list<array>, total:int}
 */
function store_audit_list(array $filters, int $limit, int $offset): array
{
    $where = [];
    $params = [];
    if (!empty($filters['action'])) {
        $where[] = 'action = ?';
        $params[] = (string)$filters['action'];
    }
    if (!empty($filters['request_id'])) {
        $where[] = 'request_id = ?';
        $params[] = (string)$filters['request_id'];
    }
    if (!empty($filters['actor_id'])) {
        $where[] = 'actor_id = ?';
        $params[] = (string)$filters['actor_id'];
    }
    if (!empty($filters['q'])) {
        $like = '%' . str_replace(['\\', '%', '_'], ['\\\\', '\\%', '\\_'], (string)$filters['q']) . '%';
        $where[] = "(action LIKE ? ESCAPE '\\' OR actor_name LIKE ? ESCAPE '\\'"
            . " OR actor_id LIKE ? ESCAPE '\\' OR request_id LIKE ? ESCAPE '\\')";
        array_push($params, $like, $like, $like, $like);
    }
    $sqlWhere = $where ? (' WHERE ' . implode(' AND ', $where)) : '';
    $pdo = store_db();

    $stmt = $pdo->prepare('SELECT COUNT(*) FROM audit_log' . $sqlWhere);
    $stmt->execute($params);
    $total = (int)$stmt->fetchColumn();

    $stmt = $pdo->prepare('SELECT * FROM audit_log' . $sqlWhere . ' ORDER BY id DESC LIMIT ? OFFSET ?');
    $i = 1;
    foreach ($params as $param) {
        $stmt->bindValue($i++, $param);
    }
    $stmt->bindValue($i++, max(1, $limit), PDO::PARAM_INT);
    $stmt->bindValue($i, max(0, $offset), PDO::PARAM_INT);
    $stmt->execute();

    $rows = [];
    foreach ($stmt->fetchAll() as $row) {
        $detail = json_decode((string)$row['detail'], true);
        $rows[] = [
            'id' => (int)$row['id'],
            'at' => (string)$row['ts'],
            'actor_role' => (string)$row['actor_role'],
            'actor_id' => (string)$row['actor_id'],
            'actor_name' => (string)$row['actor_name'],
            'action' => (string)$row['action'],
            'request_id' => (string)$row['request_id'],
            'detail' => is_array($detail) ? $detail : new stdClass(),
            'ip' => (string)$row['ip'],
        ];
    }
    return ['rows' => $rows, 'total' => $total];
}

// ── История изменений игровой БД ─────────────────────────────────────────────
//
// Одна строка — одно изменение одного элемента: создание, изменение или
// удаление записи. before/after хранят значения колонок (JSON), поэтому запись
// истории самодостаточна: её можно показать и по ней же отменить изменение.
//
// Журнал ограничен по размеру: храним последние STORE_HISTORY_KEEP записей.
// Обрезка вероятностная (как у аудита), чтобы не платить COUNT(*) на каждой
// вставке; удаляются только самые старые записи, у которых есть замена.

const STORE_HISTORY_KEEP = 5000;

/**
 * Записывает изменение в историю и возвращает его id (0 при сбое хранилища).
 * @param array<string, mixed> $entry
 */
function store_history_add(array $entry): int
{
    $encode = static function (mixed $value): string {
        if (!is_array($value)) {
            return '{}';
        }
        $json = json_encode(
            $value,
            JSON_UNESCAPED_UNICODE | JSON_INVALID_UTF8_SUBSTITUTE | JSON_PARTIAL_OUTPUT_ON_ERROR
        );
        return is_string($json) ? $json : '{}';
    };

    $stmt = store_db()->prepare(
        'INSERT INTO db_history(
            at, actor_role, actor_id, actor_name, approved_by, source, request_id,
            resource, table_name, pk_col, record_id, op, label, before, after,
            revert_of, revertable, ip
         ) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)'
    );
    $stmt->execute([
        (string)($entry['at'] ?? store_now()),
        (string)($entry['actor_role'] ?? ''),
        (string)($entry['actor_id'] ?? ''),
        (string)($entry['actor_name'] ?? ''),
        (string)($entry['approved_by'] ?? ''),
        (string)($entry['source'] ?? 'editor'),
        (string)($entry['request_id'] ?? ''),
        (string)($entry['resource'] ?? ''),
        (string)($entry['table_name'] ?? ''),
        (string)($entry['pk_col'] ?? 'ID'),
        (int)($entry['record_id'] ?? 0),
        (string)($entry['op'] ?? ''),
        (string)($entry['label'] ?? ''),
        $encode($entry['before'] ?? []),
        $encode($entry['after'] ?? []),
        (int)($entry['revert_of'] ?? 0),
        // По умолчанию запись можно отменить: флаг ставят в false только когда
        // в журнале заведомо нет данных для восстановления.
        (array_key_exists('revertable', $entry) ? (bool)$entry['revertable'] : true) ? 1 : 0,
        (string)($entry['ip'] ?? ''),
    ]);
    $id = (int)store_db()->lastInsertId();

    if (random_int(1, 50) === 1) {
        store_history_prune();
    }
    return $id;
}

/** Удаляет самые старые записи сверх лимита (по одной на вставку). */
function store_history_prune(): void
{
    $count = (int)store_db()->query('SELECT COUNT(*) FROM db_history')->fetchColumn();
    if ($count <= STORE_HISTORY_KEEP + 500) {
        return;
    }
    store_db()->exec('DELETE FROM db_history WHERE id IN (
        SELECT id FROM db_history ORDER BY id DESC LIMIT -1 OFFSET ' . STORE_HISTORY_KEEP . '
    )');
}

/**
 * Выборка истории с фильтрами и постраничной навигацией.
 *
 * @param array{q?:string, resource?:string, op?:string, source?:string,
 *              actor_role?:string, request_id?:string, state?:string} $filters
 * @return array{rows:list<array>, total:int}
 */
function store_history_list(array $filters, int $limit, int $offset): array
{
    $where = [];
    $params = [];
    foreach (['resource', 'op', 'source', 'actor_role', 'request_id'] as $field) {
        $value = trim((string)($filters[$field] ?? ''));
        if ($value === '') {
            continue;
        }
        $where[] = $field . ' = ?';
        $params[] = $value;
    }
    $state = (string)($filters['state'] ?? '');
    if ($state === 'revertible') {
        $where[] = "reverted_at = '' AND revertable = 1";
    } elseif ($state === 'reverted') {
        $where[] = "reverted_at <> ''";
    }
    $q = trim((string)($filters['q'] ?? ''));
    if ($q !== '') {
        $like = '%' . str_replace(['\\', '%', '_'], ['\\\\', '\\%', '\\_'], $q) . '%';
        $where[] = "(label LIKE ? ESCAPE '\\' OR resource LIKE ? ESCAPE '\\'"
            . " OR actor_name LIKE ? ESCAPE '\\' OR actor_id LIKE ? ESCAPE '\\'"
            . " OR request_id LIKE ? ESCAPE '\\' OR table_name LIKE ? ESCAPE '\\'"
            . " OR CAST(record_id AS TEXT) = ?)";
        array_push($params, $like, $like, $like, $like, $like, $like, $q);
    }
    $sqlWhere = $where ? (' WHERE ' . implode(' AND ', $where)) : '';
    $pdo = store_db();

    $stmt = $pdo->prepare('SELECT COUNT(*) FROM db_history' . $sqlWhere);
    $stmt->execute($params);
    $total = (int)$stmt->fetchColumn();

    $stmt = $pdo->prepare('SELECT * FROM db_history' . $sqlWhere . ' ORDER BY id DESC LIMIT ? OFFSET ?');
    $i = 1;
    foreach ($params as $param) {
        $stmt->bindValue($i++, $param);
    }
    $stmt->bindValue($i++, max(1, $limit), PDO::PARAM_INT);
    $stmt->bindValue($i, max(0, $offset), PDO::PARAM_INT);
    $stmt->execute();

    $rows = [];
    foreach ($stmt->fetchAll() as $row) {
        $rows[] = store_history_row($row);
    }
    return ['rows' => $rows, 'total' => $total];
}

/** @return array<string, mixed> */
function store_history_row(array $row): array
{
    $before = json_decode((string)$row['before'], true);
    $after = json_decode((string)$row['after'], true);
    return [
        'id' => (int)$row['id'],
        'at' => (string)$row['at'],
        'actor_role' => (string)$row['actor_role'],
        'actor_id' => (string)$row['actor_id'],
        'actor_name' => (string)$row['actor_name'],
        'approved_by' => (string)$row['approved_by'],
        'source' => (string)$row['source'],
        'request_id' => (string)$row['request_id'],
        'resource' => (string)$row['resource'],
        'table_name' => (string)$row['table_name'],
        'pk_col' => (string)$row['pk_col'],
        'record_id' => (int)$row['record_id'],
        'op' => (string)$row['op'],
        'label' => (string)$row['label'],
        'before' => is_array($before) ? $before : [],
        'after' => is_array($after) ? $after : [],
        'revert_of' => (int)$row['revert_of'],
        'reverted_at' => (string)$row['reverted_at'],
        'reverted_by' => (int)$row['reverted_by'],
        'revertable' => (int)$row['revertable'] === 1,
        'ip' => (string)$row['ip'],
    ];
}

/** @return array<string, mixed>|null */
function store_history_get(int $id): ?array
{
    $stmt = store_db()->prepare('SELECT * FROM db_history WHERE id = ? LIMIT 1');
    $stmt->execute([$id]);
    $row = $stmt->fetch();
    return is_array($row) ? store_history_row($row) : null;
}

/** Помечает изменение отменённым записью $revertId. */
function store_history_mark_reverted(int $id, int $revertId): void
{
    $stmt = store_db()->prepare('UPDATE db_history SET reverted_at = ?, reverted_by = ? WHERE id = ?');
    $stmt->execute([store_now(), $revertId, $id]);
}

/** Снимает отметку «отменено»: отмена отмены возвращает изменение в силу. */
function store_history_unmark_reverted(int $id): void
{
    $stmt = store_db()->prepare("UPDATE db_history SET reverted_at = '', reverted_by = 0 WHERE id = ?");
    $stmt->execute([$id]);
}

/**
 * Сколько изменений и сколько из них ещё можно отменить.
 * @return array{total:int, revertible:int}
 */
function store_history_counts(): array
{
    $row = store_db()->query(
        "SELECT COUNT(*) AS total, SUM(CASE WHEN reverted_at = '' AND revertable = 1 THEN 1 ELSE 0 END) AS revertible FROM db_history"
    )->fetch();
    return [
        'total' => (int)($row['total'] ?? 0),
        'revertible' => (int)($row['revertible'] ?? 0),
    ];
}

// ── Идемпотентность отправки запросов ────────────────────────────────────────
function store_submit_key_get(string $key): ?string
{
    $stmt = store_db()->prepare('SELECT request_id FROM submit_keys WHERE key = ?');
    $stmt->execute([$key]);
    $id = $stmt->fetchColumn();
    return $id === false ? null : (string)$id;
}

function store_submit_key_put(string $key, string $requestId, string $guestId): void
{
    $stmt = store_db()->prepare(
        'INSERT OR IGNORE INTO submit_keys(key, request_id, guest_id, created_at) VALUES(?, ?, ?, ?)'
    );
    $stmt->execute([$key, $requestId, $guestId, store_now()]);
}

/** Ключи старше недели больше не нужны: черновик за это время уже отправлен или брошен. */
function store_submit_keys_prune(): void
{
    $border = gmdate('Y-m-d\TH:i:s\Z', time() - 7 * 86400);
    $stmt = store_db()->prepare('DELETE FROM submit_keys WHERE created_at < ?');
    $stmt->execute([$border]);
}

// ── Миграция со старого (файлового) хранилища ───────────────────────────────

/**
 * Одноразовый перенос данных из data/*.json и data/change-requests/*.json.
 * Файлы не удаляются: они остаются резервной копией и игнорируются после
 * установки флага migrated_from_json.
 */
function store_import_legacy(PDO $pdo): void
{
    if (store_meta_get('migrated_from_json') === '1') {
        return;
    }

    $dir = dirname(store_path());
    $cfgFile = $dir . '/db-config.json';
    $requestsDir = $dir . '/change-requests';
    $throttleFile = $dir . '/auth-throttle.json';
    $syncCfgFile = $dir . '/db-sync-config.json';

    $hasConfig = is_file($cfgFile);
    $hasSyncCfg = is_file($syncCfgFile);
    $hasRequests = is_dir($requestsDir) && (glob($requestsDir . '/CR-*.json') ?: []);
    $hasThrottle = is_file($throttleFile);

    if (!$hasConfig && !$hasRequests && !$hasThrottle && !$hasSyncCfg) {
        store_meta_set('migrated_from_json', '1');
        return;
    }

    store_tx(function () use ($pdo, $hasConfig, $cfgFile, $hasRequests, $requestsDir, $hasThrottle, $throttleFile, $hasSyncCfg, $syncCfgFile): void {
        $insert = $pdo->prepare(
            'INSERT INTO settings(key, value, updated_at) VALUES(?, ?, ?)
             ON CONFLICT(key) DO UPDATE SET value = excluded.value'
        );
        if ($hasConfig) {
            $cfg = json_decode((string)@file_get_contents($cfgFile), true);
            if (is_array($cfg)) {
                $users = is_array($cfg['guest_users'] ?? null) ? $cfg['guest_users'] : [];
                unset($cfg['guest_users']);
                $now = store_now();
                foreach ($cfg as $key => $value) {
                    $insert->execute([(string)$key, json_encode($value, JSON_UNESCAPED_UNICODE), $now]);
                }
                $guestInsert = $pdo->prepare(
                    'INSERT OR IGNORE INTO guest_users(id, login, name, enabled, pages, password_hash, session_version, created_at, updated_at, last_login_at)
                     VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?)'
                );
                foreach ($users as $user) {
                    if (!is_array($user) || (string)($user['id'] ?? '') === '') {
                        continue;
                    }
                    $guestInsert->execute([
                        (string)$user['id'],
                        strtolower((string)($user['login'] ?? '')),
                        (string)($user['name'] ?? ''),
                        !empty($user['enabled']) ? 1 : 0,
                        json_encode(array_values((array)($user['pages'] ?? [])), JSON_UNESCAPED_UNICODE),
                        (string)($user['passwordHash'] ?? ''),
                        max(1, (int)($user['sessionVersion'] ?? 1)),
                        (string)($user['createdAt'] ?? ''),
                        (string)($user['updatedAt'] ?? ''),
                        (string)($user['lastLoginAt'] ?? ''),
                    ]);
                }
            }
        }

        if ($hasRequests) {
            $insert = $pdo->prepare(
                'INSERT OR IGNORE INTO change_requests(id, status, guest_id, guest_login, nickname, message, created_at, updated_at, payload)
                 VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?)'
            );
            foreach (glob($requestsDir . '/CR-*.json') ?: [] as $file) {
                $req = json_decode((string)@file_get_contents($file), true);
                if (!is_array($req) || (string)($req['id'] ?? '') === '') {
                    continue;
                }
                $author = is_array($req['author'] ?? null) ? $req['author'] : [];
                $insert->execute([
                    (string)$req['id'],
                    (string)($req['status'] ?? 'pending'),
                    (string)($author['guestId'] ?? ''),
                    (string)($author['guestLogin'] ?? ''),
                    (string)($author['nickname'] ?? ''),
                    (string)($req['message'] ?? ''),
                    (string)($req['createdAt'] ?? store_now()),
                    (string)($req['updatedAt'] ?? ($req['createdAt'] ?? store_now())),
                    json_encode($req, JSON_UNESCAPED_UNICODE),
                ]);
            }
        }

        if ($hasSyncCfg) {
            $sync = json_decode((string)@file_get_contents($syncCfgFile), true);
            if (is_array($sync)) {
                $insert->execute(['sync_config', json_encode($sync, JSON_UNESCAPED_UNICODE), store_now()]);
            }
        }

        if ($hasThrottle) {
            $map = json_decode((string)@file_get_contents($throttleFile), true);
            if (is_array($map)) {
                $insert = $pdo->prepare(
                    'INSERT OR REPLACE INTO auth_throttle(key, count, first_at, until_at) VALUES(?, ?, ?, ?)'
                );
                foreach ($map as $key => $row) {
                    if (!is_array($row)) {
                        continue;
                    }
                    $insert->execute([
                        (string)$key,
                        (int)($row['n'] ?? $row['count'] ?? 0),
                        (int)($row['first'] ?? 0),
                        (int)($row['until'] ?? 0),
                    ]);
                }
            }
        }

    });

    store_meta_set('migrated_from_json', '1');
    store_meta_set('migrated_at', store_now());
}
