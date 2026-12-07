#!/usr/bin/env python3
"""Render the Beowulf progress dashboard: one self-contained static HTML page.

    ./analysis/progress_dashboard.py            # -> .tmp/progress/index.html
    ./analysis/progress_dashboard.py --out x.html

Sources (all optional, missing ones are skipped):
- `progress.json`: phases/steps and their states, targets, best variant.
- `.tmp/eval/<variant>/`: frozen-protocol results (`analysis/eval_protocol.sh`): `variant.json` plus
  `<map>/summary.json` and per-game result JSONs.
- `.tmp/jobs/*/status.json`: jobs.py job states and heartbeats.
- `.tmp/ppo/*/metrics.csv` and `.tmp/full/*/ppo/metrics.csv`: PPO training curves.
- `git ls-tree`: the largest tracked files (mergeability).

jobs/jobs.py re-renders the page after every job. The page reloads itself every 60 s, so a browser
tab left open stays current (from Windows: \\\\wsl$\\<distro>\\...\\.tmp\\progress\\index.html).
Standard library only.
"""
from __future__ import annotations

import argparse
import csv
import html
import json
import math
import re
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path

BEOWULF_DIR = Path(__file__).resolve().parents[1]
REPO_DIR = BEOWULF_DIR.parents[1]
sys.path.insert(0, str(BEOWULF_DIR))
from common.feature_names import ALL_BUILDING_TYPES  # noqa: E402

TMP = BEOWULF_DIR / ".tmp"
# Buildings whose counts explain most of the gap to AIJH so far (supply chain, military, storage).
KEY_BUILDINGS = ["Farm", "Well", "Mill", "Brewery", "Armory", "Ironsmelter", "Mint", "Barracks", "Guardhouse",
                 "Watchtower", "Fortress", "Storehouse"]
PPO_CURVES = [("mean_final_country", "final land"), ("mean_final_phi", "final Φ"), ("kl_ref", "KL to init"),
              ("entropy_bo", "BuildOrder entropy"), ("noop_rate", "NoOp rate"),
              ("mean_sites_unconnectable", "unconnectable sites")]
STALE_S = 120


# --- data ---------------------------------------------------------------------------------------

def read_json(path: Path):
    try:
        with open(path) as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def wilson(successes: float, n: int, z: float = 1.96):
    if n == 0:
        return (math.nan, math.nan)
    p = successes / n
    denom = 1 + z * z / n
    centre = (p + z * z / (2 * n)) / denom
    half = z * math.sqrt(p * (1 - p) / n + z * z / (4 * n * n)) / denom
    return (centre - half, centre + half)


def mean(xs):
    xs = [x for x in xs if x is not None and not (isinstance(x, float) and math.isnan(x))]
    return sum(xs) / len(xs) if xs else math.nan


def map_name(path: str) -> str:
    return Path(path.replace("\\", "/")).stem


def load_games(map_dir: Path):
    games = []
    for p in sorted(map_dir.glob("*.json")):
        if p.name in ("summary.json", "benchmark_args.json"):
            continue
        g = read_json(p)
        if g and "players" in g:
            # Mirror matches: A is in seat 0 for even game indices, seat 1 for odd ones (benchmark.py).
            idx = p.stem.split("_")[-2] if p.stem.count("_") >= 2 else "0"
            g["_mirror_a_seat"] = int(idx) % 2 if idx.isdigit() else 0
            games.append(g)
    return games


def game_outcome(g, a_id):
    """1 if AI A scored (won, or led on land at the GF limit), else 0. Same rule as benchmark.py."""
    if g.get("finished"):
        return 1 if g.get("winner") == a_id else 0
    return 1 if g.get("leader") == a_id else 0


def a_and_b(g, ai_a, ai_b):
    players = g["players"]
    a = [p for p in players if p["ai"] == ai_a]
    if ai_a == ai_b or len(a) != 1:
        a = [p for p in players if p["id"] == g.get("_mirror_a_seat", 0)]
    a = a[0]
    b = next(p for p in players if p["id"] != a["id"])
    return a, b


def land_ratio(rows):
    """Total land of A / total land of B at game end. A mean of per-game ratios explodes when one
    side is nearly wiped out (e.g. 179 on Suempfe in the AIJH mirror); the ratio of totals doesn't."""
    if not rows:
        return math.nan
    return sum(r["land_a"] for r in rows) / max(sum(r["land_b"] for r in rows), 1)


def usable_land_ratio(rows):
    """land_ratio without water (only games whose result has usable_land)."""
    rows = [r for r in rows if r.get("usable_a") is not None]
    if not rows:
        return math.nan
    return sum(r["usable_a"] for r in rows) / max(sum(r["usable_b"] for r in rows), 1)


