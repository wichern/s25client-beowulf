# SPDX-License-Identifier: GPL-2.0-or-later
"""Replay paired openings and separate missing smelters from low throughput."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import mean

from compare_construction import MAPS, play

SMELTER = 26  # BuildingType::Ironsmelter
LIMIT = 50_000


def measure(path):
    game = json.loads(path.read_text())
    if game["gf"] < LIMIT:
        return None
    seat = int(path.stem.split("-")[-1])
    series = game["series"]
    metrics = dict(
        zip(series["metric_names"], series["players"][seat][-1], strict=True)
    )

    def smelter_events(key):
        return [e for e in game[key] if e["player"] == seat and e["type"] == SMELTER]

    orders = smelter_events("mining_order_events")
    events = smelter_events("supply_producer_events")
    outputs = [e["gf"] for e in events if e["event"] == "output"]
    idle = [e["stock"] for e in events if e["event"] == "idle_inputs"]
    return {
        "no_permit": int(not any(e["event"] == "authorized" for e in orders)),
        "no_site": int(not any(e["event"] == "site_added" for e in events)),
        "no_output": int(not outputs),
        "first_output_capped": min(outputs, default=LIMIT),
        "coal_delivered": sum(
            e["event"] == "delivered" and e["ware"] == "GoodType::Coal" for e in events
        ),
        "missing_coal_events": sum(ore > 0 and coal == 0 for ore, coal in idle),
        "missing_ore_events": sum(ore == 0 and coal > 0 for ore, coal in idle),
        "coal_stock": game["mining_stocks"][-1]["players"][seat]["coal"],
        **{
            k: metrics[k]
            for k in (
                "mined_coal",
                "mined_iron_ore",
                "produced_iron",
                "produced_weapons",
                "military",
            )
        },
    }


def report(before, after):
    files = sorted(p.name for p in before.glob("*.json"))
    if not files or files != sorted(p.name for p in after.glob("*.json")):
        raise ValueError("Expected identical nonempty start sets")
    pairs = [(measure(before / f), measure(after / f)) for f in files]
    matched = [(a, b) for a, b in pairs if a and b]
    print("Matched openings", len(matched), "of", len(files))
    if not matched:
        return
    for key in matched[0][0]:
        aggregate = sum if key.startswith("no_") else mean
        print(key, *(round(aggregate(p[i][key] for p in matched), 2) for i in (0, 1)))
    both = [(a, b) for a, b in matched if not a["no_output"] and not b["no_output"]]
    print(
        "Both produced",
        len(both),
        "total iron",
        *(sum(p[i]["produced_iron"] for p in both) for i in (0, 1)),
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    parser.add_argument("--models", nargs=2, type=Path)
    parser.add_argument("--seed", type=int, default=87200)
    parser.add_argument("--seeds", type=int, default=24)
    parser.add_argument("--jobs", type=int, default=18)
    args = parser.parse_args()
    if args.models:
        with ThreadPoolExecutor(args.jobs) as pool:
            jobs = []
            for folder, model in zip(
                (args.before, args.after), args.models, strict=True
            ):
                folder.mkdir(parents=True)
                for seed in range(args.seed, args.seed + args.seeds):
                    for name in MAPS:
                        for seat in (0, 1):
                            start = name, seed, seat, LIMIT
                            jobs.append(
                                pool.submit(
                                    play,
                                    folder.resolve(),
                                    model.resolve(),
                                    False,
                                    start,
                                    trace_supply=True,
                                )
                            )
            for job in jobs:
                job.result()
    report(args.before, args.after)
