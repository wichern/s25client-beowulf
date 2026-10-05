# s25py

An in-process Python/C++ bridge for running s25client games headlessly and driving one
player's build-order/build-location decisions from Python. This is the trajectory bridge
for Chapter 3 ("self-play PPO") of `extras/beowulf`'s training pipeline (see
`extras/beowulf/AGENTS.md`), kept as a separate module since it needs a pybind11 extension
rather than replay/offline data files.

## What it does (and doesn't) do

`GameEnvironment` is a gym-like, **event-driven** bridge: `reset()`/`step()` advance a
real headless `Game`/`GameWorld` until the externally-controlled player's next decision
point, then pause and return that decision's `Observation` (plus the reward for the
decision that was just resolved). There are two decision types, mirroring
`beowulf::Beowulf`'s own two-level BuildOrder -> BuildLocation flow:

- **BuildOrder**: every `BuildOrderDecisionIntervalGf` frames, choose a `BuildingType` to
  build next (or NoOp/skip).
- **BuildLocation**: only raised as an immediate follow-up if BuildOrder picked a
  buildable type; choose an index into that decision's `candidates` (or NoOp to skip
  placing it after all).

The externally-controlled player is a `PpoPlayer` (`PpoPlayer.h`/`.cpp`) -- a new
`AIPlayer` subclass, not registered with `AIFactory` and not selectable as an in-game AI.
It reuses the same building blocks `Beowulf` uses internally (`GameObserver` for
observations, `BuildLocations` for candidate search, `RoadBuilder` to connect newly placed
buildings, `EconomyManager`/`DeconstructionPlanner` for base economy upkeep) but never
calls a BuildOrder/BuildLocation model itself -- it just waits for `step()`'s `Action`.
Every other player slot in `GameSettings.aiTypes` is a normal `AIFactory`-created AI
(AIJH/Beowulf/Dummy).

Reward is only the terminal win/loss signal (+1 for a win, -1 for a loss, 0 otherwise). The
winner of a finished game is the undefeated player with the most land, like in
`beowulf-battle` (`Conquer3_4` ends the game without defeating anyone). Game commands are
executed every 20 GF (network frames) and AIs are told which GFs are network frames, also like
`beowulf-battle` -- AIJH only starts new constructions on network frames.
Dense potential-based shaping is omitted from the C++ bridge and can be computed in Python
from the raw economy metrics returned in StepResult.metrics (see extras/beowulf for the
definition of Φ and how to combine metrics).

**Scope as of this writing: bridge only.** Real actions, observations and reward work
end-to-end (see `test.py`), but there is no value head, no PPO update loop, and no
self-play league yet -- those are separate, not-yet-started follow-up work.

## Building

Built as part of the normal CMake configure (see the repo root `s25-dev-workflow` skill):

```bash
cd build && cmake --build . --target s25py -j$(nproc)
```

This produces `build/lib/s25py.cpython-<ver>-<arch>.so`.

## Running

`s25py` links against `s25Main`, which uses `RttrConfig`/`RTTRCONFIG.Init()` to locate game
data -- the same machinery every other RTTR binary (`s25client`, `ai-battle`,
`beowulf-battle`, ...) uses. Since this is loaded into a `python3` process rather than run
as one of those binaries, `RttrConfig` can't auto-detect the install prefix from the
current executable's path: **you must set `RTTR_PREFIX_DIR`** to the CMake build/install
directory (the one containing `bin/`, `lib/`, `share/s25rttr/`), e.g. `build/`. Without it,
`GameEnvironment()`'s construction fails early with a `logs/...` "could not open for
writing" error (Note: `RttrConfig::Init()` also makes this prefix directory the process's
current working directory as a side effect -- don't rely on relative paths elsewhere in
the same process after constructing a `GameEnvironment`).

```bash
export PYTHONPATH=build/lib:$PYTHONPATH
export RTTR_PREFIX_DIR=build
python3 extras/s25py/test.py
```

`test.py` runs one episode with a random policy (mostly NoOp, occasionally trying to build
a Woodcutter) against a Beowulf opponent on the Bergruft map, and prints the total reward.
It's meant as a smoke test / usage example, not a training script.

## Python API

- `s25py.GameSettings`: `mapPath` (supports `<RTTR_X>` placeholders, see
  `RttrConfig::ExpandPath`), `aiTypes` (list of `s25py.AIType`, one per player slot),
  `ppoPlayerId` (index into `aiTypes` for the externally-controlled slot -- that entry's
  `aiTypes` value is ignored), `aiLevel` (`s25py.AILevel`, default `Hard` like `beowulf-battle`), `maxGameFrames` (0 = no limit), `objective`
  (`s25py.GameObjective`), `randomSeed`, `saveReplay`.
- `s25py.GameEnvironment`: `reset(settings) -> StepResult`, `step(action) -> StepResult`.
- `s25py.Action`: `type` (`s25py.ActionType.BuildOrder`/`BuildLocation`), `choice` (an int
  `s25py.BuildingType` ordinal for BuildOrder, a candidate index for BuildLocation, or
  `s25py.NO_OP` for either).
- `s25py.Observation`: `type` (`s25py.ObservationType.BuildOrder`/`BuildLocation`/`None_`),
  `global_` (1D numpy float array, global/game-state features), `candidates` (1D numpy
  float array, flattened `[numCandidates, candidateFeatureDim]`, BuildLocation only),
  `numCandidates`, `candidateFeatureDim`, `buildingType` (the `s25py.BuildingType` the
  pending BuildLocation decision is for).
- `s25py.StepResult`: `observation`, `reward` (float), `terminated` (bool, episode
  genuinely ended, e.g. game over), `truncated` (bool, `maxGameFrames` reached).

`global_`/`candidates` mirror `beowulf::Observation`'s layout 1:1 (see
`libs/s25main/ai/beowulf/Observation.h`), so features stay comparable with the chapter-1/2
IL/AWR models trained in `extras/beowulf` -- no second, parallel feature-layout mirror.
