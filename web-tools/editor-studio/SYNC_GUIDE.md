# Synchronization between databases

## Overview

The synchronization module allows applying changes from one database to another safely. All
CRUD operations (create, update, delete) are automatically recorded in the change history and
can be applied to the target DB after checking the compatibility of the structures.

## Architecture

### Components

1. **`api/db-sync.php`** — the server API:
   - comparison of DB structures (schema comparison)
   - safe applying of operations to the target DB
   - management of connection profiles
   - validation and transactions

2. **`editor-core/db-sync.js`** — the client module:
   - recording of the change history in localStorage
   - UI for the synchronization button and the modal
   - API for the interaction with the server

3. **Integration in `db-crud.js`** — automatic recording of all CRUD operations

4. **CSS styles in `editor-theme.css`** — UI components of the synchronization

## Usage

### 1. Configuring the target connection

Go to **Settings** → the section **Sync between databases**:

1. Press **"Add a profile"**.
2. Fill in the parameters of the connection to the target DB:
   - profile name (for example, "Production DB")
   - Host, Port, Database, User, Password
3. Check **"Make it the target connection"**.
4. Press **"Save and test"**.

The system automatically checks the connection and saves the profile.

### 2. Working in the editors

All changes in any editor are automatically recorded in the history:

- **Creating a record** → operation `create`
- **Updating a record** → operation `update`
- **Deleting a record** → operation `delete`

The button **"Sync"** with a badge (the number of unapplied operations) appears in the toolbar
of every editor.

### 3. Applying changes

1. Press the button **"Sync"** in any editor.
2. Check the information about the target connection.
3. Press **"Check the schema"** to compare the DB schemas.
4. If the structures are compatible — type **Apply** in the confirmation field.
5. Press **"Apply to {connection name}"**.

### 4. Reverse synchronization (target → current DB)

The "Sync" button → the section **"Reverse sync: target → current database"**:

1. **"Check the load"** — compares the structures and shows how many rows there will be in
   every table "now" and "after". The list of tables that are **not touched** is shown with the
   reason.
2. Type **Overwrite** — the button "Load from …" is enabled only after the correct input.
3. On the press, first a **full dump of the current DB** is created
   (`data/db-dumps/…before_reverse_sync.sql`), and only then the data is overwritten. If the
   dump was not created — the load does not start.

What happens:

- The data of the current DB is replaced with the data of the target for all tables from the
  map with the direction "target → current" (see the table below).
- **Accounts are not touched**: `tw_accounts` and all `tw_accounts_*`.
- Tables that reference accounts by a foreign key (`tw_dungeons_records`,
  `tw_voucher_redeemed`) are not touched either: otherwise their rows would point to accounts
  that stay local.
- Everything runs in **one transaction**. Foreign keys are disabled for the time of the copy,
  so `DELETE` does not cascade into the account tables. On any error everything is rolled
  back.
- The structures are compared in advance: if the target DB has a table or a column that the
  current one does not have, the load is blocked.
- The load is blocked while there are **unapplied** operations in the history (otherwise they
  would be lost). Apply them first or clear the history.
- If the target DB is the same as the current one (host, port and database name), the load is
  forbidden.
- After a successful load the page is refreshed, `AUTO_INCREMENT` is aligned with the target
  DB.

## Table synchronization map

The full map is also available in **Settings → Table sync map** (live data from the current
DB, with search).

Directions:

- **⇄ Both directions** — there is an editor: records go to the target DB through "Sync" and
  can be loaded back.
- **← Load only** — there is no editor, the table is only pulled on the reverse load. These
  are candidates for new editors.
- **→ Write only** — there is an editor, but loading from the target is forbidden (there are
  none at the moment).
- **Not synced** — excluded (accounts or a relation to accounts). The reason is given in the
  note.

The table is generated from `mrpg_shared.sql` and the whitelist `get_resource_whitelist()`.
The tables of the local database `mrpg_local` (guilds, groups, auction, house owners — the
list is in `docs/mariadb.md`) are not stored in the shared database, so they are not in the
map and the editor does not synchronize them:

