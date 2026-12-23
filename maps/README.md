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
