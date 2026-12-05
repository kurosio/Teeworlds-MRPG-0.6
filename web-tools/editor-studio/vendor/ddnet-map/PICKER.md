# Picking a point on the map

Coordinate changes stay inside the window until **Apply** is pressed. **Cancel** does not change
the editor fields. The coordinates in the database are world pixels, not tile indices.

> UI labels in this document are given in English. The picker shows Russian labels unless the
> address contains `lang=en`.

## Point settings

These toggles are in the **Point settings** section of the **Map tools** panel (the section is
collapsed so that it does not get in the way of picking a position).

- **32×32 grid** (`G`): lines on tile borders. When zoomed far out, only lines with a larger
  step that is a multiple of 32 are kept.
- **Tile centers** (`S`): a click and a drag of the marker snap to the center of the selected
  tile: `floor(coordinate / 32) * 32 + 16`. It works with negative coordinates as well. Holding
  **Alt** disables snapping temporarily.
- **Center in tile**: aligns the current point once, without enabling snapping.
- **Shift + arrows**: move the point by one tile (32 px); with snapping enabled the point is
  aligned to tile centers. **Alt + arrows**: a precise step of 1 px. Plain arrows still move the
  camera.
- **↶ / ↷**, **Ctrl/Cmd+Z**, **Ctrl/Cmd+Shift+Z** or **Ctrl/Cmd+Y**: undo and redo. The history
  is limited to 100 states. Dragging the marker and editing one field until it loses focus are
  one step each.
- **Original point**: returns to the position the window was opened with; this action can also be
  undone. If there was no original point, it clears the selection.
- **Copy X, Y**: copies the pixel coordinates; requires an available browser Clipboard API.
- The tile under the cursor is highlighted (when the grid is on), and its index and coordinates
  are shown. Without a cursor the tile index of the current point is shown.
- The X/Y fields remain precise manual input without automatic snapping. **Enter** applies the
  point, **Escape** closes the window (if the "tile" or "measure" tool is selected, the first
  `Esc` returns to normal position picking).
- **F** — whole map, **C** — to the point, **+ / −** — zoom, **M** — measure.

The user's snapping state is saved locally and separately for every position field
(`mapPickerTag` + the X/Y paths), so picking in one editor does not switch snapping in another.
The grid is off on every open unless the editor explicitly passes `grid=1`; the previous grid
state is not restored. On a touch screen the toggles work and a short tap places the point;
panning stays in the map renderer.

## Checks

Run from the repository root:

```sh
node --test web-tools/editor-studio/tests/*.test.cjs
node web-tools/editor-studio/tools/map-picker-check.mjs
node web-tools/editor-studio/tools/map-save-check.mjs
```

`map-save-check.mjs` is a round-trip check of writing: the client patches `maps/main.map` (a
real 101 MiB datafile), the result is compared by tables and blocks, and after `reload()` the
second edit is calculated from the already saved map. Invalid edits (a foreign cell, out of
bounds) are checked separately: the writer must reject them before sending. The UI tests use a
mock of the DOM and of the camera; they do not replace a WebGL and visual check with a real map
in a browser.

## Editor flags (address parameters)

`editor-core/point-map.js` passes the flags from the declaration of the position UI element
(`EditorCore.PositionPicker`) into the address of `picker.html`. They enable exactly the dynamic
layers a specific editor needs.

- **safe** — a comma-separated list of gameplay tile IDs on which the point must not be placed.
  The flag `safeTiles: true` in the schema becomes `safe=1,2,3` (1 — COLLIDE/solid, 2 —
  DEATH, 3 — UNHOOK/no-hook); a custom list can be passed as well. With the gameplay layer on,
  forbidden tiles are drawn in red; regardless of the layer, the tile under the cursor is
  highlighted in advance, and a point on a forbidden tile is marked with a large red marker
  with a cross and a label of the coordinates. **The coordinates are not reset**: X/Y stay in
  the fields and the marker stays in place — only the **Apply** button is blocked until the
  point is moved to a free tile. `editor-map:validity {valid, tile}` is sent to the parent.
- **tiles=1** — enable the gameplay layer on open (without forbidding placement). Without this
  parameter the layer is off; `safe`, `highlightTiles` and `radius` do not enable it.