def load_variant(vdir: Path):
    meta = read_json(vdir / "variant.json") or {"variant": vdir.name}
    train = {map_name(m) for m in meta.get("train_maps", [])}
    holdout = {map_name(m) for m in meta.get("holdout_maps", [])}
    expected_maps = [map_name(m) for m in meta.get("train_maps", []) + meta.get("holdout_maps", [])]
    per_map = {}
    for mdir in sorted(d for d in vdir.iterdir() if d.is_dir()):
        bargs = read_json(mdir / "benchmark_args.json") or {}
        ai_a, ai_b = bargs.get("ai_a", "beowulf"), bargs.get("ai_b", "aijh")
        games = load_games(mdir)
        rows = []
        for g in games:
            a, b = a_and_b(g, ai_a, ai_b)
            ca, cb = a["stats"].get("country", 0), b["stats"].get("country", 0)
            row = {"score": game_outcome(g, a["id"]), "land_a": ca, "land_b": cb,
                   "a_military": a["stats"].get("military", 0), "b_military": b["stats"].get("military", 0),
                   "gf": g.get("gf", 0),
                   # Land without water (result JSONs since 2026-12-07); None for older games.
                   "usable_a": a.get("usable_land"), "usable_b": b.get("usable_land")}
            for side, p in (("a", a), ("b", b)):
                if "buildings" in p:
                    for idx, name in enumerate(ALL_BUILDING_TYPES):
                        if name in KEY_BUILDINGS:
                            row[f"{side}_{name}"] = p["buildings"][idx] + p["building_sites"][idx]
            rows.append(row)
        crashed = sum(1 for log in mdir.glob("*.log") if not log.with_suffix(".json").exists())
        per_map[mdir.name] = {"rows": rows, "crashed": crashed,
                              "split": "holdout" if mdir.name in holdout else "train",
                              "mtime": max((p.stat().st_mtime for p in mdir.glob("*.json")), default=0)}
    for m in expected_maps:
        per_map.setdefault(m, {"rows": [], "crashed": 0, "split": "holdout" if m in holdout else "train",
                               "mtime": 0})

    def pool(split):
        rows = [r for m in per_map.values() if m["split"] == split for r in m["rows"]]
        n = len(rows)
        s = sum(r["score"] for r in rows)
        return {"games": n, "score": s / n if n else math.nan, "ci": wilson(s, n),
                "land_ratio": land_ratio(rows),
                "military_ratio": (sum(r["a_military"] for r in rows) / max(sum(r["b_military"] for r in rows), 1)
                                   if rows else math.nan),
                "buildings": {b: (mean([r.get(f"a_{b}") for r in rows]), mean([r.get(f"b_{b}") for r in rows]))
                              for b in KEY_BUILDINGS}}

    count = meta.get("count") or 0
    expected = count * len(expected_maps)
    done = sum(len(m["rows"]) for m in per_map.values())
    return {"name": vdir.name, "meta": meta, "maps": per_map, "train": pool("train"), "holdout": pool("holdout"),
            "expected": expected, "done": done,
            "last_update": max((m["mtime"] for m in per_map.values()), default=0)}


def load_jobs():
    jobs = []
    for d in sorted((TMP / "jobs").glob("*")):
        st = read_json(d / "status.json")
        if not st:
            continue
        state = st.get("state", "?")
        hb = st.get("heartbeat")
        age = None
        if hb:
            age = (datetime.now(timezone.utc) - datetime.fromisoformat(hb)).total_seconds()
        if state in ("running", "stopping") and age is not None and age > STALE_S:
            state = "interrupted"
        last = ""
        try:
            with open(d / "log", "rb") as f:
                f.seek(0, 2)
                f.seek(max(0, f.tell() - 4000))
                lines = [ln for ln in f.read().decode(errors="replace").splitlines() if ln.strip()]
                last = lines[-1][-160:] if lines else ""
        except OSError:
            pass
        progress = job_progress(d, lines if last else [])
        jobs.append({"name": d.name, "state": state, "runs": st.get("runs", 0), "started": st.get("started"),
                     "heartbeat": hb, "age": age, "exit": st.get("exit_code"), "last": last, "progress": progress})
    return jobs


PROGRESS_RE = re.compile(r"\[(\d+)/(\d+)[,\]]")
EPOCH_RE = re.compile(r"^epoch\s+(\d+)")
ITER_RE = re.compile(r"^iter\s+(\d+)")
STAGE_RE = re.compile(r"^=== \[[^\]]*\] (\S+): (\S+)")


