#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.9"
# dependencies = [
#     "numpy>=1.23",
#     "torch>=2.0",
# ]
# ///
"""Chapter 3: PPO self-play fine-tuning of the Beowulf BuildOrder/BuildLocation policies.

See `AGENTS.md` -> Chapter 3 for the full design. Summary: play `--episodes-per-iter` games per
iteration against AIJH-level opponents (alternating seats) through `extras/s25py`'s in-process
bridge, reward each decision with potential-based shaping `gamma^(dGF/50) * Phi(s') - Phi(s)` (plus a
terminal win/loss bonus) using the same economy metrics as chapter 2's AWR, compute GAE and run a
clipped PPO update (policy + separately-optimized value head), then export the result every
`--export-every` iterations.

IMPORTANT: this (the learner/main) process must never construct an `s25py.GameEnvironment` --
doing so calls `RttrConfig::Init()`, which changes the process's current working directory as a
side effect (see extras/s25py/Readme.md). All `GameEnvironment` instances live in worker
subprocesses (see common/ppo.py's `_worker_init`/`_collect_episode_task`), and every path used by
this script is resolved to an absolute path up front, before the worker pool is created.
"""
import argparse
import copy
import csv
import json
import os
import random
import sys
import time
from datetime import datetime
from pathlib import Path

import numpy as np
import torch

# Scripts live in subfolders; make the shared `common` package importable when run directly.
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from common.dataset import discover_npz
from common.export import export_buildorder_model, export_model, load_buildorder_model, load_model
from common.metrics import METRIC_NAMES
from common.ppo import (
    BUILDLOCATION_GLOBAL_DIM, BUILDORDER_GLOBAL_DIM, CANDIDATE_FEATURE_DIM, NUM_BUILDORDER_CLASSES,
    VALUE_CONTEXT_DIM, PPOConfig, RolloutPool, build_networks, flatten_episodes, ppo_update,
)
from common.returns import AWRConfig, fit_normalization, load_norm_stats, metric_weight_vector, \
    parse_metric_weights, save_norm_stats
from common.value_model import export_value_model

SCRIPT_DIR = Path(__file__).resolve().parent

_OBJECTIVE_NAMES = {"conquer": "Conquer3_4", "domination": "TotalDomination"}

# Metrics logged per iteration (must be valid common/metrics.py METRIC_NAMES).
_LOGGED_METRICS = ("country", "military", "produced_boards", "produced_stones", "produced_food",
                   "produced_weapons")


def _resolve(path: str) -> str:
    """Resolve a possibly-relative path against this script's directory (extras/beowulf/), as an
    absolute path -- must happen before the worker pool/any GameEnvironment exists (see module
    docstring)."""
    p = Path(path)
    if not p.is_absolute():
        p = SCRIPT_DIR / p
    return str(p.resolve()) if p.exists() or p.parent.exists() else str(p)


def set_seed(seed: int) -> None:
    random.seed(seed)
    np.random.seed(seed)
    torch.manual_seed(seed)