- **highlightTiles=209** — outline the selected tile IDs with green rings; visible even when
  zoomed out, where the normal label of the gameplay layer is no longer readable. The IDs are
  the real `.map` indices (see the tile table below), not ordinal numbers.
- **highlightLayer=game|switch** — the layer the IDs from `highlightTiles` belong to. Optional
  but important: 199/200/201 exist both in the gameplay layer (marks of collecting nodes) and
  as switch-layer types. Without the flag the panel splits the IDs by the switch catalog
  (historical behaviour); with `game` it edits only the gameplay layer, with `switch` only the
  switch layer. All editors that highlight gameplay-layer tiles (mobs, aetries, warehouses,
  quest boards, scenarios) pass `highlightLayer: 'game'` explicitly.
- **linkedTiles=1** — enable the list of coordinates for the IDs from `highlightTiles`. The list
  allows picking an existing point and moving it into the X/Y of the record. The setting is
  available only when the source map already has at least one matching tile (and there is an
  editable game layer); without them the position can still be picked with a normal click. In
  the mobs example the ID 209 is `ENTITY_SPAWN_MOBS`. The first 10 000 matches limit the size of
  the list.
- Added cells are visible only as a draft in the open window. **Apply** saves the map changes
  atomically and then applies the X/Y of the record. **Cancel** discards the draft. Occupied
  cells are not overwritten; the tile must be chosen from `highlightTiles`. Saving requires the
  administrator role, a local map file and write permission on the folder. A remote map-api
  stays read-only. The size of the saved map is limited to 48 MiB on disk (below the standard
  PHP `post_max_size`) and 512 MiB of uncompressed data (main.map is 101 MiB). Before writing, a
  backup is created in `data/map-backups/`, and the checksum is verified both before and
  immediately before the atomic replace. A running game server will see the file the next time
  this world is loaded.
- **radii=[...]** — the only way to set radii: a JSON array of circles around the point. Each
  element is `{ value, label, color, dash, lineWidth, fill }` — the radius in pixels, the label
  next to the circle, the line color, the dash pattern (`[]` — a solid line), the line width
  and the fill color (`false` — outline only). The array comes from `ui.radii` of the position
  declaration, so one window shows as many radii as the editor declared and labels each of them
  in its own way (spawn radius, activity radius, action radius, interaction radius…). Values
  of `0` and empty fields are not drawn.
- The single parameters `radius` / `radiusActive` no longer exist: they were removed from the
  editor config and are not read by the map window. Everything that has to be shown must be
  declared in the `radii` array.
- **grid=0|1**, **snap=0|1** — the initial states of the grid and of snapping to tile centers.
  Without `grid=1` the grid is off. An explicit `snap` takes precedence over the saved browser
  setting; the user can switch the tools in the open window.

If the map has no gameplay layer, `safe` blocks nothing (there is nothing to check) — the
window stays usable. The flags need no new database requests: the gameplay layer already lies
in the loaded `.map` file.

## The "Map tools" panel

The window consists of three levels, each with its own responsibility:

1. **Header** — the map and the camera: X/Y under the cursor, zoom, "Whole map" (`F`), "To
   point" (`C`).
2. **The "Map tools" panel** — one switch **Map click** (point / tile / measure) and the
   sections with settings. The panel is collapsed with the `▾` button and remembers its state in
   the browser.
3. **Footer** — the X/Y of the record, the warning about a forbidden tile and
   **Apply / Cancel**.

Earlier all toggles lay in one row inside `<details>`: enabling the measurement conflicted with
the tile placement mode, and "Gameplay layer", "Radius" and "Layers" were mixed with the point
settings. Now every tool has its own section, and a click on the map has **exactly one
meaning** — the one selected by the switch. The modes do not hijack the camera: a held left
mouse button or a touch always pans the map, except for the start of dragging a declared point
in the edit mode.

### Phones and narrow screens

The layout does not rely on fixed margins: `picker.js` measures the real heights of the header
`.pk-bar` and of the footer `.pk-foot` and writes them into the variables `--pk-dock-top` /
`--pk-dock-max` (plus `--pk-hint-top` / `--pk-hint-left` for the mode hint). The recalculation
runs on `resize`, `orientationchange`, when the on-screen keyboard appears or hides
(`visualViewport`) and through a `ResizeObserver` on the header, the footer and the panel
itself.

