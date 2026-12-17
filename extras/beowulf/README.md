# beowulf

See [the V30 handoff](HANDOFF_V30.md) for the current client policy,
paired AIJH results, training commands and limitations of older experiments.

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

## Experimental front policy

Run `python3 train_front.py .tmp/benchmarks/front-run --jobs 16 --long` here with a fresh
output directory and a Release build of `beowulf-battle`. The script uses only the
Python standard library. Run a saved policy with
`--beowulf-front-policy .tmp/benchmarks/front-run/policy.txt`. Omit the option for
the normal Beowulf. This experiment requires the model build order and replaces
the attack decision. It cannot run alongside `--beowulf-attack-model` or
`--beowulf-garrison`. The ordinary building and economy models keep running.

The BWFR1 text file stores four rows of nine integer weights in attack, reinforce,
catapult, wait order. Each row scores the same inputs, scaled to ±10. They are
bias, public statistics enabled, own minus opponent minted coins from the last
public statistics sample, available soldiers of rank 3 or 4, attacker count,
strength difference, stones, existing catapults and the legacy attack eligibility
flag. Hidden gold differences are zero. The strength comparison retains the
existing simulation's defender information. This experiment assumes normal
soldier ranks and land maps.

The highest scoring feasible action wins, with wait preferred on ties. The target
selector prioritizes eligible attacks, then unguarded warehouses, then the largest
strength margin. Without an eligible attack the other actions remain available.
Reinforcement temporarily lowers a connected donor's troop limit for its highest
stationed rank by setting it one below that rank's current count. After 1,000 GF
the normal maximum is restored unless the building has become the upgrade
building. The engine routes returning soldiers through warehouses. A request
does not guarantee arrival at the chosen front. The catapult action adds a
priority job near the front, with a 3,000 GF cooldown. JSON `front_policy`
counts decisions. Site and completion counts include ordinary construction too.

The training objective is +1 for a win and −1 for a loss. At timeout it uses the
difference in country scores divided by their sum. Each generation keeps the top
two policies and fills the remaining slots with Gaussian mutations. `select.json`
compares the two finalists and the initial policy on fresh starts. `test.json`
compares standard and selected Beowulf against AIJH. `target_only.json` uses the
same target selection and always attacks when eligible. Each arm uses the same
map, seed and seat combinations. The optional `--long` comparison uses fresh seeds
with a 400,000 GF limit. To try the trained example from this directory, pass
`--beowulf-front-policy front_v1.txt` to `beowulf-battle`.
See [experiment results](WIRLAND_FINDINGS.md).

### Source building risk

Pass `--beowulf-front-policy front_v2.txt` to test the experimental learned risk
model. It retains the four V1 action scores. Before issuing a land attack it
projects the strongest-first dispatch order and scores each source after each
departure. It can reduce the count or choose another feasible action. Commands
are asynchronous. Ranks and positions can change before the engine executes them.

`BWFR2` appends nine integer coefficients, a threshold and an optional hold
duration in game frames to the four rows from `BWFR1`. The coefficients and
threshold use log odds scaled by 1,000. The feature order is documented in
`FrontPolicy.h`. The hold applies to the flagged source, including its use as a
reinforcement donor. Since one command specifies a total count, the engine can
only send a prefix of its ordered list.

From this directory with a Release build and the project's Python environment,
use a new run directory for each experiment.

```sh
uv run python train_front_risk.py .tmp/benchmarks/risk-run --followup
uv run python analysis/front_risk_pairs.py .tmp/benchmarks/risk-run test long hold hold_long
```

Without `--followup` only the first model and the `test` and `long` comparisons
are generated. `policy.txt` is the initial model. `hold.txt` is the second
model, exported here as `front_v2.txt`. Pair reports use only the common time
window. `linked` counts distinct source captures within 3,000 GF of a dispatch
with complete follow-up. `exposed` counts dispatches from buildings already
under attack. `deferred` counts decisions, including repeated attempts.

### Attack timing and economic target value

Run `beowulf-battle` with `--beowulf-front-policy front_v3.txt` from this directory.
The regular game loads two models (unified construction and BuildLocation). The
optional V3 file contains three more learned components. These are the V1
four-action scores, the V2 source-risk model and a new regression for the
value of attacking a specific target now. Earlier versions are alternatives.
The separate `--beowulf-attack-model` network is not used in this experiment.

On Linux, including WSL, run the following from this directory with a Release
build. Use a new directory each time.

