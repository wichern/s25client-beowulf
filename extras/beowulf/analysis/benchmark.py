#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.9"
# dependencies = [
#     "textual>=0.60",
# ]
# ///
"""Benchmark two AIs against each other (default: Beowulf vs. AIJH) via `beowulf-battle`.

Plays `--count` 1v1 games on one map, alternating seats every game (AI A is player 0 in even
games, player 1 in odd games) to cancel out positional advantages of the map. Each game writes
a beowulf-battle `--result-json`; this script aggregates them into:

- decisive wins/losses (objective reached, e.g. conquer = 3/4 of the land),
- timeouts (maxGF reached), scored by the current land leader,
- a score = (wins + timeout leads) / games with a 95% Wilson confidence interval,
- mean end-of-game statistics per AI (land, soldiers, gold, ...),
- mean economy metrics (beowulf::EconomyMetric, recorded every --stats-interval GF) at fixed
  checkpoints (--checkpoints, e.g. 20k/50k/100k GF), per AI,
- mean end-of-game building counts per type (buildings + open sites), per AI.

Results, per-game logs and (with --keep-replays) replays go to --out-dir; a summary is written to
<out-dir>/summary.json so runs (e.g. model versions) can be compared later.

Example:
    ./analysis/benchmark.py --count 20 --max-gf 200000 --out-dir .tmp/benchmarks/il_v1
"""
from __future__ import annotations

import argparse
import json
import math
import os
import queue
import random
import re
import sys
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path
from statistics import mean

# Scripts live in subfolders; make the shared `common`/`data` packages importable when run directly.
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from common.feature_names import ALL_BUILDING_TYPES
from common.progress_ui import ProgressUI
from data.generate_replays import DEFAULT_MAP, find_binary, run_game, sanitize_map_name

STAT_KEYS = ["country", "military", "gold", "buildings", "inhabitants", "productivity", "vanquished"]


