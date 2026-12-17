# SPDX-License-Identifier: GPL-2.0-or-later
"""Report outcomes on all starts and losses at equal time on paired V12/V13 games."""

import argparse
import json
from pathlib import Path
from statistics import mean

from train_endgame import SWAMP, TEST, stats


def report(folder):
    versions = ("v12", "v13")
    runs = {v: json.loads((folder / f"{v}.json").read_text()) for v in versions}
    for rows in runs.values():
        if [tuple(r["start"]) for r in rows] != TEST:
            raise ValueError("Unexpected evaluation starts")
    data = {v: [stats(folder / v, s) for s in TEST] for v in versions}
    for m in ["all", *sorted({s[0] for s in TEST})]:
        ix = [i for i, s in enumerate(TEST) if m == "all" or s[0] == m]
        common = [
            i for i in ix if all(runs[v][i]["gf"] == TEST[i][3] for v in versions)
        ]
        print(m, len(ix), "common", len(common))
        for v in versions:
            print(v, [sum(runs[v][i]["outcome"] == x for i in ix) for x in (1, -1, 0)])
            if common:
                print(
                    "400k means",
                    {
                        k: round(mean(data[v][i][k] for i in common), 2)
                        for k in (
                            "losses",
                            "wins",
                            "remaining",
                            "high",
                            "land",
                            "attack",
                            "catapults_completed",
                        )
                    },
                )
            if v == "v13":
                print(
                    "events and games",
                    {
                        k: (
                            sum(data[v][i][k] for i in ix),
                            sum(data[v][i][k] > 0 for i in ix),
                        )
                        for k in ("scarce_checks", "rank_filtered", "aimed", "retired")
                    },
                )
        delta = [data["v13"][i]["losses"] - data["v12"][i]["losses"] for i in common]
        print(
            "fewer/equal/more losses",
            sum(x < 0 for x in delta),
            delta.count(0),
            sum(x > 0 for x in delta),
        )


def ablations(folder):
    starts = [s for s in TEST if s[0] == SWAMP]
    keys = ("v12", "v13", "no-rank", "no-targeting", "no-retirement")
    games = {}
    for key in keys:
        rows = json.loads((folder / f"{key}.json").read_text())
        rows = [r for r in rows if r["start"][0] == SWAMP]
        if [tuple(r["start"]) for r in rows] != starts:
            raise ValueError("Unpaired ablations")
        games[key] = rows
    common = [
        i for i in range(len(starts)) if all(games[k][i]["gf"] == 400000 for k in keys)
    ]
    print("Suempfe common 400k", len(common))
    for k in keys:
        data = [stats(folder / k, starts[i]) for i in common]
        print(
            k,
            [sum(r["outcome"] == v for r in games[k]) for v in (1, -1, 0)],
            {
                metric: round(mean(r[metric] for r in data), 2)
                for metric in (
                    "losses",
                    "remaining",
                    "high",
                    "attack",
                    "catapults_completed",
                    "land",
                )
            }
            if data
            else {},
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--ablate", action="store_true")
    args = parser.parse_args()
    if args.ablate:
        ablations(args.folder)
    else:
        report(args.folder)