- **Up to 640px** the panel is a full-width sheet between the header and the footer: the header
  stays on top, the body of the sections scrolls inside, and the footer with **Apply** is never
  covered. The X/Y coordinates in the header move to their own line, in the footer X and Y
  share a line, the warning about a forbidden tile takes the second line, the buttons the third
  (40px).
- **Up to 380px** the map icon is hidden, the zoom buttons and the coordinates are more compact.
- **`pointer: coarse`** raises the input fields to 16px and the buttons to 40px: otherwise iOS
  zooms the page on focus and the map window "slides away".
- `env(safe-area-inset-*)` is taken into account (notch, rounded corners, gesture bar) —
  `viewport-fit=cover` is enabled in `picker.html`, and the height is calculated in `dvh`.

If there is very little room between the header and the footer (phone landscape), the panel
moves up, but its bottom stays above the footer, and its height is at least 96px with inner
scrolling.

### Map click

| Mode | What a click does | Who handles it |
| --- | --- | --- |
| **Places the point** | places/moves the point of the record (default) | `picker.js` |
| **Places a tile** | point editor: places/selects/moves/deletes gameplay-layer points and switch tiles. Dragging starts only from an occupied declared cell; pressing an empty cell or a foreign entity with the left button or a finger pans the camera (a click still places a tile) | `picker-workbench.js` |
| **Measures** | the first click is A, the second is B; the position does not change. Dragging with the left button or a finger pans the camera, a point A/B is placed only by a short tap (< 6 px) | `picker-measure.js` |

In all three modes the camera is panned with a held left button or a finger — the gesture
always goes to the map renderer, except for the start of dragging a declared point in the tile
mode.

The modes are mutually exclusive: enabling one disables the other. `Esc` returns to normal
position picking (and only the next `Esc` closes the window), `M` turns the measurement on and
off. Pressing the active tool again also returns to the point mode.

### Panel sections

- **Point settings** (collapsed) — grid `G`, snapping to centers `S`, "Center in tile", history
  `↶ / ↷`, "Original point", "Copy X, Y".
- **Points on the map** — appears only with `linkedTiles: true` and a non-empty
  `highlightTiles`. The list of coordinates of the tiles already placed on the map (for example
  `ENTITY_SPAWN_MOBS`, ID 209). Picking a point and pressing **"Use this point"** moves its
  coordinates into the record and brings the camera there.
- **Points and switch tiles** — appears with a non-empty `highlightTiles`. Editing is strictly
  limited to the declared IDs: in the gameplay layer the **"Tile"** list contains only IDs from
  `highlightTiles` (192–198 pickups, bot walls and resource marks; 208/209/211 spawns; 241–243
  rhythm field and casino), in the switch layer only the declared types (199 plants, 200 ore,
  201 fish, zones 22–25). The labels come from `picker-tile-catalog.js`, so "Mob spawn" is
  selected and not "Casino dice" (that is 242). The **switch number** changes freely, 1–255:
  it is what links the tile to a collecting node. A layer for which `highlightTiles` has no ID
  is not available; if there are no declarations at all, only placing the position with a normal
  click remains. A click on an empty cell places the selected value, a click on an occupied
  cell selects it. The selected point can be **dragged** with the mouse or a finger to a free
  cell, **deleted** with the button or the `Delete` key, and **reverted** to its original state.
  **"Discard edits"** (or `R`) drops the whole draft.

  Only declared IDs can be edited: a click on water, a zone or a wall does not select the cell
  ("it is part of the map"), and a click on a foreign entity or a foreign switch-tile type
  answers that the ID is not declared in `highlightTiles`. Collision tiles 1–3 are not edited
  either, and the flags and the delay of switch tiles are not changed: only the number and the
  type are edited. The keys `1`/`2` switch the edit layer, `Esc` returns to position picking, and
  with unsaved edits `Esc`/Cancel first ask for a confirmation. Before sending, the plan is
  checked once more (map bounds, duplicate cells, allowed IDs); if the draft has drifted from
  the live map, **Apply** is blocked until the window is reloaded.
