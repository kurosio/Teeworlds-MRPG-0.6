# AI API — guide for autonomous agents (Editor Studio)

The single programmatic interface `api/ai.php` lets an AI agent (locally or remotely through a
guest account) **autonomously study the structure and the data of the game**, find logical
errors and broken references, suggest improvements, create new game entities and scenarios,
verify changes and send them in batches for approval by an administrator — **without reading
the source code of the project and without any possibility to change the live database or the
server files directly**.

---

## 1. Security model and guest isolation

1. **No direct writes to the game database or the file system:** a guest session is forbidden
   all mutating methods of `api/db-crud.php`, `api/db.php`, `api/api.php`, as well as the admin
   actions `approve` / `reject` / `delete` in `api/change-requests.php` (`403`,
   `code: "guest_forbidden"` is returned).
2. **Personal permissions by tabs (`pages`):** the agent sees and can propose changes **only**
   for the resources that the administrator enabled in its guest account. Access to
   administrative sections (for example, `vouchers`) or to tabs that were not granted is
   strictly blocked (`403`, `code: "resource_forbidden"`).
3. **Machine-readable contract without direct access to `.json`/`.md`:** `apache-config.conf`
   and `router.php` forbid direct HTTP access to `.json` and `.md` files and to the directory
   `scenarios/*.json`. **A direct `GET /openapi.json` works only where the rewrite to PHP is
   active (the Docker image with `apache-config.conf`, `router.php` for `php -S`): on hostings
   without a rewrite it is closed by the rule on `*.json` as well and answers `403`.** The
   canonical entry point of the specification is therefore `GET api/ai.php?action=openapi`
   (works everywhere), and `/openapi.json` is an alias for rewritten installations. Scenarios
   are read exclusively through `api/ai.php` (`action=list|get|analyze`) with a check of the
   file name and a ban on symlinks/path traversal.
4. **Double protection of POST requests:** every `POST` requires a PHP session cookie
   (`PHPSESSID`), a matching `Origin` header, `Content-Type: application/json` and a current
   `X-Editor-CSRF`.
5. **Optimistic locking and idempotency:** a change of scenarios is protected by `baseHash`
   (SHA-256), a revision of a pending request by the `version` field, a repeated send over the
   network by the `idempotency_key` key.

---

## 2. Machine-readable description and `manifest`

### OpenAPI 3.1.0, single-link `/ai` onboarding and `manifest`

1. **Single entry point (`/ai`) and `/llms.txt`**:
   - `GET /ai` (or `/ai/`) — the public onboarding page for a browser, an LLM and web agents
     (no secrets and no local server paths), containing 4 ready-made configuration tabs (MCP
     HTTP, MCP Stdio, Chat Prompt, cURL), an optional local substitution of the token in the
     browser (in memory only) and an interactive token test.
   - `GET /ai?format=json` (or `Accept: application/json`) — machine-readable onboarding JSON.
   - `GET /llms.txt` (and the cross-hosting `GET api/ai.php?action=llms_txt`) — a public compact
     Markdown reference for LLMs and autonomous agents (protocol, endpoints, MCP tools,
     symbolic references `ref`/`$alias`, filtering operators and recipes).
   - `GET /.well-known/ai-plugin.json` (alias `api/ai.php?action=discovery`) — the standard
     auto-discovery descriptor.
2. **OpenAPI 3.1.0**:
   - `GET api/ai.php?action=openapi` — the public OpenAPI `3.1.0` specification
     (`info.version` `2.0.0`), works on any hosting (**the recommended main URL**).
   - `GET /openapi.json` — the same document, but only with an active rewrite (Docker /
     `router.php`); without it — `403`.
