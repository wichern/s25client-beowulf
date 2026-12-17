# SPDX-License-Identifier: GPL-2.0-or-later
"""Compare bundled construction and learned supply priorities on held-out AIJH games."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import mean

from train_timber_economy import ROOT, V14, measure, starts

METRICS = (
    "boards",
    "iron",
    "weapons",
    "recruits",
    "starving",
    "land",
    "coins",
    "beer",
    "dry_samples",
)


def report(rows, games, candidate="v15", reference="base"):
    common = [
        i
        for i in range(len(rows["base"]))
        if all("boards" in data[i] for data in rows.values())
    ]
    print("common", len(common), "W L T", *METRICS)
    if len(games) == 1:
        print("End GF", {name: data[0]["gf"] for name, data in rows.items()})
    for name, data in rows.items():
        outcomes = [r["outcome"] for r in data]
        print(
            name,
            *(outcomes.count(v) for v in (1, -1, 0)),
            *(
                [round(mean(data[i][k] for i in common), 2) for k in METRICS]
                if common
                else []
            ),
            flush=True,
        )

    for name in sorted({s[0] for s in games}):
        indices = [i for i in common if games[i][0] == name]
        if not indices:
            continue
        print(
            name,
            len(indices),
            f"{candidate} minus {reference}",
            *[
                round(
                    mean(
                        rows[candidate][i][k] - rows[reference][i][k] for i in indices
                    ),
                    2,
                )
                for k in METRICS
            ],
            flush=True,
        )


def recruitment_intervals(folder, games, rows):
    """Compare new recruits in equal windows, only for games still running in every arm."""
    counts = {}
    for mode in rows:
        counts[mode] = []
        for m, seed, seat, _ in games:
            game = json.loads((folder / mode / f"{m}-{seed}-{seat}.json").read_text())
            events = [e for e in game["recruitment_events"] if e["player"] == seat]
            counts[mode].append(
                [
                    sum(e["count"] for e in events if e["gf"] <= gf)
                    for gf in (5999, 50000, 100000, 150000, 200000)
                ]
            )
    for j, end in enumerate((50000, 100000, 150000, 200000), 1):
        active = [
            i
            for i in range(len(games))
            if all(run[i]["gf"] >= end for run in rows.values())
        ]
        if active:
            print(
                "new recruits through",
                end,
                len(active),
                {
                    mode: round(
                        mean(values[i][j] - values[i][j - 1] for i in active), 2
                    )
                    for mode, values in counts.items()
                },
            )


def evaluate(pool, folder, models, games, recruitment=None):
    jobs = {
        name: [
            pool.submit(
                measure, folder / name, s, w, recruitment if name == "v16" else None
            )
            for s in games
        ]
        for name, w in models.items()
    }
    rows = {name: [f.result() for f in work] for name, work in jobs.items()}
    (folder / "summary.json").write_text(
        json.dumps({"games": games, "results": rows}, indent=2)
    )
    print(folder.name)
    if recruitment:
        report(rows, games, "v16", "v15")
        recruitment_intervals(folder, games, rows)
    else:
        report(rows, games)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--jobs", type=int, default=16)
    parser.add_argument("--v16", action="store_true")
    args = parser.parse_args()
    base = args.folder.resolve()
    base.mkdir(parents=True)
    models = {"base": None, "v14": V14, "v15": ROOT / "timber_v15.txt"}
    recruitment = None
    seed = 151200
    if args.v16:
        models = {"base": None, "v15": models["v15"], "v16": models["v15"]}
        seed = 160200
        recruitment = ROOT / "recruitment_v16.txt"
    with ThreadPoolExecutor(args.jobs) as pool:
        evaluate(pool, base / "opening", models, starts(seed, 10), recruitment)
        evaluate(
            pool,
            base / "example",
            models,
            [("Suempfe.swd", 120201, 0, 400000)],
            recruitment,
        )
        evaluate(
            pool,
            base / "full",
            models,
            [(m, s, i, 400000) for m, s, i, _ in starts(seed + 100, 3)],
            recruitment,
        )
