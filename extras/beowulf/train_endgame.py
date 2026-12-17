# SPDX-License-Identifier: GPL-2.0-or-later
"""Fit endgame parameters by paired AIJH simulation, keeping the V12 weights."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from itertools import product
from pathlib import Path
from statistics import mean

from train_reserves import ROOT, SWAMP, run, run_game, test_starts

V12 = ROOT / "front_v12.txt"
TRAIN = [
    (m, s, i, 350000)
    for m in (SWAMP, "Eigen2.swd", "WIRLAND.SWD")
    for s in range(119100, 119104)
    for i in (0, 1)
]
TEST = test_starts(120200)
PROFILES = [
    (threshold, rank, stone, loss, 0)
    for threshold, rank, (stone, loss) in product((12, 32), (2, 3), ((4, 24), (8, 80)))
] + [
    (32, rank, stone, loss, 1) for rank in (2, 3) for stone, loss in ((4, 24), (8, 80))
]


def export(path, profile):
    header, *body = V12.read_text().splitlines()
    if header != "BWFR12":
        raise ValueError("Expected V12")
    path.write_text(
        chr(10).join(["BWFR13", *body[:3], " ".join(map(str, profile)), *body[3:], ""])
    )
    return path


def stats(folder, start):
    name, seed, seat, _ = start
    players = json.loads((folder / f"{name}-{seed}-{seat}.json").read_text())["players"]
    own, other = players[seat], players[1 - seat]
    return {
        "losses": other["stats"]["vanquished"],
        "wins": own["stats"]["vanquished"],
        "remaining": sum(own["jobs"][21:26]),
        "high": sum(own["jobs"][24:26]),
        "land": own["stats"]["country"],
        **own["front_policy"],
    }


def reward(row, base, game, ref):
    if tuple(row["start"]) != tuple(base["start"]):
        raise ValueError("Unpaired games")
    if row["outcome"]:
        return 3 * row["outcome"]
    if base["outcome"]:
        return 0

    def delta(k, scale):
        return max(-1, min(1, (game[k] - ref[k]) / scale))

    return (
        -0.4 * delta("losses", 10)
        + 0.25 * delta("remaining", 10)
        + 0.15 * delta("high", 5)
        + 0.2 * delta("land", 300)
    )


def train(pool, out):
    pending = []
    for i, profile in enumerate([None, *PROFILES]):
        folder = out / f"fit-{i}"
        folder.mkdir()
        policy = export(out / f"profile-{i}.txt", profile) if profile else V12
        pending.append(
            [pool.submit(run_game, folder, policy, start) for start in TRAIN]
        )
    values = []
    for i, jobs in enumerate(pending):
        rows = [job.result() for job in jobs]
        games = [stats(out / f"fit-{i}", start) for start in TRAIN]
        (out / f"fit-{i}.json").write_text(json.dumps(rows, indent=2))
        if i == 0:
            baseline, ref = rows, games
        values.append(
            mean(reward(*args) for args in zip(rows, baseline, games, ref, strict=True))
        )
        print(
            i,
            [sum(r["outcome"] == v for r in rows) for v in (1, -1, 0)],
            round(values[-1], 4),
            {
                k: sum(g.get(k, 0) for g in games)
                for k in ("losses", "aimed", "retired", "rank_filtered")
            },
            flush=True,
        )
    best = max(range(1, len(values)), key=values.__getitem__)
    print("Selected", best, PROFILES[best - 1], flush=True)
    export(out / "front_v13.txt", PROFILES[best - 1])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument(
        "--stage", choices=("train", "baseline", "test", "ablate"), required=True
    )
    parser.add_argument("--jobs", type=int, default=18)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor(args.jobs) as executor:
        if args.stage == "train":
            train(executor, output)
        elif args.stage == "ablate":
            chosen = list(
                map(int, (output / "front_v13.txt").read_text().splitlines()[4].split())
            )
            for i, key in enumerate(("no-rank", "no-targeting", "no-retirement"), 1):
                profile = chosen.copy()
                profile[i] = 0
                variant = export(output / f"{key}.txt", profile)
                run(executor, output, key, variant, [s for s in TEST if s[0] == SWAMP])
        elif args.stage == "baseline":
            run(executor, output, "v12", V12, TEST)
        else:
            run(executor, output, "v13", output / "front_v13.txt", TEST)