3. **MCP Server v2.1.0 (JSON-RPC 2.0)**:
   - `POST /mcp` (or `api/mcp.php`) — negotiation of protocol versions (`2024-11-05`,
     `2025-03-26`, `2025-06-18`), **19 typed tools with `annotations`** (`readOnlyHint` /
     `idempotentHint` / `destructiveHint`): `get_manifest`, `get_schema`, `search_editor`,
     `get_context`, `list_records`, `get_record`, `get_references`, `analyze_scenario`,
     `analyze_map`, `get_map_screenshot`, `find_similar`, `validate_operations`,
     `preview_operations`, `apply_patch`, `propose_changes`, `copy_record`, `patch_json_record`,
     `get_history`, `manage_change_request`.
   - Dynamic `resources/list`, `resources/templates/list` and `resources/read`:
     `mrpg://manifest`, `mrpg://openapi`, `mrpg://llms.txt`, `mrpg://cookbook`,
     `mrpg://schema/<resource>`, `mrpg://context/<resource>/<id>`.
   - 5 specialized `prompts/*`: `create_mrpg_item`, `create_mrpg_quest_scene`,
     `safe_json_patch_edit`, `inspect_map_and_place_object`, `review_and_revise_request`.
   - The tool `get_map_screenshot` returns a native multimodal MCP block `type: "image"`
     (`image/png`) plus compact metadata of coordinates and structures.
   - `node tools/mcp-stdio.mjs --url https://... --token esai_...` — a stdio bridge for Claude
     Desktop, Codex CLI, Cursor, Windsurf and local clients (by default it calls
     `/api/mcp.php`, supports `--check` / `--health` for a quick connection diagnostic,
     `--timeout <seconds>` / `EDITOR_STUDIO_TIMEOUT` with a default timeout of 30 s and
     structured JSON-RPC errors `-32002`).

### Live `manifest` (`api_version` `2.0`)

```http
GET /editor-studio/api/ai.php?action=manifest
```

After login (with a Bearer token or a guest session) it returns the current state:

- `capabilities` and `discovery_urls`: supported capabilities (`model_agnostic`,
  `auto_resource_discovery`, `mcp_jsonrpc_2_0`, `mcp_tool_annotations`, `llms_txt`,
  `global_search`, `entity_context`, `batch_get`, `rich_filter_operators`, `sorting`,
  `symbolic_refs`, `self_healing_validation`, `change_request_lifecycle`, `bearer_tokens`,
  `scoped_rbac`, `patch_json_merge`, `copy_records`, `dangerous_confirmation_gate`,
  `optimistic_concurrency`, `idempotent_propose`, `scenario_analysis`,
  `scenario_corpus_dependency_check`, `similar_records_search`,
  `similar_records_create_warning`, `verify_before_propose`, `map_intelligence`,
  `map_screenshot_render`). The `recommended_workflow` field inside the manifest fixes the
  safe cycle `search_editor → get_context → analyze → similar → apply_patch → validate →
  preview → propose → manage_change_request`.
- `auth`: the role (`guest` / `admin`), the login method (`bearer_token` / `session`), the
  active `token_scopes` (`read`, `create`, `update`, `delete`), `granted_pages`,
  `direct_db_writes_allowed: false`.
- `limits`: personal limits of the account (`max_operations`, `max_pending`, `cooldown`, the
  length of `nickname`/`message`, `max_scenario_bytes`).
- `pagination`: `default_limit: 50`, `max_limit: 500`, `default_max_bytes: 524288`,
  `max_response_bytes: 2097152`.
- `error_format`: the unified error response schema.
- `operation_types`: `create`, `update`, `copy`, `delete` (both key synonyms are accepted:
  `type` and `action`).
- `temp_id_convention`: the range of temporary IDs `2000000000..2000999999`.
- `resources_summary` and `resources`: **full schemas + examples (`examples`) of the available
  resources**, including automatically discovered new tables from `db-resources.php`
  (`auto_discovered: true`). If only a compact header without schemas is needed, pass
  `?include_schemas=0`.
- `scenario_schema` and `map_schema`: allowed `components`, `on_*` events, the rules of
  delays/text/coordinates, DDNet v4 tile identifiers (`tile * 32 + 16`).

---

## 3. Authentication: scoped AI tokens and guest session

### Option A (recommended for AI/MCP): scoped Bearer AI token

The administrator issues a token in the **Guest users** section (`guests-editor.html` →
`New token`), binding it to a guest account, to a permission preset (`Read only` /
`Content author` / `Full access` or a custom set of `read`, `create`, `update`, `delete`) and,
if desired, narrowing the list of tabs (`pages`) inside the ones already granted to the guest.
Right after the issue the modal shows ready-to-copy configurations (**MCP HTTP**, **MCP
Stdio**, **Chat prompt**) with the URL and the token filled in.

```http
GET /editor-studio/api/ai.php?action=manifest
Authorization: Bearer esai_<your_token>
```