def parse_args(argv=None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--beowulf-battle", type=Path, default=None,
                        help="Path to the beowulf-battle binary (auto-detected if omitted)")
    parser.add_argument("--ai-a", default="beowulf", help="AI under test (default: beowulf)")
    parser.add_argument("--ai-b", default="aijh", help="Reference AI (default: aijh)")
    parser.add_argument("--map", default=DEFAULT_MAP, help=f"2-player map (default: {DEFAULT_MAP})")
    parser.add_argument("--objective", choices=["domination", "conquer"], default="conquer",
                        help="Game objective (default: conquer)")
    parser.add_argument("--count", type=int, default=20, help="Number of games (default: 20, use an even number)")
    parser.add_argument("--max-gf", type=int, default=200000,
                        help="GF limit per game; unfinished games are scored by land leader (default: 200000)")
    parser.add_argument("--out-dir", type=Path,
                        default=Path(__file__).resolve().parents[1] / ".tmp" / "benchmarks" / "latest",
                        help="Directory for result JSONs, logs and summary.json "
                             "(default: extras/beowulf/.tmp/benchmarks/latest)")
    parser.add_argument("--seed-start", type=int, default=None,
                        help="Deterministic seeds (seed-start + game index) instead of random ones")
    parser.add_argument("--trace-armories", action="store_true",
                        help="Include armory lifecycle events in result JSON")
    parser.add_argument("--trace-armory-causes", action="store_true",
                        help="Include armory job decisions, lifecycle and iron logistics in result JSON")
    parser.add_argument("--keep-replays", action="store_true",
                        help="Also record a replay per game (e.g. as future AWR training data)")
    parser.add_argument("--summarize-only", action="store_true",
                        help="Don't play, only (re-)summarize existing result JSONs in --out-dir")
    parser.add_argument("--skip-existing", action="store_true",
                        help="Resume an interrupted benchmark: play only the games of --out-dir that have "
                             "no valid result JSON yet (requires --seed-start, so resumed games keep "
                             "their seeds)")
    parser.add_argument("--jobs", "-j", type=int, default=os.cpu_count() or 1,
                        help="Games to run in parallel (default: number of CPU cores)")
    parser.add_argument("--stats-interval", type=int, default=1000,
                        help="Record the economy metrics every N GF (default: 1000, 0 = off)")
    parser.add_argument("--checkpoints", type=int, nargs="+", default=[20000, 50000, 100000],
                        help="GFs at which the economy metrics are compared (default: 20000 50000 100000)")
    parser.add_argument("--beowulf-temperature", type=float, default=None,
                        help="Passed to beowulf-battle: sample Beowulf's building type with this softmax temperature")
    parser.add_argument("--beowulf-decision-interval", type=int, default=None,
                        help="Passed to beowulf-battle: GFs between Beowulf's BuildOrder decisions "
                             "(must match the interval a PPO policy was trained with)")
    parser.add_argument("--beowulf-armory-site-check", action="store_true",
                        help="Check if an armory site is feasible before granting its build token")
    parser.add_argument("--beowulf-tool-reserve", action="store_true",
                        help="Produce tools on demand and maintain one spare axe, saw, pickaxe and crucible")
    parser.add_argument("--beowulf-tool-demand", action="store_true",
                        help="Produce tools for uncovered jobs and explicit orders")
    parser.add_argument("--trace-tools", action="store_true",
                        help="Include tool production starts and uncovered jobs in result JSON")
    parser.add_argument("--beowulf-iron-demand", action="store_true",
                        help="Allocate Beowulf's iron by building stock and inbound deliveries")
    construction = parser.add_mutually_exclusive_group()
    construction.add_argument("--beowulf-split-construction", action="store_true",
                              help="Use the previous separate BuildOrder and Supply policies")
    construction.add_argument("--beowulf-unified-construction", action="store_true",
                        help="Use one model for wait and all construction orders")
    parser.add_argument("--beowulf-buildorder", choices=["model", "aijh"], default=None,
                        help="Passed to beowulf-battle: what Beowulf builds, by its model or AIJH's rules (ablation)")
    parser.add_argument("--beowulf-buildlocation", choices=["model", "aijh"], default=None,
                        help="Passed to beowulf-battle: where Beowulf builds, by its model or AIJH's spot (ablation)")
    parser.add_argument("--beowulf-nocandidate-fallback", choices=["on", "off"], default=None,
                        help="Passed to beowulf-battle: AIJH's spot when the location model has no candidate")
    parser.add_argument("--beowulf-feasibility-check", choices=["on", "off"], default=None,
                        help="Passed to beowulf-battle: check placeability before granting a build token")
    parser.add_argument("--beowulf-token-cooldown", type=int, default=None,
                        help="Passed to beowulf-battle: GFs a type is masked after a token expired unused (0 = off)")
    parser.add_argument("--beowulf-buildlocation-scope", choices=["all", "military", "economy"], default=None,
                        help="Passed to beowulf-battle: which buildings the location model places (diagnostics)")
    parser.add_argument("--beowulf-expansion-guard", choices=["on", "off"], default=None,
                        help="Beowulf: rule-based ExpansionGuard (cheap military building first), beowulf-battle "
                             "default: off")
    parser.add_argument("--beowulf-supply-guard", choices=["on", "off"], default=None,
                        help="Beowulf: rule-based SupplyGuard (minimum food/iron/weapons/beer/coin chain), "
                             "beowulf-battle default: off")
    parser.add_argument("--beowulf-warehouse-attack-check", choices=["on", "off"], default=None,
                        help="Beowulf: attack an occupied HQ/harbor/storehouse only with more strength than its "
                             "defenders, beowulf-battle default: on (benchmarks before 2026-12-06 played without it)")
    parser.add_argument("--beowulf-max-open-sites", type=int, default=None,
                        help="Beowulf: no new site while this many own sites are open, beowulf-battle default: 0 (off)")
    parser.add_argument("--beowulf-open-sites-exempt-military", choices=["on", "off"], default=None,
                        help="Beowulf: --beowulf-max-open-sites doesn't limit military sites, beowulf-battle default: off")
    parser.add_argument("--beowulf-boards-per-extra-site", type=int, default=None,
                        help="Beowulf: every this many boards in storage raise --beowulf-max-open-sites by one, "
                             "beowulf-battle default: 0 (off)")
    parser.add_argument("--beowulf-military-site-rule", choices=["on", "off"], default=None,
                        help="Beowulf: no new military site while military sites >= military buildings + 3, "
                             "beowulf-battle default: off")
    parser.add_argument("--beowulf-usable-land-gain", choices=["on", "off"], default=None,
                        help="Beowulf: location feature military_land_gain without water, beowulf-battle default: off "
                             "(current models are trained with water counted)")
    parser.add_argument("--beowulf-early-military-mask", choices=["on", "off"], default=None,
                        help="Beowulf: no watchtower/fortress before the first military building, beowulf-battle "
                             "default: on")
    parser.add_argument("--beowulf-buildorder-model", type=Path, default=None,
                        help="Passed to beowulf-battle: build order model (.bin) instead of the bundled one")
    parser.add_argument("--beowulf-buildlocation-model", type=Path, default=None,
                        help="Passed to beowulf-battle: build location model (.bin) instead of the bundled one")
    parser.add_argument("--beowulf-attack-model", type=Path, default=None,
                        help="Passed to beowulf-battle: learned attack decision model (.bin); default: AIJH's rule")
    parser.add_argument("--beowulf-supply-model", default="bundled",
                        help="Passed to beowulf-battle: learned supply decision model (.bin) instead of the "
                             "bundled one, 'off', or 'bundled' (default; recorded so that make_replay.py can tell "
                             "games from before the supply model was bundled, which had none)")
    return parser.parse_args(argv)


