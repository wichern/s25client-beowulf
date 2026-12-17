# SPDX-License-Identifier: GPL-2.0-or-later
"""Summarize paired expansion games at the same horizon for each start."""

import json
import sys
from pathlib import Path

from train_expansion_return import delta, load


def report(folder, version="v28"):
    totals = [0] * 7
    changed = 0
    for row in json.loads((folder / "v25/summary.json").read_text()):
        start = row["start"]
        seat = start[2]
        a, b = [load(folder / v, start) for v in ("v25", version)]
        orders = b["players"][seat]["expansion_decisions"]
        skipped = sum(not d[3] for d in orders)
        diff = delta(b, a, seat)
        if skipped:
            changed += 1
        elif a["winner"] != b["winner"] or any(diff):
            raise ValueError(f"Unexplained difference at {start}")
        values = [
            a["players"][seat]["deposit_orders"],
            b["players"][seat]["deposit_orders"],
            skipped,
            *diff,
        ]
        totals = [x + y for x, y in zip(totals, values, strict=True)]
    print("affected games, orders expansion, waits, delta coal/ore/iron/recruits")
    print(changed, *totals)


if __name__ == "__main__":
    report(Path(sys.argv[1]), *sys.argv[2:])