Tokens work both in the REST API (`api/ai.php`, `api/change-requests.php`,
`api/auth.php?action=status`) and in MCP (`/mcp`, `tools/mcp-stdio.mjs`), do not require a
cookie and `X-Editor-CSRF`, are stored in SQLite as a `sha256` hash and can be revoked
instantly. The token and the connection can be checked with one command:

```bash
node tools/mcp-stdio.mjs --url https://your-host/editor-studio --token esai_<your_token> --check
```

### Option B (browser session + CSRF)

```http
GET /editor-studio/api/auth.php?action=status
```

Then:

```http
POST /editor-studio/api/auth.php?action=guest_login
Content-Type: application/json
Origin: http://127.0.0.1:8080
X-Editor-CSRF: <csrf>

{
  "login": "ai_assistant",
  "password": "your-guest-password"
}
```

The response returns `role: "guest"` and an **updated** `csrf` — the new `csrf` must be used
for all following cookie `POST` requests.

---

## 4. Unified response and error format

A successful response always contains `"ok": true`.
Any error (including `400`, `401`, `403`, `404`, `405`, `409`, `413`, `415`, `429`) is returned
in a unified JSON format:

```json
{
  "ok": false,
  "code": "quest_flags_conflict",
  "error": "In operation #0: incompatible mutually exclusive quest flags: Tutorial, Type main.",
  "field": "Flags",
  "errors": [
    {
      "index": 0,
      "code": "quest_flags_conflict",
      "field": "Flags",
      "message": "In operation #0: incompatible mutually exclusive quest flags: Tutorial, Type main."
    }
  ]
}
```

The human-readable `error` and `message` texts in the example are translated: the server
produces them in Russian. The `code` values are stable, and an agent should branch on them.

| HTTP | Typical `code` | Meaning |
|---|---|---|
| `400` | `missing_action`, `missing_required_field`, `invalid_json`, `invalid_id`, `invalid_filter`, `unknown_field`, `unknown_filter_field`, `validation_failed`, `quest_flags_conflict`, `too_many_operations`, `invalid_filename` | Error of request parameters or data validation |
| `401` | `auth_required`, `session_expired` | The session is not authorized |
| `403` | `resource_forbidden`, `guest_forbidden`, `csrf_token`, `missing_origin`, `cross_origin_forbidden` | Access to the resource/action is forbidden or a POST security error |
| `404` | `unknown_resource`, `record_not_found`, `scenario_not_found`, `request_not_found` | The resource, record, scenario or change request was not found |
| `405` | `method_not_allowed` | A GET method was called through POST or vice versa |
| `409` | `version_conflict`, `base_hash_mismatch`, `request_not_pending`, `scenario_exists` | A version conflict, an outdated scenario hash or a request that was already reviewed |
| `413` | `payload_too_large` | The request body exceeds 2 MB (or a scenario > 1 MB) |
| `415` | `unsupported_media_type` | `POST` was sent without `Content-Type: application/json` |
| `429` | `rate_limited`, `too_many_pending`, `queue_full` | The rate limit was exceeded (`Retry-After` in the header) or the limit of active requests |

---

## 5. Pagination, filtering and response size limit

All list methods (`list` for database tables, `scenarios`, `maps`, reference books and
`references?source=...`) support a unified contract:

- `limit` (1..500, `50` by default; up to `1000` for reference books);
- `offset` (`>= 0`, `0` by default);
- `max_bytes` (4096..2097152, `524288` = 512 KB by default): a soft budget of the serialized
  `rows` array. If the next record would take the response beyond the budget, the selection
  stops (at least 1 row per page is guaranteed, so that `offset` always moves forward);
- Response fields: `total`, `limit`, `offset`, `has_more`, `next_offset` (`null` at the end of
  the list), `truncated` (`true` if the `max_bytes` limit was hit), `max_bytes`, `bytes`.
- **Field projection (`fields`):** in `list` and `get` for database tables only the needed
  columns can be listed, comma-separated (`?fields=ID,Name,Type`). The primary key is added
  automatically; an unknown column is rejected immediately (`400 unknown_field`).
- **Compact reading of scenarios (`summary_only=1`):** in
  `get&resource=scenarios&id=...&summary_only=1` meta-information, `sha256` and the structural
  `summary` are returned without the raw `content` body.
