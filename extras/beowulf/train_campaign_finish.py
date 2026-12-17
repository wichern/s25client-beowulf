# SPDX-License-Identifier: GPL-2.0-or-later
"""Learn when and how to press a lead on previous campaign timeouts."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from random import Random
from statistics import mean

from train_joint_campaign import ROOT, games, simulate

# Three V20 timeouts per map and seat. No validation or test seeds.
STALLS = {
    "Eigen2.swd": ((204, 206, 209), (200, 202, 203)),
    "Suempfe.swd": ((202, 204, 206), (200, 201, 202)),
    "WIRLAND.SWD": ((201, 202, 203), (200, 202, 206)),
}


V21_TIMEOUTS = [
    ("Eigen2.swd", 210200, 1, 180000),
    ("Suempfe.swd", 210200, 1, 180000),
    ("WIRLAND.SWD", 210200, 0, 180000),
    ("WIRLAND.SWD", 210200, 1, 180000),
    ("Suempfe.swd", 210201, 1, 180000),
    ("WIRLAND.SWD", 210201, 1, 180000),
    ("Eigen2.swd", 210202, 0, 180000),
    ("Eigen2.swd", 210202, 1, 180000),
    ("Suempfe.swd", 210202, 0, 180000),
    ("WIRLAND.SWD", 210202, 1, 180000),
    ("WIRLAND.SWD", 210203, 0, 180000),
    ("Eigen2.swd", 210204, 1, 180000),
    ("Suempfe.swd", 210204, 1, 180000),
    ("WIRLAND.SWD", 210204, 0, 180000),
    ("WIRLAND.SWD", 210204, 1, 180000),
    ("Eigen2.swd", 210205, 0, 180000),
    ("Suempfe.swd", 210205, 1, 180000),
    ("WIRLAND.SWD", 210205, 1, 180000),
    ("Suempfe.swd", 210206, 1, 180000),
    ("Eigen2.swd", 210207, 1, 180000),
    ("Suempfe.swd", 210207, 1, 180000),
    ("WIRLAND.SWD", 210207, 0, 180000),
    ("Suempfe.swd", 210208, 1, 180000),
    ("Suempfe.swd", 210209, 1, 180000),
]


def finish_reward(score):
    # assess returns +/-[5,6] for decisive games and [-2,2] at timeout.
    if score >= 5:
        return 10 + score - 5
    if score <= -5:
        return -10 + score + 5
    return -2 + 0.25 * score


def train(base, pool, breakthrough=False):
    magic = "BWR6 " if breakthrough else "BWR5 "
    rng = Random(2201 if breakthrough else 2101)
    fixed = (
        (ROOT / ("campaign_v21.txt" if breakthrough else "campaign_v20.txt"))
        .read_text()
        .split()[1:]
    )

    def rank(label, pop, starts):
        pending = []
        for i, w in enumerate(pop):
            folder = base / f"{label}-{i}"
            folder.mkdir()
            model = folder / "model.txt"
            model.write_text(magic + " ".join(fixed + list(map(str, w))) + "\n")
            pending.append([pool.submit(simulate, folder, model, s) for s in starts])
        scores = [[finish_reward(f.result()) for f in run] for run in pending]
        (base / f"{label}.json").write_text(json.dumps(scores))
        ranked = sorted(
            [(mean(r), w) for r, w in zip(scores, pop, strict=True)], reverse=True
        )
        print(label, ranked, flush=True)
        return [w for _, w in ranked]

    center = [-5, 1, 3, 6, -2, 16, -14, -50, -25, 3]
    scales = [2, 1, 1, 2, 2, 5, 5, 16, 12, 1]
    if breakthrough:
        center = [5, 10, 20, 3, 14, 12, -70]
        scales = [1, 2, 6, 2, 5, 5, 18]
    finalists = []
    for g, sigma in enumerate((3, 2, 1)):
        starts = [
            (m, 200000 + seeds[g], seat, 160000)
            for m, pairs in STALLS.items()
            for seat, seeds in enumerate(pairs)
        ]
        if breakthrough:
            starts = V21_TIMEOUTS[g::3]
        pop = [center]
        for _ in range(4):
            w = [
                round(rng.gauss(x, sigma * k))
                for x, k in zip(center, scales, strict=True)
            ]
            if breakthrough:
                w[0] = max(1, w[0])
                w[1] = max(1, w[1])
                w[3] = min(15, w[3])
            else:
                w[-1] = max(0, min(10, w[-1]))
            pop.append(w)
        ranked = rank(f"g{g}", pop, starts)
        finalists.append(ranked[0])
        center = [round(mean(col)) for col in zip(*ranked[:2], strict=True)]
    best = rank(
        "valid",
        finalists + [center],
        games(220100 if breakthrough else 210100, 2, 225000),
    )[0]
    (base / ("campaign_v22.txt" if breakthrough else "campaign_v21.txt")).write_text(
        magic + " ".join(fixed + list(map(str, best))) + "\n"
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--jobs", type=int, default=16)
    parser.add_argument("--breakthrough", action="store_true")
    args = parser.parse_args()
    base = args.folder.resolve()
    base.mkdir(parents=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        train(base, pool, args.breakthrough)
