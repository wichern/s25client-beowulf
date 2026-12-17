# SPDX-License-Identifier: GPL-2.0-or-later
"""Learn economic context for front decisions with frozen unified construction."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

import numpy as np

from analysis.compare_construction import ROOT, play, starts
from train_front_multi import design, groups
from train_front_risk import TRAIN

BUILD = ROOT / "construction_guided.bin"
V6 = ROOT / "front_v6_focused.txt"
DIM = 76
END = 5 + DIM


def export(path, weights):
    with path.open("w") as stream:
        print("BWFR7", file=stream)
        np.savetxt(stream, weights, fmt="%d")
    return path


def collect(pool, output):
    initial = export(
        output / "initial.txt",
        np.pad(np.loadtxt(V6, skiprows=1, dtype=int), ((0, 0), (0, 10))),
    )
    folder = output / "fit"
    folder.mkdir()
    jobs = [
        pool.submit(
            play,
            folder,
            BUILD,
            True,
            (name, seed, seat, 155000),
            policy=initial,
            trials=True,
        )
        for seed in range(92100, 92104)
        for name in TRAIN
        for seat in (0, 1)
    ]
    for index, job in enumerate(as_completed(jobs)):
        job.result()
        print("Collected", index + 1, "of", len(jobs), flush=True)


def outcomes(group):
    # Same decision and same horizon. If a game ends early, only its outcome
    # is comparable: comparing production totals would penalize fast wins.
    i, j = np.triu_indices(len(group), 1)
    delta = group[i, END:] - group[j, END:]
    win, land, military, buildings = delta[:, 1:5].T
    own, kills, captures, lost, enemy, deaths, counters, destroyed = delta[:, 7:15].T
    progress = (
        land / 150
        + military / 10
        + buildings / 5
        + (own - enemy) / 60
        + (kills - deaths) / 4
        + (captures - counters) / 2
        + (destroyed - lost) / 3
    )
    complete = (delta[:, 0] == 0) & (group[i, END] - group[i, 0] == 20000)
    return 24 * win + np.where(complete, np.clip(progress, -12, 12), 0)


def fit(output):
    folder = output / "fit"
    expected = {
        f"{name}-{seed}-{seat}"
        for name in TRAIN
        for seed in range(92100, 92104)
        for seat in (0, 1)
    }
    if {p.stem for p in folder.glob("*.json")} != expected or {
        p.stem for p in folder.glob("*.txt")
    } != expected:
        raise ValueError("Incomplete trial batch")
    for path in folder.glob("*.json"):
        game = json.loads(path.read_text())
        seat = int(path.stem[-1])
        if (
            game["players"][seat]["ai"] != "beowulf"
            or game["players"][1 - seat]["ai"] != "aijh"
            or (not game["finished"] and game["gf"] != 155000)
        ):
            raise ValueError(f"Unexpected game in {path}")
    trials = list(groups(folder, END))
    initial = np.loadtxt(output / "initial.txt", skiprows=1) / 1000
    data = np.vstack(trials)
    print(
        "States, branches, terminal branches",
        len(trials),
        len(data),
        np.count_nonzero(data[:, END + 1]),
    )
    # Only the ten new columns are trainable. Absent economic signals leave
    # the V6 rankings unchanged. Normalize the total weight of each state.
    scale = np.tile(np.maximum(1, data[:, END - 10 : END].std(axis=0)), 5)
    features, values = [], []
    for group in trials:
        x = design(group, END)
        y = outcomes(group)
        economic = x.reshape(len(x), 5, DIM)[:, :, -10:].reshape(len(x), -1)
        features.append(economic / scale / np.sqrt(len(y)))
        values.append((y - x @ initial.ravel()) / np.sqrt(len(y)))
    a, b = np.vstack(features), np.concatenate(values)
    correction = np.linalg.solve(a.T @ a + 60 * np.eye(50), a.T @ b) / scale
    initial[:, -10:] = correction.reshape(5, 10)
    weights = np.rint(initial * 1000).astype(int)
    return export(output / "front_v7.txt", weights)


def benchmark(pool, output, policy, label, seeds):
    folder = output / label
    folder.mkdir()
    jobs = [
        pool.submit(play, folder, BUILD, True, start, policy=policy)
        for seed in seeds
        for start in starts(seed)
    ]
    rows = [job.result() for job in jobs]
    (output / f"{label}.json").write_text(json.dumps(rows, indent=2))
    print(
        label,
        [sum(r["outcome"] == k for r in rows) for k in (1, -1, 0)],
        sum(r["lead"] for r in rows),
        flush=True,
    )


def report(output, seeds, policies=("v6", "v7")):
    runs = [json.loads((output / f"{label}.json").read_text()) for label in policies]
    expected = [list(s) for seed in seeds for s in starts(seed)]
    if not all([r["start"] for r in rows] == expected for rows in runs):
        raise ValueError("Mismatched benchmark starts")
    common = np.ones(len(expected), dtype=bool)
    for label, rows in zip(policies, runs, strict=True):
        totals = dict.fromkeys(
            (
                "attack",
                "reinforce",
                "catapult",
                "evaluated",
                "switched",
                "catapult_sites",
                "catapults_completed",
            ),
            0,
        )
        for i, row in enumerate(rows):
            name, seed, seat, _ = row["start"]
            game = json.loads(
                (output / label / f"{name}-{seed}-{seat}.json").read_text()
            )
            stats = game["players"][seat]["front_policy"]
            for key in totals:
                totals[key] += stats[key]
            series = game.get("series", {})
            if 50000 not in series.get("gf", []):
                common[i] = False
                continue
            index = series["gf"].index(50000)
            goods = [
                "produced_iron",
                "produced_beer",
                "produced_weapons",
                "produced_coins",
            ]

            columns = [series["metric_names"].index(k) for k in goods]
            amounts = [
                sum(player[index][k] for k in columns) for player in series["players"]
            ]
            common[i] &= amounts[seat] > amounts[1 - seat]
        print(label, totals)
    for title, mask in [
        ("all", [True] * len(expected)),
        ("both ahead in production at 50k", common),
        *(
            (name, [s[0] == name for s in expected])
            for name in sorted({s[0] for s in expected})
        ),
    ]:
        for label, rows in zip(policies, runs, strict=True):
            games = [row for row, keep in zip(rows, mask, strict=True) if keep]
            print(
                title,
                label,
                [sum(g["outcome"] == k for g in games) for k in (1, -1, 0)],
                sum(g["lead"] for g in games),
            )
    for rows, other in (runs, runs[::-1]):
        print(
            "Exclusive wins",
            sum(
                a["outcome"] == 1 and b["outcome"] != 1
                for a, b in zip(rows, other, strict=True)
            ),
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--jobs", type=int, default=18)
    parser.add_argument(
        "--stage",
        choices=("all", "collect", "baseline", "fit", "test", "report"),
        default="all",
    )
    parser.add_argument("--seeds", type=int, nargs="+", default=[93200, 94200, 95200])
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        if args.stage in ("all", "collect"):
            collect(pool, output)
        if args.stage in ("all", "baseline"):
            benchmark(pool, output, V6, "v6", args.seeds)
        if args.stage in ("all", "fit"):
            fit(output)
        if args.stage in ("all", "test"):
            benchmark(pool, output, output / "front_v7.txt", "v7", args.seeds)
        if args.stage in ("all", "report"):
            report(output, args.seeds)
