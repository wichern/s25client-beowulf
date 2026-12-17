# SPDX-License-Identifier: GPL-2.0-or-later
"""Fit a linear garrison policy by paired policy search, then evaluate on separate maps."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import mean
from subprocess import DEVNULL, run

ROOT = Path(__file__).resolve().parents[1]
BASE = (0, 0, 0, 0)
# Bias, visible targets, proximity, capacity. Include both capacity preferences.
POLICIES = [
    BASE,
    (-1, 1, 0, 0),
    (-6, 2, 1, 0),
    (-9, 2, 1, 1),
    (-2, 2, 1, -1),
    (-6, 4, 0, 1),
]
TRAIN = ["DUELL.SWD", "Yy.swd", "Bergruft.swd", "EISBERGE.SWD"]
TEST = ["Eigen2.swd", "Suempfe.swd", "WIRLAND.SWD"]


def play(args, folder, weights, name, seed, seat, gf):
    path = folder / f"{name}-{seed}-{seat}.json"
    players = ["beowulf", "aijh"] if seat == 0 else ["aijh", "beowulf"]
    cmd = [
        args.binary,
        "--map",
        "<RTTR_RTTR>/MAPS/OTHER/" + name,
        "--objective",
        "domination",
        "--ai",
        players[0],
        "--ai",
        players[1],
        "--maxGF",
        str(gf),
        "--random_init",
        str(seed),
        "--random_ai_init",
        str(seed),
        "--result-json",
        path,
        "--beowulf-garrison=" + " ".join(map(str, weights)),
    ]
    run(cmd, cwd=ROOT, check=True, stdout=DEVNULL)
    data = json.loads(path.read_text())
    own, other = (data["players"][i] for i in (seat, 1 - seat))
    a, b = own["stats"]["country"], other["stats"]["country"]
    winner = data["winner"]
    outcome = 1 if winner == seat else -1 if winner is not None else 0
    return dict(
        map=name,
        seed=seed,
        seat=seat,
        outcome=outcome,
        lead=winner is None and data["leader"] == seat,
        score=outcome or (a - b) / max(1, a + b),
        **own["garrison"],
    )


def evaluate(args, pool, phase, policies, maps, seeds, gf):
    results = []
    for i, weights in enumerate(policies):
        folder = args.output / f"{phase}-{i}"
        folder.mkdir()
        games = [
            pool.submit(play, args, folder, weights, name, seed, seat, gf)
            for name in maps
            for seed in seeds
            for seat in range(2)
        ]
        results.append((weights, games))
    summary = []
    for weights, games in results:
        rows = [job.result() for job in games]
        item = {
            "weights": weights,
            "score": mean(r["score"] for r in rows),
            "wins": sum(r["outcome"] == 1 for r in rows),
            "losses": sum(r["outcome"] == -1 for r in rows),
            "leads": sum(r["lead"] for r in rows),
        }
        print(phase, item, flush=True)
        summary.append(dict(**item, games=rows))
    (args.output / f"{phase}.json").write_text(json.dumps(summary, indent=2))
    return summary


def report(summary):
    for item in summary:
        for name in TEST:
            rows = [r for r in item["games"] if r["map"] == name]
            totals = {
                key: sum(r[key] for r in rows)
                for key in (
                    "contact",
                    "stalled",
                    "stalled_with_reserves",
                    "stalled_with_inland_surplus",
                    "visible",
                    "attacked",
                    "understaffed",
                    "unavailable",
                    "ready",
                )
            }
            print(item["weights"], name, totals)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument(
        "--binary",
        type=Path,
        default=ROOT.parents[1] / "build_Release/bin/beowulf-battle",
    )
    parser.add_argument("--jobs", type=int, default=12)
    args = parser.parse_args()
    args.binary = args.binary.resolve()
    args.output = args.output.resolve()
    args.output.mkdir(parents=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        train = evaluate(args, pool, "train", POLICIES, TRAIN, [75100], 100000)
        # Compare the best intervention with the control even if the control led in training.
        best = max(train[1:], key=lambda x: x["score"])["weights"]
        print("Selected", best, flush=True)
        report(
            evaluate(
                args, pool, "test", [BASE, best], TEST, range(75200, 75203), 200000
            )
        )


if __name__ == "__main__":
    main()