def wilson_interval(successes: float, n: int, z: float = 1.96) -> tuple:
    if n == 0:
        return (0.0, 1.0)
    p = successes / n
    denom = 1 + z * z / n
    center = (p + z * z / (2 * n)) / denom
    half = z * math.sqrt(p * (1 - p) / n + z * z / (4 * n * n)) / denom
    return (max(0.0, center - half), min(1.0, center + half))


def is_valid_result(path: Path, require_armory_trace: bool = False, require_armory_causes: bool = False,
                    require_tool_trace: bool = False) -> bool:
    """A game counts as played once beowulf-battle wrote a complete result JSON (it's written at the
    end of the game, so an interrupted game leaves none or a truncated one)."""
    try:
        with open(path) as f:
            result = json.load(f)
            return ("gf" in result and (not require_armory_trace or "armory_events" in result)
                    and (not require_armory_causes or "armory_diagnostics" in result)
                    and (not require_tool_trace or "tool_events" in result))
    except (OSError, ValueError):
        return False


def mirror_a_seat(path: Path) -> int:
    """Seat of AI A in a game file named <map>_<objective>_gf<N>_<index>_<seat0>-vs-<seat1>.json:
    play() puts A in seat 0 for even game indices and in seat 1 for odd ones."""
    match = re.search(r"_(\d{4})_[^_]+-vs-[^_]+\.json$", path.name)
    return int(match.group(1)) % 2 if match else 0


BUNDLED_SUPPLY_MODEL = Path(__file__).resolve().parents[3] / "libs" / "s25main" / "ai" / "beowulf" / "supply_model.bin"


def file_sha(path: Path) -> str:
    import hashlib
    return hashlib.sha256(path.read_bytes()).hexdigest()[:16]


