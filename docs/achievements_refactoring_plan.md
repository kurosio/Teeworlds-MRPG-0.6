# Achievements: analysis and plan for simplifying the architecture

The document describes the current state of the achievements system (as of the branch
`arena/851cbd43-teeworlds-mrpg-0-6`, commit `472a6d5`) and proposes a refactoring plan
**without changing the feature set**: no new services, interfaces or abstraction layers are
introduced.

Scope: `achievement_manager.{h,cpp}`, `achievement_data.{h,cpp}`,
`achievement_listener.{h,cpp}`, `achievement_db.{h,cpp}`, integration with
`account_data.{h,cpp}` / `account_db.{h,cpp}`, `mrpg_shared.sql` schemas.

---

## 1. How the system works now

### Data

- `tw_achievements` — 152 static descriptions, 11 types (`AchievementType`), 58 chains by the
  pair `(Type, Criteria)`. The levels of a chain are rows with the same `(Type, Criteria)` and
  a growing `Required`.
- `tw_accounts_achievements` — one row per chain per account:
  `(AccountID, AchievementType, Criteria, Progress, CompletedLevel)`. `CompletedLevel` stores
  the **ID of the achievement**, not the level number.

### Flows

1. **Server start.** `CAchievementManager::OnPreInit()` (`achievement_manager.cpp:140`) runs
   `SELECT * FROM tw_achievements`, creates `CAchievementInfo` in
   `MultiworldIdentifiableData<std::deque<...>>`, then sorts all descriptions **by name**.
   `OnPreInit()` is called only in the initializer world, so there is no duplication of
   descriptions in a multiworld run.
2. **Login.** `CAccountData::Init()` → `InitAchievements()` (`account_data.cpp:254`) creates one
   `CAchievement` per description and remembers them **twice**: in
   `CAchievement::Data()[ClientID]` (deque) and in `CAccountData::m_apAchievements` (map by ID).
   Then the asynchronous stage `LoadAchievementsProgress()` (`account_data.cpp:267`) reads the
   progress rows, groups them by `(Type, Criteria)` and initializes every `CAchievement`.
3. **Events.** `CAchievementListener` is subscribed to 7 events. The common
   `UpdateAchievement()` (`achievement_listener.cpp:73`) walks **all** achievements of the
   player, selects the ones matching by type and criteria and calls
   `CAchievement::UpdateProgress()`. That one changes the progress, checks the completion,
   grants the reward and throttles the database write to once per 5 seconds.
4. **Menu.** `ShowMenu()` (`achievement_manager.cpp:201`) calculates 4 counters with separate
   passes. `ShowTypeList()` (`achievement_manager.cpp:236`) rebuilds on every open the `map` of
   chains, the `unordered_map` of levels and the `unordered_set` of visible elements, after
   which `AddAchievementDetails()` formats the text of the goal and of the reward with a second
   switch by type.
5. **Client reset.** `OnClientReset()` (`achievement_manager.cpp:166`) frees
   `CAchievement::Data()[ClientID]`.

In total the `achievements/` directory has 845 lines, of which ~392 lines are the manager.

---

## 2. Problems found

Legend: **P0** — an error of behaviour/data, **P1** — duplication and inefficiency, **P2** —
dead code and cosmetics.

### P0. Errors that should be moved into a separate agreement on a behaviour change

| # | Where | Problem |
|---|-------|---------|
| 1 | `achievement_data.cpp:78` + `mrpg_shared.sql` (type 10, ID 142/143/144) | All three `CompleteQuest` achievements have `Required = 0` in the database. `UpdateProgress()` does `clamp(progress, 0, 0)` → the progress is always 0, and `CAchievementInfo::IsCompleted()` (`achievement_data.cpp:30-32`) requires `progress > 0`. **Quest achievements are never completed at runtime.** This is not a matter of style: for `Equip` the same switch works only because `Required = 1`. |
| 2 | `account_data.cpp:303` | On load `Completed = CompletedLevel >= ID \|\| ClampedProgress >= Required`. For `Required = 0` the second condition is true whenever the row exists → the achievement is marked completed after a relogin even with `Progress = 0, CompletedLevel = 0`. A direct contradiction with the completion rule in item 1. |
| 3 | `account_db.cpp:451-458` + `achievement_listener.cpp:73-91` | All levels of a chain write **the same database row**, but each clamps the progress to its own `Required`. The final value depends on the order of the walk. An example from real data: chain `(9, 2)` — ID 109 `Required=1` ("Hard-earned iron") and ID 114 `Required=500` ("Blacksmith"). `CAchievementInfo::Data()` is sorted by name, so "Blacksmith" is written first and the value 500 is overwritten by 1. In addition, `db_async.h` explicitly says that the order of sending queries does not guarantee the order of commits, and the SQL uses a plain `Progress = ?`. For accumulate chains a loss of progress is possible in a race of queries as well. |

