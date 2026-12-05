# Editor Studio • Core guide

## Goal

- A single UI/styles for all editors.
- One set of components + utilities in `editor-core/`.
- A minimum of copy-paste when creating a new editor.

## What to use

### 1) Connecting the Core

The recommended variant (a single set of modules + the order in one place):

```html
<script src="editor-core/page-loader.js"></script>
```

The loader connects the local styles and all `editor-core` modules in layers (base →
reference books → frame → data → page) and as the last step calls
`EditorCore.bootstrapEditor()`. This is the only entry point of the common wrapper: the
function is idempotent, takes no arguments and on a repeated call returns the same object, so
a page can call it without fear. There is no separate global alias
(`window.EditorCoreBootstrap`): the duplicate global only confused which of the two calls was
the "real" one. An initialization error goes to the console and to a notification, not to an
unhandled exception.

### 2) Quick start of a page

```js
const { fieldRenderOptions } = EditorCore.bootstrapEditor();
```

One line gives the common set of classes for fields. There are no own copies of classes and
no "modes" (`event`, `scenario`): the rendering profile in the core is one, so
`EditorCore.defaults.getFieldRenderOptions()` has no arguments either.

### 3) Forms from a schema (recommended)

If the editor is a "form by schema", use `EditorCore.FormRuntime`:

```js
const form = EditorCore.FormRuntime.mount(root, {
  fields: schemaFields,
  data: model,
  fieldOptions: fieldRenderOptions,
  onChange: (data, { path, value }) => { /* ... */ }
});
```

`FormRuntime` + `FieldRenderer` give:

- unified fields, validation, toggles
- `db_select` and `db_multiselect` (auto-loading from the DB)
- lists with add/remove and keeping `itemDefault`
- `form.validate({ focus: true })` before saving; `form.destroy()` when closing the editor

The `validate` rules set `required`, `min`, `max`, `integer`, `pattern` and the texts of
errors. An empty optional field is allowed, the number `0` is not considered empty. Hidden and
disabled fields do not block the saving. Errors get a linked `aria-describedby`/hint; a
repeated `mount` or `setData` does not accumulate handlers and keeps the focus and the cursor
position where possible.

## Quick CRUD editor (DB)

For standard tables (list + form + saving) use `EditorCore.DbEditor`:

```js
const { fieldRenderOptions } = EditorCore.bootstrapEditor();

const editor = EditorCore.DbEditor.mount(document.body, {
  resource: 'worlds',
  fields: schemaFields,
  fieldOptions: fieldRenderOptions,
  defaults: () => ({ Name: '', Path: '', Type: 'default' }),
  rowToModel: (row) => ({ ...row }),
  modelToPayload: (model) => ({ ...model })
});
```

Such a runtime already solves:

- loading of the list, search, selection of a record
- validation and saving / deletion with a block of a repeated operation
- a stable snapshot of the data and of the ID for the time of the request; an outdated response
  does not change the new record
- cancellation of the search and of the loads of reference books when the form changes
- the unified responsive layout (through `editor-template.css`)

`await editor.ready` waits for the first load. `editor.destroy()` frees the handlers, the
timers and the form; a repeated mounting on the same root first closes the previous runtime.
The formats of DB rows and the routes of guest drafts do not change.

### Network and cancellation

`EditorCore.Http.json/text/request` accept `timeout` (ms; 15000 by default) and `signal` from
an `AbortController`. The timeout covers getting the CSRF, the request and reading the body; a
cancelled write is not repeated after the CSRF refresh. For parallel requests the refresh of
the token is common, but the cancellation of one call does not cancel the others. `json`
returns `{ ok, status, error, data, cancelled, retryAfter }`; `request` throws an exception
with the same metadata on an error. The body of the Studio API is a JSON string or a plain
object; headers can be passed as an object or as `Headers`.

### Checks

From `web-tools/editor-studio`: `npm test`, `npm run check`, `npm run test:php`,
`npm run test:store`. The last two scripts use optional PHP WASM packages; the installation
is described in `STRUCTURE.md`. `npm run test:browser` runs a local Chromium scenario without
connecting to the game DB.

