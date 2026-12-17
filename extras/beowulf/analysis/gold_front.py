# SPDX-License-Identifier: GPL-2.0-or-later
"""Group Beowulf's completed land attacks by public gold statistics and local ranks."""

import argparse
import json
from bisect import bisect_left
from collections import Counter, defaultdict
from pathlib import Path


def waves(game):
    """For legacy traces, approximate gold and use ranks dispatched in the first frame."""
    active = {}
    for event in game["military_defense_events"]:
        kind = event["event"]
        key = event["player"], event["id"]
        if (
            kind == "attack_start"
            and game["players"][event["attacker"]]["ai"] == "beowulf"
        ):
            if key in active:
                raise ValueError(f"Overlapping attacks on {key}")
            active[key] = (event, [event["rank"]])
        elif key in active:
            start, sent = active[key]
            if kind == "attack_join" and event["gf"] == start["gf"]:
                sent.append(event["rank"])
            elif kind in ("capture", "attack_end"):
                del active[key]
                if "available_land_ranks" in start:
                    if start["target_gold"] is None:
                        continue
                    gold = start["target_gold"] - start["attacker_gold"]
                    high = sum(start["available_land_ranks"][3:])
                    mode = "available"
                else:
                    series = game["series"]
                    slot = bisect_left(series["gf"], start["gf"]) - 1
                    if slot < 0:
                        continue
                    metric = series["metric_names"].index("produced_coins")
                    coins = [player[slot][metric] for player in series["players"]]
                    gold = coins[start["player"]] - coins[start["attacker"]]
                    high = sum(rank >= 3 for rank in sent)
                    mode = "legacy-dispatched"
                yield mode, gold > 0, high > 0, kind == "capture"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("traces", nargs="+", type=Path)
    args = parser.parse_args()
    groups = defaultdict(Counter)
    for path in args.traces:
        for mode, ahead, high, captured in waves(json.loads(path.read_text())):
            groups[mode, ahead, high][captured] += 1
    print("ranks opponent_ahead high_rank captures completed")
    for key, counts in sorted(groups.items()):
        print(*key, counts[True], sum(counts.values()))


if __name__ == "__main__":
    main()
