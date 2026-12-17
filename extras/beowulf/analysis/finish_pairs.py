# SPDX-License-Identifier: GPL-2.0-or-later
"""Matched production and land leads in Domination games."""

import argparse
import json
from collections import Counter
from pathlib import Path

GOODS = ("produced_iron", "produced_beer", "produced_weapons", "produced_coins")


def snapshot(game, seat, gf):
    series = game.get("series", {})
    if gf not in series.get("gf", []):
        return None
    i = series["gf"].index(gf)
    return dict(zip(series["metric_names"], series["players"][seat][i], strict=True))


def ahead(game, seat, gf):
    own, other = [snapshot(game, i, gf) for i in [seat, 1 - seat]]
    return bool(
        own
        and own["country"] > other["country"]
        and sum(own[k] - other[k] for k in GOODS) > 0
    )


def diagnose(folder):
    counts = Counter()
    for path in sorted(folder.glob("*.json")):
        game = json.loads(path.read_text())
        seat = int(path.stem.split("-")[-1])
        if game["finished"]:
            continue
        counts["timeouts"] += 1
        end = game["gf"]
        if not ahead(game, seat, end):
            continue
        counts["dual lead"] += 1
        counts["both final samples"] += ahead(game, seat, end - 25000)
        own = snapshot(game, seat, end)
        other = snapshot(game, 1 - seat, end)
        counts["75% land"] += own["country"] >= 3 * other["country"]
        counts["no reserves"] += game["military_series"]["players"][seat][-1][2] == 0
        counts["no coal mine"] += game["players"][seat]["buildings"][11] == 0
        if end >= 75000:
            prev = snapshot(game, seat, end - 50000)
            enemy = snapshot(game, 1 - seat, end - 50000)
            counts["no new iron"] += own["produced_iron"] == prev["produced_iron"]
            counts["same land"] += (
                own["country"] == prev["country"]
                and other["country"] == enemy["country"]
            )
    return dict(counts)


def compare(output):
    paths = [output / k for k in ("v8", "v9")]
    files = [{p.name for p in path.glob("*.json")} for path in paths]
    if not files[0] or files[0] != files[1]:
        raise ValueError("Mismatched paired starts")
    results = Counter()
    leads = Counter()
    conversions = Counter()
    stats = Counter()
    for name in sorted(files[0]):
        games = [json.loads((p / name).read_text()) for p in paths]
        seat = int(Path(name).stem.split("-")[-1])
        if games[0]["max_gf"] != games[1]["max_gf"]:
            raise ValueError("Mismatched horizon")
        outcomes = tuple(
            0 if g["winner"] is None else 1 if g["winner"] == seat else -1
            for g in games
        )
        results[outcomes] += 1
        # A retrospective subset defined by V8, distinct from the 50k cohort.
        if outcomes[0] == 0 and ahead(games[0], seat, games[0]["gf"]):
            conversions[outcomes[1]] += 1
        if all(ahead(g, seat, 50000) for g in games):
            leads[outcomes] += 1
        stats.update(games[1]["players"][seat]["front_policy"])
    for path in paths:
        print(path.name, diagnose(path))
    print("All pairs", results)
    print("Both ahead at 50k", leads)
    print("V9 results on V8 timeouts with both leads", conversions)
    print(
        "V9 windows",
        {
            k: stats[k]
            for k in ("stalled", "dry", "no_contact", "no_choice", "eligible")
        },
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--single", action="store_true")
    args = parser.parse_args()
    if args.single:
        print(diagnose(args.folder))
    else:
        compare(args.folder)
