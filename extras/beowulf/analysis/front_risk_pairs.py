# SPDX-License-Identifier: GPL-2.0-or-later
"""Compare equal observation windows and the first changed departure in each BWFR1/BWFR2 pair."""

import argparse
import json
import sys
from collections import Counter
from itertools import zip_longest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from train_front_risk import WINDOW, observations


def paired(before, after, seat):
    end = min(before["gf"], after["gf"])
    events = [g["military_defense_events"] for g in (before, after)]
    counts = []
    for group in events:
        rows = list(observations({"military_defense_events": group, "gf": end}, seat))
        lost = {
            (e["id"], e["gf"])
            for e in group
            if e["gf"] <= end and e["event"] == "capture" and e["player"] == seat
        }
        gained = sum(
            e["event"] == "capture" and e["player"] != seat and e["gf"] <= end
            for e in group
        )
        counts.append(
            {
                "departures": len(rows),
                "linked": len({t for _, t, _ in rows if t is not None}),
                "exposed": sum(x[8] for x, _, _ in rows),
                "lost": len(lost),
                "gained": gained,
            }
        )
    result = {"end": end, "counts": counts}
    # Require an unchanged event history up to the first divergence. Exclude unrelated differences.
    a = next((left for left, right in zip_longest(*events) if left != right), None)
    if (
        not a
        or a.get("attacker") != seat
        or "source_id" not in a
        or a["gf"] + WINDOW > end
    ):
        return result
    gf = a["gf"]

    # A cancelled command may include multiple sources. Compare every source that sent fewer soldiers.
    def dispatch(group):
        return Counter(
            e["source_id"]
            for e in group
            if e["gf"] == gf
            and e.get("attacker") == seat
            and "source_id" in e
            and e["id"] == a["id"]
        )

    held = dispatch(events[0]) - dispatch(events[1])
    if not held:
        return result

    def outcomes(group):
        captures = {
            e["id"]
            for e in group
            if e["event"] == "capture" and gf < e["gf"] <= gf + WINDOW
        }
        return {"lost": sorted(held.keys() & captures), "gained": a["id"] in captures}

    result["first"] = {
        "gf": gf,
        "held": dict(held),
        "target": a["id"],
        "results": [outcomes(g) for g in events],
    }
    return result


def compare_pairs(root, phase):
    pairs = {}
    files = sorted((root / f"{phase}-0").glob("*.json"))
    if not files or {p.name for p in files} != {
        p.name for p in (root / f"{phase}-1").glob("*.json")
    }:
        raise ValueError(f"{phase}: missing or unmatched games")
    for path in files:
        before = json.loads(path.read_text())
        after = json.loads((root / f"{phase}-1" / path.name).read_text())
        pairs[path.stem] = paired(before, after, int(path.stem[-1]))
    (root / f"{phase}-pairs.json").write_text(json.dumps(pairs, indent=2))
    changes = [r["first"] for r in pairs.values() if "first" in r]
    print(phase, len(pairs), "pairs,", len(changes), "first changes")
    for i in (0, 1):
        print(
            i,
            sum((Counter(r["counts"][i]) for r in pairs.values()), Counter()),
            "first losses",
            sum(len(r["results"][i]["lost"]) for r in changes),
            "first gains",
            sum(r["results"][i]["gained"] for r in changes),
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("phases", nargs="*", default=["test", "long"])
    args = parser.parse_args()
    for phase in args.phases:
        compare_pairs(args.root, phase)
