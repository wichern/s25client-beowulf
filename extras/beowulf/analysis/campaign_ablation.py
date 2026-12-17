# SPDX-License-Identifier: GPL-2.0-or-later
"""Separate the effects of V17 build priorities and attack margins on the same starts."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from analysis.evaluate_campaign import ROOT, V16, games, run
from analysis.trace_v16 import compare

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    base = args.folder.resolve()
    base.mkdir(parents=True)
    old = V16.read_text().split()[1:] + ["80"]
    new = (ROOT / "campaign_v17.txt").read_text().split()[1:]
    models = {
        "v16": old + ["0"] * 4,
        "economy": new[:16] + ["0"] * 4,
        "combat": old + new[16:],
        "v17": new,
    }
    with ThreadPoolExecutor(12) as pool:
        for name, weights in models.items():
            dest = base / name
            dest.mkdir()
            model = dest / "model.txt"
            model.write_text("BWR2 " + " ".join(weights) + "\n")
            jobs = [
                pool.submit(run, dest, model, start)
                for start in games(170400, 2, 100000)
            ]
            results = [job.result()["outcome"] for job in jobs]
            print(name, *(results.count(v) for v in (1, -1, 0)), flush=True)
    compare(base, 170400, 2, tuple(models))
