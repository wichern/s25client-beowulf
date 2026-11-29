# Agent Notes for s25client (Return To The Roots)

This file collects practical, codebase-specific knowledge to make future AI-assisted
sessions faster. It is not user-facing documentation (see `README.md` for that).

For build/test/format/static-analysis workflows, see the `s25-dev-workflow` skill
(`.github/skills/s25-dev-workflow/SKILL.md`) — it stays in sync with this section and with
`tools/dev/*.sh`.

## Build

Two build dirs typically exist:
- `build/` — `CMAKE_BUILD_TYPE` empty (NOT Release) → `RTTR_Assert` is **active**. Prefer
  this for development; it catches bugs (asserts) that Release silently ignores.
- `build_Debug/` — `CMAKE_BUILD_TYPE=Debug`.

Incremental build of a single target (fast, only rebuilds what's needed):
```
cd build && cmake --build . --target s25Main -j$(nproc)
```
Useful targets: `s25Main` (core lib), `Test_integration` (all integration/unit tests,
there is no separate `Test_simple`), `ai-battle`, `beowulf-battle`, `replay-data-extraction`, `s25client`.

Always rebuild `s25Main` before `Test_integration`/`ai-battle`/`beowulf-battle`/`replay-data-extraction`
since they link against it.

## Running tests

```
cd build/bin && ./Test_integration --run_test=<SuiteName> --log_level=all
```
Run the full suite (no `--run_test`) to check for regressions after touching shared
code (e.g. `GameWorld.cpp`, notification headers) — many disabled suites are skipped
automatically ("Test suite X is skipped because disabled"), that's expected/normal.

## Static analysis / CI expectations (see `.github/workflows/static-analysis.yml`)

- `clang-format` (v10) is enforced on `extras libs tests external/lib*` — run
  `tools/dev/format-changed.sh` before committing (resolves/installs a real v10 binary
  itself; don't rely on a bare `clang-format` on PATH, it's often the wrong version or
  missing entirely).
- Include guards checked via `tools/ci/checkIncludeGuards.sh`.
- `tools/ci/staticValidation.sh` also fails on UTF-8 violations and buggy
  `boost::filesystem::canonical(` usage (use `using bfs::canonical; canonical(...)`
  instead on non-Windows).
- SPDX license header required at top of every source file:
  `// SPDX-License-Identifier: GPL-2.0-or-later`.

## Architecture gotchas learned so far

- **AIInterface command queuing is asynchronous.** `AIInterface::SetBuildingSite`,
  `SetFlag`, `BuildRoad`, `DestroyBuilding` etc. just queue a `gc::GameCommand` into the
  AI's own `gcs` vector; they are executed later when the game loop calls
  `FetchGameCommands()` and then `gc->Execute(world, playerId)`. Never assume a queued
  command already happened in the world on the same tick.
- **Use `BuildingNote` notifications, not polling**, to react to build outcomes.
  `GameWorld::SetBuildingSite()` publishes `BuildingNote::BuildingSiteAdded` on success
  and `BuildingNote::SetBuildingSiteFailed` on each failure branch;
  `GameWorld::DestroyBuilding()` publishes `BuildingNote::DestructionFailed` when
  destruction isn't allowed. Notifications fire **synchronously** during
  `gc->Execute(...)`, i.e. while executing the previously-fetched (now-empty-swapped)
  command batch — so any new commands queued from inside a notification handler go into
  a *fresh* `gcs` vector and are picked up on the *next* `FetchGameCommands()` cycle.
  This is safe (no iterator invalidation) and is the correct way to chain
  build → connect-road / demolish logic (see `Beowulf::OnNotification`).
- **`BuildingNote` consumers use `switch(note.type)`.** Whenever a new `BuildingNote`
  enum value is added, grep for all switch-based consumers and add explicit
  (no-op-is-fine) cases — a `default: RTTR_Assert(false)` will crash in Debug/plain
  builds. Known consumers as of this writing: `desktops/dskGameInterface.cpp` (safe
  `default: break;`), `ai/aijh/AIPlayerJH.cpp::HandleBuildingNote` (was unsafe, fixed),
  `ai/beowulf/Beowulf.cpp::OnNotification`.
- **`BuildingRegister::GetBuildings(BuildingType)` asserts `BuildingProperties::IsUsual`**
  — only valid for "usual"/production buildings, NOT HQ/military/warehouse/harbor. For
  counts across *all* building categories use
  `player.GetBuildingRegister().GetBuildingNums().buildings[bt]` /
  `.buildingSites[bt]` instead.
- **Beowulf's `BuildOrderModel`/`BuildLocationModel` input dimension is coupled to
  `GameObserver`'s iteration order/filter** (`BuildingProperties::IsValid`, per-type
  counts). Changing that filter/order breaks compatibility with the bundled trained
  model `libs/s25main/ai/beowulf/buildorder_model.bin` — fix bugs by adjusting what
  value is read per type, not by changing which types are iterated.
