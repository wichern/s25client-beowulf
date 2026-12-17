# SPDX-License-Identifier: GPL-2.0-or-later
"""Distinguish deposits, possible mine sites, and finished mines at selected sites."""

import argparse
import json
from pathlib import Path


def report(folder):
    rows = []
    for path in folder.glob("*-*json"):
        game = json.loads(path.read_text())
        i = int(path.stem[-1])
        rows.append((game["players"][i], game["mining_stocks"][-1], i))
    if not rows:
        raise ValueError("No game traces")
    if "deposit_orders" in rows[0][0]:
        for key in ["deposit_orders", "claimed_sites", "targeted_mines"]:
            values = [player[key] for player, _, _ in rows]
            print(key, sum(values), "in", sum(v > 0 for v in values), "games")
    for kind in ("coal", "ore"):
        gaps = [(s, i) for _, s, i in rows if s["players"][i]["mine_" + kind] == 0]
        print(
            kind,
            "no coverage",
            len(gaps),
            "possible site, own ground, neutral ground, opponent ground",
            sum(s["players"][i]["site_" + kind] > 0 for s, i in gaps),
            sum(s["players"][i][kind + "_ground"] > 0 for s, i in gaps),
            sum(s["neutral_" + kind] > 0 for s, i in gaps),
            sum(s["players"][1 - i][kind + "_ground"] > 0 for s, i in gaps),
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    report(parser.parse_args().folder)
