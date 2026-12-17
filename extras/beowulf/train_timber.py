# SPDX-License-Identifier: GPL-2.0-or-later
"""Learn when to prioritize a forester using paired simulations against AIJH."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from random import Random
from statistics import mean

from analysis.compare_construction import MAPS, ROOT, play
from train_front_economy import BUILD


def starts(seed, pairs):
    return [
        (m, s, i, 50000)
        for s in range(seed, seed + pairs)
        for m in MAPS
        for i in (0, 1)
    ]


def simulate(folder, start, model=None, garrison=True, forest=False):
    folder.mkdir(exist_ok=True, parents=True)
    result = play(
        folder,
        BUILD,
        True,
        start,
        policy=ROOT / "front_v13.txt",
        timber=True,
        timber_model=model,
        garrison=garrison,
        foresters=forest,
    )
    m, s, i, _ = start
    game = json.loads((folder / f"{m}-{s}-{i}.json").read_text())
    rows = [r for r in game["timber"] if r["player"] == i]
    early = result["early"]
    if not early:
        if not result["outcome"]:
            raise ValueError("Incomplete simulation")
        return 500 * result["outcome"]
    starving = sum(r["mills"][1] > 0 and not r["mill_input"] for r in rows[:50])
    series = game["series"]
    mid = series["players"][i][series["gf"].index(25000)][
        series["metric_names"].index("produced_boards")
    ]
    return (
        early["produced_boards"]
        + 0.35 * mid
        - 2 * starving
        - early["open_building_sites"]
        + 2 * early["produced_coins"]
        + 3 * early["produced_weapons"]
        + 0.025 * early["country"]
    )


def train(folder, pool):
    rng = Random(1401)
    # Bias, cutters, foresters, mature trees, saplings, empty mills, logs, boards, board demand.
    center = [0, 10, -10, -2, -2, 3, -2, -1, 2]
    finalists = []

    def evaluate(label, weights, games):
        dest = folder / label
        dest.mkdir()
        model = dest / "model.txt"
        model.write_text("BWT1 " + " ".join(map(str, weights)) + "\n")
        return [pool.submit(simulate, dest, start, model) for start in games]

    for generation in range(3):
        sigma = [6, 4, 2][generation]
        population = [center] + [
            [round(rng.gauss(x, sigma)) for x in center] for _ in range(11)
        ]
        runs = [
            evaluate(f"g{generation}-{i}", w, starts(140000 + generation, 1))
            for i, w in enumerate(population)
        ]
        ranked = sorted(
            [
                (mean(f.result() for f in run), w)
                for run, w in zip(runs, population, strict=True)
            ],
            reverse=True,
        )
        print(generation, ranked, flush=True)
        finalists.append(ranked[0][1])
        center = [
            round(mean(values))
            for values in zip(*(w for _, w in ranked[:4]), strict=True)
        ]
    finalists.append(center)
    runs = [
        evaluate(f"valid-{i}", w, starts(140100, 3)) for i, w in enumerate(finalists)
    ]
    scores = [mean(f.result() for f in run) for run in runs]
    print("validation", scores, flush=True)
    (folder / "timber_v14.txt").write_text(
        (folder / f"valid-{scores.index(max(scores))}" / "model.txt").read_text()
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--jobs", type=int, default=16)
    args = parser.parse_args()
    args.folder.resolve().mkdir(parents=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        train(args.folder.resolve(), pool)
