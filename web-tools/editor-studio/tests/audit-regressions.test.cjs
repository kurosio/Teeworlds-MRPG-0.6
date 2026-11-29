'use strict';

/**
 * tests/audit-regressions.test.cjs — регрессионные проверки по итогам аудита:
 *  - отсутствие невалидных CSS-токенов/классов, смешанных кавычек и битых вызовов UI;
 *  - корректный перевод новых и исправленных шаблонов `{0}` в RU и обратный откат в EN;
 *  - безопасный teardown таймеров ChangeMarkers при закрытии окна;
 *  - совместимость TestMysqli + api/db-resources.php и api/db.php lookup ACL в PHP-WASM.
 */

const { test } = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const { JSDOM } = require('jsdom');

const ROOT = path.join(__dirname, '..');
const read = (rel) => fs.readFileSync(path.join(ROOT, rel), 'utf8');

let loadNodeRuntime = null;
let PHP = null;
try {
  ({ loadNodeRuntime } = require('@php-wasm/node'));
  ({ PHP } = require('@php-wasm/universal'));
} catch {
  // Опциональные пакеты @php-wasm/node/@php-wasm/universal.
}

test('HTML/CSS/JS контракты: без смешанных кавычек, потерянных токенов и copyToClipboard', () => {
  const htmlFiles = fs.readdirSync(ROOT).filter((f) => f.endsWith('.html'));
  const jsFiles = fs.readdirSync(path.join(ROOT, 'editor-core')).filter((f) => f.endsWith('.js')).map((f) => `editor-core/${f}`);
  for (const rel of [...htmlFiles, ...jsFiles]) {
    const src = read(rel);
    assert.ok(!/“[^”\n]*»/.test(src), `${rel}: не должно оставаться смешанных кавычек “...»`);
    assert.ok(!src.includes('--editor-primary-soft'), `${rel}: неопределённая переменная --editor-primary-soft`);
    assert.ok(!src.includes('editor-section-divider'), `${rel}: неопределённый класс editor-section-divider`);
    assert.ok(!src.includes('copyToClipboard'), `${rel}: устаревший вызов copyToClipboard (нужно EditorCore.Page.copyText)`);
  }

  const questsHtml = read('quests-editor.html');
  assert.ok(questsHtml.includes('EditorCore.Page.copyText('), 'quests-editor.html должен копировать через EditorCore.Page.copyText');

  const dungeonsHtml = read('dungeons-editor.html');
  assert.ok(!/sec cooldown\./.test(dungeonsHtml), 'dungeons-editor.html не должен путать TimeLimit с cooldown');

  const sshHtml = read('ssh-servers.html');
  assert.ok(!/\blet busy\b/.test(sshHtml), 'ssh-servers.html не должен содержать неиспользуемую переменную busy');

  const tailwindCss = read('editor-core/tailwind.css');
  for (const cls of ['.mr-auto', '.pt-1', '.text-green-600', '.text-red-500']) {
    assert.ok(tailwindCss.includes(cls), `editor-core/tailwind.css должен включать ${cls}`);
  }
});

test('ChangeMarkers teardown: запланированный refreshNow не падает после window.close()', async () => {
  const dom = new JSDOM('<!DOCTYPE html><body><div data-resource="items" data-id="1"></div></body>', {
    url: 'https://studio.test/items-editor.html',
    runScripts: 'outside-only',
  });
  const uncaught = [];
  const onErr = (err) => uncaught.push(err);
  process.on('uncaughtException', onErr);
  try {
    dom.window.requestAnimationFrame = (cb) => dom.window.setTimeout(cb, 20);
    dom.window.eval(read('editor-core/change-markers.js'));
    dom.window.EditorCore.ChangeMarkers.setRequest({ id: 'r1', operations: [] });
    // Закрываем окно до срабатывания запланированного refreshNow()
    dom.window.close();
    await new Promise((resolve) => setTimeout(resolve, 60));
    assert.deepEqual(uncaught, [], 'таймер ChangeMarkers не должен падать после teardown');
  } finally {
    process.off('uncaughtException', onErr);
  }
});

