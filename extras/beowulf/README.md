# beowulf

Overview of all attempts, findings and the backlog: [`FINDINGS.md`](FINDINGS.md).

Trains the ML parts of the **Beowulf** AI (`libs/s25main/ai/beowulf`): *what* to build next
(BuildOrder) and *where* (BuildLocation). Details for deep dives and agents: [`AGENTS.md`](AGENTS.md).

Shared infra used by every chapter below: `common_cpp/` (the `beowulf-metrics` C++ library),
`battle/` (binary `beowulf-battle`, self-play games), `replay-data-extraction/` (binary
`replay-data-extraction`, dataset extraction from replays), `data/` (replay/dataset generation
scripts), `common/` (Python dataset/model/export code), `analysis/` (benchmark, hyperparameter
sweep, sensitivity analysis).

Scope for now: **one map (Bergruft, 1v1), objective conquer.** Scale up only once the pipeline
is reliable and measurable.

## Architecture (since 2026-11-29)

Beowulf is its own computer player (`AI::Type::Beowulf`, selectable in the lobby after AIJH Hard).
It is **built on AIJH** (`beowulf::Beowulf : AIJH::AIPlayerJH`) and only overrides AIJH's decision
points; everything else (job queue, roads and connecting sites, economy settings, attacks,
demolition) is AIJH's code:

| AIJH decision point (virtual, default = AIJH's rules) | Beowulf |
| --- | --- |
| `isBuildingWanted(type)`, `chooseMilitaryBuildingType(pt)` | BuildOrder model, via build tokens (`ModelBuildOrder`) |
| `chooseBuildingPosition(type, aijhChoice)` | BuildLocation model (`ModelPlacement`) |
| `onRunGF(gf)`, `onConstructionOrdered(type, pt)` | make decisions, queue jobs, spend tokens |

Plain AIJH is unchanged: `analysis/check_aijh_identity.py` plays the same AIJH games with an
upstream build and this one and compares commands and final state bit for bit. Ablations:
`beowulf-battle --beowulf-buildorder aijh` (AIJH decides what) and `--beowulf-buildlocation aijh`
(AIJH decides where). The rule guards are off by default (`--beowulf-expansion-guard/--beowulf-supply-guard on`).

A third bundled model, the learned supply decision (`ModelSupply`, `supply_model.bin`), decides every
250 GF *in addition* to the BuildOrder decision which building of the food/beer/iron/weapons/coin chain
is missing (and, before the first military building, a barracks or guardhouse). It was trained by
`train_supply.py` (DAgger on the SupplyGuard/ExpansionGuard rules, rounds with games up to 400k GF
since supply v4) and replaces both guards; only the
guard's "no watchtower/fortress before the first military building" stays as a mask.
`--beowulf-supply-model off` plays without it, `--beowulf-supply-model X.bin` uses another one.
Attacks are AIJH's, with one difference: Beowulf attacks an occupied HQ/harbor/storehouse only
with more soldier strength than its defenders (`--beowulf-warehouse-attack-check off` = AIJH's rule).
The notes on Beowulf's own RoadBuilder/EconomyManager/attack code in [`AGENTS.md`](AGENTS.md)
describe the architecture before this change. That code is now only used by `extras/s25py`'s
`PpoPlayer`, which still has to be ported. Progress and measurements: [`PROGRESS.md`](PROGRESS.md).

### Unified construction

Pass `--unified-construction` to `train_ppo.py` to train one policy over waiting and all legal
building types, including supply-chain buildings. Each decision can grant one build token. The
policy uses the same masked categorical distribution in training and in battle. AIJH executes
the jobs, and the placement model scores locations with its runtime settings.

Use `analysis/benchmark.py --beowulf-unified-construction --beowulf-buildorder-model PATH.bin`
to evaluate an exported checkpoint. Both rule guards and the separate Supply policy are inactive in
this mode. Use the same placement model and BuildOrder decision interval as in training.

## Workflow

Three chapters, each building on the model exported by the previous one:

1. **Imitation learning** (done) — learn to copy the rule-based AIJH bot's build decisions from
   self-play replays.
2. **Advantage-weighted regression** (done) — same training loop, but weight each sample by
   how well the deciding player's economy developed afterwards, instead of weighting every
   decision equally.
3. **Reinforcement learning** (PPO loop implemented, smoke-tested; not yet run for a full
   training session) — fine-tune the chapter-1/2 models beyond what AIJH does, via self-play.

### Chapter 1: Imitation learning

Status: ✅ works end-to-end, ❌ 0/20 vs. AIJH, but economy stays close to AIJH's until ~50k GF.
Details and numbers: [`AGENTS.md` → Status & open items](AGENTS.md#status--open-items).

Build the tools, generate replays, turn them into datasets, train both models, then install the
result into the engine.

```bash
cmake --build ../../build_Release --target beowulf-battle replay-data-extraction
./data/generate_replays.py --count 100         # -> .tmp/replays/Bergruft_p2_gf500000_conquer_*.replay
./data/generate_dataset.py .tmp/replays        # -> .tmp/build_location_dataset/, .tmp/build_order_dataset/

# use cuda for training if available, otherwise fall back to cpu
./train_buildlocation.py --data-dir .tmp/build_location_dataset \
    --out .tmp/out/buildlocation_model --epochs 50 --device cpu
./train_buildorder.py --data-dir .tmp/build_order_dataset \
    --out .tmp/out/buildorder_model --epochs 50 --hidden 256 256 --device cpu

# Install the trained models into the engine (nothing above does this automatically):
cp .tmp/out/buildlocation_model.bin ../../libs/s25main/ai/beowulf/buildlocation_model.bin
cp .tmp/out/buildorder_model.bin ../../libs/s25main/ai/beowulf/buildorder_model.bin
```

Try it out:

```bash
../../build_Release/bin/beowulf-battle --map "<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd" \
    --ai beowulf --ai aijh --objective conquer --maxGF 50000
```

How strong is it? (Beowulf vs. AIJH, alternating seats, win rate + mean end stats)

```bash
./analysis/benchmark.py --count 20 --max-gf 200000 --out-dir .tmp/benchmarks/<name>
```

Which hyperparameters? (trains a grid in parallel, ranks by validation, prints `benchmark.py`
commands for the best configurations)

```bash
./analysis/sweep.py buildorder --data-dir .tmp/build_order_dataset --name sweep_1 \
    --hidden "64 64" "128 128" "256 256" "512 512" --lr 1e-2 1e-3 3e-4
```

> **`sweep.py` never installs a model.** It only trains/ranks configurations under
> `.tmp/sweeps/<name>/<config>/model.{npz,json,bin}` and prints `benchmark.py` commands that load
> the top ones via `--beowulf-buildorder-model`/`--beowulf-buildlocation-model` (no install
> needed just to benchmark). To actually use a sweep result in the engine, `cp` its `model.bin`
> the same way as in the training step above.

Why did the model decide X?

```bash
./analysis/sensitivity_analysis.py buildorder --model .tmp/out/buildorder_model \
    --dataset .tmp/build_order_dataset/<replay>.npz --sample 0
```

### Chapter 2: Advantage-weighted regression

Win/loss is too sparse for this (Beowulf currently wins 0/20 against AIJH, so every sample would
get the same outcome). Instead, each chapter-1 training sample is weighted by dense economic
metrics (`common_cpp/EconomyMetrics.{h,cpp}`, mirrored in `common/metrics.py`): territory size,
produced building materials/food, mined ore, refined iron/coins, weapons, military strength,
productivity, open-building-site backlog, and raw resources still available in the territory.
The full metrics table and the return/advantage formulas (`Phi`, `R_t`, baseline, weights) are in
[`AGENTS.md` → Chapter 2: Advantage-weighted regression](AGENTS.md#chapter-2-advantage-weighted-regression).

The datasets are the same ones used for chapter 1 (the `.npz`/`.json` already carry the metrics
time series and each player's `ai` tag), as long as at least one replay has an `ai: "aijh"`
player to normalize against — e.g. reuse `.tmp/replays`/`.tmp/build_order_dataset` from chapter 1,
or add some Beowulf-vs-AIJH/exploration-temperature replays for more diverse decisions
(`./analysis/benchmark.py --keep-replays`, `beowulf-battle --beowulf-temperature <t>`).

```bash
# weight-by awr switches to the AWR-weighted loss (prints weight min/mean/max and both the plain
# and AWR-weighted val loss/top1 each epoch); --init-from fine-tunes the chapter-1 model instead
# of training from scratch
./train_buildlocation.py --data-dir .tmp/build_location_dataset \
    --out .tmp/out/buildlocation_model_awr --epochs 50 --device cpu \
    --weight-by awr --init-from .tmp/out/buildlocation_model
./train_buildorder.py --data-dir .tmp/build_order_dataset \
    --out .tmp/out/buildorder_model_awr --epochs 50 --hidden 256 256 --device cpu \
    --weight-by awr --init-from .tmp/out/buildorder_model

# override individual metric weights/horizon/beta/cap if needed (defaults: common/metrics.py's
# DEFAULT_METRIC_WEIGHTS, 8000 GF horizon, beta=std(advantages), max weight 20)
./train_buildorder.py --data-dir .tmp/build_order_dataset --weight-by awr \
    --metric-weights produced_boards=2.0 territory_resources=0.0 --horizon-gf 5000 --max-weight 10

cp .tmp/out/buildlocation_model_awr.bin ../../libs/s25main/ai/beowulf/buildlocation_model.bin
cp .tmp/out/buildorder_model_awr.bin ../../libs/s25main/ai/beowulf/buildorder_model.bin
```

Then benchmark the same way as chapter 1 to see whether the AWR-weighted model's economy tracks
AIJH's more closely than the plain imitation-learning one.

### Chapter 3: PPO self-play

Fine-tune the chapter-1/2 policies (same MLPs, plus a freshly-initialized value head) beyond what
AIJH does, via self-play PPO: reward = terminal win/loss + potential-based shaping using the
chapter-2 metrics (`Phi`, computed in Python, see `AGENTS.md` -> Chapter 3 for why). Loop: play
games with the current policy against AIJH through `extras/s25py`'s in-process bridge (worker
subprocess pool) → collect trajectories → GAE → clipped-PPO update (policy + value, separate
optimizers, KL-to-initial-policy penalty) → export `.bin`/checkpoint → repeat. Roads/attacks stay
rule-based. Full design, implementation notes and known limitations (no self-play league yet):
[`AGENTS.md` → Chapter 3: Reinforcement learning](AGENTS.md#chapter-3-reinforcement-learning).

Needs a built `s25py` extension module (see `extras/s25py/Readme.md`) -- `train_ppo.py` resolves
`--build-dir` itself and sets `PYTHONPATH`/`RTTR_PREFIX_DIR` for its worker processes, so you don't
need to set them yourself:

```bash
cmake --build ../../build_Release --target s25py beowulf-battle   # --build-dir default

# UV_PYTHON must match the Python s25py was built for (here 3.10)
UV_PYTHON=3.10 ./train_ppo.py --iterations 100 --episodes-per-iter 40 --workers 12 \
    --lr-policy 1e-4 --ent-coef 0 --kl-coef 0.005 --target-kl 0.02 \
    --eval-every 10 --eval-episodes 60 --eval-modes sample runtime --export-every 5 \
    --init-buildorder .tmp/out/buildorder_model_awr --init-buildlocation .tmp/out/buildlocation_model_awr \
    --norm-data-dir .tmp/awr_combined2/build_order_dataset --out-dir .tmp/ppo/run2

# Score exported models on the fixed evaluation seeds (both seats) without training:
UV_PYTHON=3.10 ./train_ppo.py --out-dir .tmp/ppo/eval --eval-episodes 60 \
    --eval-modes sample sample_type runtime --eval-only .tmp/ppo/run2/iter_0100
```

Outputs: `<out-dir>/config.json`, `metrics.csv` (one row/iteration, incl. building-site and NoOp
diagnostics), `type_counts.csv`, `eval.csv` + `eval_episodes/*.npz` (fixed-seed evaluation vs. the
AIJH opponent, see `AGENTS.md`), `<out-dir>/checkpoint.pt` (for `--resume`), and
`<out-dir>/iter_XXXX/{buildorder,buildlocation,value}_model.{npz,json,bin}` every `--export-every`
iterations.

Benchmark an exported iteration the same way as chapters 1/2 (via `--beowulf-buildorder-model`/
`--beowulf-buildlocation-model`, which `benchmark.py` passes straight to `beowulf-battle`):

```bash
./analysis/benchmark.py --count 20 --max-gf 200000 --out-dir .tmp/benchmarks/ppo_iter50 \
    --beowulf-buildorder-model .tmp/ppo/run1/iter_0050/buildorder_model.bin \
    --beowulf-buildlocation-model .tmp/ppo/run1/iter_0050/buildlocation_model.bin
```

To install the result into the engine, `cp` the `.bin`s the same way as chapters 1/2 (the value
model has no C++ consumer -- it only matters for the training loop itself, see `AGENTS.md`).

`train_ppo.py` accepts several maps: `--map A B C` (consecutive episode pairs -- both seats --
cycle through them), `--eval-maps` (default: `--map`; evaluate generalization on held-out maps) and
`--device cuda|cpu` for the learner. `eval.csv` then has one row per map plus an `ALL` row, and
`map_metrics.csv` has per-map training statistics.

## Full multi-map training on another machine

`full_training/` runs all three chapters on several maps (6 training + 2 held-out maps, objective
`domination`, see `full_training/config.sh`) and benchmarks every stage against AIJH on all of them. The bundled
models were trained on Bergruft only and stall on some other maps (e.g. Insel3, build probability
~1 %), so this is the recommended way to (re)train.

```bash
git clone --recursive <repo> && cd s25client       # commit/push your local changes first!
INSTALL_APT=1 ./extras/beowulf/full_training/setup.sh   # deps (Ubuntu), build, uv/torch, checks
./extras/beowulf/full_training/run.sh --quick smoke    # ~1 min smoke test of every stage
./extras/beowulf/full_training/run.sh run1             # the real run (resumable: re-run to continue)
# override any config value via env, e.g.:  PPO_ITERATIONS=300 JOBS=48 ./extras/beowulf/full_training/run.sh run1
```

Stages (each logs to `.tmp/full/<run>/logs/<stage>.log`, is skipped when done, and is timed in
`stages.tsv`): environment/git info → build → map check (drops maps that fail to load) → benchmark
of the bundled models → AIJH replays + dataset → IL → exploration games of the IL model (vs. AIJH
at T=0.5, self-play at T=1.0) + dataset → AWR on AIJH + exploration data → benchmarks of IL and AWR
→ PPO from AWR (eval on train + held-out maps) → benchmarks of the final and the best PPO iteration
(best = highest runtime-mode land ratio, country / AIJH country, on the *training* maps) → `report.md`
(`analysis/summarize_run.py`) → `.tmp/full/<run>_logs.tar.gz` (everything except replays and
datasets: logs, per-game result JSONs, summaries, eval/metrics CSVs, models, checkpoint). Send that
tarball back for analysis. Only one `run.sh` may work on a run directory at a time (`flock` on
`.tmp/full/<run>/.lock`). Models end up in `.tmp/full/<run>/models/{il,awr,ppo_best,ppo_final}/`.

The default config needs roughly 50-60 core-hours (benchmarks ~30, replays ~13, PPO ~15): about
5-6 h on 32 cores. PPO's learner uses CUDA when available; the games themselves are CPU-only.

## Finding performance bottlenecks with `perf`

See [`performance-improvement.md`](performance-improvement.md) for concrete findings from
past profiling runs and a prioritized improvement plan — this chapter only covers *how*
to reproduce a profile.

`replay-data-extraction` and `beowulf-battle` are headless CLI binaries, which makes them easy to
profile with Linux `perf` — no GUI/audio overhead to filter out. Always profile `build_Release`
(`CMAKE_BUILD_TYPE=RelWithDebInfo`): it's optimized like a real run but keeps debug symbols, so
`perf` can resolve function names. The plain `build/` dir also has `RTTR_Assert` checks active,
which skews timings.

```bash
cmake --build ../../build_Release --target replay-data-extraction   # or beowulf-battle
```

### Quick hotspot list

```bash
cd ../../build_Release/bin
perf record -g -o /tmp/perf.data -- \
    ./replay-data-extraction --replay ../../extras/beowulf/.tmp/replays/Bergruft_p2_gf500000_conquer_0000.replay
perf report -i /tmp/perf.data --stdio -g none --percent-limit 1 | head -30
```

Example output (from a real `replay-data-extraction` run), sorted by self time — this is what
"extract observations from a replay is slow" actually looks like at the function level:

```
6.64%  replay-data-extraction  [.] beowulf::RoadBuilder::IsRoadPossible(Point<unsigned short> const&, Direction) const
6.33%  replay-data-extraction  [.] GameWorldBase::IsRoadAvailable(bool, Point<unsigned short>) const
5.45%  replay-data-extraction  [.] RoadPathFinder::FindPathImpl<...>(...)
4.00%  replay-data-extraction  [.] World::GetNO(Point<unsigned short>) const
3.77%  replay-data-extraction  [.] beowulf::FindPath<...>(...)
3.69%  replay-data-extraction  [.] BQCalculator::operator()<...>(...)
2.76%  replay-data-extraction  [.] beowulf::GameObserver::FillPlayerTerritory(beowulf::Observation&) const
```
(`RoadBuilder`/road-pathfinding and building-quality calculation dominate — expected, since
`GameObserver::BuildLocations` calls them for every build-location candidate.)

### Call graph / who calls the hot function

```bash
perf report -i /tmp/perf.data --stdio --percent-limit 1   # tree view with callers, as printed above
```

If the default (frame-pointer based) call graph shows a lot of unresolved `[unknown]` frames,
re-record with DWARF-based unwinding (slower to record, much more reliable with inlined/optimized
code):

```bash
perf record -g --call-graph dwarf -o /tmp/perf.data -- ./replay-data-extraction --replay <file>.replay
```

### `beowulf-battle` (interactive AI-vs-AI games instead of replay extraction)

```bash
perf record -g -o /tmp/perf_battle.data -- \
    ./beowulf-battle --map "<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd" \
    --ai beowulf --ai aijh --objective conquer --maxGF 20000
perf report -i /tmp/perf_battle.data --stdio -g none --percent-limit 1 | head -30
```

### Coarse counters (no symbols needed)

For a quick sanity check before diving into `perf record` (e.g. "did my change actually reduce
CPU time, or context-switch/page-fault overhead instead"):

```bash
perf stat -e task-clock,context-switches,page-faults,cycles,instructions -- \
    ./replay-data-extraction --replay <file>.replay
```

### Flamegraph (visual, easier to scan than the text tree)

```bash
git clone --depth 1 https://github.com/brendangregg/FlameGraph /tmp/FlameGraph
perf script -i /tmp/perf.data | /tmp/FlameGraph/stackcollapse-perf.pl | /tmp/FlameGraph/flamegraph.pl \
    > /tmp/replay-data-extraction-profile.svg
```

Notes:
- `perf` needs either root or `/proc/sys/kernel/perf_event_paranoid <= 1` (some sandboxes set it to
  `-1`, fully open; a locked-down machine may need `sudo sysctl kernel.perf_event_paranoid=1`).
- Profile a replay/map that's representative of what's slow (e.g. late-game with many buildings),
  not just `testreplay.replay` — early-game GFs are cheap and dilute the hotspot percentages.

## Known issues / next

Details and numbers: [`AGENTS.md` → Status & open items](AGENTS.md#status--open-items).

- Beowulf keeps up with AIJH until ~20k GF, then expands too slowly (few military buildings and
  storehouses) — likely because it places at most one building per decision interval.
- No attack logic yet, so it can't win by conquest.
- Next: build rate, then chapter 2 (advantage-weighted regression).