def parse_args():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--iterations", type=int, default=100, help="Total PPO iterations to run (default: 100)")
    ap.add_argument("--episodes-per-iter", type=int, default=20,
                    help="Self-play episodes collected per iteration (default: 20)")
    ap.add_argument("--workers", type=int, default=10,
                    help="Persistent worker-process pool size for episode collection (default: 10)")
    ap.add_argument("--max-gf", type=int, default=50000,
                    help="Episode truncation horizon in game frames (default: 50000)")
    ap.add_argument("--map", default="<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd",
                    help="Map to play on (RttrConfig placeholders like <RTTR_RTTR> are expanded "
                         "by the engine itself, inside the worker process)")
    ap.add_argument("--objective", choices=["conquer", "domination"], default="conquer",
                    help="Game objective (default: conquer)")
    ap.add_argument("--init-buildorder", default=".tmp/out/buildorder_model_awr",
                    help="Exported-model prefix (no extension) to initialize the BuildOrder "
                         "policy from (default: .tmp/out/buildorder_model_awr, relative to "
                         "extras/beowulf/)")
    ap.add_argument("--init-buildlocation", default=".tmp/out/buildlocation_model_awr",
                    help="Exported-model prefix to initialize the BuildLocation policy from "
                         "(default: .tmp/out/buildlocation_model_awr, relative to extras/beowulf/)")
    ap.add_argument("--hidden-bo", type=int, nargs="+", default=[256, 256],
                    help="BuildOrder policy hidden layer sizes (must match --init-buildorder's "
                         "architecture; default: 256 256)")
    ap.add_argument("--hidden-bl", type=int, nargs="+", default=[128, 128],
                    help="BuildLocation policy hidden layer sizes (must match --init-buildlocation's "
                         "architecture; default: 128 128)")
    ap.add_argument("--hidden-value", type=int, nargs="+", default=[256, 256],
                    help="Value-net hidden layer sizes (freshly initialized; default: 256 256)")
    ap.add_argument("--norm-data-dir", default=".tmp/awr_combined2/build_order_dataset",
                    help="Directory of replay-data-extraction .npz datasets to fit the AWR-style "
                         "metric NormStats from (needs >=1 ai=\"aijh\" replay); relative to "
                         "extras/beowulf/. Ignored if --norm-stats is given.")
    ap.add_argument("--norm-stats", default=None,
                    help="Load a previously-fitted NormStats .npz (see common/returns.py's "
                         "save_norm_stats) instead of fitting one from --norm-data-dir")
    ap.add_argument("--metric-weights", nargs="+",
                    default=["country=0.05", "territory_resources=0.02", "military=3.0"],
                    metavar="NAME=VALUE",
                    help="Override default per-metric Phi weights (common/metrics.py "
                         "DEFAULT_METRIC_WEIGHTS); same syntax as train_buildorder.py's "
                         "--metric-weights (default: country=0.05 territory_resources=0.02 "
                         "military=3.0, as used for the chapter-2 awr_v3 model)")
    ap.add_argument("--gamma", type=float, default=0.999, help="Discount factor per 50 game frames "
                    "(one BuildOrder interval; discounting is by game time, not per decision), shared "
                    "by the reward shaping and GAE (default: 0.999)")
    ap.add_argument("--gae-lambda", type=float, default=0.95, help="GAE lambda (default: 0.95)")
    ap.add_argument("--terminal-coef", type=float, default=5.0,
                    help="Weight of the terminal +1/-1 win/loss bonus in the per-step reward "
                         "(default: 5.0)")
    ap.add_argument("--clip", type=float, default=0.2, help="PPO clip range (default: 0.2)")
    ap.add_argument("--ent-coef", type=float, default=1e-3, help="Entropy bonus coefficient (default: 1e-3)")
    ap.add_argument("--kl-coef", type=float, default=0.02,
                    help="Coefficient for the KL-to-initial-policy penalty (default: 0.02)")
    ap.add_argument("--lr-policy", type=float, default=3e-5, help="Policy (BuildOrder+BuildLocation) "
                    "Adam learning rate (default: 3e-5)")
    ap.add_argument("--lr-value", type=float, default=3e-4, help="Value-net Adam learning rate (default: 3e-4)")
    ap.add_argument("--epochs", type=int, default=4, help="PPO epochs per iteration (default: 4)")
    ap.add_argument("--minibatch", type=int, default=2048, help="Minibatch size in decision steps (default: 2048)")
    ap.add_argument("--max-grad-norm", type=float, default=0.5, help="Gradient-norm clip (default: 0.5)")
    ap.add_argument("--target-kl", type=float, default=0.03,
                    help="Approx-KL early-stopping threshold; triggers at 1.5x this value (default: 0.03)")
    ap.add_argument("--value-warmup-iters", type=int, default=3,
                    help="Number of initial iterations that update only the value net (rollouts "
                         "during warm-up measure the unchanged initial policy); default: 3")
    ap.add_argument("--seed", type=int, default=0, help="Base random seed (default: 0)")
    ap.add_argument("--out-dir", default=None,
                    help="Output directory (default: .tmp/ppo/<YYYYmmdd-HHMMSS>, relative to "
                         "extras/beowulf/)")
    ap.add_argument("--build-dir", default="../../build_Release",
                    help="CMake build directory containing lib/s25py*.so and share/s25rttr/ "
                         "(relative to extras/beowulf/; default: ../../build_Release -- ~4x faster "
                         "than the unoptimized build/, whose RTTR_Asserts also kill workers on a "
                         "rare cosmetic engine assert, see AGENTS.md). Used for "
                         "PYTHONPATH/RTTR_PREFIX_DIR in worker processes.")
    ap.add_argument("--resume", default=None, help="Resume from a <out-dir>/checkpoint.pt written "
                    "by a previous run")
    ap.add_argument("--export-every", type=int, default=1,
                    help="Export models/checkpoint every N iterations (default: 1)")
    args = ap.parse_args()

    if args.out_dir is None:
        args.out_dir = os.path.join(".tmp/ppo", datetime.now().strftime("%Y%m%d-%H%M%S"))

    # Resolve every path to absolute *before* anything else (see module docstring): workers must
    # not depend on this process's cwd, which RttrConfig::Init() changes inside worker processes
    # anyway, but the learner's own cwd never changes, so relative paths here are also just
    # fragile across `cd`s between resumed runs.
    args.init_buildorder = _resolve(args.init_buildorder)
    args.init_buildlocation = _resolve(args.init_buildlocation)
    args.norm_data_dir = _resolve(args.norm_data_dir)
    if args.norm_stats:
        args.norm_stats = _resolve(args.norm_stats)
    args.out_dir = _resolve(args.out_dir)
    args.build_dir = _resolve(args.build_dir)
    if args.resume:
        args.resume = _resolve(args.resume)

    return args


