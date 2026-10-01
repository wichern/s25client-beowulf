#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.9"
# dependencies = [
#     "numpy",
# ]
# ///
"""Sensitivity analysis for the BuildOrder and BuildLocation models.

Answers "which input features contributed most to this decision?" by computing the *exact*
analytic gradient of a model's output score w.r.t. its input features (via manual backprop
through the small ReLU-MLP, mirroring the forward pass in export.py/numpy_forward*), then
reporting each feature's "gradient x input" contribution (the standard, cheap saliency measure:
a first-order local linearization of how much moving that input towards zero would change the
score). Feature names come from feature_names.py, which mirrors the fixed layout produced by
GameObserver.cpp.

Both decisions are covered:

- BuildOrder: picks a single sample from a build_order_dataset/*.npz file (or a JSON file with a
  raw "global" array) and explains the model's top-ranked building type (and, if different, the
  actually-chosen one from the replay).
- BuildLocation: picks a single sample from a build_location_dataset/*.npz file and explains the
  model's top-ranked candidate location for that building type. Optionally contrasts it against
  another candidate (e.g. the one the replay actually chose) to show which features drove the
  model towards one location over the other.

Examples:
    ./analysis/sensitivity_analysis.py buildorder --model out/buildorder_model \\
        --dataset ../../build_Release/build_order_dataset/replay_0000.npz --sample 0

    ./analysis/sensitivity_analysis.py buildlocation --model out/buildlocation_model \\
        --dataset ../../build_Release/build_location_dataset/replay_0000.npz --sample 0 \\
        --compare-to-chosen
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import List, Optional, Tuple

import numpy as np

# Scripts live in subfolders; make the shared `common` package importable when run directly.
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from common import feature_names as fn


# --------------------------------------------------------------------------------------------
# Generic MLP forward/backward (mirrors export.py's numpy_forward / numpy_forward_buildorder:
# y = W @ x + b per layer, ReLU between hidden layers, no activation after the last layer).
# --------------------------------------------------------------------------------------------

class MlpWeights:
    def __init__(self, npz_path: str, json_path: str):
        data = np.load(npz_path)
        with open(json_path) as f:
            self.meta = json.load(f)
        n = self.meta["num_layers"]
        self.weights = [data[f"W{i}"].astype(np.float64) for i in range(n)]  # [out, in]
        self.biases = [data[f"b{i}"].astype(np.float64) for i in range(n)]
        self.embed = data["embed"].astype(np.float64) if self.meta.get("use_embed") else None


def forward_with_cache(mlp: MlpWeights, x: np.ndarray) -> Tuple[np.ndarray, List[np.ndarray]]:
    """Forward pass for ONE sample; returns the final output and the list of layer *inputs*
    (activations, including x itself) needed to backprop through each linear layer."""
    activations = [x.astype(np.float64)]
    z = x.astype(np.float64)
    n = len(mlp.weights)
    for i in range(n):
        z = mlp.weights[i] @ z + mlp.biases[i]
        if i < n - 1:
            z = np.maximum(z, 0.0)
        activations.append(z)
    return activations[-1], activations


def backward(mlp: MlpWeights, activations: List[np.ndarray], output_index: int) -> np.ndarray:
    """d(output[output_index]) / d(input), computed by exact manual backprop (no finite
    differences): one-hot seed at the output, then per layer dL/da_prev = W.T @ dL/dz, with the
    ReLU derivative (1 if the *post-activation* value is > 0, else 0) applied for hidden layers."""
    n = len(mlp.weights)
    grad = np.zeros_like(activations[-1])
    grad[output_index] = 1.0
    for i in range(n - 1, -1, -1):
        if i < n - 1:
            # activations[i + 1] is the post-ReLU output of this layer.
            grad = grad * (activations[i + 1] > 0)
        grad = mlp.weights[i].T @ grad
    return grad


def top_contributions(names: List[str], x: np.ndarray, grad: np.ndarray, top: int) -> List[Tuple[str, float, float, float]]:
    """Returns (name, value, gradient, contribution=grad*value), sorted by |contribution| desc."""
    contrib = grad * x
    order = np.argsort(-np.abs(contrib))[:top]
    return [(names[i], float(x[i]), float(grad[i]), float(contrib[i])) for i in order]


def print_contributions(rows: List[Tuple[str, float, float, float]]) -> None:
    print(f"  {'feature':<45} {'value':>10} {'gradient':>12} {'contribution':>14}")
    for name, value, grad, contrib in rows:
        print(f"  {name:<45} {value:>10.4f} {grad:>12.4f} {contrib:>14.5f}")


# --------------------------------------------------------------------------------------------
# BuildOrder
# --------------------------------------------------------------------------------------------

def load_buildorder_sample(dataset_path: str, sample: int) -> Tuple[np.ndarray, Optional[int]]:
    data = np.load(dataset_path)
    global_feats = data["global"][sample].astype(np.float64)
    chosen = int(data["chosen_building"][sample]) if "chosen_building" in data else None
    return global_feats, chosen


def run_buildorder(args: argparse.Namespace) -> int:
    mlp = MlpWeights(args.model + ".npz", args.model + ".json")
    names = fn.build_order_global_feature_names()
    if len(names) != mlp.meta["global_dim"]:
        print(f"warning: feature_names.py has {len(names)} BuildOrder names but the model expects "
              f"global_dim={mlp.meta['global_dim']} -- feature_names.py is likely out of sync with "
              "GameObserver.cpp; names below may be misaligned.", file=sys.stderr)

    global_feats, chosen = load_buildorder_sample(args.dataset, args.sample)
    scores, activations = forward_with_cache(mlp, global_feats)
    num_types = len(scores)
    building_names = fn.BUILD_ORDER_CLASSES[:num_types] if num_types <= len(fn.BUILD_ORDER_CLASSES) else \
        [str(i) for i in range(num_types)]

    ranked = np.argsort(-scores)
    print(f"Sample {args.sample} from {args.dataset}")
    print(f"Top {min(args.top, num_types)} ranked building types (model scores):")
    for rank, bt in enumerate(ranked[:args.top]):
        marker = " <- replay's actual choice" if chosen is not None and bt == chosen else ""
        print(f"  #{rank + 1:<2} {building_names[bt]:<16} score={scores[bt]:.4f}{marker}")

    top_type = int(ranked[0])
    print(f"\nWhy the model ranked '{building_names[top_type]}' #1 "
          f"(top {args.top} contributing features, by |gradient x input|):")
    grad = backward(mlp, activations, top_type)
    print_contributions(top_contributions(names, global_feats, grad, args.top))

    if chosen is not None and chosen != top_type:
        print(f"\nFor comparison, why the model scored the replay's actual choice "
              f"'{building_names[chosen]}' the way it did:")
        grad_chosen = backward(mlp, activations, chosen)
        print_contributions(top_contributions(names, global_feats, grad_chosen, args.top))
        print(f"\n(score gap: {building_names[top_type]}={scores[top_type]:.4f} vs. "
              f"{building_names[chosen]}={scores[chosen]:.4f})")

    return 0


# --------------------------------------------------------------------------------------------
# BuildLocation
# --------------------------------------------------------------------------------------------

def load_buildlocation_sample(dataset_path: str, sample: int):
    data = np.load(dataset_path)
    global_feats = data["global"][sample].astype(np.float64)
    valid_count = int(data["valid_count"][sample])
    candidates = data["candidates"][sample, :valid_count, :].astype(np.float64)
    building_type = int(data["building_type"][sample])
    chosen = int(data["chosen_candidate"][sample])
    chosen = chosen if 0 <= chosen < valid_count else None
    return global_feats, candidates, building_type, chosen





def run_buildlocation(args: argparse.Namespace) -> int:
    mlp = MlpWeights(args.model + ".npz", args.model + ".json")
    global_names = fn.build_location_global_feature_names()
    candidate_names = fn.build_location_candidate_feature_names()
    if len(global_names) != mlp.meta["global_dim"] or len(candidate_names) != mlp.meta["candidate_dim"]:
        print(f"warning: feature_names.py has {len(global_names)}+{len(candidate_names)} "
              f"BuildLocation names but the model expects global_dim={mlp.meta['global_dim']}+"
              f"candidate_dim={mlp.meta['candidate_dim']} -- feature_names.py is likely out of "
              "sync with GameObserver.cpp; names below may be misaligned.", file=sys.stderr)
    global_feats, candidates, building_type, chosen = load_buildlocation_sample(args.dataset, args.sample)
    num_candidates = candidates.shape[0]
    if num_candidates == 0:
        print("error: sample has no valid candidates", file=sys.stderr)
        return 1

    names = global_names + candidate_names
    embed_vec = None
    if mlp.meta.get("use_embed"):
        embed_vec = mlp.embed[building_type]
        # Embed dims aren't raw observation features (they're a learned lookup table row for
        # this building type), but they do influence the score, so they're still reported --
        # just under an opaque, non-actionable "embed" name.
        names = names + [f"building_embed[{i}]" for i in range(embed_vec.shape[0])]

    scores = np.empty(num_candidates)
    activations_per_candidate: List[List[np.ndarray]] = []
    inputs_per_candidate: List[np.ndarray] = []
    for c in range(num_candidates):
        parts = [global_feats, candidates[c]] + ([embed_vec] if embed_vec is not None else [])
        x = np.concatenate(parts)
        score, activations = forward_with_cache(mlp, x)
        scores[c] = score[0]
        activations_per_candidate.append(activations)
        inputs_per_candidate.append(x)

    ranked = np.argsort(-scores)
    building_name = (fn.ALL_BUILDING_TYPES[building_type]
                     if building_type < len(fn.ALL_BUILDING_TYPES) else str(building_type))
    print(f"Sample {args.sample} from {args.dataset} (building type: {building_name}, "
          f"{num_candidates} candidate location(s))")
    print(f"Top {min(args.top, num_candidates)} ranked candidates (model scores):")
    for rank, c in enumerate(ranked[:args.top]):
        marker = " <- replay's actual choice" if chosen is not None and c == chosen else ""
        print(f"  #{rank + 1:<2} candidate[{c:<3}] score={scores[c]:.4f}{marker}")

    top_c = int(ranked[0])
    print(f"\nWhy the model ranked candidate[{top_c}] #1 "
          f"(top {args.top} contributing features, by |gradient x input|):")
    grad = backward(mlp, activations_per_candidate[top_c], 0)
    print_contributions(top_contributions(names, inputs_per_candidate[top_c], grad, args.top))

    compare_to = chosen if args.compare_to_chosen else args.compare_to
    if compare_to is not None and compare_to != top_c and 0 <= compare_to < num_candidates:
        label = "the replay's actual choice" if compare_to == chosen else f"candidate[{compare_to}]"
        print(f"\nContrastive analysis: why candidate[{top_c}] outscored {label} "
              f"(score gap: {scores[top_c]:.4f} - {scores[compare_to]:.4f} = "
              f"{scores[top_c] - scores[compare_to]:.4f}); features are compared feature-by-feature "
              "using each candidate's own local gradient (first-order approximation, exact only "
              "for the linear part of the network):")
        grad_other = backward(mlp, activations_per_candidate[compare_to], 0)
        # Approximate per-feature contribution to the score gap: average the two candidates'
        # local gradients (midpoint rule) times the actual feature-value difference.
        avg_grad = 0.5 * (grad + grad_other)
        delta_x = inputs_per_candidate[top_c] - inputs_per_candidate[compare_to]
        rows = top_contributions(names, delta_x, avg_grad, args.top)
        print(f"  {'feature':<45} {'delta value':>12} {'avg gradient':>13} {'contribution':>14}")
        for name, value, g, contrib in rows:
            print(f"  {name:<45} {value:>12.4f} {g:>13.4f} {contrib:>14.5f}")

    return 0


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="mode", required=True)

    bo = sub.add_parser("buildorder", help="Explain a BuildOrderModel decision")
    bo.add_argument("--model", required=True,
                     help="Path prefix of the exported model (<prefix>.npz/<prefix>.json), "
                          "e.g. out/buildorder_model")
    bo.add_argument("--dataset", required=True,
                     help="A build_order_dataset/*.npz file (from generate_dataset.py)")
    bo.add_argument("--sample", type=int, default=0, help="Sample index within the dataset (default: 0)")
    bo.add_argument("--top", type=int, default=15, help="Number of top features/ranks to show (default: 15)")

    bl = sub.add_parser("buildlocation", help="Explain a BuildLocationModel decision")
    bl.add_argument("--model", required=True,
                     help="Path prefix of the exported model (<prefix>.npz/<prefix>.json), "
                          "e.g. out/buildlocation_model")
    bl.add_argument("--dataset", required=True,
                     help="A build_location_dataset/*.npz file (from generate_dataset.py)")
    bl.add_argument("--sample", type=int, default=0, help="Sample index within the dataset (default: 0)")
    bl.add_argument("--top", type=int, default=15, help="Number of top features/ranks to show (default: 15)")
    bl.add_argument("--compare-to", type=int, default=None,
                     help="Candidate index to contrast the top-ranked candidate against")
    bl.add_argument("--compare-to-chosen", action="store_true",
                     help="Contrast the top-ranked candidate against the replay's actual choice "
                          "(shorthand for --compare-to <chosen_candidate>)")

    return parser.parse_args()


def main() -> int:
    args = parse_args()
    if args.mode == "buildorder":
        return run_buildorder(args)
    return run_buildlocation(args)


if __name__ == "__main__":
    raise SystemExit(main())