## Unsaved edits: the hint, leaving the page, the shell

Three things are needed by every editor, so they live in the core, not in the page:

```js
// 1. The "Data not saved" bar + the browser warning when closing the tab.
//    Auto-listening to input/clicks inside root marks the edits itself.
const dirty = EditorCore.Dirty.createPage(); // root/pill can be overridden in options
dirty.markDirty();
dirty.setClean();

// 2. The answer to the studio shell: it asks whether the tab can be closed.
EditorCore.Dirty.bindShellStatus(() => dirty.isDirty());

// 3. A confirmation before switching to another record.
if (!await EditorCore.Page.confirmDiscard(() => dirty.isDirty())) return;
```

`beforeUnload: true` replaces `Page.guardUnsaved`: the browser safeguard lives in the same
tracker. `Page.guardUnsaved` remains for editors with their own counter of edits, where there
is no common tracker; one should not set up both on one page.

`bindShellStatus` itself checks the source of the message and the format of the answer: the
page does not need to know about `postMessage`. If the editor is considered "dirty" also
during an operation, this is simply added to the passed function.

## DB Select (db_select)

- In the schema of the field specify `ui.dbKey` (preferable) or `ui.datasource`.

Example:

```js
QuestID: { type: 'db_select', label: 'Quest', ui: { dbKey: 'quest' }, validate: { required: true } }
```

The map of keys is stored in `editor-core/db-map.js`.

## Tags (tags / chips)

A universal widget for fields of the `SET`/array type (strings) and for lists of IDs (from the
DB).

**Capabilities:**

- search over the options
- adding/removing with a click
- keyboard: ↑/↓ to select, Enter to add, Backspace to remove the last one
- a responsive grid of options (several columns on wide screens)

### 1) Static list (manual options)

```js
Debuffs: {
  type: 'set',
  label: 'Debuffs',
  ui: EditorCore.presets.tags({
    options: ['Slowdown', 'Poison', 'Fire'],
    placeholder: 'Add a debuff…'
  })
}
```

### 2) Options from the DB (store an array of IDs)

```js
DropItems: {
  type: 'array',
  label: 'Drop: items',
  ui: EditorCore.presets.tags({
    datasource: 'item',   // DBMap key (or a direct source, for example 'items')
    valueType: 'number',  // the values will be numbers
    labelMode: 'id_name', // 'name' | 'id_name'
    placeholder: 'Add an item…'
  })
}
```

## PositionPicker (position on the map)

One element for all coordinates: the card of the pinned point, the world, the map button and
the manual input button. X/Y are stored in hidden inputs, so `FormRuntime`, validation and
guest edits work as usual.

**Through the schema (recommended):**

```js
Position: {
  type: 'vec2',
  label: 'Position on the map',
  ui: { step: 1, mapWorldPath: 'WorldID' }
}
```

- `mapWorldPath` links the "World" backdrop to an existing form field: the selection of the
  world in the card or in the map window is saved into `WorldID`.
- `ui.axes: { x: 'PosX', y: 'PosY' }` — for two separate DB columns.
- `ui.map: false` / `ui.world: false` hide the corresponding actions.

### Map flags

The flags are set in `ui` (or in `PositionPicker.render()`) and reach the map window through
`PointMap.open()`. Active flags are visible in the card as short labels — it is immediately
clear with which set of layers the map will open. The settings `safeTiles`, `showTiles`,
`highlightTiles`, `linkedTiles`, `radii`, `grid` and `snap` are set on every `vec2`
separately; the snapping toggle saved by the user is also isolated by `mapPickerTag` and by
the paths of the coordinates and is not carried accidentally into another editor.

