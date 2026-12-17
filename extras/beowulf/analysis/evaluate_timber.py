# SPDX-License-Identifier: GPL-2.0-or-later
"""Paired holdout and replay comparisons against AIJH."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import mean

from analysis.compare_construction import play
from train_timber import ROOT, simulate, starts

MODEL = ROOT / "timber_v14.txt"
MODES = {
    "v13": (None, False, False),
    "guard": (None, True, False),
    "fixed": (None, True, True),
    "learned": (MODEL, True, False),
}
REPLAY = ("Suempfe.swd", 120201, 0, 400000)


def bundled(folder, start, mode):
    folder.mkdir(parents=True, exist_ok=True)
    play(
        folder,
        ROOT.parents[1] / "libs/s25main/ai/beowulf/construction_model.bin",
        False,
        start,
        timber=True,
        garrison=mode != "orig",
        timber_model=MODEL if mode == "learned" else None,
    )


def report(folder, games, modes):
    results = {}
    for mode in modes:
        rows = {}
        for start in games:
            m, s, i, _ = start
            g = json.loads((folder / mode / f"{m}-{s}-{i}.json").read_text())
            ser = g["series"]
            p = g["players"][i]
            r = [x for x in g["timber"] if x["player"] == i]
            rows[start] = (
                g["winner"] == i,
                g["winner"] == 1 - i,
                g["gf"],
                p["dry_orders"],
                p["unstaffed_orders"],
                None
                if 50000 not in ser["gf"]
                else [
                    ser["players"][i][ser["gf"].index(50000)][j]
                    for j in (
                        ser["metric_names"].index(name)
                        for name in [
                            "produced_boards",
                            "produced_coins",
                            "produced_weapons",
                            "country",
                            "open_building_sites",
                        ]
                    )
                ]
                + [
                    sum(x["mills"][1] > 0 and not x["mill_input"] for x in r[:50]),
                    r[19]["foresters"][1],
                ],
            )
        results[mode] = rows
    common = [s for s in games if all(rows[s][-1] for rows in results.values())]
    print(
        folder,
        len(games),
        len(common),
        "wins losses gf dry unstaffed | boards coins weapons land sites starving foresters20k",
    )
    for mode, rows in results.items():
        print(
            mode,
            *[sum(r[j] for r in rows.values()) for j in range(5)],
            [round(mean(rows[s][-1][j] for s in common), 2) for j in range(7)]
            if common
            else [],
            flush=True,
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--jobs", type=int, default=16)
    args = parser.parse_args()
    base = args.folder.resolve()
    base.mkdir(parents=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        for label, games, modes in [
            ("early", starts(140200, 6), MODES),
            ("replay", [REPLAY], MODES),
            (
                "full",
                [(m, s, i, 400000) for m, s, i, _ in starts(140300, 2)],
                ["v13", "learned"],
            ),
        ]:
            futures = [
                pool.submit(simulate, base / label / mode, start, *MODES[mode])
                for start in games
                for mode in modes
            ]
            for f in futures:
                f.result()
            report(base / label, games, modes)

        games = starts(140400, 4)
        modes = ["orig", "guard", "learned"]
        futures = [
            pool.submit(bundled, base / "default" / mode, start, mode)
            for start in games
            for mode in modes
        ]
        for f in futures:
            f.result()
        report(base / "default", games, modes)
