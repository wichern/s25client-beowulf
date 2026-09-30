#!/usr/bin/env python3
# Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
#
# SPDX-License-Identifier: GPL-2.0-or-later
"""Hyperparameter sweep for the imitation-learning models (step 1).

Trains one model per configuration of a grid (or a random subset of it, --random N) over
--hidden / --lr / --batch-size (and --building-embed for the BuildLocation model), several
configurations in parallel (CPU: the cores are split between the jobs). Every configuration is
trained with `1_il/train_<model>.py --no-plot` into `sweeps/<name>/<config>/model.{npz,json,bin}`;
the best validation metrics (from the exported .json) are collected in `sweeps/<name>/results.csv`,
sorted best first:

- buildorder:    val_loss (lower is better; also reports val_top1/top3/bld_top1),
- buildlocation: val_top1 (higher is better; also reports val_top3).

Validation metrics don't necessarily predict playing strength, so benchmark the top few
configurations afterwards (the script prints the matching `benchmark.py` commands, which load the
model via --beowulf-buildorder-model / --beowulf-buildlocation-model without installing it).

Examples:
    ./analysis/sweep.py buildorder --data-dir ../../build_Release/build_order_dataset --name bo1 \\
        --hidden "128 128" "256 256" "256 256 256" --lr 1e-3 3e-4 --batch-size 256 512
    ./analysis/sweep.py buildlocation --data-dir ../../build_Release/build_location_dataset --name bl1 \\
        --hidden "128 128" "256 256" --building-embed 0 8 16 --random 6
"""
from __future__ import annotations

import argparse
import csv
import itertools
import json
import os
import random
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

METRICS = {
    "buildorder": ["val_loss", "val_top1", "val_top3", "val_bld_top1", "epoch"],
    "buildlocation": ["val_top1", "val_top3", "epoch"],
}
# (metric, higher is better)
RANK_BY = {"buildorder": ("val_loss", False), "buildlocation": ("val_top1", True)}


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("model", choices=["buildorder", "buildlocation"])
    parser.add_argument("--data-dir", type=Path, required=True)
    parser.add_argument("--name", required=True, help="Sweep name -> sweeps/<name>/")
    parser.add_argument("--hidden", nargs="+", default=["128 128", "256 256"],
                        help='Hidden layer sizes, one quoted list per value (default: "128 128" "256 256")')
    parser.add_argument("--lr", type=float, nargs="+", default=[1e-3, 3e-4])
    parser.add_argument("--batch-size", type=int, nargs="+", default=None,
                        help="Default: 512 (buildorder) / 64 (buildlocation), like the training scripts")
    parser.add_argument("--building-embed", type=int, nargs="+", default=[0],
                        help="BuildLocation only: building type embedding sizes (default: 0)")
    parser.add_argument("--epochs", type=int, default=30)
    parser.add_argument("--random", type=int, default=0,
                        help="Train only N randomly chosen grid configurations (0 = whole grid)")
    parser.add_argument("--seed", type=int, default=0, help="Seed for --random and for training")
    parser.add_argument("--jobs", "-j", type=int, default=max(1, (os.cpu_count() or 1) // 4),
                        help="Configurations trained in parallel (default: cores / 4)")
    parser.add_argument("--device", default=None, help="Passed to the training script (default: its own)")
    parser.add_argument("--top", type=int, default=3, help="Print benchmark commands for the best N (default: 3)")
    return parser.parse_args()


def configs(args: argparse.Namespace) -> list[dict]:
    batch_sizes = args.batch_size or ([512] if args.model == "buildorder" else [64])
    embeds = args.building_embed if args.model == "buildlocation" else [None]
    grid = [
        {"hidden": h, "lr": lr, "batch_size": bs, "building_embed": emb}
        for h, lr, bs, emb in itertools.product(args.hidden, args.lr, batch_sizes, embeds)
    ]
    if args.random and args.random < len(grid):
        grid = random.Random(args.seed).sample(grid, args.random)
    return grid


def config_id(cfg: dict) -> str:
    parts = [f"h{cfg['hidden'].replace(' ', 'x')}", f"lr{cfg['lr']:g}", f"bs{cfg['batch_size']}"]
    if cfg["building_embed"] is not None:
        parts.append(f"emb{cfg['building_embed']}")
    return "_".join(parts)


def train(args: argparse.Namespace, cfg: dict, out_dir: Path, threads: int) -> dict:
    out_dir.mkdir(parents=True, exist_ok=True)
    cmd = [sys.executable, str(ROOT / "1_il" / f"train_{args.model}.py"),
           "--data-dir", str(args.data_dir), "--out", str(out_dir / "model"),
           "--epochs", str(args.epochs), "--lr", str(cfg["lr"]), "--batch-size", str(cfg["batch_size"]),
           "--seed", str(args.seed), "--no-plot", "--hidden", *cfg["hidden"].split()]
    if cfg["building_embed"] is not None:
        cmd += ["--building-embed", str(cfg["building_embed"])]
    if args.device:
        cmd += ["--device", args.device]
    env = dict(os.environ, OMP_NUM_THREADS=str(threads), MKL_NUM_THREADS=str(threads), PYTHONUNBUFFERED="1")
    with open(out_dir / "train.log", "w") as log:
        returncode = subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, env=env, cwd=ROOT).returncode
    result = {"config": config_id(cfg), **cfg, "returncode": returncode}
    meta_path = out_dir / "model.json"
    if returncode == 0 and meta_path.exists():
        meta = json.loads(meta_path.read_text())
        result.update({k: meta.get(k) for k in METRICS[args.model]})
    return result


