#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.9"
# dependencies = []
# ///
"""Summarize a full_training/run.sh run directory into report.md (+ CSV tables).

    ./analysis/summarize_run.py .tmp/full/<run>                # writes <run>/report.md, bench_table.csv
    ./analysis/summarize_run.py .tmp/full/<run> --best-iter    # print the best PPO eval iteration

Sources (all optional, missing parts are skipped):
  bench/<variant>/<map>/summary.json   analysis/benchmark.py results (real beowulf-battle runtime)
  ppo/eval.csv, ppo/metrics.csv        train_ppo.py evaluation/training statistics
  maps_train.txt, maps_holdout.txt     map split actually used (after the map check)
  stages.tsv                           stage durations
"""

import argparse
import csv
import json
import math
import sys
from pathlib import Path

EARLY_END_FRACTION = 0.25
CHECKPOINT_METRICS = ["country", "military", "produced_weapons", "productivity", "territory_resources"]


def read_lines(path: Path):
    return [l.strip() for l in path.read_text().splitlines() if l.strip()] if path.exists() else []


def map_label(map_path: str) -> str:
    return Path(map_path).stem


def load_bench(run: Path):
    """{variant: {map: summary}}; each summary gets the per-game result JSONs as `_games`."""
    out = {}
    for summary in sorted((run / "bench").glob("*/*/summary.json")):
        with open(summary) as f:
            s = json.load(f)
        s["_games"] = []
        for game in sorted(summary.parent.glob("*.json")):
            if game.name in ("summary.json", "benchmark_args.json"):
                continue
            try:
                with open(game) as f:
                    s["_games"].append(json.load(f))
            except (OSError, json.JSONDecodeError):
                pass
        out.setdefault(summary.parent.parent.name, {})[summary.parent.name] = s
    return out


def end_stats(games, ai_a, ai_b):
    """(#games decided before EARLY_END_FRACTION of max GF, mean country ratio ai_a/ai_b at the end of
    *every* game) -- unlike the checkpoint ratios not biased towards the games that lasted long."""
    early, ratios = 0, []
    for g in games:
        players = {p.get("ai"): p for p in g.get("players", [])}
        if ai_a not in players or ai_b not in players:
            continue
        if g.get("finished") and g.get("gf", 0) < EARLY_END_FRACTION * g.get("max_gf", 0):
            early += 1
        ratios.append(ratio(players[ai_a]["stats"].get("country", 0), players[ai_b]["stats"].get("country", 0)))
    return early, mean(ratios)


def ratio(a, b):
    return a / b if b else float("nan")


def bench_rows(bench, train_maps, holdout_maps):
    rows = []
    for variant, per_map in bench.items():
        for m, s in sorted(per_map.items()):
            ai_a, ai_b = s.get("ai_a", "beowulf"), s.get("ai_b", "aijh")
            c = s.get("counts", {})
            row = {"variant": variant, "map": m,
                   "split": "train" if m in train_maps else "holdout" if m in holdout_maps else "?",
                   "games": s.get("games", 0), "score": s.get("score") if s.get("score") is not None else float("nan"),
                   "win": c.get("win", 0), "loss": c.get("loss", 0),
                   "lead": c.get("timeout_lead", 0), "behind": c.get("timeout_behind", 0),
                   "crash": s.get("crashed", 0), "other": c.get("other", 0)}
            row["early_end"], row["country_ratio@end"] = end_stats(s.get("_games", []), ai_a, ai_b)
            for gf, n in s.get("games_reaching_checkpoint", {}).items():
                row[f"games@{int(gf) // 1000}k"] = n
            mm = s.get("mean_metrics_at", {})
            for gf in sorted(mm.get(ai_a, {}), key=int):
                a, b = mm[ai_a][gf], mm.get(ai_b, {}).get(gf, {})
                for k in CHECKPOINT_METRICS:
                    row[f"{k}@{int(gf) // 1000}k"] = a.get(k, float("nan"))
                    row[f"{k}_ratio@{int(gf) // 1000}k"] = ratio(a.get(k, 0), b.get(k, 0))
            rows.append(row)
    return rows