```sh
uv run python train_front_value.py .tmp/benchmarks/value-run --jobs 16
uv run python analysis/front_value_pairs.py .tmp/benchmarks/value-run
```

The single-threaded simulator accepts `--front-trials` with a fresh file path,
one V2 player in a 1v1 game, no Lua and no replay recording. At sampled decisions
it forks two short simulations sequentially, preserving pending commands and
both RNG states. One branch orders the proposed attack. The other skips front
decisions for 500 GF. Each then follows V2 until 4,000 GF from the decision or
game end. The parent continues unchanged and never reads the outcomes.
Loading a trained model does not require Linux or additional simulations.

Each pair of rows in `fit/*.txt` contains GF, target x and y, action (+1 or −1),
13 inputs, end GF, outcome, own minus enemy land, military strength, building
count, net strategic destruction points and points destroyed at the selected
target. The last field includes losses from territory transferred by that target
and direct razing. Only completed buildings count. The point schedule in
`FrontPolicy::importance` is a modeling choice. Nearby headquarters and harbors
are excluded from the visible economic area because they survive territory
transfer. Direct attacks on them can still earn points.

`train_front_value.py` fits two ridge regressions. The timing control uses
differences in branch outcomes, land, military strength and buildings. The
full model also learns from differences in strategic destruction and from
the direct value destroyed when attacking. Only the full model receives the
weighted building feature. Each model gets its own threshold selection on
fresh training-map starts. `test.json` and `long.json` list V2, timing control
and V3 in that order. The matched reports use the earliest end among the
three games for each map, seed and starting position.

`BWFR3` retains the V2 rows, including hold duration, and adds 13 integer weights
and a threshold. Feature order is in `FrontPolicy.h`. For each eligible target
Beowulf previews the V2 dispatch limit without changing its state. It attacks
the target with the best score above threshold or waits for 500 GF. When no
candidate survives the preview, V2 still handles reinforcement, construction
and waiting. The original visibility limits on defender strength still apply.
The learned score estimates outcomes under a short V2 continuation, while
the deployed V3 re-evaluates subsequent decisions itself.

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

In legacy split mode, the learned supply decision (`ModelSupply`, `supply_model.bin`), decides every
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

### Legacy split construction

With `--beowulf-split-construction`, BuildOrder checks every 50 GF and may authorize zero to five
different building types. Every fifth check, Supply runs first and may
authorize one additional building. Both use the current game state and the
same building eligibility and site-budget checks. Both issue permits through
`ModelBuildOrder::grant` and enqueue jobs through `Beowulf::queueJobsFor`.
An unused permit expires after 500 GF. Ordering construction spends one
permit of the chosen type. The placement step chooses the location separately.

Supply can request a mill while BuildOrder requests a sawmill on the same
frame. Their choices can also overlap. Supply does not pass its logits to
BuildOrder, and normal BuildOrder does not exclude a type merely because
Supply just granted it. Supply's retry timers record its own and guard
grants. Both models see the shared construction history after a building
site is added.

### Unified construction

The game and `beowulf-battle` now default to `construction_model.bin`.
The policy selects one building type or waits every 50 GF. A type with
an unspent permit is masked. Food, beer, mines, smelting, weapons and
coins compete with other buildings in the same decision. No separate
Supply model is loaded. The location model and AIJH job execution are
unchanged. The bundled weights come from the production milestone run,
iteration 8 (see `WIRLAND_FINDINGS.md`).

Use `--beowulf-split-construction` for the previous pair of models.
For compatibility, explicit legacy guards, a Supply override or a custom
build-order file select the old mode unless unified decoding is requested.
Use `--beowulf-unified-construction` with custom unified weights. Historical
front experiments used split construction. To reproduce them, add
`--beowulf-split-construction` to the battle command.

Pass `--unified-construction` to `train_ppo.py` to train one policy over waiting and all legal
building types, including supply-chain buildings. Each decision can grant one build token. The
policy uses the same masked categorical distribution in training and in battle. AIJH executes
the jobs, and the placement model scores locations with its runtime settings.

Use `analysis/benchmark.py --beowulf-unified-construction --beowulf-buildorder-model PATH.bin`
to evaluate an exported checkpoint. Both rule guards and the separate Supply policy are inactive in
this mode. Use the same placement model and BuildOrder decision interval as in training.

### Sustained supply rewards

Rebuild `s25py` before using `--sustained-supply-reward 1` with
`--unified-construction`. The scale defaults to zero. The first-production
bonuses from `--supply-milestone-reward 1` remain independently selectable.
The new reward uses the following caps per game at scale 1.