- **`BuildOrderModel::RankBuildingTypes()` output indices map directly to `BuildingType`
  enum values** (`static_cast<BuildingType>(idx)`); this mapping is also used by
  `extras/beowulf/replay-data-extraction/DatasetWriter.cpp` when generating training data — don't break it.
- **Any change to `GameObserver` features (values, caps in `GameObserver.h`, order) breaks
  the bundled models** even if the dimension stays the same → regenerate datasets and
  retrain (`extras/beowulf/README.md`), and mirror names in
  `extras/beowulf/common/feature_names.py`.
- **BuildLocation candidates must be computed identically in Beowulf and replay-data-extraction**:
  both call `GameObserver::BuildLocations(type, &pts)` →
  `BuildLocations::CalculateForPlayer` (search centers = storehouses + border military
  buildings, round-robin merge, cap `MaxBuildLocationCandidates`). Never make the search
  depend on the chosen/label point (that was the old train/runtime mismatch).
- **`BuildingQuality` is not a total order** (`Nothing, Flag, Mine, Hut, House, Castle,
  Harbor`): e.g. `bq < minBq` accepted every hut+ spot for mines. Use
  `canUseBq(bq, required)`.
- **Beowulf's economy settings are rule-based** (`ai/beowulf/EconomyManager`, port of the
  AIJH tool/military/distribution/coins/troop-limit/forester/granite-mine rules with the
  same intervals); the ML models only decide build order and location. Disable for
  ablations via `Beowulf::SetEconomyManagementEnabled(false)` / `beowulf-battle
  --beowulf-economy off`.
- **Beowulf's `ExpansionGuard`** (`ai/beowulf/ExpansionGuard`) is a rule on top of the
  BuildOrder model: while the player has no finished military building it forces a barracks
  (else guardhouse) unless one is under construction and blocks watchtower/fortress. Applied in
  `Beowulf::TryBuildNext` *and* `s25py::PpoPlayer` (via the BuildOrder action mask: the forced type
  is the only allowed action), so PPO trains with the same behaviour. Disable via
  `Beowulf::SetExpansionGuardEnabled(false)` / `beowulf-battle --beowulf-expansion-guard off`.
- **Beowulf's `SupplyGuard`** (`ai/beowulf/SupplyGuard`) is a second rule on top of the BuildOrder
  model: once a military building exists it forces (one per decision, each type retried at most every
  500 GF) the first missing building of simplified AIJH `BuildingPlanner` minimums for the
  mine/food/iron/weapons/beer/coin chain, gated by GF (mines+farm from 6k, smelter/armory/mill/bakery/
  well/gold mine/mint from 15k, brewery and extra wells/farms from 25k). Without it the argmax model never built a brewery
  and recruited no soldiers (run2). Applied in `Beowulf::TryBuildNext` and `s25py::PpoPlayer` like the
  `ExpansionGuard`; disable via `SetSupplyGuardEnabled(false)` / `--beowulf-supply-guard off`.
- **`noBaseBuilding` constructor auto-creates the flag** at `GetFlagPos()` if none
  exists yet; an explicit `SetFlag()` call beforehand is harmless (no-op if a flag is
  already there) but technically redundant.