| Flag | What it does | Where it is used |
| --- | --- | --- |
| `safeTiles: true` | Forbids COLLIDE(1)/DEATH(2)/UNHOOK(3): a point on them is not applied, but **is not reset** | mobs, NPCs, the position of a step and of task goals |
| `safeTiles: [2, 3]` or `blockTiles: [2]` | Own list of forbidden tile IDs | point scenarios |
| `showTiles: true` | Enable the gameplay layer on open, without forbidding placement | aethers, dungeons, warehouses, the scenario teleport |
| `highlightTiles: [209]` | Highlight the listed tile IDs; [] disables the highlighting. The IDs are the real `.map` indices: 209 is the mob spawn (not "Casino dice", that is 242) | positions of mobs, the `defeat_mobs` component |
| `highlightLayer: 'game'` | The layer the IDs from `highlightTiles` belong to. Mandatory if 199/200/201 are highlighted: they exist both in the gameplay layer (marks of collecting nodes) and as switch-layer types | mobs, aethers, warehouses, quest boards, scenarios |
| `linkedTiles: true` | In the section "Points on the map" show the existing coordinates of the highlighted tiles and enable the point editor (adding, moving, deleting, switch layer). If there are no matches, the list is empty, but the normal position picking stays available | mob spawn points, quest boards, warehouses, aethers and other entities tied to map tiles |
| `radii: [{ path: 'Radius', label: 'Spawn radius', color: '#52df9a', dash: [6, 4] }]` | An array of circles: each has its own radius (the form field `path` or a fixed `value`), line color, dash pattern (`[]` — solid), width and label | mobs (spawn + activity radius), the `defeat_mobs` scenario |
| `radii: [{ value: 320, label: 'Action radius', ... }]` | A fixed radius without a form field — for distances hard-coded in the server (warehouse, aether, quest board) | warehouses, aethers, quest boards |
| `grid: true` | Enable the 32×32 grid on open | mobs, NPCs, tasks, dungeon doors |
| `snap: true` | Enable snapping to tile centers on open | mobs, NPCs, tasks, dungeon doors |

Radii are declared **only** with the `radii` array. The single keys `radiusPath`,
`activeRadiusPath`, `radius` and `radiusActive` were removed from the config: old declarations
have to be rewritten to `radii` (one element per circle), otherwise the map window simply
does not draw a circle.

The map window consists of three levels: the header (the point and the camera), the panel
**"Map tools"** and the footer with X/Y and the buttons "Apply / Cancel". On a phone the
panel becomes a full-width sheet between the header and the footer (its height is calculated
by `picker.js` from the real sizes of the header and of the footer), the body of the sections
scrolls inside, and the buttons "Apply / Cancel" and the warning about a forbidden tile always
stay in sight. In the panel there is one switch **"Map click"** — *Places the point · Places a
tile · Measures* — and separate sections. Therefore a click on the map always means exactly
one thing, and the tools do not argue with each other:

- **Point settings** (collapsed) — the grid, snapping to tile centers, "Center in tile", the
  undo history, "Original point", copying X/Y.
- **Points on the map** (`linkedTiles: true` + `highlightTiles`) — the list of coordinates of
  the tiles already placed on the map, **"Use this point"** moves the selected one into the
  record.
- **Points and switch tiles** (non-empty `highlightTiles`) — the full editor of map points,
  but **only what is declared** is edited: the list of IDs in the gameplay layer and the list
  of types in the switch layer are built from `highlightTiles`. A layer without declared IDs
  is not available; if there are no declarations at all, only placing the position remains.
  In the gameplay layer these are entities (192–198 pickups, bot walls and resource marks,
  208/209/211 spawns, 241–243 rhythm field and casino), in the switch layer — the declared
  types (199 plants, 200 ore, 201 fish, zones 22–25) and **any switch number 1–255**, as in
  the editor of collecting nodes. A click on an empty cell places a point, on an occupied one
  selects it; the selected point can be moved by dragging, deleted (`Delete`) or reverted to
  its original look. Water, zones and walls are not considered an editable cell: a click on
  them explains that this is the geometry of the map, and a click on an undeclared ID — that
  it is not in `highlightTiles`. The keys `1`/`2` switch the layer, `R` resets the draft, `Esc`
  asks for a confirmation when there are unsaved edits. Collision tiles 1–3 are not edited,
  and for a switch tile only the number and the type change — the flags and the delay stay as
  in the map. The draft is compared with the live map: on a divergence "Apply" is blocked and
  does not overwrite other people's edits.