- **Tile table** (`picker-tile-catalog.js`, source — `src/game/mapitems.h`): the gameplay-layer
  index = `ENTITY_OFFSET (191) + ENTITY_*`.

  | ID | Meaning | ID | Meaning |
  |----|---------|----|---------|
  | 192 | armor | 208 | player spawn |
  | 193 | health | 209 | mob spawn |
  | 194 | shotgun | 211 | prison spawn |
  | 195 | grenade | 241 | rhythm field |
  | 196 | laser | 242 | casino dice |
  | 197 | NPC wall | 243 | casino roulette |
  | 198 | mob wall | 199–201 | plants, ore, fish |
  | 1–3 | solid, death, no-hook | 210 | does not exist |

  IDs 199–201 occur both in the gameplay layer (marks of collecting nodes) and as switch-layer
  types. 209 is the mob spawn: it is the ID declared in `highlightTiles` by the mobs editor, and
  it must not be labelled "Casino dice".
- **Map visibility** — the gameplay layer of the `.map` (1 solid, 2 death, 3 no-hook, 209 mob
  spawn; other IDs are blue) and **"To spawn"** (moves only the camera). When zoomed far out,
  the overlay asks to zoom in.
- **Measure distance** — **"Measure"** (`M`), **"From selected point"**, **"B → position"** (an
  explicit action, it goes into the undo history) and **"Clear measurement"**. Output: the
  length in px and in tiles, ΔX and ΔY.
- **Radius preview** — an additional circle around the point (0–100000). If the number matches
  a declared radius, the duplicate is not drawn. The record field is not changed.
- **Decoration layers** — checkboxes of groups/layers and **"Show all layers"**. It applies
  only in the open window.

### What the editor declares

Radii still come only as the `radii` array (see above), and the visibility of the gameplay
layer is enabled only by an explicit `showTiles: true` — `safe`, `highlightTiles` and `radii`
do not open the panel by themselves. The bounds of the "Whole map" view are taken from the
gameplay layer when it exists, so that the parallax background does not shrink the usable area.

### Saving tiles

Until "Apply" is pressed the file on the server does not change. **Apply** saves both layers
(gameplay and switch) atomically and applies the X/Y of the record, **Cancel** discards the
draft. The server allows adding, moving and deleting entities in the gameplay layer and any
edits of the number/type in the switch layer, but only for the IDs from
`X-Map-Allowed-Tiles`; cell flags, map tables and other resources must stay byte for byte.
After a successful write the window re-reads the datafile, so the next edit is calculated from
the already saved map. The administrator role, a local map file and write permission on the
folder are required; a remote map-api stays read-only. The map size is limited to 48 MiB on
disk and 512 MiB of uncompressed data, a backup is created in `data/map-backups/` before
writing, and the checksum is verified both before and immediately before the atomic replace. A
running game server will see the file the next time this world is loaded.

## Modules

| File | Responsibility |
| --- | --- |
| `picker.js` | the map window, the camera, the point of the record, the history, the point mode, the tool switch, the radii |
| `picker-measure.js` | distance measurement (own mouse/touch handlers, does not touch the position) |
| `picker-workbench.js` | point editor: layers, selection, mouse/touch, draft, lists |
| `picker-tiles.js` | pure model of the draft (add/move/delete/restore, no DOM) |
| `picker-tile-catalog.js` | catalog of gameplay-layer and switch-layer IDs with labels |
| `picker-map.js` | camera geometry, "whole map" zoom, map bounds |
| `picker-text.js` | RU/EN dictionary of the panel (one source of labels) |
| `picker-overlays.js` | drawing and geometry functions |
| `picker-map-edit.js` | byte writer of the map: gameplay and switch layer in a DDNet datafile |
| `picker-model.js` | pure geometry of the point and a limited history (no DOM) |

### Resource node switch previews

`highlightLayer=switch&highlightTiles=200&switchShowID=1&preview=1`
selects ore tiles (`191 + ENTITY_ORE`) with switch number 1 and draws their
locations with numbered labels. `highlightTiles=199,200,201` without
`switchShowID` displays plants, ores and fish of all switch numbers. Switch
data is read separately from gameplay tiles (including old tilemap v2 layouts).
`preview=1` disables coordinate placement/apply; pan, zoom, layers and measuring
remain available. Without `highlightLayer=switch`, existing gameplay highlights
are unchanged. See [collecting nodes](../../../../docs/collecting-nodes.md).