- **Test harness pattern** (`WorldWithGCExecution` fixture, used e.g. in
  `tests/s25Main/integration/testBeowulf.cpp`): fetch `ai->FetchGameCommands()` *before*
  running N more game-frames, then execute the previously-fetched commands *after* —
  this introduces an inherent delay of a few GFs between an AI decision and its
  execution in the test world, distinct from the real `HeadlessGame`'s ~20-GF network
  frame cadence. Notification-driven follow-up actions (e.g. road building right after
  `BuildingSiteAdded`) still work correctly with this pattern.
- **`extras/ai-battle`** is a headless CLI to run AI-vs-AI games
  (`extras/ai-battle/main.cpp`, `HeadlessGame.{h,cpp}`). It supports `--ascii-map` to
  dump the final map state via `AsciiMap` (drawing all players first via
  `drawPlayer()`), useful for quickly inspecting end states without a GUI. It's generic/
  Beowulf-agnostic — no `EconomyMetrics`/`--stats-interval`/`--beowulf-*` flags.
- **`extras/beowulf/battle`** (binary `beowulf-battle`) is a training-only fork of
  `extras/ai-battle` with everything Beowulf-specific layered on top: `--beowulf-*`
  override flags (temperature, build-location mode, economy on/off, custom
  build-order/build-location `.bin` models) and `--stats-interval`, which prints a live
  console table of `beowulf::EconomyMetric`s per player (always tracked; the JSON
  `--result-json` time series needs `--stats-interval` too). `EconomyMetrics` itself lives in
  `extras/beowulf/common_cpp/` (static lib `beowulf-metrics`, linked by both `beowulf-battle`
  and `replay-data-extraction`) — it's only consumed by training tooling, never by the in-game
  client or the live `Beowulf` AI, so it's not part of `s25Main`.
- **`RoadBuilder::FixRoadNetwork(aii, isPending, onCommandQueued)`** removes dead-end flags
  (no building, ≤1 road, recursively), reconnects buildings/sites not connected to a warehouse
  and demolishes unconnectable building sites. Beowulf runs it every `FixRoadNetworkIntervalGf`
  and on the next decision tick after `BuildingNote::Destroyed/Lost/LostLand/NoRessources` or
  `RoadNote::ConstructionFailed` (no longer an assert). Flags with commands queued in the last
  `PendingCommandTimeoutGf` are skipped (commands execute with network delay).
- `RoadBuilder`/`BQCalculatorPreview` store the anticipated point **by value** (a
  `const MapPoint&` member dangled for `RoadBuilder(gwb)` with the default argument).

## Where things live (quick map)

- `libs/s25main/ai/beowulf/` — the ML-driven "Beowulf" AI (build-order/build-location
  models + `Beowulf.{h,cpp}` decision loop, `GameObserver.cpp` feature extraction,
  `RoadBuilder`/`BuildLocations` for placement logic).
- `libs/s25main/ai/aijh/` — the classic rule-based AI ("AIJH"); `Jobs.cpp` has the
  reference pattern for deferred road-building via polling
  (`gwb.GetSpecObj<noBuildingSite>()`), which Beowulf has since replaced with
  notifications.
- `libs/s25main/notifications/` — notification type definitions (`*Note.h`); check for
  all switch-based consumers whenever adding new enum values.
- `libs/s25main/world/GameWorld.cpp` — core world mutation entry points
  (`SetBuildingSite`, `DestroyBuilding`, ...) and where most `BuildingNote`s originate.
- `tests/s25Main/integration/` — integration tests using real world fixtures; only
  binary is `Test_integration` (built via the `Test_integration` CMake target).
- `extras/ai-battle/` — generic, Beowulf-agnostic headless AI-vs-AI CLI tool.
- `extras/beowulf/` — the Beowulf ML training pipeline: `common_cpp/` (`EconomyMetrics`,
  static lib `beowulf-metrics`), `battle/` (training fork of `ai-battle`, binary
  `beowulf-battle`), `replay-data-extraction/` (dataset extraction from replays), and the
  `data/`/`common/`/`analysis/` training scripts (`train_buildorder.py`,
  `train_buildlocation.py` are at the top level; see `extras/beowulf/README.md` for the
  chapter-by-chapter workflow). Generated/temporary artifacts (replays, datasets, trained
  models, benchmarks, sweeps) live under `extras/beowulf/.tmp/` (gitignored).
  `extras/beowulf/AGENTS.md` has the detailed training-pipeline notes.
