#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.9"
# dependencies = [
#     "numpy>=1.23",
#     "torch>=2.0",
# ]
# ///
"""Train Beowulf's learned supply decision (beowulf::ModelSupply) by imitating the SupplyGuard rule with
DAgger.

The supply decision is made every ModelSupply::DecisionIntervalGf in addition to the BuildOrder
decision: "which building of the food/beer/iron/weapons/coin chain is missing, if any?". Imitating the
guard inside the BuildOrder decision crowded out expansion (teacher PPO runs, PROGRESS.md); a separate,
additive decision doesn't compete with it.

Each round plays episodes with the given BuildOrder/BuildLocation models in their runtime decoding
(argmax, guards off) and the supply model of the previous round (none in round 0), records every supply
decision point with the rule's choice in that state as the label, and trains the supply net on all
rounds so far (DAgger: the labels follow the states the learned decision itself leads to). Resumable:
finished rounds (data and model) are skipped.

    ./train_supply.py --init-buildorder .tmp/models/ppof7mil_i60/buildorder_model \\
        --init-buildlocation .tmp/models/ppof7mil_i60/buildlocation_model --out-dir .tmp/supply/v1
"""
from __future__ import annotations

import argparse
import json
import os
import sys
import time
from pathlib import Path

import numpy as np
import torch
import torch.nn as nn

SCRIPT_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(SCRIPT_DIR))

from common.export import export_buildorder_model, load_buildorder_model, load_model  # noqa: E402
from common.metrics import METRIC_NAMES  # noqa: E402
from common.model import BuildOrderClassifier  # noqa: E402
from common.ppo import (LAYOUT, NUM_BUILDORDER_CLASSES, RolloutPool, build_networks,  # noqa: E402
                        layout_from_models, set_layout)
from common.returns import load_norm_stats  # noqa: E402

DEFAULT_MAPS = ["<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd", "<RTTR_RTTR>/MAPS/OTHER/Yy.swd",
                "<RTTR_RTTR>/MAPS/OTHER/DUELL.SWD", "<RTTR_RTTR>/MAPS/OTHER/EISBERGE.SWD",
                "<RTTR_RTTR>/MAPS/OTHER/Vulkan2.swd", "<RTTR_RTTR>/MAPS/OTHER/STEFFEN5.SWD"]
NOOP = NUM_BUILDORDER_CLASSES - 1


def parse_args():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--init-buildorder", required=True, help="BuildOrder model prefix (played, not trained)")
    ap.add_argument("--init-buildlocation", required=True, help="BuildLocation model prefix (played, not trained)")
    ap.add_argument("--out-dir", required=True)
    ap.add_argument("--map", nargs="+", default=DEFAULT_MAPS)
    ap.add_argument("--rounds", type=int, default=3)
    ap.add_argument("--episodes", type=int, default=48, help="Episodes per round (default: 48)")
    ap.add_argument("--max-gf", type=int, default=100000)
    ap.add_argument("--workers", type=int, default=12)
    ap.add_argument("--hidden", type=int, nargs="+", default=[128, 128])
    ap.add_argument("--hidden-bo", type=int, nargs="+", default=[256, 256])
    ap.add_argument("--hidden-bl", type=int, nargs="+", default=[128, 128])
    ap.add_argument("--epochs", type=int, default=40)
    ap.add_argument("--lr", type=float, default=1e-3)
    ap.add_argument("--batch", type=int, default=512)
    ap.add_argument("--seed", type=int, default=31)
    ap.add_argument("--norm-stats", default=".tmp/ppo/f7mil_mm/norm_stats.npz",
                    help="Only needed by the episode worker (rewards are unused here)")
    ap.add_argument("--build-dir", default="../../build_Release")
    ap.add_argument("--device", default="cuda" if torch.cuda.is_available() else "cpu")
    args = ap.parse_args()
    resolve = lambda p: str((SCRIPT_DIR / p).resolve()) if not os.path.isabs(p) else p  # noqa: E731
    args.init_buildorder, args.init_buildlocation = resolve(args.init_buildorder), resolve(args.init_buildlocation)
    args.out_dir, args.build_dir, args.norm_stats = resolve(args.out_dir), resolve(args.build_dir), resolve(args.norm_stats)
    return args


