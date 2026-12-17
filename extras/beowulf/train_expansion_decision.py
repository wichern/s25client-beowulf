# SPDX-License-Identifier: GPL-2.0-or-later
"""Learn the value of one directed expansion versus waiting one interval."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

from analysis.evaluate_campaign import ROOT, run
from train_expansion_return import V25, bonus, delta, load, score

ALLOW = [1] + [0] * 7


def model(weights, skip=0):
    return " ".join(["BWR11", *V25[1:], *map(str, weights), str(skip)]) + chr(10)


def expansion_starts():
    # Freeze the earlier V25 starts, order counts and first order times.
    return json.loads((ROOT / "campaign_starts.json").read_text())["expansion"]


def starts():
    for start, count, _ in expansion_starts():
        yield start, count


def collect(base):
    def play_one(start, index):
        folder = base / str(index)
        path = folder / "model.txt"
        m, s, i, n = start
        if not (folder / f"{m}-{s}-{i}.json").exists():
            run(folder, path, start, True)
        g = load(folder, start)
        decisions = g["players"][i]["expansion_decisions"]
        if g["max_gf"] != n or [j for j, d in enumerate(decisions, 1) if not d[3]] != (
            [index] if index else []
        ):
            raise ValueError((start, index, decisions))

    samples = list(starts())
    (base / "starts.json").write_text(json.dumps(samples))
    with ThreadPoolExecutor(16) as pool:
        jobs = []
        for index in range(max(n for _, n in samples) + 1):
            folder = base / str(index)
            folder.mkdir(exist_ok=True)
            path = folder / "model.txt"
            path.write_text(model(ALLOW, index))
            jobs.extend(
                pool.submit(play_one, start, index)
                for start, n in samples
                if index <= n
            )
        for job in jobs:
            job.result()


def compare_pair(a, b, seat, index):
    left, right = [g["players"][seat]["expansion_decisions"] for g in (a, b)]
    decision = left[index - 1]
    expected = decision.copy()
    expected[3] = 0
    if (
        left[: index - 1] != right[: index - 1]
        or right[index - 1] != expected
        or not decision[3]
    ):
        raise ValueError("Mismatched expansion history")
    gf = decision[0]
    for key in ("recruitment_events", "supply_producer_events"):
        if [e for e in a[key] if e["gf"] < gf] != [e for e in b[key] if e["gf"] < gf]:
            raise ValueError("Simulation diverged before intervention")
    changes = delta(a, b, seat)

    # A decisive result dominates small changes in stocks or production.
    def result(g):
        return 0 if g["winner"] is None else (1 if g["winner"] == seat else -1)

    outcome = result(a) - result(b)
    if outcome:
        value = 4 * int(np.sign(outcome))
    elif a["winner"] is None:
        value = float(np.clip(score(a, seat) - score(b, seat) + bonus(changes), -3, 3))
    else:
        value = score(a, seat) - score(b, seat)
    return {
        "gf": gf,
        "features": decision[4:],
        "changes": changes,
        "value": value,
        "outcome": outcome,
    }


def extract(base):
    rows = []
    for start, n in json.loads((base / "starts.json").read_text()):
        a = load(base / "0", start)
        seat = start[2]
        if a["players"][seat]["deposit_orders"] != n:
            raise ValueError(start)
        for index in range(1, n + 1):
            b = load(base / str(index), start)
            rows.append(
                {"start": start, "index": index, **compare_pair(a, b, seat, index)}
            )
    (base / "pairs.json").write_text(json.dumps(rows, indent=2))
    return rows


def fit(rows, penalty):
    x = np.array([r["features"][1:] for r in rows], dtype=float)
    y = np.array([r["value"] for r in rows])
    center = x.mean(axis=0)
    scale = np.maximum(1, x.std(axis=0))
    z = (x - center) / scale
    w = (
        np.linalg.solve(z.T @ z + penalty * np.eye(x.shape[1]), z.T @ (y - y.mean()))
        / scale
    )
    raw = np.r_[y.mean() - center @ w, w]
    return np.rint(1000 * raw / max(1e-8, np.max(np.abs(raw)))).astype(int).tolist()


def train(rows):
    # Hold out all maps, seats and decisions sharing a seed together.
    seeds = sorted({r["start"][1] for r in rows})

    def validate(penalty):
        total = 0
        for seed in seeds:
            weights = fit([r for r in rows if r["start"][1] != seed], penalty)
            for r in rows:
                if r["start"][1] == seed and np.dot(weights, r["features"]) > 0:
                    total += r["value"]
        return total

    scores = [(validate(k), k) for k in (1, 4, 16, 64)]
    print("validation", scores, "always", sum(r["value"] for r in rows), flush=True)
    return fit(rows, max(scores)[1])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", type=Path)
    parser.add_argument("mode", choices=("collect", "train", "fit"))
    args = parser.parse_args()
    base = args.base.resolve()
    base.mkdir(parents=True, exist_ok=True)
    if args.mode == "collect":
        collect(base)
    else:
        rows = (
            extract(base)
            if args.mode == "train"
            else json.loads((base / "pairs.json").read_text())
        )
        weights = train(rows)
        print("weights", weights)
        (base / "campaign_v28.txt").write_text(model(weights))