def recorded_args(args: argparse.Namespace) -> dict:
    """benchmark_args.json: what was benchmarked. With the bundled supply model, also which one (its
    file changes when a new model is installed; make_replay.py restores it from git)."""
    data = {k: (str(v) if isinstance(v, Path) else v) for k, v in vars(args).items()}
    # Recorded explicitly: make_replay.py treats a missing value as "off" (older benchmarks).
    data["beowulf_warehouse_attack_check"] = args.beowulf_warehouse_attack_check or "on"
    data["beowulf_usable_land_gain"] = args.beowulf_usable_land_gain or "off"
    # Record the effective mode so changing the default cannot silently change a replay.
    unified = args.beowulf_unified_construction or (
        not args.beowulf_split_construction and args.beowulf_buildorder != "aijh"
        and not args.beowulf_buildorder_model and args.beowulf_supply_model == "bundled"
        and args.beowulf_supply_guard != "on" and args.beowulf_expansion_guard != "on"
    )
    data["beowulf_unified_construction"] = unified
    data["beowulf_split_construction"] = not unified
    if unified:
        data["beowulf_supply_model"] = None
        if not args.beowulf_buildorder_model:
            data["bundled_construction_sha"] = file_sha(BUNDLED_SUPPLY_MODEL.with_name("construction_model.bin"))
    elif args.beowulf_supply_model == "bundled" and BUNDLED_SUPPLY_MODEL.exists():
        data["bundled_supply_model_sha"] = file_sha(BUNDLED_SUPPLY_MODEL)
    return data


def write_json_atomic(path: Path, data: dict) -> None:
    tmp = path.with_name(path.name + ".tmp")
    with open(tmp, "w") as f:
        json.dump(data, f, indent=2)
    os.replace(tmp, path)


def find_battle_binary(args: argparse.Namespace):
    beowulf_battle = args.beowulf_battle or find_binary("beowulf-battle")
    if beowulf_battle is None or not beowulf_battle.exists():
        print("error: could not find the 'beowulf-battle' binary. Build it first "
              "(cmake --build <builddir> --target beowulf-battle) or pass --beowulf-battle <path>.", file=sys.stderr)
        return None
    return beowulf_battle


