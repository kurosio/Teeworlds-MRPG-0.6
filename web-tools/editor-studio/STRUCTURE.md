# Editor Studio — structure and core

This package contains a **single UI + DB core** and several editors that are connected as
independent pages.

## 1) Project root

- **index.html** — *Editor Studio*: the (responsive) shell switches an iframe to the needed
  editor. The styling of the shell (sidebar, menu item `.studio-item`, header of the work
  area, login screen) is built on the same tokens as the tabs, so moving between the menu and
  an editor does not look like moving to another application.

  The default menu is a **rail**: only the column of icons (~64px) is visible, and the work
  area gets the maximum of space. Hovering with the cursor or focusing with the keyboard
  expands the panel over the work area (`.studio-sidebar.is-open`); when the area is inactive
  it shrinks back to icons. The panel is taken out of the flow (`.studio-sidebar__panel` is
  absolute), so the iframe of the editor is not rebuilt when it expands. A button in the
  header or in the footer of the menu (Ctrl+B, `body.studio-sidebar-pinned`) pins the panel
  open — then it takes space in the layout. On touch devices (no hover) the panel is pinned
  by default, and up to 768px a slide-out menu (`.studio-drawer`) is used. The expanded panel
  holds the filter by name/hint/keywords and the sections "Favorites" (a star on the item) and
  "Recent" — separately for every role, in localStorage. Menu groups collapse by a click on
  the header (the state is also per role; when filtering they are temporarily expanded, in the
  rail they are ignored), and the width of the pinned panel can be dragged by its right edge,
  220–440px (a double click resets it). The `/` key puts the focus into the filter. Quick
  navigation — the command palette **Ctrl+K** (`editor-core/studio-palette.js`): editors and
  shell actions in one list, open tabs first.

  Open editors are **keep-alive tabs**: the list of open tabs is saved per role
  (`studio.tabs.*`) and survives a page reload, and the iframe is created lazily on the first
  selection of a tab. Every live editor is its own frame (`#studioFrames`); switching only
  hides/shows the frames and does not lose unsaved forms. Up to 5 frames are kept at the same
  time; the least recently used one is evicted and only if it has no unsaved work (the
  dirty-check uses the same protocol as on reload) — the tab itself is not closed. The tab bar
  above the work area (`#studioTabs`, Ctrl+Tab — cycle, Alt+1…9 — by number) closes an editor
  with a confirmation when there are unsaved edits; tabs are rearranged by dragging, closed
  with the middle mouse button, and a closed one is restored with Ctrl+Shift+T. Separately
  from the order of the tabs, the **navigation history** between editors is kept: Alt+←/→ and
  the "back/forward" buttons in the header return to the previous editor, like in a browser.
  The shell keys work even when the focus is inside an editor: the frame forwards them to the
  studio with the message `editor-shell:navigate` (the forwarding is in `ui-manager.js`, the
  reception — only from known frames in `index.html`). The appearance (theme mode, accent,
  density) is configured in the "Appearance" window and applied to all frames through
  `EditorCore.prefs`; the `?` key shows the help on hotkeys. The styles of the shell are in
  `editor-core/studio-shell.css`.
- **studio.manifest.js** — the list of Studio editors grouped by category (files / DB /
  system). The `keywords` field of an item feeds the menu filter and the Ctrl+K palette.
- **scenario-editor.html** — the scenario editor. The events of a scenario (`on_end`,
  `on_recieve_objectives`, …) are started by the server as separate, independent scenarios,
  so steps of different events are not linked: the graph and the arrows of the list do not
  cross the border of an event, and an attempt to create such a link is rejected with an
  explanation. The palette of events (color + icon) is `editor-core/scenario-events.js`, the
  legend of events and the focus on an event are in `editor-core/blueprint-view.js`, the
  showcase of the graph without a database is `tools/scenario-graph-preview.html`.
- **settings.html** — the settings tab (connection to the DB + viewing the sources of lists +
  configuring the synchronization).
- **database.html** — the DB management tab (connection, dumps, restore).
- **db-history.html** — the history of changes of the game DB (administrator only, group
  System). One record is one change of one element: creation, change or deletion. The section,
  the record, the author (the administrator or the guest whose request was accepted), the
  source and the differences by field are shown; filters — section, type of change, source,
  state and search. A click on a record opens its differences and the revert button: a
  creation deletes the added row, a change returns the previous values of the columns, a
  deletion restores the row with its previous ID. Every accepted element of a guest request is
  recorded separately. A revert itself becomes a record of the log (it can also be reverted),
  and newer edits are not silently overwritten: on a divergence the studio shows the
  conflicting fields and asks to confirm the overwrite.
- **vouchers-editor.html** — the vouchers editor (CRUD directly in the DB, uses the core).
- **bots-info-editor.html** — the bots editor (tw_bots_info).
- **bots-npc-editor.html** — the NPC editor (tw_bots_npc).
- **worlds-editor.html** — the worlds editor (tw_worlds).
- **aethers-editor.html** — the Aethers teleport editor (tw_aethers).
- **change-requests.html** — change requests: for a guest — the draft + sending (idempotent,
  with a visible cooldown countdown) + export/import of the draft as a file + "My requests";
  for an administrator — the queue with page-by-page loading, a filter by section, bulk
  reject/delete, comment templates, the audit log tab, general limits of guest access.
- **guests-editor.html** — guest users (administrator only): creating accounts, passwords
  (server policy + generator), enabling/disabling, the set of available tabs, individual
  limits and the expiry date of every guest.
- **api.php** — the file API for scenarios (list/load/save JSON in `scenarios/`).
  Administrator only.
- **api/db.php** — the safe DB API (config + reference books for DB Select).
- **api/db-core.php** — common helper functions for the DB API (config + connection) and all
  session security: the lifecycle of the session (idle/absolute timeout, SameSite=Strict, path
  only to the studio), CSRF tokens, trusted proxies and the detection of the client IP, the
  password policy, the effective limits of a guest, the audit record (`editor_audit`).
- **api/db-maintenance.php** — the API for dumps/restore of the DB.
- **api/db-crud.php** — the universal CRUD API for DB editors (resources are described in a
  map on the server). Every record (create/update/delete, as well as the renaming of a craft
  group — one record per row) goes into the change history.
- **api/db-history.php** + **api/db-history-lib.php** — the API of the change history (`list`,
  `get`, `revert`) and the rules of reverting: building the record (`before`/`after`), the size
  check, the pure revert plan (`db_history_plan_revert`, including conflicts and a forced
  revert) and the restoration of a deleted row with its previous ID.
- **api/db-sync.php** — the API for synchronization between databases (comparison of schemas,
  applying operations).
- **api/auth.php** — administrator/guest login (personal login + password of a guest account),
  session status, issuing the CSRF token (`action=csrf`), logout. The password check is
  timing-safe: a dummy verify is always performed.
- **api/guests.php** — management of guest accounts (administrator only):
  list/create/update/password/revoke/delete.
- **api/db-resources.php** — the common map of resources (tables, columns, references, reverse
  FKs, availability for a guest).
- **api/change-requests.php** + **api/change-requests-lib.php** — the API of guest requests
  (validation, impact analysis, conflicts, applying in one transaction, guest ↔ administrator
  correspondence).
- **api/map.php** — the world map and its textures for the "Location" window: serves
  `maps/<tw_worlds.Path>` and `data/mapres/*.png` (read only, only to its own users).
- **api/map-edit.php** — the administrator saving of added game-layer tiles: checks the
  integrity of the datafile and that only empty cells of the game layer changed, makes a
  backup and atomically replaces the local `.map` file.
