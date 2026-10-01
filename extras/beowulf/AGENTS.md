# beowulf — detailed notes (for agents / deep dives)

Short human-facing overview: see `README.md`. This file holds the details: learning problems,
dataset layout, all options, model formats, debugging, and open items.

Two Beowulf decisions are learned:

- **BuildLocation** — which build location a player picks among the candidate locations that
  the game offers for a given building type.
- **BuildOrder** — which building *type* a player chooses to build next, given the current
  global/economy state (a plain classification, not a ranking over candidates).

The datasets are produced by the `replay-sim` tool (see `extras/beowulf/replay-sim`), which extracts
both kinds of samples from the same replayed `SetBuildingsite` commands. A small MLP is trained
per decision and exported in a format the C++ inference in `libs/s25main/ai/beowulf` loads
(`BuildLocationModel` / `BuildOrderModel`).

## Conventions

- **Run every script from `extras/beowulf/`** (e.g. `./1_il/train_buildorder.py ...`).
  Relative defaults (`.tmp/replays/`, `.tmp/out/`, `.tmp/build_*_dataset/`) assume this cwd.
  `1_il/retrain.sh` `cd`s there itself.
- Scripts in subfolders import shared code via `from common.<module> import ...`; each script
  prepends its parent dir (`extras/beowulf`) to `sys.path`, so both `./x/y.py` and
  `uv run --script` work without installing a package.
- Numbered folders are the training *steps* in order (`1_il` → `2_awr` → `3_rl`); unnumbered
  folders are shared infrastructure used by all steps.
- Current scope is deliberately small: **one map (Bergruft, 1v1), objective `conquer`**
  (the `generate_replays.py` defaults). Widen only once the pipeline is reliable.
- `feature_names.py` hand-mirrors `GameObserver.cpp`'s feature order. Changing the observer
  also requires updating it (and retraining; the bundled `.bin` models become incompatible).

## Training pipeline

