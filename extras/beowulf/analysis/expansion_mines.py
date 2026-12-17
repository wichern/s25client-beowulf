# SPDX-License-Identifier: GPL-2.0-or-later
"""Check planned mine output in deterministic replays of the V12 Suempfe starts."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import median

from analysis.compare_construction import play
from train_expansion import SWAMP, TEST
from train_front_economy import BUILD


def mine_results(game, seat):
    orders = [e for e in game["mining_order_events"] if e["player"] == seat]
    outputs = [
        e
        for e in game["supply_producer_events"]
        if e["player"] == seat and e["event"] == "output"
    ]

    def key(e):
        return e["type"], e["x"], e["y"]

    result = []
    for event in orders:
        if event["event"] != "expansion_ready":
            continue
        start = event["gf"]
        # Exclude later rebuilds on the same tile.
        stop = next(
            (
                e["gf"]
                for e in orders
                if e["event"] == "queued" and e["gf"] > start and key(e) == key(event)
            ),
            game["gf"] + 1,
        )
        production = [
            e["gf"] for e in outputs if key(e) == key(event) and start <= e["gf"] < stop
        ]
        delay = production[0] - start if production else None
        # Another mine of the same kind actually produced on both sides of completion.
        peers = {
            key(e)
            for e in outputs
            if e["type"] == event["type"]
            and key(e) != key(event)
            and start - 10000 <= e["gf"] < start
        }
        overlap = any(
            key(e) in peers and start <= e["gf"] < start + 10000 for e in outputs
        )
        result.append((event["type"], len(production), delay, overlap))
    return result


def trace(folder, start):
    name, seed, seat, _ = start
    path = f"{name}-{seed}-{seat}.json"
    out = folder / "traces"
    play(out, BUILD, True, start, policy=folder / "front_v12.txt", trace_supply=True)
    data = json.loads((out / path).read_text())
    old = json.loads((folder / "v12" / path).read_text())
    if any(old.get(k) != data.get(k) for k in ("series", "gf", "winner")):
        raise ValueError(f"Trace mismatch for {path}")
    results = mine_results(data, seat)
    if len(results) != old["players"][seat]["front_policy"]["ready_mines"]:
        raise ValueError(f"Completion mismatch for {path}")
    return results


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--jobs", type=int, default=12)
    args = parser.parse_args()
    base = args.folder.resolve()
    (base / "traces").mkdir(exist_ok=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        batches = list(
            pool.map(lambda s: trace(base, s), [s for s in TEST if s[0] == SWAMP])
        )
    print("verified", len(batches))
    for kind in (11, 12):
        rows = [r for b in batches for r in b if r[0] == kind]
        delays = [r[2] for r in rows if r[2] is not None]
        print(
            kind,
            "ready",
            len(rows),
            "productive",
            len(delays),
            "output",
            sum(r[1] for r in rows),
            "median delay",
            median(delays) if delays else None,
            "productive with active peer",
            sum(r[3] and r[1] > 0 for r in rows),
        )
