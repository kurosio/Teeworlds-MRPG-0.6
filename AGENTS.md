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
- `libraries` and `web-tools` are separate Git submodules/repositories. Do not recursively inspect, modify, update or replace them unless the task explicitly targets them.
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