```mermaid
flowchart LR
    A["data/generate_replays.py\n(beowulf-battle self-play)"] -->|"*.replay"| B["data/generate_dataset.py\n(replay-sim)"]
    B -->|"*.npz / *.json\nbuild_location_dataset/"| C["1_il/train_buildlocation.py"]
    B -->|"*.npz / *.json\nbuild_order_dataset/"| C2["1_il/train_buildorder.py"]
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

**Candidate search** (shared by Beowulf *and* replay-sim, so the label never influences the
search space): `BuildLocations::CalculateForPlayer` searches around several **search centers**
(`GetSearchCenters`: the flags of all storehouses — HQ, warehouses, harbors — within
`WarehouseSearchRadius` 40, then all military buildings that have non-owned land within their
military radius + 1, i.e. sit at the territory border, within `BorderMilitarySearchRadius` 20).
The per-center results are merged round-robin (dedup across centers), so every center contributes
equally, until `GameObserver::MaxBuildLocationCandidates` (1024) is reached; only the selected
points get the expensive road-connectivity check. Before this, replay-sim searched around the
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
| `data/generate_dataset.py` | Wraps `replay-sim` to turn all replays in a directory into BuildLocation + BuildOrder datasets, in parallel. |
| `common/progress_ui.py` | Shared htop-style live progress display used by both `data/` scripts. |
| `common/dataset.py` | Loads `*.npz`/`*.json` datasets, keeps candidates ragged, builds padding masks, validates the feature schema. `BuildLocationDataset`, `BuildOrderDataset`. |
| `common/model.py` | `CandidateScorer` (masked, permutation-invariant scorer, BuildLocation) and `BuildOrderClassifier` (plain MLP, BuildOrder). |
| `common/export.py` | Writes `<prefix>.npz/.json/.bin`; `numpy_forward*` are the pure-numpy reference forwards mirrored by the C++ inference. |
| `common/feature_names.py` | Human-readable names for the fixed-order feature vectors (hand-mirrored from `GameObserver.cpp`). |
| `1_il/train_buildlocation.py` | Imitation-learning loop for BuildLocation: replay-level train/val split, top-1/top-3, exports best model. |
| `1_il/train_buildorder.py` | Same for the BuildOrder classifier. |
| `1_il/retrain.sh` | Full step-1 run: build tools → datasets → train both → copy `.bin` into the engine. |
| `2_awr/`, `3_rl/` | Planned steps; only a README with the plan so far. |
| `analysis/sensitivity_analysis.py` | Explains one decision via exact gradient × input (plus contrastive candidate comparison for BuildLocation). |
| `analysis/benchmark.py` | Plays N 1v1 games (default Beowulf vs. AIJH, seats alternate) via `beowulf-battle --result-json`, reports wins/losses/timeout leads, score with 95% Wilson CI, mean end stats, metrics at fixed GFs (`--checkpoints`, from the `--stats-interval` series) and end buildings per type; writes `<out-dir>/summary.json`. `--summarize-only` re-aggregates, `--keep-replays` also records replays. Ablations/model A-B: `--beowulf-buildlocation model\|rule`, `--beowulf-economy on\|off`, `--beowulf-temperature`, `--beowulf-buildorder-model`/`--beowulf-buildlocation-model <.bin>`. |
| `analysis/sweep.py` | Hyperparameter sweep: trains a grid (or `--random N` subset) over `--hidden`/`--lr`/`--batch-size` (+ `--building-embed`) in parallel into `.tmp/sweeps/<name>/<config>/`, writes `results.csv` sorted by val loss (BuildOrder) / val top1 (BuildLocation) and prints `benchmark.py` commands for the best ones. |

### Dataset layout (produced by `replay-sim`)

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
replay-sim also prints `Build location samples: X, dropped Y`. With the shared search centers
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
need to run `uv sync` to use the scripts**. Every script (`1_il/*.py`, `data/*.py`,
`analysis/*.py`) carries a `#!/usr/bin/env -S uv run --script` shebang plus inline
[PEP 723](https://peps.python.org/pep-0723/) dependency metadata, so `./1_il/train_buildlocation.py ...` alone is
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

`generate_dataset.py` runs `replay-sim` (which now prints a live progress display, similar to
`beowulf-battle`) over all replay files in a directory, in parallel (one per CPU core by default):

```bash
cmake --build build_Release --target replay-sim
cd extras/beowulf
./data/generate_dataset.py replays --jobs 4
# writes .tmp/build_location_dataset/<name>.npz + .json  and  .tmp/build_order_dataset/<name>.npz + .json  per replay
```

Same htop-style progress display as `generate_replays.py` (per-worker bars parsed from
replay-sim's own percentage, plus an overall bar); each replay's full `replay-sim` output is
written to a `<replay>.dataset.log` file next to it.

You can also invoke `replay-sim` directly for a single replay:

```bash
./build_Release/bin/replay-sim path/to/some.replay
```

Run it (or `generate_dataset.py`) for every replay you want to train on so that
`.tmp/build_location_dataset/` and `.tmp/build_order_dataset/` fill up.

## Training

```bash
cd extras/beowulf
./1_il/train_buildlocation.py --data-dir .tmp/build_location_dataset --out .tmp/out/buildlocation_model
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
./1_il/train_buildlocation.py --data-dir .tmp/build_location_dataset \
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
the food/weapons chain → now the BuildOrder default (`train_buildorder.py`, `retrain.sh`). The
BuildLocation model was not swept yet (one CPU training takes ~2 h on 230k samples).

Validation accuracy is only a proxy — benchmark the top configurations (the script prints the
commands; they load the candidate model via `--beowulf-buildorder-model`, nothing is installed)
and install the winner.

Example smoke test on a single replay dataset, on CPU:

```bash
./1_il/train_buildlocation.py --data-dir .tmp/build_location_dataset \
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
| `il_v3_h256` (BO `--hidden 256 256`, installed) | 0/20 (1 timeout) | 131k | 1659 | 81 | 34 | 11.4 | 106 | 168 |
| AIJH (reference, same games) | | | ~2080 | ~120 | ~55 | ~13 | ~140 | ~330 |

Ablations on `il_v2`: `--beowulf-buildlocation rule` → defeated at ~40k GF (the BL model matters a
lot); `--beowulf-economy off` → small effect (military 52 vs. 60).

What changed from `il_v2` to `il_v3`:
- Economy settings (tools, military, distribution, coins, troop limits) are handled by the
  rule-based `EconomyManager` (port of AIJH), previously they stayed at game defaults.
- Shared BuildLocation search centers (`CalculateForPlayer`, see "The learning problems") incl.
  mine-BQ fix; replay-sim candidate cap 1024, dropped samples ~1 %.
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
- **Build rate**: `Beowulf::TryBuildNext` places at most one building per decision interval,
  AIJH places several → probably the main reason for the lagging expansion after 20k GF
  (few military buildings/storehouses). Candidate for the next step (e.g. repeat the decision
  while p(build) is high, or learn the count per interval).
- **No attacks**: Beowulf has no attack logic (AIJH `TryToAttack`), so it can only lose or time
  out; "wins" require a rule-based or learned attack module.
- AIJH's demolition of useless sawmills/other idle buildings is not ported (only
  `HandleNoMoreResources`).
- BuildLocation hyperparameters not swept yet; the dropped ~1 % samples (mostly Barracks,
  Guardhouse, Quarry, Farm) were not examined further.
- Only 100 of the ~400 generated replays are in the dataset (runtime/disk: ~12 GB npz).
- Demolition is rule-based, not learned: `Beowulf::HandleNoMoreResources` on
  `BuildingNote::NoRessources` (mirrors AIJH, keeps woodcutters supported by a forester, removes a
  dead-end flag together with the building).

Done in step 1: win-rate benchmark incl. per-GF metrics and ablations, count normalization,
hyperparameter sweep (BuildOrder), military/economy features, shared search centers,
rule-based economy settings.

Later (see `2_awr/README.md`, `3_rl/README.md`, `extras/beowulf/replay-sim/rl-discussion.md`):
- AWR with dense economic metrics (land, produced boards/stones/food, mined ore, weapons,
  soldiers, open-site backlog) instead of win/loss; metrics, return/advantage definition and
  implementation steps are in `2_awr/README.md`. Needs games that differ in *policy*, not just
  seed (Beowulf vs. AIJH, Beowulf with sampling temperature).
- RL: PPO fine-tuning of the IL policies via self-play with potential-based reward shaping.
- Further agents (Military/Expansion/Attack, Strategic Manager); roads stay algorithmic.
