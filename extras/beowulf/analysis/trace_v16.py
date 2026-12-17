# SPDX-License-Identifier: GPL-2.0-or-later
"""Reproduce the first 100k frames of the V16 comparison with military events."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from analysis.compare_construction import ROOT, play
from train_recruitment import V15, starts
from train_timber_economy import BUILD


def trace(dest, version, start):
    folder = dest / version
    folder.mkdir(exist_ok=True, parents=True)
    play(
        folder,
        BUILD,
        False,
        start,
        timber=True,
        timber_model=V15,
        recruitment=True,
        garrison=True,
        recruitment_model=ROOT / "recruitment_v16.txt" if version == "v16" else None,
        trace_defense=100000,
    )


def snapshot(game, seat, gf):
    if game["gf"] < gf:
        return None
    samples = game["recruitment_stocks"]
    start = samples[0]["players"][seat]["soldiers"]
    total = next(s["players"][seat]["soldiers"] for s in samples if s["gf"] == gf)
    recruits = sum(
        e["count"]
        for e in game["recruitment_events"]
        if e["player"] == seat and e["gf"] <= gf
    )
    state = next(
        s["players"][seat] for s in game["military_defense_samples"] if s["gf"] == gf
    )
    army = state["military"]
    events = [e for e in game["military_defense_events"] if e["gf"] <= gf]
    sent = [
        e
        for e in events
        if e["event"] in ("attack_start", "attack_join") and e["attacker"] == seat
    ]
    return {
        "recruits": recruits,
        "loss": start + recruits - total,
        "total": total,
        "reserves": state["reserves"],
        "buildings": len(army),
        "inland": sum(b["garrison"] for b in army if b["front"] == 0),
        "stationed": sum(b["garrison"] for b in army),
        "sent": len(sent),
        "delivery": sum(
            e["event"] == "coin_delivery" and e["player"] == seat for e in events
        ),
        "front_delivery": sum(
            e["event"] == "coin_delivery" and e["player"] == seat and e["front"] == 3
            for e in events
        ),
        "promotions": sum(
            e["event"] == "coin_promotion" and e["player"] == seat for e in events
        ),
        "generals": sum(
            e["event"] == "coin_promotion" and e["player"] == seat and e["rank"] == 4
            for e in events
        ),
        "high_far": sum(sum(b["ranks"][3:]) for b in army if b["front"] == 0),
        "high_near": sum(sum(b["ranks"][3:]) for b in army if b["front"] == 3),
        "private": sum(e["rank"] == 0 for e in sent),
        "high": sum(e["rank"] >= 3 for e in sent),
        "captured": sum(
            e["event"] == "capture" and e["attacker"] == seat for e in events
        ),
        "lost": sum(e["event"] == "capture" and e["player"] == seat for e in events),
    }


def compare(base, seed=160300, pairs=3, versions=("v15", "v16")):
    import json
    from statistics import mean

    for gf in (50000, 75000, 100000):
        paired = []
        for m, s, i, _ in starts(seed, pairs):
            rows = [
                snapshot(
                    json.loads((base / v / f"{m}-{s}-{i}.json").read_text()), i, gf
                )
                for v in versions
            ]
            if all(rows):
                paired.append(rows)
        if paired:
            print(gf, len(paired), *paired[0][0])
            for group in zip(*paired, strict=True):
                print(*[round(mean(row[k] for row in group), 2) for k in group[0]])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    base = args.folder.resolve()
    base.mkdir(parents=True)
    with ThreadPoolExecutor(16) as pool:
        jobs = [
            pool.submit(trace, base, v, (m, s, i, 100000))
            for m, s, i, _ in starts(160300, 3)
            for v in ("v15", "v16")
        ]
        for job in jobs:
            job.result()

    compare(base)
