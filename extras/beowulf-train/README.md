# beowulf-train

Imitation-learning training for two Beowulf decisions:

- **BuildLocation** — which build location a player picks among the candidate locations that
  the game offers for a given building type.
- **BuildOrder** — which building *type* a player chooses to build next, given the current
  global/economy state (a plain classification, not a ranking over candidates).

The datasets are produced by the `replay-sim` tool (see `extras/replay-sim`), which extracts
both kinds of samples from the same replayed `SetBuildingsite` commands. This project trains a
small neural network for each decision and exports its weights in a format that a C++
inference module in `libs/s25main/ai/beowulf` can load (`BuildLocationModel` /
`BuildOrderModel`).

## TL;DR

```bash
cd extras/beowulf-train
# (optional) uv sync — not required to run anything, see "Setup" below

# 1) Generate self-play replays for a fixed 1v1 map, then turn them into datasets
# (prefer a Release build: ai-battle/replay-sim are single-threaded per game/replay)
cmake --build ../../build_Release --target ai-battle replay-sim
./generate_replays.py --count 100 --out-dir replays   # -> replays/replay_0000.replay, ...
./generate_dataset.py replays
# -> build_location_dataset/<name>.{npz,json}  (BuildLocation samples)
# -> build_order_dataset/<name>.{npz,json}     (BuildOrder samples)

# 2) Train (quick CPU smoke test on whatever you have in build_location_dataset/)
./train.py --data-dir ../../build_Release/build_location_dataset \
    --out out/model --epochs 5 --device cpu
# -> out/model.npz + out/model.json (inspection/Python) + out/model.bin (loaded by the engine)

# 2b) Same for the build-order model
./train_buildorder.py --data-dir ../../build_Release/build_order_dataset \
    --out out/buildorder_model --epochs 5 --device cpu
# -> out/buildorder_model.npz/.json/.bin

# 3) Copy the exported models where the engine auto-loads them from, no code changes needed:
cp out/model.bin ../../libs/s25main/ai/beowulf/model.bin
cp out/buildorder_model.bin ../../libs/s25main/ai/beowulf/buildorder_model.bin

# 4) Try it out: Beowulf (using the new models) vs. the rule-based AIJH bot it was trained to imitate
../../build_Release/bin/ai-battle --map "<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd" \
    --ai beowulf --ai aijh --maxGF 50000
```

See below for details on the learning problem, the dataset layout, and all `train.py` options.

## Training pipeline