| Signal | Maximum | Measurement |
| --- | ---: | --- |
| Mine supply | 0.30 | Up to six deliveries of fish, meat or bread to coal and iron mines, limited by their combined output |
| Production | 0.45 | Up to eight coal, four iron ore and four iron per window, equally weighted |
| Recruitment | 0.40 | Up to three actual recruits per window |
| Promotions | 0.30 | Up to five successful rank increases per window, including combat |
| Early chains | 0.60 | First recruitment with coal, ore, iron, two weapon items and beer produced (0.40), first promotion with gold ore and coins produced (0.20) |
| Military balance | ±1.00 | From 50,000 GF, signed strength difference divided by summed strength plus 20 |

Each completed 10,000 GF window pays its fraction of the configured horizon.
Counters are sampled at the first recorded decision at or after each boundary
or at game end. Early chains pay once each, decaying linearly to zero at
100,000 GF. Their conditions establish that production and personnel events
both occurred. They cannot trace which inventory items a recruit used.
The six components appear in the training log. Opponent data is used only
for reward calculation. Exported policy inputs are unchanged.

Run `.venv/bin/python -m unittest common.test_sustained_supply` from `extras/beowulf`.
Use `analysis/compare_construction.py OUTPUT --seed-start 85200` for the bundled
baseline, then repeat with `--initial construction_large.bin` and finally with
`--training .tmp/ppo/sustained-5000`. Use a fresh output directory for each study.
The script chooses among trained checkpoints using validation wins plus timeouts
with a territory lead. It reports decisive outcomes and territory separately.

### Production bottlenecks and victory

With `--unified-construction --conversion-reward`, the training signal
replaces the two supply bonuses. The first and sixth iron units receive
linearly decreasing bonuses until 35,000 and 50,000 GF. Every 10,000 GF
the last 20,000 GF of production count toward three capped targets.
Ten iron units can earn full smelting credit. Six weapon items also require
smelting, and three recruits require both preceding stages. Each stage
uses the minimum normalized rate through that stage. These are aggregate
proxies for throughput. They do not trace individual goods. From 40,000 GF
on, a window without smelting incurs a penalty.

After the first iron, two weapon items and a recruitment event, changes in
territory share count in both directions. The configured terminal coefficient
multiplies a win (+1), loss (−1) or timeout (0, no value bootstrap). Use
`--shaping-scale 0` to turn off the legacy potential. With this mode,
`analysis/compare_construction.py` selects among post-warmup validation rounds
by wins, then fewer losses, then territory score and finally earlier iteration.
Combat and building placement stay fixed during training.

Optionally pass `--opening-examples --bc-coef 0.0004` with feature version 7.
Between 6,000 and 20,000 GF a sampled building decision can supply an
additional imitation target for an allowed, missing smelter, coal mine or iron
mine. Existing buildings and sites exclude that type. Each type contributes
at most once per episode. The imitation loss is conditional on building.
The PPO samples keep their real actions. Runtime needs no teacher or extra
model.

Run `.venv/bin/python -m unittest common.test_conversion common.test_sustained_supply`.
For a paired 50,000 GF diagnostic, run the command below from `extras/beowulf`
using fresh directories. Omit `--models` to summarize existing traces.
Only pairs reaching the cutoff in both games enter the report. Missing-input
counts are event counts, not durations. First output times are capped at the cutoff.

```sh
.venv/bin/python analysis/iron_flow.py .tmp/iron-before .tmp/iron-after --models construction_sustained.bin construction_conversion.bin
```

## Workflow

The historical BuildOrder export commands below install the legacy
`buildorder_model.bin` for split experiments. The default joint policy
uses `construction_model.bin` and requires unified training with a wait
action.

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

### Long-term attack value (BWFR4)

`--beowulf-front-policy front_v4.txt` replaces the BWFR3 target regression.
The number of active combat components stays at three. The four-action
policy handles fallback choices, the source model limits departures and the
target regression ranks feasible attacks against waiting. All three are in
one file. No extra inference model or simulation runs in the game.

From `extras/beowulf` on Linux with the Release battle binary, use a fresh
directory and run

```sh
uv run python train_front_long.py .tmp/benchmarks/long-run --jobs 18
uv run python analysis/front_value_pairs.py .tmp/benchmarks/long-run
```

