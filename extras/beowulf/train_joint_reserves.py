# SPDX-License-Identifier: GPL-2.0-or-later
"""Learn a joint reserve for smelting from paired AIJH games."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import mean

from train_reserves import ROOT, SWAMP, V9, run, test_starts

TRAINING = [
    (m, s, i, 350000)
    for m in (SWAMP, "Eigen2.swd", "WIRLAND.SWD", "DUELL.SWD")
    for s in range(115100, 115106 if m == SWAMP else 115101)
    for i in (0, 1)
]
PROFILES = [
    (start, reserve, window, protect, 0)
    for start in (60000, 80000)
    for reserve, window, protect in ((16, 30, 1), (32, 30, 1), (24, 20, 1), (24, 30, 0))
]


EXTRA = [
    (start, reserve, 30, 1, 36)
    for start in (50000, 60000, 70000)
    for reserve in (32, 56)
]


def export(path, profile):
    header, finish, *weights = V9.read_text().splitlines()
    if header != "BWFR9":
        raise ValueError("Expected V9")
    path.write_text(
        chr(10).join(["BWFR11", finish, " ".join(map(str, profile)), *weights, ""])
    )
    return path


def reward(row, early, late):
    if not tuple(row["start"]) == tuple(early["start"]) == tuple(late["start"]):
        raise ValueError("Unpaired games")
    if row["outcome"]:
        return 3 * row["outcome"]

    def iron(game, start, end):
        return sum(w["produced_iron"] for w in game["windows"][start:end])

    def retention(actual, target):
        return min(1, actual / max(1, target))

    early_score = retention(iron(row, 0, 2), max(10, iron(early, 0, 2)))
    total = retention(iron(row, 0, 7), max(20, iron(early, 0, 7)))
    sustained = mean(
        retention(iron(row, i, i + 1), max(2, iron(late, i, i + 1)))
        for i in range(4, 7)
    )
    return 0.4 * early_score + 0.2 * total + 0.4 * sustained


def train(pool, out):
    refs = [
        run(pool, out, "train-" + v, ROOT / f"front_{v}.txt", TRAINING)
        for v in ("v9", "v10")
    ]
    values = []
    for i, profile in enumerate(PROFILES):
        policy = export(out / f"joint-{i}.txt", profile)
        rows = run(pool, out, f"fit-{i}", policy, TRAINING)
        values.append(mean(reward(*triple) for triple in zip(rows, *refs, strict=True)))
        print("joint reward", values[-1], flush=True)
    best = max(range(len(values)), key=values.__getitem__)
    print("Selected", best, PROFILES[best], flush=True)
    export(out / "front_v11.txt", PROFILES[best])


def late_games(rows):
    return sum(
        row["start"][0] == SWAMP and any(w["produced_iron"] for w in row["windows"][4:])
        for row in rows
    )


def refine(pool, out):
    def read(label):
        return json.loads((out / f"{label}.json").read_text())

    refs = [read("train-" + v) for v in ("v9", "v10")]
    minimum = (late_games(refs[1]) + 1) // 2
    scores = []
    profiles = PROFILES + EXTRA
    for i, profile in enumerate(profiles):
        if i < len(PROFILES) or (out / f"fit-{i}.json").exists():
            stored = (out / f"joint-{i}.txt").read_text().splitlines()[2]
            params = tuple(map(int, stored.split()))
            if len(params) == 4:
                params = (*params, 0)
            if params != profile:
                raise ValueError("Cached profile mismatch")
            rows = read(f"fit-{i}")
        else:
            policy = export(out / f"joint-{i}.txt", profile)
            rows = run(pool, out, f"fit-{i}", policy, TRAINING)
        value = mean(reward(*triple) for triple in zip(rows, *refs, strict=True))
        count = late_games(rows)
        print(i, "joint reward", value, "late games", count, flush=True)
        scores.append((count >= minimum, value))
    best = max(range(len(scores)), key=scores.__getitem__)
    print("Selected", best, profiles[best], flush=True)
    export(out / "front_v11.txt", profiles[best])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument(
        "--stage", choices=("train", "refine", "baseline", "test"), required=True
    )
    parser.add_argument("--jobs", type=int, default=18)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor(args.jobs) as executor:
        if args.stage == "train":
            train(executor, output)
        elif args.stage == "refine":
            refine(executor, output)
        elif args.stage == "baseline":
            for key in ("v9", "v10"):
                run(
                    executor,
                    output,
                    key,
                    ROOT / f"front_{key}.txt",
                    test_starts(116200),
                )
        else:
            run(executor, output, "v11", output / "front_v11.txt", test_starts(116200))
