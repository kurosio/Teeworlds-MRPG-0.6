# MRPG Balance Simulator

The standalone target \`mrpg_balance_simulator\` is a deterministic, read-only calculator for a normalized Editor Studio snapshot. It does not connect to MariaDB and never writes to the game database.

## Build

From the repository root:

\`\`\`bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target mrpg_balance_simulator --parallel
python3 tests/balance_simulator_smoke.py build/mrpg_balance_simulator
\`\`\`

With a multi-configuration generator, the executable may be placed under a configuration subdirectory. Pass the actual executable path to the smoke test.

The shared formulas live in \`src/base/balance_math.h\`. The live server delegates to those functions for:

- XP-to-next-level, mob XP and level-based material yield;
- bonus multipliers;
- mob gold and drop chance;
- quest XP/gold reward scaling;
- mob/bot attribute scaling;
- scenario mob power scaling.

This is the key parity contract: the server and simulator compile the same formula implementation. When a gameplay formula changes, update the shared helper and its unit test instead of copying a second calculator into the Editor Studio.

## Input and output

The executable reads one JSON object from stdin and writes one JSON report to stdout. Input schema: \`mrpg.balance.snapshot.v1\`. Report schema: \`mrpg.balance.report.v1\`.

\`\`\`bash
./build/mrpg_balance_simulator < balance.snapshot.json > balance.report.json
\`\`\`

Safety limits: 16 MiB input, 100,000 rows per resource, bounded report size in the Editor Studio runner, and a 30-second MCP execution timeout. Invalid input returns a machine-readable error and a non-zero exit code.

A snapshot may include:

- \`meta\`: snapshot ID/hash, source commit, timestamps and data freshness;
- \`config\`: live config overrides and the versioned simulator parameters;
- \`cohorts\`: representative player profiles, levels, bonuses, profession levels and total attributes;
- \`items\`, \`attribute_definitions\`, \`mobs\`, \`nodes\`, \`quests\`, \`quest_bot_rewards\`, \`recipes\`, \`shops\`;
- \`scenario_power_cases\`: player attribute inputs for scenario mob scaling;
- \`variants\`: isolated patches evaluated against the same base snapshot;
- \`objective\`: owner-approved metric targets/tolerances for candidate scoring.

Missing measurements remain null/unknown. In particular, XP/hour and time-to-level are not calculated without a kill-time input.

## Snapshot profile

The companion exporter in \`Teeworlds-MRPG-0.6-Web/editor-studio/tools/balance-snapshot.mjs\` reads current Editor Studio records using a read-scoped Bearer token. Configure:

- \`EDITOR_STUDIO_API_URL\`: full \`/api/ai.php\` endpoint;
- \`EDITOR_STUDIO_TOKEN\`: read-only token;
- \`MRPG_SERVER_COMMIT\`: exact server source commit used by the executable;
- optional profile JSON for cohorts, measured kill times, node action times, scenario power cases and approved objective targets.

Never add a token to the profile file or commit it to source control.

## Candidate variants

Each variant has a name and a list of shallow field patches:

\`\`\`json
{
  "name": "candidate-a",
  "patches": [
    {
      "target": "mobs",
      "id": 42,
      "set": { "power": 120 }
    }
  ]
}
\`\`\`

Supported patch targets are \`mobs\`, \`nodes\`, \`quests\`, \`recipes\` and \`items\`. Each candidate runs against a separate copy of the exact same base snapshot.

A numeric score is emitted only when \`objective.owner_approved\` is true and metric paths/targets/tolerances exist. Otherwise the simulator returns the measurements without choosing an "optimal" variant. A weighted score is a decision aid, not proof of enjoyment or balance.

## What is modeled today

- Exact shared server formulas listed above.
- Mob XP, gold, material and expected per-item drop yields by cohort.
- Effective mob kills/hour only when kill seconds are supplied; includes a simplified spawn/respawn capacity cap.
- Node profession-level gates, hits-to-harvest, expected weighted item yield and supported gathering/fishing time models.
- Random-box expected weighted outputs and deterministic box contents.
- Quest XP/gold scaling and item rewards from \`quest_bots.TasksData.reward_items\`.
- Craft recipe cycles and direct-source reachability checks.
- Warehouse buy/sell offers, same-currency unit-price spreads and storage-gate warnings.
- Scenario mob power using server scaling and only the server-relevant attribute groups.

## Known limitations

This is not a full gameplay simulation. It does not yet simulate movement/pathfinding, collision, active player control, mob AI combat, skill rotations, cooldowns, damage over time, mitigation, party aggro, actual boss phase execution, map travel, auction demand, stock depletion or economy-wide currency flow. A mob's kill time is an external measurement/model input; it is not guessed from mob power.

Mining/farming cadence, manual fishing input and house-specific farm respawn must be supplied or left unknown. Random-box use count, equipment profiles and scenario player budgets must be grounded in a live player profile or explicitly marked assumed. Editor Studio data are a content snapshot, not player telemetry.

Do not use a partial report to automatically rewrite content. Review evidence, compare variants, inspect affected dependencies, then run the existing \`apply_patch\` / \`validate\` / \`preview\` / Change Request approval workflow.