The extra `--long-front-trials` flag extends `--front-trials` to 20,000 GF.
The proposed attack and the 500 GF pause start at the same decision.
Both branches then resume V2. Each row extends the short format by inserting
40 visible counts in BuildingType order after the 13 inputs. It also appends
four measurements for Beowulf and then four for the opponent, followed by
40 signed counts of completed buildings removed by capture or razing
(enemy minus own). The measurements are goods produced in completed
statistics intervals, cumulative combat victories, military buildings
captured and completed buildings destroyed on that player's side.
Differencing paired rows cancels pre-decision history. Captures require
an ownership change. The counterattack measure includes later enemy
captures anywhere on the map.

On full-length pairs, ridge regression estimates the change in relative
goods production associated with each type of building removed, controlling
for net captures. This sets a weak prior for the matching visible count.
The final fit uses only information available at decision time. Its labels
combine the paired differences in land, military strength, buildings,
production, combat victories, captures and destruction on both sides.
If either branch ends early, only the terminal outcome difference counts.
See `train_front_long.py` for scales and regularization. These are modeling
choices. Effects of individual buildings cannot be isolated reliably when
multiple buildings fall together. `buildings.json` records the support,
production estimate and final coefficient per type. Neither the old manual
importance input nor the old destruction bonus contributes to the score.
V3 importance is still used for sampling candidate situations and for
comparable reporting.

The test reports list V2, V3 and V4 in order. The matched reports count
all destroyed buildings with `_all` and retain V3's important subset for
comparison. They exclude sites, voluntary demolition and buildings that
merely change hands.

### Joint five-action policy (BWFR5)

Run `beowulf-battle` with `--beowulf-front-policy front_v5.txt`. V5 uses
one matrix of five rows and 66 integer weights per row. It replaces all
three earlier combat components. The regular economy models are unchanged.
The matrix rows score full attack, reduced attack, reinforcement, catapult
and wait. The highest available score wins. Wait wins ties for first place.
The engine selects one target using V2's priority, favoring a feasible
attack, an empty warehouse and then the largest strength advantage.
V5 learns the choice of action for that target. It inherits the simulator's
defender-strength information.

The first 53 inputs follow the V4 layout with legacy risk and manual
importance disabled. Nine V1 context inputs and four more inputs follow.
These give the reduced troop count, the highest exposure of a source
left with one soldier (one plus nearby threats), the proximity of the
closest other threat and whether a warehouse has reserves. The main bias
is input zero. The duplicate constant from V1 gets zero weight.

Full sends all available attackers. Reduced sends the smallest strongest-first
prefix with at least half the available attackers and more hit points than
the defenders. It must leave additional troops behind. Reinforcement uses
the existing temporary rank limit to release a surplus soldier from another
building for redistribution through the warehouse network. Arrival at the
front is not guaranteed. Catapult requires an eligible site and schedules a
build job. Wait pauses front decisions for 500 GF.

From `extras/beowulf` with a Release build under Linux or WSL, run

```sh
uv run python train_front_joint.py .tmp/benchmarks/joint-run --jobs 18
uv run python analysis/front_value_pairs.py .tmp/benchmarks/joint-run
```

With BWFR5, `--front-trials` requires `--long-front-trials`. Each sample
contains one continuation per feasible action, including wait. Sampling
requires at least two choices and 9,000 GF since the last sample. The initial
policy prioritizes full attack, reduced attack, catapult, reinforcement and
wait in that order. Each branch forces its first decision and resumes that
same policy for up to 20,000 GF. The parent stays on the initial policy.

Trial rows contain frame, target coordinates, one-based action index, action
mask (low bit for full attack), 66 inputs and the same 55 outcome columns as
V4. The trainer checks for missing alternatives and inconsistent states. It
jointly fits differences between every pair of action scores to differences
in the V4 outcome measure. All pairs from one state together have unit
weight. Three regularization strengths compete on separate calibration
starts. The final test reports list V3, V4 and V5. The `attack` counter
includes `reduced`. For V5, `declined` counts explicit pauses, whereas
`wait` also counts subsequent ticks during a pause.

### Conditional finish policy (BWFR9)

Use `construction_guided.bin` with unified construction and the optional
`--beowulf-front-policy front_v9.txt`. V9 retains the V8 matrix. Three
parameters before the matrix control additional scoring for eligible orders,
redistribution under the existing garrison policy, and pausing new military
building permits when there is contact but no warehouse reserve. The first
observation at 40,000 GF establishes the land baseline. Every 10,000 GF
thereafter the conditional policy is active for the next interval if all
these conditions hold.