test('I18n переводит новые и составные шаблоны {0} на русский и возвращает английский', () => {
  const dom = new JSDOM('<!DOCTYPE html><body></body>', {
    url: 'https://studio.test/quests-editor.html',
    runScripts: 'outside-only',
  });
  try {
    const w = dom.window;
    w.EditorCoreLocalization = {};
    w.eval(read('localization/index.js'));
    for (const f of w.EditorCoreLocalization.files) {
      w.eval(read(`localization/${f}`));
    }
    w.eval(read('editor-core/i18n.js'));

    const samples = [
      'ID 7 · Expires: 2026-12-31',
      'ID 7 · Next: #8',
      'Quest: Dragon Hunt',
      'Step 2 of 5',
      'Steps: 5',
      'Shown: 10 of 42',
      'Under review: 2; total requests: 9',
      'No requests under review; total requests: 9',
      'Request updated: version 3',
      'Request applied: 2 operations, skipped 1',
      'Data to delete (4 fields)',
      '5 server(s)',
      'Run server update over SSH on 3 server(s)?',
      'Link ignored: «A» → «B» are different events (+2 more).',
      'Event: OnStart (on_start) — its steps never link outside this event',
      'Remove field from operation',
      'Dungeon #4 — Forest',
      'Limit: 600 sec.',
      'show (350 chars)',
      'Fields: Name, Price',
      '· sent 2026-11-27',
      'Could not verify against the current database: connection refused',
      'Expires',
      'Limits',
      'Next: #8',
      'Change in request req_1 — awaiting administrator review',
      'Editing request',
      'intro ⚠ other event',
    ];

    const nodes = samples.map((text) => {
      const span = w.document.createElement('span');
      span.textContent = text;
      w.document.body.appendChild(span);
      return [text, span];
    });

    w.EditorCore.I18n.set('ru', { force: true });
    for (const [en, span] of nodes) {
      assert.ok(/[А-Яа-яЁё]/.test(span.textContent), `ожидался русский перевод для "${en}", получено "${span.textContent}"`);
      assert.ok(!/\b(?:updated|total requests|skipped|server\(s\)|step\(s\)|different events|sec cooldown|chars|other event|awaiting administrator)\b/i.test(span.textContent),
        `в русском переводе "${en}" остались непереведённые английские фрагменты: "${span.textContent}"`);
    }

    w.EditorCore.I18n.set('en');
    for (const [en, span] of nodes) {
      assert.equal(span.textContent, en);
    }
  } finally {
    dom.window.close();
  }
});

test('PHP-WASM: crud_update_plan + api/db.php lookup ACL для quest_boards/scenarios/dungeons', { skip: !PHP ? '@php-wasm/node не установлен' : false }, async () => {
  const rtId = await loadNodeRuntime('8.3', { emscriptenOptions: { processId: 1 } });
  const php = new PHP(rtId);
  try {
    php.mkdir('/studio');
    php.mkdir('/studio/api');
    php.mkdir('/studio/data');
    php.mkdir('/studio/editor-core');
    for (const f of fs.readdirSync(path.join(ROOT, 'api'))) {
      if (f.endsWith('.php')) php.writeFile(`/studio/api/${f}`, read(`api/${f}`));
    }
    php.writeFile('/studio/editor-core/reference-schema.json', read('editor-core/reference-schema.json'));
    php.writeFile('/studio/api/db-smoke.php', `<?php
require_once '/studio/api/db-resources.php';
require_once '/studio/api/ai-lib.php';
$pdo = new PDO('sqlite::memory:');
$pdo->setAttribute(PDO::ATTR_ERRMODE, PDO::ERRMODE_EXCEPTION);
$pdo->exec('CREATE TABLE tw_quest_boards (ID INTEGER PRIMARY KEY AUTOINCREMENT, Name TEXT, WorldID INTEGER, PosX INTEGER, PosY INTEGER)');
$pdo->exec("INSERT INTO tw_quest_boards (Name, WorldID, PosX, PosY) VALUES ('Town Board', 0, 100, 200)");
$stmt = $pdo->query('SELECT * FROM tw_quest_boards WHERE ID = 1');
$row = $stmt->fetch(PDO::FETCH_ASSOC);
$plan = crud_update_plan($row, ['Name' => 'Town Board v2', 'WorldID' => 0], []);
$tabs = ai_lookup_tabs();
echo json_encode([
  'ok' => $plan !== null && $plan['data'] === ['Name' => 'Town Board v2'] && $plan['before'] === ['Name' => 'Town Board'],
  'quests_has_scenarios' => in_array('scenarios', $tabs['quests'], true),
  'quests_has_boards' => in_array('quest_boards', $tabs['quests'], true),
  'bots_has_dungeons' => in_array('dungeons', $tabs['bots'], true),
]);
`);
    const { text } = await php.run({ scriptPath: '/studio/api/db-smoke.php' });
    const res = JSON.parse(text);
    assert.deepEqual(res, {
      ok: true,
      quests_has_scenarios: true,
      quests_has_boards: true,
      bots_has_dungeons: true,
    });
  } finally {
    try { php.exit(0); } catch {}
  }
});