def make_games(args: argparse.Namespace, out_dir: Path, beowulf_battle: Path) -> list:
    """The (command, result path, max GF) of every game of this benchmark that still has to be played."""
    map_name = sanitize_map_name(args.map)
    jobs = []
    for i in range(args.count):
        seats = [args.ai_a, args.ai_b] if i % 2 == 0 else [args.ai_b, args.ai_a]
        stem = f"{map_name}_{args.objective}_gf{args.max_gf}_{i:04d}_{seats[0]}-vs-{seats[1]}"
        result_path = out_dir / f"{stem}.json"
        seed = args.seed_start + i if args.seed_start is not None else random.SystemRandom().getrandbits(32)
        cmd = [str(beowulf_battle), "--map", args.map, "--objective", args.objective, "--maxGF", str(args.max_gf),
               "--result-json", str(result_path), "--random_init", str(seed), "--random_ai_init", str(seed)]
        for ai in seats:
            cmd += ["--ai", ai]
        if args.trace_armory_causes:
            cmd.append("--trace-armory-causes")
        elif args.trace_armories:
            cmd.append("--trace-armories")
        if args.keep_replays:
            cmd += ["--replay", str(result_path.with_suffix(".replay"))]
        if args.stats_interval:
            cmd += ["--stats-interval", str(args.stats_interval)]
        if args.beowulf_temperature is not None:
            cmd += ["--beowulf-temperature", str(args.beowulf_temperature)]
        if args.beowulf_decision_interval is not None:
            cmd += ["--beowulf-decision-interval", str(args.beowulf_decision_interval)]
        if args.beowulf_buildlocation:
            cmd += ["--beowulf-buildlocation", args.beowulf_buildlocation]
        if args.beowulf_nocandidate_fallback:
            cmd += ["--beowulf-nocandidate-fallback", args.beowulf_nocandidate_fallback]
        if args.beowulf_feasibility_check:
            cmd += ["--beowulf-feasibility-check", args.beowulf_feasibility_check]
        if args.beowulf_token_cooldown is not None:
            cmd += ["--beowulf-token-cooldown", str(args.beowulf_token_cooldown)]
        if args.beowulf_buildlocation_scope:
            cmd += ["--beowulf-buildlocation-scope", args.beowulf_buildlocation_scope]
        if args.beowulf_buildorder:
            cmd += ["--beowulf-buildorder", args.beowulf_buildorder]
        if args.beowulf_expansion_guard:
            cmd += ["--beowulf-expansion-guard", args.beowulf_expansion_guard]
        if args.beowulf_armory_site_check:
            cmd.append("--beowulf-armory-site-check")
        if args.beowulf_tool_reserve:
            cmd.append("--beowulf-tool-reserve")
        if args.beowulf_tool_demand:
            cmd.append("--beowulf-tool-demand")
        if args.trace_tools:
            cmd.append("--trace-tools")
        if args.beowulf_iron_demand:
            cmd.append("--beowulf-iron-demand")
        if args.beowulf_split_construction:
            cmd.append("--beowulf-split-construction")
        if args.beowulf_unified_construction:
            cmd.append("--beowulf-unified-construction")
        if args.beowulf_supply_guard:
            cmd += ["--beowulf-supply-guard", args.beowulf_supply_guard]
        if args.beowulf_warehouse_attack_check:
            cmd += ["--beowulf-warehouse-attack-check", args.beowulf_warehouse_attack_check]
        if args.beowulf_max_open_sites is not None:
            cmd += ["--beowulf-max-open-sites", str(args.beowulf_max_open_sites)]
        if args.beowulf_open_sites_exempt_military:
            cmd += ["--beowulf-open-sites-exempt-military", args.beowulf_open_sites_exempt_military]
        if args.beowulf_boards_per_extra_site is not None:
            cmd += ["--beowulf-boards-per-extra-site", str(args.beowulf_boards_per_extra_site)]
        if args.beowulf_military_site_rule:
            cmd += ["--beowulf-military-site-rule", args.beowulf_military_site_rule]
        if args.beowulf_usable_land_gain:
            cmd += ["--beowulf-usable-land-gain", args.beowulf_usable_land_gain]
        if args.beowulf_early_military_mask:
            cmd += ["--beowulf-early-military-mask", args.beowulf_early_military_mask]
        if args.beowulf_buildorder_model:
            cmd += ["--beowulf-buildorder-model", str(args.beowulf_buildorder_model.resolve())]
        if args.beowulf_buildlocation_model:
            cmd += ["--beowulf-buildlocation-model", str(args.beowulf_buildlocation_model.resolve())]
        if args.beowulf_attack_model:
            cmd += ["--beowulf-attack-model", str(args.beowulf_attack_model.resolve())]
        if args.beowulf_supply_model and args.beowulf_supply_model != "bundled":
            cmd += ["--beowulf-supply-model", args.beowulf_supply_model if args.beowulf_supply_model == "off"
                    else str(Path(args.beowulf_supply_model).resolve())]
        jobs.append((cmd, result_path, args.max_gf))

    if args.skip_existing:
        todo = [job for job in jobs if not is_valid_result(job[1], args.trace_armories, args.trace_armory_causes, args.trace_tools)]
        if len(todo) < len(jobs):
            print(f"Skipping {len(jobs) - len(todo)} game(s) with an existing result")
        jobs = todo
    return jobs


def run_games(beowulf_battle: Path, jobs: list, num_jobs: int, label: str) -> int:
    """Play the games (see make_games) with up to num_jobs in parallel. Returns the number of failed games."""
    if not jobs:
        return 0
    num_workers = max(1, min(num_jobs, len(jobs)))
    print(f"Running {len(jobs)} game(s) {label} with {num_workers} worker(s) ...", flush=True)
    slot_pool: queue.Queue[int] = queue.Queue()
    for slot in range(num_workers):
        slot_pool.put(slot)
    ui = ProgressUI(num_slots=num_workers, total_jobs=len(jobs))
    failed = 0

    def work() -> None:
        nonlocal failed
        with ThreadPoolExecutor(max_workers=num_workers) as executor:
            futures = [executor.submit(run_game, slot_pool, ui, beowulf_battle, cmd, path, max_gf)
                       for cmd, path, max_gf in jobs]
            for future in as_completed(futures):
                if future.result() != 0:
                    failed += 1

    ui.run(work)
    if failed:
        print(f"warning: {failed} game(s) failed, they are excluded from the summary", file=sys.stderr)
    return failed


