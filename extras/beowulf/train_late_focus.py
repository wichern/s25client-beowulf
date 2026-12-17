# SPDX-License-Identifier: GPL-2.0-or-later
"""Learn to concentrate garrisons when leading against AIJH without a ready attack."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from random import Random
from statistics import mean

from train_campaign_finish import finish_reward
from train_joint_campaign import ROOT, simulate

LIMITS = [
    (1, 12),
    (4, 30),
    (10, 240),
    (-1, 12),
    (0, 35),
    (0, 120),
    (-150, 100),
    (0, 18),
]


def leads(v):
    key = {28: "focus_train", 29: "focus_validation"}[v]
    return json.loads((ROOT / "campaign_starts.json").read_text())[key]


def model(weights):
    return " ".join(
        [
            "BWR13",
            *(ROOT / "campaign_v28.txt").read_text().split()[1:],
            *map(str, weights),
        ]
    ) + chr(10)


def transfer(weights):
    # Apply the same eight fitted parameters to the V21 economy.
    return " ".join(
        [
            "BWR14",
            *(ROOT / "campaign_v21.txt").read_text().split()[1:],
            *map(str, weights),
        ]
    ) + chr(10)


def train(base, pool):
    rng = Random(3001)

    def rank(label, pop, starts):
        pending = []
        for i, w in enumerate(pop):
            folder = base / f"{label}-{i}"
            folder.mkdir(parents=True)
            path = folder / "model.txt"
            path.write_text(model(w))
            pending.append([pool.submit(simulate, folder, path, s) for s in starts])
        scores = [[finish_reward(f.result()) for f in batch] for batch in pending]
        (base / f"{label}.json").write_text(json.dumps(scores))
        order = sorted(range(len(pop)), key=lambda i: mean(scores[i]), reverse=True)
        print(label, order, [round(mean(r), 3) for r in scores], flush=True)
        return [pop[i] for i in order]

    center = [4, 12, 100, 3, 12, 40, -30, 6]
    scales = [3, 6, 55, 4, 10, 40, 65, 6]
    finalists = []
    samples = leads(28)
    for i, sigma in enumerate((1.5, 1, 0.7)):
        pop = [center]
        for _ in range(3):
            pop.append(
                [
                    min(hi, max(lo, round(rng.gauss(x, sigma * s))))
                    for x, s, (lo, hi) in zip(center, scales, LIMITS, strict=True)
                ]
            )
        ranked = rank(f"g{i}", pop, [s[:3] + [300000] for s in samples[i::3]])
        finalists.append(ranked[0])
        center = [round(mean(c)) for c in zip(*ranked[:2], strict=True)]
    best = rank("valid", finalists + [center], leads(29))[0]
    (base / "campaign_v30.txt").write_text(model(best))
    (base / "campaign_v30b.txt").write_text(transfer(best))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    with ThreadPoolExecutor(16) as pool:
        train(args.folder.resolve(), pool)
