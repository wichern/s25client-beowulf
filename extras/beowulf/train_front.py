# SPDX-License-Identifier: GPL-2.0-or-later
"""Train four action scores by evolutionary search against AIJH, then run paired tests."""

import argparse
import json
import random
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import mean
from subprocess import DEVNULL, run

ROOT = Path(__file__).resolve().parent
TRAIN = [
    ("DUELL.SWD", "ZIMA.SWD"),
    ("EISBERGE.SWD", "Feuertaufe.swd"),
    ("DUELL.SWD", "Iceland1.swd"),
]
TEST = ("Eigen2.swd", "Suempfe.swd", "WIRLAND.SWD")
# Start with a preference for a feasible attack. All four rows mutate independently.
INITIAL = [0] * 36
INITIAL[8] = 8
INITIAL[9] = 1
INITIAL[18 + 6] = 2


def export(path, weights):
    rows = [" ".join(map(str, weights[i : i + 9])) for i in range(0, 36, 9)]
    path.write_text("BWFR1\n" + "\n".join(rows) + "\n")


def play(binary, directory, name, seed, seat, limit, model):
    path = directory / f"{name}-{seed}-{seat}.json"
    players = ("beowulf", "aijh") if not seat else ("aijh", "beowulf")
    cmd = [
        binary,
        "--map",
        "<RTTR_RTTR>/MAPS/OTHER/" + name,
        "--objective",
        "domination",
        "--ai",
        players[0],
        "--ai",
        players[1],
        "--maxGF",
        str(limit),
        "--random_init",
        str(seed),
        "--random_ai_init",
        str(seed),
        "--result-json",
        path,
    ]
    if model:
        cmd.extend(["--beowulf-front-policy", model])
    run(cmd, cwd=ROOT, check=True, stdout=DEVNULL)
    game = json.loads(path.read_text())
    own, other = (game["players"][i] for i in (seat, 1 - seat))
    assert own["ai"] == "beowulf" and other["ai"] == "aijh"
    land, enemy = own["stats"]["country"], other["stats"]["country"]
    outcome = 1 if game["winner"] == seat else -1 if game["winner"] is not None else 0
    return {
        "map": name,
        "seed": seed,
        "seat": seat,
        "outcome": outcome,
        "gf": game["gf"],
        "score": outcome or (land - enemy) / max(1, land + enemy),
        "lead": not outcome and game["leader"] == seat,
        "actions": own["front_policy"] if model else {},
    }


def evaluate(pool, args, phase, population, maps, seeds, limit):
    batches = []
    for i, weights in enumerate(population):
        folder = args.output / f"{phase}-{i}"
        folder.mkdir()
        model = None
        if weights is not None:
            model = folder / "policy.txt"
            export(model, weights)
        batches.append(
            [
                pool.submit(play, args.binary, folder, name, seed, seat, limit, model)
                for name in maps
                for seed in seeds
                for seat in (0, 1)
            ]
        )
    summary = []
    for i, batch in enumerate(batches):
        games = [job.result() for job in batch]
        item = {
            "score": mean(g["score"] for g in games),
            "wins": sum(g["outcome"] == 1 for g in games),
            "losses": sum(g["outcome"] == -1 for g in games),
            "leads": sum(g["lead"] for g in games),
            "actions": dict(sum((Counter(g["actions"]) for g in games), Counter())),
        }
        print(phase, i, item, flush=True)
        summary.append(dict(**item, games=games, weights=population[i]))
    (args.output / f"{phase}.json").write_text(json.dumps(summary, indent=2))
    return sorted(summary, key=lambda x: x["score"], reverse=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument(
        "--binary",
        type=Path,
        default=ROOT.parents[1] / "build_Release/bin/beowulf-battle",
    )
    parser.add_argument("--jobs", type=int, default=16)
    parser.add_argument(
        "--long", action="store_true", help="Also test new starts at 400k GF"
    )
    args = parser.parse_args()
    args.binary = args.binary.resolve()
    args.output = args.output.resolve()
    args.output.mkdir(parents=True)
    rng = random.Random(76500)
    elite = [INITIAL]
    with ThreadPoolExecutor(args.jobs) as pool:
        for i, maps in enumerate(TRAIN):
            population = elite.copy()
            while len(population) < 6:
                parent = rng.choice(elite)
                population.append([w + round(rng.gauss(0, 4 - i)) for w in parent])
            ranked = evaluate(
                pool, args, f"train{i}", population, maps, [76500 + i], 120000
            )
            elite = [row["weights"] for row in ranked[:2]]
        # Select a checkpoint on fresh training-map starts before opening the test set.
        ranked = evaluate(
            pool,
            args,
            "select",
            elite + [INITIAL],
            ["DUELL.SWD", "ZIMA.SWD", "EISBERGE.SWD"],
            [76510],
            150000,
        )
        best = ranked[0]["weights"]
        export(args.output / "policy.txt", best)
        # A matched target selector separates the action policy from the change in target order.
        evaluate(
            pool,
            args,
            "target_only",
            [[1] + [0] * 35],
            TEST,
            range(76600, 76603),
            200000,
        )
        evaluate(pool, args, "test", [None, best], TEST, range(76600, 76603), 200000)
        if args.long:
            evaluate(
                pool, args, "long", [None, best], TEST, range(76700, 76703), 400000
            )


if __name__ == "__main__":
    main()
