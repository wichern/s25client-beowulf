# SPDX-License-Identifier: GPL-2.0-or-later
"""Measure the marginal value of an extra catapult order under normal construction."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

import numpy as np

from analysis.compare_construction import ROOT, play
from train_front_economy import BUILD, benchmark, report
from train_front_multi import groups
from train_front_risk import TRAIN

V7 = ROOT / "front_v7.txt"
DIM = 84
END = 5 + DIM
HORIZON = 40000
SEEDS = (102200, 103200, 104200)
STARTS = [
    (name, seed, seat, 180000)
    for seed in range(101100, 101106)
    for name in TRAIN
    for seat in (0, 1)
]


def export(path, weights):
    with path.open("w") as stream:
        print("BWFR8", file=stream)
        np.savetxt(stream, weights, fmt="%d")
    return path


def collect(pool, output):
    initial = export(
        output / "initial.txt",
        np.pad(np.loadtxt(V7, skiprows=1, dtype=int), ((0, 0), (0, 8))),
    )
    folder = output / "fit"
    folder.mkdir()
    jobs = [
        pool.submit(play, folder, BUILD, True, start, policy=initial, trials=True)
        for start in STARTS
    ]
    for i, job in enumerate(as_completed(jobs)):
        job.result()
        print("Collected", i + 1, "of", len(jobs), flush=True)


def contrasts(group):
    """Build minus each feasible continuation, including ordinary economic play."""
    (build,) = np.flatnonzero(group[:, 3] == 4)
    other = np.flatnonzero(group[:, 3] != 4)
    end = group[:, END:]
    delta = end[build] - end[other]
    win, land, military, buildings = delta[:, 1:5].T
    own, kills, captures, lost, enemy, deaths, counters, destroyed = delta[:, 7:15].T
    # Value a buffer of materials, not unlimited accumulation. Stocks reflect
    # construction, transport losses and all competing uses, not just this site.
    stock = np.minimum(end[:, 59:61], 30).sum(axis=1)
    reserve = stock[build] - stock[other]
    economic = (own - enemy) / 60 + reserve / 12 + delta[:, 57] / 4 + delta[:, 58] / 3
    progress = (
        land / 150
        + military / 10
        + buildings / 5
        + (kills - deaths) / 4
        + (captures - counters) / 2
        + (destroyed - lost) / 3
        + economic
    )
    complete = (end[:, 0] - group[:, 0] == HORIZON) & (end[:, 1] == 0)
    comparable = complete[build] & complete[other]
    reward = 24 * win + np.where(comparable, np.clip(progress, -12, 12), 0)
    return build, other, reward, comparable, delta


def fit(output):
    folder = output / "fit"
    expected = {f"{m}-{seed}-{seat}" for m, seed, seat, _ in STARTS}
    for ext in (".json", ".txt"):
        if {p.stem for p in folder.glob("*" + ext)} != expected:
            raise ValueError("Missing or unexpected games")
    for p in folder.glob("*.json"):
        g = json.loads(p.read_text())
        seat = int(p.stem[-1])
        if (
            g["players"][seat]["ai"] != "beowulf"
            or g["players"][1 - seat]["ai"] != "aijh"
            or (not g["finished"] and g["gf"] != 180000)
        ):
            raise ValueError(f"Unexpected game in {p}")
    states = list(groups(folder, END, horizon=HORIZON, extra=8))
    previous = np.loadtxt(output / "initial.txt", skiprows=1) / 1000
    # Only update the build row. The ordering between every other pair stays fixed.
    # Include the intercept, public military lead and new construction features.
    columns = [0, 72, *range(76, 84)]
    features, values, wait = [], [], []
    comparisons = 0
    for g in states:
        b, other, reward, comparable, delta = contrasts(g)
        x = g[:, 5:END]
        scores = ((previous[g[:, 3].astype(int) - 1] - previous[4]) * x).sum(axis=1)
        features.append(x[b, columns])
        values.append(np.mean(reward - (scores[b] - scores[other])))
        comparisons += len(other)
        (w,) = np.flatnonzero(g[other, 3] == 5)
        wait.append((reward[w], comparable[w], delta[w]))
    x = np.stack(features)
    scale = np.maximum(1, x.std(axis=0))
    a = x / scale
    update = np.linalg.solve(a.T @ a + 60 * np.eye(len(columns)), a.T @ values) / scale
    previous[3, columns] += update
    print(
        "States, branches, comparisons", len(states), sum(map(len, states)), comparisons
    )
    print(
        "Build vs wait better/equal/worse",
        np.unique(np.sign([w[0] for w in wait]), return_counts=True),
    )
    paired = np.stack([row for _, ok, row in wait if ok])
    print(
        "Full nonterminal pairs",
        len(paired),
        "mean differences",
        paired.mean(axis=0)[[2, 3, 7, 55, 56, 57, 58, 59, 60, 61, 62]],
    )
    print(
        "Terminal advantage",
        np.unique([row[1] for _, ok, row in wait if not ok], return_counts=True),
    )
    for column, threshold in ((76, 10), (77, 10), (80, 10), (81, 1)):
        high = np.array([g[0, 5 + column] >= threshold for g in states])
        scores = np.array([w[0] for w in wait])
        for mask, sign in ((~high, "<"), (high, ">=")):
            if np.any(mask):
                print(
                    "Feature",
                    column,
                    sign,
                    threshold,
                    "states",
                    mask.sum(),
                    "mean vs wait",
                    scores[mask].mean(),
                )
    return export(output / "front_v8.txt", np.rint(previous * 1000).astype(int))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument(
        "--stage",
        choices=("collect", "baseline", "fit", "test", "report", "control"),
        required=True,
    )
    parser.add_argument("--jobs", type=int, default=18)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        if args.stage == "collect":
            collect(pool, output)
        elif args.stage == "baseline":
            benchmark(pool, output, V7, "v7", SEEDS)
        elif args.stage == "fit":
            fit(output)
        elif args.stage == "control":
            # chooseJoint only accepts a strict improvement over Pause.
            weights = np.loadtxt(output / "initial.txt", skiprows=1, dtype=int)
            weights[3] = weights[4]
            model = export(output / "no-extra.txt", weights)
            benchmark(pool, output, model, "control", SEEDS)
            report(output, SEEDS, ("v7", "control"))
        elif args.stage == "test":
            benchmark(pool, output, output / "front_v8.txt", "v8", SEEDS)
        else:
            report(output, SEEDS, ("v7", "v8"))