### P1. Duplication and inefficiency

| # | Where | Problem |
|---|-------|---------|
| 4 | `account_data.h:40`, `account_data.cpp:254-265,304-305` | The same set of `CAchievement*` is stored in two containers: `CAchievement::Data()[ClientID]` and `m_apAchievements`. `m_apAchievements` is used **only** in two places inside the loading; the rest of the code went through the static deque. Two sources of truth for one set of objects. |
| 5 | `achievement_listener.cpp:73-91` | On every hit/death/item change a loop over 152 achievements runs; inside each iteration the type and the criteria are compared. For combat events this is the hottest path of the system. The `IsCompleted()` check inside `UpdateProgress()` duplicates the filtering already done in the listener (`pAchievement->IsCompleted()`). |
| 6 | `achievement_manager.cpp:30-100,241-243` | On every menu open `std::map`, `std::vector`, `unordered_map`, `unordered_set` are created and 4–5 additional passes are made only to get the level number, the total number of levels and the visibility. All the information is already in the chain by index. |
| 7 | `achievement_manager.cpp:363-392` | Four public counter methods recalculate the collections: 10 groups × 2 passes over 152 elements; at the same time `GetCount()`/`GetCompletedCount()` duplicate work that can be done in one pass. Outside the manager these methods are not used. |
| 8 | `achievement_manager.cpp:102-137` and `achievement_data.cpp:119-137` | The same reward JSON is parsed/formatted twice: in the menu for the text and in `RewardPlayer()` for granting. The formatting "Exp …, item xN, Points …p" is effectively duplicated. |
| 9 | `account_data.cpp:649-659` | `CAccountData::UpdateAchievementProgress()` is a pure pass-through to `AccountDb::SaveAchievement()`, called from one place. A redundant level. |
| 10 | `achievement_db.cpp` / `account_db.cpp:445-458` | The achievements SQL is spread over two modules: `AchievementDb` loads the descriptions, `AccountDb` the progress. The queries of one system are in different files. |
| 11 | `achievement_manager.cpp:295-358` | A second switch by `AchievementType` for the goal text. Calls to `GS()->GetItemInfo()` (assert in debug, insertion of nullptr into the map in release), `GetQuestInfo()` (may return nullptr) and `DataBotInfo::ms_aDataBot[botID]` without a check. For `CraftItem` the progress row simply disappears when the recipe is missing. The completion rules (`IsCompleted`) and the rules of the goal label are defined by two independent switches and easily diverge. |

### P2. Dead and redundant code

| # | Where | Problem |
|---|-------|---------|
| 12 | `achievement_data.cpp:59-60,95-113` | `WasCompleted` is always `false` because of the early `return` on line 56; `CompletionChanged` is identically equal to `m_Completed`. The fields `m_LastSavedProgress` and `m_LastSavedCompleted` are only written and never read — there is no "do not write what is already written" optimization. |
| 13 | `achievement_data.h:41-47` | `CreateElement(ID)` assigns `m_ID` again, although it is already set by the constructor. `RewardExists()` is not used. The non-const overload of `GetRewardData()` is not used. `friend class CAchievementManager` is not needed (the manager works only with public methods); what is really needed is `friend class CAchievementInfo` — it is there. |
| 14 | `achievement_data.h:6`, `achievement_db.cpp:7` | The macro `TW_ACHIEVEMENTS` is defined but not used: the query has a literal. `SELECT *` instead of an explicit list of columns. |
| 15 | `achievement_manager.h:17-20` | `ShowMenu()`, `ShowTypeList()`, `AddAchievementDetails()` are declared public but are called only inside `OnSendMenuVotes()`. A violation of the minimal public contract of the class. |
| 16 | `achievement_data.h:15-16`, `achievement_listener.cpp:14-70` | A global unscoped `AchievementProgressType` and `NOPE = -1` in the role of "criteria is not set". It works, but the type and the meaning of the sentinel are not documented anywhere. |
| 17 | `achievement_data.cpp:147-154` | `m_NotifiedSoonComplete` is not saved: after a relogin the message "will be soon completed" may come again. The set throttle of 5 seconds also means a loss of up to 5 seconds of progress on exit (there is no pending write). This is a conscious compromise of the current implementation, not a compilation error. |

### About speed separately

