# SPDX-License-Identifier: GPL-2.0-or-later
"""Compare equal-duration production windows and report all outcomes separately."""

import argparse
import json
from pathlib import Path
from statistics import mean

GOODS = (
    "mined_coal",
    "mined_iron_ore",
    "produced_iron",
    "produced_coins",
    "produced_weapons",
    "produced_beer",
    "produced_food",
    "produced_boards",
)


def totals(row, metric, start=0):
    return sum(w[metric] for w in row["windows"][start:])


def diagnose(folder):
    """Report input shortages using complete 400k Suempfe traces only."""
    from statistics import median

    sample = []
    for path in sorted(folder.glob("Suempfe*.json")):
        game = json.loads(path.read_text())
        if game["finished"] or game["gf"] != 400000:
            continue
        seat = int(path.stem[-1])
        events = [e for e in game["supply_producer_events"] if e["player"] == seat]
        mines = [e for e in events if e["type"] == 11]
        idle = [
            e["stock"]
            for e in events
            if e["type"] == 26 and e["event"] == "idle_inputs"
        ]
        last = max((e["gf"] for e in mines if e["event"] == "output"), default=0)
        stocks = [s["players"][seat] for s in game["mining_stocks"]]
        sample.append((mines, idle, last, stocks, game["players"][seat]))
    if not sample:
        raise ValueError("No complete Suempfe traces")
    print(
        "400k games", len(sample), "median last coal", median(row[2] for row in sample)
    )
    print("No coal mine", sum(row[4]["buildings"][11] == 0 for row in sample))
    for event in ("worker_arrived", "out_of_resource"):
        print(event, sum(any(e["event"] == event for e in row[0]) for row in sample))
    print(
        "Food left at end",
        sum(any(row[3][-1][k] for k in ("bread", "meat", "fish")) for row in sample),
    )
    for i, name in enumerate(("ore", "coal")):
        print(
            "Last smelter idle event missing only",
            name,
            sum(
                bool(idle) and idle[-1][i] == 0 and idle[-1][1 - i] > 0
                for _, idle, *_ in sample
            ),
        )
    for k in ("coal_ground", "ore_ground"):
        print(k, [median(row[3][i][k] for row in sample) for i in range(9, 80, 10)])


def report(folder, joint=False, expansion=False):
    labels = ("v9", "v10", "v11") if joint else ("v9", "v10")
    if expansion:
        labels = ("v9", "v11", "v12")
    runs = [json.loads((folder / f"{key}.json").read_text()) for key in labels]
    starts = [r["start"] for r in runs[0]]
    if (
        not starts
        or any(starts != [r["start"] for r in run] for run in runs[1:])
        or len({tuple(s) for s in starts}) != len(starts)
    ):
        raise ValueError("Expected distinct paired starts")
    for name in ["all", *sorted({s[0] for s in starts})]:
        selected = [i for i, s in enumerate(starts) if name == "all" or s[0] == name]
        common = [i for i in selected if all(len(r[i]["windows"]) == 8 for r in runs)]
        early = [i for i in selected if all(len(r[i]["windows"]) >= 2 for r in runs)]
        print(
            name,
            len(selected),
            "matched at 400k",
            len(common),
            "matched at 100k",
            len(early),
        )
        for label, run in zip(labels, runs, strict=True):
            rows = [run[i] for i in selected]
            print(
                label,
                [sum(r["outcome"] == v for r in rows) for v in (1, -1, 0)],
                sum(r["lead"] for r in rows),
            )
            if early:
                print(
                    "matched through 100k",
                    {
                        k: round(
                            mean(
                                sum(w[k] for w in run[i]["windows"][:2]) for i in early
                            ),
                            2,
                        )
                        for k in ("produced_iron", "produced_coins", "produced_weapons")
                    },
                )
            if not common:
                continue
            rows = [run[i] for i in common]
            print(
                "iron through 100k",
                round(
                    mean(
                        sum(w["produced_iron"] for w in r["windows"][:2]) for r in rows
                    ),
                    2,
                ),
            )
            print(
                "iron by 50k",
                [
                    round(mean(r["windows"][i]["produced_iron"] for r in rows), 2)
                    for i in range(8)
                ],
            )
            print(
                "total / after 150k / after 200k",
                {
                    k: [
                        round(mean(totals(r, k, j) for r in rows), 2) for j in (0, 3, 4)
                    ]
                    for k in GOODS
                },
            )
            if expansion:
                for k in ("mined_coal", "mined_iron_ore", "produced_iron"):
                    print(
                        k,
                        "consecutive late windows >= 5",
                        sum(
                            any(
                                min(r["windows"][i][k], r["windows"][i + 1][k]) >= 5
                                for i in range(4, 7)
                            )
                            for r in rows
                        ),
                    )
            print(
                "iron active games after 200k",
                sum(totals(r, "produced_iron", 4) > 0 for r in rows),
                "active windows",
                [
                    sum(r["windows"][i]["produced_iron"] > 0 for r in rows)
                    for i in range(8)
                ],
            )
        if expansion:
            counts = []
            for i in selected:
                m, seed, seat, _ = starts[i]
                game = json.loads(
                    (folder / "v12" / f"{m}-{seed}-{seat}.json").read_text()
                )
                counts.append(game["players"][seat]["front_policy"])
            for key in (
                "resource_sites",
                "planned_mines",
                "ready_mines",
                "overlap_mines",
            ):
                print(
                    key,
                    sum(c[key] for c in counts),
                    "in games",
                    sum(c[key] > 0 for c in counts),
                )
        if common:
            delta = [
                totals(runs[-1][i], "produced_iron", 4)
                - totals(runs[0][i], "produced_iron", 4)
                for i in common
            ]
            print(
                labels[-1],
                "vs v9 late iron better/equal/worse",
                sum(x > 0 for x in delta),
                delta.count(0),
                sum(x < 0 for x in delta),
            )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--diagnose", action="store_true")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--joint", action="store_true")
    group.add_argument("--expansion", action="store_true")
    args = parser.parse_args()
    if args.diagnose:
        diagnose(args.folder)
    else:
        report(args.folder, args.joint, args.expansion)
