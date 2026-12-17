# SPDX-License-Identifier: GPL-2.0-or-later
"""Paired losses by map, deployments, and exposure to incoming attacks."""

import argparse
import json
from pathlib import Path
from statistics import mean

from analysis.trace_v16 import snapshot


def metrics(path, seat):
    game = json.loads(path.read_text())
    row = snapshot(game, seat, 100000)
    if row is None:
        return None
    enemy = snapshot(game, 1 - seat, 100000)
    row["incoming"] = enemy["sent"]
    row["enemy_loss"] = enemy["loss"]
    return row


def compare_losses(folder, old, new):
    rows = []
    for path in sorted((folder / old).glob("*.json")):
        if path.name == "summary.json":
            continue
        seat = int(path.stem[-1])
        a = metrics(path, seat)
        if a is None:
            continue
        b = metrics(folder / new / path.name, seat)
        if b is not None:
            rows.append((path.name.split(".")[0], {k: b[k] - a[k] for k in a}))
    keys = ["loss", "enemy_loss", "sent", "high", "incoming", "captured", "lost"]
    print("delta", *keys)
    for name in sorted({m for m, _ in rows}) + ["all"]:
        data = [r for m, r in rows if name in (m, "all")]
        if data:
            print(name, len(data), *[round(mean(r[k] for r in data), 2) for k in keys])
    print(
        "higher/equal/lower losses",
        *[
            sum((r["loss"] > 0) - (r["loss"] < 0) == v for _, r in rows)
            for v in (1, 0, -1)
        ],
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("old")
    parser.add_argument("new")
    args = parser.parse_args()
    compare_losses(args.folder, args.old, args.new)
