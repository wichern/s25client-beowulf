# beowulf — detailed notes (for agents / deep dives)

See [the V30 handoff](HANDOFF_V30.md) for the current client policy,
paired AIJH results, training commands and limitations of older experiments.

Short human-facing overview: see `README.md`. This file holds the details: learning problems,
dataset layout, all options, model formats, debugging, and open items.

For the unified construction and WIRLAND experiments, start with
[WIRLAND_FINDINGS.md](WIRLAND_FINDINGS.md). It records checkpoint IDs,
paired results, local trace locations, and the next learning question.

Two Beowulf decisions are learned:

- **BuildLocation** — which build location a player picks among the candidate locations that
  the game offers for a given building type.
- **BuildOrder** — which building *type* a player chooses to build next, given the current
  global/economy state (a plain classification, not a ranking over candidates).

The datasets are produced by the `replay-data-extraction` tool (see
`extras/beowulf/replay-data-extraction`), which extracts both kinds of samples from the same
replayed `SetBuildingsite` commands. A small MLP is trained per decision and exported in a format
the C++ inference in `libs/s25main/ai/beowulf` loads (`BuildLocationModel` / `BuildOrderModel`).

## Conventions

- **Run every script from `extras/beowulf/`** (e.g. `./train_buildorder.py ...`).
  Relative defaults (`.tmp/replays/`, `.tmp/out/`, `.tmp/build_*_dataset/`) assume this cwd.
- Scripts in subfolders import shared code via `from common.<module> import ...`; each script
  prepends its parent dir (`extras/beowulf`) to `sys.path`, so both `./x/y.py` and
  `uv run --script` work without installing a package.
- The workflow has three chapters, imitation learning → advantage-weighted regression →
  reinforcement learning (see `README.md` → Workflow and the chapter sections below); `data/`,
  `common/`, `analysis/`, `common_cpp/`, `battle/` and `replay-data-extraction/` are shared
  infrastructure used by all of them.
- Current scope is deliberately small: **one map (Bergruft, 1v1), objective `conquer`**
  (the `generate_replays.py` defaults). Widen only once the pipeline is reliable.
- `feature_names.py` hand-mirrors `GameObserver.cpp`'s feature order. Changing the observer
  also requires updating it (and retraining; the bundled `.bin` models become incompatible).

## Training pipeline

```mermaid
flowchart LR
    A["data/generate_replays.py\n(beowulf-battle self-play)"] -->|"*.replay"| B["data/generate_dataset.py\n(replay-data-extraction)"]
    B -->|"*.npz / *.json\nbuild_location_dataset/"| C["train_buildlocation.py"]
    B -->|"*.npz / *.json\nbuild_order_dataset/"| C2["train_buildorder.py"]
    C -->|"per-epoch metrics\n+ live loss/accuracy plot"| D[".tmp/out/buildlocation_model.{npz,json,bin}\n(best val top1 so far)"]
    C2 -->|"per-epoch metrics\n+ live loss/accuracy plot"| D2[".tmp/out/buildorder_model.{npz,json,bin}\n(best val top1 so far)"]
    D -->|"cp buildlocation_model.bin"| E["libs/s25main/ai/beowulf/buildlocation_model.bin"]
    D2 -->|"cp buildorder_model.bin"| E2["libs/s25main/ai/beowulf/buildorder_model.bin"]
    E -->|"loaded by Beowulf::RunGF"| F["beowulf-battle / game\n(--ai beowulf, e.g. vs --ai aijh)"]
    E2 -->|"loaded by Beowulf::RunGF"| F
```

## How it works

### The learning problems

**BuildLocation** is a **ranking over a variable-length candidate set**, not a fixed
classification. For one decision the game provides:

- a **global** feature vector `G` (game phase, map size, inventory, ...),
- a list of **candidate** locations, each with `F` features (distances to HQ / consumers /
  warehouses, available resources, territory/enemy stats, ...),
- the index of the candidate that was actually built (the label).

**BuildOrder** is a plain **multi-class classification**: given the same kind of global state
`G` (game phase, inventory, existing building counts and open building sites per type, territory
stats — available raw resources, available build locations per `BuildingQuality`, distance to the
nearest enemy —, military state and economy state, see below), which building *type* did the
player choose to build next? There is no candidate set here — the label is simply the
`BuildingType` that was built.

All features are already normalized on the C++ side, so no extra preprocessing is needed here —
training uses exactly the values the game produces at runtime. Ratios/distances use
`GameObserver::Normalize` (linear, clamped); counts (inventory goods/jobs, buildings/sites per
type, soldiers, ...) use `NormalizeLog(v, cap) = min(1, log1p(v) / log1p(cap))` with fixed caps
(`GameObserver.h`: `MaxInventoryGoods` 5000, `MaxInventoryJobs` 2000, `MaxBuildingsPerType` 30,
`MaxBuildingSitesPerType` 10, `MaxBuildingSitesTotal` 40, `MaxSoldiersPerRank` 200,
`MaxMilitaryBuildings` 60, ...). Log scaling keeps the small counts that matter for decisions
(0 vs. 1 vs. 3 sawmills) distinguishable while still mapping large late-game stocks into [0, 1];
`BeowulfGameObserver/FeaturesAreNormalized` checks that every feature is in [0, 1].

BuildOrder global layout (196 = generic + inventory + buildings/sites + territory + military +
economy, names in `common/feature_names.py`):

- **military** (`FillPlayerMilitary`, 16): soldiers per rank in warehouses (5) and in military
  buildings (5), military buildings per `FrontierDistance` (Far/Mid/Harbor/Near, 4), visible enemy
  military buildings within 20 of own military buildings/warehouses, land share vs. the strongest
  enemy.
- **economy** (`FillPlayerEconomy`, 4): unoccupied production buildings, those of them whose worker
  *and* tool are missing from the warehouses, unoccupied military buildings, mean productivity.

The BuildLocation global block (84) contains no military/economy features; its candidate
features (14) are unchanged.

**Candidate search** (shared by Beowulf *and* replay-data-extraction, so the label never influences the
search space): `BuildLocations::CalculateForPlayer` searches around several **search centers**
(`GetSearchCenters`: the flags of all storehouses — HQ, warehouses, harbors — within
`WarehouseSearchRadius` 40, then all military buildings that have non-owned land within their
military radius + 1, i.e. sit at the territory border, within `BorderMilitarySearchRadius` 20).
The per-center results are merged round-robin (dedup across centers), so every center contributes
equally, until `GameObserver::MaxBuildLocationCandidates` (1024) is reached; only the selected
points get the expensive road-connectivity check. Before this, replay-data-extraction searched around the
storehouse nearest to the *chosen* point while Beowulf always searched around the HQ, so
border military sites vanished from Beowulf's candidates and its land stagnated. The same rework
fixed a BQ bug: mines were accepted on every hut+ spot (`bq < minBq` with enum order
`Nothing, Flag, Mine, Hut, ...`), now `canUseBq`.

### Models

**BuildLocation** uses a permutation-invariant **candidate scorer** (`model.py`,
`CandidateScorer`): a shared MLP scores each candidate from `[global ‖ candidate]`. Padded
candidates are masked to `-inf`, then a softmax over the valid candidates turns scores into a
distribution. Training minimizes cross-entropy against the chosen candidate.

```
score_c = MLP( global ‖ candidate_c )      for c in valid candidates
loss    = CrossEntropy( softmax(scores), chosen )
```

An optional building-type embedding can be enabled (`--building-embed`), but is off by default
because the candidate features already depend on the building type.

**BuildOrder** uses a plain MLP classifier (`model.py`, `BuildOrderClassifier`): `state -> logits`
over all building types, trained the same way (cross-entropy against the chosen building type),
just without any candidate ranking/masking machinery.

```
logits = MLP( global )
loss   = CrossEntropy( softmax(logits), chosen_building )
```

### Files
| Path | Purpose |
| --- | --- |
| `data/generate_replays.py` | Wraps `beowulf-battle` to record self-play replays in parallel. Map/players/GF limit/objective are repeatable axes (Cartesian product) and encoded in the filename, e.g. `Bergruft_p2_gf500000_conquer_0000.replay`. |
| `data/generate_dataset.py` | Wraps `replay-data-extraction` to turn all replays in a directory into BuildLocation + BuildOrder datasets, in parallel. |
| `common/progress_ui.py` | Shared htop-style live progress display used by both `data/` scripts. |
| `common/dataset.py` | Loads `*.npz`/`*.json` datasets, keeps candidates ragged, builds padding masks, validates the feature schema. `BuildLocationDataset`, `BuildOrderDataset`. |
| `common/model.py` | `CandidateScorer` (masked, permutation-invariant scorer, BuildLocation) and `BuildOrderClassifier` (plain MLP, BuildOrder). |
| `common/export.py` | Writes `<prefix>.npz/.json/.bin`; `numpy_forward*` are the pure-numpy reference forwards mirrored by the C++ inference. |
| `common/feature_names.py` | Human-readable names for the fixed-order feature vectors (hand-mirrored from `GameObserver.cpp`). |
| `train_buildlocation.py` | Imitation-learning (chapter 1) loop for BuildLocation: replay-level train/val split, top-1/top-3, exports best model. |
| `train_buildorder.py` | Same for the BuildOrder classifier. |
| `analysis/sensitivity_analysis.py` | Explains one decision via exact gradient × input (plus contrastive candidate comparison for BuildLocation). |
| `analysis/benchmark.py` | Plays N 1v1 games (default Beowulf vs. AIJH, seats alternate) via `beowulf-battle --result-json`, reports wins/losses/timeout leads, score with 95% Wilson CI, mean end stats, metrics at fixed GFs (`--checkpoints`, from the `--stats-interval` series) and end buildings per type; writes `<out-dir>/summary.json`. `--summarize-only` re-aggregates, `--keep-replays` also records replays. Ablations/model A-B: `--beowulf-buildlocation model\|rule`, `--beowulf-economy on\|off`, `--beowulf-temperature`, `--beowulf-early-military-mask on\|off`, `--beowulf-warehouse-attack-check on\|off`, `--beowulf-buildorder-model`/`--beowulf-buildlocation-model <.bin>`. |
| `analysis/sweep.py` | Hyperparameter sweep: trains a grid (or `--random N` subset) over `--hidden`/`--lr`/`--batch-size` (+ `--building-embed`) in parallel into `.tmp/sweeps/<name>/<config>/`, writes `results.csv` sorted by val loss (BuildOrder) / val top1 (BuildLocation) and prints `benchmark.py` commands for the best ones. |