- **Filtering and sorting (`filter`, `sort`):**
  - `search=...` (substring search over indexed/search columns or scenario metadata);
  - `filter={"Col":"Val","Status":["A","B"],"Deleted":null,"Price":{"gte":100,"lt":1000},"Name":{"contains":"Sword"},"ScenarioData":{"not_null":true}}`
    — exact matches, `IS NULL`, `IN (...)` and the object operators `eq`, `ne`, `gt`, `gte`,
    `lt`, `lte`, `contains`, `prefix`, `like`, `in`, `is_null`, `not_null` are supported (for
    `scenarios` also `scenario_mode` and `valid_json`); a typo in a column or operator name
    returns the `did_you_mean` hint;
  - `sort=-ID` / `sort=Name` — sorting by any allowed column (`-` before the name means `DESC`,
    `ASC` by default);
  - or the flat query parameters `filter_key=...&filter_value=...` / `filter_values=a,b`.

### Example request with filtering, projection and a byte budget

```http
GET /editor-studio/api/ai.php?action=list&resource=items&filter={"Type":"Quest"}&fields=ID,Name,Description&limit=20&offset=0&max_bytes=16384
```

Response:

```json
{
  "ok": true,
  "resource": "items",
  "rows": [
    { "ID": 10, "Name": "Old Parchment", "Description": "Quest clue" }
  ],
  "total": 3,
  "limit": 20,
  "offset": 0,
  "has_more": true,
  "next_offset": 1,
  "truncated": true,
  "max_bytes": 16384,
  "bytes": 15980
}
```

---

## 6. Reference of the methods of `api/ai.php` and `api/change-requests.php`

### `GET api/ai.php?action=resources[&resource=items]`

Returns the detailed schema of one allowed resource or the map of all allowed resources.

### `GET api/ai.php?action=search&q=<query>[&resources=items,quests,scenarios][&per_resource_limit=5]`

Cross-resource search over all database tables, scenarios and maps allowed to the guest in one
call (MCP: `search_editor`). It removes the need to guess the table before reading; if a numeric
query is passed (for example, `q=42`), it additionally looks for exact matches on primary keys.
Returns the ranked list `top_matches[]`, the grouped results `groups` by resource and
`searched_resources`.

### `GET api/ai.php?action=context&resource=<res>&id=<id>[&max_relations=25]`

A 360° snapshot of an entity and its surroundings in one request (MCP: `get_context`, resource
template `mrpg://context/{resource}/{id}`). Returns the record itself (`record`), the allowed
outgoing references with names (`outbound`), the incoming related rows from allowed tables (for
example, for a quest — the quest steps `quest_bots` with bot names, rewards/items, references
to the world and mentions in `scenarios`; for a world — houses, guild houses, warehouses,
dungeons, quests, NPCs, mobs and the reference to `map`) and a warning about incomplete
references.

### `GET api/ai.php?action=get`

- **Database (one record or a batch of up to 50 IDs):**
  `?action=get&resource=quests&id=12&fields=ID,Name,WorldID,ScenarioData&include_references=1`
  or in a batch `?action=get&resource=items&ids=10,11,12&fields=ID,Name,Type` (returns
  `rows[]`, `found_ids[]`, `missing_ids[]`).
- **Scenario:** `?action=get&resource=scenarios&id=dungeon_gate.json&include_references=1`
  (or `&summary_only=1`).
- **DDNet v4 map:** `?action=get&resource=maps&world=1&include_entities=1&include_minimap=1&x=18736&y=1584`

  Returns the full map data (not only collisions): sizes in tiles/pixels
  (`width_tiles * 32`), all layers (`game_layer`, `front_layer`, `switch_layer`, `tele_layer`,
  `speedup_layer`, `visual_layers` with the categories
  `architecture`/`interior`/`terrain`/`nature`/`water`/`props`/`sky_bg`, `quad_layers`, the
  list of tilesets `images`, `groups` with parallax, `map_info`), the terrain profile
  `terrain` (composition and ground heights), the recognized `structures`
  (`castle_or_guild_hall`, `house`, `shop_or_service`, `dungeon_or_ruins`,
  `cave_or_underground`, `building`) with bbox and the number of floors, the named
  `#zone`/`#action_zone`/`#text`, the correlated database objects `world_objects` (houses,
  guild houses, warehouses, aethries, NPCs, mobs, portals, dungeons) and the extended
  `point_check` (`terrain_context` with the roof/floor/environment type and
  `nearest_standable_point`, the overlapping visual layers `visual_layers_at_point`,
  `inside_structure`, `nearby_structures`, `nearby_objects`).