- A one-on-one game with public statistics.
- More territory and a lead in total merchandise or military strength.
- The opponent still has land and its area has not shrunk since the last check.

The last two signals use current public game statistics. The offline report
separately measures cumulative production of iron, coins, beer and weapon
items. An inventory lead can coexist with a production stoppage.

Run the stages from `extras/beowulf` under Linux or WSL with the Release
battle binary, using a fresh experiment directory. The training stage
evaluates all eight parameter combinations on matched games. Starts
without a single eligible window use their unchanged reference result.
Ranking prioritizes actual wins, then fewer defeats, then the sum of game
scores with normalized territory difference for timeouts. Exact ties
prefer the earlier profile, starting with V8 behavior.

```sh
.venv/bin/python train_front_finish.py .tmp/benchmarks/new-v9 --stage train
.venv/bin/python train_front_finish.py .tmp/benchmarks/new-v9 --stage baseline
.venv/bin/python train_front_finish.py .tmp/benchmarks/new-v9 --stage test
.venv/bin/python train_front_finish.py .tmp/benchmarks/new-v9 --stage report
.venv/bin/python analysis/finish_pairs.py .tmp/benchmarks/new-v9
.venv/bin/python -m unittest test_front_finish
```

### Construction costs at the front (BWFR8)

Use `train_front_cost.py` from `extras/beowulf` under Linux or WSL with the
Release battle binary. Run the five stages with a fresh output directory.

```sh
.venv/bin/python train_front_cost.py .tmp/benchmarks/new-v8 --stage collect
.venv/bin/python train_front_cost.py .tmp/benchmarks/new-v8 --stage fit
.venv/bin/python train_front_cost.py .tmp/benchmarks/new-v8 --stage baseline
.venv/bin/python train_front_cost.py .tmp/benchmarks/new-v8 --stage test
.venv/bin/python train_front_cost.py .tmp/benchmarks/new-v8 --stage report
```

For an optional control run, use `--stage control` after collection and
baseline. This copies the V7 scores and assigns the wait score to the
additional construction order. Ties never select that order. Ordinary
building decisions remain enabled.

BWFR8 keeps the 76 V7 inputs and adds boards and stones in storage,
recent production of each, open and queued sites, existing catapults,
the positive difference between site count and the smaller available
material stock, and elapsed game time in units of 10,000 GF. Inputs
are capped. Only the build row can change. Ridge regression adjusts its
intercept, relative military strength coefficient and eight new coefficients.

BWFR8 trials sample only decisions where a site is feasible. Each branch
forces one choice, then resumes ordinary play with the same construction
and front policies for up to 40,000 GF. The 152-column rows end with
eight additional measurements for Beowulf, starting with catapult sites,
catapults completed, other usual buildings completed, recruits, final
global boards and stones, and production of boards and stones.
Final stocks include goods outside warehouses. They reflect all uses
and losses over the window. Only the reserve up to 30 of each material
earns credit. Other usual buildings and recruits contribute to the score.
Site and catapult counts have no direct bonus. For terminal games only the
outcome counts. Each decision carries equal weight regardless of target count.

Run `.venv/bin/python -m unittest test_front_cost` for the reward checks.
Use `--beowulf-unified-construction --beowulf-buildorder-model construction_guided.bin`
with `--beowulf-front-policy front_v8.txt` to try the exported policy.

### Front decisions with economic context (BWFR7)

Run `.venv/bin/python train_front_economy.py .tmp/benchmarks/new-v7` in
`extras/beowulf` under Linux or WSL with the Release battle binary.
Use a fresh directory. Individual stages are `collect`, `baseline`, `fit`,
`test` and `report`. The two benchmark policies share `construction_guided.bin`
and identical AIJH opponents, seeds, seats and time limits. No benchmark
game enters the fit. Use the resulting file with `--beowulf-front-policy`
together with `--beowulf-unified-construction --beowulf-buildorder-model construction_guided.bin`.

BWFR7 appends ten integers to the 66 BWFR6 inputs. The first four count
iron, beer, weapon items and coins produced in the last ten statistic
steps (five game minutes). The fifth counts soldiers in storehouses.
These inputs are capped at 30. Next come relative merchandise, military and
territory statistics, each computed as 20 times the difference divided by
the sum plus one, truncated toward zero. Hidden opponent statistics give
zero. Finally, the policy sees min(beer, weapon items / 2) and that value
times relative military strength divided by ten. This approximates the
supply of recruitment goods. It does not measure actual recruits.