| Table | Editor | Resource | Direction | Note |
|---|---|---|---|---|
| `tw_aethers` | `aethers-editor.html` | `aethers` | ⇄ both directions |  |
| `tw_bots_info` | `bots-info-editor.html` | `bots_info` | ⇄ both directions |  |
| `tw_bots_mobs` | `mobs-editor.html` | `bots_mobs` | ⇄ both directions |  |
| `tw_bots_npc` | `bots-npc-editor.html` | `bots_npc` | ⇄ both directions |  |
| `tw_bots_quest` | `quests-editor.html` | `quest_bots` | ⇄ both directions |  |
| `tw_crafts_list` | `crafts-editor.html` | `crafts` | ⇄ both directions |  |
| `tw_dungeons` | `dungeons-editor.html` | `dungeons` | ⇄ both directions |  |
| `tw_items_list` | `items-editor.html` | `items` | ⇄ both directions |  |
| `tw_quests_list` | `quests-editor.html` | `quests` | ⇄ both directions |  |
| `tw_voucher` | `vouchers-editor.html` | `vouchers` | ⇄ both directions |  |
| `tw_warehouses` | `warehouse-editor.html` | `warehouses` | ⇄ both directions |  |
| `tw_worlds` | `worlds-editor.html` | `worlds` | ⇄ both directions |  |
| `enum_behavior_mobs` | — | — | ← load only | no editor |
| `enum_effects_list` | — | — | ← load only | no editor |
| `enum_professions` | — | — | ← load only | no editor |
| `tw_achievements` | — | — | ← load only | no editor |
| `tw_attributes` | — | — | ← load only | no editor |
| `tw_dungeons_door` | — | — | ← load only | no editor |
| `tw_guilds_houses` | — | — | ← load only | no editor |
| `tw_houses` | — | — | ← load only | no editor |
| `tw_quest_boards` | — | — | ← load only | no editor |
| `tw_quests_board_list` | — | — | ← load only | no editor |
| `tw_rhythm_records` | — | — | ← load only | no editor |
| `tw_skills_list` | — | — | ← load only | no editor |
| `tw_skills_tree` | — | — | ← load only | no editor |
| `tw_world_swap` | — | — | ← load only | no editor |
| `tw_accounts` | — | — | not synced | accounts |
| `tw_accounts_achievements` | — | — | not synced | accounts |
| `tw_accounts_aethers` | — | — | not synced | accounts |
| `tw_accounts_bans` | — | — | not synced | accounts |
| `tw_accounts_data` | — | — | not synced | accounts |
| `tw_accounts_items` | — | — | not synced | accounts |
| `tw_accounts_mailbox` | — | — | not synced | accounts |
| `tw_accounts_professions` | — | — | not synced | accounts |
| `tw_accounts_quests` | — | — | not synced | accounts |
| `tw_accounts_skill_tree` | — | — | not synced | accounts |
| `tw_accounts_skills` | — | — | not synced | accounts |
| `tw_dungeons_records` | — | — | not synced | references accounts: `tw_accounts_data` |
| `tw_voucher_redeemed` | — | — | not synced | references accounts: `tw_accounts_data` |

The texts of the notes in the live map are returned by the server in Russian; the table above
gives their meaning.

## How to add a new editor with synchronization

1. Create the page `my-editor.html` and add it to `studio.manifest.js`.
2. Add the resource to `$RESOURCES` in `api/db-crud.php` (table, columns, JSON columns).
3. Add the resource to `get_resource_whitelist()` in `api/db-sync.php` with the key
   `'editor' => 'my-editor.html'`. This list is duplicated on purpose (see the comment in the
   file).
4. (Optional) add the label of the resource to `RESOURCE_LABELS` in `editor-core/db-sync.js`.

The table "Both directions" / "Load only" in the settings updates itself: the new editor
moves the table from "load only" to "both directions".

## Security

### Schema comparison

Before applying changes the system compares the DB structures:

- **Presence of tables** — all tables from the whitelist must exist in the target DB
- **Compatibility of columns** — the data types must be compatible
- **Primary keys** — the PKs must match
- **Nullable** — the compatibility of NULL/NOT NULL is checked

