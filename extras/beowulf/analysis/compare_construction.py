# SPDX-License-Identifier: GPL-2.0-or-later
"""Compare construction checkpoints on paired starts with and without a learned front."""

import argparse
import csv
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import mean
from subprocess import DEVNULL, run

ROOT = Path(__file__).resolve().parents[1]
BINARY = ROOT.parents[1] / "build_Release/bin/beowulf-battle"
MAPS = ("Eigen2.swd", "Suempfe.swd", "WIRLAND.SWD")


def starts(seed_start):
    return [
        (m, s, seat, limit)
        for seed, limit in [(seed_start, 200000), (seed_start + 100, 400000)]
        for s in range(seed, seed + 3)
        for m in MAPS
        for seat in (0, 1)
    ]


def select(training):
    # The final comparison never enters selection. Resolve equal scores by
    # decisive wins, fewer losses and then the earlier checkpoint.
    with (training / "eval.csv").open() as f:
        rows = [
            r for r in csv.DictReader(f) if r["mode"] == "runtime" and r["map"] == "ALL"
        ]
    config = json.loads((training / "config.json").read_text())
    with (training / "metrics.csv").open() as f:
        first = int(next(csv.DictReader(f))["iteration"])
    expected = [
        i
        for i in range(first, config["iterations"] + 1)
        if i % config["eval_every"] == 0
    ]
    rows = [r for r in rows if int(r["iteration"]) > 0]
    if not expected or [int(r["iteration"]) for r in rows] != expected:
        raise ValueError("Missing validation round")
    if config.get("conversion_reward"):
        rows = [r for r in rows if int(r["iteration"]) > config["value_warmup_iters"]]
        if not rows:
            raise ValueError("No validation after policy training")
        order = ("wins", "losses", "score")
    else:
        order = ("score", "wins", "losses")

    def rank(row):
        values = {
            "wins": int(row["wins"]),
            "losses": -int(row["losses"]),
            "score": float(row["score"]),
        }
        return tuple(values[key] for key in order) + (-int(row["iteration"]),)

    best = max(rows, key=rank)
    return training / best["label"] / "buildorder_model.bin"


def play(
    folder,
    model,
    front,
    start,
    *,
    trace_supply=False,
    recruitment=False,
    trace_defense=0,
    recruitment_model=None,
    policy=None,
    trials=False,
    timber=False,
    foresters=False,
    mints=False,
    timber_model=None,
    garrison=False,
):
    name, seed, seat, limit = start
    path = folder / f"{name}-{seed}-{seat}.json"
    players = ["beowulf", "aijh"] if seat == 0 else ["aijh", "beowulf"]
    cmd = [
        BINARY,
        "--map",
        "<RTTR_RTTR>/MAPS/OTHER/" + name,
        "--ai",
        players[0],
        "--ai",
        players[1],
        "--random_init",
        str(seed),
        "--random_ai_init",
        str(seed),
        "--objective",
        "domination",
        "--maxGF",
        str(limit),
        "--stats-interval",
        "1000" if timber else "25000",
        "--result-json",
        path,
        "--beowulf-unified-construction",
        "--beowulf-buildorder-model",
        model,
    ]
    if timber:
        cmd.append("--trace-timber")
    if timber_model:
        cmd.extend(["--beowulf-timber-model", timber_model])
    if garrison:
        cmd.append("--beowulf-require-garrison")
    if foresters:
        cmd.append("--beowulf-early-foresters")
    if mints:
        cmd.append("--beowulf-limit-mints")
    if trace_defense:
        cmd.extend(["--trace-military-defense", str(trace_defense)])
    if recruitment_model:
        cmd.extend(["--beowulf-recruitment-model", recruitment_model])
    if recruitment:
        cmd.append("--trace-recruitment")
    if trace_supply:
        cmd.append("--trace-supply-producers")
    if front or policy:
        cmd.extend(["--beowulf-front-policy", policy or ROOT / "front_v6_focused.txt"])
    if trials:
        cmd.extend(["--long-front-trials", "--front-trials", path.with_suffix(".txt")])
    run(cmd, cwd=ROOT, check=True, stdout=DEVNULL)
    game = json.loads(path.read_text())
    own, other = [game["players"][i] for i in (seat, 1 - seat)]
    assert own["ai"] == "beowulf" and other["ai"] == "aijh"
    land = [p["stats"]["country"] for p in (own, other)]
    result = 1 if game["winner"] == seat else 0 if game["winner"] is None else -1
    # Very short games can end before the first statistics interval.
    series = game.get("series")
    early = None
    if series and 50000 in series["gf"]:
        early = dict(
            zip(
                series["metric_names"],
                series["players"][seat][series["gf"].index(50000)],
            )
        )
    return {
        "start": start,
        "outcome": result,
        "lead": result == 0 and land[0] > land[1],
        "score": result or (land[0] - land[1]) / max(1, sum(land)),
        "early": early,
    }


def report(output, reference="base"):
    for mode in ("standard", "front"):
        rows = [
            json.loads((output / f"{key}-{mode}.json").read_text())
            for key in (reference, "candidate")
        ]
        assert [x["start"] for x in rows[0]] == [x["start"] for x in rows[1]]
        paired = [i for i in range(len(rows[0])) if all(r[i]["early"] for r in rows)]
        print(reference, mode, "matched at 50k", len(paired))
        for games in rows:
            for limit in [200000, 400000, 0]:
                sample = [g for g in games if not limit or g["start"][3] == limit]
                print(
                    limit,
                    [sum(g["outcome"] == k for g in sample) for k in (1, -1, 0)],
                    sum(g["lead"] for g in sample),
                    round(mean(g["score"] for g in sample), 4),
                )
            print(
                {
                    k: round(mean(games[i]["early"][k] for i in paired), 2)
                    for k in (
                        "produced_food",
                        "mined_coal",
                        "produced_iron",
                        "produced_weapons",
                        "military",
                        "open_building_sites",
                    )
                }
            )
        diff = [b["score"] - a["score"] for a, b in zip(*rows)]
        print(
            "better/tie/worse",
            sum(x > 0 for x in diff),
            diff.count(0),
            sum(x < 0 for x in diff),
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    source = parser.add_mutually_exclusive_group()
    source.add_argument(
        "--initial", type=Path, help="Also test the policy used to initialize training"
    )
    source.add_argument(
        "--training",
        type=Path,
        help="Use the selected candidate instead of the bundled baseline",
    )
    parser.add_argument("--jobs", type=int, default=16)
    parser.add_argument("--seed-start", type=int, default=84200)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(exist_ok=True, parents=True)
    model = (
        select(args.training.resolve())
        if args.training
        else args.initial.resolve()
        if args.initial
        else ROOT.parents[1] / "libs/s25main/ai/beowulf/construction_model.bin"
    )
    key = "candidate" if args.training else "initial" if args.initial else "base"
    print(key, model, flush=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        for mode in ("standard", "front"):
            folder = output / f"{key}-{mode}"
            folder.mkdir()
            jobs = [
                pool.submit(play, folder, model, mode == "front", start)
                for start in starts(args.seed_start)
            ]
            rows = [job.result() for job in jobs]
            (output / f"{folder.name}.json").write_text(json.dumps(rows, indent=2))
            print(mode, len(rows), flush=True)
    if args.training:
        report(output)
        if (output / "initial-front.json").exists():
            report(output, "initial")