def collect(args, pool, round_idx, supply_model, path):
    bo_net, bl_net, value_net = build_networks(args.hidden_bo, args.hidden_bl, [32])
    load_buildorder_model(bo_net, args.init_buildorder, LAYOUT.bo_global, NUM_BUILDORDER_CLASSES)
    load_model(bl_net, args.init_buildlocation, LAYOUT.bl_global, LAYOUT.cand)
    norm = load_norm_stats(args.norm_stats)
    state = lambda m: {k: v.detach().cpu().clone() for k, v in m.state_dict().items()}  # noqa: E731
    base = {"layout": LAYOUT.as_dict(), "hidden_bo": args.hidden_bo, "hidden_bl": args.hidden_bl, "hidden_value": [32],
            "bo_state": state(bo_net), "bl_state": state(bl_net), "value_state": state(value_net),
            "norm_gfs": norm.gfs, "norm_mean": norm.mean, "norm_std": norm.std,
            "weight_vec": np.zeros(len(METRIC_NAMES), dtype=np.float32), "gamma": 0.999, "terminal_coef": 0.0,
            "policy_mode": "runtime", "objective": "TotalDomination", "max_gf": args.max_gf,
            "record_decisions": True, "supply_model": supply_model or "", "actor": "beowulf"}
    tasks = [dict(base, episode_index=ep, map_path=args.map[(ep // 2) % len(args.map)],
                  seed=args.seed * 1_000_000 + round_idx * 1000 + ep) for ep in range(args.episodes)]
    t = time.time()
    episodes = pool.run(tasks)
    rows = [s for e in episodes for s in e.supply_steps]
    g = np.stack([r[0] for r in rows]).astype(np.float32)
    mask = np.stack([r[1] for r in rows]).astype(bool)
    label = np.array([r[3] for r in rows], dtype=np.int64)
    action = np.array([r[2] for r in rows], dtype=np.int64)
    gf = np.array([r[4] for r in rows], dtype=np.int64)
    tmp = path + ".tmp.npz"
    np.savez_compressed(tmp, g=g, mask=mask, label=label, action=action, gf=gf)
    os.replace(tmp, path)
    beer = float(np.mean([e.final_metrics[METRIC_NAMES.index("produced_beer")] > 0 for e in episodes]))
    land = float(np.mean([e.final_metrics[0] / max(1.0, e.opponent_final_metrics[0]) for e in episodes]))
    print(f"round {round_idx}: {len(episodes)} episodes, {len(rows)} decisions, labels non-noOp "
          f"{np.mean(label != NOOP):.3f}, actions non-noOp {np.mean((action >= 0) & (action != NOOP)):.3f}, "
          f"agreement {np.mean(action == label):.3f}, episodes with beer {beer:.2f}, land ratio {land:.2f} "
          f"({time.time() - t:.0f}s)", flush=True)


def train(args, data_paths, export_prefix):
    parts = [np.load(p) for p in data_paths]
    g = np.concatenate([p["g"] for p in parts])
    mask = np.concatenate([p["mask"] for p in parts])
    label = np.concatenate([p["label"] for p in parts])
    rng = np.random.default_rng(args.seed)
    idx = rng.permutation(len(g))
    n_val = max(1, len(g) // 10)
    val, tr = idx[:n_val], idx[n_val:]
    dev = torch.device(args.device)
    torch.manual_seed(args.seed)
    net = BuildOrderClassifier(g.shape[1], NUM_BUILDORDER_CLASSES, args.hidden).to(dev)
    opt = torch.optim.Adam(net.parameters(), lr=args.lr)
    G, M, Y = (torch.from_numpy(x).to(dev) for x in (g, mask, label))

    def logits(ix):
        return net(G[ix]).masked_fill(~M[ix], -1e9)

    for epoch in range(args.epochs):
        net.train()
        perm = torch.from_numpy(rng.permutation(tr)).to(dev)
        for s in range(0, len(perm), args.batch):
            b = perm[s:s + args.batch]
            loss = nn.functional.cross_entropy(logits(b), Y[b])
            opt.zero_grad()
            loss.backward()
            opt.step()
    net.eval()
    with torch.no_grad():
        vi = torch.from_numpy(val).to(dev)
        pred = logits(vi).argmax(-1)
        y = Y[vi]
        acc = float((pred == y).float().mean())
        build = y != NOOP
        recall = float((pred[build] == y[build]).float().mean()) if build.any() else float("nan")
        false_build = float(((pred != NOOP) & ~build).float().sum() / max(1, int((~build).sum())))
    export_buildorder_model(net.cpu(), export_prefix, g.shape[1], NUM_BUILDORDER_CLASSES,
                            extra_meta={"kind": "supply", "rounds": len(data_paths), "samples": int(len(g)),
                                        "val_accuracy": acc, "val_build_recall": recall,
                                        "val_false_build_rate": false_build},
                            feature_version=LAYOUT.bo_version)
    print(f"trained on {len(g)} samples ({len(data_paths)} rounds): val accuracy {acc:.3f}, "
          f"build recall {recall:.3f}, false build rate {false_build:.4f} -> {export_prefix}.bin", flush=True)


def main():
    args = parse_args()
    os.makedirs(args.out_dir, exist_ok=True)
    set_layout(**layout_from_models(args.init_buildorder, args.init_buildlocation))
    with open(os.path.join(args.out_dir, "config.json"), "w") as f:
        json.dump(vars(args), f, indent=2)
    pool = RolloutPool(args.workers, args.build_dir, os.path.join(args.out_dir, "crashed_episodes.txt"))
    try:
        data_paths = []
        prev_model = None
        for r in range(args.rounds):
            data = os.path.join(args.out_dir, f"round_{r}.npz")
            if not os.path.exists(data):
                collect(args, pool, r, prev_model, data)
            data_paths.append(data)
            prefix = os.path.join(args.out_dir, f"round_{r}", "supply_model")
            if not os.path.exists(prefix + ".bin"):
                os.makedirs(os.path.dirname(prefix), exist_ok=True)
                train(args, data_paths, prefix)
            prev_model = prefix + ".bin"
        # One more collection with the final model, as an evaluation of its decisions.
        final_eval = os.path.join(args.out_dir, f"round_{args.rounds}_eval.npz")
        if not os.path.exists(final_eval):
            collect(args, pool, args.rounds, prev_model, final_eval)
    finally:
        pool.close()


if __name__ == "__main__":
    main()
