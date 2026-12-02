import json
import struct
from typing import Optional

import numpy as np
import torch
import torch.nn as nn


def _linear_layers(model):
    return [m for m in model.mlp if isinstance(m, nn.Linear)]


def _load_linears(model, path_prefix: str, kind: str):
    """Load exported `Wi`/`bi` arrays from <prefix>.npz into model's nn.Linear layers in order.

    Raises a clear error if the architecture (number of layers, in/out dims) doesn't match --
    `--init-from` only makes sense between models with identical `--hidden` (and, for
    CandidateScorer, `--building-embed`).
    """
    linears = _linear_layers(model)
    with open(path_prefix + ".json") as f:
        meta = json.load(f)
    saved_layers = meta["layers"]
    if len(saved_layers) != len(linears):
        raise ValueError(f"--init-from {path_prefix}: {len(saved_layers)} layers in the saved "
                          f"{kind}, but the new model has {len(linears)} (check --hidden).")
    weights = np.load(path_prefix + ".npz")
    with torch.no_grad():
        for i, (lin, saved) in enumerate(zip(linears, saved_layers)):
            if lin.in_features != saved["in"] or lin.out_features != saved["out"]:
                raise ValueError(f"--init-from {path_prefix}: layer {i} shape mismatch "
                                  f"(saved {saved['in']}->{saved['out']}, new "
                                  f"{lin.in_features}->{lin.out_features}); check --hidden.")
            lin.weight.copy_(torch.from_numpy(weights[f"W{i}"]))
            lin.bias.copy_(torch.from_numpy(weights[f"b{i}"]))
    return meta


def load_buildorder_model(model, path_prefix: str, global_dim: int, num_building_types: int):
    """Load an exported BuildOrderClassifier's weights (see export_buildorder_model) into `model`,
    for `--init-from` fine-tuning. Raises if global_dim/num_building_types/architecture mismatch."""
    meta = _load_linears(model, path_prefix, "BuildOrderClassifier")
    if meta["global_dim"] != global_dim or meta["num_building_types"] != num_building_types:
        raise ValueError(f"--init-from {path_prefix}: global_dim/num_building_types "
                          f"({meta['global_dim']}, {meta['num_building_types']}) != current dataset "
                          f"({global_dim}, {num_building_types}).")


def load_model(model, path_prefix: str, global_dim: int, candidate_dim: int):
    """Load an exported CandidateScorer's weights (see export_model) into `model`, for
    `--init-from` fine-tuning. Raises if global_dim/candidate_dim/embedding/architecture mismatch."""
    meta = _load_linears(model, path_prefix, "CandidateScorer")
    if meta["global_dim"] != global_dim or meta["candidate_dim"] != candidate_dim:
        raise ValueError(f"--init-from {path_prefix}: global_dim/candidate_dim "
                          f"({meta['global_dim']}, {meta['candidate_dim']}) != current dataset "
                          f"({global_dim}, {candidate_dim}).")
    if bool(meta.get("use_embed")) != bool(model.use_embed):
        raise ValueError(f"--init-from {path_prefix}: use_embed={meta.get('use_embed')} in the "
                          f"saved model != {model.use_embed} for the new model (check "
                          "--building-embed).")
    if model.use_embed:
        with torch.no_grad():
            model.embed.weight.copy_(torch.from_numpy(np.load(path_prefix + ".npz")["embed"]))


def _write_header(f, magic: bytes, feature_version: int):
    """Magic and format version. Version 1 (no feature_version field) is kept for V5 models, so their
    files stay byte-identical; version 2 adds the observation layout (beowulf::FeatureVersion)."""
    f.write(magic)
    if feature_version == 5:
        f.write(struct.pack("<I", 1))
    else:
        f.write(struct.pack("<II", 2, int(feature_version)))