### `GET api/ai.php?action=references`

- For a specific record or scenario file: `?action=references&resource=items&id=10` (outgoing
  and incoming references only over the tables and scenarios allowed to the guest).
- For a reference book: `?action=references&source=attributes&search=Str&limit=50`.
- Without parameters: the full dependency graph of the schema between the available resources.

### `GET api/ai.php?action=analyze[&resource=scenarios|maps][&id=file.json | &world=1]`

Deep analysis of scenarios or maps (read-only, `scope: read`):

- **Scenarios (`resource=scenarios`):**
  - **One file** (`&id=dungeon_gate.json`): `summary` (steps/events), the inventory of
    components `components` (`type`, `count`, `steps`, `status`: `known` | `legacy` |
    `unknown`), `unknown_component_types`, type-safe outgoing `references` with an existence
    check in the database (`exists`, `label`), aggregated `dependencies` by table
    (refs/unique/missing) and the `dependency_ok` flag, the incoming references `inbound` (who
    references the scenario, including `items.Data.use_scenario.name`), and `reuse` — other
    scenarios that use the same component types (to reuse logic instead of duplicating it). The
    response contains `baseHash` (SHA-256) for the following `propose`.
  - **The whole directory** (without `&id=`): the summary `mode=corpus` — `scanned` /
    `truncated` (up to 200 files), invalid JSON (`invalid` with `parse_error`), the histogram
    `components` (in how many scenarios every type occurs), `reference_total` and the report
    `missing_references` (up to 100 rows: `filename`, `path`, `target`, `id`) for all
    references of scenarios to bots/items/worlds/quests — a ready map of broken dependencies.
    The `search` parameter filters the files by the same fields as `list`.
- **Maps (`resource=maps`):**
  `?action=analyze&resource=maps&world=1[&target=guild_house:1|house:1|zone:1|spawn|overview][&structure_kind=castle_or_guild_hall|house|...][&x=...&y=...&radius=...][&compact=1]`
  (or `&path=main.map`, MCP tool `analyze_map`).

  Returns a structural and semantic analysis of the map: the classification of visual layers
  and tilesets, the terrain profile (`terrain.elevation_profile`), the catalog of recognized
  structures (`structures.items` with the type `castle_or_guild_hall` / `house` /
  `shop_or_service` / `dungeon_or_ruins` / `cave_or_underground` / `building`, coordinates and
  bound database objects), the named zones, the context of the point (`point_check` +
  `nearest_standable_point`) and the semantic ASCII minimap of the selected area
  (`region_analysis.semantic_minimap`).

For database records (bots, items, worlds) use `references`.

### `GET api/ai.php?action=map_screenshot&world=<id>[&target=overview][&mode=hybrid|visual|schematic][&format=json|png]`

Server-side rendering of a PNG screenshot of the map or of a specific structure/area
(read-only, `scope: read`; MCP tool `get_map_screenshot`):

- **Modes (`mode`):**
  - `hybrid` (default) — a real visual render of the tilesets (built-in RGBA and external
    `data/mapres/*.png`) and of the map quads + semi-transparent outlines of structures/houses/
    castles, labels, markers of spawns/database objects and a coordinate ruler;
  - `visual` — the pure in-game visual look without schematic overlays;
  - `schematic` — a structural and collision scheme (ground, walls of structures, interiors,
    caves, water, death, houses, services, spawns, database objects).
- **Frame area (`target` or coordinates):** `overview`, `spawn`, `guild_house:<id>`,
  `house:<id>`, `zone:<num|name>`, `structure:<id>`, `warehouse:<id>`, `aether:<id>`, or
  `x`/`y`/`radius` (`radius_tiles`), `x0..y1`, `tx0..ty1`; optionally `highlight_x`/
  `highlight_y` (a red crosshair on the point), `width` (256..1600), `height` (256..1200),
  `show_grid`, `show_structures`, `show_labels`, `show_objects`, `show_collision`.
- **Format (`format`):** `json` (returns `image_base64`, `data_uri`, `viewport`,
  `coordinate_mapping` with the exact formula for converting image pixels into MRPG world
  coordinates and the list of visible structures/zones) or `png` (returns binary
  `Content-Type: image/png` + the header `X-Map-Viewport`). Through MCP
  `get_map_screenshot` the image is returned as a native multimodal block `type: "image"`
  (`image/png`) without duplicating base64 in the text.