Only the ten new weights per action are fitted. BWFR6 scores remain as
a fixed offset in every paired comparison. Each state has unit total
weight. Ridge regression uses a penalty of 60 after feature scaling.
Terminal results count 24 points per unit of outcome difference. The
BWFR5 progress terms are capped at ±12 and only used for equally long,
complete continuations. Trial files contain 136 columns. Older formats
keep their original input and trial widths.

### Iterative multi-target front policy (BWFR6)

Use `--beowulf-front-policy front_v6.txt` with `beowulf-battle`. The weight
matrix has the same layout as BWFR5. The header enables a comparison of up
to three feasible attack targets in the existing priority order. For each
target, both dispatch sizes use that target's inputs. The score for waiting
there is subtracted before comparing targets. This prevents a target-specific
offset in all five scores from changing the winner. Waiting has value zero.
Reinforcement and catapult construction are considered once at the primary
front. Ties keep the earlier choice. The only learned combat component at
runtime is this matrix. Loading BWFR5 retains single-target behavior.

From `extras/beowulf` under Linux or WSL with the Release binary, run

```sh
uv run python train_front_multi.py .tmp/benchmarks/multi-run --jobs 18
uv run python analysis/front_value_pairs.py .tmp/benchmarks/multi-run
```

Each 20,000 GF continuation forces one initial decision and then uses the
same current policy as its parent. The initial weights come from V5 with
multi-target evaluation enabled. Each of two rounds collects fresh games,
then fits a regularized correction to that round's weights. The second round
uses the first update for both the main games and the continuations.
`round-2.txt` is the final model. No test game is used for model selection.

Trial files use the BWFR5 row layout. Rows for the same frame now contain
one block per target, with a separate action mask and feature vector per
block. The first block contains wait and all available defensive actions.
Other blocks contain only attacks. Fits include comparisons of the same
action on different targets. All pairs from one frame have unit total weight.
The test arms are V5, V5 weights with multi-target evaluation, and trained
V6. `multi_target` counts decisions with at least two viable targets and
`switched` counts orders sent to a different target than the first choice
in the fixed priority order.

### Additional V6 training on decisions with multiple targets

Run the following from `extras/beowulf` under Linux or WSL with the Release
battle binary. The original `front_v6.txt` remains the starting checkpoint.
Use `--beowulf-front-policy front_v6_focused.txt` for the resulting weights.

```sh
uv run python train_front_multi.py .tmp/benchmarks/focused-run --focused --jobs 20
uv run python analysis/front_value_pairs.py .tmp/benchmarks/focused-run
```

In `--focused` mode, the trainer adds `--multi-target-trials` to the long
BWFR6 trials. The simulator still plays the entire game. Single-target
decisions leave the sampling interval open. Once at least two viable targets
exist, it records every feasible alternative in the usual V6 comparison,
including waiting and the available defensive actions. Each update checks
that every recorded decision includes a second target. The two rounds use
36 fresh training starts each. The model format, 20,000 GF horizon, learning
objective, regularization and runtime behavior are unchanged. Test reports
list V5, original V6 and the twice-updated V6 in order.

## V10 production pacing

Run from `extras/beowulf` with the Release battle binary built. Use two fresh
directories. Each training stage writes its own `front_v10.txt`.

```sh
python train_reserves.py .tmp/v10-grid --stage train
python train_reserves.py .tmp/v10-grid --stage baseline --seed 113200
python train_reserves.py .tmp/v10-grid --stage test --seed 113200
python analysis/reserve_pairs.py .tmp/v10-grid
python train_reserves.py .tmp/v10-final --stage refine
python train_reserves.py .tmp/v10-final --stage baseline
python train_reserves.py .tmp/v10-final --stage test
python analysis/reserve_pairs.py .tmp/v10-final
```

The first search evaluates 12 profiles on 18 paired starts each. Selection
rewards game outcome, iron volume and regular production of iron, weapons
and coins in five 50,000 GF windows from 100k to 350k. Early wins get credit
for all remaining windows. After inspecting the first evaluation, we fixed
five follow-up profiles around the first winner. The refinement reuses the
18 training starts and adds up to 0.5 points for 12 iron after 150k on
Suempfe or a victory there. Final evaluation uses fresh seeds 114200–114217
on both seats of Eigen2, Suempfe and WIRLAND against AIJH. Production means
use only starts reaching 400k with both policies. Outcomes include all games.
For mine diagnostics, pass a directory of 400k Suempfe result files made
with `--trace-supply-producers` to `analysis/reserve_pairs.py DIR --diagnose`.
Use filenames `Suempfe.swd-SEED-SEAT.json`.