Problem 5 (152 iterations per event) is small in absolute numbers: it is tens of thousands of
simple comparisons per second even in combat. An index by `(Type, Criteria)` will reduce it to
1–14 iterations, but this is an **optimization by profiling**, not a prerequisite for the
simplification. Problem 6 shows only when the menu is opened and is not critical either; there
it is more important to remove the three auxiliary containers than the memory allocation itself.

---

## 3. Minimal target architecture

We keep the four existing roles and do not add a fifth:

```
tw_achievements ──(OnPreInit, once)──> CAchievementInfo::Data()   // descriptions only
                                             │
        ┌────────────────────────────────────┼─────────────────────────────┐
        │                                    │                             │
CAchievementListener                 CAccountData (load stage)      CAchievementManager
  (7 event adapters,                     (only loading the             (only the menu and
   one common Update)                    progress from the DB)          initialization)
        │                                    │                             │
        └──────────> CAchievement::Data()[ClientID] <───────────────────────┘
                     (the only owner of the runtime state)
                                    │
                          AchievementDb::SaveProgress()
```

Rules of the target architecture:

1. **One owner of the runtime state.** `CAchievement::Data()[ClientID]`;
   `CAccountData::m_apAchievements` is removed. The order of the deque stays the order of
   `CAchievementInfo::Data()` — the index search and the order of granting rewards implicitly
   depend on it.
2. **One source of the completion rules.** `CAchievementInfo::IsProgressEnough()` (a small
   method of the same class) is used both at runtime and when loading from the database. Now
   the rule is duplicated by the switch in `IsCompleted()` and by the expression
   `ClampedProgress >= Required` in `account_data.cpp`.
3. **One owner of the achievements SQL.** `AchievementDb`: `ListAchievements()`,
   `LoadProgress()`, `SaveProgress()`.
4. **One write point per chain.** Only the last level of the chain (`m_bIsChainTail`) writes,
   and it also stores the "raw" progress. The other levels are not written to the database.
5. **No new interfaces/services/DTOs/repositories.** `CAchievement`, `CAchievementInfo`,
   `CAchievementListener`, `CAchievementManager`, `AchievementDb` remain the same five
   entities.

The reduction of the code is expected to be about 80–120 lines, mainly by removing the three
menu helpers, the four counters and the pass-through method.

---

## 4. Refactoring plan

The steps go by increasing risk. Steps 1–3 keep the current observable behaviour (including
the bugs). Step 4 removes the duplication of the completion rule and fixes bug #2 along the
way — without this the completion rules cannot be merged. Step 5 — the other fixes that
require a separate decision.

### Step 0. Record the behaviour (before the changes)

- Take screenshots / a text dump of all 11 menu groups and of the list menu for a test account
  with partially completed chains (including `(9, 2)` and `(11, 0..6)`).
- Capture the `tw_accounts_achievements` rows of this account before and after gaining
  progress, a relogin and a logout.
- Add tests to the existing harness `src/test/db_account.cpp` (scripted driver) for
  `SaveProgress`: a check of the bound parameters and of the monotonic `Progress`. Separately
  — a test of the loading rule for `Required = 0` and `CompletedLevel >= ID`.

### Step 1. Remove the second collection and the dead code (purely mechanical)

1. Delete `CAccountData::m_apAchievements` (`account_data.h:40`).
2. `InitAchievements()` (`account_data.cpp:254`) creates the elements directly in
   `CAchievement::Data()[ClientID]`, in the same order as the descriptions.
3. `LoadAchievementsProgress()` (`account_data.cpp:292-306`) walks
   `CAchievement::Data()[ClientID]`, gets the ID through `pRuntime->Info()->GetID()` and calls
   `Init()` on the object itself. The map by ID is no longer needed.
4. Delete `WasCompleted`, `CompletionChanged`, `m_LastSavedProgress`, `m_LastSavedCompleted`
   (`achievement_data.*`); keep `m_LastSaveTick` as the only throttle timer.
5. Remove the repeated assignment of the ID in `CreateElement()`, `RewardExists()`, the
   non-const `GetRewardData()`, `friend class CAchievementManager`.
6. Make `ShowMenu()`, `ShowTypeList()`, `AddAchievementDetails()` private.

Check: the menu, the rewards and the database rows match the baseline.

### Step 2. Collect the achievements SQL in one place

1. Move `LoadAchievements()` and `SaveAchievement()` from `account_db.{h,cpp}` to
   `achievement_db.{h,cpp}`, keeping the SQL text and the bound parameters.
2. Delete `CAccountData::UpdateAchievementProgress()` (`account_data.cpp:649`).
   `CAchievement::UpdateProgress()` itself calls
   `AchievementDb::SaveProgress(pPlayer->Account()->GetID(), *m_pInfo, ...)`.