### Dataset layout (produced by `replay-data-extraction`)

**BuildLocation** — one `.npz` + `.json` per replay in `build_location_dataset/`:

| Array | Shape | Meaning |
| --- | --- | --- |
| `building_type` | `[N]` u32 | building type per sample |
| `global` | `[N, G]` f32 | global features |
| `candidates` | `[N, C_max, F]` f32 | candidate features (zero padded) |
| `valid_count` | `[N]` u32 | number of real candidates per sample |
| `chosen_candidate` | `[N]` u32 | label: index of the built candidate |

The `.json` holds `num_samples`, `global_size` (G), `candidate_feature_dim` (F),
`max_candidates`, the game settings and `num_dropped_samples`/`dropped_samples_per_type`
(indexed by `BuildingType`): decisions whose built point was not among the candidates (not
reachable, outside every search center or beyond the candidate cap) and were therefore skipped.
replay-data-extraction also prints `Build location samples: X, dropped Y`. With the shared search centers
this is ~1 % (mostly Barracks, Guardhouse, Quarry, Farm).

**BuildOrder** — one `.npz` + `.json` per replay in `build_order_dataset/`, one sample per
`SetBuildingsite` command (any building type):

| Array | Shape | Meaning |
| --- | --- | --- |
| `global` | `[N, G]` f32 | global/economy state at the decision point |
| `chosen_building` | `[N]` u32 | label: `BuildingType` enum value that was built |

The `.json` holds `num_samples`, `global_size` (G) and the game settings.

## Setup