BWFR10 keeps the V9 front weights and finish settings. The extra line
contains initial budget periods, coin cap, surplus switch and concurrent
mine limit. Zero disables each option. Every 500 GF from 40k, Beowulf
compares the last ten merchandise samples with an allowance derived from
coal and iron ore on owned land. The period count drops every 10k GF.
Deposits on owned land can include inaccessible tiles. The allowance is
a soft limit because work and orders may already be in progress. When
enabled, the mine limit rotates among staffed mines every 6k GF. Surplus
control pauses and restarts breweries and sawmills at separate thresholds.
Only buildings paused by this controller are resumed. No map identifier
or game time limit enters the controller.

To play this candidate add `--beowulf-unified-construction
--beowulf-buildorder-model construction_guided.bin --beowulf-front-policy front_v10.txt`.

## V11 joint coal and ore reserve

From `extras/beowulf` with the Release battle binary, use a fresh output directory.

```sh
python train_joint_reserves.py .tmp/v11 --stage train
python train_joint_reserves.py .tmp/v11 --stage refine
python train_joint_reserves.py .tmp/v11 --stage baseline
python train_joint_reserves.py .tmp/v11 --stage test
python analysis/reserve_pairs.py .tmp/v11 --joint
```

BWFR11 preserves the V9 front weights and finish parameters. Its production
line stores the earliest intervention frame, the threshold in matched input
pairs, the number of merchandise samples, a switch for limiting coin
production and the initial V10 extraction budget in periods. The controller checks every 500 frames. It adds current inventory
to deposits on owned land for each resource, then takes the smaller total.
Owned deposits can include inaccessible tiles. The estimate assumes one coal
and one ore per iron and ignores other claims on coal.

When both resources are finite and the estimated pairs are between one and
the threshold, smelters pause after producing one iron per 16 remaining
pairs, rounded up, in the rolling sample window. The optional mint limit
uses the same allowance for coins if coal is at most twice the pair count.
A visible military deficit in a two-player game adds one unit to each
allowance. This is a soft limit as orders are asynchronous. A nonzero extraction budget
also enables the V10 mine pacing and rotation rules while paired inputs
are scarce. Only buildings paused by this controller are resumed.

The first search scores eight profiles on the same 18 starts against AIJH as
the two training references. Wins score 3 and losses score -3. For timeouts,
40% rewards matching V9 iron through 100k GF, 20% matching its total through
350k GF and 40% matching V10 in each of the last three 50k GF windows.
Ratios are capped at one with minimum targets of 10, 20 and 2 respectively.
Refinement adds six profiles with mine pacing. It prioritizes profiles with
late iron in at least half as many Suempfe starts as V10. This counts any
iron in a complete 50k window after 200k GF, including games ending early.
`joint reward` selects the winner. The older V10 fitness printed by the
shared battle runner is diagnostic only. Training uses seeds 115100–115105.
Final games use seeds 116200–116217 on both seats of Eigen2, Suempfe
and WIRLAND. The report compares early production where all three reached 100k GF
and long-run production where all three reached 400k GF. Game outcomes use the entire sample.

Use `--beowulf-unified-construction --beowulf-buildorder-model construction_guided.bin
--beowulf-front-policy front_v11.txt` to try the exported policy.

## V12 resource expansion and replacement mines

From `extras/beowulf` with the Release battle binary, use a fresh directory.

```sh
python train_expansion.py .tmp/v12 --stage train
python train_expansion.py .tmp/v12 --stage baseline
python train_expansion.py .tmp/v12 --stage test
python train_expansion.py .tmp/v12 --stage ablate
python analysis/reserve_pairs.py .tmp/v12 --expansion
python -m analysis.expansion_mines .tmp/v12
```

BWFR12 retains V11's joint budget, finish settings and front weights.
An extra line stores a distance cost, a replacement threshold and a minimum
deposit size. Every 2,000 GF from 20k GF, Beowulf counts the union of
coal and ore deposits within the actual two-step mining radius of existing
mines of the respective type. Only owned or visible deposits count.
A low reserve can authorize a site that adds uncovered deposits. A first
mine is possible when none exists. The site must pass the AI reachability,
building quality and site constraints. Existing projects of the same type
block new orders and retries wait 6,000 GF. Completion and production
remain separate events.

