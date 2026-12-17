# SPDX-License-Identifier: GPL-2.0-or-later
"""Learn the priority of seven industries versus waiting with V15 timber enabled."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from random import Random
from statistics import mean

from train_timber_economy import ROOT, measure, starts

V15 = ROOT / "timber_v15.txt"


def reward(row):
    if "recruits" not in row:
        if not row["outcome"]:
            raise ValueError("Missing interval")
        return 2000 * row["outcome"]
    return (
        55 * row["recruits"]
        + 4 * row["weapons"]
        + 2 * row["iron"]
        + 0.6 * min(row["boards"], 280)
        - 4 * row["starving"]
        - 2 * row["dry_samples"]
        + 0.05 * row["land"]
        + 2 * row["coins"]
    )


def train(folder, pool):
    rng = Random(1601)
    # Farm, well, brewery, coal, ore, smelter, armory. Shared features in Beowulf::prioritizeRecruitment.
    center = [-9, -8, -6, -12, -12, -10, -9, 10, -10, 2, -1, 2, 4, 2, -4]

    def evaluate(label, weights, games):
        dest = folder / label
        dest.mkdir()
        model = dest / "model.txt"
        model.write_text("BWR1 " + " ".join(map(str, weights)) + "\n")
        return [pool.submit(measure, dest, start, V15, model) for start in games]

    def rank(label, pop, games):
        jobs = [evaluate(f"{label}-{i}", w, games) for i, w in enumerate(pop)]
        results = [[f.result() for f in run] for run in jobs]
        (folder / f"{label}.json").write_text(json.dumps(results))
        scored = [
            (mean(map(reward, rows)), w) for w, rows in zip(pop, results, strict=True)
        ]
        print(label, sorted(scored, reverse=True), flush=True)
        return [w for _, w in sorted(scored, reverse=True)]

    finalists = []
    for generation, sigma in enumerate((5, 4, 2)):
        pop = [center] + [
            [round(rng.gauss(x, sigma)) for x in center] for _ in range(7)
        ]
        ranked = rank(f"g{generation}", pop, starts(160000 + 2 * generation, 2))
        finalists.append(ranked[0])
        center = [round(mean(values)) for values in zip(*ranked[:3], strict=True)]
    best = rank("valid", finalists + [center], starts(160100, 6))[0]
    (folder / "recruitment_v16.txt").write_text(
        "BWR1 " + " ".join(map(str, best)) + "\n"
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--jobs", type=int, default=16)
    args = parser.parse_args()
    base = args.folder.resolve()
    base.mkdir(parents=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        train(base, pool)