def main() -> int:
    args = parse_args()
    sweep_dir = ROOT / "sweeps" / args.name
    grid = configs(args)
    threads = max(1, (os.cpu_count() or 1) // args.jobs)
    print(f"{len(grid)} configuration(s), {args.jobs} in parallel with {threads} thread(s) each -> {sweep_dir}")

    results = []
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futures = {pool.submit(train, args, cfg, sweep_dir / config_id(cfg), threads): cfg for cfg in grid}
        for future in as_completed(futures):
            res = future.result()
            results.append(res)
            metrics = ", ".join(f"{k} {res[k]:.4f}" for k in METRICS[args.model][:-1] if res.get(k) is not None)
            status = metrics if res["returncode"] == 0 else f"FAILED (see {sweep_dir / res['config'] / 'train.log'})"
            print(f"[{len(results)}/{len(grid)}] {res['config']}: {status}", flush=True)

    metric, higher_is_better = RANK_BY[args.model]
    ok = [r for r in results if r.get(metric) is not None]
    ok.sort(key=lambda r: r[metric], reverse=higher_is_better)
    ranked = ok + [r for r in results if r.get(metric) is None]

    fields = ["config", "hidden", "lr", "batch_size", "building_embed", *METRICS[args.model], "returncode"]
    sweep_dir.mkdir(parents=True, exist_ok=True)
    with open(sweep_dir / "results.csv", "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=fields, extrasaction="ignore")
        writer.writeheader()
        writer.writerows(ranked)
    print(f"\nResults (best first by {metric}) -> {sweep_dir / 'results.csv'}")
    for r in ok[:args.top]:
        print(f"  {r['config']}: {metric} {r[metric]:.4f}")

    if ok:
        option = "--beowulf-buildorder-model" if args.model == "buildorder" else "--beowulf-buildlocation-model"
        print(f"\nBenchmark the best {min(args.top, len(ok))} (e.g. 10 games, 60k GF, compare the metrics at 50k GF):")
        for r in ok[:args.top]:
            model = (sweep_dir / r["config"] / "model.bin").relative_to(ROOT)
            print(f"  ./analysis/benchmark.py --count 10 --max-gf 60000 --seed-start 1000 --checkpoints 50000 "
                  f"{option} {model} --out-dir benchmarks/sweep_{args.name}_{r['config']}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
