# Maps and multiworlds

## Where maps live

- Maps live under `maps/`.
- The `dungeons/`, `minigames/`, `pvp/`, `rhythm/`, and `worlds/` directories organize map
  assets by use; their directory names do not replace the database record's `Path`.

## How a world is registered

- A world is not registered by adding its file to a JSON list.
- The running server loads world records from the `tw_worlds` table in the shared database
  (`mrpg_shared.sql`).
- Each record's `Path` points to a map file relative to `maps/` (for example,
  `worlds/Forest.map`).
- The `ID` is the world identifier used by other world-specific database records, so preserve
  it when editing or migrating world data.
- A map file alone does not create a world or update its database configuration.

## Adding a world

1. Install the `.map` file at the path that the database record references (relative to
   `maps/`).
2. Create or update the corresponding `tw_worlds` row with the required world metadata.
3. Keep the record and the file path in sync.
4. Review foreign-key and `WorldID` references before changing an existing world's ID.

## World lifetime

Keep IDs consecutive starting at zero. Tutorial (0) and Main (1) must both exist.
The server keeps the world catalog, quest definitions, house records and travel
routes available for menus and navigation. Only Tutorial and Main need their maps
at startup. A heavy reload also restores maps for connected clients.

Use `CPlayer::ChangeWorld(ID, optionalPosition)` for gameplay and console commands.
The player stays in the source world while the destination is prepared. Requests
for the same destination share the load. A failed transfer leaves the player's
spawn position and travel history unchanged.

`CWorldLoader` prepares map data, collision and pathfinding in a worker. Resource
node queries use the database completion queue. The game thread attaches these
resources in `CGS::ActivateWorld`. Release world-owned objects and cancel their
callbacks in `CGS::DeactivateWorld` before the map is closed. Clients downloading
a map count as occupants. Bots do not keep a world alive.

For a local smoke test, run an isolated server with the example schemas,
`sv_show_world_when_connect 3`, an empty join password, UDP port 8310 and a
plain text server log. Run `python3 tests/world_lifecycle.py /path/to/server.log 3`.
It connects two clients and repeats the load and release cycle after disconnect.