def _write_bin(model, path: str, global_dim: int, candidate_dim: int, feature_version: int = 5):
    """Dependency-free little-endian model format for the C++ inference (BuildLocationModel).

    Layout (all little-endian):
        char[4]  magic = "BWLF"
        uint32   version = 1 (V5 features) or 2
        [uint32  feature_version, only in version 2]
        uint32   flags        (bit0 = use_embed)
        uint32   global_dim
        uint32   candidate_dim
        uint32   embed_dim            (0 if unused)
        uint32   num_building_types   (0 if unused)
        uint32   num_layers L
        L * { uint32 in_dim, uint32 out_dim }
        per layer: float32[out_dim*in_dim] W (row-major [out,in]), float32[out_dim] b
        if use_embed: float32[num_building_types*embed_dim] embed (row-major [type,dim])
    """
    linears = _linear_layers(model)
    use_embed = bool(model.use_embed)
    embed_dim = int(model.embed.embedding_dim) if use_embed else 0
    num_bt = int(model.embed.num_embeddings) if use_embed else 0

    with open(path, "wb") as f:
        _write_header(f, b"BWLF", feature_version)
        f.write(struct.pack("<I", 1 if use_embed else 0))
        f.write(struct.pack("<I", int(global_dim)))
        f.write(struct.pack("<I", int(candidate_dim)))
        f.write(struct.pack("<I", embed_dim))
        f.write(struct.pack("<I", num_bt))
        f.write(struct.pack("<I", len(linears)))
        for lin in linears:
            f.write(struct.pack("<II", int(lin.in_features), int(lin.out_features)))
        for lin in linears:
            w = lin.weight.detach().cpu().numpy().astype("<f4")  # [out, in]
            b = lin.bias.detach().cpu().numpy().astype("<f4")
            f.write(np.ascontiguousarray(w).tobytes())
            f.write(np.ascontiguousarray(b).tobytes())
        if use_embed:
            e = model.embed.weight.detach().cpu().numpy().astype("<f4")
            f.write(np.ascontiguousarray(e).tobytes())


def export_model(model, path_prefix: str, global_dim: int, candidate_dim: int,
                 extra_meta: Optional[dict] = None, feature_version: int = 5):
    """Export the model to <prefix>.npz, <prefix>.json and <prefix>.bin.

    - .npz/.json: for Python-side inspection and the numpy reference forward.
    - .bin: compact little-endian format loaded by the C++ BuildLocationModel.

    Linear weights use PyTorch layout [out, in]; both the numpy and C++ forward compute
    y = W @ x + b per layer with ReLU between hidden layers.
    """
    linears = _linear_layers(model)
    arrays, arch = {}, []
    for i, lin in enumerate(linears):
        arrays[f"W{i}"] = lin.weight.detach().cpu().numpy().astype(np.float32)
        arrays[f"b{i}"] = lin.bias.detach().cpu().numpy().astype(np.float32)
        arch.append({"in": int(lin.in_features), "out": int(lin.out_features)})
    if model.use_embed:
        arrays["embed"] = model.embed.weight.detach().cpu().numpy().astype(np.float32)

    np.savez(path_prefix + ".npz", **arrays)

    meta = {
        "schema_version": 1,
        "global_dim": int(global_dim),
        "candidate_dim": int(candidate_dim),
        "num_layers": len(arch),
        "layers": arch,
        "activation": "relu",
        "use_embed": bool(model.use_embed),
        "embed_dim": int(model.embed.embedding_dim) if model.use_embed else 0,
        "input_order": "global++candidate" + ("++embed" if model.use_embed else ""),
        "feature_version": int(feature_version),
    }
    if extra_meta:
        meta.update(extra_meta)
    with open(path_prefix + ".json", "w") as f:
        json.dump(meta, f, indent=2)

    _write_bin(model, path_prefix + ".bin", global_dim, candidate_dim, feature_version)