test('localization/lang_ru.js не содержит дублирующихся ключей в strings и plurals', () => {
  const src = read('localization/lang_ru.js');
  for (const section of ['plurals', 'strings']) {
    const start = src.indexOf(`${section}: {`);
    assert.ok(start !== -1, `не найден блок ${section}`);
    const end = section === 'plurals' ? src.indexOf('strings: {', start) : src.length;
    const block = src.slice(start, end);
    const seen = new Map();
    const dups = [];
    for (const m of block.matchAll(/^\s+"((?:[^"\\]|\\.)+)"\s*:/gm)) {
      const key = JSON.parse(`"${m[1]}"`);
      if (seen.has(key)) dups.push(key);
      seen.set(key, true);
    }
    assert.deepEqual(dups, [], `дублирующиеся ключи в lang_ru.js (${section}): ${dups.join(', ')}`);
  }
});

test('PHP-WASM: api/map-datafile.php даёт идентичный разбор main.map для map-edit.php и ai-lib.php', { skip: !PHP ? '@php-wasm/node не установлен' : false }, async () => {
  const mainMapPath = path.resolve(ROOT, '../../maps/main.map');
  assert.ok(fs.existsSync(mainMapPath), `не найдена карта ${mainMapPath}`);
  const rtId = await loadNodeRuntime('8.3', { emscriptenOptions: { processId: 1 } });
  const php = new PHP(rtId);
  try {
    php.mkdir('/studio');
    php.mkdir('/studio/api');
    php.mkdir('/studio/maps');
    for (const f of fs.readdirSync(path.join(ROOT, 'api'))) {
      if (f.endsWith('.php')) php.writeFile(`/studio/api/${f}`, read(`api/${f}`));
    }
    php.writeFile('/studio/maps/main.map', fs.readFileSync(mainMapPath));
    php.writeFile('/studio/api/map-datafile-smoke.php', `<?php
require_once '/studio/api/map-datafile.php';
require_once '/studio/api/ai-lib.php';
$bytes = file_get_contents('/studio/maps/main.map');
$edit = ddnet_parse_datafile($bytes, 50331648, 512 * 1024 * 1024, true);
$ai = ai_map_parse_datafile($bytes, false, 0, 0);
echo json_encode([
  'same_width' => ($edit['game']['width'] ?? null) === ($ai['width_tiles'] ?? -1),
  'same_height' => ($edit['game']['height'] ?? null) === ($ai['height_tiles'] ?? -1),
  'same_switch' => ($edit['switch'] !== null) === (($ai['switch_layer'] ?? null) !== null),
  'has_hashes' => !empty($edit['types_hash']) && !empty($edit['raw_hashes']),
  'blocks_traversal' => ddnet_map_resolve('/studio/maps', '../api/db-core.php') === null,
  'allows_valid' => ddnet_map_resolve('/studio/maps', 'main.map') === '/studio/maps/main.map',
]);
`);
    const { text } = await php.run({ scriptPath: '/studio/api/map-datafile-smoke.php' });
    assert.deepEqual(JSON.parse(text), {
      same_width: true,
      same_height: true,
      same_switch: true,
      has_hashes: true,
      blocks_traversal: true,
      allows_valid: true,
    });
  } finally {
    try { php.exit(0); } catch {}
  }
});

