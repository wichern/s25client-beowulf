# SPDX-License-Identifier: GPL-2.0-or-later
"""Fit a conditional late-game policy on paired complete games against AIJH."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from itertools import product
from pathlib import Path

from analysis.compare_construction import ROOT, play
from train_front_economy import BUILD, benchmark, report
from train_front_risk import TRAIN

V8 = ROOT / "front_v8.txt"
SEEDS = (106200, 107200, 108200)
PROFILES = list(product((0, 12000), (0, 1), (0, 1)))
GAMES = [
    (m, s, i, 200000)
    for m in (*TRAIN, "Yy.swd")
    for s in range(105100, 105104)
    for i in (0, 1)
]


def export(path, profile):
    header, *weights = V8.read_text().splitlines()
    if header != "BWFR8":
        raise ValueError("Expected BWFR8 weights")
    path.write_text(chr(10).join(["BWFR9", " ".join(map(str, profile)), *weights, ""]))
    return path


def rank(rows):
    return (
        sum(r["outcome"] == 1 for r in rows),
        -sum(r["outcome"] == -1 for r in rows),
        sum(r["score"] for r in rows),
    )


def train(pool, output):
    batches = []
    active = [True] * len(GAMES)
    for i, profile in enumerate(PROFILES):
        folder = output / f"fit-{i}"
        folder.mkdir()
        model = export(output / f"policy-{i}.txt", profile)
        # Identical until the first eligible window, so untouched games are shared.
        jobs = [
            pool.submit(play, folder, BUILD, True, start, policy=model)
            if i == 0 or active[j]
            else None
            for j, start in enumerate(GAMES)
        ]
        rows = [job.result() if job else batches[0][j] for j, job in enumerate(jobs)]
        if i == 0:
            active = []
            for name, seed, seat, _ in GAMES:
                game = json.loads((folder / f"{name}-{seed}-{seat}.json").read_text())
                active.append(game["players"][seat]["front_policy"]["stalled"] > 0)
            print("Eligible", sum(active), "of", len(active), flush=True)
        batches.append(rows)
        (output / f"fit-{i}.json").write_text(json.dumps(rows, indent=2))
        print(i, profile, rank(rows), flush=True)
    best = max(range(len(batches)), key=lambda i: rank(batches[i]))
    export(output / "front_v9.txt", PROFILES[best])
    print("Selected", best, PROFILES[best], flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument(
        "--stage", choices=("train", "baseline", "test", "report"), required=True
    )
    parser.add_argument("--jobs", type=int, default=18)
    parser.add_argument("--seeds", type=int, nargs="+", default=SEEDS)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        if args.stage == "train":
            train(pool, output)
        elif args.stage == "baseline":
            benchmark(pool, output, V8, "v8", args.seeds)
        elif args.stage == "test":
            benchmark(pool, output, output / "front_v9.txt", "v9", args.seeds)
        else:
            report(output, args.seeds, ("v8", "v9"))