def mean(xs):
    xs = [x for x in xs if isinstance(x, (int, float)) and not math.isnan(x)]
    return sum(xs) / len(xs) if xs else float("nan")


def fmt(x, digits=2):
    if isinstance(x, float):
        return "–" if math.isnan(x) else f"{x:.{digits}f}"
    return str(x)


def md_table(header, rows):
    lines = ["| " + " | ".join(header) + " |", "|" + "---|" * len(header)]
    lines += ["| " + " | ".join(fmt(c) for c in r) + " |" for r in rows]
    return "\n".join(lines)


def read_eval(run: Path):
    path = run / "ppo" / "eval.csv"
    if not path.exists():
        return []
    with open(path) as f:
        return list(csv.DictReader(f))


def best_iteration(eval_rows, train_maps, mode="runtime"):
    """Iteration (> 0) with the highest mean land ratio (country / opponent country, i.e. what the
    benchmark score is based on) over the *training* maps in `mode` (holdout maps are not used for
    model selection; run2 selected by phi_diff, which over-weighted military and picked the iteration
    that was worst on land). Returns (iteration, ratio) or (None, nan)."""
    per_iter = {}
    for r in eval_rows:
        if r.get("mode") != mode or r.get("map") in ("ALL", None) or r["map"] not in train_maps:
            continue
        it = int(r["iteration"])
        if it > 0:
            per_iter.setdefault(it, []).append(float(r["country"]) / max(float(r["opp_country"]), 1.0))
    if not per_iter:
        return None, float("nan")
    it = max(per_iter, key=lambda i: mean(per_iter[i]))
    return it, mean(per_iter[it])


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("run_dir", type=Path)
    ap.add_argument("--best-iter", action="store_true",
                    help="Only print the best PPO eval iteration (runtime mode, train maps) and exit")
    ap.add_argument("--mode", default="runtime", help="Eval mode used for --best-iter (default: runtime)")
    args = ap.parse_args()
    run = args.run_dir.resolve()

    train_maps = [map_label(m) for m in read_lines(run / "maps_train.txt")]
    holdout_maps = [map_label(m) for m in read_lines(run / "maps_holdout.txt")]
    eval_rows = read_eval(run)

    if args.best_iter:
        it, _ = best_iteration(eval_rows, set(train_maps), args.mode)
        if it is None:
            return 1
        print(it)
        return 0

    out = ["# Beowulf full training report", "", f"Run: `{run}`", ""]
    info = run / "logs" / "00_env.log"
    if info.exists():
        out += ["## Environment", "", "```", *info.read_text().splitlines()[:60], "```", ""]
    out += [f"Train maps ({len(train_maps)}): {', '.join(train_maps)}  ",
            f"Holdout maps ({len(holdout_maps)}): {', '.join(holdout_maps)}", ""]

    stages = run / "stages.tsv"
    if stages.exists():
        rows = [l.split("\t") for l in read_lines(stages)]
        out += ["## Stages", "", md_table(["stage", "status", "seconds"], [r[:3] for r in rows]), ""]

    # --- Benchmarks ---
    rows = bench_rows(load_bench(run), set(train_maps), set(holdout_maps))
    if rows:
        keys = list(dict.fromkeys(k for r in rows for k in r))
        with open(run / "bench_table.csv", "w", newline="") as f:
            w = csv.DictWriter(f, fieldnames=keys)
            w.writeheader()
            w.writerows(rows)
        gf_tags = sorted({k.split("@")[1] for k in keys if "@" in k and k.endswith("k")}, key=lambda t: int(t[:-1]))
        last = gf_tags[-1] if gf_tags else None
        variants = list(dict.fromkeys(r["variant"] for r in rows))
        out += ["## Benchmarks vs. AIJH (beowulf-battle runtime)", "",
                "Score = (wins + timeout leads) / games as in analysis/benchmark.py. `early` = games decided "
                f"before {EARLY_END_FRACTION:.0%} of the GF limit. `country ratio@end` = Beowulf/AIJH land at the "
                "end of every game; the @-checkpoint ratios only average the games that reached that GF "
                f"(`games@{last}`), i.e. they are biased towards games Beowulf survived "
                "(country = land, weapons = produced weapons).", ""]
        header = ["variant", "split", "maps", "games", "score", "W", "L", "crash", "early", "country ratio@end"]
        if last:
            header += [f"games@{last}", f"country ratio@{last}", f"military ratio@{last}", f"weapons ratio@{last}",
                       f"productivity@{last}"]
        table = []
        for v in variants:
            for split in ("train", "holdout"):
                rs = [r for r in rows if r["variant"] == v and r["split"] == split]
                if not rs:
                    continue
                t = [v, split, len(rs), sum(r["games"] for r in rs), mean([r["score"] for r in rs]),
                     sum(r["win"] for r in rs), sum(r["loss"] for r in rs), sum(r["crash"] for r in rs),
                     sum(r["early_end"] for r in rs), mean([r["country_ratio@end"] for r in rs])]
                if last:
                    t += [sum(r.get(f"games@{last}", 0) for r in rs),
                          mean([r.get(f"country_ratio@{last}") for r in rs]),
                          mean([r.get(f"military_ratio@{last}") for r in rs]),
                          mean([r.get(f"produced_weapons_ratio@{last}") for r in rs]),
                          mean([r.get(f"productivity@{last}") for r in rs])]
                table.append(t)
        out += [md_table(header, table), ""]
        out += ["### Per map (score / country ratio at the end of the games)", ""]
        maps = list(dict.fromkeys(r["map"] for r in rows))
        per = {(r["variant"], r["map"]): r for r in rows}
        mrows = []
        for m in maps:
            line = [m, "train" if m in train_maps else "holdout"]
            for v in variants:
                r = per.get((v, m))
                line.append("–" if r is None else
                            f"{r['score']:.2f} / {fmt(r['country_ratio@end'])}")
            mrows.append(line)
        out += [md_table(["map", "split"] + variants, mrows), "", "Full table: `bench_table.csv`", ""]

    # --- PPO ---
    if eval_rows:
        out += ["## PPO evaluation (train_ppo.py, fixed seeds, seat-swapped)", ""]
        modes = list(dict.fromkeys(r["mode"] for r in eval_rows))
        for mode in modes:
            it, score = best_iteration(eval_rows, set(train_maps), mode)
            out.append(f"- best `{mode}` iteration on train maps: {it} (mean land ratio {fmt(score)})")
        out.append("")
        header = ["iteration", "mode", "phi_diff train", "phi_diff holdout", "country ALL", "wins", "losses",
                  "noop_rate"]
        table = []
        groups = {}
        for r in eval_rows:
            groups.setdefault((int(r["iteration"]), r["mode"]), []).append(r)
        for (it, mode), rs in sorted(groups.items()):
            all_row = next((r for r in rs if r.get("map") == "ALL"), rs[0])
            table.append([it, mode,
                          mean([float(r["phi_diff"]) for r in rs if r["map"] in train_maps]),
                          mean([float(r["phi_diff"]) for r in rs if r["map"] in holdout_maps]),
                          float(all_row["country"]), all_row["wins"], all_row["losses"],
                          float(all_row["noop_rate"])])
        out += [md_table(header, table), ""]

    metrics = run / "ppo" / "metrics.csv"
    if metrics.exists():
        with open(metrics) as f:
            m = list(csv.DictReader(f))
        if m:
            cols = ["iteration", "mean_final_phi", "mean_final_country", "noop_rate", "entropy_bo", "kl_ref",
                    "approx_kl", "explained_variance", "rollout_seconds"]
            step = max(1, len(m) // 20)
            sel = m[::step] + ([m[-1]] if (len(m) - 1) % step else [])
            out += ["## PPO training statistics (every ~5 %)", "",
                    md_table(cols, [[r.get(c, "") if c == "iteration" else float(r.get(c) or "nan") for c in cols]
                                    for r in sel]), ""]

    (run / "report.md").write_text("\n".join(out) + "\n")
    print(f"wrote {run / 'report.md'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