### `GET api/ai.php?action=similar&resource=<res>&name=<Name>[&limit=5]`

Search for similar **existing** records before creating a new one (anti-duplicates, read-only).
It works with any database table that has a human-readable column (`items`, `quests`,
`bots_npc`, `worlds`, …) and with reference books (`skills`, `attributes`, …). Scoring is the
Dice coefficient over bigrams of the normalized text (lowercase, no punctuation, the Russian
letter "yo" U+0451 is folded to "ye" U+0435) plus
a bonus for containment; case-insensitive. Response: `candidates: [{id, label, score,
score_percent}]` (by descending score), `scanned` (how many rows the prefilter looked at),
`threshold`. Resources without a name column (for example, `quest_bots`) return an empty list.

In addition, `validate`/`preview`/`propose` on `create` automatically add the entry
`similar_records_found` with the list of similar records (score ≥ 62%) to `warnings` — the
agent must compare them before sending the request.

### `POST api/ai.php?action=apply_patch`

**Verify-before-propose** (read-only, no writes to the database/SQLite/files; `scope: read`):
runs exactly the same validation as `propose`, then returns the original record/file and the
merged result.

Body: `{ "resource": "items", "id": 142, "patch_json": { "Data": { "bonus": { "strength": 8 } } }, "expected_before": { "Name": "Old Sword" } }`
(for a scenario: `{ "resource": "scenarios", "filename": "guard_intro.json", "patch_json": {"scenario_mode": "universal"}, "baseHash": "<sha256>" }`).

Response on success: `before`, `after`/`record`, `diff` (field by field for the database,
`scenario_json_diff` for a scenario), `changed_fields`, `noop`, `sha256_before`/`summary_after`
(for scenarios), `normalized_operation`, `warnings`. On an invalid patch — the same `errors[]` /
`code` that `propose` would return, with the status `400|403|409`.

The order of applying the operation is identical to `propose`: first the current record is
read, then `patch_json` (RFC 7396) is applied on top of it. Use this step **between `get` and
`propose`**: if `noop` or the patch is invalid — fix it before sending.

### `POST api/ai.php?action=validate`

Full check of the `operations` array (database schemas, JSON fields, enums, lengths,
uniqueness, quest flag conflicts, check of scenario names and structure `steps` / `on_*`, check
of references and `tempId` `2000000000..2000999999`, check of `baseHash`). **Changes nothing**
and **does not spend the cooldown**. For `create` operations it additionally looks for similar
existing records automatically and adds the warning `similar_records_found` (see
`action=similar`).

### `POST api/ai.php?action=preview`

Dry-run analysis: runs the whole validation + calculates the per-row and per-field `diff`,
checks `before`, the affected relations and warnings (for example, the deletion of an object
that is in use or the change of an already existing scenario). Does not write to the
database/SQLite.

### `POST api/ai.php?action=propose`

Creates a new request in SQLite (`status: "pending"`, `version: 1`) or **updates a pending
request** of the same guest (`request_id` + `version`).

### Maintaining a request through `api/ai.php` / MCP `manage_change_request` and `api/change-requests.php`

The agent can run the whole lifecycle of its requests directly through the unified AI API and
the MCP tool `manage_change_request` (`list` | `get` | `reply` | `withdraw`):

- `GET api/ai.php?action=history` — the list of own requests (`requests[]`) and the audit log;
- `GET api/ai.php?action=request&id=cr_...[&include_messages=1]` — the detailed status of the
  request, its operations and the discussion messages with the administrator;
- `POST api/ai.php?action=request_reply` (`{ "id": "cr_...", "text": "..." }`, scope `create`
  or `update`) — reply in the thread of own request;
- `POST api/ai.php?action=request_withdraw` (`{ "id": "cr_..." }`, scope `update` or `delete`)
  — withdraw a request that has not been reviewed yet (`pending`).

For the web interface the analogous methods of `api/change-requests.php` are also available
(`mine`, `get`, `messages`, `message`, `mark_read`, `withdraw`).

---

## 7. End-to-end workflow of an AI agent

Below is the full sequence from the first connection to sending a corrected multi-step batch
and revising it after the administrator's remark.

### Step 1. Study the contract and get a session

1. Read the contract without login: `GET api/ai.php?action=openapi`.
2. Get the initial `csrf`: `GET api/auth.php?action=status`.
3. Log in as a guest: `POST api/auth.php?action=guest_login` (with the headers `Origin` and
   `X-Editor-CSRF`), save the new `csrf` from the response.
