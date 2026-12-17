# SPDX-License-Identifier: GPL-2.0-or-later
"""Audit finite deposits and garrisons at 400k GF on the V12 test starts."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import median
from tempfile import TemporaryDirectory

from analysis.compare_construction import play
from train_expansion import ROOT, TEST
from train_front_economy import BUILD


def replay(folder, start):
    name, seed, seat, limit = start
    file = f"{name}-{seed}-{seat}.json"
    old = json.loads((folder / "v12" / file).read_text())
    if old["gf"] != limit or old["finished"]:
        return None
    with TemporaryDirectory(dir=folder) as temp:
        out = Path(temp)
        play(out, BUILD, True, start, policy=ROOT / "front_v12.txt", trace_supply=True)
        data = json.loads((out / file).read_text())
    if any(data[k] != old[k] for k in ("gf", "series", "winner")):
        raise ValueError(f"Trace mismatch for {file}")
    snapshots = [data["initial_mining_stocks"], *data["mining_stocks"]]
    if not snapshots[0] or snapshots[-1]["gf"] != limit:
        raise ValueError("Rebuild beowulf-battle with deposit diagnostics")
    return name, seat, snapshots


def describe(s, seat):
    own = s["players"][seat]

    def total(k):
        return s["neutral_" + k] + sum(p[k + "_ground"] for p in s["players"])

    def reach(p, k):
        return p["mine_" + k] + p["site_" + k]

    coal, ore = total("coal"), total("ore")
    return {
        "coal": coal,
        "ore": ore,
        "both_exhausted": not (coal or ore),
        "one_or_more_exhausted": not (coal and ore),
        "no_pair": not (reach(own, "coal") and reach(own, "ore")),
        "no_deposits_in_reach": not (reach(own, "coal") or reach(own, "ore")),
        "none_for_either": not any(
            reach(p, k) for p in s["players"] for k in ("ore", "coal")
        ),
        "garrison": own["garrison"],
        "far": own["far"],
        "far_high": own["far_high"],
        "has_far_high": bool(own["far_high"]),
        "has_stored_stones": bool(own["stored_stones"]),
        "stones_in_catapults": own["catapult_stones"],
        "both_at_stores_or_smelters": bool(
            (own["stored_ore"] + own["smelter_ore"])
            and (own["stored_coal"] + own["smelter_coal"])
        ),
        "coal_fully_committed_with_ore_left": bool(
            own["coal"]
            and own["ore"]
            and own["coal"] == own["mint_coal"] + own["armory_coal"]
        ),
        "far_surplus": own["far"] > own["far_buildings"],
        "both_in_inventory": bool(own["coal"] and own["ore"]),
        "both_stored": bool(own["stored_coal"] and own["stored_ore"]),
        "stored_stones": own["stored_stones"],
        "ready_smelter": bool(own["ready_smelters"]),
    }


def report(games):
    for name in sorted({g[0] for g in games}):
        rows = [(seat, states) for m, seat, states in games if m == name]
        print(name, len(rows), "medians for quantities, counts for conditions")
        for t in (0, 100000, 150000, 200000, 300000, 400000):
            stats = [
                describe(next(s for s in states if s["gf"] == t), seat)
                for seat, states in rows
            ]
            print(
                t,
                {
                    k: (sum if isinstance(v, bool) else median)(s[k] for s in stats)
                    for k, v in stats[0].items()
                },
            )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--jobs", type=int, default=12)
    args = parser.parse_args()
    with ThreadPoolExecutor(args.jobs) as pool:
        report(
            [g for g in pool.map(lambda s: replay(args.folder.resolve(), s), TEST) if g]
        )