def numpy_forward(npz_path, meta_path, global_feats, candidates, building_type=None):
    """Pure-numpy reference forward for ONE sample. Mirrors the future C++ inference.

    global_feats [G], candidates [C, F] -> raw scores [C].
    """
    weights = np.load(npz_path)
    with open(meta_path) as f:
        meta = json.load(f)

    c = candidates.shape[0]
    x = np.concatenate([np.repeat(global_feats[None, :], c, axis=0), candidates], axis=1).astype(np.float32)
    if meta.get("use_embed"):
        emb = weights["embed"][int(building_type)]
        x = np.concatenate([x, np.repeat(emb[None, :], c, axis=0)], axis=1)

    n = meta["num_layers"]
    for i in range(n):
        x = x @ weights[f"W{i}"].T + weights[f"b{i}"]
        if i < n - 1:
            x = np.maximum(x, 0.0)  # relu
    return x.reshape(-1)


def _write_buildorder_bin(model, path: str, global_dim: int, num_building_types: int, feature_version: int = 5):
    """Dependency-free little-endian model format for the C++ inference (BuildOrderModel).

    Layout (all little-endian):
        char[4]  magic = "BWBO"
        uint32   version = 1 (V5 features) or 2
        [uint32  feature_version, only in version 2]
        uint32   global_dim
        uint32   num_building_types
        uint32   num_layers L
        L * { uint32 in_dim, uint32 out_dim }
        per layer: float32[out_dim*in_dim] W (row-major [out,in]), float32[out_dim] b
    """
    linears = _linear_layers(model)

    with open(path, "wb") as f:
        _write_header(f, b"BWBO", feature_version)
        f.write(struct.pack("<I", int(global_dim)))
        f.write(struct.pack("<I", int(num_building_types)))
        f.write(struct.pack("<I", len(linears)))
        for lin in linears:
            f.write(struct.pack("<II", int(lin.in_features), int(lin.out_features)))
        for lin in linears:
            w = lin.weight.detach().cpu().numpy().astype("<f4")  # [out, in]
            b = lin.bias.detach().cpu().numpy().astype("<f4")
            f.write(np.ascontiguousarray(w).tobytes())
            f.write(np.ascontiguousarray(b).tobytes())


def export_buildorder_model(model, path_prefix: str, global_dim: int, num_building_types: int,
                            extra_meta: Optional[dict] = None, feature_version: int = 5):
    """Export a BuildOrderClassifier to <prefix>.npz, <prefix>.json and <prefix>.bin.

    - .npz/.json: for Python-side inspection and the numpy reference forward.
    - .bin: compact little-endian format loaded by the C++ BuildOrderModel.

    Linear weights use PyTorch layout [out, in]; both the numpy and C++ forward compute
    y = W @ x + b per layer with ReLU between hidden layers (no ReLU after the last layer, whose
    output are raw per-building-type logits/scores).
    """
    linears = _linear_layers(model)
    arrays, arch = {}, []
    for i, lin in enumerate(linears):
        arrays[f"W{i}"] = lin.weight.detach().cpu().numpy().astype(np.float32)
        arrays[f"b{i}"] = lin.bias.detach().cpu().numpy().astype(np.float32)
        arch.append({"in": int(lin.in_features), "out": int(lin.out_features)})

    np.savez(path_prefix + ".npz", **arrays)

    meta = {
        "schema_version": 1,
        "global_dim": int(global_dim),
        "num_building_types": int(num_building_types),
        "num_layers": len(arch),
        "layers": arch,
        "activation": "relu",
        "input_order": "global",
        "feature_version": int(feature_version),
    }
    if extra_meta:
        meta.update(extra_meta)
    with open(path_prefix + ".json", "w") as f:
        json.dump(meta, f, indent=2)

    _write_buildorder_bin(model, path_prefix + ".bin", global_dim, num_building_types, feature_version)


def numpy_forward_buildorder(npz_path, meta_path, global_feats):
    """Pure-numpy reference forward for ONE sample. Mirrors the C++ BuildOrderModel inference.

    global_feats [G] -> raw scores/logits [num_building_types].
    """
    weights = np.load(npz_path)
    with open(meta_path) as f:
        meta = json.load(f)

    x = global_feats.astype(np.float32)[None, :]
    n = meta["num_layers"]
    for i in range(n):
        x = x @ weights[f"W{i}"].T + weights[f"b{i}"]
        if i < n - 1:
            x = np.maximum(x, 0.0)  # relu
    return x.reshape(-1)

