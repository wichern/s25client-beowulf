# SPDX-License-Identifier: GPL-2.0-or-later
"""Fit production pacing on fixed game starts and measure held-out long games."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from itertools import product
from pathlib import Path
from statistics import mean

from analysis.compare_construction import MAPS, ROOT, play
from train_front_economy import BUILD

V9 = ROOT / "front_v9.txt"
SWAMP = "Suempfe.swd"
PROFILES = list(product((0, 18, 36), (0, 1), (0, 1), (0,)))
REFINED = [(36, 1, 1, 0), (36, 1, 1, 1), (36, 1, 1, 2), (36, 1, 0, 1), (36, 0, 0, 1)]
TRAIN = [
    (m, s, i, 350000)
    for m in (SWAMP, "DUELL.SWD", "Yy.swd", "EISBERGE.SWD")
    for s in range(112100, 112106 if m == SWAMP else 112101)
    for i in (0, 1)
]


def test_starts(seed):
    return [
        (m, s, i, 400000) for m in MAPS for s in range(seed, seed + 18) for i in (0, 1)
    ]


def export(path, profile):
    header, finish, *weights = V9.read_text().splitlines()
    if header != "BWFR9":
        raise ValueError("Expected V9")
    path.write_text(
        chr(10).join(["BWFR10", finish, " ".join(map(str, profile)), *weights, ""])
    )
    return path


def production(game, seat):
    series = game.get("series", {})
    previous = {}
    windows = []
    for gf, values in zip(
        series.get("gf", []), series.get("players", [[], []])[seat], strict=True
    ):
        if gf % 50000:
            continue
        current = dict(zip(series["metric_names"], values, strict=True))
        windows.append({k: current[k] - previous.get(k, 0) for k in current})
        previous = current
    return windows


def score(windows, outcome):
    # Fixed denominator. A quick victory receives full credit for remaining windows.
    credit = 0
    for i in range(2, 7):
        if i >= len(windows):
            credit += int(outcome == 1)
            continue
        w = windows[i]
        credit += (
            0.45 * min(1, w["produced_iron"] / 5)
            + 0.35 * min(1, w["produced_weapons"] / 4)
            + 0.2 * min(1, w["produced_coins"] / 4)
        )
    iron = sum(w["produced_iron"] for w in windows)
    return 2 * outcome + credit / 5 + 0.3 * min(1, iron / 50)


def run_game(folder, policy, start):
    name, seed, seat, _ = start
    row = play(folder, BUILD, True, start, policy=policy)
    game = json.loads((folder / f"{name}-{seed}-{seat}.json").read_text())
    windows = production(game, seat)
    return {
        "start": start,
        "outcome": row["outcome"],
        "lead": row["lead"],
        "gf": game["gf"],
        "fitness": score(windows, row["outcome"]),
        "windows": windows,
    }


def run(pool, output, label, policy, games):
    folder = output / label
    folder.mkdir()
    rows = [
        job.result()
        for job in [pool.submit(run_game, folder, policy, start) for start in games]
    ]
    (output / f"{label}.json").write_text(json.dumps(rows, indent=2))
    print(
        label,
        [sum(r["outcome"] == v for r in rows) for v in (1, -1, 0)],
        round(mean(r["fitness"] for r in rows), 4),
        flush=True,
    )
    return rows


def training_value(row, refine):
    value = row["fitness"]
    if refine and row["start"][0] == SWAMP:
        late = sum(w["produced_iron"] for w in row["windows"][3:])
        value += 0.5 * (1 if row["outcome"] == 1 else min(1, late / 12))
    return value


def train(pool, output, refine=False):
    profiles = REFINED if refine else PROFILES
    results = []
    for i, profile in enumerate(profiles):
        policy = export(output / f"policy-{i}.txt", profile)
        rows = run(pool, output, f"fit-{i}", policy, TRAIN)
        results.append(mean(training_value(r, refine) for r in rows))
        print("selection score", results[-1], flush=True)
    best = max(range(len(results)), key=results.__getitem__)
    print("Selected", best, profiles[best], flush=True)
    export(output / "front_v10.txt", profiles[best])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument(
        "--stage", choices=("train", "refine", "baseline", "test"), required=True
    )
    parser.add_argument("--jobs", type=int, default=18)
    parser.add_argument(
        "--seed", type=int, default=114200, help="First evaluation seed"
    )
    args = parser.parse_args()
    games = test_starts(args.seed)
    if {s[:3] for s in TRAIN}.intersection(s[:3] for s in games):
        parser.error("Evaluation seeds overlap training")
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        if args.stage in ("train", "refine"):
            train(pool, output, args.stage == "refine")
        elif args.stage == "baseline":
            run(pool, output, "v9", V9, games)
        else:
            run(pool, output, "v10", output / "front_v10.txt", games)
