# SPDX-License-Identifier: GPL-2.0-or-later
"""Train BWT2 with the bundled construction policy and actual recruit events."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from random import Random
from statistics import mean

from analysis.compare_construction import ROOT, play
from train_timber import starts

BUILD = ROOT.parents[1] / "libs/s25main/ai/beowulf/construction_model.bin"
V14 = ROOT / "timber_v14.txt"


def missing_beer(game, seat):
    """Samples with sword, shield and helper together but no beer in any store."""
    total = 0
    for sample in game["recruitment_stocks"]:
        if 20000 < sample["gf"] <= 50000:
            stores = sample["players"][seat]["warehouses"]
            total += any(w[2] and w[3] and w[5] for w in stores) and not any(
                w[4] for w in stores
            )
    return total


def measure(folder, start, model, recruitment_model=None):
    folder.mkdir(exist_ok=True, parents=True)
    result = play(
        folder,
        BUILD,
        False,
        start,
        timber=True,
        timber_model=model,
        garrison=True,
        recruitment=True,
        recruitment_model=recruitment_model,
    )
    m, s, i, _ = start
    game = json.loads((folder / f"{m}-{s}-{i}.json").read_text())
    assert game["players"][i]["unstaffed_orders"] == 0
    early = result["early"]
    row = {"outcome": result["outcome"], "gf": game["gf"]}
    if early:
        row.update(
            boards=early["produced_boards"],
            iron=early["produced_iron"],
            weapons=early["produced_weapons"],
            recruits=sum(
                r["count"]
                for r in game["recruitment_events"]
                if r["player"] == i and r["gf"] <= 50000
            ),
            starving=sum(
                r["player"] == i
                and r["gf"] <= 50000
                and r["mills"][1] > 0
                and not r["mill_input"]
                for r in game["timber"]
            ),
            land=early["country"],
            coins=early["produced_coins"],
            beer=early["produced_beer"],
            dry_samples=missing_beer(game, i),
        )
    return row


def reward(r):
    if "boards" not in r:
        if not r["outcome"]:
            raise ValueError("Missing interval")
        return 1000 * r["outcome"]
    return (
        0.95 * min(r["boards"], 280)
        - 13 * r["starving"]
        + 3 * r["iron"]
        + 7 * r["weapons"]
        + 16 * r["recruits"]
        + 0.045 * r["land"]
        + 2 * r["coins"]
    )


def train(pool, folder):
    rng = Random(1502)
    center = [1, 10, -15, -1, -1, 10, -2, -1, 1, -3, 2, 2, 0, 0, 0]
    finalists = []

    def evaluate(label, weights, games):
        dest = folder / label
        dest.mkdir()
        model = dest / "model.txt"
        model.write_text("BWT2 " + " ".join(map(str, weights)) + "\n")
        return [pool.submit(measure, dest, start, model) for start in games]

    def rank(label, pop, games):
        pending = [evaluate(f"{label}-{i}", w, games) for i, w in enumerate(pop)]
        results = [[f.result() for f in run] for run in pending]
        (folder / f"{label}.json").write_text(json.dumps(results))
        scored = [
            (mean(map(reward, rows)), w) for w, rows in zip(pop, results, strict=True)
        ]
        print(label, sorted(scored, reverse=True), flush=True)
        return [w for _, w in sorted(scored, reverse=True)]

    for g, sigma in enumerate([4, 3, 2]):
        pop = [center] + [
            [round(rng.gauss(x, sigma)) for x in center] for _ in range(7)
        ]
        ranked = rank(f"g{g}", pop, starts(151000 + 2 * g, 2))
        finalists.append(ranked[0])
        center = [round(mean(values)) for values in zip(*ranked[:3], strict=True)]
    best = rank("valid", finalists + [center], starts(151100, 6))[0]
    (folder / "timber_v15.txt").write_text("BWT2 " + " ".join(map(str, best)) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--jobs", type=int, default=16)
    args = parser.parse_args()
    base = args.folder.resolve()
    base.mkdir(parents=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        train(pool, base)
