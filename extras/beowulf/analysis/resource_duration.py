# SPDX-License-Identifier: GPL-2.0-or-later
"""Measure last sustained depletion and recruitment on completed game traces."""

import json
import sys
from pathlib import Path
from statistics import median


def depleted(samples, kind):
    # First observation after the last positive mine coverage. Exclude missing mines throughout.
    last = max((i for i, (_, r) in enumerate(samples) if r["mine_" + kind]), default=-1)
    if last < 0 or last + 1 == len(samples):
        return None
    return samples[last + 1][0]


def diagnose(folder):
    rows = []
    for p in folder.glob("*-*json"):
        i = int(p.stem[-1])
        g = json.loads(p.read_text())
        samples = [(s["gf"], s["players"][i]) for s in g["mining_stocks"]]
        last = max(
            (r["gf"] for r in g["recruitment_events"] if r["player"] == i), default=0
        )
        rows.append((samples, last))
    print("games", len(rows), "median last recruit", median(r for _, r in rows))
    for k in ("coal", "ore"):
        times = [t for samples, _ in rows if (t := depleted(samples, k)) is not None]
        print(k, len(times), median(times) if times else None)
    for t in (50000, 100000, 150000, 200000, 400000):
        data = [r for samples, _ in rows for gf, r in samples if gf == t]
        print(
            t,
            len(data),
            *[
                sum(r["mine_" + k] == 0 and r[k] == 0 for r in data)
                for k in ("coal", "ore")
            ],
            sum(
                any(not r["mine_" + k] and r["site_" + k] for k in ("coal", "ore"))
                for r in data
            ),
            sum(last <= t for samples, last in rows if samples[-1][0] >= t),
        )


def supply_metrics(p):
    i = int(p.stem[-1])
    g = json.loads(p.read_text())
    recruits = [e for e in g["recruitment_events"] if e["player"] == i]

    def count(a, b):
        return sum(e["count"] for e in recruits if a < e["gf"] <= b)

    samples = {}
    for s in g["mining_stocks"]:
        gf = s["gf"]
        if gf not in (100000, 150000, 200000, 300000, 400000):
            continue
        r = s["players"][i]
        remaining = [
            s["neutral_" + k] + sum(a[k + "_ground"] for a in s["players"])
            for k in ("coal", "ore")
        ]
        samples[gf] = [
            count(6000, 100000),
            count(100000, gf),
            count(gf - 50000, gf) > 0,
            r["stored_coal"] == 0,
            r["iron"] == 0,
            not r["mine_coal"],
            not r["mine_ore"],
            min(remaining) > 0,
        ]
    return samples


def paired_supply(*folders):
    from statistics import mean

    runs = [
        {p.name: supply_metrics(p) for p in folder.glob("*-*json")}
        for folder in folders
    ]
    if not all(r.keys() == runs[0].keys() for r in runs):
        raise ValueError("Mismatched starts")
    print(
        "gf n early late active dry_coal no_iron no_coal_mine no_ore_mine both_on_map"
    )
    for gf in (100000, 150000, 200000, 300000, 400000):
        keys = [k for k in runs[0] if all(gf in r[k] for r in runs)]
        if keys:
            for r in runs:
                print(
                    gf,
                    len(keys),
                    *[
                        round(mean(col), 2) if idx < 2 else sum(col)
                        for idx, col in enumerate(
                            zip(*(r[k][gf] for k in keys), strict=True)
                        )
                    ],
                )


def replay_timeouts(folder):
    from concurrent.futures import ThreadPoolExecutor

    from analysis.evaluate_campaign import ROOT, run
    from train_campaign_finish import V21_TIMEOUTS

    folder.mkdir(parents=True)
    with ThreadPoolExecutor(16) as pool:
        jobs = [
            pool.submit(run, folder, ROOT / "campaign_v21.txt", (m, s, i, 400000), True)
            for m, s, i, _ in V21_TIMEOUTS
        ]
        for job in jobs:
            if job.result()["outcome"] != 0:
                raise ValueError("Expected a V21 timeout")


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--replay":
        replay_timeouts(Path(sys.argv[2]).resolve())
        del sys.argv[1]
    if len(sys.argv) == 2:
        diagnose(Path(sys.argv[1]))
    paired_supply(*(Path(folder) for folder in sys.argv[1:]))