def make_task(args, policy_states, norm_stats, weight_vec, seed, episode_index):
    return {
        "bo_state": policy_states["bo"],
        "bl_state": policy_states["bl"],
        "value_state": policy_states["value"],
        "hidden_bo": tuple(args.hidden_bo),
        "hidden_bl": tuple(args.hidden_bl),
        "hidden_value": tuple(args.hidden_value),
        "map_path": args.map,
        "objective": _OBJECTIVE_NAMES[args.objective],
        "max_gf": args.max_gf,
        "gamma": args.gamma,
        "terminal_coef": args.terminal_coef,
        "norm_gfs": norm_stats.gfs,
        "norm_mean": norm_stats.mean,
        "norm_std": norm_stats.std,
        "weight_vec": weight_vec,
        "seed": seed,
        "episode_index": episode_index,
    }


def cpu_state_dict(module: torch.nn.Module) -> dict:
    return {k: v.detach().cpu().clone() for k, v in module.state_dict().items()}


def main():
    args = parse_args()
    set_seed(args.seed)

    os.makedirs(args.out_dir, exist_ok=True)
    with open(os.path.join(args.out_dir, "config.json"), "w") as f:
        json.dump(vars(args), f, indent=2)
    print(f"out-dir: {args.out_dir}")

    # --- NormStats / metric weights (main process only; no s25py import needed) -----------------
    if args.norm_stats:
        norm_stats = load_norm_stats(args.norm_stats)
        print(f"loaded NormStats from {args.norm_stats}")
    else:
        norm_stats = fit_normalization(discover_npz(args.norm_data_dir))
        print(f"fitted NormStats from {args.norm_data_dir} ({len(norm_stats.gfs)} GF buckets)")
    save_norm_stats(os.path.join(args.out_dir, "norm_stats.npz"), norm_stats)

    metric_weights = parse_metric_weights(args.metric_weights)
    weight_vec = metric_weight_vector(AWRConfig(metric_weights=metric_weights))
    print(f"metric weights: {metric_weights}")

    # --- Networks ---------------------------------------------------------------------------------
    bo_net, bl_net, value_net = build_networks(args.hidden_bo, args.hidden_bl, args.hidden_value)

    start_iteration = 1
    if args.resume:
        ckpt = torch.load(args.resume, map_location="cpu")
        bo_net.load_state_dict(ckpt["bo_state"])
        bl_net.load_state_dict(ckpt["bl_state"])
        value_net.load_state_dict(ckpt["value_state"])
        ref_bo_net, ref_bl_net, _ = build_networks(args.hidden_bo, args.hidden_bl, args.hidden_value)
        ref_bo_net.load_state_dict(ckpt["ref_bo_state"])
        ref_bl_net.load_state_dict(ckpt["ref_bl_state"])
        policy_opt = torch.optim.Adam(list(bo_net.parameters()) + list(bl_net.parameters()), lr=args.lr_policy)
        value_opt = torch.optim.Adam(value_net.parameters(), lr=args.lr_value)
        policy_opt.load_state_dict(ckpt["policy_opt_state"])
        value_opt.load_state_dict(ckpt["value_opt_state"])
        start_iteration = int(ckpt["iteration"]) + 1
        print(f"resumed from {args.resume} (iteration {ckpt['iteration']} -> continuing at "
              f"{start_iteration})")
    else:
        load_buildorder_model(bo_net, args.init_buildorder, BUILDORDER_GLOBAL_DIM, NUM_BUILDORDER_CLASSES)
        load_model(bl_net, args.init_buildlocation, BUILDLOCATION_GLOBAL_DIM, CANDIDATE_FEATURE_DIM)
        print(f"initialized BuildOrder from {args.init_buildorder}.npz, "
              f"BuildLocation from {args.init_buildlocation}.npz, value net freshly initialized")
        ref_bo_net = copy.deepcopy(bo_net)
        ref_bl_net = copy.deepcopy(bl_net)
        policy_opt = torch.optim.Adam(list(bo_net.parameters()) + list(bl_net.parameters()), lr=args.lr_policy)
        value_opt = torch.optim.Adam(value_net.parameters(), lr=args.lr_value)

    for p in ref_bo_net.parameters():
        p.requires_grad_(False)
    for p in ref_bl_net.parameters():
        p.requires_grad_(False)
    ref_bo_net.eval()
    ref_bl_net.eval()

    if args.iterations < start_iteration:
        print(f"--iterations {args.iterations} < resumed start iteration {start_iteration}, nothing to do")
        return

    cfg = PPOConfig(gamma=args.gamma, gae_lambda=args.gae_lambda, terminal_coef=args.terminal_coef,
                    clip=args.clip, ent_coef=args.ent_coef, kl_coef=args.kl_coef, lr_policy=args.lr_policy,
                    lr_value=args.lr_value, epochs=args.epochs, minibatch=args.minibatch,
                    max_grad_norm=args.max_grad_norm, target_kl=args.target_kl,
                    value_warmup_iters=args.value_warmup_iters)

    metrics_csv_path = os.path.join(args.out_dir, "metrics.csv")
    csv_is_new = not os.path.exists(metrics_csv_path)
    fieldnames = ["iteration", "phase", "episodes", "steps", "mean_return", "mean_final_phi"] + \
        [f"mean_final_{m}" for m in _LOGGED_METRICS] + \
        ["mean_buildings_placed", "wins", "losses", "truncations", "policy_loss", "value_loss",
         "entropy_bo", "entropy_bl", "approx_kl", "clip_fraction", "kl_ref", "explained_variance",
         "rollout_seconds", "update_seconds"]

    # common/ppo.py's worker needs a fresh (spawn) interpreter per process -- never fork, since
    # forking after this process has already imported torch/numpy risks inheriting partially
    # initialized native thread pools (and we must never have imported s25py / constructed a
    # GameEnvironment in this process to begin with).
    pool = RolloutPool(args.workers, args.build_dir, os.path.join(args.out_dir, "crashed_episodes.txt"))
    with open(metrics_csv_path, "a", newline="") as csv_file:
        writer = csv.DictWriter(csv_file, fieldnames=fieldnames)
        if csv_is_new:
            writer.writeheader()

        for iteration in range(start_iteration, args.iterations + 1):
            phase = "warmup" if iteration <= args.value_warmup_iters else "ppo"

            policy_states = {"bo": cpu_state_dict(bo_net), "bl": cpu_state_dict(bl_net),
                             "value": cpu_state_dict(value_net)}
            tasks = [make_task(args, policy_states, norm_stats, weight_vec,
                              args.seed * 1_000_000 + iteration * 1000 + ep, ep)
                    for ep in range(args.episodes_per_iter)]

            t_rollout = time.time()
            episodes = pool.run(tasks)
            rollout_seconds = time.time() - t_rollout

            flat_steps = flatten_episodes(episodes, args.gae_lambda)

            t_update = time.time()
            stats = ppo_update(bo_net, bl_net, value_net, ref_bo_net, ref_bl_net, policy_opt, value_opt,
                              flat_steps, cfg, skip_policy=(phase == "warmup"))
            update_seconds = time.time() - t_update

            n_ep = len(episodes)
            wins = sum(1 for e in episodes if e.won)
            losses = sum(1 for e in episodes if e.terminated and not e.won)
            truncations = sum(1 for e in episodes if e.truncated and not e.terminated)
            mean_return = float(np.mean([e.total_shaped_return for e in episodes]))
            mean_final_phi = float(np.mean([e.final_phi for e in episodes]))
            mean_buildings = float(np.mean([e.buildings_placed for e in episodes]))
            final_metric_means = {
                m: float(np.mean([e.final_metrics[METRIC_NAMES.index(m)] for e in episodes]))
                for m in _LOGGED_METRICS
            }

            row = {
                "iteration": iteration, "phase": phase, "episodes": n_ep, "steps": len(flat_steps),
                "mean_return": mean_return, "mean_final_phi": mean_final_phi,
                **{f"mean_final_{m}": v for m, v in final_metric_means.items()},
                "mean_buildings_placed": mean_buildings, "wins": wins, "losses": losses,
                "truncations": truncations, "policy_loss": stats.policy_loss,
                "value_loss": stats.value_loss, "entropy_bo": stats.entropy_bo,
                "entropy_bl": stats.entropy_bl, "approx_kl": stats.approx_kl,
                "clip_fraction": stats.clip_fraction, "kl_ref": stats.kl_ref,
                "explained_variance": stats.explained_variance, "rollout_seconds": rollout_seconds,
                "update_seconds": update_seconds,
            }
            writer.writerow(row)
            csv_file.flush()

            print(f"iter {iteration:4d} [{phase:6s}] episodes {n_ep:3d} steps {len(flat_steps):5d} "
                  f"| return {mean_return:+8.3f} phi {mean_final_phi:+6.3f} | W/L/T {wins}/{losses}/"
                  f"{truncations} | buildings {mean_buildings:5.1f} | "
                  f"pi_loss {stats.policy_loss:+7.4f} v_loss {stats.value_loss:7.4f} "
                  f"ent_bo {stats.entropy_bo:5.3f} ent_bl {stats.entropy_bl:5.3f} "
                  f"approx_kl {stats.approx_kl:+7.5f} clip% {stats.clip_fraction:5.3f} "
                  f"kl_ref {stats.kl_ref:7.5f} ev {stats.explained_variance:+6.3f} "
                  f"| rollout {rollout_seconds:6.1f}s update {update_seconds:5.1f}s" +
                  (" [early-stopped]" if stats.stopped_early else ""))

            if iteration % args.export_every == 0:
                export_dir = os.path.join(args.out_dir, f"iter_{iteration:04d}")
                os.makedirs(export_dir, exist_ok=True)
                export_buildorder_model(
                    bo_net, os.path.join(export_dir, "buildorder_model"), BUILDORDER_GLOBAL_DIM,
                    NUM_BUILDORDER_CLASSES,
                    extra_meta={"noop_label": 40, "trained_by": "ppo", "iteration": iteration})
                export_model(
                    bl_net, os.path.join(export_dir, "buildlocation_model"), BUILDLOCATION_GLOBAL_DIM,
                    CANDIDATE_FEATURE_DIM, extra_meta={"trained_by": "ppo", "iteration": iteration})
                export_value_model(
                    value_net, os.path.join(export_dir, "value_model"), BUILDORDER_GLOBAL_DIM,
                    VALUE_CONTEXT_DIM, extra_meta={"trained_by": "ppo", "iteration": iteration})

                torch.save({
                    "iteration": iteration,
                    "bo_state": bo_net.state_dict(),
                    "bl_state": bl_net.state_dict(),
                    "value_state": value_net.state_dict(),
                    "ref_bo_state": ref_bo_net.state_dict(),
                    "ref_bl_state": ref_bl_net.state_dict(),
                    "policy_opt_state": policy_opt.state_dict(),
                    "value_opt_state": value_opt.state_dict(),
                    "args": vars(args),
                }, os.path.join(args.out_dir, "checkpoint.pt"))
                print(f"  exported -> {export_dir}/ (buildorder/buildlocation/value model) "
                      f"and {args.out_dir}/checkpoint.pt")

    pool.close()
    print("done.")


if __name__ == "__main__":
    main()
