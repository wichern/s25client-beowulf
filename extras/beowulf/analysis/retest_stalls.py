# SPDX-License-Identifier: GPL-2.0-or-later
"""Diagnostic replay of the V21 training starts, separate from held-out games."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from analysis.evaluate_campaign import ROOT, run
from train_campaign_finish import V21_TIMEOUTS


def diagnose(folder):
    data = []
    for m, s, i, _ in V21_TIMEOUTS:
        g = json.loads((folder / f"{m}-{s}-{i}.json").read_text())
        stats = g["players"][i]["garrison"]
        land = [r[0] for r in g["series"]["players"][i][-100:]]
        dry = sum(r[2] == 0 for r in g["military_series"]["players"][i][-100:])
        data.append(
            [
                stats["contact"],
                stats["stalled"],
                stats["stalled_with_reserves"],
                max(land) == min(land),
                dry >= 90,
            ]
        )
    print(
        "contact stalled stalled_with_reserves static_land dry90",
        *[sum(col) for col in zip(*data, strict=True)],
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--diagnose", action="store_true")
    args = parser.parse_args()
    base = args.folder.resolve()
    if args.diagnose:
        diagnose(base)
    else:
        base.mkdir(parents=True)
        with ThreadPoolExecutor(9) as pool:
            jobs = [
                pool.submit(run, base, ROOT / "campaign_v22.txt", (m, s, i, 400000))
                for m, s, i, _ in V21_TIMEOUTS
            ]
            results = [f.result()["outcome"] for f in jobs]
        print("training starts W L T", *[results.count(v) for v in (1, -1, 0)])