def job_progress(job_dir: Path, tail_lines):
    """Best-effort progress of a job from its log: (fraction or None, label)."""
    job = read_json(job_dir / "job.json") or {}
    cmd = " ".join(job.get("cmd", []))
    stage = next((m for m in map(STAGE_RE.match, reversed(tail_lines)) if m), None)
    games = next((m for m in map(PROGRESS_RE.search, reversed(tail_lines)) if m), None)
    epoch = next((m for m in map(EPOCH_RE.match, reversed(tail_lines)) if m), None)
    iteration = next((m for m in map(ITER_RE.match, reversed(tail_lines)) if m), None)
    if iteration:
        total = re.search(r"--iterations\s+(\d+)", cmd)
        if total:
            k, n = int(iteration.group(1)), int(total.group(1))
            return min(1.0, k / n), f"PPO iteration {k} of {n}"
    if epoch:
        total = re.search(r"--epochs\s+(\d+)", cmd)
        if total:
            k, n = int(epoch.group(1)), int(total.group(1))
            return min(1.0, k / n), f"epoch {k} of {n}"
    if games:
        k, n = int(games.group(1)), int(games.group(2))
        label = f"{k} of {n} games"
        if stage:
            label = f"{stage.group(1)} · {stage.group(2)} · {label}"
        return (k / n if n else None), label
    if stage:
        return None, f"{stage.group(1)} · {stage.group(2)}"
    return None, ""


def load_noteworthy():
    """Noteworthy games prepared by analysis/make_replay.py (newest first)."""
    entries = []
    for d in sorted((TMP / "noteworthy").glob("*"), reverse=True):
        notes = d / "NOTES.md"
        if not (d / "game.replay").exists() or not notes.exists():
            continue
        lines = [ln.strip() for ln in notes.read_text().splitlines() if ln.strip()]
        summary = next((ln for ln in lines[1:] if not ln.startswith("#")), "")
        entries.append({"name": d.name, "summary": summary,
                        "cmd": f"{BEOWULF_DIR / 'tools' / 'view_replay.sh'} {d.name}"})
    return entries


def load_ppo_runs():
    runs = []
    for csv_path in sorted(list(TMP.glob("ppo/*/metrics.csv")) + list(TMP.glob("full/*/ppo/metrics.csv"))):
        by_iter = {}
        try:
            with open(csv_path, newline="") as f:
                for r in csv.DictReader(f):
                    try:
                        by_iter[int(r["iteration"])] = r  # resumed runs may repeat an iteration: keep the last
                    except (KeyError, ValueError):
                        pass
        except OSError:
            continue
        if not by_iter:
            continue
        iters = sorted(by_iter)
        series = {}
        for key, _ in PPO_CURVES:
            vals = []
            for i in iters:
                try:
                    vals.append(float(by_iter[i].get(key) or "nan"))
                except ValueError:
                    vals.append(math.nan)
            series[key] = vals
        runs.append({"name": str(csv_path.parent.relative_to(TMP)), "iters": iters, "series": series})
    return runs


def largest_branch_files(base: str, limit=8):
    """Largest files this branch added or changed relative to the upstream base commit (upstream's
    own game data isn't our concern), including files that only exist in intermediate commits."""
    def git(*args):
        return subprocess.run(["git", "-C", str(REPO_DIR), *args], capture_output=True, text=True,
                              check=True).stdout
    try:
        objects = git("rev-list", "--objects", f"{base}..HEAD")
        batch = subprocess.run(["git", "-C", str(REPO_DIR), "cat-file",
                                "--batch-check=%(objecttype) %(objectsize) %(rest)"],
                               input=objects, capture_output=True, text=True, check=True).stdout
        in_head = set(git("ls-tree", "-r", "--name-only", "HEAD").splitlines())
    except (OSError, subprocess.CalledProcessError):
        return []
    files = {}
    for line in batch.splitlines():
        parts = line.split(" ", 2)
        if len(parts) == 3 and parts[0] == "blob" and parts[2]:
            size, path = int(parts[1]), parts[2]
            files[path] = max(files.get(path, 0), size)
    rows = [(size, path, path in in_head) for path, size in files.items()]
    return sorted(rows, reverse=True)[:limit]


# --- rendering ----------------------------------------------------------------------------------

def esc(x) -> str:
    return html.escape(str(x))


def fmt(x, digits=2):
    if x is None or (isinstance(x, float) and math.isnan(x)):
        return "–"
    return f"{x:.{digits}f}"


def ago(seconds):
    if seconds is None:
        return "–"
    if seconds < 90:
        return f"{seconds:.0f} s ago"
    if seconds < 5400:
        return f"{seconds / 60:.0f} min ago"
    if seconds < 172800:
        return f"{seconds / 3600:.1f} h ago"
    return f"{seconds / 86400:.0f} d ago"


STATUS_ICON = {"done": "✓", "running": "●", "todo": "○", "blocked": "■", "skipped": "–"}


def render_steps(progress):
    out = []
    current = None
    for ph in progress.get("phases", []):
        steps = ph.get("steps", [])
        n_done = sum(1 for s in steps if s.get("status") == "done")
        state = "done" if steps and n_done == len(steps) else ("running" if any(
            s.get("status") in ("running", "done") for s in steps) else "todo")
        out.append(f'<details class="phase {state}" {"open" if state == "running" else ""}>'
                   f'<summary><span class="ph-id">Phase {esc(ph["id"])}</span> {esc(ph["title"])}'
                   f'<span class="ph-count">{n_done}/{len(steps)}</span></summary><ul class="steps">')
        for s in steps:
            st = s.get("status", "todo")
            if st == "running" and current is None:
                current = s
            note = f' <span class="note">{esc(s["note"])}</span>' if s.get("note") else ""
            out.append(f'<li class="step {esc(st)}"><span class="icon">{STATUS_ICON.get(st, "?")}</span>'
                       f'<span class="sid">{esc(s["id"])}</span> {esc(s["title"])}{note}</li>')
        out.append("</ul></details>")
    return "\n".join(out), current


