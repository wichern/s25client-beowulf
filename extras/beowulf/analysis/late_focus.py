# SPDX-License-Identifier: GPL-2.0-or-later
"""Summarize timeout causes for a campaign evaluation with --supply."""

import json
import sys
from collections import Counter
from pathlib import Path

from train_expansion_return import load


def diagnose(folder):
    all_stalls = Counter()
    leads = Counter()
    for r in json.loads((folder / "summary.json").read_text()):
        if r["outcome"]:
            continue
        start = r["start"]
        game = load(folder, start)
        seat = start[2]
        p = game["players"][seat]
        other = game["players"][1 - seat]["stats"]
        stats = p["garrison"]
        trace = game["military_series"]["players"][seat][-100:]
        dry = sum(x[2] == 0 for x in trace) >= 90
        recruited = any(
            e["player"] == seat and e["gf"] > game["gf"] - 100000
            for e in game["recruitment_events"]
        )
        counts = Counter(
            games=1,
            dry=dry,
            no_recruits=not recruited,
            static_land=len({x[0] for x in game["series"]["players"][seat][-100:]})
            == 1,
        )
        for key in ("stalled", "stalled_with_reserves", "stalled_with_inland_surplus"):
            counts[key] = stats[key]
        all_stalls.update(counts)
        if all(p["stats"][k] > other[k] for k in ("country", "merchandise")):
            leads.update(counts)
    return all_stalls, leads


if __name__ == "__main__":
    for group in diagnose(Path(sys.argv[1])):
        print(dict(group))
