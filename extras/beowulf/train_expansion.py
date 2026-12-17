# SPDX-License-Identifier: GPL-2.0-or-later
"""Search for expansion and mine replacement parameters on paired AIJH starts."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import mean

from train_reserves import ROOT, SWAMP, run, run_game, test_starts

V11 = ROOT / "front_v11.txt"
TRAIN = [
    (m, s, i, 350000)
    for m in (SWAMP, "Eigen2.swd", "WIRLAND.SWD", "DUELL.SWD")
    for s in range(117100, 117106 if m == SWAMP else 117101)
    for i in (0, 1)
]
TEST = test_starts(118200)
CONTROLS = [(0, 0, 6), (3, 0, 6), (0, 15, 6)]
PROFILES = CONTROLS + [
    (cost, reserve, gain)
    for cost in (1, 5)
    for reserve, gain in ((8, 4), (20, 6), (40, 12))
]


def export(path, profile):
    header, finish, joint, *weights = V11.read_text().splitlines()
    if header != "BWFR11":
        raise ValueError("Expected V11")
    path.write_text(
        chr(10).join(
            ["BWFR12", finish, joint, " ".join(map(str, profile)), *weights, ""]
        )
    )
    return path


def reward(row):
    if row["outcome"]:
        return 3 * row["outcome"]
    windows = row["windows"]
    if len(windows) != 7:
        raise ValueError("Expected 350k training frames")

    def ratio(w, k, target):
        return min(1, w[k] / target)

    def supply(w):
        return min(
            ratio(w, "mined_coal", 10),
            ratio(w, "mined_iron_ore", 5),
            ratio(w, "produced_iron", 5),
        )

    early = min(1, sum(w["produced_iron"] for w in windows[:2]) / 40)
    sustained = mean(
        min(supply(a), supply(b))
        for a, b in zip(windows[2:6], windows[3:7], strict=True)
    )
    volume = min(1, sum(w["produced_iron"] for w in windows) / 100)
    return 0.3 * early + 0.4 * sustained + 0.3 * volume


def train(pool, out):
    pending = []
    for i, profile in enumerate(PROFILES):
        folder = out / f"fit-{i}"
        folder.mkdir()
        policy = export(out / f"expansion-{i}.txt", profile)
        pending.append(
            [pool.submit(run_game, folder, policy, start) for start in TRAIN]
        )
    scores = []
    for i, jobs in enumerate(pending):
        rows = [job.result() for job in jobs]
        (out / f"fit-{i}.json").write_text(json.dumps(rows, indent=2))
        scores.append(mean(map(reward, rows)))
        print(
            i,
            PROFILES[i],
            [sum(r["outcome"] == v for r in rows) for v in (1, -1, 0)],
            scores[-1],
            flush=True,
        )
    best = max(range(len(CONTROLS), len(scores)), key=scores.__getitem__)
    print("Selected", best, PROFILES[best], flush=True)
    export(out / "front_v12.txt", PROFILES[best])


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
            cost, reserve, minimum = map(
                int, (output / "front_v12.txt").read_text().splitlines()[3].split()
            )
            for key, profile in (
                ("expansion", (cost, 0, minimum)),
                ("mines", (0, reserve, minimum)),
            ):
                policy = export(output / f"{key}.txt", profile)
                run(executor, output, key, policy, [s for s in TEST if s[0] == SWAMP])
        elif args.stage == "baseline":
            for key in ("v9", "v11"):
                run(executor, output, key, ROOT / f"front_{key}.txt", TEST)
        else:
            run(executor, output, "v12", output / "front_v12.txt", TEST)