- **vendor/ddnet-map/** — the local DDNet map renderer (`twwebgl.js`, `twdatafile.js`,
  `picker.html/css/js`). The map is drawn in the browser without internet; the licenses and
  the list of changes are in `vendor/ddnet-map/NOTICE.md`.
- **vendor/fontawesome/**, **vendor/sortable/** — local icons Font Awesome 6 (only solid +
  regular) and SortableJS. The studio does not go to a CDN: it works offline. There are no web
  fonts: the interface uses the system font stack of the platform.
- **editor-core/position-picker.js + position-picker.css** — the single position UI element
  for all editors (`type: 'vec2'` and custom fields of quest tasks). The card shows the pinned
  point, the world, the coordinates and the active map flags; the buttons open `PointMap` or
  manual input of X/Y. The world is set by `ui.mapWorldPath` (saving into an existing form
  field) or programmatically through `PositionPicker.setWorldId()` / `onWorldChange()` /
  `openMap({ worldId })`. The flags `ui.safeTiles`, `showTiles`, `highlightTiles`,
  `linkedTiles`, `grid`, `snap` control the layers, the addition of selected game-layer tiles
  and the validation in the map window. Radii are declared with the array
  `ui.radii: [{ path | value, label, color, dash, lineWidth, fill }]` — every circle has its
  own dash color and label; the single `radiusPath` / `activeRadiusPath` / `radius` /
  `radiusActive` were removed. The element requires no new DB columns.
- **editor-core/map-worlds.js** — the shared cache of the list of worlds, parsing of IDs
  (world 0 is valid) and the "last selected world" for the position card and the map window.
- **editor-core/point-map.js** — only the map dialog (iframe, the list of worlds when the
  record has no world, writing X/Y, `editor-map:*` events). It gets the world policy and the
  flags from `PositionPicker`; it does not read the DB or localStorage directly.
- **api/store.php** — the Editor Studio storage on SQLite: settings, guest accounts, counters
  of login attempts, rate limits, change requests and correspondence, audit log, the history
  of changes of the game DB and the keys of idempotent sending (schema v5). All data of the
  editor live in one file `data/editor-studio.sqlite`.

### SSH collection of servers

The tab **System → SSH servers** stores a collection of connections in the service SQLite
database. For every host an SSH key, a working directory and the commands of update/start/stop
of the game server are set. Group buttons run the actions only on the checked and enabled
servers; the commands are set by the administrator and are executed by the system user of PHP
from the specified working directory.

For a container deployment mount the private SSH keys inside the container read-only. The key
is created manually, without a passphrase:
`ssh-keygen -t ed25519 -N "" -f ssh-keys/editor_studio_ed25519` (the `ssh-keys/` directory is
not committed). The web server user must have the right to read the keys; specify the path
inside the container for every server. SSH passwords are not stored: OpenSSH is used in
`BatchMode` mode. Host fingerprints are accepted on the first connection (`accept-new`) and
saved in `data/ssh-known-hosts`. The operations are available only to administrators and are
protected by the session/CSRF.

### Quick check before sending

```bash
node web-tools/editor-studio/tools/check.mjs
```

The full run before a commit (from the studio folder): `npm test` (node:test),
`node tests/php-harness.mjs` (parsing of PHP, pure functions of security/limits and the plan
of a CRUD update; needs the optional `php-wasm`: `npm install --no-save php-wasm`) and
`node tests/store-history.mjs` (SQL of the history storage on a real SQLite; needs the
optional `@php-wasm/node` — a build with `pdo_sqlite`:
`npm install --no-save @php-wasm/node @php-wasm/universal`).

The script has no dependencies; it checks the syntax of all pages and modules, watches that
the removed techniques do not come back (direct `fetch`, native `confirm`, a hard-coded date
locale), checks the files of `localization/` and fails if an interface string is left without
a translation: the source of the interface is English, the dictionaries are in
`localization/`.

`tools/dialog-preview.html` — a showcase of the dialog module without a database: the panel of
formats, the popup list of records and the substitution chips. It is enough to open the file
through any static server (`python3 -m http.server` in this folder) — convenient for a manual
check after changes in `editor-core/dialog-editor.js`.

## 2) editor-core/ — the single set of UI components and utilities

### Initialization

- **bootstrap.js** — the single idempotent entry point: mounts the common UI, starts the UI
  Manager and returns a stable `ready`; initialization failures are logged and shown to the
  user.
- **ui-manager.js** — *Core UI Manager*:
  - autoloading of `DB Select` (`EditorCore.DB.init()`),
  - common validation (`validation.js`, `data-validate`) with ARIA hints and cleanup of
    handlers,
  - generations of async initialization: a closed form does not restart the reference books,
  - synchronization of Toggle (`data-checked`),
  - navigation over records in all editors: above the list — the buttons "previous/next" and
    the position "N / M", the list is walked with the arrows (and Home/End/PgUp/PgDn), Tab
    enters the list once (roving tabindex), the active row is scrolled into the visible area,
    the focus survives a redraw of the list. It works on the DOM (`.editor-row`, nodes of the
    quest tree, `.cr-list-item`), so it covers both DbEditor and the editors with their own
    list logic; the selection of a row is always done by the editor itself (a click on the
    row) with all its checks of unsaved edits. A list with its own context navigation is
    marked with `data-record-nav-off` (the quest tree): the common bar is not placed, the
    keyboard and the return of the focus remain.

### Components and rendering of fields

- **validation.js** — pure rules and delegated DOM validation for UIManager/FormRuntime:
  required fields, finite numbers, bounds, integer values and regex; zero is allowed, inactive
  fields are skipped.
- **form-runtime.js** — the lifecycle of a schema: repeated mount/destroy, removal of DB
  loads, keeping the focus, add/remove of lists and `validate()`.
- **field-renderer.js** — renders fields by a JSON schema:
  - Input (text/number/password)
  - Textarea
  - Select / Multiselect
  - Date / Time / Datetime
  - Checkbox / Toggle
  - Modal (through `ui.js`)
  - DB Select / DB Multiselect (`type: db_select`, `db_multiselect`)

### Schemas and configuration

- **registry.js** — the library of schemas (JSON configs of fields/components/actions). Here
  the ID fields were replaced with DB Select (quests/items/worlds/bots).
- **defaults.js** — default styles/parameters for forms and modals.

### UI and utilities

- **ui.js** — modal windows, toasts, basic UI helpers + Tabs (not tied to a specific editor).
- **utils.js** — common functions: escaping, `qs`, `debounce`, safe path helpers, a limited
  TTL/LRU request cache, `setStatus`, `Dirty`, file upload and JSON requests. Here also is
  the pure navigation logic of bespoke editors: the catalog of crafts "path + flat list"
  (`craftNavSegments/InPath/Children/PathFields/PrunePath` — breadcrumbs and chips instead of
  filter selects and a collapsible tree) and the stable quest tree (`matchQuestTree` — order
  by ID, search by a quest or its steps). Both editors remember the working place in
  `localStorage` (`mrpgEditor:craftsNav:v1` / `questsNav:v1`) and open direct links
  `?record=` themselves.
- **http.js** — the only network layer: `EditorCore.Http.json(url, options)` and
  `Http.request()` (the same, but throws an exception), `Http.text()`. Inside — a timeout
  (15 s by default), cancellation through `AbortSignal`, parsing of a response with "garbage"
  before the JSON, the unified result `{ ok, status, error, data }` and a message to the shell
  on 401. Here also are the same-origin `postMessage` helpers with a check of the source and
  without a wildcard. Pages and modules do not call `fetch` directly — this way all requests
  have the same timeout, error handling and reaction to an expired session. CSRF also lives
  here: the session token is cached in `sessionStorage`, put into every POST with the header
  `X-Editor-CSRF`, refreshed on `403 csrf_token` and the request is repeated once; 429
  responses give the field `retryAfter`. The timeout includes the preparation of CSRF and the
  reading of the body, and an external cancellation does not cancel the common refresh of the
  token for other requests. The token is not sent to another origin; a rotation from a
  neighbouring iframe is taken into account through `storage`.
- **page-kit.js** — what every page needs: `EditorCore.Page` with `esc`, `t` (translation),
  `locale`, `fmtDate`, `plural`, `toast`, `debounce`, `api`, `withBusy`, `confirm`/`alert`
  (a common modal dialog instead of the native `confirm()` with translated buttons), `report`
  (the log of unexpected errors).
- **core.js** — the base initialization of EditorCore.

### DB layer

- **db.js** — the client to `api/db.php` + caching + autocompletion of
  `<select data-datasource="...">`. The initialization has an owner for every field: the
  page-wide pass does not intercept a nested form, late responses do not change the replaced
  DOM, `cancelInit(root)` removes requests, timers and handlers.
- **db-editor-runtime.js** — the common CRUD screen: form validation, blocking of the
  operation, a snapshot of the saved data, generations of the record selection and a
  releasable lifecycle (`ready`/`destroy`).
- **db-crud.js** — the client to `api/db-crud.php` (list/get/create/update/delete, `rawRow()`
  — the row without the guest's draft) for DB editors. It automatically records operations
  for the synchronization; in the request preview it allows only reading, and in admin
  `edit=1` it directs mutations into `RequestContext`/`revise`, bypassing a direct write to
  the game DB.
- **db-sync.js** — the module of synchronization between databases: the history of changes,
  schema checks, applying operations, UI.
- **guest-mode.js** — the guest mode (`EditorCore.Guest`): the role and the account, the
  request draft in localStorage (separately for every guest account), the overlay of the
  draft and of the sent requests on the DB data, synchronization of revision versions,
  blocking of unavailable tabs, the guest bar. The draft is exported/imported as one JSON file
  (`Draft.exportDraft`/`importDraft`, only unsent operations; temporary IDs are reissued on
  collisions), and `Draft.submitKey()` gives a stable idempotency key for the current content
  of the draft — a repeated send does not create a duplicate.
- **change-markers.js** — common markers of changed records and fields for generic and custom
  editors, including the quest tree and nested fields.
- **request-context.js** — the request-aware context of an editor: a read-only preview by a
  normal link, and for an administrator with `edit=1` — the usual forms with an overlaid
  snapshot, versioned mutations and batch saving of operations through `revise`.
- **request-workbench.js** — modal editing of a pending request by a guest and common editor
  URL/deep-link helpers (`editorUrl()`, `recordLinkAttrs()`); the administrator uses the usual
  editor through `RequestContext`, not a popup.
- **deep-link.js** — following the link "open the record" (`?record=…&field=…`): presses the
  row `data-id` in the list and highlights the field; with `?request=…` it does not interfere
  (see section 7).
- **i18n.js** — the translation engine: `EditorCore.I18n` (`t`, `set`, `toggle`, `locale`,
  `plural`, `onChange`). The source of strings is the English text of the markup and of the
  code; the language `en` translates nothing, the others take the dictionary from
  `localization/`. It translates the markup, the attributes (`title`, `placeholder`,
  `aria-label`), dynamically added nodes (a DOM observer) and native `alert/confirm`; the
  choice of the language is stored in `localStorage` (`editorStudio.lang`, `en` by default).
- **`localization/index.js`** — the registry of languages: `sourceLanguage`,
  `defaultLanguage`, the manifest `files` and `register()`. Any file `lang_<code>.js` from the
  folder is connected by the manifest and appears in the switcher (see section 9).

### Simplifying the creation of editors

- **page-loader.js** — connects the theme, the icons, Tailwind and the core files with one
  tag (`<script src="editor-core/page-loader.js">`). The icons are local
  (`vendor/fontawesome/`), the fonts are system ones; if the local styles did not load, it
  warns about this once instead of leaving the page without styling.
- **form-runtime.js** — the minimal schema runtime: 2-way binding, list add/remove, reusable
  in new editors.
- **dialog-editor.js** — dialog replicas (the NPC editor and the quest step): texts, line mode,
  left/right speaker. The order of replicas is changed by dragging the handle, with the ↑/↓
  buttons and with the keyboard (the handle is in focus, `ArrowUp`/`ArrowDown`); the
  rearrangement is implemented inside the module, so it does not depend on Sortable from a CDN
  and works on a page where the external library is not connected.

  **Replica formats.** Above the text field — the panel "Bot / Item / World" and the game
  substitutions `<player>`, `<time>`, `<here>`, `<eidolon>`. Selecting a record opens a popup
  list with search (it is moved into `body` and is not cut off by panels); the list is taken
  from the reference books of the page (`formats: { bot, world }` — a `Map` or an array), and
  if there are none — from the DB (`bots`, `items`, `worlds`) lazily and with a cache. A
  number in the search can always be applied as a ready ID. Under the field the chips show
  what is already inserted: the name of the record and `#ID`; a click on a chip changes the
  record, the cross removes the substitution, an unknown ID is highlighted. On the right of
  the panel — the length of the replica in bytes and the limit of the game (1024). The
  substitutions are the same ones that the server replaces in
  `src/game/server/core/components/bots/dialogs_data.cpp`.
- **db-editor-runtime.js** — the compact runtime for CRUD editors of the DB (list + form +
  saving). It remembers the last opened record
  (`editor-core:last-record:<resource>`) and opens the editor on it after a reload; a redraw
  of the list keeps its scroll.
- **help.js** — the "?" button in the header of every editor: a short instruction on the tab
  (the order of work, the meaning of fields, the rules for a guest) and the common `Ctrl+S`.

### Theme

- **editor-theme.css** — unified CSS variables + a strict UI: a neutral dark theme (zinc +
  indigo) and a light one, accent presets (`data-editor-accent`: indigo/teal/violet/amber),
  compact density (`data-editor-density=compact`), a global visible `:focus-visible` and
  support of `prefers-reduced-motion`. The UI font is the system stack of the platform
  (`--editor-font`): web fonts are not loaded, the text is rendered with the native font of
  the OS. The names of variables and classes are stable.
- **tailwind-theme.js** — appearance preferences (`EditorCore.prefs`): the theme mode
  (dark/light/system), the accent and the density. They are stored in localStorage
  (`editor-theme-mode`, `editor-accent`, `editor-density`), set as attributes on
  `<html>`/`<body>` and spread to the shell and all iframes; `EditorCore.theme` remained a
  compatible facade over the resolved theme.
- **studio-shell.css** — the styles of the shell `index.html`: the menu rail, keep-alive tabs,
  the command palette, the login screen.
- **studio-palette.js** — the Ctrl+K command palette: pure ranking functions
  (`filter`/`scoreItem`/`scoreText`/`prioritize`, covered by tests without a DOM) + a keyboard
  DOM overlay.

## 2.1) First run

The shortest path is to create the editor database with a script (PHP 8.2+ with `pdo_sqlite`
is needed, run from the console):

```bash
cd web-tools/editor-studio
php tools/init-db.php --host=127.0.0.1 --database=mrpg_shared \
    --db-user=root --db-password=SECRET --demo-guest
```

The script creates `data/editor-studio.sqlite` with the whole schema, writes the parameters of
the connection to the game DB, sets the login and the password of the administrator (it prints
the password once; your own can be set with the key `--password=...`), and with the key
`--demo-guest` adds the guest account `artist / artist123` with three open tabs — to check
the path "guest → administrator → DB" right away. A repeated run breaks nothing: the passed
arguments override the saved ones, the rest stays as it was, guest accounts and requests are
not touched. `php tools/init-db.php --describe` shows what is already in the database, and
`php tools/init-db.php --password=NEW` sets a new administrator password if the old one is
forgotten.

If there is no way to run the script, the same data is set manually:

1. Copy `data/db-config.example.json` to `data/db-config.json` and fill in the access to the
   game DB. On the first run these settings are imported once into SQLite
   (`data/editor-studio.sqlite`) — afterwards it is more convenient to change them in the
   **Settings** section.
2. **Set the administrator password** in the field `editor_password`. There is no default
   password: while the field is empty, the administrator login is closed and the login screen
   says so. The value can be a plain string or a `password_hash()` hash — the second variant
   is preferable.
3. Open `index.html`, log in as the administrator, then in **Settings** check the connection
   and, if necessary, enable the guest login and create guest accounts
   (**System → Guest users**).

The `data/` directory is closed by `.htaccess` and does not get into git: the config, the
SQLite database and the dumps stay on the server.

A local run without Apache/Nginx:

```bash
cd web-tools/editor-studio
php -S 127.0.0.1:8080 router.php
```

`router.php` is mandatory: the built-in PHP server does not read `.htaccess`, and without the
router `data/editor-studio.sqlite` would be downloadable by a direct link. The router returns
404 for `data/`, `scenarios/*.json`, `.git`, `.env` and the files `*.sqlite|*.sql|*.db`.

## 3) api/db.php — supported reference books (whitelist)

- quests → `tw_quests_list` (ID/Name)
- items → `tw_items_list` (ID/Name)
- worlds → `tw_worlds` (ID/Name)
- skills → `tw_skills_list` (ID/Name)
- bots → `tw_bots_info` (ID/Name)

The config (connection parameters, limits, administrator password) is stored in SQLite — the
table `settings` of the file `data/editor-studio.sqlite`. The DB password is not returned in
API responses: `get_config` gives only the boolean flag `password_set`, and `save_config`
changes the password only with a non-empty `password` or an explicit `clear_password`.
Therefore opening the "Settings" page does not by itself change anything in the password, and
an empty form field means "keep the saved password". The file `data/db-config.json` is read
only once on the first run — to transfer the settings from an old version.

The network rules (`allow_remote_editor`, `allowed_editor_ips`) are initialized once when the
editor starts (`store_init_network_rules()`), and are changed only directly in the DB:
`api/db.php` does not give or accept them, the "Settings" page does not work with them — this
way the state of the browser cannot accidentally overwrite them.

## 4) How to add a new editor

1. Create a page: `my-editor.html` (or `.php`).
2. Connect the core (minimum):

```html
<script src="editor-core/page-loader.js"></script>
```

The loader connects the styles and the `editor-core` modules in layers and as the last step
calls `EditorCore.bootstrapEditor()`. The page takes the common set of field classes with the
same function: `const { fieldRenderOptions } = EditorCore.bootstrapEditor();` — the global
`window.EditorCoreBootstrap` no longer exists, as well as the mode parameters.

3. Add the editor to `studio.manifest.js` (into the needed group):

```js
{ key: 'my', title: 'My editor', hint: 'What the tab configures', icon: 'fa-wand-magic', src: 'my-editor.html' },
```

`title` and `hint` are what the user sees: a short name and one line of explanation under it
in the side menu. Internal keys are not shown in the interface. Every editor behaves the same:
the "?" button with an instruction and `Ctrl+S` for saving (`editor-core/help.js`, pages with
their own handler mark `<body data-own-save-shortcut="1">`).

To make the tab available to guests, add its `key` to the catalog
`editor_guest_page_catalog()` (`api/db-core.php`) with the resources specified: `'write'` —
what a guest can change through requests, `'read'` — what is only read. Without a record in
the catalog the tab is not available to guests (even if it is enabled in the UI).

### When a change is considered a change

Edit forms cannot distinguish SQL `NULL` from empty input: `rowToModel()` converts `NULL` to
`''` or `0`, and saving sends the same set of fields back. Therefore "no value" is one state
expressed in different ways, and values must be compared with one function, not with `===`:

- **`EditorCore/utils.js`** — `utils.valuesEqual(a, b)` (plus `isEmptyValue()` and
  `canonicalValue()`). `null`, `undefined`, `false`, `0`, `''`, `'0'`, `'0.00'`, `[]`, `{}`,
  `'[]'`, `'{}'` are equal to each other; numbers and JSON are compared by meaning (`7` =
  `'7.00'`, `'{"a":1}'` = `'{"a": 1}'`). This function is used by `guest-mode.js` (the guest
  draft) and `request-context.js` (the edit of a request by an administrator).
- **`api/db-resources.php`** — the same rules on the server: `editor_values_equal()`,
  `editor_value_canonical()`, `editor_value_is_empty()`, `editor_decode_json_value()`. The
  wrapper `cr_values_equal()` in `change-requests-lib.php` calls them, there are no own copies
  of the rules.
- **An empty field is not written.** `db-crud.php` (`action=update`) and `db-sync.php`
  (`apply_operations`) first read the current row and write only the columns that really
  differ, and on a full match return `{ok: true, unchanged: true}` and touch neither the row
  nor the synchronization history. `cr_apply()` does the same before applying: a request
  created before this rule will not replace `NULL` with `''`/`0`.
- **An empty request is not created.** `cr_analyze()` marks an operation with matching values
  as `noop`, the diff card shows "no changed fields", and `cr_prepare_for_submit()` drops
  such operations and on a completely empty set answers "The changes match the current data —
  there is nothing to request".

## 5) Synchronization between databases

The synchronization module allows applying changes from one DB to another safely.

### How it works

1. **Automatic recording**: all CRUD operations (create/update/delete) through `DBCrud` are
   automatically recorded in the history (localStorage).
2. **Synchronization button**: appears in the toolbar of every editor with a badge (the number
   of unapplied operations).
3. **Schema checks**: before applying, the structures of the source and of the target DB are
   compared.
4. **Safe applying**: the operations run in a transaction with full validation.

### Components

- **api/db-sync.php** — the server API (comparison of schemas, applying operations, the map of
  tables and the reverse loading from the target DB)
- **editor-core/db-sync.js** — the client module (history, UI, API)
- **The section in settings.html** — configuring the profiles of target connections
- **The synchronization map in settings.html** — the table of directions (both sides / only
  download / not synchronized)

### Security

- Whitelist of tables and columns
- Comparison of schemas before applying
- Transactions (all-or-nothing)
- Confirmation with the phrase "Apply"
- Limit of 1000 operations at a time

### General API security rules

- **The role is checked before the action.** A guest gets 403 on any write
  (`guest_action_guard`), an administrator has full access.
- **A write is only a JSON-POST from the same host** (`guard_write_actions()`):
  `Content-Type: application/json` and `Origin` are checked. Reading stays available with a
  normal GET. This way a request cannot be forged from a third-party site.
- **A CSRF token in every POST.** The server requires the header `X-Editor-CSRF` with the
  session token (synchronizer token): the token is issued by `api/auth.php?action=csrf` and in
  the status/login/logout responses, rotated on login and logout; the Origin check is only an
  additional layer.
- **Sessions are limited in time**: idle 12 hours, absolute 7 days (settings
  `session_idle_seconds`/`session_absolute_seconds` with clamps), the cookie is
  `SameSite=Strict` with the path only to the studio directory, the session ID is rotated on
  login/logout/expiry.
- **Everything important is written to the audit**: logins, changes of guest accounts,
  sending, revisions, administrator decisions (including bulk ones) — the table `audit_log`;
  the administrator has the tab "Audit log".
- **The client IP is not taken blindly from headers**: `X-Forwarded-For`/`X-Real-IP` are taken
  into account only if `REMOTE_ADDR` belongs to the trusted proxies (the setting
  `trusted_proxies` or the env `EDITOR_STUDIO_TRUSTED_PROXIES`, empty by default).
- **Error details do not go to the client.** `editor_safe_message()` passes only messages
  written for the user, replaces the others with a generic text and writes them to the server
  log.
- **The check of external addresses** (Settings → "Test connection") does not go into the
  local network and does not follow redirects — otherwise the server could be used as a proxy
  into the internal network.

For details see [SYNC_GUIDE.md](SYNC_GUIDE.md). The threat model, the measures in place and
the deployment checklist are in [SECURITY.md](SECURITY.md).

### Rules for requests and dialogs

Every page writes like this:

```js
const res = await EditorCore.Http.json('api/db-crud.php?action=list&resource=items');
if (!res.ok) return EditorCore.Page.toast(res.error, 'error');

if (!await EditorCore.Page.confirm('Delete the record?')) return;   // modal window
await EditorCore.Page.withBusy(button, () => save());               // protection from a double click
```

Why: the network, the timeouts and the errors are in one place; the confirmations look the
same and are translated into English; the button is blocked for the time of the request, so a
double click does not create two records.

## 5.1) Storage: SQLite

All data of the editor itself (not the game DB) lie in `data/editor-studio.sqlite` (the layer
is `api/store.php`, PDO SQLite, the schema is versioned in `store_schema()`):

| Table | What it stores |
| --- | --- |
| `settings` | settings of the connection to the game DB, guest limits, synchronization parameters |
| `guest_users` | guest accounts: login, name, password hash, enabled tabs, session version, individual limits (JSON), expiry date |
| `change_requests` | guest requests: author, status, snapshot of operations and of the analysis |
| `request_messages` | correspondence inside a request (author role, text, read marks) |
| `auth_throttle` | counters of login attempts (by IP and by the pair "IP + login") |
| `rate_limits` | rate limits of actions (sending requests, messages) |
| `audit_log` | audit log: actor (role/ID/name), action, request, details, IP (the last 5000 are kept) |
| `db_history` | history of changes of the game DB: section, table, record ID, type (create/update/delete), label, `before`/`after` (JSON), author, source (`editor`/`request`/`revert`), guest request, who applied, the revert mark (the last 5000 are kept) |
| `submit_keys` | idempotency keys of sending requests: a repeat with the same key returns the already created request |
| `meta` | schema version and service values |

The "Sync" queue stays in the browser (localStorage): it is the working log of the
administrator, not shared data.

Old JSON files (`db-config.json`, `auth-throttle.json`, `db-sync-config.json`,
`change-requests/*.json`) are read once on the first run and imported into SQLite
(`store_import_legacy()`); after that the database is the source of truth. The database file
and its journals (`*.sqlite-wal`, `*.sqlite-shm`) do not get into git, and the `data/`
directory is closed from direct access — see "Data security" below.

## 6) DB Select with one declaration

An example of a field that stores an **ID** but shows **names from the DB**:

```js
quest_id: createField('db_select', 'Quest', 0, { datasource: 'quests' })
```

For a list of IDs:

```js
reward_items: createField('db_multiselect', 'Rewards', [], { datasource: 'items' })
```

## 7) Guest users and change requests

A guest is a **personal account** created by the administrator. There can be any number of
guest accounts; each has its own login, password and its own set of enabled editor tabs.

The strict chain: **guest → administrator → DB**. A guest has no code path that writes to the
game DB: their edits stay in the browser and are sent to the administrator as a request, and
only the administrator applies the request (in one transaction).

### Where to manage

**System → Guest users** (`guests-editor.html`, API `api/guests.php`):

- create an account (name, login, password);
- for every account enable/disable **editor tabs** (checkboxes + "All"/"None");
- disable an account, change the password, end the active sessions, delete the account;
- see how many requests of every account are waiting for a review and when the last login was.

Changes in the list are visible right away, without a page reload: the card is updated by the
server response, and a deleted one disappears immediately (optimistically) and is then checked
against the DB. A late response of an outdated request does not bring the list back. Deleting
an account ends its sessions: the next request of the guest is refused, and the shell returns
them to the login screen. The tabs granted to an account are re-read in open sessions by the
event `editor-shell:guest-account-changed`.

General rules (enabling the guest login, limits, allowing the login from any IP) are in
**System → Guest requests → "Access rules"**. Limits: requests under review, the pause between
sends, operations in a request.

### What a guest sees and does

1. Logs in on the login screen in the **Guest** tab (login + password).
2. Sees in the menu only the editors that the administrator enabled, and the page
   **My requests**.
3. Edits data as usual, but `DBCrud.create/update/remove` do not go to the DB: the operations
   are put into the **request draft** in `localStorage` (key
   `editorStudio.guestDraft.v2:<account id>`). New records get temporary IDs
   `2000000000…2000999999`. The ID counter is restored from the operations of the draft, so a
   freed number is not issued again; world `0` is an existing record, not "no value", and in
   the draft it is allowed only for `worlds`.
4. Lists and forms show the DB data **with the draft overlaid** — a guest always sees their
   own values, not the original. Changed records are marked with the badge "Changed"/"New",
   in the form — with the hint "Local change", in the list — which fields are changed. During
   input the field and the record get a separate transient mark even before saving to the
   draft.
5. On the "My requests" page they see a detailed analysis (field: was → will be, related
   records, cascade deletions), enter a Nickname and a description (mandatory) and send the
   request.

### After sending

Sent operations **do not disappear** from the browser: they are marked as "In request CR-… —
under review" and continue to be overlaid on the data. Therefore, opening the record again,
the guest sees their own variant, not the original, and understands that it is already in a
request. A direct repeated change of the same record in the editor is blocked, but the whole
pending request can be opened with the button **"Edit the request"** and extended or corrected
through the workbench — including after the administrator's request in the correspondence.

Every revision increases `version`; saving and accepting check it on the server. If the other
side has already saved a new version, the old window does not overwrite it: one has to look at
the fresh diff first. The administrator presses **"Edit in the editor"** and corrects the same
set of operations in the usual form of the editor: the normal "Save/Create/Delete" call
`revise`, not a direct write to the DB. Composite changes of a quest and a group renaming of
crafts are merged into one revision. After returning to the request the administrator accepts
the already corrected version. From the admin diff the links lead to the record and to the
specific field in this editable request mode; the other deep links stay a read-only preview.

The draft is shared by all documents of the studio: it is written by the shell, by the editor
inside an iframe and by a neighbouring tab. Therefore `readDraft()` trusts its own snapshot
only while the saved value matches the one it was parsed from — otherwise the counters ("My
requests" in the menu, the tabs "Draft"/"My requests" on the requests page) would show edits
that were already deleted. The badge in the menu is recalculated by the message
`editor-shell:guest-draft-changed`, by the `storage` event (another tab), on returning to the
tab and once a minute; simultaneous counts do not overwrite each other (the response is
applied only from the last request).

The status of requests is pulled automatically (`Draft.syncSubmitted()`: on opening the page,
on returning to the tab and once a minute on the requests page):

- **accepted** — the local operations are removed, the DB already has the new values;
- **rejected/withdrawn** — the local operations are removed, the original data is shown again;
- **under review** — the overlay is kept; if the administrator saved a new revision, the local
  operations are updated by the version number (without an automatic rebase of the open old
  window).

### Checks on the server

- `api/db-crud.php`: only `list/get` are available to a guest, only resources with
  `guest => true` **and** only those that are in the tabs enabled for them.
- `api/change-requests.php`: `config/preview/submit/mine/get/revise/withdraw` (the
  administrator also has `list/approve/reject/message`); `revise` normalizes the operations
  again, analyzes them against the current DB and checks the owner/role and `version`. The
  operations of a guest are validated by the enabled tabs (`cr_assert_guest_resources`), the
  limits and the cooldowns are on the server as well. `approve` applies the saved operations
  of the last checked version in one transaction.
- `api/db.php`: only reference books, the configuration without secrets.
- `api/guests.php`, `api/db-history.php`, `accounts.php`, `db-maintenance.php`, `db-sync.php`,
  `api.php`: administrator only. The history stores the previous values of the fields of the
  game DB (voucher codes, rewards), so it is not given to a guest even together with the tabs;
  reverting a change is a JSON-POST with a CSRF token and a record in the audit.
- Disabling an account, changing the password or "End all active sessions of the account"
  immediately invalidates the existing guest sessions (the session version in the account).
  Guest sessions never contain administrator rights.
- A request belongs to an account (`author.guestId`), so a guest sees their history also after
  a repeated login and a password change. `guestHash` remains only for old requests without
  an account.
- Session: cookie `HttpOnly` + `SameSite=Lax` (+`Secure` over HTTPS), strict PHP mode
  (`session.use_strict_mode`, cookies only), a new id on login and logout.
- Password brute force is limited on the server and **is not reset by deleting the cookie**:
  the table `auth_throttle` stores counters by IP (25 attempts / 10 minutes → a block of 5
  minutes) and by the pair "IP + login" (5 attempts / 10 minutes → a block of 60 seconds). A
  successful login resets the counters, and a foreign address cannot block a real guest by
  trying their login.
- Pages without a granted tab are closed by the overlay "Tab disabled" (UI), the server
  answers 403.

Requests, correspondence, accounts and counters of login attempts are stored in SQLite
(`data/editor-studio.sqlite`, section 5.1). Records go through transactions (`store_tx()`), so
saving the settings cannot lose the accounts, and applying a request and marking it
"accepted" happen consistently.

**Migration from the old mode.** The single guest password (`guest_password`) is not
transferred: when updating, personal guest accounts have to be created again, old guest
sessions are invalid after the update. If the field remained in the file
`data/db-config.json`, it is ignored, and "Guest users" shows a hint that the shared login no
longer works.

### Guest ↔ administrator correspondence

Inside every request there is a dialog: the guest clarifies the edit, the administrator
answers and explains the decision. The correspondence is stored in SQLite
(`request_messages`) and tied to the request, so it is visible to both sides in one place.

- **Guest** — in "My requests" → the selected request → the block "Conversation with the
  administrator".
- **Administrator** — in the queue of requests, in the card of the request → the block
  "Conversation with the guest".
- **Read / unread.** The server stores `read_by_admin_at` and `read_by_guest_at` for every
  message. Opening the dialog marks the incoming messages as read; unread ones are shown with
  the mark "new" and a bar on the left, and in the list of requests and in the studio menu —
  with a counter (`unread`). The guest's counter is added to the number of unsent edits in the
  draft.
- **API** (`api/change-requests.php`): `GET ?action=messages&id=…` — the list of messages
  (marks the incoming ones as read), `POST ?action=message { id, body }` — sending. The
  length of a message is 1–2000 characters, anti-flood 3 seconds, the rights are checked on
  the server: a guest writes only in their own requests, the administrator in any.
- **Refresh.** An open dialog pulls new messages once in 30 seconds and on returning to the
  tab; the page of the list of requests refreshes the counters in the same way.
- **Deleting a request** deletes the correspondence as well (a cascade at the schema level).

### Local changes and DB data

The draft and the "sent" operations live only in the guest's browser (`localStorage`, the key
with the account id). The server does not know about them until the request is sent; after
sending it stores the snapshot of the operations in the request. Therefore:

- a guest may lose the draft by clearing the browser data — this is expected and safe;
- another browser/device will not show the draft (but will show the history of requests);
- when a request is approved/rejected, the local operations are removed automatically
  (`syncSubmitted`);
- if after the approval **unsent** operations remained in the draft that referenced the
  created records, `syncSubmitted` rewrites these references to the real IDs from
  `review.idMap` (by the same typed rules as the server). An incomplete ID map is not applied
  partially: the request stays for a repeated check;
- temporary IDs of other people's requests are not rewritten in the local data.

### Links from a request to the editors

Every operation and every changed field in the diff has a link to the record. The address is
built by `RequestWorkbench.recordLinkAttrs()` — one code for both the "Requests" page and the
request editing window (`editor-core/request-workbench.js`). Two modes:

- **`mode: 'request'`** (administrator) —
  `items-editor.html?request=…&resource=items&record=…&field=…`; for a pending request `edit=1`
  is added — this is the permission for the request-revision mode, not for a direct write to
  the DB;
- **`mode: 'guest'`** (guest) — `items-editor.html?resource=items&record=…&field=…`: the usual
  editor, where the guest's draft is shown over the DB row. This way a guest from "My
  requests" or from the draft immediately opens the needed record and continues the work.
  Records marked for deletion get no links — they are already absent in the draft.

Inside `index.html` the link is passed through a same-origin `postMessage` to the shell
(`editorSource()` passes only `request/resource/record/field/edit`), in a separate tab it
works as a normal URL. For `quest_bots` the common `quests-editor.html` is used; the temporary
ID of a created record is resolved after acceptance through `review.idMap` into the real ID.

Following `?record=…&field=…` is done by `editor-core/deep-link.js`: it waits until the list
draws the row `data-id`, presses it (the same path as the user's — so both simple CRUD editors
and the quest tree work) and highlights the field (`.field-link-target`). If the row is not in
the loaded part of the list, `DbEditor` reads the record by ID through `DBCrud.get`. With
`?request=…` the module is disabled: the selection of the record and the highlighting of the
field are managed by `request-context.js`.

### Reverting one field (the "changed" mark → a button)

A field that the guest changed and saved to the draft is marked with a short "changed" label
(hard-coded as the `content` of the pseudo-element of `[data-field-path]` in
`editor-core/editor-template.css`). Next to the label is a small revert button
(`guest-field-revert`, `editor-core/editor-template.css`): it removes this field from the
operation of the draft and returns the value from the database.

- The click is handled by `DbEditor` (`editor-core/db-editor-runtime.js`): `DBCrud.rawRow()`
  reads the row **without** the draft, `Guest.Draft.revertField()` removes the column from the
  operation (and deletes the operation entirely if no changed fields are left), then the value
  of `rowToModel()` is put into the form — the other unsaved edits of the form are not lost.
- If the row could not be read, the draft is not changed: the form and the draft do not
  diverge.
- There is no button for new records (they have no original value in the DB) and for sent
  operations — such an edit can be changed only through "Edit the request" or by withdrawing
  the request.
- The button exists only in the guest draft: `RequestContext` (the snapshot of the request)
  and the admin mode of editing a request work by their own rules.
- The button is implemented in the common CRUD editor (`DbEditor`: items, worlds, dungeons,
  aethers). In custom editors (crafts, warehouses, quests, NPCs…) the "changed" label remains,
  but there is no button: there the revert is done through "Edit the request". To add it to a
  custom editor it is enough to call `Guest.Draft.revertField()` and re-read the record — the
  data and the marks update themselves.

The preview gets the operations from the server, shows them again over the list/form and marks
all records and fields of the request. Without `edit=1` it is intended only for checking:
`DBCrud` rejects create/update/delete/rename. In the admin edit mode the same usual controls
are available, but the mutations collect the operations of the request, check the optimistic
`version` and save them through `revise`; after `version_conflict` the old editor is blocked
until the current request is opened again.

## 8) Interface rules (the same in every tab)

The editor is designed for a person who sees the game database for the first time, so all tabs
behave and look the same.

- **Russian and English interface.** The RU/EN switcher is in the header of every tab and on
  the login screen; the choice is remembered (section 9). Table names (`tw_*`), internal
  values (`all_of`, `sequential`) and tab keys are not shown to the user — clear labels are
  shown instead.
- **One "?" button** in the header opens the instruction for the current tab
  (`editor-core/help.js`). `Ctrl+S` saves in any editor, `Esc` closes windows.
- **Clear empty states.** Instead of an empty screen — what happened and what to press next
  ("No data — press "New item"").
- **Errors are visible.** The server returns `{ error: "…" }` with a clear text, the toast
  shows exactly it, not "Error" without details.
- **Text from the DB is escaped.** Lists and headers are built through `escapeHtml()`
  (`editor-core/utils.js`) — the name of an item or a nickname cannot inject markup.
- **The number of actions is minimal.** The list on the left, the form on the right, three
  buttons: "New …", "Save", "Delete". The rest is in the "?" hint.
- **A guest sees their own.** Values from the request draft are shown with a mark that the
  field is changed and waits for a review by the administrator (see section 7).

### Design system (color, typography, rhythm)

The appearance is defined by **one** set of variables in `editor-core/editor-theme.css` (the
first `:root` block is the dark theme, the second is the light one). A page or a component
does not choose a color itself: it takes a token, and identical blocks in all 18 tabs look the
same in both themes.

- **Surfaces.** `--editor-bg` (page background) → `--editor-surface` (panel, card, header) →
  `--editor-surface-2` (nested block, list row). The difference between them is 2–3% of
  brightness: nesting is readable without additional borders.
- **One line.** `--editor-line` (a hairline border) and `--editor-line-strong` (the
  hover/focus border). Cards, fields and panels do not draw shadows — the shadow
  (`--editor-shadow-sm/md/lg`) remained only for "floating" layers: modals, dropdowns, toasts.
  `.editor-card`, `.editor-section` and `.editor-field` are deliberately without `box-shadow`,
  so that the form does not turn into a grid of borders.
- **Typography.** The scale `--editor-text-xs` 11 / `-sm` 12.5 / `-md` 13.5 / `-lg` 15 /
  `-xl` 22 px. The label of a field is `.editor-label` (12.5px, 600, muted color): the value
  in the control is brighter than the label, so the form reads from top to bottom. The title
  of a tab is 22px/700 with an icon tile, the subtitle is `.editor-page-sub`.
- **Rhythm.** Margins only from `--editor-gap-1…6`, radii from `--editor-radius-xs…lg`
  (6/8/10/14). Density: the list row `.editor-row` has a 1px gap, the sidebar has 14px of inner
  padding, the form has `--editor-fields-gap` 14px.
- **Semantics instead of a palette.** Pages do not use `text-slate-*` / `bg-indigo-*`: there
  are `.editor-text`, `.editor-muted-text`, `.editor-hairline`, `.editor-soft`,
  `.editor-primary-*`. `tools/check.mjs` (section 4.1) fails if the Tailwind palette returns
  to a page or a key token disappears from the theme.
- **States.** Focus: `:focus-visible` — a 2px outline of the accent (always visible, including
  with keyboard navigation). Focus inside a field highlights the label. Hover on a row —
  background, hover on a card — a stronger border, without lifting and "jumps". The empty
  state is `.editor-empty-state`: an icon in a tile and one phrase "what happened and what to
  press".

### Position (X/Y) and the world map

Every position in the editor is **one UI element** `EditorCore.PositionPicker`: the card of
the pinned point, the "World" backdrop, "Change position" (map) and next to it "Enter
manually". This applies to quests (coordinates of a step, the goal of a task, an interactive
point), NPCs, mobs, dungeon doors, aethers, warehouses and scenario components — there is no
separate layout for every table any more.

- **How to enable.** In the schema of the field: `type: 'vec2'`. For two DB columns —
  `ui: { axes: { x: 'PosX', y: 'PosY' }, mapWorldPath: 'WorldID' }`, for a nested
  `Position {x, y}` it is enough to have `ui: { mapWorldPath: 'WorldID' }`. Hidden X/Y
  (`data-position-axis`) remain normal fields of the form: FormRuntime, validation, guest
  edits and saving do not change. There are no new DB columns.
- **Map flags** are set in the same place, in `ui`, and highlight the needed dynamic layers
  right in the window: `safeTiles: true` (COLLIDE/DEATH/UNHOOK are forbidden), `showTiles`,
  `highlightTiles`, `linkedTiles`, `grid`, `snap`. With `linkedTiles: true` a tile from
  `highlightTiles` can be added to an empty cell; saving the map requires administrator
  rights, a local map and creates a backup. Radii are declared with the `radii` array, so
  every editor decides itself how many circles to show and how to label them (for example,
  for mobs — the spawn radius and the activity radius, for a warehouse — the action radius).
  Active flags are visible as labels on the card. Mobs, NPCs, steps and goals of tasks use
  `safeTiles`: a point on a forbidden tile stays in place, only "Apply" is blocked. The map
  window is divided into three levels: the header (the point and the camera), the panel "Map
  tools" and the footer (X/Y and "Apply / Cancel"). In the panel there is one switch
  **"Map click"** — *places the point · places a tile · measures* — and separate sections:
  point settings, points and switch tiles, points on the map, map visibility, measure, radius
  preview, decoration layers. The gameplay layer and the grid are enabled on open only by
  explicit `showTiles: true` and `grid: true`; without them they are off and are not restored
  from other overlays or from a previous visit. The measurement lives in
  `picker-measure.js`, the point editor — in `picker-workbench.js` over the pure model
  `picker-tiles.js` and the catalog `picker-tile-catalog.js`, the camera geometry — in
  `picker-map.js`, the byte write of the gameplay and switch layer — in `picker-map-edit.js`,
  the labels of the panel — in `picker-text.js`. The full list is in
  `editor-core/EDITOR_GUIDE.md` and `vendor/ddnet-map/PICKER.md`.
- **Three modules instead of duplicates.** `editor-core/position-picker.js` — the element
  itself and the only point of opening the map; `editor-core/point-map.js` — only the dialog
  with the iframe; `editor-core/map-worlds.js` — the shared cache of the list of worlds,
  parsing of IDs (world 0 is valid) and the "last selected world". Earlier the card and the
  map window loaded worlds and parsed IDs independently — now there is one point of truth.
- **The map window.** It is moved with the mouse, zoomed with the wheel (`+`/`−`, `F` — the
  whole map, `C` — to the point). A click places the point, the marker is large, with an X/Y
  label; dragging and manual input in the bottom panel work as well. "Apply" writes both
  coordinates into the hidden fields of the form, `Esc` — cancel. The world selected in the
  window is fixed only together with the point: on cancel the preview of the world is reset.
- **There is no map without a world.** If the world is not selected, the window offers to
  select it with a built-in list. If the world has no map file or the `maps/` directory is not
  available to the server, the window writes about it and offers "Retry".
- **Where the files are.** `api/map.php` takes the map from `maps/<Path>` (the field `Path`
  of the table `tw_worlds`), the textures from `data/mapres/`. The directories are searched
  next to `web-tools/editor-studio` (that is, in the root of the repository) and are
  overridden by the environment variables `EDITOR_MAPS_DIR` and `EDITOR_MAPRES_DIR` — this is
  needed if the editor stands separately from the game data:

  ```yaml
  # docker-compose: mount the maps and the textures next to the editor
  volumes:
    - ../maps:/var/www/maps:ro
    - ../data/mapres:/var/www/mapres:ro
  environment:
    EDITOR_MAPS_DIR: /var/www/maps
    EDITOR_MAPRES_DIR: /var/www/mapres
  ```

### Layout and responsiveness

All tabs are built from one frame — pages have no own grids and "magic" margins. The sizes
live in `editor-core/editor-template.css`, so changing one token fixes the whole editor.

- **Page frame.** `.editor-page` (width `--editor-page-max`, margins `--editor-page-pad`) →
  `.editor-page-header` (title, subtitle, buttons) → `.editor-page-body`. The full-screen tab
  "Scenarios" uses the same token with the modifier `.editor-page--app` (without margins and
  the maximum width).
- **Columns.** `.editor-two-col` — two columns, on a width ≤1100px they collapse into one;
  `.editor-span-all` stretches a field to the whole row. The side panel is `.editor-shell`
  (`280–320px` + content), on ≤1100px it also becomes one column.
- **Lists and tables.** `.editor-list-scroll` (modifiers `--tall`, `--short`, `--bare`)
  instead of inline `style="max-height"`; tables — only inside `.editor-table-wrap` (sticky
  header, horizontal scrolling, `min-width` 480→420px).
- **Buttons.** `.editor-btn--sm` and `.editor-btn--xs` — compact sizes in headers and rows of
  lists; on touch screens (`pointer:coarse`) the targets grow to 44px.
- **Text.** Long values from the DB and logins wrap (`overflow-wrap:anywhere`), code blocks
  and media do not go beyond the card. Text tones are the classes `.editor-tone-danger`,
  `-warning`, `-success`, `-accent` instead of inline `style="color:…"`.
- **Screen height.** Everywhere `100dvh` (with `vh` as a fallback): the address bar of a
  mobile browser no longer cuts off the bottom part of the window. Tall forms scroll inside
  `.editor-modal-content`.
- **Check.** `tools/check.mjs` fails if a page has no frame `.editor-page` and
  `.editor-page-header`, if inline pixel sizes, `h-screen` or a table without a scrollable
  container came back. Separately the header/body/footer of the component window,
  `data-field-path` on boolean fields and the fact that every field label from `registry.js`
  is in the English catalog are checked.
- **Component window (scenarios).** `.editor-modal-shell` — a permanent header (the icon and
  the name of the component, the cross), a scrollable body `.editor-modal-body` and a footer
  with "Cancel / Save". `Esc` closes the window, `Ctrl+S` applies the edits of the component
  and does not save the scenario; the scroll is kept when elements are added and removed.
- **Transitions to steps — always a separate row.** The block `.sc-modal-nav` is the first in
  all components: on every step the label on the left and the list of steps on the right
  (`.sc-modal-nav-row`). The `linkTargets` branches (`branch_random`: TRUE/FALSE and similar)
  go there as well — earlier they were ordinary cards mixed with the other fields. On a screen
  narrower than 560px the label moves above the field, the row stays one.
- **Component fields — cells of different width.** `.sc-modal-fields` — a flex container with
  wrapping: a number and a checkbox are narrow (`.sc-modal-field--narrow`, up to 320px), a
  select and a text are medium (up to 560px), lists, tags and multiline text — the whole row
  (`--wide`). There are no media queries: rows fill themselves under the width of the window,
  and a lonely field does not stretch to the whole screen thanks to `max-width`.
- **Elements of lists inside a component.** A list has four modes (`ui.layout`):
  `stack` — fields one under another (default), `grid` — a grid with a template and `colSpan`
  (large forms of DB editors), `compact` — a thin header "#N … basket" and fields that lay
  themselves out into rows (mobs), `row` — the whole element in one row (drop slot: item,
  quantity, chance; marker: position, health). The width of a cell is taken from the type of
  the field: a number and a checkbox are narrow, a select is medium, tags/lists/multiline
  text — the whole row; it is overridden through `ui.cellSize`. The button "Add" no longer
  stretches to the whole card (`.editor-list-add`).

## 9) Interface languages (EN — source, RU — translation)

The interface is written in English: this is the language of the sources and the default
language for a new user. Russian is a separate dictionary in the `localization/` folder that
is connected on the fly; the same mechanism works for any other language. The switcher is
shown exactly once per screen: in the studio — in the top panel (next to the reload button),
on the login screen — in its corner. An editor page opened inside the studio does not draw
its own switcher (the language is common); if it is opened as a separate file, the switcher
appears in its action panel. The choice is saved in `localStorage` (`editorStudio.lang`) and
applied in all tabs of the studio at once (the `storage` event).

### What the system consists of

```
localization/
  index.js     registry: sourceLanguage='en', defaultLanguage='en', manifest files
  lang_en.js   'en': empty dictionary (the source language translates nothing)
  lang_ru.js   'ru': ~2200 pairs "English text → Russian translation" + plurals
```

- **`localization/index.js`** — the registry of languages. Every language file calls
  `window.EditorCoreLocalization.register({ code, name, short, locale, strings, plurals, pluralIndex })`.
  The manifest `files` lists which files to connect: a browser cannot read the list of files
  of a folder (especially when opened from disk), so a new language is added in two steps —
  the file + a line in the manifest.
- **`editor-core/i18n.js`** — the engine: `EditorCore.I18n.t(text, vars)`, `.set(lang)`,
  `.toggle()`, `.locale()`, `.plural(n, one, many)`, `.onChange(fn)`. It translates the text
  of nodes, attributes (`title`, `placeholder`, `aria-label`, `alt`, `data-tooltip`),
  `<title>`, native `alert/confirm/prompt` and — through a `MutationObserver` — any node that
  the page added after loading.
- **`editor-core/page-loader.js`** — expands the manifest into tags
  `<script src="localization/lang_xx.js">` (in the synchronous branch — through
  `document.write` during parsing, in the asynchronous one — one script at a time), so pages
  do not need to list the languages themselves.
- **`localization/lang_ru.js`** — the Russian translation. The key is exactly the English text
  that is visible on the screen (spaces normalized). If there is no translation, the original
  English string is shown: the interface stays usable.

### How to add a language

1. Create `localization/lang_de.js` with the call
   `window.EditorCoreLocalization.register({ code: 'de', name: 'Deutsch', short: 'DE', locale: 'de-DE', strings: { 'Save': 'Speichern' } })`.
2. Add `'lang_de.js'` to the `files` array in `localization/index.js`.
3. That's all: the language appears in the switcher, and its choice is saved in
   `localStorage`. Missing pairs are taken from the English source, so it can be translated
   gradually.

### How to add the translation of a string

1. Find the English text in the interface (it is also the key).
2. Add the pair to `localization/lang_ru.js`: the key is the English text, the value is its
   Russian translation.
3. If the string is built in the code from values — write the key with `{0}`, `{1}` and call
   `EditorCore.I18n.t('Found: {0}', [count])`.
4. Nothing has to be marked in the markup. If a fragment cannot be translated (an example
   JSON, a table name) — put `data-i18n-skip` on the container.

### The rules everything rests on

- **Substitutions.** A key may contain `{0}`, `{1}` — such entries become templates and match
  the already rendered text (the rendered "Found: 12" is replaced by its Russian translation).
  The value uses the same `{0}`, `{1}` in the order of the substitutions in the key;
  substituted values are translated as well, so the profile name "Connection 2" inside a
  Russian phrase is translated by the same dictionary.
- **Choice of the template.** If several keys fit, the one that leaves the least text around
  the substitutions is taken: otherwise the generic "{0} · {1}" would intercept
  "ID 5 · World: <name>" and half of the string would stay English.
- **Composite labels.** A string glued from ready pieces ("World #3 · buy") is translated by
  the engine part by part — a separate key for every combination is not needed.
- **Values from the database are not translated.** The enumerations `Type`/`Group` of items,
  quest flags, mob effects and warehouse groups go back to the database, so they stay English
  in both modes. They are listed in `DATA_STRINGS` (`tools/check.mjs`), `DATA_TERMS`
  (`tools/i18n-audit.mjs`) and in the test `tests/i18n-ui-strings.test.cjs`.
- **Plurals.** `I18n.plural(n, 'line', 'lines')` returns the form by the rules of the
  language: Russian has three forms taken from `plurals` under the key of the English singular,
  English has one/other.
- **Dates and numbers.** `I18n.locale()` → `en-US` / `ru-RU`; it is used in date formatting.
- **Native dialogs** (`alert`, `confirm`, `prompt`) are translated on entry, so in the Russian
  mode no English windows remain, and in the English mode no Russian ones.
- **Server messages** (`{ ok: false, error: "…" }`) come in English (the source language) and
  are translated on the client by the catalog — the server does not depend on the language of
  the interface.

## 10) Data security

Everything that belongs to the editor itself lies in `data/`:

| File | What is inside |
| --- | --- |
| `editor-studio.sqlite` | administrator password (hash), access to the game DB, guest accounts, requests and correspondence |
| `db-config.json` | only for the initial import (old installations); contains the password of the game DB |
| `db-dumps/` | dumps of the game database |
| `change-requests/` | the old format of guest requests (after the migration) |

None of these files may be served by the web server. By default this is already so: the
directory has `data/.htaccess` with `Require all denied`, and the Docker config
(`apache-config.conf`) closes `/data` at the vhost level. In addition, `.sqlite` and
`db-config.json` are excluded from git — the config with the password does not get into the
repository (only `db-config.example.json` stays in the repository).

The protection is enabled by default in four places, so as not to depend on the configuration
of a particular hosting:

| Environment | What closes it |
| --- | --- |
| Apache (hosting, AllowOverride All) | `data/.htaccess`, `scenarios/.htaccess` |
| Docker (the image from this directory) | `apache-config.conf`: `<Directory data>` and `<Directory scenarios>` |
| Built-in server `php -S` | `router.php` (see "First run") |
| git | `.gitignore`: `data/*.sqlite*`, `data/*.json` (except `db-config.example.json`) |

**Nginx / FrankenPHP / Caddy do not read `.htaccess`** — if the editor stands behind them, the
ban has to be added to the site config:

```nginx
# nginx: nobody gets inside /data, PHP works through /api
location ^~ /data/ { deny all; return 404; }
# just in case: state files must not be served by a direct path either
location ~* \.(sqlite|sqlite-wal|sqlite-shm)$ { deny all; return 404; }
```

```caddy
# Caddyfile
@data path /data/*
respond @data 404
```

The check after installation (must be `403`/`404`, but not `200`):

```bash
curl -sI http://YOUR-SERVER/data/editor-studio.sqlite | head -1
curl -sI http://YOUR-SERVER/data/db-config.json | head -1
```

If you want to remove the database from the web root completely, the path can be overridden
with the environment variable `EDITOR_STUDIO_SQLITE` (for example,
`/var/lib/editor-studio/editor-studio.sqlite`) — then `data/` remains only for dumps and the
import. The permissions of the database file are set to `0640` on creation.

What is already done on the application side:

- the administrator password is stored only as a hash (`password_hash`), plain text is accepted
  only in old configs;
- password brute force is limited: `auth_throttle` (by IP and by the pair "IP + login");
- all changing requests are only a JSON-POST from the same host
  (`require_same_origin_json_post`), a guest cannot write to the game DB;
- SQL errors of the driver are not given to the client (only to the server log);
- the names of scenario files are sanitized (`api.php`), the size is limited;
- `api/map.php` serves files only from `maps/` and `data/mapres/`: the path and the name are
  checked (`..`, absolute paths and a substitution of the extension are rejected), the
  resulting file must stay inside the source directory, the binary map is rechecked by ETag;
- reading a map is available to the administrator and to a guest who has at least one tab with
  coordinates open; the separate `api/map-edit.php` allows only an admin-only write to the
  local map after checking the source SHA-256 and the tile-only changes; a backup is created,
  and the write is done by an atomic replace.

### Building CSS

Tailwind is shipped locally in `editor-core/tailwind.css` (the file is stored in Git). Node.js
is not required on the server. After changing classes in HTML/JS run from the directory
`web-tools/editor-studio`: `npm ci && npm run build:css`. The configuration of the theme and
of the forms plugin: `tailwind.config.cjs`.

## Typed references and replacement of temporary IDs

`editor-core/reference-schema.json` describes **which exactly** values in a record are
references to other sections. One schema is read by both the browser
(`editor-core/reference-data.js`) and the server (`api/reference-data.php`), so the rules do
not diverge:

- `codec: 'id'` — an ordinary reference field (`ItemID`, `WorldID`, `SlotHammer`,
  `NextQuestID`);
- `codec: 'csv'` — a list of IDs separated by commas (`EquippedModules`);
- `codec: 'brackets'` — serialized lists `[ID/…]`: craft ingredients, `Properties` of resource
  nodes, `Trades` of warehouses;
- `codec: 'pairs'` — JSON pairs `[[ID, count]]` and objects `{id|ItemID|item_id|key, …}`;
- `codec: 'json'` + `paths` — dotted paths (`use_scenario.world_id`,
  `move_to.*.defeat_bot.id`, `*.left_speaker_id`);
- `codec: 'json'` + `recursive` — keys of any level in scenarios (`item_id`, `quest_id`,
  `world_id`, `bot_id`, `item.id`);
- `tokens: true` — the substitutions `<item_N>`, `<bot_N>`, `<world_N>`, `<quest_N>` in the
  text of dialogs and scenarios.

**Only the described positions** are traversed. Quantity, chance, price, coordinates, level
and ordinary text are not replaced, even if a number looks like a reserved ID:
`[{2000000001}/2]` gives `[{81}/2]`, and `{"item_id":12,"value":2000000001}` stays unchanged.
Unparsed JSON and unknown formats are not rewritten at all.

What this gives in practice:

1. **Guest draft.** A new record is selected in lists and references under its temporary ID;
   the source form and the nested editors work with it as with an ordinary record.
2. **Sending.** `cr_normalize_ops` checks that every reference to a new record leads to a
   creation in the same request and to the same section, and also that the record is not
   deleted by the same request. The errors explain what to do ("wait for the approval of the
   related request or add the record to this draft").
3. **Order of applying.** `cr_order_ops` first creates the records without dependencies, then
   the dependent ones. References inside JSON/lists do not block the order: if the needed ID
   is not issued yet, the insert is done without it, and the value is written additionally by
   a separate `UPDATE` right after the ID is assigned — in the same transaction.
4. **Approval.** `cr_apply_sequence` replaces the temporary IDs with the real ones in all
   described positions, including the reference of a record to itself (`NextQuestID` of a new
   quest). The logic of the sequence does not depend on `mysqli`, so it is checked by tests.
5. **Analysis.** The administrator sees which temporary IDs will be replaced automatically
   (info) and where a reserved ID turned up in a place that is not a reference (warning) — for
   example, in free text or in unparsed JSON.

Locally a guest cannot delete a new record from the draft while another operation references
it (`Draft.removeOp`/`Draft.remove`): otherwise a reference without a target would get into
the request. The import of a draft checks the version of the file, rejects duplicates of
temporary IDs, reissues IDs on collisions (rewriting only the described references) and does
not allow "dangling" references.

### Checks

- `npm test` — tests of the core and of the pages on `node:test` (`tests/*.test.cjs`),
  including `tests/value-comparison.test.cjs` (the rule "NULL = '' = 0 = no changes" in the
  guest draft, in the edit of a request and when saving a form).
- `node tools/check.mjs` — the syntax of modules, the rules of the project and the languages:
  it checks `localization/*.js` (manifest ↔ files, the code and the `locale` of a language,
  Cyrillic in keys), fails on an English interface string without a Russian translation and
  on Russian text in the source.
- `tests/i18n-ui-strings.test.cjs` — the language system as a whole: the manifest and the
  language files are consistent, English is the source and the default, the dictionary has no
  Russian keys and no empty translations, the substitutions `{0}`/`{1}` match the original,
  no Russian text is left in the markup and in the code.
- `tests/i18n-roundtrip.test.cjs` — switching EN→RU→EN: every label is translated and returns
  to the source, including composite strings, templates, substituted values and plurals.
- `node tools/i18n-audit.mjs <pages>` — a run of the rendered pages in jsdom in two modes: in
  EN it looks for Cyrillic, in RU — labels that stayed English, and shows how many labels were
  rendered at all (0/0 — the page was not built, the check is empty). jsdom is installed
  separately: `npm install --no-save jsdom`.
- `tests/db-history.test.cjs` — the history tab: the labels of sections and of the author, the
  differences by column for creation, change and deletion (including the rule
  "NULL = '' = 0 = no value"), the reasons why a record cannot be reverted, the confirmation
  text, the grouping by days, the registration of the tab in the System group and the presence
  of a Russian translation of the labels.
- `tests/store-history.mjs` — the SQL of the change history on a real SQLite (in `php-wasm`
  there is no `pdo_sqlite` extension, so `api/store.php` is not launched there): schema v5,
  the insert of a record and its reading, filters by section, source and author, search, page
  navigation, the "reverted" marks, the limit of the size of the log and the update of an
  already existing database of schema v4.
- `node tests/php-harness.mjs` — PHP checks without a live server: `token_get_all()` over all
  files of `api/` (syntax) and the table of value comparison. It needs the package `php-wasm`
  (`npm install --no-save php-wasm`); without it the check is skipped. The change history is
  also checked here: the building of a record (label, `before`/`after`, cutting off a payload
  that is too large), the revert plan for creation, change, deletion, conflicts and a forced
  revert, as well as `cr_apply_sequence` — every element of a guest request gives a separate
  record with the previous values.
- `tests/guest-navigation.test.cjs` — the links "open the record" (request/guest modes),
  following `?record=&field=` and reverting one field in the guest draft.

### Collecting nodes

`nodes-collecting-editor.html` edits `tw_nodes_collecting` via the shared CRUD runtime.
Schema migration, map-settings import and switch preview options:
[docs/collecting-nodes.md](../../docs/collecting-nodes.md).

## Change history and revert

The tab **System → Change history** (`db-history.html`, administrator only) shows the log of
changes of the game DB and allows reverting any of them.

- **What is recorded.** Every change from the editors (`api/db-crud.php`: create/update/delete
  and the renaming of a craft group — one record per row) and every **element** of an accepted
  guest request (`api/change-requests.php` → `cr_apply()`): the guest is the author, the
  administrator is the one who applied. The record stores the section, the table, the ID, the
  label, the author, the source, `before`/`after` by column. For a deletion the full row is
  saved — otherwise there is nothing to restore it from.
- **Revert.** `create` → the deletion of the added record, `update` → the return of the
  previous values of the columns, `delete` → the insert of the row with its previous ID. The
  deletion does not write the primary key through `crud_insert`, so there is a separate
  `db_history_insert_with_id()` for it. The revert runs in one transaction and requires a
  JSON-POST with a CSRF token (`guard_write_actions`).
- **Conflicts.** If a column was changed again after the record of the log, the revert is
  rejected by default: the interface shows the conflicting fields, and a repeated confirmation
  ("Undo anyway") passes `force: true` and overwrites the newer values. The same mode works
  when the data changed because of a parallel edit in another tab.
- **Linearity.** A revert is the same record of the log (`source: revert`, `revert_of`), the
  original record is marked with `reverted_at`/`reverted_by`. Therefore a revert can be
  reverted: then the mark is removed from the change that it rolled back as well.
- **What does not get here — deliberately.** The tab "Player accounts" (`api/accounts.php`)
  changes the login, the password and the timeout code in `tw_accounts`: such values are not
  written to the log (restoring an old password hash is a leak, not a revert of an edit),
  accounts stay in the audit log. The restore of a dump (`api/db-maintenance.php`) and the
  transfer of data between databases (`api/db-sync.php`) are bulk operations with their own
  reports; reverting them record by record makes no sense.
- **Limitations.** If the payload is larger than 1 MB (a huge JSON in a row), the change stays
  in the log but is marked `revertable = 0` — there is not enough data to restore. A section
  that was removed from the resource map cannot be reverted either. The bulk synchronization
  (`api/db-sync.php`) is not written to this log: this is a transfer of data between
  databases, not an edit of one record.

## Related records and safe return

`editor-core/related-records.js` — the common module of transitions from fields. The icon ↗
next to the selected ID opens the record in a modal workspace. The forms of the source and of
the previous levels are **not reloaded**: values, selection, scroll and the state of dynamic
lists stay in the source documents. The button "Return to editing" (or Alt+← inside the
related editor) returns one level back. A changed related record has to be saved or the
closing without saving has to be confirmed. If there is no response from the editor, the
closing also requires a confirmation — a timeout does not mean "no changes".

- All existing editable lookup sources are supported: `items`, `bots` (the `bots_info`
  editor), `worlds`, `quests`, `quest_boards`.
- The connection goes through `DB.init` for common and custom DB combo/select, including quest
  tasks, recipes, mining, trades and scenario components.
- The position component connects the link to its own world selector.
- The substitutions `<item_N>`, `<bot_N>`, `<world_N>` in dialogs have a separate transition
  button: changing the substitution itself remains a separate action.
- For CSV fields (bot modules) the schema sets `ui.relatedListSource: 'items'`. Separate links
  by ID appear next to it; the CSV storage format does not change.
- For a new single custom numeric field one can use `data-related-source="items"` or
  `RelatedRecords.open(source, id, trigger)`.
- `skills` and `attributes` are reference books only: there are no separate editors for them
  in Studio, so non-working links are not shown for them.
- A guest can see a lookup in an editor available to them, but can open the related record
  **only if they have the right to its tab**. Server checks of access are not bypassed. Guest
  drafts use the existing CRUD overlay.

Nested transitions use one header with the chain of records and neighbouring iframes, not a
chain of nested headers. The limit is 8 levels, without a hidden eviction of edits. An open
workspace counts as unsaved work for the shell protocol: the studio will not evict such an
editor from the keep-alive cache. After the return the lookup and CRUD caches in the
source/previous editor are reset; combo labels are updated, but **not the form model**. Fields
of the source form that were changed in another record are not overwritten automatically.

### Checks

```bash
cd web-tools/editor-studio
npm ci
npm test
node tools/check.mjs
```

`jsdom` is included in devDependencies: DOM tests are no longer skipped in a normal
`npm ci`. An additional run of a real Chromium with a local API stand (without connecting to
the game DB):

```bash
npm install --no-save --package-lock=false puppeteer-core@25.16.0 @sparticuz/chromium@153.0.0 php-wasm@0.2.0
node tests/browser-related.mjs
node tests/php-harness.mjs
```

Both optional checks use local stands and **do not connect to the game DB**.
`npm install --no-save` does not change `package-lock.json`; they have to be installed with
one command, otherwise a repeated installation removes the previously added packages.

Chromium requires the system libraries NSS/NSPR. The browser test checks 360/390/768/1280 px,
the opening of world 0, nested transitions, cancelling/confirming the closing of a changed
record, the preservation of the source DOM and the UPDATE of world 0, transitions through the
native dialog of a board and the link quest → board, as well as the guest scenario: creating
a record in the draft, following the link ↗ to an **unsaved** record from another editor,
editing it in a nested window without creating a duplicate, saving a reserved ID in a CSV
field, sending the request, the check after the approval and the refusal for a tab that was
not granted to the guest. The guest makes no direct write to the DB.

Unit tests: `editor-stability.test.cjs` — validation, the lifecycle of forms, deterministic
HTTP/CSRF timeouts, notifications, nested dialogs and races of selection/saving;
`related-records.test.cjs` — guest rights, forged messages, the dirty-check timeout, dynamic
fields, CSV and the restoration of the focus; `db-combo-stability.test.cjs` — the order of
lookup responses, parallel initialization, cancellation on a repeated mount and the priority
of a nested form over the page-wide initialization; `reference-data.test.cjs` and
`guest-reference-apply.test.cjs` — the typed replacement of references, the check of the draft
after the approval, the protection from a repeated use of temporary IDs and world `0`.

`tests/php-harness.mjs` (php-wasm) checks the syntax of all `api/*.php`, the rules of value
comparison, the replacement of IDs of craft ingredients, **shared datasets** with the JS tests
(`tests/reference-fixtures.cjs`/`.mjs` — both implementations give the same result), the full
sequence of applying a request (`cr_apply_sequence`), the admissibility of IDs in a guest
draft and the warnings of the analysis about temporary IDs. For generic CRUD the ID bounds
(including world 0) and the update plan are checked: a missing row, a no-op, JSON and the
values for the history.

PHP WASM has no `mysqli`: the transactions and the HTTP responses of `db-crud.php` are not
executed on a live MySQL in these checks. The browser scenario uses a local API stand. Before
deploying CRUD changes a separate check on a test MySQL/InnoDB is needed; the game DB should
not be used for automatic tests.

### Compatibility with the current server

The editor uses the game tables from `mrpg_shared.sql`. The source dump supports `social` for
worlds, `ambient_chat` for the behaviour of mobs and `Equip potion Miner` for items, as does
the server code. For an **existing** standard database an update of the dump does not change
the structure automatically: make a backup and compare `SHOW CREATE TABLE` for `tw_worlds`,
`tw_bots_mobs` and `tw_items_list` with the dump. If necessary, update the ENUM/SET
definitions manually, keeping the order and all existing values and properties of the columns;
first check the changes on a test copy. DDL performs an implicit commit. Do not import the
whole dump over a working database.

In scenarios the `delay` of a step and the `execution_time` of a component are set **in server
ticks**, not in milliseconds; the number of seconds equals the number of ticks divided by the
server frequency. The values of already saved scenarios are not converted automatically.