def bar_chart(variants, key, target, label, vmax):
    """Horizontal bars per variant (train + held-out) with 95 % CI whiskers (score only) and a target line."""
    if not variants:
        return '<p class="empty">No protocol results yet.</p>'
    row_h, pad_l, width = 22, 170, 640
    plot_w = width - pad_l - 50
    rows = []
    for v in variants:
        for split in ("train", "holdout"):
            rows.append((v, split))
    height = len(rows) * row_h + 34
    x = lambda val: pad_l + max(0.0, min(val, vmax)) / vmax * plot_w  # noqa: E731
    parts = [f'<svg viewBox="0 0 {width} {height}" class="chart" role="img" aria-label="{esc(label)}">']
    for t in [i * vmax / 4 for i in range(5)]:
        parts.append(f'<line x1="{x(t):.1f}" y1="8" x2="{x(t):.1f}" y2="{height - 22}" class="grid"/>'
                     f'<text x="{x(t):.1f}" y="{height - 8}" class="tick" text-anchor="middle">{t:.2g}</text>')
    for i, (v, split) in enumerate(rows):
        y = 10 + i * row_h
        pool = v[split]
        val = pool[key]
        if split == "train":
            parts.append(f'<text x="{pad_l - 8}" y="{y + 15}" class="vlabel" text-anchor="end">'
                         f'{esc(v["name"][:22])}</text>')
        cls = "bar-train" if split == "train" else "bar-holdout"
        if not math.isnan(val):
            parts.append(f'<rect x="{pad_l}" y="{y + 3}" width="{x(val) - pad_l:.1f}" height="{row_h - 8}" '
                         f'class="{cls}" rx="2"><title>{esc(v["name"])} {split}: {fmt(val)} '
                         f'({pool["games"]} games)</title></rect>')
            if key == "score" and pool["games"]:
                lo, hi = pool["ci"]
                cy = y + row_h / 2 - 1
                parts.append(f'<line x1="{x(lo):.1f}" y1="{cy}" x2="{x(hi):.1f}" y2="{cy}" class="ci"/>'
                             f'<line x1="{x(lo):.1f}" y1="{cy - 4}" x2="{x(lo):.1f}" y2="{cy + 4}" class="ci"/>'
                             f'<line x1="{x(hi):.1f}" y1="{cy - 4}" x2="{x(hi):.1f}" y2="{cy + 4}" class="ci"/>')
            label_x = x(max(val, pool["ci"][1])) if key == "score" and pool["games"] else x(val)
            parts.append(f'<text x="{label_x + 5:.1f}" y="{y + 15}" class="val">{fmt(val)}</text>')
    parts.append(f'<line x1="{x(target):.1f}" y1="4" x2="{x(target):.1f}" y2="{height - 22}" class="target"/>'
                 f'<text x="{x(target) + 4:.1f}" y="12" class="target-label">target {target:g}</text>')
    parts.append("</svg>")
    legend = ('<div class="legend"><span class="sw bar-train"></span>train maps'
              '<span class="sw bar-holdout"></span>held-out maps</div>')
    return legend + "".join(parts)


def sparkline(values, width=210, height=54):
    pts = [(i, v) for i, v in enumerate(values) if not math.isnan(v)]
    if len(pts) < 2:
        return '<span class="empty">–</span>'
    lo, hi = min(v for _, v in pts), max(v for _, v in pts)
    span = (hi - lo) or 1.0
    n = len(values) - 1 or 1
    coords = " ".join(f"{4 + i / n * (width - 8):.1f},{height - 14 - (v - lo) / span * (height - 22):.1f}"
                      for i, v in pts)
    return (f'<svg viewBox="0 0 {width} {height}" class="spark"><polyline points="{coords}" class="line"/>'
            f'<text x="4" y="{height - 2}" class="tick">{lo:.3g}</text>'
            f'<text x="{width - 4}" y="{height - 2}" class="tick" text-anchor="end">last {pts[-1][1]:.3g} · max {hi:.3g}</text>'
            "</svg>")