#### Levels of problems:

- **Critical** — incompatibility, applying is impossible
  - a table is missing
  - a column is missing
  - an incompatible data type

- **Warning** — a warning, applying is possible
  - a different size of the type (varchar(100) vs varchar(255))
  - differences in nullable
  - differences in PK

### Validation of operations

All operations are validated before execution:

- **Whitelist of resources** — only allowed tables
- **Whitelist of columns** — only allowed fields
- **Data types** — check and normalization
- **IDs of records** — validation for update/delete

### Transactions

All operations run in one transaction:

- If **all operations succeed** → commit
- If **at least one operation fails** → rollback of all changes

This guarantees atomicity — either all changes are applied, or none.

### Confirmation

To apply changes one has to type the phrase **Apply** (`APPLY`, or the Russian equivalent of
the word, case-insensitive).

This protects from applying changes accidentally.

For the reverse load (target → current) the phrase **Overwrite** is required (`OVERWRITE`, or
the Russian equivalent), and a full dump of the current DB is created before the load.

## Change history

### Storage

The history is stored in the `localStorage` of the browser:

- Key: `es_sync_history`
- Maximum: 500 records
- Format: a JSON array of operations

### Structure of a record

```javascript
{
  id: "unique_id",
  resource: "items",           // name of the resource
  action: "update",            // create | update | delete
  data: { ... },               // data of the operation (for create/update)
  record_id: 42,               // ID of the record (for update/delete)
  record_name: "Old Parchment",// name of the record, for the list in the modal
  label: "update items #42",   // default label: "<action> <resource> #<id>"
  timestamp: 1696700000000,    // time of the operation
  applied: false,              // whether the operation is applied
  applied_at: null             // time of applying
}
```

### Managing the history

In the synchronization modal one can:

- **View** all unapplied operations (grouped by resources)
- **Delete** single operations from the queue (the ✕ button)
- **Clear** the whole history (the "Clear history" button)

After a successful applying the operations are automatically marked as `applied: true`.

## Supported resources

The synchronization works with all editors that use `DBCrud`:

| Resource | Table | Editor |
|--------|---------|----------|
| `vouchers` | `tw_voucher` | vouchers-editor.html |
| `bots_mobs` | `tw_bots_mobs` | mobs-editor.html |
| `bots_info` | `tw_bots_info` | bots-info-editor.html |
| `bots_npc` | `tw_bots_npc` | bots-npc-editor.html |
| `crafts` | `tw_crafts_list` | crafts-editor.html |
| `warehouses` | `tw_warehouses` | warehouse-editor.html |
| `worlds` | `tw_worlds` | worlds-editor.html |
| `aethers` | `tw_aethers` | aethers-editor.html |
| `items` | `tw_items_list` | items-editor.html |
| `dungeons` | `tw_dungeons` | dungeons-editor.html |
| `quests` | `tw_quests_list` | quests-editor.html |
| `quest_bots` | `tw_bots_quest` | quests-editor.html |

## API Reference

### Client API (`EditorCore.Sync`)

```javascript
// Record an operation
Sync.record(resource, action, { id, data, label })

// Get the history
Sync.getHistory()

// Get unapplied operations
Sync.getUnappliedOperations()
Sync.getUnappliedCount()

// Mark as applied
Sync.markAsApplied(entryIds)

// Clear the history
Sync.clearHistory({ onlyApplied: false })

// Remove records
Sync.removeEntries(entryIds)

// UI
Sync.mountSyncButton(container, { editorName })
Sync.openSyncModal({ editorName })
Sync.updateAllBadges()

// API calls
Sync.listProfiles()
Sync.getTarget()
Sync.saveTarget(payload)
Sync.compareSchema({ targetProfileId })
Sync.applyOperations({ operations, targetProfileId, confirmPhrase })
```

### Server API (`api/db-sync.php`)

#### `GET ?action=list_profiles`

Returns the list of synchronization profiles (without passwords).

#### `POST ?action=save_target`

Saves/updates the profile of the target connection.

