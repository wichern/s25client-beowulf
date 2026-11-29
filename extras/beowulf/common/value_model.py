"""Value model export and numpy reference forward for the Beowulf pipeline.

Follows the conventions used in export.py: dependency-free little-endian .bin for C++ inference,
plus .npz/.json for Python-side inspection and a numpy reference forward.
"""

import json
import struct
from typing import Optional

import numpy as np
import torch
import torch.nn as nn


class ValueMLP(nn.Module):
    def __init__(self, global_dim: int, context_dim: int, hidden: list[int]):
        super().__init__()
        layers = []
        in_dim = global_dim + context_dim
        for h in hidden:
            layers.append(nn.Linear(in_dim, h))
            layers.append(nn.ReLU())
            in_dim = h
        layers.append(nn.Linear(in_dim, 1))
        self.mlp = nn.Sequential(*layers)


def numpy_forward_value(weights: dict, meta: dict, global_feats: np.ndarray, context: np.ndarray) -> np.ndarray:
    """Reference numpy forward for one sample. global_feats [G], context [C] (one-hot) -> scalar array [1]."""
    arrays = weights
    x = np.concatenate([global_feats.astype(np.float32), context.astype(np.float32)])[None, :]
    n = meta["num_layers"]
    for i in range(n):
        x = x @ arrays[f"W{i}"].T + arrays[f"b{i}"]
        if i < n - 1:
            x = np.maximum(x, 0.0)
    return x.reshape(-1)


def make_context_onehot(context_dim: int, committed_building_type: Optional[int]):
    """Return a one-hot of length context_dim: index 0 = no-commit, else 1 + committed_building_type."""
    ctx = np.zeros((context_dim,), dtype=np.float32)
    if committed_building_type is None:
        ctx[0] = 1.0
    else:
        idx = 1 + int(committed_building_type)
        ctx[idx] = 1.0
    return ctx


def _write_value_bin(model, path: str, global_dim: int, context_dim: int):
    """Write little-endian dependency-free bin for ValueModel C++ loader.

    Layout:
        char[4]  magic = "BWVL"
        uint32   version = 1
        uint32   global_dim
        uint32   context_dim
        uint32   num_layers L
        L * { uint32 in_dim, uint32 out_dim }
        per layer: float32[out_dim*in_dim] W (row-major [out,in]), float32[out_dim] b
    """
    linears = [m for m in model.mlp if isinstance(m, nn.Linear)]

    with open(path, "wb") as f:
        f.write(b"BWVL")
        f.write(struct.pack("<I", 1))
        f.write(struct.pack("<I", int(global_dim)))
        f.write(struct.pack("<I", int(context_dim)))
        f.write(struct.pack("<I", len(linears)))
        for lin in linears:
            f.write(struct.pack("<II", int(lin.in_features), int(lin.out_features)))
        for lin in linears:
            w = lin.weight.detach().cpu().numpy().astype("<f4")
            b = lin.bias.detach().cpu().numpy().astype("<f4")
            f.write(np.ascontiguousarray(w).tobytes())
            f.write(np.ascontiguousarray(b).tobytes())


def export_value_model(model, path_prefix: str, global_dim: int, context_dim: int,
                       extra_meta: Optional[dict] = None):
    """Export ValueMLP to .npz/.json/.bin for consumption by C++ inference and Python inspection."""
    linears = [m for m in model.mlp if isinstance(m, nn.Linear)]
    arrays, arch = {}, []
    for i, lin in enumerate(linears):
        arrays[f"W{i}"] = lin.weight.detach().cpu().numpy().astype(np.float32)
        arrays[f"b{i}"] = lin.bias.detach().cpu().numpy().astype(np.float32)
        arch.append({"in": int(lin.in_features), "out": int(lin.out_features)})

    np.savez(path_prefix + ".npz", **arrays)

    meta = {
        "schema_version": 1,
        "global_dim": int(global_dim),
        "context_dim": int(context_dim),
        "num_layers": len(arch),
        "layers": arch,
        "activation": "relu",
        "input_order": "global++context",
    }
    if extra_meta:
        meta.update(extra_meta)
    with open(path_prefix + ".json", "w") as f:
        json.dump(meta, f, indent=2)

    _write_value_bin(model, path_prefix + ".bin", global_dim, context_dim)
