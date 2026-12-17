# SPDX-License-Identifier: GPL-2.0-or-later
"""Summarize completed buildings lost to captures or direct razing in equal-length windows."""

import argparse
import json
from collections import Counter
from pathlib import Path


def losses(game, seat, end):
    counts = Counter()
    for event in game["building_removal_events"]:
        if event["gf"] > end or not event["completed"]:
            continue
        if event["event"] not in ("territory_capture", "attacker_razed"):
            continue
        side = "lost" if event["player"] == seat else "destroyed"
        counts[side + "_all"] += 1
        if not event["importance"]:
            continue
        counts[side] += 1
        counts[side + "_points"] += event["importance"]
    return counts


def summarize(output, phase):
    dirs = [output / f"{phase}-{i}" for i in range(3)]
    names = {path.name for path in dirs[0].glob("*.json")}
    if not names or any(
        {path.name for path in arm.glob("*.json")} != names for arm in dirs
    ):
        raise ValueError(f"Incomplete {phase} comparison")
    totals = [Counter() for _ in dirs]
    games = {}
    for name in sorted(names):
        rows = [json.loads((arm / name).read_text()) for arm in dirs]
        seat = int(Path(name).stem[-1])
        stop = min(row["gf"] for row in rows)
        counts = [losses(row, seat, stop) for row in rows]
        for total, item in zip(totals, counts):
            total.update(item)
        games[name] = {"end": stop, "counts": counts}
    print(phase, len(names), *totals, sep="\n")
    (output / f"{phase}-matched.json").write_text(
        json.dumps({"totals": totals, "games": games}, indent=2)
    )
    return totals


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    for phase in ("test", "long"):
        summarize(args.output, phase)