- **Map visibility** — the gameplay layer of the `.map` and the camera jump to the spawn.
- **Measure distance** — `M`, length/tiles/ΔX/ΔY, "B → position".
- **Radius preview** — an additional circle, the record field is not changed.
- **Decoration layers** — hiding background and foreground layers in this window.

Without `showTiles: true` the gameplay layer is off, without `grid: true` the grid is off;
`safeTiles`, `highlightTiles`, `linkedTiles` and `radii` do not change these initial states
and do not open the panel. `linkedTiles: true` uses the IDs from `highlightTiles`: the list of
selectable positions is built from the gameplay layer of the map, every coordinate corresponds
to the center of a tile. If the map does not have a single ID from `highlightTiles` yet, the
placement toggle is not available: the map cannot be used to create the first such point, but
X/Y are picked with a normal click. Any edit of a point first stays a draft. "Apply" atomically
saves both layers (gameplay and switch) and the coordinates, "Cancel" discards the draft. The
server accepts adding, moving and deleting only for the entities from `X-Map-Allowed-Tiles` and
does not allow changing the structure of the map, the flags of cells and other resources.
Writing the map is available only to the administrator and only for a local file with write
permission; a backup is created before the change. Remote maps through map-api stay read-only.
A running game server will apply the file the next time this world is loaded. For example,
`ui: { showTiles: true, grid: true }` enables both tools for a specific `vec2`, and an empty
`ui: {}` leaves both off. The grid is not restored from a previous visit of the map.

An example for a mob:

```js
Position: {
  type: 'vec2', label: 'Position (X, Y)',
  ui: {
    axes: { x: 'PositionX', y: 'PositionY' }, mapWorldPath: 'WorldID',
    safeTiles: true, highlightTiles: [209], linkedTiles: true,
    // The spawn radius is green, the activity radius is blue: the color, the dash
    // and the label are set here, so there are never "unnamed" circles on the map.
    radii: [
      { path: 'Radius', label: 'Spawn radius', color: '#52df9a', dash: [6, 4] },
      { path: 'ActiveRadius', label: 'Active radius', color: '#6f8cff', dash: [3, 3], lineWidth: 1.5 }
    ],
    grid: true, snap: true
  }
}
```

A point on a forbidden tile stays in the hidden X/Y: `editor-map:validity` only highlights the
card (`is-invalid`), and "Apply" in the map is blocked until the point is moved. Manual input
of coordinates always works — this is the way to fix the value if the world map is not
available.

**Programmatically (custom editors):**

```js
const picker = EditorCore.PositionPicker.create({
  label: 'Target point',
  xPath: 'move_to.0.x',
  yPath: 'move_to.0.y',
  worldPath: 'move_to.0.world_id',
  worldId: 0,
  step: 1,
  compact: true,
  safeTiles: true,
  xInputHtml: '<input type="number" data-position-axis="x" data-map-axis="x" ... hidden>',
  yInputHtml: '<input type="number" data-position-axis="y" data-map-axis="y" ... hidden>',
});
host.appendChild(picker);

EditorCore.PositionPicker.onWorldChange(picker, (worldId) => saveWorld(worldId));
EditorCore.PositionPicker.setWorldId(picker, 3);
EditorCore.PositionPicker.openMap(picker, { worldId: 3, mapOptions: { safe: [1, 2, 3] } });
EditorCore.PositionPicker.setValue(picker, { x: 100, y: 200 });
EditorCore.PositionPicker.getMapOptions(picker); // the flags the element was created with
```

The element itself subscribes to `editor-map:applied`, `editor-map:world`,
`editor-map:validity` and `editor-map:closed`, so the point, the world and the validity state
selected in the map return to the form without additional code.

