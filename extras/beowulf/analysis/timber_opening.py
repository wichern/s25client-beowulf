# SPDX-License-Identifier: GPL-2.0-or-later
"""Compare the V13 replay opening and independent starts with two timber interventions."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import mean

from analysis.compare_construction import MAPS, ROOT, play
from train_front_economy import BUILD

VARIANTS = {
    "base": (False, False),
    "forest": (True, False),
    "mint": (False, True),
    "both": (True, True),
}
REPLAY = ("Suempfe.swd", 120201, 0, 400000)
STARTS = [(m, s, i, 50000) for m in MAPS for s in range(121000, 121004) for i in (0, 1)]


def measure(folder, key, start):
    m, s, i, _ = start
    forest, mint = VARIANTS[key]
    play(
        folder,
        BUILD,
        True,
        start,
        policy=ROOT / "front_v13.txt",
        timber=True,
        foresters=forest,
        mints=mint,
    )
    g = json.loads((folder / f"{m}-{s}-{i}.json").read_text())
    rows = [r for r in g["timber"] if r["player"] == i]
    series = g["series"]

    def produced(t):
        return series["players"][i][series["gf"].index(t)][2]

    def first(n):
        return next((r["gf"] // 1000 for r in rows if r["foresters"][1] >= n), 51)

    return [
        first(1),
        first(2),
        rows[19]["mints"][0],
        produced(20000),
        produced(50000),
        sum(r["stored_boards"] == 0 for r in rows[:50]),
        sum(r["mills"][1] > 0 and r["mill_input"] == 0 for r in rows[:50]),
        rows[49]["sites"],
    ]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--jobs", type=int, default=16)
    args = parser.parse_args()
    base = args.folder.resolve()
    for k in VARIANTS:
        (base / k).mkdir(parents=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        futures = {
            (start, k): pool.submit(measure, base / k, k, start)
            for start in [REPLAY, *STARTS]
            for k in VARIANTS
        }
        print(
            "first two staffed foresters (k GF), mints at 20k, boards at 20k/50k, empty store/mill samples, sites at 50k"
        )
        for k in VARIANTS:
            print("replay", k, futures[REPLAY, k].result(), flush=True)
        for m in [*MAPS, "all"]:
            for k in VARIANTS:
                data = [
                    futures[s, k].result() for s in STARTS if m == "all" or s[0] == m
                ]
                print(
                    m,
                    k,
                    [round(mean(col), 2) for col in zip(*data, strict=True)],
                    flush=True,
                )
