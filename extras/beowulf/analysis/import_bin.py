#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.9"
# dependencies = [
#     "numpy>=1.23",
#     "torch>=2.0",
# ]
# ///
"""Recover <prefix>.npz/.json (what --init-from / --init-buildorder / --init-buildlocation load)
from an engine .bin model (BuildOrderModel "BWBO" or BuildLocationModel "BWLF").

The .bin files are lossless (all dims + float32 weights), so e.g. the installed models can be
fine-tuned even though their training outputs (.tmp/out/*.npz) are gone:

    ./analysis/import_bin.py ../../libs/s25main/ai/beowulf/buildorder_model.bin .tmp/models/awr_v3/buildorder_model
    ./analysis/import_bin.py ../../libs/s25main/ai/beowulf/buildlocation_model.bin .tmp/models/awr_v3/buildlocation_model

--check rebuilds the torch model from the imported files, re-exports it and verifies that the
resulting .bin is byte-identical to the input.
"""
from __future__ import annotations

import argparse
import filecmp
import json
import struct
import sys
import tempfile
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))


def read_bin(path: Path) -> dict:
    data = path.read_bytes()
    off = 0

    def u32():
        nonlocal off
        (v,) = struct.unpack_from("<I", data, off)
        off += 4
        return v

    magic = data[:4]
    off = 4
    version = u32()
    if version != 1:
        raise ValueError(f"{path}: unsupported version {version}")
    if magic == b"BWBO":
        meta = {"kind": "buildorder", "global_dim": u32(), "num_building_types": u32()}
        flags, embed_dim, num_bt = 0, 0, 0
    elif magic == b"BWLF":
        flags = u32()
        meta = {"kind": "buildlocation", "global_dim": u32(), "candidate_dim": u32()}
        embed_dim, num_bt = u32(), u32()
    else:
        raise ValueError(f"{path}: unknown magic {magic!r}")
    num_layers = u32()
    dims = [(u32(), u32()) for _ in range(num_layers)]
    arrays = {}
    for i, (d_in, d_out) in enumerate(dims):
        arrays[f"W{i}"] = np.frombuffer(data, "<f4", d_out * d_in, off).reshape(d_out, d_in).astype(np.float32)
        off += 4 * d_out * d_in
        arrays[f"b{i}"] = np.frombuffer(data, "<f4", d_out, off).astype(np.float32)
        off += 4 * d_out
    if flags & 1:
        arrays["embed"] = np.frombuffer(data, "<f4", num_bt * embed_dim, off).reshape(num_bt, embed_dim).astype(np.float32)
        off += 4 * num_bt * embed_dim
    if off != len(data):
        raise ValueError(f"{path}: {len(data) - off} trailing bytes")
    meta.update(layers=[{"in": a, "out": b} for a, b in dims], use_embed=bool(flags & 1), embed_dim=embed_dim,
                num_embed_types=num_bt)
    return {"meta": meta, "arrays": arrays}


def write_prefix(model: dict, prefix: Path, source: Path) -> None:
    m = model["meta"]
    prefix.parent.mkdir(parents=True, exist_ok=True)
    np.savez(str(prefix) + ".npz", **model["arrays"])
    meta = {"schema_version": 1, "global_dim": m["global_dim"], "num_layers": len(m["layers"]),
            "layers": m["layers"], "activation": "relu", "imported_from": str(source)}
    if m["kind"] == "buildorder":
        meta.update(num_building_types=m["num_building_types"], input_order="global")
        if m["num_building_types"] == 41:
            meta["noop_label"] = 40
    else:
        meta.update(candidate_dim=m["candidate_dim"], use_embed=m["use_embed"], embed_dim=m["embed_dim"],
                    num_building_types=m["num_embed_types"] or 40,
                    input_order="global++candidate" + ("++embed" if m["use_embed"] else ""))
    with open(str(prefix) + ".json", "w") as f:
        json.dump(meta, f, indent=2)


def check_roundtrip(model: dict, prefix: Path, source: Path) -> bool:
    from common.export import export_buildorder_model, export_model, load_buildorder_model, load_model
    from common.model import BuildOrderClassifier, CandidateScorer

    m = model["meta"]
    hidden = tuple(layer["out"] for layer in m["layers"][:-1])
    with tempfile.TemporaryDirectory() as tmp:
        out = str(Path(tmp) / "model")
        if m["kind"] == "buildorder":
            net = BuildOrderClassifier(m["global_dim"], m["num_building_types"], hidden)
            load_buildorder_model(net, str(prefix), m["global_dim"], m["num_building_types"])
            export_buildorder_model(net, out, m["global_dim"], m["num_building_types"])
        else:
            net = CandidateScorer(m["global_dim"], m["candidate_dim"], hidden, m["num_embed_types"] or 40,
                                  m["embed_dim"])
            load_model(net, str(prefix), m["global_dim"], m["candidate_dim"])
            export_model(net, out, m["global_dim"], m["candidate_dim"])
        return filecmp.cmp(out + ".bin", source, shallow=False)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("bin", type=Path)
    ap.add_argument("prefix", type=Path, help="Output prefix (<prefix>.npz/.json)")
    ap.add_argument("--check", action="store_true", help="Verify a byte-identical .bin round trip")
    args = ap.parse_args()
    model = read_bin(args.bin)
    write_prefix(model, args.prefix, args.bin)
    m = model["meta"]
    print(f"{args.bin} -> {args.prefix}.npz/.json ({m['kind']}, global_dim {m['global_dim']}, "
          f"layers {[layer['out'] for layer in m['layers']]})")
    if args.check:
        ok = check_roundtrip(model, args.prefix, args.bin)
        print("round trip:", "identical" if ok else "DIFFERENT")
        return 0 if ok else 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