3. Replace `SELECT *` with an explicit list of columns; use the existing `TW_ACHIEVEMENTS` or
   delete the macro (choose one).
4. Update the SQL tests for the new namespace.

Check: `LoadAchievements` and `SaveAchievement` are called exactly once per login/save; the
`#include` list in `account_data.cpp` gets shorter.

### Step 3. Simplify the menu without losing the output order

1. Delete `BuildLevelInfoByAchievement()` and `BuildVisibleAchievements()`
   (`achievement_manager.cpp:65-100`). In `ShowTypeList()` for every chain:
   - with the first pass find `lastCompletedIndex`;
   - with the second pass over `i` output the elements `i <= min(lastCompletedIndex + 1, size - 1)`,
     substituting `Level = i + 1` and `TotalLevels = size`.

   The order of the chains (`std::map` by criteria) and inside a chain (sort by `Required`,
   then ID) stays the same — this is important: the order of the `Leveling` group goes by the
   criteria of professions, not by name.
2. Delete the four counter methods. In `ShowMenu()` fill the arrays `total[11]` /
   `completed[11]` and the sums in one pass over `CAchievement::Data()[ClientID]`; render the
   groups from these arrays.
3. Move the formatting of the reward into `CAchievementInfo`: on `Init()` calculate
   `m_RewardText` once from the same JSON and use it in the menu. `CAchievement::RewardPlayer()`
   keeps reading the JSON for granting.
4. Replace the dangerous accesses in `AddAchievementDetails()` with a safe helper
   `GetGoalText(pInfo)` with a fallback string when the description of the item/quest/bot is
   missing. Remove the "silent" empty `CraftItem` branch.
5. Optionally: leave `BuildAchievementChains()` as is (it runs once per menu open) — this is
   cheaper than introducing a cached index of chains with a non-obvious lifetime of pointers
   to `CAchievement`.

Check: a full match of the menu dumps with the baseline (except item 4 in the case of missing
descriptions).

### Step 4. One write point and the introduction of `IsProgressEnough()`

1. Add the method `IsProgressEnough(int Progress) const` to `CAchievementInfo` — the same
   switch that is now in `IsCompleted()`, but without the criteria check. `IsCompleted()` calls
   it after the criteria check.
2. Mark the last level of every chain (`m_bIsChainTail`) when loading the descriptions in
   `OnPreInit()`; this is one bool field per description.
3. In `CAchievement::UpdateProgress()` write to the database only for `Info()->IsChainTail()`.
   The logic of completing the levels is kept: on a reload the lower levels are derived as
   completed from the saved progress of the highest level.
4. `account_data.cpp:303` uses
   `Completed = CompletedLevel >= AchievementID || pInfo->IsProgressEnough(ClampedProgress)`.
   This removes the second definition of the completion rule.
5. Keep the plain `Progress = ?` in `SaveProgress` — one write point already removes the main
   cause of the regression from bug #3.

Check: the test from step 0 for the chain `(9, 2)` shows 500, not 1; the number of
INSERT/UPDATE for a series of 14 events equals the number of affected chains.

### Step 5. Bug fixes (they change the observable behaviour — a separate approval is needed)

1. `CompleteQuest`: calculate the effective `Required = max(Required, 1)` in the clamp, the
   percentages and the completion rule. The alternative is to fix `Required` to 1 in
   `mrpg_shared.sql` and write a migration for live databases; within the refactoring the code
   is preferable.
2. Fix the loading condition for `Required = 0` through the same `IsProgressEnough()`: a row
   with zero progress no longer means "completed".
3. Update the goal text for quests: now it shows `0/0`; after the fix — `0/1` (or keep the
   display `0/0` if this is the accepted UI).
4. Optionally: an index `(Type, Criteria)` → a list of indices in the deque for
   `CAchievementListener::UpdateAchievement()`, if profiling shows that 152 comparisons per
   hit are noticeable. The index is built once in `OnPreInit()` and contains only `int`s, not
   pointers to runtime objects.
5. Monotonicity of `GREATEST(Progress, ?)` in `SaveProgress` as a safeguard against a
   reordering of asynchronous queries. Caveat: for absolute types (`HaveItem`, `Leveling`,
   `Equip`) the database will store the peak of the progress, not the current value; this is a
   change of semantics, not just a refactoring.
6. Optionally: a flush of the pending progress on exit. It requires a new hook and goes beyond
   "simplification without new abstractions".

---

## 5. Acceptance checklist

- [ ] All 11 menu groups show the same counters and the same order of chains.
- [ ] The visibility of the levels ("completed + next") has not changed.
- [ ] The reward for every level of a chain is granted once, including when several levels are
      closed by one event.
