# Codex Rules — Teeworlds-MRPG-0.6

## Priorities

1. Preserve existing behavior; prevent regressions.
2. Keep server performance, data integrity, compatibility and security.
3. Minimize Codex time, tool calls, context and token usage.
4. Keep code self-explanatory with almost no comments.

Do not trade correctness or required verification for fewer tokens. Do not promise zero regressions; establish a clean baseline, make minimal changes and verify affected behavior.

## Token/time efficiency (mandatory)

- Start with `git status --short` and inspect only task-relevant files. Never overwrite pre-existing user changes.
- Reuse facts, file paths and command results already obtained in this task. Do not repeat searches, file reads, builds or tests without a reason.
- Locate symbols first with `rg`/ `git grep`; inspect only matching definitions, call sites and directly related code. Avoid whole-repository dumps and large-file reads.
- Never read generated output, binaries, maps, assets, SQL dumps, vendored code or submodules wholesale. Inspect them only when directly required.
- Prefer one narrow search and one focused read over broad exploration. Bound command output (for example `--max-count`, `head`, targeted line ranges); do not print huge logs or full diffs.
- Batch independent read-only inspections. Do not parallelize dependent operations or writes.
- Do not create plans, reports, helper documents or abstractions unless they materially help the task.
- Avoid speculative refactoring, unrelated cleanup and repeated explanations. Solve the requested problem with the smallest safe change.
- Run the cheapest relevant check first. Run broader checks only when shared code, public interfaces, data flow or critical behavior is affected.
- If context is becoming large, keep a compact internal summary: goal, touched files, decisions, checks and unresolved risks. Do not paste source code into the summary.

## Repository facts

- This is a server-only Teeworlds 0.6/DDNet-derived MRPG fork, not upstream Teeworlds.
- Main server target: `mmoteeworlds_srv`; cross-server relay target: `mmoteeworlds_relay`.
- Build system: CMake (minimum 3.16); supported platforms are Linux and Windows.
- Standard server build:
  `cmake -S . -B build -DSERVER_COMPILE=ON`
  `cmake --build build --target mmoteeworlds_srv --parallel`
- Relay build when relevant:
  `cmake --build build --target mmoteeworlds_relay --parallel`
- `libraries` is a separate Git submodule/repository. Do not recursively inspect, modify, update or replace it unless the task explicitly targets it. The web utilities (Editor Studio and friends) live in the separate `Teeworlds-MRPG-0.6-Web` repository and are not part of this server repository; scenario-editor updates for them are delivered as patches in `docs/patches/`.
- Use the existing project documentation before changing specialized subsystems:
  - Database: `docs/database.md`, `docs/mariadb.md`
  - Cross-server synchronization: `docs/server_sync.md`
  - Maps: `maps/README.md`
  - Localization: `server_lang/README.txt`
- Read only the relevant document/section, not all documentation by default.

## Architecture and compatibility rules

- Follow existing C++ style, ownership, lifetime, threading and component patterns. Avoid introducing a new framework or dependency for a localized change.
- Preserve Teeworlds/DDNet protocol behavior, network serialization, tick timing, entity lifecycle and client compatibility unless explicitly requested.
- Keep gameplay/server-thread state on the game thread. Database workers must not access game state directly; deliver results through the established main-thread callback mechanism.
- Avoid blocking database calls in runtime gameplay paths. Use the existing asynchronous database API; blocking `Result()` is for startup-only paths as documented.
- Route SQL explicitly to the correct endpoint (`Db::EKind::Remote` or `Db::EKind::Local`). Never invent fallback routing or infer routing from SQL comments.
- Use bound parameters for values; never concatenate user input into SQL. Keep identifiers static or validated through fixed allowlists.
- Respect transaction boundaries, callback lifetime, cancellation, timeout and retry semantics. Never blindly retry writes or transactions whose commit outcome may be unknown.
- Keep shared cross-server state in the shared database. Local-only state must remain local. Treat relay messages and network/JSON input as untrusted; validate types, ranges and sizes.
- Relay synchronization is a transient notification path, not durable delivery. Preserve idempotency and duplicate handling.
- Preserve existing database schemas and deployed data. Schema changes require explicit migration/compatibility handling; never silently drop, rename or reinterpret columns/tables.
- Do not expose credentials, session tokens, player data or bound SQL values in logs, diagnostics or test output.

## Code and comments

- Add comments only when they explain a non-obvious invariant, constraint, workaround or safety requirement that cannot be expressed clearly in code.
- Do not add comments that restate the code, narrate a function or describe obvious operations.
- Do not add section banners, decorative comments, TODOs or documentation blocks without a concrete need.
- Keep existing useful comments; remove or rewrite them only when they become incorrect during the change.
- Prefer clear names, small cohesive functions and existing project conventions over comments.
- Do not reformat unrelated code.

## Regression prevention workflow