```mermaid
flowchart LR
    A["generate_replays.py\n(ai-battle self-play)"] -->|"*.replay"| B["generate_dataset.py\n(replay-sim)"]
    B -->|"*.npz / *.json\nbuild_location_dataset/"| C["train.py"]
    B -->|"*.npz / *.json\nbuild_order_dataset/"| C2["train_buildorder.py"]
    C -->|"per-epoch metrics\n+ live loss/accuracy plot"| D["out/model.{npz,json,bin}\n(best val top1 so far)"]
    C2 -->|"per-epoch metrics\n+ live loss/accuracy plot"| D2["out/buildorder_model.{npz,json,bin}\n(best val top1 so far)"]
    D -->|"cp model.bin"| E["libs/s25main/ai/beowulf/model.bin"]
    D2 -->|"cp buildorder_model.bin"| E2["libs/s25main/ai/beowulf/buildorder_model.bin"]
    E -->|"loaded by Beowulf::RunGF"| F["ai-battle / game\n(--ai beowulf, e.g. vs --ai aijh)"]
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
`G` (game phase, inventory, existing building counts per type, and territory stats — available
raw resources, available build locations per `BuildingQuality`, distance to the nearest enemy),
which building *type* did the player choose to build next? There is no candidate set here — the
label is simply the `BuildingType` that was built.

All features are already normalized on the C++ side (`GameObserver::Normalize`), so no extra
preprocessing is needed here — training uses exactly the values the game produces at runtime.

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
| File | Purpose |
| --- | --- |
| `generate_replays.py` | Wraps `ai-battle` to record self-play replays in parallel (one per CPU core by default). |
| `generate_dataset.py` | Wraps `replay-sim` to turn all replays in a directory into datasets (both BuildLocation and BuildOrder), in parallel. |
| `progress_ui.py` | Shared htop-style live progress display (per-worker + overall bars) used by both scripts above. |
| `dataset.py` | Loads one or more `*.npz`/`*.json` datasets, keeps candidates ragged, builds padding masks, and validates that all files share the same feature schema. Provides both `BuildLocationDataset` and `BuildOrderDataset`. |
| `model.py` | `CandidateScorer` — the masked, permutation-invariant scoring network for BuildLocation. `BuildOrderClassifier` — the plain MLP classifier for BuildOrder. |
| `train.py` | CLI training loop for BuildLocation: replay-level train/val split, top-1/top-3 metrics, exports the best model. |
| `train_buildorder.py` | Same training-loop structure as `train.py`, adapted for the BuildOrder classification task. |
| `export.py` | `export_model`/`export_buildorder_model` write weights to `<prefix>.npz` (+ `<prefix>.json` architecture, `<prefix>.bin` for the C++ engine). `numpy_forward`/`numpy_forward_buildorder` are pure-numpy reference forward passes used to verify the C++ implementation. |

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
`max_candidates` and the game settings.

**BuildOrder** — one `.npz` + `.json` per replay in `build_order_dataset/`, one sample per
`SetBuildingsite` command (any building type):

| Array | Shape | Meaning |
| --- | --- | --- |
| `global` | `[N, G]` f32 | global/economy state at the decision point |
| `chosen_building` | `[N]` u32 | label: `BuildingType` enum value that was built |

The `.json` holds `num_samples`, `global_size` (G) and the game settings.

## Setup

This project uses [uv](https://docs.astral.sh/uv/) for dependency management, but **you do not
need to run `uv sync` to use the scripts**. Every script (`train.py`, `train_buildorder.py`, `generate_dataset.py`,
`generate_replays.py`) carries a `#!/usr/bin/env -S uv run --script` shebang plus inline
[PEP 723](https://peps.python.org/pep-0723/) dependency metadata, so `./train.py ...` alone is
enough: `uv` transparently resolves/caches an ephemeral environment for that script's own
dependency list on first run.

`uv sync` is still worth running once if you want:

```bash
cd extras/beowulf-train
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

`generate_replays.py` wraps the `ai-battle` binary to produce self-play replays. It currently
focuses on a single, fixed 1v1 map (two rule-based AIJH bots), since that is what the build
order fallback in `Beowulf::TryBuildNext` currently imitates. Each game only uses a single CPU
core, so games are run in parallel (default: one per core) to use the whole machine; prefer
building `ai-battle` in `build_Release` (auto-detected, before `build_Debug`) since it runs
substantially faster than a debug build:

```bash
cmake --build build_Release --target ai-battle
cd extras/beowulf-train
./generate_replays.py --count 20 --out-dir replays
```

Useful options: `--count` (number of games), `--jobs`/`-j` (parallel games, default: CPU core
count), `--max-gf` (cap per game, default `100000`), `--seed-start` (deterministic, incrementing
seeds instead of random ones), `--map`/`--ai` to override the map or AI types, `--skip-existing`
to resume an interrupted batch. Since concurrent games can't share a single live progress
display, the script instead shows an htop-style overview built with the
[`textual`](https://textual.textualize.io/) package (one progress bar per worker slot, parsed
from each game's current GF, plus one overall progress bar); each game's full `ai-battle`
output is additionally written to a `.log` file next to its replay for later inspection. Run
`./generate_replays.py --help` for the full list.

### 2. Turn replays into a dataset

`generate_dataset.py` runs `replay-sim` (which now prints a live progress display, similar to
`ai-battle`) over all replay files in a directory, in parallel (one per CPU core by default):

```bash
cmake --build build_Release --target replay-sim
cd extras/beowulf-train
./generate_dataset.py replays --jobs 4
# writes build_location_dataset/<name>.npz + .json  and  build_order_dataset/<name>.npz + .json  per replay
```

Same htop-style progress display as `generate_replays.py` (per-worker bars parsed from
replay-sim's own percentage, plus an overall bar); each replay's full `replay-sim` output is
written to a `<replay>.dataset.log` file next to it.

You can also invoke `replay-sim` directly for a single replay:

```bash
./build_Release/bin/replay-sim path/to/some.replay
```

Run it (or `generate_dataset.py`) for every replay you want to train on so that
`build_location_dataset/` and `build_order_dataset/` fill up.

## Training

```bash
cd extras/beowulf-train
./train.py --data-dir ../../build_Release/build_location_dataset --out out/model
```

The best model (by validation top-1 accuracy) is exported to `out/model.npz`,
`out/model.json`, and `out/model.bin` (the format loaded by the C++ engine, see below).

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
sample level instead. `train.py` always tracks and exports the model from the epoch with the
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
| `--out` | `out/model` | Output prefix for the exported model. |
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
./train.py --data-dir ../../build_Release/build_location_dataset \
    --out out/model --epochs 50 --batch-size 64 --lr 1e-3 --hidden 128 128
```

Then look at the printed per-epoch metrics and adjust epochs/hidden size/lr from there.

Example smoke test on a single replay dataset, on CPU:

```bash
./train.py --data-dir ../../build_Release/build_location_dataset \
    --out out/model --epochs 5 --device cpu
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

- BuildLocation from `libs/s25main/ai/beowulf/model.bin`
- BuildOrder from `libs/s25main/ai/beowulf/buildorder_model.bin`

(both paths resolved relative to the source tree via `RttrConfig::GetSourceDir()`):

```bash
cp out/model.bin ../../libs/s25main/ai/beowulf/model.bin
cp out/buildorder_model.bin ../../libs/s25main/ai/beowulf/buildorder_model.bin
```

Then select it as a player with `--ai beowulf` (as opposed to `--ai aijh`, the rule-based bot it
was trained to imitate) to pit it against AIJH or another Beowulf instance:

```bash
../../build_Release/bin/ai-battle --map "<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd" \
    --ai beowulf --ai aijh --maxGF 50000
```

If either file doesn't exist (or is incompatible), the AI silently falls back to its rule-based
heuristic for that decision — first reachable candidate for BuildLocation (see
`Beowulf::GetDefaultBuildLocationModelPath()`), fixed `EconomyBuildOrder` array for BuildOrder
(see `Beowulf::GetDefaultBuildOrderModelPath()`). You can still load a different model
explicitly at runtime (e.g. in tests, or to A/B-test two models) via:

```cpp
beowulf_ai->LoadBuildLocationModel("path/to/some_other_model.bin");
beowulf_ai->LoadBuildOrderModel("path/to/some_other_buildorder_model.bin");
```

Once loaded, `Beowulf::TryBuildNext` ranks building types by the BuildOrder model's scores
(instead of iterating the fixed `EconomyBuildOrder` array) and `SelectBuildLocation` scores
candidates with the BuildLocation model instead of the rule-based fallback.
`LoadBuildLocationModel`/`LoadBuildOrderModel` return `false` and leave the respective fallback
in place if the file is missing or its architecture/dimensions don't match what the running
game produces.

### Verifying the reference forward

```bash
uv run python -c "
import numpy as np
from export import numpy_forward
d = np.load('../../build_Release/build_location_dataset/testreplay.npz')
c = int(d['valid_count'][0])
scores = numpy_forward('out/model.npz', 'out/model.json', d['global'][0], d['candidates'][0,:c,:])
print('argmax', int(scores.argmax()), 'label', int(d['chosen_candidate'][0]))
"
```

Same idea for the build-order model:

```bash
uv run python -c "
import numpy as np
from export import numpy_forward_buildorder
d = np.load('../../build_Release/build_order_dataset/testreplay.npz')
scores = numpy_forward_buildorder('out/buildorder_model.npz', 'out/buildorder_model.json', d['global'][0])
print('argmax', int(scores.argmax()), 'label', int(d['chosen_building'][0]))
"
```

