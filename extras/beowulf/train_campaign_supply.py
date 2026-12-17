# SPDX-License-Identifier: GPL-2.0-or-later
"""Train mine replacement and distribution against AIJH with late recruitment rewards."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from random import Random
from statistics import mean

from analysis.compare_construction import ROOT, play
from train_campaign_finish import V21_TIMEOUTS
from train_joint_campaign import BUILD, V15, assess, games

LIMITS = ((1, 130), (1, 25), (0, 30), (22, 100), (5, 300), (5, 200), *((1, 10),) * 4)


def score(game, seat):
    result = assess(game, seat)
    if game["winner"] is not None:
        return result
    events = [e for e in game["recruitment_events"] if e["player"] == seat]

    def recruited(a, b):
        return sum(e["count"] for e in events if a < e["gf"] <= b)

    early = recruited(6000, 100000)
    later = sum(
        min(6, recruited(t, t + 25000)) for t in range(100000, game["max_gf"], 25000)
    )
    return result + 0.03 * min(early, 20) + 0.075 * later


def expansion_score(game, seat):
    value = score(game, seat)
    if game["winner"] is not None:
        return value
    p = game["players"][seat]
    return (
        value + 0.15 * min(2, p["claimed_sites"]) + 0.25 * min(2, p["targeted_mines"])
    )


CLAIM_STARTS = [
    ("Eigen2.swd", 240201, 0, 175000),
    ("Eigen2.swd", 240202, 1, 175000),
    ("Eigen2.swd", 240203, 0, 175000),
    ("Eigen2.swd", 240207, 0, 175000),
    ("Suempfe.swd", 240201, 0, 175000),
    ("Suempfe.swd", 240204, 0, 175000),
    ("Suempfe.swd", 240204, 1, 175000),
    ("Suempfe.swd", 240206, 0, 175000),
    ("Suempfe.swd", 240206, 1, 175000),
    ("Suempfe.swd", 240208, 0, 175000),
    ("WIRLAND.SWD", 240200, 0, 175000),
    ("WIRLAND.SWD", 240204, 0, 175000),
    ("WIRLAND.SWD", 240205, 0, 175000),
    ("WIRLAND.SWD", 240206, 0, 175000),
]


def followup_score(game, seat):
    from analysis.mine_followup import targets

    base = score(game, seat)
    if game["winner"] is not None:
        return base
    rows = targets(game, seat)
    productive = sum("near_output" in r for r in rows)
    return base + 0.4 * min(productive, 2) - 0.1 * min(len(rows) - productive, 2)


def run(folder, model, start, expansion=False, followup=False):
    m, s, i, _ = start
    play(
        folder,
        BUILD,
        False,
        start,
        timber_model=V15,
        recruitment=True,
        garrison=True,
        recruitment_model=model,
        trace_supply=expansion,
    )
    evaluate = followup_score if followup else expansion_score if expansion else score
    return evaluate(json.loads((folder / f"{m}-{s}-{i}.json").read_text()), i)


def train(base, pool, expansion=False, followup=False):
    expansion = expansion or followup
    magic = "BWR9 " if followup else "BWR8 " if expansion else "BWR7 "
    rng = Random(2501 if followup else 2401 if expansion else 2301)
    fixed = (ROOT / "campaign_v21.txt").read_text().split()[1:]

    def rank(label, pop, starts):
        jobs = []
        for i, w in enumerate(pop):
            folder = base / f"{label}-{i}"
            folder.mkdir()
            model = folder / "model.txt"
            model.write_text(magic + " ".join(fixed + list(map(str, w))) + "\n")
            jobs.append(
                [
                    pool.submit(run, folder, model, s, expansion, followup)
                    for s in starts
                ]
            )
        scores = [[f.result() for f in r] for r in jobs]
        (base / f"{label}.json").write_text(json.dumps(scores))
        ranked = sorted(
            [(mean(r), w) for r, w in zip(scores, pop, strict=True)], reverse=True
        )
        print(label, ranked, flush=True)
        return [w for _, w in ranked]

    center = [35, 5, 8, 45, 120, 70, 3, 9, 3, 4]
    scales = [15, 3, 4, 8, 35, 22, 2, 2, 2, 2]
    limits = LIMITS
    if expansion:
        center = [100, 5, 20, 2, 6, 6, 1, 2]
        scales = [30, 3, 7, 1, 2, 2, 1, 2]
        limits = (
            (5, 250),
            (1, 25),
            (20, 80),
            (1, 8),
            (1, 15),
            (1, 15),
            (0, 6),
            (0, 12),
        )
    samples = [(m, s, i, 200000) for m, s, i, _ in V21_TIMEOUTS]
    if followup:
        samples = CLAIM_STARTS + samples[:10]
        center = list(
            map(int, (ROOT / "campaign_v24.txt").read_text().split()[-8:])
        ) + [4, 2, 20, 4, 4]
        scales = [15, 2, 4, 1, 1, 1, 1, 1, 2, 1, 8, 2, 2]
        limits += ((1, 12), (0, 2), (0, 60), (2, 12), (1, 10))
    finalists = []
    for g, sigma in enumerate((2, 1.5, 1)):
        pop = [center]
        for _ in range(3):
            pop.append(
                [
                    min(hi, max(lo, round(rng.gauss(x, sigma * k))))
                    for x, k, (lo, hi) in zip(center, scales, limits, strict=True)
                ]
            )
        ranked = rank(f"g{g}", pop, samples[g::3])
        finalists.append(ranked[0])
        center = [round(mean(col)) for col in zip(*ranked[:2], strict=True)]
    best = rank(
        "valid",
        finalists + [center],
        games(250100 if followup else 240100 if expansion else 230100, 2, 225000),
    )[0]
    (
        base
        / (
            "campaign_v25.txt"
            if followup
            else "campaign_v24.txt"
            if expansion
            else "campaign_v23.txt"
        )
    ).write_text(magic + " ".join(fixed + list(map(str, best))) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--jobs", type=int, default=16)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--expansion", action="store_true")
    mode.add_argument("--followup", action="store_true")
    args = parser.parse_args()
    base = args.folder.resolve()
    base.mkdir(parents=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        train(base, pool, args.expansion, args.followup)