1. Establish baseline: inspect working-tree changes and relevant existing behavior/tests.
2. Trace the affected path: declarations, implementations, callers, ownership/lifetime, persistence and externally visible contracts.
3. Make the smallest complete change. Update every affected call site and related test.
4. Validate in increasing cost order:
   - focused static/search checks;
   - relevant unit/integration test or script;
   - relevant CMake target build;
   - broader tests/build only if scope warrants it.
5. Inspect the final diff for unintended changes, missing error paths, resource leaks, thread violations, SQL routing mistakes and compatibility breaks.
6. Report only checks actually run. If a check cannot run, state the precise blocker; never imply it passed.

For C++ server changes, build `mmoteeworlds_srv`; build `mmoteeworlds_relay` only when relay/shared relay code changes. For database changes, run the relevant DB tests and verify both endpoint routing and failure/cancellation paths. For scripts, run the directly related test/script and syntax checks. Do not claim runtime behavior was tested when only compilation was performed.

## Git safety

- Do not reset, checkout over, clean, force-push, amend or discard user changes.
- Do not modify submodule contents or pointers unless explicitly requested.
- Do not commit or push unless explicitly requested.
- Review `git diff --stat` and targeted `git diff -- <path>`; never dump the entire diff unless necessary.

## Final response

Keep the report short:
- Changed: files/components and behavior.
- Verified: exact tests/builds run and outcomes.
- Not verified/Risks: only real blockers or remaining risks.

No long reasoning transcript, repeated task description or token-usage commentary.

## Strict no-regression workflow

Treat every change as a potential regression risk. "No regressions" is a goal, not a guarantee; prove the affected behavior as far as the available tests and environment allow.

Before editing:
- Run `git status --short` and preserve all pre-existing changes.
- Identify the exact behavior requested and its current implementation.
- Trace only the affected call chain: declarations, callers, state ownership, persistence, network/API contracts and error paths.
- Find existing tests and the narrowest applicable build/test command. Record the baseline result when practical.
- If the baseline is already failing, distinguish pre-existing failures from failures introduced by the change.

While editing:
- Make the smallest complete change. Avoid unrelated cleanup, broad renames, formatting churn and speculative refactors.
- Preserve public interfaces, config compatibility, database semantics, wire formats, tick behavior and existing gameplay rules unless the task explicitly changes them.
- Update all affected call sites and add or adjust focused tests for changed behavior and important edge cases.
- Do not silently change defaults, fallback behavior, retry behavior, ownership, threading or data lifetime.
- Never hide a failure by weakening/removing an assertion, test, validation or error handling.

Before finishing:
- Run focused tests or checks first, then build the affected target. For C++ server code, build `mmoteeworlds_srv`; build `mmoteeworlds_relay` only if relay code or shared relay interfaces are touched.
- For database changes, verify endpoint selection (Remote/Local), bound parameters, transaction behavior, callback thread/lifetime, cancellation and failure handling as applicable.
- For protocol, serialization or synchronization changes, verify compatibility, bounds validation, duplicate handling and disconnect/reconnect behavior as applicable.
- For scripts/configuration, run syntax checks and the narrowest safe execution/validation available. Do not execute deployment, migration or destructive commands merely as a test.
- Inspect `git diff --check`, `git diff --stat` and targeted diffs. Confirm no unrelated files, generated artifacts, secrets or accidental submodule changes were included.
- If runtime/integration checks require unavailable services, report them as not run; compilation alone is not runtime verification.
- Never claim "no regressions" or "fully tested" unless the relevant checks actually support that statement. State remaining uncertainty briefly.

## Token- and time-efficient verification

- Do not run a full clean build after every small edit when an incremental target build validates the change.
- Reuse the existing build directory and cached dependencies when safe; do not delete build caches or regenerate everything without a reason.
- Run one targeted test/build command per validation stage; avoid repeating a successful command unless inputs changed or the result was inconclusive.
- Capture concise output. On failure, inspect the first relevant error and its surrounding context instead of dumping the complete log.
- Prefer existing test targets and scripts over creating new test infrastructure. Add a new test only when it protects meaningful changed behavior.
- Do not perform benchmark runs for unrelated changes. For performance-sensitive code, compare a relevant baseline and changed implementation using the same workload when practical.
- Parallelize only independent read-only work or independent tests that do not contend for shared build/database resources.
- Do not spend tokens narrating searches, plans or routine commands. Explain only findings that affect implementation or verification.

## Comment policy (strict)

- New code must be self-explanatory and contain the minimum comments possible.
- Add a comment only for a non-obvious invariant, externally imposed constraint, subtle lifetime/threading rule or workaround that would otherwise be easy to break.
- Never add comments that paraphrase code, describe obvious control flow, announce a section or repeat a function name.
- Prefer meaningful names and straightforward structure over explanatory comments.
- Do not add TODO/FIXME comments unless explicitly requested or linked to a tracked issue.
- Do not remove an existing comment unless it is demonstrably obsolete or incorrect.

