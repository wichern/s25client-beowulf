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
import signal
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
from common.model import BuildOrderClassifier, CandidateScorer
from common.metrics import METRIC_NAMES
from common.ppo import (
    LAYOUT, NUM_BUILDORDER_CLASSES, layout_from_models, set_layout,
    POLICY_MODES, VALUE_CONTEXT_DIM, PPOConfig, RolloutPool, build_networks, export_policy_files, fill_values,
    flatten_episodes, ppo_update,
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
    ap.add_argument("--map", nargs="+", default=["<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd"],
                    help="Map(s) to play on (RttrConfig placeholders like <RTTR_RTTR> are expanded "
                         "by the engine itself, inside the worker process). With several maps, "
                         "training episode pairs (both seats, same seed) cycle through them and "
                         "evaluation plays --eval-episodes on every map.")
    ap.add_argument("--eval-maps", nargs="+", default=None,
                    help="Maps of the fixed-seed evaluation (default: --map); add held-out maps here "
                         "to measure generalization")
    ap.add_argument("--objective", choices=["conquer", "domination"], default="conquer",
                    help="Game objective (default: conquer)")
    ap.add_argument("--init-buildorder", default=".tmp/out/buildorder_model_awr",
                    help="Exported-model prefix (no extension) to initialize the BuildOrder "
                         "policy from (default: .tmp/out/buildorder_model_awr, relative to "
                         "extras/beowulf/)")
    ap.add_argument("--init-buildlocation", default=".tmp/out/buildlocation_model_awr",
                    help="Exported-model prefix to initialize the BuildLocation policy from "
                         "(default: .tmp/out/buildlocation_model_awr, relative to extras/beowulf/)")
    ap.add_argument("--supply-model", default=None,
                    help="actor=beowulf: a learned supply decision (.bin, e.g. the bundled "
                         "libs/s25main/ai/beowulf/supply_model.bin) played but not trained (default: none; "
                         "ignored with --init-supply)")
    ap.add_argument("--init-supply", default=None,
                    help="Exported-model prefix of a learned supply decision (train_supply.py) to train as a third "
                         "policy (default: none -- Beowulf plays without one)")
    ap.add_argument("--init-attack", default=None,
                    help="Exported-model prefix of a learned attack decision (train_attack.py) to train with PPO "
                         "(default: none, AIJH's attack rule)")
    ap.add_argument("--attack-only", action="store_true",
                    help="Train only the attack decision: rollouts play BuildOrder/BuildLocation/supply in their "
                         "runtime decoding and sample only the attacks (needs --init-attack)")
    ap.add_argument("--max-open-sites", type=int, default=0,
                    help="Beowulf's site budget in rollouts and evaluation (0 = off)")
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
    ap.add_argument("--gae-lambda", type=float, default=0.995,
                    help="GAE lambda, per 50 GF with --lambda-mode gametime (default: 0.995, i.e. a "
                         "~10k GF credit-assignment horizon)")
    ap.add_argument("--lambda-mode", choices=["gametime", "decision"], default="gametime",
                    help="Apply GAE lambda per 50 game frames like gamma (gametime, default) or per "
                         "decision (decision; the run1 behaviour -- with ~3000 decisions per episode "
                         "this only looks a few hundred GF ahead)")
    ap.add_argument("--relative-military-coef", type=float, default=0.0,
                    help="extra reward potential coef * log(own / opponent military), clipped to +-2 (0 = off)")
    ap.add_argument("--relative-land-coef", type=float, default=0.0,
                    help="Extra shaping potential coef * log(own land / opponent land), clipped to +-2 (default: 0)")
    ap.add_argument("--failed-site-penalty", type=float, default=0.0,
                    help="Reward penalty per building site that failed to be placed or was demolished "
                         "again because it couldn't be connected (default: 0 = off)")
    ap.add_argument("--decision-interval", type=int, default=0,
                    help="BuildOrder decision interval in GF (0 = engine default, 50). Models trained "
                         "with a non-default interval must be run with the same "
                         "`beowulf-battle --beowulf-decision-interval`.")
    ap.add_argument("--terminal-coef", type=float, default=5.0,
                    help="Weight of the terminal +1/-1 win/loss bonus in the per-step reward "
                         "(default: 5.0)")
    ap.add_argument("--supply-milestone-reward", type=float, default=0.0, metavar="SCALE",
                    help="Beowulf unified construction: one-time bonuses for early supply production "
                         "(0 = off). See common/rollout.py for production thresholds and deadlines.")
    ap.add_argument("--opening-examples", action="store_true",
                    help="Add masked imitation targets for missing smelting capacity in early construction decisions.")
    ap.add_argument("--conversion-reward", action="store_true",
                    help="Reward early iron, processing and recruitment, then changes in territory share. "
                         "Score terminal wins/losses and give timeouts zero terminal reward.")
    ap.add_argument("--sustained-supply-reward", type=float, default=0.0, metavar="SCALE",
                    help="Reward sustained production, early chains, recruitment, promotions and military lead.")
    ap.add_argument("--timeout-land-reward", type=float, default=0.0, metavar="SCALE",
                    help="actor=beowulf: a game that hits --max-gf ends with the terminal reward "
                         "tanh(SCALE * log(own land / opponent land)) (times --terminal-coef) instead of a value "
                         "bootstrap, like the benchmark scores a timeout by the land lead (e.g. 3). Default: 0 = off")
    ap.add_argument("--timeout-land-metric", choices=["usable", "country"], default="usable",
                    help="Land of --timeout-land-reward: usable (default; without water and impassable terrain) or "
                         "country (the engine's land statistic, which counts owned water too)")
    ap.add_argument("--shaping-scale", type=float, default=1.0,
                    help="Factor on the potential Phi (metric weights and --relative-military-coef) of the shaped "
                         "reward; the terminal rewards stay. Default: 1")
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
    ap.add_argument("--device", default="cuda" if torch.cuda.is_available() else "cpu",
                    help="Device of the learner's PPO update (rollouts always run on CPU in the "
                         "workers; default: cuda if available)")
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
    ap.add_argument("--freeze-buildorder", action="store_true",
                    help="Train only the BuildLocation policy (and the value net); BuildOrder stays at its init.")
    ap.add_argument("--unified-construction", action="store_true",
                    help="Use a single categorical policy over wait and all building types, without Supply. "
                         "AIJH executes construction jobs; the placement model stays fixed.")
    ap.add_argument("--actor", choices=["beowulf", "ppoplayer"], default="beowulf",
                    help="Who plays the episodes: beowulf = the AIJH-based Beowulf in training mode inside the C++ "
                         "game (samples from the exported policies; default); ppoplayer = the old step-by-step "
                         "PpoPlayer bridge with Beowulf's former infrastructure")
    ap.add_argument("--teacher-guard-prob", type=float, nargs=2, default=[0.0, 0.0], metavar=("START", "END"),
                    help="Teacher (DAgger with a rule as the expert): probability that a training episode runs with "
                         "Beowulf's SupplyGuard on, linearly from START (iteration 1) to END (iteration "
                         "--teacher-anneal-iters and later). The guard's forced builds are recorded as imitation "
                         "targets for the BuildOrder policy (--bc-coef). Evaluation episodes never use the guard. "
                         "Default: 0 0 (off)")
    ap.add_argument("--teacher-anneal-iters", type=int, default=0,
                    help="Iteration at which --teacher-guard-prob reaches END (default: --iterations)")
    ap.add_argument("--policy-temperature", type=float, default=0.0,
                    help="actor=beowulf: 0 = legacy softmax sampling; T > 0 = factorized sampling close to the "
                         "runtime decoding (build probability as at runtime, type/location/supply from "
                         "softmax(scores / T)); e.g. 0.3")
    ap.add_argument("--freeze-build-prob", type=float, default=0.0, metavar="COEF",
                    help="With --policy-temperature > 0: PPO trains only which type is built (conditional on "
                         "building) and where; the build/noOp decision gets no policy gradient and is held at the "
                         "initial policy's build probability by a Bernoulli KL penalty with this weight (e.g. 10). "
                         "The ppo_audit.py advantages of build vs. noOp are below the noise of an iteration and "
                         "biased towards noOp for lambda < ~0.99 (PROGRESS.md 2026-12-07). Default: 0 = off")
    ap.add_argument("--bc-coef", type=float, default=0.0,
                    help="Weight of the imitation loss on the guard's forced builds (default: 0 = off)")
    ap.add_argument("--teacher-buffer", type=int, default=20000,
                    help="Teacher steps kept across iterations (newest first; aggregated like DAgger, not part of "
                         "the checkpoint) (default: 20000)")
    ap.add_argument("--resume", default=None, help="Resume from a <out-dir>/checkpoint.pt written "
                    "by a previous run. 'auto' = <out-dir>/checkpoint.pt if it exists, else start "
                    "fresh (use this for jobs.py jobs, so the same command works for the first run "
                    "and every resume)")
    ap.add_argument("--export-every", type=int, default=1,
                    help="Export models/checkpoint every N iterations (default: 1)")
    ap.add_argument("--eval-every", type=int, default=0,
                    help="Run a fixed-seed evaluation every N iterations (and before the first one) "
                         "and append it to <out-dir>/eval.csv; 0 = off (default: 0)")
    ap.add_argument("--eval-episodes", type=int, default=20,
                    help="Evaluation episodes per map, as seat-swapped pairs on the same seeds "
                         "(default: 20)")
    ap.add_argument("--eval-modes", nargs="+", choices=POLICY_MODES, default=["runtime"],
                    help="Policy modes to evaluate: sample = the stochastic training policy, "
                         "sample_type = sampled type but argmax location (= in-game Beowulf with "
                         "--beowulf-temperature 1), runtime = in-game Beowulf's default (build iff "
                         "U < 1-p(NoOp), argmax type/location) (default: runtime)")
    ap.add_argument("--eval-seed", type=int, default=77, help="Base seed of the evaluation games (default: 77)")
    ap.add_argument("--eval-only", nargs="+", default=None, metavar="MODEL_DIR",
                    help="Only evaluate the given exported model directories (containing "
                         "buildorder_model.npz/buildlocation_model.npz, e.g. <run>/iter_0050) and "
                         "exit; results go to <out-dir>/eval.csv")
    args = ap.parse_args()

    if args.out_dir is None:
        args.out_dir = os.path.join(".tmp/ppo", datetime.now().strftime("%Y%m%d-%H%M%S"))

    # Resolve every path to absolute *before* anything else (see module docstring): workers must
    # not depend on this process's cwd, which RttrConfig::Init() changes inside worker processes
    # anyway, but the learner's own cwd never changes, so relative paths here are also just
    # fragile across `cd`s between resumed runs.
    args.init_buildorder = _resolve(args.init_buildorder)
    if args.init_supply:
        args.init_supply = _resolve(args.init_supply)
    if args.init_attack:
        args.init_attack = _resolve(args.init_attack)
    if args.attack_only and not args.init_attack:
        raise SystemExit("--attack-only needs --init-attack")
    args.init_buildlocation = _resolve(args.init_buildlocation)
    args.norm_data_dir = _resolve(args.norm_data_dir)
    if args.norm_stats:
        args.norm_stats = _resolve(args.norm_stats)
    args.out_dir = _resolve(args.out_dir)
    args.build_dir = _resolve(args.build_dir)
    if args.resume == "auto":
        ckpt = os.path.join(args.out_dir, "checkpoint.pt")
        args.resume = ckpt if os.path.exists(ckpt) else None
    elif args.resume:
        args.resume = _resolve(args.resume)
    if args.eval_only:
        args.eval_only = [_resolve(d) for d in args.eval_only]

    return args


def train_map(args, episode_index: int) -> str:
    """Map of a training episode: consecutive episodes (seat 0 and 1) play the same map."""
    return args.map[(episode_index // 2) % len(args.map)]


def map_label(map_path: str) -> str:
    return Path(map_path).stem


def make_task(args, policy_states, norm_stats, weight_vec, seed, episode_index, map_path,
              policy_mode="sample", supply_guard=False, attack_sample=False):
    if args.actor == "beowulf":
        # Torch-free workers (common/rollout.py): the policies as .bin files, no network states.
        nets = {"policy_files": policy_states["files"]}
    else:
        nets = {"bo_state": policy_states["bo"], "bl_state": policy_states["bl"],
                "value_state": policy_states["value"]}
    return {
        **nets,
        "layout": LAYOUT.as_dict(),
        "hidden_bo": tuple(args.hidden_bo),
        "hidden_bl": tuple(args.hidden_bl),
        "hidden_value": tuple(args.hidden_value),
        "map_path": map_path,
        "objective": _OBJECTIVE_NAMES[args.objective],
        "max_gf": args.max_gf,
        "gamma": args.gamma,
        "terminal_coef": args.terminal_coef,
        "norm_gfs": norm_stats.gfs,
        "norm_mean": norm_stats.mean,
        "norm_std": norm_stats.std,
        "weight_vec": weight_vec * args.shaping_scale,
        "seed": seed,
        "episode_index": episode_index,
        "policy_mode": policy_mode,
        "failed_site_penalty": args.failed_site_penalty,
        "relative_military_coef": args.relative_military_coef * args.shaping_scale,
        "relative_land_coef": args.relative_land_coef * args.shaping_scale,
        "timeout_land_reward": args.timeout_land_reward,
        "opening_examples": args.opening_examples,
        "conversion_reward": args.conversion_reward,
        "sustained_supply_reward": args.sustained_supply_reward,
        "supply_milestone_reward": args.supply_milestone_reward,
        "timeout_land_metric": args.timeout_land_metric,
        "decision_interval_gf": args.decision_interval,
        "actor": args.actor,
        "unified_construction": args.unified_construction,
        "supply_guard": supply_guard,
        "policy_temperature": args.policy_temperature,
        "supply_model": _resolve(args.supply_model) if args.supply_model else "",
        "max_open_sites": args.max_open_sites,
        "attack_sample": attack_sample,
    }


def cpu_state_dict(module: torch.nn.Module) -> dict:
    return {k: v.detach().cpu().clone() for k, v in module.state_dict().items()}


def policy_params(bo_net, bl_net, supply_net=None, attack_net=None) -> list:
    return list(bo_net.parameters()) + list(bl_net.parameters()) + \
        (list(supply_net.parameters()) if supply_net is not None else []) + \
        (list(attack_net.parameters()) if attack_net is not None else [])


def policy_state_dict(args, bo_net, bl_net, value_net, supply_net=None, attack_net=None) -> dict:
    """What the rollout tasks need of the current networks: .bin files for the beowulf actor (exported
    once here), state dicts for the legacy PpoPlayer actor."""
    if args.actor == "beowulf":
        return {"files": export_policy_files(os.path.join(args.out_dir, "rollout_policy"), bo_net, bl_net,
                                             supply_net, attack_net)}
    return {"bo": cpu_state_dict(bo_net), "bl": cpu_state_dict(bl_net), "value": cpu_state_dict(value_net)}


def _metric(e, name: str, opponent: bool = False) -> float:
    m = e.opponent_final_metrics if opponent else e.final_metrics
    return float(m[METRIC_NAMES.index(name)]) if m is not None and len(m) else float("nan")


def episode_diagnostics(episodes) -> dict:
    """Action/building-site diagnostics averaged over episodes (see PpoPlayer::BuildingSiteStats)."""
    bo_steps = sum(e.bo_steps for e in episodes)
    noop_steps = sum(e.noop_steps for e in episodes)
    return {
        "mean_sites_queued": float(np.mean([e.sites_queued for e in episodes])),
        "mean_sites_added": float(np.mean([e.sites_added for e in episodes])),
        "mean_sites_failed": float(np.mean([e.sites_failed for e in episodes])),
        "mean_sites_unconnectable": float(np.mean([e.sites_unconnectable for e in episodes])),
        "mean_bo_steps": bo_steps / max(1, len(episodes)),
        "noop_rate": noop_steps / max(1, bo_steps),
    }


def _mean_se(values) -> tuple:
    v = np.asarray([x for x in values if np.isfinite(x)], dtype=np.float64)
    if len(v) == 0:
        return float("nan"), float("nan")
    return float(v.mean()), float(v.std(ddof=1) / np.sqrt(len(v))) if len(v) > 1 else 0.0


EVAL_FIELDNAMES = ["iteration", "label", "mode", "map", "episodes", "wins", "losses", "truncations",
                   "phi", "phi_se", "opp_phi", "opp_phi_se", "phi_diff", "phi_diff_se",
                   "country", "country_se", "opp_country", "military", "military_se", "opp_military",
                   "mean_sites_queued", "mean_sites_added", "mean_sites_failed",
                   "mean_sites_unconnectable", "noop_rate", "seconds", "score", "usable_score", "usable_land_ratio"]


def run_eval(pool, args, policy_states, norm_stats, weight_vec, iteration, label, eval_csv_path):
    """Fixed-seed evaluation: episode k uses seed eval_seed*1e6 + k//2 and seat k%2, so every seed is
    played from both seats, on every --eval-maps (default --map). Steps are discarded (never trained on). Appends one row
    per mode and map (plus an "ALL" row with several maps) to eval.csv and returns the rows."""
    rows = []
    os.makedirs(os.path.join(os.path.dirname(eval_csv_path), "eval_episodes"), exist_ok=True)
    eval_maps = args.eval_maps or args.map
    for mode in args.eval_modes:
        # All maps in one batch (keeps every worker busy); one row per map plus an "ALL" row.
        tasks = [make_task(args, policy_states, norm_stats, weight_vec,
                           args.eval_seed * 1_000_000 + k // 2, k, m, policy_mode=mode)
                 for m in eval_maps for k in range(args.eval_episodes)]
        t0 = time.time()
        all_episodes = pool.run(tasks)
        seconds = time.time() - t0
        for e in all_episodes:
            e.steps = []  # free memory, eval steps are never trained on
        all_episodes.sort(key=lambda e: (eval_maps.index(e.map_path), e.seed, e.ppo_player_id))
        groups = [(map_label(m), [e for e in all_episodes if e.map_path == m]) for m in eval_maps]
        if len(eval_maps) > 1:
            groups.append(("ALL", all_episodes))
        for map_name, episodes in groups:
            rows.append(_eval_row(args, eval_csv_path, iteration, label, mode, map_name, episodes, seconds))
    return rows


def _eval_row(args, eval_csv_path, iteration, label, mode, map_name, episodes, seconds):
    phi_m, phi_se = _mean_se([e.final_phi for e in episodes])
    opp_m, opp_se = _mean_se([e.opponent_final_phi for e in episodes])
    diff_m, diff_se = _mean_se([e.final_phi - e.opponent_final_phi for e in episodes])
    country_m, country_se = _mean_se([_metric(e, "country") for e in episodes])
    military_m, military_se = _mean_se([_metric(e, "military") for e in episodes])
    row = {
        "iteration": iteration, "label": label, "mode": mode, "map": map_name, "episodes": len(episodes),
        "wins": sum(1 for e in episodes if e.won),
        "losses": sum(1 for e in episodes if e.terminated and not e.won),
        "truncations": sum(1 for e in episodes if e.truncated and not e.terminated),
        "phi": phi_m, "phi_se": phi_se, "opp_phi": opp_m, "opp_phi_se": opp_se,
        "phi_diff": diff_m, "phi_diff_se": diff_se,
        "country": country_m, "country_se": country_se,
        "opp_country": _mean_se([_metric(e, "country", True) for e in episodes])[0],
        "military": military_m, "military_se": military_se,
        "opp_military": _mean_se([_metric(e, "military", True) for e in episodes])[0],
        **{k: v for k, v in episode_diagnostics(episodes).items() if k in EVAL_FIELDNAMES},
        "seconds": seconds,
        # As analysis/benchmark.py: wins plus timeouts with more land than the opponent.
        "score": sum(1 for e in episodes if e.won or (e.truncated and not e.terminated
                                                    and _metric(e, "country") > _metric(e, "country", True)))
        / max(1, len(episodes)),
        # The same with usable land (no water) as the timeout criterion, and the mean usable-land ratio.
        "usable_score": sum(1 for e in episodes if e.won or (e.truncated and not e.terminated
                                                           and e.usable_land > e.opponent_usable_land))
        / max(1, len(episodes)),
        "usable_land_ratio": float(np.mean([(e.usable_land + 1.0) / (e.opponent_usable_land + 1.0) for e in episodes])),
    }
    # Per-episode details for offline analysis (e.g. Phi decomposition per metric); per map only.
    if map_name != "ALL":
        np.savez(os.path.join(os.path.dirname(eval_csv_path), "eval_episodes",
                              f"{iteration:04d}_{Path(label).name}_{mode}_{map_name}.npz"),
                 seeds=np.array([e.seed for e in episodes]),
                 seats=np.array([e.ppo_player_id for e in episodes]),
                 gf=np.array([args.max_gf for _ in episodes]),
                 final_phi=np.array([e.final_phi for e in episodes]),
                 opponent_final_phi=np.array([e.opponent_final_phi for e in episodes]),
                 final_metrics=np.stack([e.final_metrics for e in episodes]),
                 opponent_final_metrics=np.stack([e.opponent_final_metrics for e in episodes]),
                 won=np.array([e.won for e in episodes]), terminated=np.array([e.terminated for e in episodes]),
                 type_counts=np.stack([e.type_counts for e in episodes]))
    fieldnames = EVAL_FIELDNAMES
    if os.path.exists(eval_csv_path):  # keep an older run's column layout when appending
        with open(eval_csv_path, newline="") as f:
            fieldnames = next(csv.reader(f), None) or EVAL_FIELDNAMES
    is_new = not os.path.exists(eval_csv_path)
    with open(eval_csv_path, "a", newline="") as f:
        w = csv.DictWriter(f, fieldnames=fieldnames, extrasaction="ignore")
        if is_new:
            w.writeheader()
        w.writerow(row)
    print(f"  eval [{label} {mode} {map_name}] {len(episodes)} eps | score {row['score']:.2f} "
          f"(usable {row['usable_score']:.2f}, land {row['usable_land_ratio']:.2f}) | W/L/T "
          f"{row['wins']}/{row['losses']}/{row['truncations']} | phi {phi_m:+7.2f}±{phi_se:4.2f} opp {opp_m:+7.2f} "
          f"diff {diff_m:+7.2f}±{diff_se:4.2f} | country {country_m:6.0f} (opp {row['opp_country']:6.0f}) "
          f"military {military_m:6.1f} (opp {row['opp_military']:6.1f}) | sites q/a/f/u "
          f"{row['mean_sites_queued']:.0f}/{row['mean_sites_added']:.0f}/{row['mean_sites_failed']:.0f}/"
          f"{row['mean_sites_unconnectable']:.0f} noop {row['noop_rate']:.3f} | {row['seconds']:.0f}s")
    return row


def main():
    args = parse_args()
    if args.opening_examples and (not args.conversion_reward or not np.isfinite(args.bc_coef) or args.bc_coef <= 0):
        raise SystemExit("--opening-examples requires --conversion-reward and a positive --bc-coef")
    if args.conversion_reward and (not args.unified_construction or args.max_gf <= 0 or args.timeout_land_reward
                                   or args.supply_milestone_reward or args.sustained_supply_reward):
        raise SystemExit("--conversion-reward requires unified construction, a finite horizon and no other supply "
                         "or timeout reward")
    if (not np.isfinite(args.sustained_supply_reward) or args.sustained_supply_reward < 0
            or (args.sustained_supply_reward and not args.unified_construction)):
        raise SystemExit("--sustained-supply-reward requires a finite nonnegative scale and unified construction")
    if (not np.isfinite(args.supply_milestone_reward) or args.supply_milestone_reward < 0
            or (args.supply_milestone_reward and not args.unified_construction)):
        raise SystemExit("--supply-milestone-reward requires a finite nonnegative scale and unified construction")
    if args.unified_construction and (args.actor != "beowulf" or args.policy_temperature != 0
                                     or args.supply_model or args.init_supply or any(args.teacher_guard_prob)
                                     or args.attack_only or args.freeze_buildorder):
        raise SystemExit("--unified-construction requires the Beowulf actor, categorical sampling "
                         "and a trainable BuildOrder without a Supply teacher/model")
    if args.freeze_build_prob and args.policy_temperature <= 0:
        raise SystemExit("--freeze-build-prob needs the factorized sampling (--policy-temperature > 0)")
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
    device = torch.device(args.device)
    print(f"learner device: {device}")
    # Input layout from the models (V5 models: the legacy fixed dimensions).
    if args.eval_only:
        layout = layout_from_models(os.path.join(args.eval_only[0], "buildorder_model"),
                                    os.path.join(args.eval_only[0], "buildlocation_model"))
    else:
        layout = layout_from_models(args.init_buildorder, args.init_buildlocation)
    set_layout(**layout)
    print(f"feature layout: {layout}")
    bo_net, bl_net, value_net = build_networks(args.hidden_bo, args.hidden_bl, args.hidden_value)
    supply_net = ref_supply_net = None
    if args.init_supply:
        with open(args.init_supply + ".json") as f:
            supply_meta = json.load(f)
        supply_dim = int(supply_meta["global_dim"])
        supply_hidden = [layer["out"] for layer in supply_meta["layers"][:-1]]
        supply_net = BuildOrderClassifier(supply_dim, NUM_BUILDORDER_CLASSES, supply_hidden)

    attack_net = ref_attack_net = None
    if args.init_attack:
        with open(args.init_attack + ".json") as f:
            attack_meta = json.load(f)
        attack_net = CandidateScorer(int(attack_meta["global_dim"]), int(attack_meta["candidate_dim"]),
                                     hidden=[layer["out"] for layer in attack_meta["layers"][:-1]])
        if int(attack_meta["global_dim"]) != LAYOUT.bo_global:
            raise SystemExit(f"attack model global dim {attack_meta['global_dim']} != BuildOrder {LAYOUT.bo_global}")

    eval_csv_path = os.path.join(args.out_dir, "eval.csv")
    if args.eval_only:
        pool = RolloutPool(args.workers, args.build_dir, os.path.join(args.out_dir, "crashed_episodes.txt"))
        for model_dir in args.eval_only:
            load_buildorder_model(bo_net, os.path.join(model_dir, "buildorder_model"), LAYOUT.bo_global,
                                  NUM_BUILDORDER_CLASSES)
            load_model(bl_net, os.path.join(model_dir, "buildlocation_model"), LAYOUT.bl_global,
                       LAYOUT.cand)
            # The value net is irrelevant for evaluation (only used for training targets).
            policy_states = policy_state_dict(args, bo_net, bl_net, value_net, supply_net, attack_net)
            run_eval(pool, args, policy_states, norm_stats, weight_vec, -1, model_dir, eval_csv_path)
        pool.close()
        return

    start_iteration = 1
    if args.resume:
        ckpt = torch.load(args.resume, map_location="cpu")
        bo_net.load_state_dict(ckpt["bo_state"])
        bl_net.load_state_dict(ckpt["bl_state"])
        value_net.load_state_dict(ckpt["value_state"])
        ref_bo_net, ref_bl_net, _ = build_networks(args.hidden_bo, args.hidden_bl, args.hidden_value)
        ref_bo_net.load_state_dict(ckpt["ref_bo_state"])
        ref_bl_net.load_state_dict(ckpt["ref_bl_state"])
        for net in (bo_net, bl_net, value_net, ref_bo_net, ref_bl_net):
            net.to(device)
        if supply_net is not None:
            supply_net.load_state_dict(ckpt["supply_state"])
            ref_supply_net = copy.deepcopy(supply_net)
            ref_supply_net.load_state_dict(ckpt["ref_supply_state"])
            supply_net.to(device)
            ref_supply_net.to(device)
        if attack_net is not None:
            attack_net.load_state_dict(ckpt["attack_state"])
            ref_attack_net = copy.deepcopy(attack_net)
            ref_attack_net.load_state_dict(ckpt["ref_attack_state"])
            attack_net.to(device)
            ref_attack_net.to(device)
        policy_opt = torch.optim.Adam(policy_params(bo_net, bl_net, supply_net, attack_net), lr=args.lr_policy)
        value_opt = torch.optim.Adam(value_net.parameters(), lr=args.lr_value)
        policy_opt.load_state_dict(ckpt["policy_opt_state"])
        value_opt.load_state_dict(ckpt["value_opt_state"])
        start_iteration = int(ckpt["iteration"]) + 1
        print(f"resumed from {args.resume} (iteration {ckpt['iteration']} -> continuing at "
              f"{start_iteration})")
    else:
        load_buildorder_model(bo_net, args.init_buildorder, LAYOUT.bo_global, NUM_BUILDORDER_CLASSES)
        load_model(bl_net, args.init_buildlocation, LAYOUT.bl_global, LAYOUT.cand)
        print(f"initialized BuildOrder from {args.init_buildorder}.npz, "
              f"BuildLocation from {args.init_buildlocation}.npz, value net freshly initialized")
        for net in (bo_net, bl_net, value_net):
            net.to(device)
        ref_bo_net = copy.deepcopy(bo_net)
        ref_bl_net = copy.deepcopy(bl_net)
        if supply_net is not None:
            load_buildorder_model(supply_net, args.init_supply, supply_dim, NUM_BUILDORDER_CLASSES)
            supply_net.to(device)
            ref_supply_net = copy.deepcopy(supply_net)
            print(f"initialized the supply decision from {args.init_supply}.npz (global dim {supply_dim})")
        if attack_net is not None:
            load_model(attack_net, args.init_attack, LAYOUT.bo_global, int(attack_meta["candidate_dim"]))
            attack_net.to(device)
            ref_attack_net = copy.deepcopy(attack_net)
            print(f"initialized the attack decision from {args.init_attack}.npz")
        policy_opt = torch.optim.Adam(policy_params(bo_net, bl_net, supply_net, attack_net), lr=args.lr_policy)
        value_opt = torch.optim.Adam(value_net.parameters(), lr=args.lr_value)

    if args.freeze_buildorder:
        # No gradient -> Adam skips these parameters; the policy loss still sees BO terms but they're constant.
        for p in bo_net.parameters():
            p.requires_grad_(False)
        print("BuildOrder policy frozen (--freeze-buildorder)")
    for p in ref_bo_net.parameters():
        p.requires_grad_(False)
    for p in ref_bl_net.parameters():
        p.requires_grad_(False)
    if args.attack_only:
        # No BuildOrder/BuildLocation/supply steps are recorded (runtime decoding); freeze them explicitly.
        for net in (bo_net, bl_net) + ((supply_net,) if supply_net is not None else ()):
            for p in net.parameters():
                p.requires_grad_(False)
        print("attack-only training: BuildOrder/BuildLocation frozen, rollouts in runtime decoding")
    if ref_attack_net is not None:
        for p in ref_attack_net.parameters():
            p.requires_grad_(False)
        ref_attack_net.eval()
    if ref_supply_net is not None:
        for p in ref_supply_net.parameters():
            p.requires_grad_(False)
        ref_supply_net.eval()
    ref_bo_net.eval()
    ref_bl_net.eval()

    if args.iterations < start_iteration:
        print(f"--iterations {args.iterations} < resumed start iteration {start_iteration}, nothing to do")
        return

    cfg = PPOConfig(gamma=args.gamma, gae_lambda=args.gae_lambda, lambda_mode=args.lambda_mode,
                    terminal_coef=args.terminal_coef,
                    clip=args.clip, ent_coef=args.ent_coef, kl_coef=args.kl_coef, lr_policy=args.lr_policy,
                    lr_value=args.lr_value, epochs=args.epochs, minibatch=args.minibatch,
                    max_grad_norm=args.max_grad_norm, target_kl=args.target_kl,
                    value_warmup_iters=args.value_warmup_iters, bc_coef=args.bc_coef,
                    policy_temperature=args.policy_temperature, freeze_build_prob=args.freeze_build_prob)
    teacher_buffer: list = []
    guard_rng = np.random.default_rng(args.seed * 7919 + start_iteration)

    metrics_csv_path = os.path.join(args.out_dir, "metrics.csv")
    csv_is_new = not os.path.exists(metrics_csv_path)
    fieldnames = ["iteration", "phase", "episodes", "steps", "mean_return", "mean_final_phi"] + \
        [f"mean_final_{m}" for m in _LOGGED_METRICS] + \
        ["mean_buildings_placed", "mean_sites_queued", "mean_sites_added", "mean_sites_failed",
         "mean_sites_unconnectable", "mean_bo_steps", "noop_rate", "wins", "losses", "truncations", "policy_loss", "value_loss",
         "entropy_bo", "entropy_bl", "approx_kl", "clip_fraction", "kl_ref", "explained_variance",
         "rollout_seconds", "update_seconds", "guard_prob", "guard_episodes", "teacher_steps", "bc_loss",
         "mean_attacks", "entropy_attack"]

    # common/ppo.py's worker needs a fresh (spawn) interpreter per process -- never fork, since
    # forking after this process has already imported torch/numpy risks inheriting partially
    # initialized native thread pools (and we must never have imported s25py / constructed a
    # GameEnvironment in this process to begin with).
    pool = RolloutPool(args.workers, args.build_dir, os.path.join(args.out_dir, "crashed_episodes.txt"))
    type_counts_path = os.path.join(args.out_dir, "type_counts.csv")
    type_counts_is_new = not os.path.exists(type_counts_path)
    map_metrics_path = os.path.join(args.out_dir, "map_metrics.csv")
    map_metrics_is_new = not os.path.exists(map_metrics_path)
    map_fieldnames = ["iteration", "map", "episodes", "mean_final_phi", "mean_opp_final_phi"] + \
        [f"mean_final_{m}" for m in _LOGGED_METRICS] + \
        ["mean_sites_queued", "mean_sites_added", "mean_sites_failed", "mean_sites_unconnectable", "mean_bo_steps",
         "noop_rate", "wins", "losses", "truncations"]
    with open(metrics_csv_path, "a", newline="") as csv_file, \
            open(type_counts_path, "a", newline="") as tc_file, \
            open(map_metrics_path, "a", newline="") as map_file:
        map_writer = csv.DictWriter(map_file, fieldnames=map_fieldnames)
        if map_metrics_is_new:
            map_writer.writeheader()
        writer = csv.DictWriter(csv_file, fieldnames=fieldnames)
        if csv_is_new:
            writer.writeheader()
        tc_writer = csv.writer(tc_file)
        if type_counts_is_new:
            # Mean chosen BuildOrder actions per episode, by class index (= BuildingType, last = NoOp).
            tc_writer.writerow(["iteration"] + [str(i) for i in range(NUM_BUILDORDER_CLASSES)])

        stop = GracefulStop()
        if args.eval_every > 0 and start_iteration == 1:
            run_eval(pool, args, policy_state_dict(args, bo_net, bl_net, value_net, supply_net, attack_net),
                     norm_stats, weight_vec, 0, "init", eval_csv_path)

        for iteration in range(start_iteration, args.iterations + 1):
            if stop.requested:  # e.g. during the initial evaluation
                break
            phase = "warmup" if iteration <= args.value_warmup_iters else "ppo"

            policy_states = policy_state_dict(args, bo_net, bl_net, value_net, supply_net, attack_net)
            anneal = args.teacher_anneal_iters or args.iterations
            frac = min(1.0, (iteration - 1) / max(1, anneal - 1))
            guard_prob = args.teacher_guard_prob[0] + frac * (args.teacher_guard_prob[1] - args.teacher_guard_prob[0])
            # Continue the map rotation across batches, keeping each pair on the same map.
            map_offset = (iteration - 1) * (args.episodes_per_iter // 2 * 2)
            tasks = [make_task(args, policy_states, norm_stats, weight_vec,
                              args.seed * 1_000_000 + iteration * 1000 + ep, ep, train_map(args, map_offset + ep),
                              supply_guard=bool(guard_rng.random() < guard_prob),
                              policy_mode="runtime" if args.attack_only else "sample",
                              attack_sample=args.attack_only)
                    for ep in range(args.episodes_per_iter)]

            t_rollout = time.time()
            episodes = pool.run(tasks)
            rollout_seconds = time.time() - t_rollout
            fill_values(episodes, value_net)

            flat_steps = flatten_episodes(episodes, args.gae_lambda, args.lambda_mode)

            t_update = time.time()
            new_teacher = [t for e in episodes for t in e.teacher_steps]
            teacher_buffer = (new_teacher + teacher_buffer)[:args.teacher_buffer]
            stats = ppo_update(bo_net, bl_net, value_net, ref_bo_net, ref_bl_net, policy_opt, value_opt,
                              flat_steps, cfg, skip_policy=(phase == "warmup"), teacher=teacher_buffer,
                              supply_net=supply_net, ref_supply_net=ref_supply_net,
                              attack_net=attack_net, ref_attack_net=ref_attack_net)
            update_seconds = time.time() - t_update

            n_ep = len(episodes)
            wins = sum(1 for e in episodes if e.won)
            losses = sum(1 for e in episodes if e.terminated and not e.won)
            truncations = sum(1 for e in episodes if e.truncated and not e.terminated)
            mean_return = float(np.mean([e.total_shaped_return for e in episodes]))
            if args.sustained_supply_reward:
                means = np.mean([e.sustained_components for e in episodes], axis=0)
                print("  sustained food/output/recruits/promotions/chains/lead:", means.round(5), flush=True)
            if args.conversion_reward:
                print(f"  mean conversion reward {np.mean([e.supply_bonus for e in episodes]):.4f}", flush=True)
            if args.supply_milestone_reward:
                print(f"  supply milestones: mean bonus {np.mean([e.supply_bonus for e in episodes]):.4f}", flush=True)
            mean_final_phi = float(np.mean([e.final_phi for e in episodes]))
            mean_buildings = float(np.mean([e.buildings_placed for e in episodes]))
            diagnostics = episode_diagnostics(episodes)
            tc_writer.writerow([iteration] + [f"{c:.2f}" for c in
                                              np.mean([e.type_counts for e in episodes], axis=0)])
            tc_file.flush()
            # Per-map training statistics (stochastic, so noisier than eval.csv, but every iteration).
            for m in args.map:
                m_eps = [e for e in episodes if e.map_path == m]
                if not m_eps:
                    continue
                map_writer.writerow({
                    "iteration": iteration, "map": map_label(m), "episodes": len(m_eps),
                    "mean_final_phi": float(np.mean([e.final_phi for e in m_eps])),
                    "mean_opp_final_phi": float(np.mean([e.opponent_final_phi for e in m_eps])),
                    **{f"mean_final_{k}": float(np.mean([_metric(e, k) for e in m_eps])) for k in _LOGGED_METRICS},
                    **episode_diagnostics(m_eps),
                    "wins": sum(1 for e in m_eps if e.won),
                    "losses": sum(1 for e in m_eps if e.terminated and not e.won),
                    "truncations": sum(1 for e in m_eps if e.truncated and not e.terminated),
                })
            map_file.flush()
            final_metric_means = {
                m: float(np.mean([e.final_metrics[METRIC_NAMES.index(m)] for e in episodes]))
                for m in _LOGGED_METRICS
            }

            row = {
                "iteration": iteration, "phase": phase, "episodes": n_ep, "steps": len(flat_steps),
                "mean_return": mean_return, "mean_final_phi": mean_final_phi,
                **{f"mean_final_{m}": v for m, v in final_metric_means.items()},
                "mean_buildings_placed": mean_buildings, **diagnostics, "wins": wins, "losses": losses,
                "truncations": truncations, "policy_loss": stats.policy_loss,
                "value_loss": stats.value_loss, "entropy_bo": stats.entropy_bo,
                "entropy_bl": stats.entropy_bl, "approx_kl": stats.approx_kl,
                "clip_fraction": stats.clip_fraction, "kl_ref": stats.kl_ref,
                "explained_variance": stats.explained_variance, "rollout_seconds": rollout_seconds,
                "update_seconds": update_seconds, "guard_prob": guard_prob,
                "guard_episodes": sum(1 for t in tasks if t.get("supply_guard")),
                "teacher_steps": len(new_teacher), "bc_loss": stats.bc_loss,
                "mean_attacks": float(np.mean([e.attacks for e in episodes])),
                "entropy_attack": stats.entropy_attack,
            }
            writer.writerow(row)
            csv_file.flush()

            print(f"iter {iteration:4d} [{phase:6s}] episodes {n_ep:3d} steps {len(flat_steps):5d} "
                  f"| return {mean_return:+8.3f} phi {mean_final_phi:+6.3f} | W/L/T {wins}/{losses}/"
                  f"{truncations} | sites q/a/f/u {diagnostics['mean_sites_queued']:.0f}/"
                  f"{diagnostics['mean_sites_added']:.0f}/{diagnostics['mean_sites_failed']:.0f}/"
                  f"{diagnostics['mean_sites_unconnectable']:.0f} noop {diagnostics['noop_rate']:.3f} | "
                  f"pi_loss {stats.policy_loss:+7.4f} v_loss {stats.value_loss:7.4f} "
                  f"ent_bo {stats.entropy_bo:5.3f} ent_bl {stats.entropy_bl:5.3f} "
                  f"approx_kl {stats.approx_kl:+7.5f} clip% {stats.clip_fraction:5.3f} "
                  f"kl_ref {stats.kl_ref:7.5f} ev {stats.explained_variance:+6.3f} " +
                  (f"attacks {row['mean_attacks']:.1f} ent_att {stats.entropy_attack:5.3f} "
                   if attack_net is not None else "") +
                  f"| rollout {rollout_seconds:6.1f}s update {update_seconds:5.1f}s" +
                  (" [early-stopped]" if stats.stopped_early else "") +
                  (f" | guard {row['guard_episodes']}/{n_ep} teacher {len(new_teacher)} buf {len(teacher_buffer)} "
                   f"bc {stats.bc_loss:.3f}" if args.bc_coef > 0 or guard_prob > 0 else ""))

            if iteration % args.export_every == 0:
                export_dir = os.path.join(args.out_dir, f"iter_{iteration:04d}")
                os.makedirs(export_dir, exist_ok=True)
                export_buildorder_model(
                    bo_net, os.path.join(export_dir, "buildorder_model"), LAYOUT.bo_global,
                    NUM_BUILDORDER_CLASSES,
                    extra_meta={"noop_label": 40, "trained_by": "ppo", "iteration": iteration},
                    feature_version=LAYOUT.bo_version)
                export_model(
                    bl_net, os.path.join(export_dir, "buildlocation_model"), LAYOUT.bl_global,
                    LAYOUT.cand, extra_meta={"trained_by": "ppo", "iteration": iteration},
                    feature_version=LAYOUT.bl_version)
                export_value_model(
                    value_net, os.path.join(export_dir, "value_model"), LAYOUT.bo_global,
                    VALUE_CONTEXT_DIM, extra_meta={"trained_by": "ppo", "iteration": iteration})

                if supply_net is not None:
                    export_buildorder_model(
                        supply_net, os.path.join(export_dir, "supply_model"), supply_dim, NUM_BUILDORDER_CLASSES,
                        extra_meta={"kind": "supply", "trained_by": "ppo", "iteration": iteration},
                        feature_version=LAYOUT.bo_version)
                if attack_net is not None:
                    export_model(attack_net, os.path.join(export_dir, "attack_model"), LAYOUT.bo_global,
                                 int(attack_meta["candidate_dim"]),
                                 extra_meta={"kind": "attack", "trained_by": "ppo", "iteration": iteration},
                                 feature_version=LAYOUT.bo_version)
                print(f"  exported -> {export_dir}/ (buildorder/buildlocation/value"
                      f"{'/supply' if supply_net is not None else ''} model)")

            # Checkpoint after *every* iteration (not only on export), atomically: the PC may be
            # shut down at any time and --resume must lose at most the iteration in progress.
            ckpt_path = os.path.join(args.out_dir, "checkpoint.pt")
            torch.save({
                "iteration": iteration,
                "bo_state": bo_net.state_dict(),
                "bl_state": bl_net.state_dict(),
                "value_state": value_net.state_dict(),
                "ref_bo_state": ref_bo_net.state_dict(),
                "ref_bl_state": ref_bl_net.state_dict(),
                **({"supply_state": supply_net.state_dict(), "ref_supply_state": ref_supply_net.state_dict()}
                   if supply_net is not None else {}),
                **({"attack_state": attack_net.state_dict(), "ref_attack_state": ref_attack_net.state_dict()}
                   if attack_net is not None else {}),
                "policy_opt_state": policy_opt.state_dict(),
                "value_opt_state": value_opt.state_dict(),
                "args": vars(args),
            }, ckpt_path + ".tmp")
            os.replace(ckpt_path + ".tmp", ckpt_path)

            if stop.requested:
                print(f"stop requested: stopping after iteration {iteration} (checkpoint saved; "
                      f"resume with --resume {ckpt_path})" +
                      ("; this iteration's evaluation was skipped" if args.eval_every > 0
                       and iteration % args.eval_every == 0 else ""))
                break

            if args.eval_every > 0 and iteration % args.eval_every == 0:
                run_eval(pool, args, policy_state_dict(args, bo_net, bl_net, value_net, supply_net, attack_net),
                         norm_stats, weight_vec, iteration, f"iter_{iteration:04d}", eval_csv_path)

    pool.close()
    if stop.requested:
        sys.exit(130)  # not done: jobs.py must not record a stopped run as finished
    print("done.")


class GracefulStop:
    """First SIGINT (Ctrl+C, or jobs.py stop) only sets `requested`: the loop finishes the current
    iteration, writes the checkpoint and exits. A second SIGINT aborts immediately."""

    def __init__(self):
        self.requested = False
        signal.signal(signal.SIGINT, self._handle)

    def _handle(self, signum, frame):
        if self.requested:
            raise KeyboardInterrupt
        self.requested = True
        print("\nSIGINT: finishing the current iteration, then saving and stopping "
              "(send again to abort immediately)", flush=True)


if __name__ == "__main__":
    main()
