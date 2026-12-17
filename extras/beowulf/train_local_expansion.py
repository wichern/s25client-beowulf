# SPDX-License-Identifier: GPL-2.0-or-later
"""Train BWR12 using pairs differing only at the selected expansion opportunity."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from train_expansion_decision import compare_pair, expansion_starts, train
from train_expansion_return import TRAIN, V25, games, load, run

ALLOW = [1] + [0] * 13


def model(weights, wait=0, skip=0):
    return " ".join(
        ["BWR12", *V25[1:], *map(str, weights), str(wait), str(skip)]
    ) + chr(10)


def candidates():
    seen = set()

    # Previously observed orders supply starting positions only. Re-simulate both arms.
    def old():
        for start, _, gf in expansion_starts():
            yield [*start[:3], min(400000, gf + 130000)]
        yield from TRAIN
        yield from games(280200, 10, 180000)
        yield from games(240200, 10, 180000)
        yield from games(290000, 180, 130000)
        yield from games(291000, 300, 130000)

    for start in old():
        key = tuple(start[:3])
        if key not in seen:
            seen.add(key)
            yield list(start)


def simulate(base, start, wait, skip=0):
    folder = base / f"w{wait}-s{skip}"
    path = folder / "model.txt"
    m, s, i, n = start
    out = folder / f"{m}-{s}-{i}.json"
    if not out.exists():
        run(folder, path, start, True)
    g = load(folder, start)
    decisions = g["players"][i]["expansion_decisions"]
    if g["max_gf"] != n or any(
        len(d) != 18 or bool(d[3]) != (k > wait and k != skip)
        for k, d in enumerate(decisions, 1)
    ):
        raise ValueError((start, wait, skip))
    return g


def explore(base, start):
    seat = start[2]
    m, s, i, n = start
    path = base / f"{m}-{s}-{i}.pairs"
    if path.exists():
        return json.loads(path.read_text())
    rows = []
    a = simulate(base, start, 0)
    for wait in range(10):
        decisions = a["players"][seat]["expansion_decisions"]
        if len(decisions) <= wait or decisions[wait][0] > n - 40000:
            break
        # The wait arm becomes the next baseline. Both arms accept every
        # subsequent order, so only one opportunity differs within a pair.
        b = simulate(base, start, wait + 1)
        rows.append(
            {
                "start": start,
                "wait": wait,
                "index": wait + 1,
                **compare_pair(a, b, seat, wait + 1),
            }
        )
        a = b
    path.write_text(json.dumps(rows))
    return rows


def collect(base, jobs):
    for wait in range(11):
        folder = base / f"w{wait}-s0"
        folder.mkdir(parents=True, exist_ok=True)
        (folder / "model.txt").write_text(model(ALLOW, wait))
    rows = []
    starts = list(candidates())
    # Keep the workers busy even when one start produces many decisions.
    # Consume in input order so the training set does not depend on timing.
    with ThreadPoolExecutor(jobs) as pool:
        futures = [pool.submit(explore, base, s) for s in starts]
        for i, job in enumerate(futures, 1):
            rows.extend(job.result())
            if i % 20 == 0 or len(rows) >= 500:
                print("starts", i, "pairs", len(rows), flush=True)
                (base / "pairs.json").write_text(json.dumps(rows, indent=2))
            if len(rows) >= 500:
                for pending in futures[i:]:
                    pending.cancel()
                break
    return rows


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", type=Path)
    parser.add_argument("--jobs", type=int, default=20)
    args = parser.parse_args()
    base = args.base.resolve()
    rows = collect(base, args.jobs)
    if len(rows) < 500:
        raise ValueError("Insufficient decision pairs")
    weights = train(rows)
    print(weights)
    (base / "campaign_v29.txt").write_text(model(weights))