This project uses [uv](https://docs.astral.sh/uv/) for dependency management, but **you do not
need to run `uv sync` to use the scripts**. Every script (`train_buildorder.py`/`train_buildlocation.py`, `data/*.py`,
`analysis/*.py`) carries a `#!/usr/bin/env -S uv run --script` shebang plus inline
[PEP 723](https://peps.python.org/pep-0723/) dependency metadata, so `./train_buildlocation.py ...` alone is
enough: `uv` transparently resolves/caches an ephemeral environment for that script's own
dependency list on first run.

`uv sync` is still worth running once if you want:

```bash
cd extras/beowulf
uv sync
```

- a `.venv` that your editor/IDE (pyright, pylance, ...) can point at for type-checking and
  autocomplete,
- a single shared `uv.lock` pinning the same dependency versions across all three scripts
  instead of each one resolving independently, or
- to avoid the first-run resolution step (subsequent runs reuse `uv`'s cache either way, so this
  is a minor convenience, not a correctness requirement).

## Generating a dataset

### 1. Generate replays

`data/generate_replays.py` wraps the `beowulf-battle` binary to produce self-play replays. Defaults:
Bergruft (1v1, two rule-based AIJH bots), objective `conquer`, `--max-gf 500000`. `--map`,
`--players`, `--max-gf` and `--objective` are repeatable; every combination gets `--count`
replays, named `<map>_p<players>_gf<maxgf>_<objective>_<idx>.replay`. Only combine maps that
support the given player count(s). Each game only uses a single CPU
core, so games are run in parallel (default: one per core) to use the whole machine; prefer
building `beowulf-battle` in `build_Release` (auto-detected, before `build_Debug`) since it runs
substantially faster than a debug build:

```bash
cmake --build build_Release --target beowulf-battle
cd extras/beowulf
./data/generate_replays.py --count 20 --out-dir replays
```

Useful options: `--count` (number of games), `--jobs`/`-j` (parallel games, default: CPU core
count), `--max-gf` (cap per game, default `500000`), `--seed-start` (deterministic, incrementing
seeds instead of random ones), `--map`/`--ai` to override the map or AI types, `--skip-existing`
to resume an interrupted batch. Since concurrent games can't share a single live progress
display, the script instead shows an htop-style overview built with the
[`textual`](https://textual.textualize.io/) package (one progress bar per worker slot, parsed
from each game's current GF, plus one overall progress bar); each game's full `beowulf-battle`
output is additionally written to a `.log` file next to its replay for later inspection. Run
`./data/generate_replays.py --help` for the full list.

### 2. Turn replays into a dataset

`generate_dataset.py` runs `replay-data-extraction` (which now prints a live progress display, similar to
`beowulf-battle`) over all replay files in a directory, in parallel (one per CPU core by default):

```bash
cmake --build build_Release --target replay-data-extraction
cd extras/beowulf
./data/generate_dataset.py replays --jobs 4
# writes .tmp/build_location_dataset/<name>.npz + .json  and  .tmp/build_order_dataset/<name>.npz + .json  per replay
```

Same htop-style progress display as `generate_replays.py` (per-worker bars parsed from
replay-data-extraction's own percentage, plus an overall bar); each replay's full `replay-data-extraction` output is
written to a `<replay>.dataset.log` file next to it.

You can also invoke `replay-data-extraction` directly for a single replay:

```bash
./build_Release/bin/replay-data-extraction path/to/some.replay
```

Run it (or `generate_dataset.py`) for every replay you want to train on so that
`.tmp/build_location_dataset/` and `.tmp/build_order_dataset/` fill up.

## Training

```bash
cd extras/beowulf
./train_buildlocation.py --data-dir .tmp/build_location_dataset --out .tmp/out/buildlocation_model
```

The best model (by validation top-1 accuracy) is exported to `.tmp/out/buildlocation_model.npz`,
`.tmp/out/buildlocation_model.json`, and `.tmp/out/buildlocation_model.bin` (the format loaded by the C++ engine, see below).

While training, two live ASCII-art charts (loss and top-1/top-3 accuracy, train vs. val, one
point per epoch) are redrawn in place right in the terminal — no GUI/X server needed, and it
works fine over plain SSH — via [`plotext`](https://github.com/piccolomo/plotext). Pass
`--no-plot` to disable it. If stdout isn't a real terminal (e.g. redirected to a log file), the
charts aren't redrawn every epoch; instead a single final chart is printed once training ends.
**Training can be stopped safely at any time with Ctrl+C**: it finishes the current epoch, prints
and keeps the best model seen so far (already exported to disk each time validation top-1
improved — nothing extra to save), and exits cleanly instead of crashing.

### Train vs. val

Every training run splits its samples into two disjoint sets:

- **train** — the samples the model actually learns from: each epoch, its weights are updated
  (via gradient descent) to reduce the loss on this set.
- **val** (validation) — a held-out set the model *never* trains on. It's used only to measure
  how well the model generalizes to build decisions it hasn't seen, which is what you actually
  care about (the model already tends to do well on data it memorized during training).

`--val-frac` (default `0.2`) controls the held-out fraction. The split happens at the *replay*
level whenever there's more than one replay file (an entire replay goes either to train or val),
to avoid leakage — otherwise near-identical samples from the same game could end up on both
sides and inflate the reported accuracy. With a single replay file, the split falls back to the
sample level instead. `train_buildlocation.py` always tracks and exports the model from the epoch with the
**best val top-1 accuracy** (not the last epoch, and not train accuracy), since a model that
keeps improving on train while val stalls or gets worse is just overfitting.

### Useful options

Besides `cpu`/`cuda`, PyTorch also supports `mps` (Apple Silicon GPUs) and, on recent builds,
`xpu` (Intel GPUs via oneAPI). Other device strings PyTorch recognizes (`ipu`, `hip`, `ve`,
`fpga`, `maia`, `xla`, `vulkan`, `hpu`, `mtia`, `privateuseone`, ...) target specialized/vendor
hardware or backends that aren't installed by default — you'd need extra packages (e.g.
`intel-extension-for-pytorch` for `xpu`, ROCm builds for AMD) and they're not needed for this
small model. For a machine with only an integrated GPU (e.g. Intel UHD) and no dedicated
NVIDIA/AMD/Apple GPU, plain **`cpu`** is the practical choice — this model is tiny, so CPU
training is already fast; the setup/compatibility cost of `xpu` isn't worth it here.

| Option | Default | Description |
| --- | --- | --- |
| `--data-dir` | (required) | Directory containing the `*.npz`/`*.json` datasets. |
| `--out` | `.tmp/out/buildlocation_model` | Output prefix for the exported model. |
| `--epochs` | `30` | Number of training epochs. |
| `--batch-size` | `64` | Mini-batch size. |
| `--lr` | `1e-3` | Adam learning rate. |
| `--hidden` | `128 128` | Hidden layer sizes (space separated). |
| `--val-frac` | `0.2` | Fraction of replays (or samples, for a single file) used for validation. |
| `--building-embed` | `0` | Building-type embedding dim; `0` disables it. |
| `--num-building-types` | `40` | Embedding table size (only used when embedding is enabled). |
| `--seed` | `0` | Random seed. |
| `--device` | auto | PyTorch device string, e.g. `cpu`, `cuda`, `mps`, `xpu` (also accepts `gpu` as an alias for `cuda`). Defaults to `cuda` if available, else `cpu`. |
| `--no-plot` | off | Disable the live in-terminal ASCII loss/accuracy chart. |

### Choosing parameters

There's no universally "correct" setting — it depends on your dataset size and hardware — but
these rules of thumb work well for this model:

- **`--epochs`**: Since the loop already exports only the best model (by `val top1`), it's safe
  to set this generously and let early results guide you. Start around **30–50** for a first
  run. Watch the printed `val top1`/`val loss`: if it's still improving at the last epoch, rerun
  with more (e.g. `100`); if `val loss` starts rising while `train loss` keeps falling, you're
  overfitting and more epochs won't help (get more replays or reduce `--hidden` instead).
- **`--batch-size`**: `64` is a good default for CPU training on a few thousand samples. Increase
  to `128`/`256` if you have a large dataset (many replays) and training feels slow per epoch;
  decrease to `16`/`32` if you only have one or two replays (few hundred samples) so each epoch
  still has enough mini-batches to update on.
- **`--lr`**: `1e-3` (Adam default territory) works out of the box for this model size. Lower it
  to `3e-4` if `train loss` oscillates or diverges; raise it to `3e-3` only for very quick smoke
  tests where you don't care about final accuracy.
- **`--hidden`**: `128 128` suits datasets with thousands of samples. For a handful of replays
  (small dataset), shrink to `64 64` to reduce overfitting; for tens of thousands of samples,
  `256 256` or a third layer can help.
- **`--val-frac`**: `0.2` is fine for many replays. With very few replay files, the split happens
  at the *replay* level (to avoid leakage), so `0.2` may only hold out one file — that's expected
  and fine for a smoke test, but generate more replays before trusting the reported accuracy.
- **`--seed`**: Keep the default (`0`) unless you're deliberately checking run-to-run variance;
  changing it changes both weight init and the train/val split.
- **`--device`**: See the device guidance above — `cpu` is the safe, portable default; use
  `cuda`/`mps`/`xpu` only if you have the matching accelerator and a build of PyTorch that
  supports it.

As a starting point for a first "real" (non-smoke-test) run once you have a reasonable number of
replays (tens to hundreds):

```bash
./train_buildlocation.py --data-dir .tmp/build_location_dataset \
    --out .tmp/out/buildlocation_model --epochs 50 --batch-size 64 --lr 1e-3 --hidden 128 128
```

Then look at the printed per-epoch metrics and adjust epochs/hidden size/lr from there.

Instead of tuning by hand, `analysis/sweep.py` trains a whole grid in parallel (on CPU it splits
the cores between `--jobs` trainings via `OMP_NUM_THREADS`) and ranks the configurations:

```bash
./analysis/sweep.py buildorder --data-dir .tmp/build_order_dataset --name bo1 \
    --hidden "128 128" "256 256" "256 256 256" --lr 1e-3 3e-4 --batch-size 256 512
cat .tmp/sweeps/bo1/results.csv
```

Sweep 2026-09 (BuildOrder, 100 replays, 50 epochs): all six configurations of
`--hidden {128 128, 256 256, 256 256 256} × --lr {1e-3, 3e-4}` land at val loss 0.609–0.620 (building
top1 0.37–0.38), but in the benchmark (10 games, 50k GF) `256 256` / `1e-3` built clearly more of
the food/weapons chain → now the BuildOrder default (`train_buildorder.py --hidden 256 256`). The
BuildLocation model was not swept yet (one CPU training takes ~2 h on 230k samples).

Validation accuracy is only a proxy — benchmark the top configurations (the script prints the
commands; they load the candidate model via `--beowulf-buildorder-model`, nothing is installed)
and install the winner.

Example smoke test on a single replay dataset, on CPU:

```bash
./train_buildlocation.py --data-dir .tmp/build_location_dataset \
    --out .tmp/out/buildlocation_model --epochs 5 --device cpu
```

> Note: a single replay only yields a few hundred samples, so accuracy will be low.
> Generate many replays for meaningful results, and split happens at the replay level to
> avoid leakage.

## Exported model format

`export_model` (BuildLocation) and `export_buildorder_model` (BuildOrder) each write **three**
files per training run:

- `<prefix>.npz` — per-layer weights `W{i}` (shape `[out, in]`, PyTorch layout) and biases
  `b{i}`, plus `embed` if the building embedding is enabled (BuildLocation only). For
  Python-side inspection and the `numpy_forward`/`numpy_forward_buildorder` reference
  implementations below.
- `<prefix>.json` — architecture: layer dims, `activation` (`relu`), and (for BuildLocation)
  `use_embed`, `embed_dim`, `input_order`, plus a `schema_version`. Also only used on the
  Python side.
- `<prefix>.bin` — compact little-endian binary (see `_write_bin`/`_write_buildorder_bin` in
  `export.py`) with the same weights, dependency-free. **This is the file the C++ engine
  actually loads.**

The C++ inference in `libs/s25main/ai/beowulf` computes, per layer, `y = W · x + b` with ReLU
between hidden layers — identical to the numpy reference forward in `export.py`, used to
verify each C++ port:

- `BuildLocationModel::Load`/`Score` for the `.bin` written by `export_model` (magic `"BWLF"`).
- `BuildOrderModel::Load`/`Score` for the `.bin` written by `export_buildorder_model` (magic
  `"BWBO"`) — same per-layer forward, just without the candidate/embedding concatenation since
  there's only a single global input vector.

### Trying the models out in the engine

Every `beowulf::Beowulf` AI player automatically tries to load both models on construction —
no manual file selection needed:

- BuildLocation from `libs/s25main/ai/beowulf/buildlocation_model.bin`
- BuildOrder from `libs/s25main/ai/beowulf/buildorder_model.bin`

(both paths resolved relative to the source tree via `RttrConfig::GetSourceDir()`):

```bash
cp .tmp/out/buildlocation_model.bin ../../libs/s25main/ai/beowulf/buildlocation_model.bin
cp .tmp/out/buildorder_model.bin ../../libs/s25main/ai/beowulf/buildorder_model.bin
```

To try a model without installing it, pass it to `beowulf-battle` (or `benchmark.py`) with
`--beowulf-buildorder-model <.bin>` / `--beowulf-buildlocation-model <.bin>`.

Then select it as a player with `--ai beowulf` (as opposed to `--ai aijh`, the rule-based bot it
was trained to imitate) to pit it against AIJH or another Beowulf instance:

```bash
../../build_Release/bin/beowulf-battle --map "<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd" \
    --ai beowulf --ai aijh --maxGF 50000
```

If either file doesn't exist (or is incompatible), the AI silently falls back to its rule-based
heuristic for that decision — first candidate of `CalculateForPlayer` for BuildLocation (see
`Beowulf::GetDefaultBuildLocationModelPath()`), fixed `EconomyBuildOrder` array for BuildOrder
(see `Beowulf::GetDefaultBuildOrderModelPath()`). You can still load a different model
explicitly at runtime (e.g. in tests, or to A/B-test two models) via:

```cpp
beowulf_ai->LoadBuildLocationModel("path/to/some_other_buildlocation_model.bin");
beowulf_ai->LoadBuildOrderModel("path/to/some_other_buildorder_model.bin");
```

Once loaded, `Beowulf::TryBuildNext` first samples *whether* to build from
`BuildOrderModel::BuildProbability` (= 1 - softmax[NoOp]; argmax would compare NoOp against each
single type and almost never build), then tries the (up to 3) best-ranked building types and `SelectBuildLocation` scores
candidates with the BuildLocation model instead of the rule-based fallback.
`LoadBuildLocationModel`/`LoadBuildOrderModel` return `false` and leave the respective fallback
in place if the file is missing or its architecture/dimensions don't match what the running
game produces.

### Verifying the reference forward

```bash
uv run python -c "
import numpy as np
from common.export import numpy_forward
d = np.load('.tmp/build_location_dataset/testreplay.npz')
c = int(d['valid_count'][0])
scores = numpy_forward('.tmp/out/buildlocation_model.npz', '.tmp/out/buildlocation_model.json', d['global'][0], d['candidates'][0,:c,:])
print('argmax', int(scores.argmax()), 'label', int(d['chosen_candidate'][0]))
"
```

Same idea for the build-order model:

```bash
uv run python -c "
import numpy as np
from common.export import numpy_forward_buildorder
d = np.load('.tmp/build_order_dataset/testreplay.npz')
scores = numpy_forward_buildorder('.tmp/out/buildorder_model.npz', '.tmp/out/buildorder_model.json', d['global'][0])
print('argmax', int(scores.argmax()), 'label', int(d['chosen_building'][0]))
"
```

### Debugging a decision

To see *which observation values* drove a specific BuildOrder/BuildLocation decision the most,
use `sensitivity_analysis.py`. It re-runs the model's forward pass on one sample from a dataset
`.npz` file, then computes the exact analytic gradient of the winning score w.r.t. every input
feature (via manual backprop through the small ReLU-MLP -- no finite-difference approximation)
and reports the top contributors ranked by `gradient x input`, using the feature names from
`feature_names.py`:

```bash
./analysis/sensitivity_analysis.py buildorder --model .tmp/out/buildorder_model \
    --dataset .tmp/build_order_dataset/replay_0000.npz --sample 0
```

```
Top 15 ranked building types (model scores):
  #1  Sawmill          score=1.9877 <- replay's actual choice
  #2  Fortress         score=0.9034
  ...

Why the model ranked 'Sawmill' #1 (top 15 contributing features, by |gradient x input|):
  feature                                            value     gradient   contribution
  inventory_job[Helper]                            53.0000      -0.2157      -11.43123
  inventory_good[Boards]                           44.0000       0.0853        3.75114
  ...
```

For BuildLocation, it additionally supports a contrastive mode: `--compare-to-chosen` explains
*why* the model's top-ranked candidate outscored the location the replay actually picked
(useful when the model's choice looks wrong), by comparing both candidates' local gradients
feature-by-feature:

```bash
./analysis/sensitivity_analysis.py buildlocation --model .tmp/out/buildlocation_model \
    --dataset .tmp/build_location_dataset/replay_0000.npz --sample 5 \
    --compare-to-chosen
```

Note: `feature_names.py` hand-mirrors the fixed feature order from `GameObserver.cpp` (there's no
name metadata in the exported models/datasets); if `Fill*Global`/`FillBuildLocationsCandidateState`
ever change, update it to match, or the printed names will be misaligned. The script warns if the
name-list lengths don't match the model's `global_dim`/`candidate_dim`.


## Status & open items

Step 1 (IL) is functionally complete end-to-end: replays → datasets → training → `.bin`
export → C++ inference in `Beowulf` (`beowulf-battle --ai beowulf --ai aijh` works).

Benchmarks (`analysis/benchmark.py --count 20 --max-gf 200000 --seed-start 1000`, Bergruft/conquer,
Beowulf vs. AIJH; results in `.tmp/benchmarks/<name>/summary.json`, git-ignored):

| Run | Won | Ø defeat GF | land @50k | food @50k | coal @50k | weapons @50k | military @50k | end military |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `il_v2` (30 replays, raw counts) | 0/20 | 110k | 1444 | 14 | 7.5 | 0 | 60 | 52 |
| `il_v3` (100 replays, Phase C/D below) | 0/20 | 130k | 1787 | 64 | 27 | 5.0 | 104 | 128 |
| `il_v3_h256` (BO `--hidden 256 256`, ex-installed) | 0/20 (1 timeout) | 131k | 1659 | 81 | 34 | 11.4 | 106 | 168 |
| `awr_v3` (AWR fine-tune of `il_v3_h256`, 320 replays, **installed**) | 0/20 (2 timeout) | 134k | 1780 | 95 | 42 | 13.1 | 97 | 104 |
| AIJH (reference, same games) | | | ~2080 | ~120 | ~55 | ~13 | ~140 | ~330 |

Ablations on `il_v2`: `--beowulf-buildlocation rule` → defeated at ~40k GF (the BL model matters a
lot); `--beowulf-economy off` → small effect (military 52 vs. 60).

`awr_v3` is now the installed default, chosen over `il_v3_h256` after chapter 2 (AWR) was actually
run end-to-end (previously only smoke-tested — see "Chapter 2" below): it fine-tunes `il_v3_h256`
with `--weight-by awr` on 320 replays (the original 200 AIJH-vs-AIJH + 60 Beowulf-vs-AIJH +
100 Beowulf self-play at `--beowulf-temperature 0.5`/`1.0`, generated via
`analysis/benchmark.py --keep-replays`), using `--metric-weights country=0.05
territory_resources=0.02 military=3.0` (the two biggest-magnitude metrics were swamping `Phi`
otherwise — see the normalization gotcha below). It beats the old baseline on land, food, coal and
weapons production at 50k GF, but is still behind on military/end-game buildup (Guardhouse,
Watchtower, Fortress, Storehouse counts stay low throughout) and hasn't won a benchmark game yet
(0/20) — so the fundamental distribution-shift problem chapter 2/3 are meant to address isn't
solved, this is an incremental improvement, not a fix. Two earlier AWR attempts (`awr_v1` on the
original 200 replays, `awr_v2` on 240 replays after only partially diversifying the data) were
*worse* than baseline before the normalization bug (below) was found and fixed, and before enough
off-policy data was added — kept here as a cautionary note on how noisy/data-hungry AWR is in
practice, not as rows worth comparing further.

What changed from `il_v2` to `il_v3`:
- Economy settings (tools, military, distribution, coins, troop limits) are handled by the
  rule-based `EconomyManager` (port of AIJH), previously they stayed at game defaults.
- Shared BuildLocation search centers (`CalculateForPlayer`, see "The learning problems") incl.
  mine-BQ fix; replay-data-extraction candidate cap 1024, dropped samples ~1 %.
- Count features log-normalized, new military (16) and economy (4) BuildOrder features (176 → 196).
- 100 instead of 30 replays (1.73 M BuildOrder / 230 k BuildLocation samples). Val metrics:
  BuildOrder val loss 0.61, building top1 0.38; BuildLocation val top1 0.31, top3 0.51.

Beowulf now keeps up with AIJH until ~20k GF (land, food, weapons on par) and loses ground
afterwards: at the end it has far fewer military buildings (Guardhouse 0.3 vs. 14, Watchtower
0.8 vs. 10, Fortress 1.7 vs. 8.5), storehouses (0.6 vs. 9) and farms/wells (~5 vs. ~12), i.e.
it expands too slowly.

`beowulf-battle --result-json <file>` (`HeadlessGame::WriteResultJson`) writes `gf`, `max_gf`, `map`,
`finished`, `winner` (only if the objective was reached), `leader` (alive player with most land,
same rule as `Game::CheckObjective`) and per-player `{id, name, ai, defeated, stats}` with all
`StatisticType` values.

Known issues / open items:
- **Build rate**: fixed — `Beowulf::TryBuildNext` now places up to 5 buildings per decision
  interval (see "Chapter 3: Reinforcement learning" below for details). Economy/military gap vs.
  AIJH is still essentially unchanged in a 10-game benchmark, so this alone wasn't the whole story;
  chapter 3 self-play is expected to close it further.
- **No attacks**: fixed — `Beowulf::TryAttack` is a rule-based port of AIJH's `TryToAttack`,
  confirmed to fire in practice (see "Chapter 3" below). Beowulf still hasn't won a benchmark game
  yet (0/10 vs. AIJH); attacking alone doesn't help while the economy/military gap remains.
- AIJH's demolition of useless sawmills/other idle buildings is not ported (only
  `HandleNoMoreResources`).
- BuildLocation hyperparameters not swept yet; the dropped ~1 % samples (mostly Barracks,
  Guardhouse, Quarry, Farm) were not examined further.
- The IL dataset uses 200 AIJH-vs-AIJH replays (100 capped at 50,000 GF, 100 at 250,000 GF); the
  chapter-2 AWR dataset extends this to 320 by adding 60 Beowulf-vs-AIJH and 100 Beowulf
  self-play replays (see the `awr_v3` benchmark row above).
- Demolition is rule-based, not learned: `Beowulf::HandleNoMoreResources` on
  `BuildingNote::NoRessources` (mirrors AIJH, keeps woodcutters supported by a forester, removes a
  dead-end flag together with the building).

Done in step 1: win-rate benchmark incl. per-GF metrics and ablations, count normalization,
hyperparameter sweep (BuildOrder), military/economy features, shared search centers,
rule-based economy settings.

Next up: build rate, then chapter 2 (advantage-weighted regression, below). Further agents
(Military/Expansion/Attack, Strategic Manager) are later still; roads stay algorithmic.

## Chapter 2: Advantage-weighted regression

Bridge between imitation and reinforcement learning: reuse the chapter-1 training loops, but
weight each sample by how well the deciding player's economy developed *after* the decision.

Win/loss is too sparse for this (Beowulf currently wins 0/20 against AIJH, so every sample would
get the same outcome). Instead, the outcome is measured with dense economic metrics
(`EconomyMetric`, `common_cpp/EconomyMetrics.{h,cpp}`) tracked from the game's statistics
(`GamePlayer::GetStatistic` / `StatisticType`, `GamePlayer::IncreaseMerchandiseStatistic`) and
`GameObserver`.

### Metrics

`EconomyMetricsTracker` records, per player, every `BuildOrderDecisionIntervalGf`
(`common_cpp/EconomyMetrics.h`'s `EconomyMetric` enum / `GetEconomyMetricNames()`; mirrored on the
Python side in `common/metrics.py`'s `METRIC_NAMES`):

| Group | Metric | Source | Kind |
| --- | --- | --- | --- |
| Land | `country` (territory size) | `StatisticType::Country` | level |
| Building material | `produced_wood`, `produced_boards`, `produced_stones` | merchandise stat 0, 1, 2 | cumulative |
| Food | `produced_food`, `produced_beer` | merchandise stat 3..5 | cumulative |
| Mining | `mined_coal`, `mined_iron_ore`, `mined_gold_ore` | merchandise stat 6, 7, 8 | cumulative |
| Refining | `produced_iron`, `produced_coins` | merchandise stat 9, 10 | cumulative |
| Tools / weapons | `produced_weapons` | merchandise stat 11, 12 | cumulative |
| Military | `military` (weighted soldier count) | `StatisticType::Military` | level |
| Efficiency | `productivity` (average productivity) | `StatisticType::Productivity` | level |
| Backlog | `open_building_sites` | `BuildingRegister::GetBuildingSites().size()` | level (penalty) |
| Potential | `territory_resources` (raw resources in territory) | `GameObserver::FillPlayerTerritory`, weighted Gold > Iron = Coal > Granite | level |

Notes:
- The merchandise statistics count *produced* goods per statistic step and are reset afterwards,
  so replay-data-extraction accumulates them into running totals (`CUMULATIVE_METRICS` in
  `common/metrics.py`/`common_cpp/EconomyMetrics.h`).
- `territory_resources` is a state, not a yield: mining lowers it, so it mostly mirrors land
  growth and otherwise penalizes mining. `CountTerritoryResources` weights it Gold=2.0 > Iron=1.0 =
  Coal=1.0 > Granite=0.5 (gold ore is the more valuable/scarcer resource; granite is comparatively
  abundant and less critical), and the `Phi` weight (`DEFAULT_METRIC_WEIGHTS["territory_resources"]`)
  is further reduced to 0.2 on top of that.
- Produced wood is a raw input that's immediately consumed by sawmills to make boards (the actual
  building material) — it's a weaker economy signal than boards/stones, so
  `DEFAULT_METRIC_WEIGHTS["produced_wood"] = 0.0` (excluded from `Phi`).
- The building-site backlog targets the over-building problem directly: many open sites mean
  boards/stones and builders are spread too thin (`DEFAULT_METRIC_WEIGHTS["open_building_sites"]
  = -1.0`, a penalty).
- Any single metric can be gamed (e.g. "boards produced" alone rewards building sawmills over
  and over), so `Phi` always uses the balanced combination above.

### Return and advantage

For decision `t` of player `p` at game frame `gf_t` (implemented in `common/returns.py`):

```
m_k(t)  = metric k, log1p'd (cumulative metrics only) then z-normalized per exact GF value,
          using stats fitted from the ai="aijh"-tagged players in --data-dir
Phi(t)  = sum_k w_k * m_k(t)                      (w_k = DEFAULT_METRIC_WEIGHTS, overridable via
                                                   --metric-weights NAME=VALUE)
R_t     = Phi(t + H) - Phi(t)                     (H = --horizon-gf, default 8000; samples too
                                                   close to the replay's end get weight 1.0 instead)
A_t     = R_t - b(t)                              (baseline b = mean R per exact GF bucket, over
                                                   the whole training split)
w_t     = min(exp(A_t / beta), w_max)             (beta: --beta, default std(A); w_max: --max-weight,
                                                   default 20)
```

Training minimizes the IL cross-entropy weighted by `w_t` (NoOp samples included, so "build
nothing" is rewarded when it is followed by good development). Since `R_t` is a difference of
`Phi`, the per-step rewards telescope over a game: the implicit objective is a high `Phi` late in
the game, and short-term spikes do not pay off.

Credit assignment is noisy: `R_t` reflects all decisions inside the horizon. AWR tolerates that,
but it needs a lot of samples, so keep the horizon moderate.

### Data

AWR needs samples whose *decisions* differ, not only the random seed:
- the existing AIJH-vs-AIJH replays (reference distribution, also used for normalization — any
  `--data-dir` passed to `train_buildorder.py --weight-by awr` must contain at least one replay
  with an `ai: "aijh"` player, or `fit_normalization` raises an error),
- Beowulf vs. AIJH replays (`analysis/benchmark.py --keep-replays`),
- Beowulf with sampling instead of argmax (`Beowulf::SetExplorationTemperature`, exposed as
  `--beowulf-temperature`), so that similar states lead to different decisions.

### Implementation (done)

- **C++ (`common_cpp/`, `replay-data-extraction/`, `battle/`)**: `EconomyMetricsTracker` records
  the metric time series; the dataset `.npz` carries `metrics[T, P, M]` / `metrics_gf[T]` plus the
  per-sample `gf`/`player_id`, and the `.json` carries `metric_names` and `players[i].ai`.
  `Beowulf::SetExplorationTemperature()` adds softmax sampling over ranked building types.
  `beowulf-battle --stats-interval <gf>` records the same metrics into `--result-json`;
  `analysis/benchmark.py` reports per-metric values at fixed `--checkpoints` GFs.
- **`common/metrics.py`**: `METRIC_NAMES`, `CUMULATIVE_METRICS`, `DEFAULT_METRIC_WEIGHTS` —
  mirrors `EconomyMetric`/`GetEconomyMetricNames()` the same way `feature_names.py` mirrors
  `GameObserver`.
- **`common/returns.py`**: `AWRConfig`/`NormStats`, `fit_normalization`, `compute_returns_for_file`,
  `compute_weights_from_returns`, plus the `--weight-by`/`--metric-weights`/`--horizon-gf`/`--beta`/
  `--max-weight` CLI helpers shared by both training scripts.
- **`common/dataset.py`**: both `BuildOrderDataset`/`BuildLocationDataset` take an optional
  `awr_config`, load `gf`/`player_id`/`metrics`/`metrics_gf` and expose a per-sample `weights`
  array (all-ones when `awr_config=None`, so existing plain-IL behavior is unchanged).
- **`train_buildorder.py`/`train_buildlocation.py`**: `--weight-by {none,awr}` switches to the
  weighted cross-entropy; `--init-from <prefix>` fine-tunes from an existing exported model
  (architecture-checked, clear error on mismatch). Each epoch reports both the plain and the
  AWR-weighted val loss/top1.

> **Gotcha found while implementing this**: `beowulf-battle`'s `GeneratePlayerInfo()` used to set
> `PlayerInfo::ps = PlayerState::Occupied`. `BasePlayerInfo::Serialize`/its deserializing
> constructor only (de)serializes `aiInfo` when `ps == PlayerState::AI` (true for *replays*, which
> use the `lightData` path), so every `beowulf-battle`-recorded replay silently lost its real AI
> type and `replay-data-extraction` tagged all players `ai: "dummy"` — breaking the
> `ai=="aijh"`-filtered normalization above. Fixed by using `PlayerState::AI` instead (semantically
> correct for a headless/always-AI-controlled battle tool; `GamePlayer::Serialize` already treats
> `Occupied` and `AI` identically for everything else it (de)serializes).

> **Gotcha found while actually running this end-to-end**: `fit_normalization()`'s per-exact-GF
> z-score floors `std` at `1e-6` for metrics that are literally constant across all AIJH reference
> samples at a given GF (common early-game, e.g. nobody has built a brewery/gold mine yet). Any
> evaluated sample that differs from that degenerate bucket by even a tiny amount then gets
> `z = diff / 1e-6`, i.e. a value in the millions, which swamps every other (well-behaved) metric
> in the weighted `Phi` sum regardless of `--metric-weights` (confirmed: reweighting
> `country`/`military` changed the resulting AWR sample weights by <1e-4, correlation
> 0.9999999999 between two very different weight configs). Fixed by clipping the per-metric
> z-score to `±10` in `_phi_series` right after normalization (standard robust-normalization
> practice) — this alone dropped the auto-`beta` from ~2e5 to ~4-5 and made `--metric-weights`
> actually change the resulting weights (correlation ~0.94 between the same two configs
> afterwards). **Any future change to `common/returns.py`'s normalization should keep an eye on
> this**: a quick regression check is computing AWR weights for two very different
> `--metric-weights` configs on the same data and confirming they're *not* near-perfectly
> correlated.

## Chapter 3: Reinforcement learning

Fine-tune the chapter-1/2 policies (same MLPs, plus a value head) beyond what AIJH does, via
self-play PPO. The two prerequisites below (build rate, rule-based attacks) and the `extras/s25py`
trajectory bridge are done; the PPO loop itself (`extras/beowulf/train_ppo.py`,
`extras/beowulf/common/ppo.py`) is now implemented and smoke-tested end-to-end (see "The PPO loop"
below) — not yet run for a full/long training session, so no benchmark numbers yet.

**How** (see `extras/beowulf/replay-data-extraction/rl-discussion.md` for the full discussion):
- Not end-to-end monolithic RL: keep the hierarchy. BuildOrder/BuildLocation (existing MLPs,
  chapters 1+2) get a value head added for PPO; roads stay algorithmic (`RoadBuilder`); attacks
  start rule-based (below) and may become a learned agent later (separate scope).
- Reward = terminal win/loss + potential-based shaping `γΦ(s') − Φ(s)`, reusing the same `Φ`
  (`beowulf::EconomyMetrics` + weights) from chapter 2 — keeps a dense signal without changing the
  optimal policy.
- Self-play: currently against two `AIType.Default` (AIJH) seats with alternating `ppoPlayerId`
  (see below); a league of older PPO checkpoints is **not implemented yet** (see "Design risks
  / deviations" below).
- Loop: play games with the current policy → collect trajectories in-process (`extras/s25py`) →
  PPO update (policy + value) → export `.bin` → repeat.

**Infra decision**: trajectory collection goes through `extras/s25py` (Python bindings), not a
stdout/socket protocol bolted onto `beowulf-battle` — more upfront work, but reusable and avoids
subprocess/IPC overhead in the inner training loop.

### Prerequisite A: build rate (done)

`Beowulf::TryBuildNext` now places up to `MaxBuildsPerInterval` (5) buildings per decision
interval instead of one, re-drawing the same build/no-build Bernoulli (from the interval-start
scores) before every build after the first so burst length roughly follows the model's calibrated
build probability. No dataset/model changes were needed: `replay-data-extraction` already labels
every site placed within an interval against the same interval-start observation.

Two new "pending" sets, analogous to the existing `pendingFlags_`, had to be added because
`SetBuildingSite`/`SetFlag`/`BuildRoad` only queue commands — world state doesn't reflect them
until executed, so planning several buildings "at once" can otherwise silently conflict:
- `pendingBuildSites_`: excludes points within distance 2 of an already-chosen-but-not-yet-executed
  building from `SelectBuildLocation`'s candidates (distance 2, not just exact match, because
  `BQCalculator` considers buildings up to radius 2 away, e.g. for castle extensions).
- `pendingRoadTiles_`: excludes tiles used by a route queued earlier in the same interval, and
  additionally treats the radius-2 footprint of *any* pending building site (not just the one being
  connected) as blocked, so a road computed for building N doesn't route straight through where
  building N+1's site will end up once its own (still queued) `SetBuildingSite` executes.

### Prerequisite B: rule-based attacks (done)

`Beowulf::TryAttack` (called every `AttackDecisionIntervalGf` = 200 GF from `RunGF`) is a
simplified port of `AIPlayerJH::TryToAttack`: scans own non-inland military buildings (throttled
via `AI::randomChance` to ~40 on average), finds nearby attackable enemy military/HQ/harbor targets
within `BASE_ATTACKING_DISTANCE`, prioritizes undefended HQs/harbors, sums available attacker
strength per target, and commits one attack per call if attackers clear defenders (or the target is
undefended). Purely rule-based, no model/dataset changes — exists so RL (and Beowulf in general)
has a win condition to train/play against; a learned attack agent is future chapter-3+ work.

Verified to actually fire in practice (confirmed via temporary instrumentation during development,
since removed) and to not cause any `Test_integration`/`RTTR_Assert` regressions.

**Result after both prerequisites** (`analysis/benchmark.py --count 10 --max-gf 200000
--seed-start 1000`, Bergruft/conquer, Beowulf vs. AIJH): still 0/10 wins (9 losses, 1 timeout
behind), economy/military gap at 100k GF essentially unchanged from the `il_v3_h256` baseline
(e.g. military 116 vs. 279, buildings still far behind across the board). Expected: these two
prerequisites unblock chapter 3 (RL needs *some* win signal and a build rate that isn't hard-capped
at one), they don't by themselves close the economy gap described above — that's what chapter 3
self-play is for.

### Prerequisite C: `extras/s25py` trajectory bridge (done)

A fast in-process way to get real observations/actions/rewards out of the engine, needed before
the PPO loop itself can be written. See `extras/s25py/Readme.md` for the full API; summary:

- `PpoPlayer` (`extras/s25py/PpoPlayer.{h,cpp}`): a new `AIPlayer` subclass, not registered with
  `AIFactory` (training-only, not a selectable in-game AI). Reuses `Beowulf`'s own building blocks
  (`GameObserver`, `BuildLocations`, `RoadBuilder`, `EconomyManager`/`DeconstructionPlanner`) but
  never calls a BuildOrder/BuildLocation model itself -- it exposes a pending
  BuildOrder/BuildLocation decision and waits for `GameEnvironment::step()` to supply the choice.
- `GameEnvironment` (`extras/s25py/GameEnvironment.{h,cpp}`) is event-driven, not fixed-frame-count:
  `reset()`/`step()` advance the game until `PpoPlayer`'s next decision point and return that
  decision's `Observation` (mirroring `beowulf::Observation`'s layout 1:1, so a future PPO head
  stays feature-compatible with the chapter-1/2 IL/AWR models), `StepResult.metrics` (raw
  `EconomyMetrics`, same order as `common/metrics.py`'s `METRIC_NAMES` -- `train_ppo.py`'s worker
  init asserts this), `gf`, and `reward` -- **terminal-only** (+1 win / -1 loss / 0 otherwise; see
  below for why).
- **Reward shaping lives entirely in Python, not C++.** An earlier version of the bridge computed
  `γΦ(s') − Φ(s)` in C++ using a *raw*, unnormalized weighted sum of metrics
  (`beowulf::ComputeWeightedPotential`/`GetDefaultEconomyMetricWeights`, still present in
  `common_cpp/EconomyMetrics.{h,cpp}` but unused by `GameEnvironment` -- dead code kept only
  because removing it wasn't in scope here). That raw-sum potential drifted by `-(1-gamma)*Phi`
  every single step (not just at episode boundaries, as potential-based shaping is supposed to):
  with `Phi` on the order of several hundred by mid-game and `gamma=0.999`, that's a `-0.1`-ish
  systematic reward bias per step, ~-260 over a 50k-GF/~1000-decision episode -- enough to swamp
  the actual shaping signal. The fix was to drop the C++-side shaping entirely and compute `Phi`
  in Python the same (normalized, per-exact-GF z-scored, clipped) way chapter 2's AWR already
  does, via `common/returns.py`'s `phi_single()` (which reuses `_phi_series`'s exact
  transform/normalize/clip logic so the two can't drift from each other) -- see "The PPO loop"
  below for how `common/ppo.py` turns that into `r_t = gamma*Phi(s_{t+1}) - Phi(s_t) +
  terminal_coef*terminal_reward`.
- Smoke-tested manually with a random Python policy (`extras/s25py/test.py`) driving both decision
  types for hundreds of decisions per episode against a Beowulf opponent, without crashes, with
  observation shapes/reward behaving sanely (negative when idling, less negative/positive when
  actually building).

Not done yet (future work): a value head in the C++ `BuildOrderModel`/`BuildLocationModel`
inference path (the exported `value_model.bin` currently only has a Python-side numpy-forward
reference, see `common/value_model.py` -- nothing in the engine loads/uses it, since in-game
Beowulf never needs a value estimate, only the PPO training loop does), and self-play league
management (below, "Design risks / deviations").

### The PPO loop (`train_ppo.py`, `common/ppo.py`)

Implements the loop sketched above. Run (from `extras/beowulf/`, paths/`PYTHONPATH`/
`RTTR_PREFIX_DIR` are all handled by the script itself via `--build-dir`):

```bash
./train_ppo.py --iterations 100 --episodes-per-iter 20 --workers 10 \
    --init-buildorder .tmp/out/buildorder_model_awr --init-buildlocation .tmp/out/buildlocation_model_awr \
    --out-dir .tmp/ppo/run1
```

- **Reward**: `r_t = d_t * Phi(s_{t+1}) - Phi(s_t) + terminal_coef * terminal_reward` with
  `d_t = gamma^((gf_{t+1} - gf_t) / 50)` (`common/ppo.py`'s `shaped_reward()`/`discount_for()`),
  `terminal_coef` default 5.0, same `d_t` in GAE -- see the Prerequisite C note above for why this
  moved out of C++. `Phi` uses `common/returns.py`'s `phi_single()`, fit from the same
  `--norm-data-dir` AIJH-reference normalization as chapter 2's AWR (cached to
  `<out-dir>/norm_stats.npz`).
- **Game-time discounting** (`gamma` is per 50 GF, zero-GF BuildOrder -> BuildLocation/multi-build
  follow-ups are not discounted; GAE's lambda is applied the same way by default,
  `--lambda-mode gametime`, `--gae-lambda 0.995` per 50 GF ~ 10k GF horizon -- run1 used lambda 0.95
  *per decision*, which with ~3000 decisions per 50k-GF episode only looked ~300 GF ahead). The first version discounted per
  *decision*: every step then added `(gamma - 1) * Phi`, and with `Phi ~ -40` (behind AIJH) the
  policy farmed shaping reward by placing more and more buildings (return +0 -> +16 and steps
  +30% in 5 iterations while final Phi didn't improve). With game-time discounting the discounted
  shaping telescopes to `gamma^(T/50) Phi_T - Phi_0`, independent of the number of decisions.
- **Self-play opponents**: currently both non-PPO seats are `AIType.Default` (AIJH) at `AI::Level
  ::Hard`; `ppoPlayerId = episode_index % 2` alternates which seat the policy controls. There is
  **no league of older PPO checkpoints yet** (see "Design risks / deviations" below) -- "self-play"
  here means the policy plays itself into a fixed AIJH opponent, not against past versions of
  itself.
- **Collection**: a persistent `multiprocessing` (`spawn` context) pool of `--workers` worker
  processes, each owning exactly one `s25py.GameEnvironment` for its whole lifetime (reused across
  episodes via `reset()`) -- `GameEnvironment()` is **never** constructed in the learner/main
  process (see `train_ppo.py`'s module docstring: `RttrConfig::Init()` changes the process's cwd
  as a side effect, so every path the learner needs is resolved to absolute before the pool
  starts). One task = one episode; episode seeds are
  `--seed * 1_000_000 + iteration * 1000 + episode_index`.
- **Value net**: `common/value_model.py`'s `ValueMLP(196, 41, hidden)`, fresh (default) init, fed
  `[BuildOrder global (196) || one-hot context (41)]` -- context index 0 for BuildOrder-decision
  states, `1 + buildingType` for the BuildLocation decision immediately following it (same
  underlying game state, different "what's committed" context, see `make_context_onehot`).
- **PPO update**: standard clipped-surrogate PPO (`clip` 0.2) with an added `KL(pi || pi_ref)`
  penalty against the *initial* (pre-PPO) policy (`kl_coef` 0.02, frozen reference copies made
  once before iteration 1 or restored from `checkpoint.pt` on `--resume`), entropy bonus
  (`ent_coef` 1e-3), separate Adam optimizers/learning rates for policy (`lr_policy` 3e-5) vs.
  value (`lr_value` 3e-4), advantage normalization over the whole iteration's batch (BuildOrder +
  BuildLocation steps together), and approx-KL early stopping (`1.5 * target_kl`, stops the
  *entire* update for the iteration once triggered -- simpler than trying to continue value-only
  updates for the remaining minibatches). Masked logits (BuildOrder's action mask, BuildLocation's
  candidate-count padding) use a large finite `-1e9` sentinel, not `-inf`, in both the worker
  (action sampling) and the learner (ratio/entropy/KL) -- `Categorical.entropy()`/`kl_divergence()`
  compute `probs * logits` internally, and `0 * (-inf)` is `NaN` even though the corresponding
  probability is exactly zero. `KL(pi || pi_ref)` is computed by hand (`common/ppo.py`
  `categorical_kl`, from the normalized log-probs): torch's `kl_divergence(Categorical,
  Categorical)` returns `+inf` wherever `pi_ref`'s probability underflows to 0 in float32 while
  `pi`'s doesn't (seen with peaked BuildLocation scores).
- **Policy parameterization differs from runtime `Beowulf::TryBuildNext`**: PPO samples the type
  from the full masked softmax (NoOp included) and the location from the candidate softmax; the
  engine samples build/no-build from `1 - p(NoOp)` and then takes the *argmax* type and location.
  The eval harness measures both (`--eval-modes sample runtime`): the greedy "runtime" mode is far
  worse (AWR v3 at 50k GF: Phi -79 vs. -45 sampled) because the argmax type collapses onto
  Barracks/Watchtower and never builds the food/beer/weapons chains, so in-game Beowulf should
  sample the type too (`beowulf-battle --beowulf-temperature 1`).
- **Train with `build_Release`'s `s25py` (`--build-dir` default)**: ~4x faster than `build/`
  (empty `CMAKE_BUILD_TYPE` = unoptimized), and `build/`'s active asserts hit
  `RTTR_Assert(IsDoorOpen())` in `noBuilding::CloseDoor()` (via `nofBuildingWorker::GoalReached()`)
  in roughly 1 of 100 50k-GF episodes -- an engine door-counter inconsistency (a worker arrives at a
  building whose door is already closed); the counter is only used for drawing. It raises SIGTRAP,
  which `faulthandler` doesn't report, so the worker just vanishes. Reproducer: seed 4019, seat 1,
  50k GF, `iter_0003` policy of the first PPO run (= AWR v3), with the `build/` `s25py`. Worker
  crashes are survived anyway: `RolloutPool` logs the unfinished episodes' `seed:seat` to
  `<out-dir>/crashed_episodes.txt` and retries them with new seeds. Episodes are reproducible from
  their seed (engine, AI and `torch.manual_seed` for action sampling).
- **Bridge must mirror `beowulf-battle`'s game loop**: the first PPO runs won 20/20 because the
  bridge called `RunGF(gf, false)` (AIJH only builds on network frames, so it never expanded) and
  counted `Conquer3_4` endings as wins whenever the PPO player wasn't defeated. Fixed in
  `extras/s25py/GameEnvironment.cpp` (commands every 20 GF, winner = undefeated player with most
  land). Sanity check after bridge changes: a NoOp-only PPO player must lose to AIJH (~8-13k GF,
  `conquer`; since the `ExpansionGuard` it still builds one forced barracks, so it loses later).
- **Value warm-up**: the first `--value-warmup-iters` (3) iterations skip the policy update
  entirely (value loss only); rollouts during warm-up measure the unchanged initial (AWR-v3)
  policy, logged as `phase=warmup` in `metrics.csv`.
- **Sanity check**: at the very first minibatch of epoch 0 of each iteration (before any optimizer
  step), asserts `max|ratio - 1| < 1e-3` -- this would fail loudly if the worker's recorded logp
  ever stopped matching the learner's freshly-recomputed logp for the same (not-yet-updated)
  policy, e.g. from a masking/padding/dtype inconsistency between the two code paths. Confirmed to
  pass on every iteration of the smoke run below.
- **Outputs**: `<out-dir>/config.json` (args), `metrics.csv` (one row/iteration: returns, Phi,
  per-metric means, wins/losses/truncations, all the PPO loss/KL/entropy/clip/explained-variance
  stats, rollout/update wall time), `<out-dir>/checkpoint.pt` and `<out-dir>/iter_XXXX/
  {buildorder,buildlocation,value}_model.{npz,json,bin}` every `--export-every` iterations (the
  `.bin`s load directly into `beowulf-battle --beowulf-buildorder-model/--beowulf-buildlocation-
  model`, confirmed with a short game and no load warnings).

### Evaluation & diagnostics

- `--eval-every N --eval-episodes M --eval-modes sample runtime`: fixed-seed evaluation before the
  first and after every N-th iteration (episode k: seed `--eval-seed * 1e6 + k // 2`, seat `k % 2`,
  so every map seed is played from both seats; never trained on). One row per mode in
  `<out-dir>/eval.csv` (mean ± SE of final Phi, the AIJH opponent's Phi, the paired difference,
  country/military of both, wins, building-site stats) and per-episode arrays in
  `<out-dir>/eval_episodes/*.npz` (final metrics of both players, per-type action counts) for
  offline analysis, e.g. decomposing Phi per metric. Evaluation is deterministic (same seeds ->
  same numbers), 60 episodes give SE ~2.5 Phi at 50k GF.
- `--eval-only <model dir>...` scores exported `iter_XXXX/` directories (or any dir with
  `buildorder_model.npz`/`buildlocation_model.npz`) and exits.
- `s25py.StepResult` exposes the PPO player's cumulative building-site counters
  (`buildingSitesQueued/Added/Failed/Unconnectable`, from `PpoPlayer::BuildingSiteStats`) and the
  first opponent's final metrics (`opponent_metrics`, only at episode end); `metrics.csv` logs the
  site stats, `mean_bo_steps` and `noop_rate`, `type_counts.csv` the mean chosen BuildOrder class
  counts per episode.
- `--failed-site-penalty` (reward per failed/unconnectable site) and `--decision-interval` (BuildOrder
  interval in GF; must match `beowulf-battle --beowulf-decision-interval` at runtime) exist for
  experiments, both off/default by default.
- Run with the interpreter `s25py` was built for (`UV_PYTHON=3.10 ./train_ppo.py ...` if uv would
  otherwise pick a newer Python): otherwise `import s25py` silently resolves to the `extras/s25py/`
  source dir as a namespace package; the worker now raises a clear error in that case.

### Findings from run1 (50 iters x 20 episodes, AWR v3 init, lambda 0.95 per decision)

- Did not learn: final Phi flat (-40 ± 5 in training, eval of `iter_0001/0025/0050` at 50k GF:
  -40/-42/-42 sampled, -72/-89/-84 greedy; AIJH opponent ~0), `kl_ref` and both entropies rising.
  The only "learned" behaviour was queueing more building sites (683 -> 1143 per episode).
- **~85-90 % of queued sites failed** (`SetBuildingSiteFailed`, all of them military buildings
  next to another military building, `GameWorld::IsMilitaryBuildingNearNode`): BuildLocation
  candidates only checked BQ, so the argmax/likely candidate was retried every interval. Fixed in
  `GameObserver::BuildLocations` (military candidates near a military building are dropped *after*
  the global features are computed, so the features stay identical to what the bundled models
  were trained with; also affects in-game Beowulf and replay-data-extraction, where the label was
  valid anyway). `PpoPlayer` also didn't filter candidates near pending sites like
  `Beowulf::SelectBuildLocation` does (fixed).
- ~30-40 % of added sites were demolished as unconnectable: `ConnectBuildingSite`'s `isBlocked`
  blocked every tile within distance 2 of *any* site queued in the last 500 GF, even after it had
  been placed (24/25 would have been connectable). Now only sites not yet in the world block
  (`Beowulf.cpp` and `PpoPlayer.cpp`).
- Fixing the failures alone didn't improve Phi (AWR v3 still -45 sampled): Beowulf is behind AIJH on
  every metric, most of all military (88 vs. 140 soldiers) and the farm/well/mill/brewery chain
  (~0.4 farms per episode, zero beer, hence few weapons/coins).

### run2 (after the fixes above)

`--episodes-per-iter 40 --lr-policy 1e-4 --ent-coef 0 --kl-coef 0.005 --target-kl 0.02`, game-time
lambda 0.995, AWR v3 init, 100 iterations (~35 s each + evals). Fixed-seed eval (60 episodes,
50k GF, AIJH Hard opponent at Phi ~0):

| iteration | sample | sample_type | runtime | military (sample) |
|---|---|---|---|---|
| 0 (AWR v3) | -44.8 ± 2.2 | -44.6 ± 2.5 | -79.0 ± 2.4 | 88 |
| 30 | -31.9 ± 2.3 | | -45.5 ± 2.2 | 104 |
| 100 | -33.1 ± 2.3 | -28.5 ± 1.8 | -42.0 ± 2.3 | 117 (AIJH ~137) |

Learns now (entropy falls instead of rising, explained variance 0.7 -> 0.98) but plateaus around
-31 after ~30 iterations with `kl_ref` reaching 0.33 -- still far from parity. `approx_kl` stays
~0.002 (well below `target_kl`), so the policy step size isn't the limit; the next candidates are
the KL anchor, the farm/food chain (~zero farms, see above), and the reward weights.

Real-runtime check (`analysis/benchmark.py --count 24 --max-gf 100000 --seed-start 5000`, vs AIJH,
Beowulf/AIJH at 50k -> 100k GF; outputs under `.tmp/benchmarks/ch3_*`):

| models, temperature | country | military | weapons | productivity | losses |
|---|---|---|---|---|---|
| AWR v3, T=0 | 1654/2070 -> 2461/4181 | 96/140 -> 131/288 | 8 -> 28 | 75 -> 71 | 0 |
| AWR v3, T=1 | 1492/2091 -> 2303/4243 | 90/137 -> 129/285 | 11 -> 27 | 70 -> 68 | 0 |
| PPO run2 iter 100, T=0 | 1501/2089 -> 2214/4262 | 111/140 -> 148/284 | 3 -> 18 | 67 -> 53 | 3 |
| PPO run2 iter 100, T=1 | 1411/2084 -> 2004/4108 | 110/139 -> 156/293 | 2 -> 10 | 69 -> 53 | 3 |

=> run2 is **not installed**. It raises military/coins/beer (what Phi weights most) but loses
land, weapons and productivity, and is conquered in 3/24 games after 50k GF (the training horizon). T=1 isn't
better than T=0 at runtime, so the in-game default stays. Lessons: Phi at 50k GF over-rewards
military and doesn't predict 100k GF strength. Next attempts: train/evaluate at 100k GF (`--max-gf`),
reweight Phi towards country/weapons/productivity, and keep a stronger KL anchor to the AWR prior.

### Multi-map training (`full_training/`)

The bundled models only ever saw Bergruft. On some other maps they barely build: on Insel3,
BORKUM, WAIDHEIL and TheGoldenIsland Beowulf stays at ~2 buildings for 50k GF (AIJH conquers it).
The BuildOrder model's build probability there is ~0.01 per decision, from either seat and also with
rule-based locations, T=1 or economy off, so the model is out of distribution. Training on many
maps is the fix:

- `train_ppo.py --map A B ...`: the map of episode `ep` is `maps[(ep // 2) % M]`, so both seats of a
  seed play the same map. Seeds are unchanged. `--eval-maps` (default `--map`) runs
  `--eval-episodes` per map. Results are sorted by (map, seed, seat) because `pool.run` returns in
  completion order. `eval.csv` has a `map` column (per-map rows + `ALL`), there's one
  `eval_episodes/*_<map>.npz` per map and `map_metrics.csv` per iteration and map. `--device` moves
  all nets (and PPO minibatches) to cuda. `EpisodeResult.map_path`; the worker crash log is
  `seed:seat:map`.
- `common/progress_ui.py`: when stdout isn't a TTY (logs), it prints one plain line per finished
  job instead of the live table.
- Map screen (aijh vs beowulf, 50k GF, conquer). dv016rmp fails to load and sea maps are
  excluded.
- Fixed: `AIInterface::GetHeadquarter()` read the world at `GetHQPos()` even after the HQ was
  destroyed, when the position is `Invalid`. That was a segfault in Release and an assert otherwise.
  Beowulf's `EconomyManager::RunGF` calls it every GF, so every game where AIJH took Beowulf's HQ
  crashed: 21 of 252 games in the first full run's bundled benchmark (Suempfe, Wiese1, AUG, ...),
  and the Iceland1 "segfault" in the map screen. It now uses `GamePlayer::GetHQ()` (test
  `AI/GetHeadquarter_AfterHQDestroyed`). Crashed games used to be silently dropped from
  `benchmark.py` summaries, which biased scores towards the crashing AI. `summary.json` now has
  `crashed` (logs without a result JSON), and the runners decode game output with
  `errors="replace"`: a crash mid-UTF-8 character raised `UnicodeDecodeError` and aborted the whole
  benchmark. The train/held-out split is in `full_training/config.sh`;
  `run.sh`'s map check also drops maps that fail a 5k GF game.
- `full_training/run.sh` is the multi-map version of `retrain.sh` plus benchmarks of every stage
  (README "Full multi-map training"). Best-PPO selection uses only training maps
  (`summarize_run.py --best-iter`). Fresh build dirs need `share/s25rttr/RTTR` -> `data/RTTR`
  (`setup.sh` links it; normally only `cmake --install` creates it). The scripts pass the
  `$BUILD_DIR` binaries explicitly; otherwise `generate_replays.py`/`benchmark.py` auto-detect
  `build_Release`.
- Verified with `run.sh --quick` from a fresh `setup.sh` build. The untrained (warm-up-only) PPO
  export benchmarks identically to its AWR init.

### Findings from the first full multi-map run (`.tmp/full/run1`, 17 + 5 maps, conquer)

- No variant beats AIJH. Score train/holdout: bundled 0.07/0.12, IL 0.11/0.10, AWR 0.08/0.13,
  ppo_best (T=1) 0.12/0.10, ppo_final 0.09/0.18. 95 % CI ~ +-0.04 (train, 204 games) / +-0.08
  (holdout, 60 games), i.e. the differences between the trained variants are mostly noise.
  ppo_best and ppo_final were the same iteration (200); T=1 vs. T=0 made no clear difference, so
  sampling in-game wasn't pursued further.
- PPO barely moved: `mean_final_phi` flat (~ -15) over 200 iterations, `approx_kl` ~ 0, while
  `kl_ref` rose to 0.49, `entropy_bo` fell 0.83 -> 0.52 and the NoOp rate rose 0.77 -> 0.85. 17
  maps x 64 episodes per iteration spread the signal too thin.
- **Conquer3_4 artifact**: with `conquer` a player owning 3/4 of the land of all undefeated players
  wins. Early on both own only their HQ land, so if AIJH places its first military buildings faster
  the game ends after 8-10k GF (77 of 264 bundled games ended before 25k GF). Beowulf wasn't short of
  boards/stones there: it either built no military building at all or queued several
  watchtowers/fortresses at once (TheGoldenIsland seed 5001: 5 watchtower + 3 fortress sites, none
  finished at 7.8k GF), while AIJH starts with 1-4 barracks/guardhouses.
- **Survivorship bias**: the checkpoint ratios in `summary.json`/`report.md` (`country ratio@100k`
  etc.) only average the games that reached that GF, i.e. the ones Beowulf survived.
  `summarize_run.py` now also reports `early` (games decided before 25 % of the GF limit),
  `games@<last checkpoint>` and `country ratio@end` (land ratio at the end of *every* game).
- Changes for run2: `ExpansionGuard` (cheap military building first, see the top-level AGENTS.md;
  A/B with the bundled models, conquer, 8 games x 30k GF on TheGoldenIsland/WAIDHEIL/BORKUM/Bergruft:
  games decided before 10k GF 18/24 -> 0/24, mean loss GF ~9.5k -> ~23k), objective `domination`
  (TotalDomination, no 3/4 shortcut), only 6 training (Bergruft, Yy, DUELL, EISBERGE, Vulkan2,
  STEFFEN5) + 2 held-out maps (Eigen2, Suempfe) with 24 replays/benchmark games per map, and a
  `flock` in `run.sh` (two drivers on run1 at once had corrupted a benchmark).

### Findings from run2 (`.tmp/full/run2`, 6 + 2 maps, domination, ExpansionGuard)

- `early` = 0 for every variant: the guard + `domination` removed the early-end artifact. Almost
  all games run into the 100k GF limit; W = 0 everywhere, the score is the timeout land lead.
- Score train/holdout: bundled 0.15/0.21, IL 0.19/0.17, AWR 0.22/0.23, ppo_best (T=1) 0.09/0.08,
  ppo_final 0.09/0.06 (SE ~ 0.03 train). AWR vs. bundled isn't significant; PPO is significantly
  *worse* (land ratio@end 0.65 -> 0.53).
- PPO drifted without improving: `mean_return` 9.7 -> 6.4, final country 1800 -> 1245, phi flat,
  `approx_kl` ~ 0.002, `entropy_bo` 0.87 -> 0.47, NoOp 0.76 -> 0.86. Reasons: phi is dominated by
  `military` (weight 3.0 vs. country 0.05), which Beowulf can't raise (see below), so the signal is
  noise; 20-30 % of placements end as unconnectable sites (`failed_site_penalty` = 0, rising during
  training); `ppo_best` is chosen by runtime phi and picked the iteration that's worst on land.
- **Main gap is the soldier supply, not the build-order ranking.** Beowulf's `military` stays at
  its start value (~50) for the whole game, while AIJH goes to ~170. Recruiting needs beer + weapons:
  at game end Beowulf has 0.3 breweries, 1 well and 0.7 armories (AIJH 0.9 / 5.5 / 2.1) and has
  brewed ~1-5 beer (AIJH ~42). Instead it builds ~19 barracks (AIJH 8), already in run1, so it isn't
  caused by the guard. Games where Beowulf has a brewery: military 76 vs. 48, land ratio 0.72 vs. 0.60.
- Cause: the runtime takes the argmax type. AIJH's labels are 17 % barracks but only 0.24 %
  brewery / 1.4 % well / 0.8 % armory, so one-off essential buildings are never top-1. Sampling
  doesn't fix it: AWR with `--beowulf-temperature` 0.5 / 1.0 (`.tmp/full/run2_extra`) gives score
  0.18 / 0.16, military 49 / 54, breweries 0.23 / 0.39, i.e. fewer barracks but no stronger
  economy.
- `military` is a *rank-weighted* soldier count (private 1 ... general 5). The soldier counts are
  close (Beowulf ~37-44, AIJH ~63); most of the gap is rank: AIJH ends with ~26 generals, Beowulf ~2
  (coins 11 vs. 41, mints 0.5 vs. 1.4).
- `SupplyGuard` A/B (run2 AWR models, same seeds, `.tmp/full/run2_extra/bench/awr_supply{,2}`): beer
  chain only -> beer stock 2 -> 11, privates 34 -> 42, military 47 -> 52; plus gold mine/mint/coal ->
  military 64, coins 21, generals 3.8, games lost 9 % -> 7 %. Score (0.22) and land ratio (0.68 ->
  0.70) unchanged within noise. The remaining rank gap is structural: Beowulf garrisons mostly
  2-soldier barracks (~19 vs. AIJH's 8, but few watchtowers/fortresses), so few soldiers get promoted.

### Changes for run3

- `SupplyGuard` (see the top-level AGENTS.md), in `Beowulf` and `PpoPlayer`; `--beowulf-supply-guard`.
- PPO reward: own `PPO_METRIC_WEIGHTS` (`country=3.0 territory_resources=0.02 military=1.0`; AWR keeps
  `METRIC_WEIGHTS`) and `--failed-site-penalty 0.1`.
- `ppo_best` = highest runtime-mode land ratio (country / AIJH country) on the training maps instead of
  `phi_diff`; on run2 this picks iteration 10 (0.52) instead of 200 (0.39). The runtime land ratio fell
  almost monotonically over run2's PPO (0.56 at iteration 0).

**Verified** (smoke run, `--iterations 3 --episodes-per-iter 4 --workers 4 --max-gf 8000
--value-warmup-iters 1`): completes end-to-end, sanity check passes every iteration,
`iter_0001`'s (warm-up-only, no policy update yet) exported `buildorder_model.bin`/
`buildlocation_model.bin` are byte-identical (`md5sum`) to the `--init-*` models, `--resume
<checkpoint.pt> --iterations 4` correctly continues at iteration 4, and `iter_0003`'s exported
models load into `beowulf-battle` without warnings. Not yet run for a real (100-iteration)
training session -- no win-rate/benchmark numbers for chapter 3 yet.

**Design risks / deviations from the original sketch, flagged rather than silently resolved**:
- **No self-play league.** The design doc said "self-play: league of older checkpoints + AIJH, not
  a single fixed opponent"; the implementation only plays against AIJH. A fixed opponent means the
  policy can in principle overfit to AIJH's specific (rule-based, deterministic-ish) strategy
  rather than learning something more generally robust; adding older-checkpoint opponents to the
  pool is natural follow-up work (`--init-buildorder`/`--init-buildlocation` style loading already
  makes a given checkpoint easy to reload into a worker, just not wired up as an opponent yet).
- **No exploration-temperature knob.** `Beowulf::SetExplorationTemperature()`/`--beowulf-
  temperature` (used to diversify chapter-2's AWR dataset) has no equivalent here; action
  diversity during rollouts comes only from sampling the categorical policy itself. This is
  standard for on-policy PPO (unlike AWR's offline dataset, PPO's own stochastic policy *is* the
  exploration mechanism) but is worth flagging as a deliberate simplification, not an oversight.
- **KL-to-reference compares against the single initial policy for the whole run**, not a moving/
  decaying reference -- intentional per the design doc, but means `kl_coef` effectively caps how
  far the policy can ever drift from the AWR-v3 baseline, for the life of one `train_ppo.py` run
  (a fresh run, or a deliberately-lowered `kl_coef` after enough iterations, would be needed to
  move further).