Architecture: `PositionPicker` is the only UI element and the only point of opening the map
(`PointMap.open()`). `PointMap` is only the dialog with an iframe; it does not look for world
fields and does not load the DB. The shared cache of the list of worlds, the parsing of IDs
(including world 0) and the "last selected world" live in `editor-core/map-worlds.js`. The map
button is handled by the element itself — there is no second global click listener.

## Map of the core modules

A module is one responsibility. If something is tempting to copy from page to page, the place
of the new helper is in this list, not in a third copy.

| Layer | Modules | What they are responsible for |
| --- | --- | --- |
| Base | `http.js`, `utils.js`, `tailwind-theme.js` | requests and CSRF, common utilities (escaping, numbers, paths, dirty edits), the dark theme |
| Reference books | `reference-data.js`, `guest-mode.js`, `change-markers.js`, `request-context.js`, `deep-link.js` | values from the DB, guest edits, marks of changed fields, the context of a request, following the link `?record=` |
| Frame | `registry.js`, `core.js`, `field-renderer.js`, `dependent-select.js`, `form-runtime.js`, `dialog-editor.js` | registries, the application factory, fields from a schema, dependent selects, forms, dialogs |
| Data | `db.js`, `db-crud.js`, `db-map.js`, `related-records.js`, `ui.js`, `validation.js`, `ui-manager.js`, `defaults.js` | selects from the DB, CRUD, the map of tables, related records, modals and toasts, checks, default values |
| Page | `page-loader.js`, `page-kit.js`, `i18n.js`, `help.js`, `bootstrap.js` | connecting the modules, page helpers (`esc`, `byId`, `fmtDate`, `confirmDiscard`), language, help, the common wrapper |
| Editor | `db-editor-runtime.js`, `db-sync.js`, `db-history.js`, `request-workbench.js` | list + record form, synchronization, change history, the "Requests" tab |
| Map | `map-worlds.js`, `point-map.js`, `position-picker.js`, `blueprint-view.js` | worlds, map rendering, position picking, the scenario blueprint |
| Other | `collecting-properties.js`, `scenario-events.js`, `studio-palette.js` | the format of resource properties, scenario events, the command palette of the shell |

## Page rules (checked by `tools/check.mjs`)

A page does not create its own where there is a common tool:

```js
const $ = EditorCore.Page.byId;              // instead of (id) => document.getElementById(id)
const esc = EditorCore.Page.esc;             // instead of an own escaping function
const { fieldRenderOptions } = EditorCore.bootstrapEditor();
const dirty = EditorCore.Dirty.create({ pill, beforeUnload: true }); // without ?.create and stubs
const id = EditorCore.utils.toPositiveInt(value);   // "ID or null"
const number = EditorCore.utils.toPositiveNumber(value);
```

The linter fails if the following appears in a page again:

- `window.EditorCoreBootstrap` or `bootstrapEditor({ mode })` — there are no modes;
- `EditorCore.Dirty?.create` with a hand-made stub;
- an own function of HTML escaping;
- `data-mode` on the `page-loader.js` tag (nobody read the attribute);
- an own handler of `editor-shell:dirty-status` or an own confirmation of losing edits.

## How to add a new editor to Studio

1. Create the file `my-editor.html`.
2. Add it to `studio.manifest.js` into the needed group.
3. Use the set `editor-core/*.js` + `FormRuntime`.

---

## Editor Template (layout) — the single responsive layout

`editor-core/editor-template.css` holds a thin layer of markup/layout:

- `.editor-page` — the common container of a page
- `.editor-shell` — the Sidebar + Main grid (collapses on mobile)
- `.editor-section` — sections of a form
- `.editor-form-grid-2` — a quick 2-column grid for forms

To enable the color presets, simply set the attribute:

```html
<body class="editor-theme" data-editor="crafts">
```

### Lists as a table (even rows)

For any `type:'list'` the table mode can be enabled:

```js
RequiredItemsArr: {
  type: 'list',
  ui: {
    listMode: 'table',
    tableHeader: ['Item', 'Qty'],
    tableColsMd: 'minmax(0,1fr) 160px'
  },
  itemFields: { ... }
}
```

This gives even columns on the desktop and a neat stack on a phone.