4. Load the live permissions and schemas: `GET api/ai.php?action=manifest`.

### Step 2. Study the scenarios and similar records, then read the objects

1. **Scenario analysis** (structure, dependencies, reuse of components):
   - `GET api/ai.php?action=analyze&resource=scenarios` — the summary for the whole directory
     (histogram of components, `missing_references` for bots/items/worlds/quests, invalid JSON);
   - `GET api/ai.php?action=analyze&resource=scenarios&id=guard_intro.json` — a deep analysis of
     one file (the inventory `components` with the statuses `known/legacy/unknown`, the allowed
     `references`, `dependencies` with `missing`, the incoming `inbound`, `reuse` — scenarios
     with the same components). Use the found components instead of creating new ones from
     scratch.
2. **Search for similar records** before creating an item (anti-duplicates):
   `GET api/ai.php?action=similar&resource=items&name=Guardian Key` — candidates with
   `score_percent`; if similar records exist, extend the request or reuse them. (The validation
   will also add `similar_records_found` to `warnings` automatically.)
3. Find the target quest bot and the scenario with `fields` and `search`:
   `GET api/ai.php?action=list&resource=quest_bots&search=Guardian&fields=ID,Name,QuestID,ScenarioData`
4. Get the detailed record and the incoming/outgoing relations:
   `GET api/ai.php?action=get&resource=quest_bots&id=5&include_references=1`
5. Read the related scenario file and remember its `sha256` as the future `baseHash`:
   `GET api/ai.php?action=get&resource=scenarios&id=guard_intro.json&include_references=1`
6. Check the coordinates of the spawn or the portal on the world map:
   `GET api/ai.php?action=get&resource=maps&world=1&x=1040&y=784`

   For example, the agent discovers: `guard_intro.json` references a non-existent
   `item_id: 99999`, and the quest lacks the new key item.

### Step 3. Prepare a multi-step batch of changes with symbolic references `ref` / `$alias` (or `tempId`) and `baseHash`

Instead of picking the numbers `2000000001..` by hand, you can specify `"ref": "guard_key"` on
a `create`/`copy` operation and reference it as `"$guard_key"` in `data` or `patch_json` of any
following operations of the batch (including nested JSON objects and scenarios). The server
automatically assigns a deterministic `tempId`, performs the substitution and returns the map
`resolved_refs: { "guard_key": 2000000001 }`. Explicit `tempId`s are still fully supported:

```json
{
  "operations": [
    {
      "resource": "items",
      "action": "create",
      "ref": "guard_key",
      "data": {
        "Name": "Guardian Key",
        "Description": "Opens the citadel gate.",
        "Group": "Quest",
        "Type": "Default",
        "Data": { "Icon": 14 }
      }
    },
    {
      "resource": "scenarios",
      "action": "update",
      "id": "guard_intro.json",
      "baseHash": "4e1243bd22c66e76c2ba9eddc1f91394e57f9f83...",
      "data": {
        "content": {
          "scenario_mode": "default",
          "steps": [
            {
              "id": "start",
              "components": [
                { "type": "message", "delay": 0, "chat": "Take the key and open the gate!" },
                { "type": "check_has_item", "item_id": "$guard_key", "required": 1, "remove": false }
              ]
            }
          ]
        }
      }
    }
  ]
}
```

During validation (`validate`), preview (`preview`) and sending (`propose`) the errors contain
self-healing hints (`did_you_mean`, `allowed`, `expected_type`, `default`, `hint`), so that the
agent fixes typos and schemas in one iteration. When the administrator approves the request
(`approve`), the engine automatically creates the record in `tw_items_list`, gets its real
auto-increment `ID` (for example, `142`) and substitutes the temporary ID inside
`guard_intro.json` before writing to disk — within one protected transaction with a rollback of
the file on failure.

### Step 4. Check with `validate`

```http
POST /editor-studio/api/ai.php?action=validate
Content-Type: application/json
Origin: http://127.0.0.1:8080
X-Editor-CSRF: <new_csrf>
```

If `"valid": false` — fix the operations by the exact codes `errors[].index`, `errors[].code`,
`errors[].field`. If `warnings` contains `similar_records_found` — check `similar[]` and make
sure that the objects are not duplicated.

### Step 5. Check the patch on the server (`apply_patch`) and the diff of the batch (`preview`)