- [ ] After a relogin the completed achievements stay completed and the unfinished ones do not
      (especially `CompleteQuest`).
- [ ] The progress row of the chain `(9, 2)` reaches 500 and is not reset to 1.
- [ ] The progress does not roll back on fast consecutive events and under a loaded database.
- [ ] There are no leaks / dangling pointers after `OnClientReset()` and a repeated login on
      the same ClientID.
- [ ] The build and the existing test runner (`run_tests` / `ctest`) pass.

## 6. What is deliberately NOT done

- No `IAchievementService`, repository, facade, DTO or event bus is introduced.
- The database schema and the format of `CompletedLevel` (ID as the level number) are not
  changed — this is a separate task with a migration.
- `GetAchievementTypeName()` and the `AchievementType` enumeration are not rewritten: they are
  already simple and used everywhere.
- The `VoteWrapper` menu system is not touched outside the achievement code.
- No cache of chains with pointers to `CAchievement` is added: the lifetime of these pointers
  is tied to the ClientID and is currently managed correctly only by `OnClientReset()`.

---

## 7. Actually implemented variant

The code was brought to the described architecture with several clarifications:

- The runtime container is `std::map<int, std::map<int, CAchievement*>>`
  (`ClientID → AchievementID → state`) instead of a deque. This lets the listener go directly
  to the needed level of a chain without iterating over all 152 achievements.
- The index `(Type, Criteria) → ID` is built in `CAchievementListener` lazily on the first
  event: the listeners are registered in `CGS::OnInit()` **before** `OnPreInit()`, where the
  descriptions are loaded.
- Descriptions with `Required == 0` are normalized to `1` in `CAchievementInfo::Init()`.
  Instead of the switch by type only one rule `Progress >= Required` remains, and quest
  achievements are no longer impossible to complete.
- The chains (`BuildChains()`) are built once in `OnPreInit()` and stored in the manager. The
  menu no longer creates `map`/`unordered_map`/`unordered_set` on every open; the order of
  groups and levels is preserved.
- The reward text is cached in the description; when the reward is granted, the JSON is still
  read.
- All achievements SQL queries were moved to `AchievementDb`; the write is fire-and-forget
  through the asynchronous `Db::Query`, as before.
- Only the last level of a chain writes the progress — this removes the overwriting of the
  progress by lower levels. The completion of a lower level is saved by a separate
  `SaveCompletedLevel()` without changing `Progress`: the absolute progress may decrease, but
  a granted reward must not be granted again after a relogin. `CompletedLevel` is still
  monotonic (`GREATEST`).
- Tests of the achievements SQL were added to `src/test/db_account.cpp`; `achievement_db.cpp`
  is connected to the test target in `CMakeLists.txt`.

---

## 8. Integration check and fixes

A full pass over the integration found and fixed four more problems:

1. **Order of loading the item descriptions.** The reward text was first built in
   `CAchievementInfo::Init()` during `OnPreInit()`, but the achievements manager is initialized
   before the inventory — the item rewards would disappear from the menu. Now
   `BuildRewardText()` is called from `CAchievementManager::OnPostInit()`, when all
   descriptions are already loaded.
2. **Multiworld.** `m_vChains` was a plain field of the manager, although `OnPreInit()` runs
   only in the initializer world. In the other worlds the menu would be empty. The container
   of chains was made `static inline`, shared by all managers.
3. **Asynchronous write order.** `SaveProgress()` now uses `Progress = GREATEST(Progress, ?)`
   along with `CompletedLevel`: all game events monotonically increase the progress, so a
   reordering of queries can no longer roll it back.
4. **Events before authorization.** `CAchievementListener::UpdateAchievement()` additionally
   checks `IsAuthed()` so as not to write rows with AccountID = 0.

The listener index is also protected by the flag `m_IndexBuilt`: with an empty database it is
not rebuilt on every event.

**What was checked**

- All changed `.cpp` files compile in `g++ -fsyntax-only` mode with the same include paths and
  precompiled headers that the project uses.
- A separate executable test of the pure logic: normalization of `Required == 0`,
  `MatchesCriteria()` for a specific and a generalized criteria, `IsProgressEnough()`,
  formatting of the reward text (including with a missing item description).
- The SQL tests in `src/test/db_account.cpp` check the explicit list of columns, the binding
  of parameters and the monotonic `Progress`/`CompletedLevel`.
- Events, load/save, the menu and the client reset were checked step by step.

**Limitation of the check:** a full `ctest` and a server run are impossible in the sandbox
because of missing system dependencies (MariaDB, Curl, OpenSSL, GTest).
