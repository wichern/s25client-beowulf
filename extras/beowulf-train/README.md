# beowulf-train

Imitation-learning training for the **Beowulf build-location model**. It learns, from
human/AI replays, which build location a player picks among the candidate locations that
the game offers for a given building type.

The datasets are produced by the `replay-sim` tool (see `extras/replay-sim`). This project
trains a small neural network on them and exports its weights in a format that a C++
inference module in `libs/s25main/ai/beowulf` can load.

## How it works

### The learning problem
Each build decision is a **ranking over a variable-length candidate set**, not a fixed
classification. For one decision the game provides:

- a **global** feature vector `G` (game phase, map size, inventory, ...),
- a list of **candidate** locations, each with `F` features (distances to HQ / consumers /
  warehouses, available resources, territory/enemy stats, ...),
- the index of the candidate that was actually built (the label).

All features are already normalized on the C++ side (`GameObserver::Normalize`), so no extra
preprocessing is needed here — training uses exactly the values the game produces at runtime.

### Model
A permutation-invariant **candidate scorer** (`model.py`): a shared MLP scores each candidate
from `[global ‖ candidate]`. Padded candidates are masked to `-inf`, then a softmax over the
valid candidates turns scores into a distribution. Training minimizes cross-entropy against
the chosen candidate.

```
score_c = MLP( global ‖ candidate_c )      for c in valid candidates
loss    = CrossEntropy( softmax(scores), chosen )
```

An optional building-type embedding can be enabled (`--building-embed`), but is off by default
because the candidate features already depend on the building type.

### Files
| File | Purpose |
| --- | --- |
| `dataset.py` | Loads one or more `*.npz`/`*.json` datasets, keeps candidates ragged, builds padding masks, and validates that all files share the same feature schema. |
| `model.py` | `CandidateScorer` — the masked, permutation-invariant scoring network. |
| `train.py` | CLI training loop: replay-level train/val split, top-1/top-3 metrics, exports the best model. |
| `export.py` | `export_model` writes weights to `<prefix>.npz` + architecture to `<prefix>.json`. `numpy_forward` is a pure-numpy reference forward pass used to verify the C++ implementation. |

### Dataset layout (produced by `replay-sim`)
One `.npz` + `.json` per replay. The `.npz` contains:

| Array | Shape | Meaning |
| --- | --- | --- |
| `building_type` | `[N]` u32 | building type per sample |
| `global` | `[N, G]` f32 | global features |
| `candidates` | `[N, C_max, F]` f32 | candidate features (zero padded) |
| `valid_count` | `[N]` u32 | number of real candidates per sample |
| `chosen_candidate` | `[N]` u32 | label: index of the built candidate |

The `.json` holds `num_samples`, `global_size` (G), `candidate_feature_dim` (F),
`max_candidates` and the game settings.

## Setup

This project uses [uv](https://docs.astral.sh/uv/) for dependency management.

```bash
cd extras/beowulf-train
uv sync
```

This creates a local `.venv` and a `uv.lock` with the pinned dependencies (numpy, torch).

## Generating a dataset

Build and run `replay-sim` on one or more replays first:

```bash
# from the repo root, in a configured build directory (e.g. build_Debug)
cmake --build build_Debug --target replay-sim
./build_Debug/bin/replay-sim path/to/some.replay   # writes build_location_dataset/<name>.npz + .json
```

Run it for every replay you want to train on so that `build_location_dataset/` fills up.

## Training

```bash
cd extras/beowulf-train
uv run python train.py --data-dir ../../build_Debug/build_location_dataset --out out/model
```

The best model (by validation top-1 accuracy) is exported to `out/model.npz` and
`out/model.json`.

### Useful options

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
| `--device` | auto | `cpu` or `cuda`. Defaults to CUDA if available. |

Example smoke test on a single replay dataset, on CPU:

```bash
uv run python train.py --data-dir ../../build_Debug/build_location_dataset \
    --out out/model --epochs 5 --device cpu
```

> Note: a single replay only yields a few hundred samples, so accuracy will be low.
> Generate many replays for meaningful results, and split happens at the replay level to
> avoid leakage.

## Exported model format

`export_model` writes:

- `<prefix>.npz` — per-layer weights `W{i}` (shape `[out, in]`, PyTorch layout) and biases
  `b{i}`, plus `embed` if the building embedding is enabled.
- `<prefix>.json` — architecture: layer dims, `activation` (`relu`), `use_embed`, `embed_dim`,
  `input_order`, and a `schema_version`.

The C++ inference in `libs/s25main/ai/beowulf` computes, per layer, `y = W · x + b` with ReLU
between hidden layers — identical to `numpy_forward` in `export.py`, which is the reference
used to verify the C++ port.

### Verifying the reference forward

```bash
uv run python -c "
import numpy as np
from export import numpy_forward
d = np.load('../../build_Debug/build_location_dataset/testreplay.npz')
c = int(d['valid_count'][0])
scores = numpy_forward('out/model.npz', 'out/model.json', d['global'][0], d['candidates'][0,:c,:])
print('argmax', int(scores.argmax()), 'label', int(d['chosen_candidate'][0]))
"
```