First a **read-only** check of every point `patch_json` against the current record/file
(nothing is written, the cooldown is not spent):

```http
POST /editor-studio/api/ai.php?action=apply_patch
Content-Type: application/json
Origin: http://127.0.0.1:8080
X-Editor-CSRF: <new_csrf>

{
  "resource": "scenarios",
  "filename": "guard_intro.json",
  "patch_json": { "steps": [ { "id": "start", "components": [ { "type": "quest_action", "action": "accept", "quest_id": 42 } ] } ] },
  "baseHash": "4e1243bd22c66e76c2ba9eddc1f91394e57f9f83..."
}
```

Response: `before`/`after`, `diff` by JSON paths, `changed_fields`, `noop`, `summary_after` and
the same `errors[]` that `propose` would return (the patch is applied by the server to the
current data — a client-side merge is not needed). If `noop: true` or the patch is invalid —
fix it before sending.

Then a dry-run of the whole batch (`analysis.items[].diff`, affected relations, `warnings`):

```http
POST /editor-studio/api/ai.php?action=preview
Content-Type: application/json
Origin: http://127.0.0.1:8080
X-Editor-CSRF: <new_csrf>
```

Make sure by `analysis.items[].diff` and `warnings` that no extra fields are touched and that
the references are consistent.

### Step 6. Send the request through `propose`

```http
POST /editor-studio/api/ai.php?action=propose
Content-Type: application/json
Origin: http://127.0.0.1:8080
X-Editor-CSRF: <new_csrf>

{
  "message": "Fixed a broken reference in guard_intro.json: created the item Guardian Key.",
  "idempotency_key": "ai-fix-guard-intro-2026-11-27",
  "operations": [ ... ]
}
```

The response contains `request.id` (for example, `cr_7c1d...`) and `request.version: 1`. A
repeat of the same HTTP request with the same `idempotency_key` returns the same request with
`"duplicate": true`.

### Step 7. Track the administrator's answer and revise the draft

1. Check the messages: `GET api/change-requests.php?action=messages&id=cr_7c1d...`.
2. If the administrator asked to correct the text or the parameters (while
   `status === "pending"`), send the updated batch through the same `propose`, passing
   `request_id` and the current `version`:

```json
{
  "request_id": "cr_7c1d...",
  "version": 1,
  "message": "Clarified the item description after the administrator's remark.",
  "operations": [ ... ]
}
```

If the request was already changed while the batch was being prepared, the server returns `409`
(`code: "version_conflict"`, `version: 2`); if the request was already approved/rejected —
`409` (`code: "request_not_pending"`). After a repeated `propose` (`revised: true`,
`version: 2`) the request is ready for the final approval by the administrator in
`change-requests.html`.

---

## 8. Safe data improvement (`patch_json`, `copy`, `expected_before`, `confirm_dangerous`, `history`)

- **Partial JSON update without data loss (`patch_json`)**: with `type: "update"` (or
  `action: "update"`) pass `patch_json: {"Data": {"bonus": {"strength": 8}}}` for database
  tables or `patch_json: {"scenario_mode": "universal"}` for `scenarios` — the server applies
  an RFC 7396 JSON Merge Patch on top of the current record in the database/on disk, keeping all
  untouched fields, steps and triggers.
- **Copying existing objects (`type: "copy"`)**: specify `source_id` (for the database) or
  `source_filename` + the new `filename` (for scenarios), and optionally `data` / `patch_json`
  for point differences — the server clones the record into a new `create` operation.
- **Optimistic check of database records (`expected_before`)**: pass
  `expected_before: {"Name": "Old Sword"}` on `update`/`delete` — if the record was already
  changed in the database, the operation is rejected with `409 version_conflict`.
- **Protection from dangerous changes (`confirm_dangerous`)**: deletion (`delete`), clearing
  non-empty JSON fields, deleting non-empty scenario sections, changing critical resources
  (`worlds`, `dungeons`, `vouchers`) and batches of > 10 operations are marked with the flag
  `requires_confirmation: true` and the list `dangerous_actions`. To send such a request in
  `propose`, `"confirm_dangerous": true` must be passed explicitly (otherwise
  `400 confirmation_required` is returned).
- **Action log (`GET api/ai.php?action=history`)**: returns the history of requests and the
  audit log of the current actor without revealing system paths and the administrator's IP
  addresses.
