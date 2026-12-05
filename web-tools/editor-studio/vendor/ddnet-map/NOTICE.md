# DDNet Web Map Preview (vendored)

`web-tools/editor-studio/vendor/ddnet-map/` holds a reduced copy of the DDNet map renderer.
It is needed to pick coordinates "right on the map" in the editors
(`editor-core/point-map.js`).

Source: <https://github.com/Djahmo/DDNet-Web-Map-Preview> (branch `master`), directory `core/`.
The original renderer is `twwebgl.js` from the DDNet/Teeworlds client (the same `.map`
structures: datafile v4, groups, layers, tiles, quads).

## What was taken

| file | purpose | license |
| --- | --- | --- |
| `twwebgl.js` | parsing and WebGL rendering of the map, camera, zoom | DDNet/Teeworlds, zlib |
| `twdatafile.js` | datafile v4 container | DDNet/Teeworlds, zlib |
| `dataviewext.js` | little-endian reads from `DataView` | DDNet/Teeworlds, zlib |
| `zlib.min.js` | unpacking of compressed map data | MIT (imaya/zlib.js) |
| `gl-matrix.min.js` | camera matrices | MIT |
| `jquery-4.0.0-slim.min.js` | mouse/touch events in the renderer | MIT |
| `jquery.mousewheel.js` | mouse wheel | MIT |

`crc32.min.js` is **not** vendored: it was needed only for the debug print of the checksum
(Apache-2.0). In `twdatafile.js` the check is wrapped in `typeof`.

## What was changed

- `twdatafile.js` — the debug `console.log` calls were removed, and the CRC32 calculation runs
  only when the `CRC32` library is loaded. The changes are marked `PATCH (Editor Studio)`.
- `picker.html`, `picker.css`, `picker.js` — our own files: a full-screen map with a point,
  panning, wheel zoom and the buttons "Apply / Cancel" (the picker shows Russian labels
  unless the address contains `lang=en`). The original
  `index.html`/`bootstrap.js`/`config.js` are not used — the editor sets `window.twConfig`
  itself instead (including the address of the `mapres` images, so that the map is drawn
  without internet access).

## How it works in the editor

1. The editor page opens `vendor/ddnet-map/picker.html` in a modal window.
2. The address passes: `map` (address of the `.map` through `api/map-file.php`), `mapres`
   (address of the textures through `api/map-asset.php`), `x`, `y`, `world`, `lang`.
3. The viewer loads the `.map` with the same XHR as the original library, puts the camera on
   the point and draws a crosshair.
4. A click on the map (or an edit of the X/Y fields) moves the point; "Apply" sends
   the coordinates to the parent window through `postMessage`.

Maps are taken from the game repository (`maps/`), textures from `data/mapres/`
(see `api/map-file.php` and `api/map-asset.php`, where the paths are configurable).