For expansion, Beowulf considers alternative military sites within five
steps of the usual choice. Only visible neutral coal and ore inside the
prospective territory contribute. A shortfall doubles the weight of the
resource. The score discounts distance from the original site. The radius
is an estimate. Visibility, rival expansion and road access can limit gains.

Each profile plays 18 starts against AIJH with seeds 117100–117105.
The three controls disable both changes, expansion only or mine orders only.
Selection compares six combined profiles. Wins and losses score +3 and -3.
At 350k GF, timeouts earn up to 0.3 for early iron, 0.3 for total iron
and 0.4 for consecutive 50k windows with coal, ore and iron production.
Test starts use seeds 118200–118217 on both seats of three maps.
The ablation repeats Suempfe with each selected component enabled separately.

The report counts sites accepted at planned coordinates. The optional
Suempfe replay check matches time series and outcomes, then counts output
from completion until the next order of that type on the tile. An active
peer produced both before and after completion within 10k GF each way.
To try the candidate, use `--beowulf-unified-construction
--beowulf-buildorder-model construction_guided.bin --beowulf-front-policy front_v12.txt`.

## V13 endgame under resource scarcity

Run from `extras/beowulf` with the Release battle binary and a fresh folder.

```sh
python train_endgame.py .tmp/v13 --stage train
python train_endgame.py .tmp/v13 --stage baseline
python train_endgame.py .tmp/v13 --stage test
python -m analysis.endgame_pairs .tmp/v13
python train_endgame.py .tmp/v13 --stage ablate
python -m analysis.endgame_pairs .tmp/v13 --ablate
```

BWFR13 keeps V12's construction checkpoint, joint decision weights,
finish settings, smelting budget and expansion parameters. Its new line
stores a reserve threshold, minimum rank for defended targets, minimum
available stones, maximum number of changed territory tiles and whether
unchanged neutral neighbors may border the released land.

Every 2,000 GF from 40k, the controller adds deposits covered by existing
mines, actual warehouse stocks and inputs already in smelters. It takes
the lower of coal and ore, adds stored iron and compares the result with
the threshold. A five-unit margin prevents frequent switching. The
calculation omits newly queued mines and goods in transit. Both resources
must be finite. No map identifier, game duration limit or hidden opponent
inventory enters the decision.

In scarcity, the strongest-first dispatch preview stops below the minimum
rank for defended targets. The selected group must exceed the estimated
defending strength and still pass the existing exposure checks. A command
sends a count and ranks can change before execution. The joint front
decision considers a catapult only with sufficient real warehouse stones
and a site covering a visible occupied enemy military building. It favors
sites covering several nearby targets. The game controls firing. The
`aimed` counter counts these orders, including any subsequently rejected.
The general construction policy and existing catapults continue to operate.

An additional demolition check considers occupied, connected Far buildings
without recent orders in progress, stationed equipment, incoming attacks
or missions. The game forecasts the exact ownership changes at decision
time. The controller excludes roads, flags, structures and mineral or fish
deposits in the affected owned area and its owned neighbors. It also
excludes the selected upgrade building. Only one order is issued at a
time with at least 15k GF between orders. The game moves displaced troops
into wandering behavior. Their return to a warehouse is not guaranteed.

Twelve profiles and V12 each play 24 starts against AIJH for 350k GF
(seeds 119100–119103 on three maps, both seats). The first eight combine
two thresholds and two ranks with two paired stone/land settings. Four
more allow neutral neighboring tiles at the higher threshold. Candidate
selection maximizes mean reward, breaking ties by profile order.
Victories and defeats score +3 and -3. A timeout scores zero when the
baseline finished early. For paired timeouts compare changes relative
to V12, clipping each to one unit of the following scale in either direction.

| Comparison | Scale | Weight |
| --- | ---: | ---: |
| Opponent's Vanquished statistic | 10 | -0.40 |
| Remaining soldiers | 10 | 0.25 |
| Remaining ranks 3 and 4 | 5 | 0.15 |
| Land | 300 | 0.20 |

Vanquished counts victories in direct fights. It omits deaths from other
causes. Final tests use 108 paired starts at 400k GF with seeds
120200–120217. Outcome counts use all games. Personnel comparisons use
only starts where both games reached 400k GF. The Suempfe ablations
disable the rank restriction, targeted placement or additional demolition
one at a time, keeping the remaining parameters fixed. Their means use
starts reaching 400k with all five versions. For a live trial use
`--beowulf-unified-construction --beowulf-buildorder-model construction_guided.bin
--beowulf-front-policy front_v13.txt`.