test('EditorCore.DB + редакторские HTML: WorldID=0, DeepLink, защита от double-submit и экранирование', async (t) => {
  const dom = new JSDOM(`<!doctype html><html><body>
    <select id="sel-world" data-datasource="worlds" data-current-value="0"><option value="">—</option><option value="0">0: Tutorilishe</option></select>
    <select id="sel-item" data-datasource="items" data-current-value="0"><option value="">—</option></select>
  </body></html>`, { url: 'https://studio.test/worlds-editor.html', runScripts: 'outside-only' });
  t.after(() => dom.window.close());
  const w = dom.window;
  w.eval(read('editor-core/utils.js'));
  w.eval(read('editor-core/db.js'));
  w.EditorCore.Http = {
    json: async (url) => {
      if (String(url).includes('source=worlds')) {
        return { ok: true, data: { ok: true, items: [{ value: 0, label: 'Tutorilishe' }, { value: 1, label: 'Gridania' }], has_more: false } };
      }
      return { ok: true, data: { ok: true, items: [{ value: 5, label: 'Sword' }], has_more: false } };
    },
  };

  await w.EditorCore.DB.init(w.document);
  assert.equal(w.document.getElementById('sel-world').value, '0');
  assert.equal(w.document.getElementById('sel-item').value, '');

  const worldsHtml = read('worlds-editor.html');
  assert.match(worldsHtml, /RequiredLevel[^\n]*min:\s*0/);
  assert.match(read('aethers-editor.html'), /row\?\.WorldID != null && row\?\.WorldID !== '' && Number\(row\.WorldID\) === world/);
  assert.match(read('bots-npc-editor.html'), /state\.saving/);
  assert.match(read('mobs-editor.html'), /STATE\.saving/);
  assert.match(read('crafts-editor.html'), /DeepLink\.resolveRow/);
  assert.match(read('warehouse-editor.html'), /DeepLink\.resolveRow/);
  assert.match(read('vouchers-editor.html'), /DeepLink\.resolveRow/);
  assert.match(read('settings.html'), /formBaseline = formSnapshot\(\)/);
  assert.match(read('settings.html'), /pushToServer\(p\);[\s\S]*?formWrite\(p\)/);
  assert.match(read('quests-editor.html'), /Page\.confirmDiscard\(isDirty\)/);
  assert.match(read('scenario-editor.html'), /applyBlueprintBlock[\s\S]*?positions/);
  assert.match(read('editor-core/blueprint-view.js'), /findCommentEl\(/);
});

test('PHP-WASM + SQL: db-sync whitelist/ID=0, quest_board_links уникальность, примеры сценариев, MCP/REST и latin1=0', { skip: !PHP ? '@php-wasm/node не установлен' : false }, async () => {
  const sql = fs.readFileSync(path.resolve(ROOT, '../../mrpg_shared.sql'), 'utf8');
  assert.equal(/CHARSET=latin1/.test(sql), false, 'mrpg_shared.sql не должен содержать таблиц с CHARSET=latin1');
  assert.match(sql, /ALTER TABLE `tw_quests_board_list`[\s\S]*?ADD UNIQUE KEY `[^`]+` \(`QuestID`\)/);

  const tailwindCfg = read('tailwind.config.cjs');
  assert.ok(tailwindCfg.includes('./ai/**/*.php') && tailwindCfg.includes('./tools/**/*.html'));

  const mcpSrc = read('api/mcp.php');
  const aiLibSrc = read('api/ai-lib.php');
  assert.equal(mcpSrc.includes('Equip sword'), false);
  assert.match(mcpSrc, /Equip hammer/);
  assert.match(mcpSrc, /ai_cr_submit/);
  assert.match(aiLibSrc, /CR_GLOBAL_PENDING_MAX/);
  assert.match(mcpSrc, /invalid_idempotency_key/);
  assert.match(mcpSrc, /'graph' => \$graph/);

  const rtId = await loadNodeRuntime('8.3', { emscriptenOptions: { processId: 1 } });
  const php = new PHP(rtId);
  try {
    php.mkdir('/studio');
    php.mkdir('/studio/api');
    php.mkdir('/studio/editor-core');
    php.writeFile('/studio/editor-core/reference-schema.json', read('editor-core/reference-schema.json'));
    for (const f of fs.readdirSync(path.join(ROOT, 'api'))) {
      if (f.endsWith('.php')) php.writeFile(`/studio/api/${f}`, read(`api/${f}`));
    }
    php.writeFile('/studio/api/batch3-smoke.php', `<?php
$_GET['action'] = 'list_profiles';
require_once '/studio/api/db-resources.php';
require_once '/studio/api/ai-schema.php';
require_once '/studio/api/ai-lib.php';
require_once '/studio/api/scenario-files.php';
require_once '/studio/api/change-requests-lib.php';

// Выгружаем только функции db-sync.php без выполнения HTTP-роутера в конце файла.
$syncSrc = file_get_contents('/studio/api/db-sync.php');
$syncCut = strpos($syncSrc, 'map_sync_marker_unused');
$routerPos = strpos($syncSrc, '// ── Router');
$syncHead = substr($syncSrc, 0, $routerPos);
$syncHead = preg_replace('/^<\\?php\\s*/', '', $syncHead);
$syncHead = str_replace(['declare(strict_types=1);', 'bootstrap_editor_api(true);'], '', $syncHead);
eval($syncHead);

$wl = get_resource_whitelist();
$res = editor_resources();
$sameKeys = array_keys($wl) === array_keys($res);

$errWorldZero = validate_operation(['action' => 'update', 'resource' => 'worlds', 'id' => 0, 'data' => ['Name' => 'Tutorilishe']], $wl);
$errItemZero = validate_operation(['action' => 'update', 'resource' => 'items', 'id' => 0, 'data' => ['Name' => 'Bad']], $wl);

$scExample = ai_schema_examples()['scenarios']['create']['data']['content'];
$scRes = scenario_validate_content($scExample);

$dupLinksVal = ai_validate_operations(null, [
  ['action' => 'create', 'resource' => 'quest_board_links', 'tempId' => 2000000001, 'data' => ['QuestID' => 40, 'DailyBoardID' => 1]],
  ['action' => 'create', 'resource' => 'quest_board_links', 'tempId' => 2000000002, 'data' => ['QuestID' => 40, 'DailyBoardID' => 2]],
], EDITOR_ROLE_ADMIN);
$dupErrCodes = array_column($dupLinksVal['errors'], 'code');

echo json_encode([
  'same_keys' => $sameKeys,
  'err_world_zero' => $errWorldZero,
  'err_item_zero_is_null' => $errItemZero === null,
  'sc_example_errors' => $scRes['errors'],
  'sc_example_warnings' => $scRes['warnings'],
  'dup_link_detected' => in_array('duplicate_unique_key', $dupErrCodes, true),
  'dup_errors' => $dupLinksVal['errors'],
]);
`);
    const { text, stderr } = await php.run({ scriptPath: '/studio/api/batch3-smoke.php' });
    let parsed;
    try {
      parsed = JSON.parse(text);
    } catch (err) {
      assert.fail(`PHP parse error: ${err.message}\nSTDOUT:\n${text}\nSTDERR:\n${stderr}`);
    }
    assert.deepEqual(parsed, {
      same_keys: true,
      err_world_zero: null,
      err_item_zero_is_null: false,
      sc_example_errors: [],
      sc_example_warnings: [],
      dup_link_detected: true,
      dup_errors: parsed.dup_errors.filter((e) => e.code === 'duplicate_unique_key'),
    });
  } finally {
    try { php.exit(0); } catch {}
  }
});

test('PHP-WASM: editor_release_session_lock + batched information_schema fetch_schema()', { skip: !PHP ? '@php-wasm/node не установлен' : false }, async () => {
  const rtId = await loadNodeRuntime('8.3', { emscriptenOptions: { processId: 1 } });
  const php = new PHP(rtId);
  try {
    php.mkdir('/studio');
    php.mkdir('/studio/api');
    for (const f of fs.readdirSync(path.join(ROOT, 'api'))) {
      if (f.endsWith('.php')) php.writeFile(`/studio/api/${f}`, read(`api/${f}`));
    }
    php.writeFile('/studio/api/perf-opt-smoke.php', `<?php
putenv('EDITOR_STUDIO_TEST=1');
require_once '/studio/api/db-core.php';
require_once '/studio/api/db-history-lib.php';

// Mock closed/released session state (simulates session_write_close() in web SAPI via EDITOR_SESSION_RELEASED)
// and verify all helpers continue reading $_SESSION via editor_session_is_loaded().
$GLOBALS['EDITOR_SESSION_RELEASED'] = true;
$_SESSION = [
  'editor_studio_auth' => true,
  'editor_studio_user' => 'ops-admin',
  'editor_studio_csrf' => str_repeat('a', 64),
];
$loadedFlag = editor_session_is_loaded();
$histBefore = db_history_actor();
editor_release_session_lock(); // no-op in CLI/test mode, preserves $_SESSION reads
$histAfter = db_history_actor();
$csrf = editor_csrf_token();

// Guest session view (after lock release)
$guestCfg = ['editor_user' => 'admin', 'guest_enabled' => true, 'guest_users' => [['id' => 'g42000001', 'login' => 'guest01', 'name' => 'G', 'enabled' => true, 'pages' => ['items']]]];
$guestAcct = guest_user_by_id($guestCfg, 'g42000001');
$_SESSION = [
  'editor_studio_guest' => true,
  'editor_studio_guest_user' => 'g42000001',
  'editor_studio_guest_key' => str_repeat('b', 48),
  'editor_studio_guest_epoch' => guest_user_epoch($guestAcct),
];
$guestSess = editor_guest_user($guestCfg);
$roleGuest = editor_session_role($guestCfg);

// Extract fetch_schema() from db-sync.php without booting HTTP router
$syncSrc = file_get_contents('/studio/api/db-sync.php');
$routerPos = strpos($syncSrc, '// ── Router');
$syncHead = substr($syncSrc, 0, $routerPos);
$syncHead = preg_replace('/^<\\?php\\s*/', '', $syncHead);
$syncHead = str_replace(['declare(strict_types=1);', 'bootstrap_editor_api(true);', 'mysqli $mysqli'], ['', '', '$mysqli'], $syncHead);
eval($syncHead);

class FakeSyncResult {
  private array $rows;
  private int $idx = 0;
  public function __construct(array $rows) { $this->rows = $rows; }
  public function fetch_assoc(): ?array { return $this->rows[$this->idx++] ?? null; }
  public function fetch_array(int $mode = 0): ?array {
    $r = $this->rows[$this->idx++] ?? null;
    if ($r === null) return null;
    return $mode === MYSQLI_NUM ? array_values($r) : $r;
  }
  public function free(): void {}
}
class FakeSyncMysqli {
  public array $queries = [];
  private bool $failInfoSchema;
  public function __construct(bool $failInfoSchema = false) { $this->failInfoSchema = $failInfoSchema; }
  public function query(string $sql) {
    $this->queries[] = $sql;
    if (str_contains($sql, 'information_schema.COLUMNS')) {
      if ($this->failInfoSchema) return false;
      return new FakeSyncResult([
        ['tbl' => 'tw_items_list', 'col' => 'ID', 'col_type' => 'int(11)', 'nullable' => 'NO', 'col_default' => null, 'col_key' => 'PRI', 'extra' => 'auto_increment'],
        ['tbl' => 'tw_items_list', 'col' => 'Name', 'col_type' => 'varchar(64)', 'nullable' => 'NO', 'col_default' => '', 'col_key' => '', 'extra' => ''],
        ['tbl' => 'tw_worlds', 'col' => 'ID', 'col_type' => 'int(11)', 'nullable' => 'NO', 'col_default' => null, 'col_key' => 'PRI', 'extra' => ''],
      ]);
    }
    if (str_contains($sql, 'information_schema.STATISTICS')) {
      return new FakeSyncResult([
        ['tbl' => 'tw_items_list', 'col' => 'ID'],
        ['tbl' => 'tw_worlds', 'col' => 'ID'],
      ]);
    }
    if (str_starts_with($sql, 'SHOW FULL TABLES')) {
      return new FakeSyncResult([['tw_fallback', 'BASE TABLE']]);
    }
    if (str_starts_with($sql, 'SHOW COLUMNS')) {
      return new FakeSyncResult([['Field' => 'ID', 'Type' => 'int(11)', 'Null' => 'NO', 'Key' => 'PRI', 'Default' => null, 'Extra' => 'auto_increment']]);
    }
    if (str_starts_with($sql, 'SHOW INDEX')) {
      return new FakeSyncResult([['Column_name' => 'ID']]);
    }
    return false;
  }
  public function real_escape_string(string $s): string { return addslashes($s); }
}

$fastDb = new FakeSyncMysqli(false);
$fastSchema = fetch_schema($fastDb);
$fallbackDb = new FakeSyncMysqli(true);
$fallbackSchema = fetch_schema($fallbackDb);

echo json_encode([
  'loaded' => $loadedFlag,
  'hist_same' => $histBefore === $histAfter && $histAfter['id'] === 'ops-admin',
  'hist_actor_id' => $histAfter['id'],
  'csrf_ok' => strlen($csrf) === 64,
  'guest_id' => $guestSess['id'] ?? null,
  'role_guest' => $roleGuest,
  'fast_query_count' => count($fastDb->queries),
  'fast_tables' => array_keys($fastSchema),
  'fast_pk' => $fastSchema['tw_items_list']['pk'] ?? [],
  'fast_col_extra' => $fastSchema['tw_items_list']['columns']['ID']['extra'] ?? '',
  'fallback_tables' => array_keys($fallbackSchema),
]);
`);
    const { text, stderr } = await php.run({ scriptPath: '/studio/api/perf-opt-smoke.php' });
    let parsed;
    try {
      parsed = JSON.parse(text);
    } catch (err) {
      assert.fail(`PHP parse error: ${err.message}\nSTDOUT:\n${text}\nSTDERR:\n${stderr}`);
    }
    assert.deepEqual(parsed, {
      loaded: true,
      hist_same: true,
      hist_actor_id: 'ops-admin',
      csrf_ok: true,
      guest_id: 'g42000001',
      role_guest: 'guest',
      fast_query_count: 2,
      fast_tables: ['tw_items_list', 'tw_worlds'],
      fast_pk: ['ID'],
      fast_col_extra: 'auto_increment',
      fallback_tables: ['tw_fallback'],
    });
  } finally {
    try { php.exit(0); } catch {}
  }
});

test('cross-iframe shared request cache isolates data via JSON, respects shell flag and clears cleanly', async () => {
  const utilsSrc = read('editor-core/utils.js');
  const shellTop = { __editorStudioShell: true };
  const makeFrame = (topObj) => {
    const win = { top: topObj };
    win.window = win;
    const ctx = vm.createContext({ window: win, console, Date, Map, Set, Promise, JSON });
    vm.runInContext(utilsSrc, ctx);
    return win;
  };

  // Two editor iframes under the studio shell share cached results via window.top
  const frameA = makeFrame(shellTop);
  const frameB = makeFrame(shellTop);
  let fetchCount = 0;
  const cacheA = frameA.EditorCore.utils.createRequestCache({ ttl: 60000, sharedKey: 'db:lookup' });
  const cacheB = frameB.EditorCore.utils.createRequestCache({ ttl: 60000, sharedKey: 'db:lookup' });

  const resA = await cacheA.load('items:1', async () => {
    fetchCount++;
    return { ok: true, items: [{ value: '1', label: 'Sword' }] };
  }, { shouldCache: (r) => !!r?.ok });
  assert.equal(fetchCount, 1);

  // Frame B gets a fresh parsed clone (mutating resA does not corrupt frame B's cached read)
  resA.items[0].label = 'MutatedInFrameA';
  const resB = await cacheB.load('items:1', async () => {
    fetchCount++;
    return { ok: true, items: [{ value: '1', label: 'Refetched' }] };
  }, { shouldCache: (r) => !!r?.ok });
  assert.equal(fetchCount, 1);
  assert.equal(resB.items[0].label, 'Sword');

  // clearSharedCaches invalidates both frame-local and shared top store
  frameA.EditorCore.utils.clearSharedCaches();
  await cacheB.load('items:1', async () => {
    fetchCount++;
    return { ok: true, items: [{ value: '1', label: 'Reloaded' }] };
  }, { shouldCache: (r) => !!r?.ok });
  assert.equal(fetchCount, 2);

  // Without __editorStudioShell on top, shared store is never written to window.top
  const foreignTop = {};
  const standalone = makeFrame(foreignTop);
  const standaloneCache = standalone.EditorCore.utils.createRequestCache({ ttl: 60000, sharedKey: 'db:lookup' });
  await standaloneCache.load('k', async () => ({ ok: true }));
  assert.equal(foreignTop.__editorSharedCacheStore, undefined);
});

test('EditorCore.DB.init loads distinct datasources concurrently and honors ensureCurrentOption signal', async (t) => {
  const dom = new JSDOM(`<!doctype html><html><body>
    <form id="f">
      <select id="s1" data-datasource="items" data-current-value="5"></select>
      <select id="s2" data-datasource="worlds" data-current-value="0"></select>
    </form>
  </body></html>`, { url: 'https://studio.test/quests-editor.html', runScripts: 'outside-only' });
  t.after(() => dom.window.close());
  const w = dom.window;
  w.eval(read('editor-core/utils.js'));
  w.eval(read('editor-core/db.js'));

  const inFlight = [];
  let releaseItems;
  let releaseWorlds;
  w.EditorCore.Http = {
    json: (url) => {
      inFlight.push(String(url));
      if (String(url).includes('source=items')) {
        return new Promise((resolve) => {
          releaseItems = () => resolve({ ok: true, data: { ok: true, items: [{ value: '5', label: 'Potion' }], has_more: false } });
        });
      }
      return new Promise((resolve) => {
        releaseWorlds = () => resolve({ ok: true, data: { ok: true, items: [{ value: '0', label: 'Main' }], has_more: false } });
      });
    },
  };

  const initPromise = w.EditorCore.DB.init(w.document.getElementById('f'));
  // Wait one microtask tick: both datasources must already be started in parallel without waiting for items to settle.
  await Promise.resolve();
  await Promise.resolve();
  assert.equal(inFlight.length >= 2, true, `expected concurrent datasource loads, got ${inFlight.length}`);
  releaseWorlds();
  releaseItems();
  await initPromise;
  assert.equal(w.document.getElementById('s1').value, '5');
  assert.equal(w.document.getElementById('s2').value, '0');
});

test('DbEditorRuntime: in-place selection preserves focus, local search fast-path & forceServer refresh + BlueprintView drawWires', async (t) => {
  const d = new JSDOM(`<!doctype html><html><body>
    <div id="root">
      <input data-editor-role="search">
      <button data-editor-role="search-clear" type="button"></button>
      <button data-editor-role="refresh" type="button"></button>
      <button data-editor-role="new" type="button"></button>
      <button data-editor-role="save" type="button"></button>
      <button data-editor-role="cancel" type="button"></button>
      <button data-editor-role="delete" type="button"></button>
      <div data-editor-role="title"></div>
      <div data-editor-role="record-meta"></div>
      <div data-editor-role="status"></div>
      <div data-editor-role="list"></div>
      <form data-editor-role="form"></form>
    </div>
  </body></html>`, { url: 'https://studio.test/worlds-editor.html', runScripts: 'outside-only' });
  t.after(() => d.window.close());
  const w = d.window;
  w.eval(read('editor-core/utils.js'));
  w.eval(read('editor-core/validation.js'));
  w.eval(read('editor-core/field-renderer.js'));
  w.eval(read('editor-core/ui-manager.js'));
  w.eval(read('editor-core/form-runtime.js'));
  w.eval(read('editor-core/db-editor-runtime.js'));

  const serverRows = [
    { ID: 1, Name: 'Alpha Town', Path: 'alpha' },
    { ID: 2, Name: 'Beta Forest', Path: 'beta' },
    { ID: 3, Name: 'Gamma Cave', Path: 'gamma' },
  ];
  let listCalls = 0;
  let cacheInvalidated = 0;
  w.EditorCore.DBCrud = {
    invalidateCache: () => { cacheInvalidated++; },
    list: async (_res, opts = {}) => {
      listCalls++;
      const q = String(opts.search || '').toLowerCase();
      const rows = q ? serverRows.filter((r) => r.Name.toLowerCase().includes(q)) : serverRows.slice();
      return { ok: true, rows, has_more: false };
    },
  };

  const root = w.document.getElementById('root');
  const runtime = w.EditorCore.DbEditor.mount(root, {
    resource: 'worlds',
    fields: { Name: { type: 'text', label: 'Name' }, Path: { type: 'text', label: 'Path' } },
    toModel: (r) => ({ Name: r.Name, Path: r.Path }),
    toPayload: (m) => ({ ...m }),
    search: { localMinLength: 2 },
  });
  t.after(() => runtime.destroy());

  await runtime.ready;
  assert.equal(listCalls, 1);

  const listEl = root.querySelector('[data-editor-role="list"]');
  const btn1Before = listEl.querySelector('button[data-id="1"]');
  const btn2Before = listEl.querySelector('button[data-id="2"]');
  assert.equal(btn1Before.getAttribute('role'), 'option');
  assert.equal(btn1Before.getAttribute('aria-selected'), 'true');
  assert.equal(btn2Before.getAttribute('aria-selected'), 'false');

  // ArrowDown inside listbox moves focus & selection in place without replacing button DOM nodes.
  btn1Before.focus();
  btn1Before.dispatchEvent(new w.KeyboardEvent('keydown', { key: 'ArrowDown', bubbles: true }));
  await new Promise((resolve) => setTimeout(resolve, 10));
  assert.equal(w.document.activeElement, btn2Before);
  assert.equal(listEl.querySelector('button[data-id="2"]'), btn2Before, 'selectRow must not rebuild list DOM nodes');
  assert.equal(btn1Before.getAttribute('aria-selected'), 'false');
  assert.equal(btn2Before.getAttribute('aria-selected'), 'true');
  assert.equal(runtime.getModel().Name, 'Beta Forest');

  // Full dataset (has_more=false): even search queries >= localMinLength filter locally with zero extra HTTP requests.
  const searchInput = root.querySelector('[data-editor-role="search"]');
  searchInput.value = 'Gamma';
  await runtime.refresh();
  assert.equal(listCalls, 1, 'local full-list filter must avoid server search round-trip');
  assert.deepEqual(Array.from(listEl.querySelectorAll('button[data-id]')).map((b) => b.dataset.id), ['3']);

  // Clearing search restores all 3 rows cleanly from fullRowsRaw without hitting server.
  searchInput.value = '';
  await runtime.refresh();
  assert.equal(listCalls, 1);
  assert.equal(listEl.querySelectorAll('button[data-id]').length, 3);

  // Refresh button explicitly invalidates DBCrud cache and forces server fetch.
  root.querySelector('[data-editor-role="refresh"]').click();
  await new Promise((resolve) => setTimeout(resolve, 10));
  assert.equal(cacheInvalidated, 1);
  assert.equal(listCalls, 2);

  // BlueprintView drawWires() batches SVG into #bp-wires and wires click delegation works.
  const bpDom = new JSDOM(`<!doctype html><html><body>
    <div id="bp-canvas"><div id="bp-world"><svg id="bp-wires"></svg></div></div>
    <div id="bp-zoom-label"></div><div id="bp-minimap"></div>
  </body></html>`, { url: 'https://studio.test/scenario-editor.html', runScripts: 'outside-only' });
  t.after(() => bpDom.window.close());
  const bw = bpDom.window;
  bw.eval(read('editor-core/blueprint-view.js'));
  const flashed = [];
  const fakeEditor = {
    scenarioData: {
      steps: [
        { id: 's1', components: [{ component_id: 'c1', type: 'message', next_step_id: 's2' }] },
        { id: 's2', components: [{ component_id: 'c2', type: 'message' }] },
      ],
      editor_data: { blueprint: { positions: { s1: { x: 10, y: 20 }, s2: { x: 300, y: 20 } } } },
    },
    getComponentLinks: (comp) => (comp?.next_step_id ? [{ field: 'next_step_id', targetId: comp.next_step_id }] : []),
  };
  const canvas = bw.document.getElementById('bp-canvas');
  const view = new bw.EditorCore.BlueprintView(fakeEditor, canvas);
  const mkNode = (id) => {
    const n = bw.document.createElement('div');
    const hdr = bw.document.createElement('div');
    hdr.className = 'bp-node-header';
    n.appendChild(hdr);
    return n;
  };
  const rowEl = bw.document.createElement('div');
  const pinEl = bw.document.createElement('div');
  rowEl.appendChild(pinEl);
  view.nodeEls.set('s1', mkNode('s1'));
  view.nodeEls.set('s2', mkNode('s2'));
  view.pinOut.set('s1:c1:next_step_id', { row: rowEl, pin: pinEl });
  view.flashNode = (id) => flashed.push(id);
  view.drawWires();
  const hit = view.wires.querySelector('.bp-wire-hit');
  assert.ok(hit, 'explicit wire hit target rendered into #bp-wires');
  hit.dispatchEvent(new bw.MouseEvent('click', { bubbles: true }));
  assert.deepEqual(flashed, ['s2']);
});