def check_out_dir(args: argparse.Namespace, out_dir: Path) -> bool:
    if args.skip_existing and args.seed_start is None:
        print("error: --skip-existing needs --seed-start (resumed games must keep their seeds)", file=sys.stderr)
        return False
    if not args.skip_existing and any(p.name not in ("summary.json", "benchmark_args.json")
                                      for p in out_dir.glob("*.json")):
        print(f"error: {out_dir} already contains results; use a new --out-dir, --skip-existing "
              f"(resume) or --summarize-only", file=sys.stderr)
        return False
    return True


def play(args: argparse.Namespace, out_dir: Path) -> int:
    beowulf_battle = find_battle_binary(args)
    if beowulf_battle is None:
        return 1
    run_games(beowulf_battle, make_games(args, out_dir, beowulf_battle), args.jobs, f"{args.ai_a} vs. {args.ai_b}")
    return 0


def summarize(args: argparse.Namespace, out_dir: Path) -> dict:
    results = []
    for path in sorted(out_dir.glob("*.json")):
        if path.name in ("summary.json", "benchmark_args.json") or not is_valid_result(
                path, args.trace_armories, args.trace_armory_causes, args.trace_tools):
            continue
        with open(path) as f:
            res = json.load(f)
        res["_mirror_a_seat"] = mirror_a_seat(path)
        results.append(res)

    counts = {"win": 0, "loss": 0, "timeout_lead": 0, "timeout_behind": 0, "other": 0}
    finish_gfs = []
    stats = {args.ai_a: {k: [] for k in STAT_KEYS}, args.ai_b: {k: [] for k in STAT_KEYS}}
    # metrics[ai][checkpoint][metric] -> values; buildings[ai][type] -> values (buildings + sites)
    metrics = {args.ai_a: {}, args.ai_b: {}}
    metric_names = []
    buildings = {args.ai_a: {}, args.ai_b: {}}
    for res in results:
        players = res["players"]
        a_ids = [p["id"] for p in players if p["ai"] == args.ai_a]
        if args.ai_a == args.ai_b or len(a_ids) != 1:
            # Mirror matches: "A" is the seat the alternation gave it (seat 0 in even games, seat 1
            # in odd ones). Counting seat 0 as "A" measured the map's seat advantage instead.
            a_ids = [res["_mirror_a_seat"]]
        a_id = a_ids[0]
        if res["finished"]:
            finish_gfs.append(res["gf"])
            counts["win" if res["winner"] == a_id else "loss"] += 1
        elif res["leader"] is None:
            counts["other"] += 1
        else:
            counts["timeout_lead" if res["leader"] == a_id else "timeout_behind"] += 1
        for p in players:
            ai = args.ai_a if p["id"] == a_id else args.ai_b
            for k in STAT_KEYS:
                stats[ai][k].append(p["stats"].get(k, 0))
            if "buildings" in p:
                for idx, name in enumerate(ALL_BUILDING_TYPES):
                    count = p["buildings"][idx] + p["building_sites"][idx]
                    buildings[ai].setdefault(name, []).append(count)
        series = res.get("series")
        if series:
            metric_names = series["metric_names"]
            for p in players:
                ai = args.ai_a if p["id"] == a_id else args.ai_b
                steps = series["players"][p["id"]]
                for cp in args.checkpoints:
                    # last recorded step at or before the checkpoint; skip games that ended earlier
                    idx = max((i for i, gf in enumerate(series["gf"]) if gf <= cp), default=None)
                    if idx is None or series["gf"][-1] < cp:
                        continue
                    for name, value in zip(metric_names, steps[idx]):
                        metrics[ai].setdefault(str(cp), {}).setdefault(name, []).append(value)

    n = len(results)
    score = counts["win"] + counts["timeout_lead"]
    lo, hi = wilson_interval(score, n)
    return {
        "ai_a": args.ai_a,
        "ai_b": args.ai_b,
        "map": args.map,
        "objective": args.objective,
        "max_gf": args.max_gf,
        "games": n,
        # games whose beowulf-battle process failed (e.g. crashed) -> log but no result JSON
        "crashed": sum(1 for log in out_dir.glob("*.log") if not log.with_suffix(".json").exists()),
        "counts": counts,
        "score": score / n if n else None,
        "score_ci95": [lo, hi],
        "mean_finish_gf": mean(finish_gfs) if finish_gfs else None,
        "mean_end_stats": {ai: {k: (mean(v) if v else None) for k, v in s.items()} for ai, s in stats.items()},
        "metric_names": metric_names,
        "mean_metrics_at": {ai: {cp: {k: mean(v) for k, v in m.items()} for cp, m in per_ai.items()}
                            for ai, per_ai in metrics.items()},
        "games_reaching_checkpoint": {cp: len(next(iter(m.values()), []))
                                      for cp, m in metrics[args.ai_a].items()},
        "mean_end_buildings": {ai: {k: mean(v) for k, v in b.items()} for ai, b in buildings.items()},
    }