```json
{
  "profile_id": "abc123",
  "profile_name": "Production",
  "host": "192.168.1.100",
  "port": 3306,
  "database": "mmorpg_prod",
  "user": "root",
  "password": "secret",
  "set_as_target": true
}
```

#### `POST ?action=get_target`

Returns the current target profile.

#### `POST ?action=compare_schema`

Compares the structures of the source and of the target DB.

```json
{
  "target_profile_id": "abc123"
}
```

Returns:

```json
{
  "ok": true,
  "comparison": {
    "compatible": true,
    "issues": [...],
    "tables_ok": ["tw_items_list", ...],
    "tables_missing": [],
    "tables_mismatch": []
  }
}
```

#### `GET ?action=sync_map`

The map of tables: for every table of the current DB — the editor, the resource, `push` (write
through "Sync") and `pull` (reverse load), with the reason of the exclusion.

#### `POST ?action=pull_preview`

A check of the reverse load without changes: the compatibility of the structures, the rows
"now" and "after" by table, the excluded tables.

```json
{ "target_profile_id": "" }
```

#### `POST ?action=pull_from_target`

Overwrites the data of the current DB with the data of the target (except accounts). The dump
is created by the client through `api/db-maintenance.php?action=create_dump` before the call.

```json
{ "target_profile_id": "", "confirm_phrase": "OVERWRITE" }
```

#### `POST ?action=apply_operations`

Applies the operations to the target DB.

```json
{
  "operations": [
    { "action": "create", "resource": "items", "data": {...} },
    { "action": "update", "resource": "items", "id": 42, "data": {...} },
    { "action": "delete", "resource": "items", "id": 43 }
  ],
  "target_profile_id": "abc123",
  "confirm_phrase": "APPLY"
}
```

Returns:

```json
{
  "ok": true,
  "results": [...],
  "success": 3,
  "failed": 0,
  "committed": true
}
```

## Limitations

- **Maximum 1000 operations** per one applying
- **The history is stored locally** — when localStorage is cleared, the history is lost
- **Writing ("Sync → target") only for whitelisted tables** — arbitrary tables cannot be sent
  to the target
- **The reverse load** touches all tables except accounts and tables related to accounts by a
  foreign key. Relations without a foreign key (for example, `tw_rhythm_records`) are not
  detected automatically — check the map before loading
- **Compatibility of schemas is required** — changes cannot be applied to a DB with a
  different structure

## Troubleshooting

### "Target database is not configured"

→ Go to Settings → Synchronization and add a profile.

### "Schemas are incompatible"

→ The target DB has a different schema. Update the structure of the target DB or use a dump
from the source DB.

### "Confirmation required"

→ Type the phrase **Apply** in the confirmation field.

### "The request timed out"

→ Increase `FETCH_TIMEOUT_MS` in `db-sync.js` or check the network connection.

### "Reverse load is blocked: there are unapplied changes"

→ Apply them to the target DB or clear the history in the "Sync" modal.

### "The target database is the current one"

→ Configure a separate profile of the target DB. Loading from itself is forbidden.

### Operations are not recorded

→ Check that `db-sync.js` is loaded after `db-crud.js` in `page-loader.js`.

## Usage examples

### Scenario 1: Development → Production

1. The developer makes changes in the local DB through the editors.
2. All changes are automatically recorded in the history.
3. Before the release the developer configures the connection to the Production DB.
4. Checks the compatibility of the structures.
5. Applies all accumulated changes to Production.

### Scenario 2: Testing on staging

1. Copy the Production DB to staging.
2. Test the changes in the editors on staging.
3. If everything is OK — apply the same changes to Production through the synchronization.

### Scenario 3: Rolling back changes

1. If the changes led to problems — use the DB dump to restore.
2. Clear the synchronization history.
3. Start again.

## Future improvements

- [ ] Export/import of the history in JSON
- [ ] Synchronization of the history between browsers
- [ ] Filtering of operations by resources
- [ ] Preview of SQL queries before applying
- [ ] Support of bulk operations (batch)
- [ ] Integration with Git for versioning of changes
