# SPDX-License-Identifier: GPL-2.0-or-later
"""Trace V24 mine targets and production by nearby mines of the same type."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from analysis.evaluate_campaign import ROOT, run


def targets(game, i):
    events = [e for e in game["mining_order_events"] if e["player"] == i and "x" in e]
    rows = []
    for c in events:
        if c["event"] != "claimed":
            continue

        def same(e, c=c):
            return (
                e["gf"] >= c["gf"]
                and e["type"] == c["type"]
                and e["x"] == c["x"]
                and e["y"] == c["y"]
            )

        row = {e["event"] for e in events if same(e)}
        for e in game["supply_producer_events"]:
            if e["player"] != i or e["type"] != c["type"] or e["gf"] < c["gf"]:
                continue
            if same(e):
                row.add(e["event"])
            if e["event"] == "output" and abs(c["y"] - e["y"]) <= 2:
                dy = e["y"] - c["y"]
                dx = e["x"] - e["y"] // 2 - c["x"] + c["y"] // 2
                if max(abs(dx), abs(dy), abs(dx + dy)) <= 2:
                    row.add("near_output")
        rows.append(row)
    return rows


def report(folder):
    rows = []
    for path in folder.glob("*-*json"):
        g = json.loads(path.read_text())
        rows += targets(g, int(path.stem[-1]))
    print(
        len(rows),
        {
            k: sum(k in r for r in rows)
            for k in (
                "usable",
                "route_possible",
                "low_yield",
                "site_added",
                "constructed",
                "output",
                "near_output",
                "mine_connected",
                "mine_staffed",
            )
        },
    )
    from collections import Counter

    print(
        Counter(
            tuple(
                sorted(
                    r
                    & {
                        "usable",
                        "route_possible",
                        "low_yield",
                        "site_added",
                        "near_output",
                    }
                )
            )
            for r in rows
        )
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--replay", action="store_true")
    parser.add_argument("--reference", type=Path, default=ROOT / ".tmp/t24/eval/v24")
    args = parser.parse_args()
    base = args.folder.resolve()
    if args.replay:
        base.mkdir(parents=True)
        old = args.reference
        with ThreadPoolExecutor(12) as pool:
            jobs = []
            for row in json.loads((old / "summary.json").read_text()):
                m, s, i, _ = row["start"]
                if json.loads((old / f"{m}-{s}-{i}.json").read_text())["players"][i][
                    "claimed_sites"
                ]:
                    jobs.append(
                        pool.submit(
                            run, base, ROOT / "campaign_v24.txt", row["start"], True
                        )
                    )
            for job in jobs:
                job.result()
    report(base)