def render(progress, variants, jobs, ppo_runs, big_files, noteworthy=()):
    now = datetime.now()
    steps_html, current = render_steps(progress)
    targets = progress.get("targets", {})
    t_score, t_land = targets.get("score", 0.5), targets.get("land_ratio", 1.0)
    complete = [v for v in variants if not v["meta"].get("quick")]
    complete.sort(key=lambda v: v["meta"].get("started", ""))
    best_name = progress.get("best_variant")
    best = next((v for v in complete if v["name"] == best_name), None)
    if best is None and complete:
        scored = [v for v in complete if not math.isnan(v["holdout"]["score"]) and v["name"] != "aijh_mirror"]
        best = max(scored, key=lambda v: v["holdout"]["score"], default=None)

    def kpi(title, value, sub, ok=None):
        cls = "" if ok is None else (" ok" if ok else " bad")
        return f'<div class="kpi{cls}"><div class="kpi-t">{esc(title)}</div><div class="kpi-v">{value}</div>' \
               f'<div class="kpi-s">{sub}</div></div>'

    kpis = []
    if current:
        kpis.append(kpi("Current step", esc(current["id"]), esc(current["title"])))
    else:
        nxt = next((s for ph in progress.get("phases", []) for s in ph.get("steps", [])
                    if s.get("status") == "todo"), None)
        if nxt:
            kpis.append(kpi("Next step", esc(nxt["id"]), esc(nxt["title"])))
    if best:
        h = best["holdout"]
        lo, hi = h["ci"]
        h, t = best["holdout"], best["train"]
        lo, hi = h["ci"]
        kpis.append(kpi("Score (training / held-out)", f'{fmt(t["score"])} / {fmt(h["score"])}',
                        f'{esc(best["name"])} · 0.5 = as strong as AIJH · held-out 95 % CI {fmt(lo)}–{fmt(hi)}',
                        ok=(not math.isnan(lo) and lo > t_score)))
        kpis.append(kpi("Land vs. AIJH (training / held-out)", f'{fmt(t["land_ratio"])} / {fmt(h["land_ratio"])}',
                        f'Beowulf land / AIJH land at game end · 1.0 = equal · {t["games"] + h["games"]} games',
                        ok=(not math.isnan(h["land_ratio"]) and h["land_ratio"] > t_land)))
    else:
        kpis.append(kpi("Quality", "–", "no frozen-protocol benchmark finished yet"))
    running = [j for j in jobs if j["state"] in ("running", "stopping", "starting") and j["name"] != "dashboard"]

    # Running now: progress bars with ETA
    def run_row(j):
        frac, label = j["progress"]
        elapsed = None
        if j.get("started"):
            elapsed = (datetime.now(timezone.utc) - datetime.fromisoformat(j["started"])).total_seconds()
        eta = ""
        if frac and 0.02 < frac < 1 and elapsed:
            eta = f" · about {elapsed * (1 - frac) / frac / 60:.0f} min left in this step"
        bar = (f'<div class="prog big"><div style="width:{frac * 100:.0f}%"></div></div>' if frac is not None else "")
        return (f'<div class="runjob"><b>{esc(j["name"])}</b> <span class="sub">{esc(label)}{eta} · '
                f'running {ago(elapsed).replace(" ago", "") if elapsed else "–"}</span>{bar}'
                f'<div class="log">{esc(j["last"])}</div></div>')
    running_html = "".join(run_row(j) for j in jobs if j["state"] in ("running", "stopping", "starting")
                           and j["name"] != "dashboard")

    # Jobs table
    job_rows = "".join(
        f'<tr><td>{esc(j["name"])}</td><td><span class="pill {esc(j["state"])}">{esc(j["state"])}</span></td>'
        f'<td class="num">{j["runs"]}</td><td>{ago(j["age"])}</td>'
        f'<td class="num">{"" if j["exit"] is None else esc(j["exit"])}</td><td class="log">{esc(j["last"])}</td></tr>'
        for j in jobs) or '<tr><td colspan="6" class="empty">No jobs yet.</td></tr>'

    # Protocol progress per variant
    def eta(v):
        if not v["expected"] or v["done"] >= v["expected"] or not v["done"]:
            return ""
        started = v["meta"].get("started")
        if not started:
            return ""
        elapsed = v["last_update"] - datetime.fromisoformat(started).timestamp()
        if elapsed <= 0:
            return ""
        return f'≈{(v["expected"] - v["done"]) * elapsed / v["done"] / 3600:.1f} h of compute left'

    var_rows = []
    for v in sorted(variants, key=lambda v: v["meta"].get("started", "")):
        pct = 100 * v["done"] / v["expected"] if v["expected"] else 0
        extra = " ".join(v["meta"].get("benchmark_args", []))
        var_rows.append(
            f'<tr><td>{esc(v["name"])}{" <em>(quick)</em>" if v["meta"].get("quick") else ""}'
            f'<div class="sub">{esc(extra)}</div></td>'
            f'<td><div class="prog"><div style="width:{pct:.0f}%"></div></div>'
            f'<div class="sub">{v["done"]}/{v["expected"]} games {eta(v)}</div></td>'
            f'<td class="num">{fmt(v["train"]["score"])}</td><td class="num">{fmt(v["train"]["land_ratio"])}</td>'
            f'<td class="num">{fmt(v["holdout"]["score"])}</td><td class="num">{fmt(v["holdout"]["land_ratio"])}</td>'
            f'<td class="num">{sum(m["crashed"] for m in v["maps"].values())}</td>'
            f'<td>{esc(v["meta"].get("commit", ""))}</td></tr>')
    var_table = "".join(var_rows) or '<tr><td colspan="8" class="empty">No protocol results yet.</td></tr>'

    # Per-map table of the best (or latest) variant
    focus = best or (complete[-1] if complete else (variants[-1] if variants else None))
    map_rows = ""
    econ_rows = ""
    if focus:
        for name, m in sorted(focus["maps"].items(), key=lambda kv: (kv[1]["split"], kv[0])):
            rows = m["rows"]
            n = len(rows)
            s = sum(r["score"] for r in rows)
            lo, hi = wilson(s, n)
            map_rows += (f'<tr><td>{esc(name)}</td><td>{m["split"]}</td><td class="num">{n}</td>'
                         f'<td class="num">{fmt(s / n if n else math.nan)}</td>'
                         f'<td class="num">{fmt(lo)}–{fmt(hi)}</td>'
                         f'<td class="num">{fmt(land_ratio(rows))}</td>'
                         f'<td class="num">{m["crashed"]}</td></tr>')
        allrows = {"train": focus["train"], "holdout": focus["holdout"]}
        for b in KEY_BUILDINGS:
            a_tr, b_tr = allrows["train"]["buildings"][b]
            a_ho, b_ho = allrows["holdout"]["buildings"][b]
            low = (not math.isnan(a_tr) and not math.isnan(b_tr) and b_tr >= 1 and a_tr < 0.5 * b_tr)
            econ_rows += (f'<tr class="{"low" if low else ""}"><td>{esc(b)}</td><td class="num">{fmt(a_tr, 1)}</td>'
                          f'<td class="num">{fmt(b_tr, 1)}</td><td class="num">{fmt(a_ho, 1)}</td>'
                          f'<td class="num">{fmt(b_ho, 1)}</td></tr>')
        econ_rows += (f'<tr><td>military (ratio A/B)</td><td class="num" colspan="2">{fmt(focus["train"]["military_ratio"])}'
                      f'</td><td class="num" colspan="2">{fmt(focus["holdout"]["military_ratio"])}</td></tr>')

    ppo_html = ""
    for run in ppo_runs[-4:]:
        cells = "".join(f'<div class="spark-cell"><div class="spark-t">{esc(lbl)}</div>{sparkline(run["series"][k])}</div>'
                        for k, lbl in PPO_CURVES)
        ppo_html += (f'<div class="ppo-run"><div class="ppo-name">{esc(run["name"])} · iterations '
                     f'{run["iters"][0]}–{run["iters"][-1]}</div><div class="spark-grid">{cells}</div></div>')
    if not ppo_html:
        ppo_html = '<p class="empty">No PPO runs yet (phase 3).</p>'

    big_rows = "".join(
        f'<tr class="{"low" if size > 1_000_000 else ""}"><td>{esc(p)}{"" if in_head else " <em>(history only)</em>"}'
        f'</td><td class="num">{size / 1e6:.2f} MB</td></tr>'
        for size, p, in_head in big_files) or '<tr><td colspan="2" class="empty">–</td></tr>'

    best_label = esc(best["name"]) if best else "–"
    backlog_rows = "".join(
        f'<tr class="{"run" if b.get("status") == "running" else ""}"><td class="num">{i}</td><td><b>{esc(b["title"])}</b>'
        f'<div class="sub">{esc(b.get("why", ""))}</div></td><td>{esc(b.get("effort", ""))}</td>'
        f'<td>{esc(b.get("status", ""))}</td></tr>' for i, b in enumerate(progress.get("backlog", []), 1))
    user_actions = "".join(f"<li>{esc(a)}</li>" for a in progress.get("user_actions", []))
    noteworthy_html = "".join(
        f'<div class="nw"><b>{esc(e["name"])}</b><div class="sub">{esc(e["summary"])}</div>'
        f'<code class="cmd">{esc(e["cmd"])}</code></div>' for e in noteworthy) or '<p class="empty">None yet.</p>'
    return f"""<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta http-equiv="refresh" content="15">
<title>Beowulf Progress</title>
<style>
:root {{
  --bg:#f6f7f9; --panel:#ffffff; --text:#1d232b; --muted:#5f6b7a; --border:#dde2e8;
  --accent:#2f6fde; --accent2:#e08a1e; --ok:#1f8a4c; --bad:#c2412d; --grid:#e7ebf0; --warn-bg:#fff4e5;
}}
@media (prefers-color-scheme: dark) {{ :root:not([data-theme="light"]) {{
  --bg:#13161b; --panel:#1b1f26; --text:#e4e8ee; --muted:#97a2b1; --border:#2b313b;
  --accent:#6a9cf5; --accent2:#f0a54a; --ok:#4cc27e; --bad:#ef7a66; --grid:#262c35; --warn-bg:#33261a;
}} }}
:root[data-theme="dark"] {{
  --bg:#13161b; --panel:#1b1f26; --text:#e4e8ee; --muted:#97a2b1; --border:#2b313b;
  --accent:#6a9cf5; --accent2:#f0a54a; --ok:#4cc27e; --bad:#ef7a66; --grid:#262c35; --warn-bg:#33261a;
}}
* {{ box-sizing:border-box; }}
body {{ margin:0; background:var(--bg); color:var(--text); font:14px/1.45 system-ui,-apple-system,"Segoe UI",sans-serif; }}
main {{ max-width:1180px; margin:0 auto; padding:20px 16px 48px; }}
h1 {{ font-size:22px; margin:0 0 14px; }} h2 {{ font-size:16px; margin:0 0 12px; }}
.meta {{ color:var(--muted); font-size:12.5px; margin-bottom:18px; }}
.kpis {{ display:grid; grid-template-columns:repeat(auto-fit,minmax(200px,1fr)); gap:12px; margin-bottom:16px; }}
.kpi, section {{ background:var(--panel); border:1px solid var(--border); border-radius:10px; }}
.kpi {{ padding:12px 14px; }} .kpi-t {{ color:var(--muted); font-size:12px; text-transform:uppercase; letter-spacing:.04em; }}
.kpi-v {{ font-size:26px; font-weight:650; margin:2px 0; font-variant-numeric:tabular-nums; }}
.kpi-s {{ color:var(--muted); font-size:12px; }} .kpi.ok .kpi-v {{ color:var(--ok); }} .kpi.bad .kpi-v {{ color:var(--bad); }}
section {{ padding:16px; margin-bottom:16px; overflow-x:auto; }}
.cols {{ display:grid; grid-template-columns:1fr 1fr; gap:16px; }} .cols section {{ margin:0; }}
@media (max-width:860px) {{ .cols {{ grid-template-columns:1fr; }} }}
table {{ border-collapse:collapse; width:100%; font-size:13px; }}
th, td {{ text-align:left; padding:6px 8px; border-bottom:1px solid var(--border); vertical-align:top; }}
th {{ color:var(--muted); font-weight:600; font-size:12px; }} td.num, th.num {{ text-align:right; font-variant-numeric:tabular-nums; }}
td.log {{ font-family:ui-monospace,Consolas,monospace; font-size:11.5px; color:var(--muted); max-width:380px; word-break:break-all; }}
tr.low td {{ background:var(--warn-bg); }} tr.run td {{ background:color-mix(in srgb, var(--accent) 10%, transparent); }}
.sub {{ color:var(--muted); font-size:11.5px; }} .empty {{ color:var(--muted); font-style:italic; }}
.pill {{ display:inline-block; padding:1px 8px; border-radius:10px; font-size:12px; border:1px solid var(--border); }}
.pill.running, .pill.starting, .pill.stopping {{ color:var(--accent); border-color:var(--accent); }}
.pill.done {{ color:var(--ok); border-color:var(--ok); }} .pill.failed, .pill.interrupted {{ color:var(--bad); border-color:var(--bad); }}
.pill.stopped {{ color:var(--accent2); border-color:var(--accent2); }}
.prog.big {{ height:10px; margin:5px 0 3px; }} .prog.big div {{ height:10px; }}
.runjob {{ margin-bottom:12px; }} .runjob .log {{ font-family:ui-monospace,Consolas,monospace; font-size:11.5px; color:var(--muted); word-break:break-all; }}
.prog {{ height:6px; background:var(--grid); border-radius:3px; min-width:90px; }} .prog div {{ height:6px; background:var(--accent); border-radius:3px; }}
details.phase {{ border-top:1px solid var(--border); padding:6px 0; }} details.phase:first-of-type {{ border-top:none; }}
summary {{ cursor:pointer; font-weight:600; list-style-position:outside; }}
.ph-id {{ color:var(--muted); font-weight:500; margin-right:4px; }} .ph-count {{ float:right; color:var(--muted); font-weight:500; }}
details.done summary {{ color:var(--muted); }}
ul.steps {{ list-style:none; padding:4px 0 2px 4px; margin:0; }} li.step {{ padding:3px 0; }}
.icon {{ display:inline-block; width:18px; }} .sid {{ color:var(--muted); font-variant-numeric:tabular-nums; margin-right:6px; }}
li.done {{ color:var(--muted); }} li.done .icon {{ color:var(--ok); }} li.running {{ font-weight:600; }} li.running .icon {{ color:var(--accent); }}
.note {{ color:var(--accent2); font-size:12px; font-weight:500; }}
svg.chart {{ width:100%; max-width:720px; height:auto; display:block; }}
svg .grid {{ stroke:var(--grid); }} svg .tick {{ fill:var(--muted); font-size:10px; }}
svg .vlabel {{ fill:var(--text); font-size:11.5px; }} svg .val {{ fill:var(--muted); font-size:10.5px; }}
svg .bar-train, .sw.bar-train {{ fill:var(--accent); background:var(--accent); }}
svg .bar-holdout, .sw.bar-holdout {{ fill:var(--accent2); background:var(--accent2); }}
svg .ci {{ stroke:var(--text); stroke-width:1.2; opacity:.7; }}
svg .target {{ stroke:var(--ok); stroke-dasharray:4 3; stroke-width:1.5; }} svg .target-label {{ fill:var(--ok); font-size:10.5px; }}
.legend {{ font-size:12px; color:var(--muted); margin-bottom:6px; }} .sw {{ display:inline-block; width:10px; height:10px; border-radius:2px; margin:0 5px 0 12px; vertical-align:-1px; }}
.legend .sw:first-child {{ margin-left:0; }}
.nw {{ margin-bottom:10px; }} code.cmd {{ display:block; font-size:11.5px; background:var(--grid); padding:4px 6px; border-radius:4px; margin-top:3px; word-break:break-all; }}
.ppo-run {{ margin-bottom:14px; }} .ppo-name {{ font-weight:600; margin-bottom:6px; }}
.spark-grid {{ display:grid; grid-template-columns:repeat(auto-fill,minmax(210px,1fr)); gap:10px; }}
.spark-cell {{ border:1px solid var(--border); border-radius:8px; padding:6px 8px; }} .spark-t {{ font-size:12px; color:var(--muted); }}
svg.spark {{ width:100%; height:auto; }} svg.spark .line {{ fill:none; stroke:var(--accent); stroke-width:1.6; }}
</style></head>
<body><main>
<h1>Beowulf progress</h1>
<div class="kpis">{"".join(kpis)}</div>
{('<section><h2>Running now</h2>' + running_html + '</section>') if running_html else ''}
<div class="cols">
<section><h2>Plan</h2>{steps_html}</section>

</div>
<section><h2>Score vs. AIJH per variant (wins + timeout land leads, 95 % CI)</h2>{bar_chart(complete, "score", t_score, "score", 1.0)}</section>
<section><h2>Land ratio at game end (Beowulf / AIJH)</h2>{bar_chart(complete, "land_ratio", t_land, "land ratio", 1.5)}</section>
<section><h2>Variants</h2><table><tr><th>variant</th><th>progress</th><th class="num">train score</th><th class="num">train land</th>
<th class="num">held-out score</th><th class="num">held-out land</th><th class="num">crashed</th><th>commit</th></tr>{var_table}</table></section>
<div class="cols">
<section><h2>Per map{(" · " + esc(focus["name"])) if focus else ""}</h2><table><tr><th>map</th><th>split</th><th class="num">games</th><th class="num">score</th><th class="num">95 % CI</th><th class="num">land ratio</th><th class="num">crashed</th></tr>{map_rows or '<tr><td colspan="7" class="empty">–</td></tr>'}</table></section>
<section><h2>Economy at game end{(" · " + esc(focus["name"])) if focus else ""}</h2>
<table><tr><th>buildings (+ sites)</th><th class="num">Beowulf train</th><th class="num">AIJH train</th><th class="num">Beowulf held-out</th><th class="num">AIJH held-out</th></tr>{econ_rows or '<tr><td colspan="5" class="empty">–</td></tr>'}</table>
<p class="sub">Highlighted: Beowulf has less than half of AIJH's count.</p></section>
</div>
<section><h2>Backlog (ranked)</h2><table><tr><th class="num">#</th><th>item</th><th>effort</th><th>status</th></tr>{backlog_rows or '<tr><td colspan="4" class="empty">–</td></tr>'}</table>
{('<h2 style="margin-top:14px">Your actions</h2><ul>' + user_actions + '</ul>') if user_actions else ''}</section>
<section><h2>Noteworthy games (replays)</h2>{noteworthy_html}
<p class="sub">Watch in the game client: run the command in a WSL terminal (or the Run button in Claude Code).</p></section>
<section><h2>PPO training</h2>{ppo_html}</section>
<section><h2>Mergeability: largest files added by this branch</h2><table><tr><th>file</th><th class="num">size</th></tr>{big_rows}</table>
<p class="sub">Compared with upstream {esc(progress.get("upstream_base", "?"))}, all commits included. Highlighted: &gt; 1 MB, to be removed from history before an upstream PR (phase 4).</p></section>
<p class="sub">Updated {now:%H:%M:%S}</p>
</main></body></html>
"""


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", type=Path, default=TMP / "progress" / "index.html")
    args = ap.parse_args()
    progress = read_json(BEOWULF_DIR / "progress.json") or {}
    variants = [load_variant(d) for d in sorted((TMP / "eval").glob("*")) if d.is_dir()]
    page = render(progress, variants, load_jobs(), load_ppo_runs(),
                  largest_branch_files(progress.get("upstream_base", "HEAD")), load_noteworthy())
    args.out.parent.mkdir(parents=True, exist_ok=True)
    tmp = args.out.with_name(args.out.name + ".tmp")
    tmp.write_text(page, encoding="utf-8")
    tmp.replace(args.out)
    print(f"wrote {args.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
