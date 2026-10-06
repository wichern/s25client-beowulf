# Performance improvement plan: `beowulf-battle` / `replay-data-extraction`

This document is the "why is it slow and what should we do about it" companion to the
[`perf` how-to chapter](README.md#finding-performance-bottlenecks-with-perf) in the
README. That chapter explains *how* to reproduce a profile; this file records concrete
*findings* from real profiling runs and a prioritized plan to act on them.

Status: **planning only** — nothing in this document has been implemented yet. Update
the checkboxes as items land.

## How the measurements were taken

- Binaries built in `build_Release` (`CMAKE_BUILD_TYPE=RelWithDebInfo`: optimized code
  with debug symbols — required for `perf` to resolve reasonable stack traces/symbols).
- `replay-data-extraction`: profiled over a **full real replay** (`Bergruft_p2_gf500000_conquer_0000.replay`,
  ~500,000 GF, ~2,880 `SetBuildingsite` commands across both players), which exercises
  the ML-dataset-extraction code path (`GameObserver`/`BuildLocations`/`DatasetWriter`)
  in addition to plain game simulation.
- `beowulf-battle`: profiled playing a real game, Beowulf vs. AIJH, `--objective conquer
  --maxGF 1000000` on the same map (`Bergruft.swd`), which exercises Beowulf's
  *live decision-making* (`Beowulf::OnNotification` → build/road decisions every
  `BuildOrderDecisionIntervalGf` = 50 GF) instead of dataset extraction. This run took
  ~41s wall-clock and captured 160k samples — plenty for a `-g none` flat report.
- Command used for both (fp-based call graph, not `--call-graph dwarf`, for speed):
  ```
  perf record -g -o /tmp/perf_<name>.data -- ./<binary> <args>
  perf report -i /tmp/perf_<name>.data --stdio -g none --percent-limit 0.8
  ```
- The machine is shared with other jobs (e.g. concurrent dataset-generation batches),
  which affects wall-clock time but not per-process `perf` cycle-percentage attribution.
- Caveat: with frame-pointer (non-dwarf) call graphs, `perf` sometimes attributes a
  return-address sample to the *previous* function in binary layout when the callee was
  tail-called/inlined at a call site (e.g. spurious `GameWorld::~GameWorld()` entries at
  the top of the "Children" view). Trust the **Self** column; treat "Children"-only
  entries with 0.00% Self as attribution noise, not real hotspots.

## Findings

### `replay-data-extraction` (dataset extraction over a full replay)

| Self % | Function | Where |
|---|---|---|
| 19.0% | `RoadPathFinder::FindPathImpl<Carrier>` | core engine — ware-route recalculation (`Ware::RecalcRoute` ← `nofCarrier::Walked`) |
| 7.4% | `FreePathFinder::FindPath<PathConditionHuman>` | core engine — human/hunter pathfinding |
| ~32% (aggregate) | `GameObserver::BuildLocations()` → `BuildLocations::Calculate` | `libs/s25main/ai/beowulf/{GameObserver,BuildLocations}.cpp` — BFS out to `MaxBuildLocationDistance` (40 tiles) from the nearest warehouse, run once per `SetBuildingsite` sample (~2,880 times in this replay) |
| 4–8% (aggregate) | `__dynamic_cast`, `__do_dyncast`, `__strcmp_avx2` | RTTI overhead from `World::GetSpecObj<T>()` (`dynamic_cast` under the hood), called heavily from `RoadBuilder` |

Roughly 44% of total runtime is genuine game-engine simulation (would happen with any
AI or even a plain replay with no AI attached), ~32% is Beowulf's own per-command
dataset-extraction BFS, and 4–8% is avoidable RTTI overhead.

### `beowulf-battle` (live Beowulf decision-making, 1,000,000 GF, both AIs playing)

| Self % | Function | Where |
|---|---|---|
| 15.6% | `MapBase::GetNeighbour(Point, Direction)` | core engine, called pervasively from Beowulf's road/BQ evaluation |
| 13.0% | `World::GetPointRoad(Point, Direction)` | core engine |
| 7.8% | `GameWorldBase::IsRoadAvailable(bool, Point)` | core engine |
| 7.3% | `beowulf::RoadBuilder::IsRoadPossible(Point, Direction)` | `libs/s25main/ai/beowulf/RoadBuilder.cpp` |
| 5.3% | `beowulf::BuildLocationModel::ScoreCandidate(...)` | `libs/s25main/ai/beowulf/BuildLocationModel.cpp` — actual NN inference |
| 4.6% | `World::GetNO(Point)` | core engine |
| 4.4% | `beowulf::FindPath<...>` (inside `RoadBuilder::CanConnect`) | `libs/s25main/ai/beowulf/RoadBuilder.cpp` |
| 4.2% | `World::GetTerrainsAround(Point)` | core engine |
| 3.5% | `BQCalculator::operator()<...>` | core engine, invoked from `RoadBuilder::GetBQ` |
| 2.8% | `beowulf::BQCalculatorPreview::GetBM(Point)` | `libs/s25main/ai/beowulf/RoadBuilder.cpp` |
| 2.9% + 1.1% + 1.7% | `__do_dyncast`, `__dynamic_cast`, `__strcmp_avx2` | RTTI overhead, same source as in `replay-data-extraction` |

Unlike `replay-data-extraction`, there is no disk-bound dataset writing here — this is **pure
decision-time cost**. Summing all of Beowulf's own road/BQ/candidate-evaluation
functions above (`GetNeighbour` + `GetPointRoad` + `IsRoadAvailable` +
`IsRoadPossible` + `FindPath` + `BQCalculator` + `BQCalculatorPreview` +
`GetTerrainsAround` + `IsPlayerTerritory`) accounts for **roughly two-thirds of total
runtime**. The neural-net scoring itself (`ScoreCandidate`, 5.3%) is comparatively
cheap — the expensive part is generating/evaluating road-building candidates, not the
model inference.

### Cross-cutting takeaway

Both binaries spend the majority of their Beowulf-attributable time in the same
candidate/road/BQ evaluation machinery (`RoadBuilder`, `BuildLocations`,
`BQCalculatorPreview`), driven by the same core-engine primitives
(`MapBase::GetNeighbour`, `World::GetPointRoad`, `GameWorldBase::IsRoadAvailable`,
`BQCalculator`). RTTI overhead from `World::GetSpecObj<T>()`'s `dynamic_cast` shows up
consistently (4–8%) in both profiles. Core-engine pathfinding (`RoadPathFinder`,
`FreePathFinder`) is a large cost in `replay-data-extraction` specifically because that replay is
long and combat/economy-heavy; it is orthogonal to Beowulf and shared by all AIs/replays.

## Improvement plan

Ordered by expected impact vs. risk/effort. None of these are implemented yet.

1. **Reduce redundant road/BQ evaluation cost in `RoadBuilder`/`BuildLocations`
   (highest impact, ~30–65% of profiled time, Beowulf-only code — lowest risk to other
   AIs).**
   - [ ] Check whether `BuildLocations::Calculate`'s BFS re-evaluates road
     possibility/BQ for the same edge/point from multiple neighbouring BFS steps;
     memoize per-point results within a single `Calculate()` call if so.
   - [ ] Re-examine whether `MaxBuildLocationDistance = 40`
     (`libs/s25main/ai/beowulf/GameObserver.h`) can be reduced without hurting model
     quality — BFS cost grows roughly with the number of reachable tiles, so this is a
     direct lever. Would need re-validation against the trained model's expected input
     distribution (see `AGENTS.md` note on `BuildOrderModel`/`BuildLocationModel` input
     coupling) before changing.
   - [ ] For `beowulf-battle`/live play specifically: consider only scoring build
     locations lazily (stop early once a "good enough" candidate is found) instead of
     always evaluating the full candidate set, if decision quality allows.
   - Estimated effort: medium (self-contained to `libs/s25main/ai/beowulf/`).

2. **Replace hot `dynamic_cast` calls with cheaper type-checked casts (medium
   impact, ~4–8% of profiled time, touches core engine — needs care).**
   - `World::GetSpecObj<T>()` (`libs/s25main/world/World.h:153,159`) uses
     `dynamic_cast<T*>(GetNode(pt).obj)` / `dynamic_cast<const T*>(...)`, called
     pervasively from `RoadBuilder` (`HasFlag`, `HasRoad`, etc.).
   - [ ] Investigate whether the engine already has a cheap type-tag
     (e.g. `GameObject::GetGOT()`/similar enum) that could gate the cast with a simple
     integer comparison before falling back to `static_cast`, avoiding the RTTI
     lookup/`strcmp` on the common (correct-type) path.
   - [ ] If no such tag exists project-wide, evaluate cost/benefit of adding one vs.
     leaving as-is — this is core-engine code shared by all AIs, so changes need
     broader regression testing (full `Test_integration` suite), not just Beowulf tests.
   - Estimated effort: medium-high (core engine change, wider blast radius).

3. **Investigate carrier ware-route pathfinding cost (largest single line item in
   `replay-data-extraction`, but likely out of Beowulf's scope).**
   - `RoadPathFinder::FindPathImpl<Carrier>` (19% self-time in the replay-data-extraction profile)
     is core game simulation, not Beowulf code, and affects every AI/replay equally.
   - [ ] Confirm via a profile of a replay with **no** AI attached (or AIJH-only) that
     this cost is indeed AI-independent before spending effort here — if confirmed,
     treat as a separate, non-Beowulf-specific performance topic (or explicitly
     out-of-scope for this training pipeline's goals).

4. **Not recommended right now: parallelizing within a single `replay-data-extraction`/`beowulf-battle`
   run.**
   - The existing workflow already runs many `replay-data-extraction` processes concurrently
     (one per replay) for dataset generation; the bottleneck is per-call algorithmic
     cost (items 1–2 above), not a lack of parallelism. Revisit only after 1–2 are
     addressed and per-run cost is still too high.

## Suggested validation after making changes

- Re-run the exact `perf record`/`perf report` commands from the
  [README perf chapter](README.md#finding-performance-bottlenecks-with-perf) on the same
  replay/map before and after a change, and compare Self% for the targeted function(s).
- Run the full `Test_integration` suite (not just Beowulf suites) after any change to
  `World::GetSpecObj` or other core-engine hot paths, since those are shared by all AIs.
- For `BuildLocations`/`MaxBuildLocationDistance` changes: re-run
  `extras/beowulf` model evaluation (see `analysis`) to confirm build
  quality/model accuracy hasn't regressed, since the trained model's input distribution
  is coupled to these parameters (see `AGENTS.md`).