def print_summary(s: dict) -> None:
    c = s["counts"]
    print(f"\n{s['ai_a']} vs. {s['ai_b']} on {Path(s['map']).name} ({s['objective']}, max {s['max_gf']} GF), "
          f"{s['games']} game(s)")
    print(f"  decisive:  {c['win']} won / {c['loss']} lost"
          + (f"  (mean finish at GF {s['mean_finish_gf']:.0f})" if s["mean_finish_gf"] else ""))
    print(f"  timeouts:  {c['timeout_lead']} leading / {c['timeout_behind']} behind (by land)"
          + (f", {c['other']} undecided" if c["other"] else ""))
    if s.get("crashed"):
        print(f"  CRASHED:   {s['crashed']} game(s) without a result (see their .log)")
    if s["games"]:
        lo, hi = s["score_ci95"]
        print(f"  score:     {s['score']:.2f}  (95% CI {lo:.2f}-{hi:.2f}; 0.5 = on par)")
    print("  mean end stats:")
    print("    " + f"{'':10}" + "".join(f"{k:>13}" for k in STAT_KEYS))
    for ai, st in s["mean_end_stats"].items():
        print("    " + f"{ai:10}" + "".join(f"{(v if v is not None else float('nan')):13.1f}" for v in st.values()))
    ai_a, ai_b = s["ai_a"], s["ai_b"]
    metrics = s.get("mean_metrics_at", {})
    for cp, n in s.get("games_reaching_checkpoint", {}).items():
        a, b = metrics[ai_a].get(cp, {}), metrics[ai_b].get(cp, {})
        print(f"  economy metrics at GF {cp} ({n} game(s)):  {ai_a} / {ai_b}")
        for name in s["metric_names"]:
            if name in a and name in b:
                print(f"    {name:22} {a[name]:10.1f} / {b[name]:10.1f}")
    bld = s.get("mean_end_buildings", {})
    if bld.get(ai_a):
        print(f"  mean end buildings (incl. sites), types with a difference >= 1:  {ai_a} / {ai_b}")
        for name in ALL_BUILDING_TYPES:
            a, b = bld[ai_a].get(name, 0.0), bld[ai_b].get(name, 0.0)
            if abs(a - b) >= 1:
                print(f"    {name:22} {a:10.1f} / {b:10.1f}")


def main() -> int:
    args = parse_args()
    out_dir = args.out_dir.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    if not args.summarize_only:
        if not check_out_dir(args, out_dir):
            return 1
        # What was benchmarked, for the progress dashboard and later comparisons.
        write_json_atomic(out_dir / "benchmark_args.json", recorded_args(args))
        ret = play(args, out_dir)
        if ret:
            return ret
    summary = summarize(args, out_dir)
    write_json_atomic(out_dir / "summary.json", summary)
    print_summary(summary)
    print(f"\nSummary written to {out_dir / 'summary.json'}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
