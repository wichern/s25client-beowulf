# SPDX-License-Identifier: GPL-2.0-or-later
"""Jointly select recruitment priorities and land attack margins against AIJH."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from random import Random
from statistics import mean

from analysis.compare_construction import ROOT, play
from train_recruitment import V15, starts
from train_timber_economy import BUILD

V16 = ROOT / "recruitment_v16.txt"


def assess(game, seat):
    outcome = 0 if game["winner"] is None else (1 if game["winner"] == seat else -1)
    if outcome:
        return outcome * (5 + 1 - game["gf"] / game["max_gf"])

    def lead(a, b):
        return (a - b) / max(1, a + b)

    own, enemy = [game["players"][i]["stats"] for i in (seat, 1 - seat)]
    stocks = game["recruitment_stocks"]
    soldiers = [p["soldiers"] for p in stocks[-1]["players"]]
    return (
        0.85 * lead(own["country"], enemy["country"])
        + 0.55 * lead(own["military"], enemy["military"])
        + 0.35 * lead(soldiers[seat], soldiers[1 - seat])
        + 0.25 * lead(own["merchandise"], enemy["merchandise"])
    )


def coin_bonus(game, seat):
    # Reward promotions to high ranks and productive deliveries. Keep outcomes dominant.
    events = [e for e in game["military_defense_events"] if e["player"] == seat]
    delivered = sum(e["event"] == "coin_delivery" for e in events)
    promotions = [e for e in events if e["event"] == "coin_promotion"]
    generals = sum(e["rank"] == 4 for e in promotions)
    front = sum(e["front"] == 3 and e["rank"] >= 3 for e in promotions)
    return (
        0.15 * min(1, generals / 20)
        + 0.1 * min(1, front / 6)
        + 0.1 * min(1, len(promotions) / max(1, 3 * delivered))
    )


def loss_adjustment(game, seat):
    """Reward favorable exchanges and penalize depletion at a fixed horizon."""
    stocks = game["recruitment_stocks"]
    gf = min(100000, stocks[-1]["gf"])
    end = next(s for s in reversed(stocks) if s["gf"] <= gf)

    def losses(i):
        recruits = sum(
            e["count"]
            for e in game["recruitment_events"]
            if e["player"] == i and e["gf"] <= end["gf"]
        )
        return (
            stocks[0]["players"][i]["soldiers"]
            + recruits
            - end["players"][i]["soldiers"]
        )

    own = losses(seat)
    return max(-1.0, min(1.0, (losses(1 - seat) - own) / 40 - own / 100))


def simulate(dest, model, start, coins=False, joint=False):
    m, s, i, _ = start
    play(
        dest,
        BUILD,
        False,
        start,
        timber_model=V15,
        recruitment=True,
        garrison=True,
        recruitment_model=model,
        trace_defense=100000 if coins else 0,
    )
    game = json.loads((dest / f"{m}-{s}-{i}.json").read_text())
    return (
        assess(game, i)
        + (coin_bonus(game, i) if coins else 0)
        + (loss_adjustment(game, i) if joint else 0)
    )


def games(seed, pairs, horizon):
    return [(m, s, i, horizon) for m, s, i, _ in starts(seed, pairs)]


def train(folder, pool, garrisons=False, coins=False, joint=False):
    coins = coins or joint
    seed = 200000 if joint else 190000 if coins else 180000 if garrisons else 170000
    rng = Random(seed // 100 + 1)
    magic = "BWR3 " if garrisons else "BWR2 "
    scales = [1] * 15 + [6, 8, 14, 14, 12]
    center = list(map(int, V16.read_text().split()[1:])) + [50, 10, 40, 30, 20]

    if garrisons:
        center = list(map(int, (ROOT / "campaign_v17.txt").read_text().split()[1:])) + [
            -2,
            2,
            1,
            -1,
            2,
            -5,
            2,
        ]
        scales = [0] * 16 + [8, 14, 14, 12, 2, 1, 1, 1, 1, 2, 1]

    if coins:
        magic = "BWR4 "
        center = list(map(int, (ROOT / "campaign_v18.txt").read_text().split()[1:])) + [
            -12,
            5,
            3,
            1,
            4,
            -3,
            -5,
            1,
        ]
        scales = [0] * 27 + [2, 1, 1, 1, 1, 1, 1, 1]

    if joint:
        center = list(map(int, (ROOT / "campaign_v19.txt").read_text().split()[1:]))
        scales[16:20] = [10, 14, 14, 12]

    def rank(label, pop, scenarios):
        jobs = []
        for i, w in enumerate(pop):
            dest = folder / f"{label}-{i}"
            dest.mkdir()
            model = dest / "model.txt"
            model.write_text(magic + " ".join(map(str, w)) + "\n")
            jobs.append(
                [
                    pool.submit(simulate, dest, model, start, coins, joint)
                    for start in scenarios
                ]
            )
        scores = [[f.result() for f in run] for run in jobs]
        (folder / f"{label}.json").write_text(json.dumps(scores))
        ranked = sorted(
            [(mean(values), w) for values, w in zip(scores, pop, strict=True)],
            reverse=True,
        )
        print(label, ranked, flush=True)
        return [w for _, w in ranked]

    finalists = []
    for generation, sigma in enumerate((3, 2, 1)):
        pop = [center]
        for _ in range(5):
            w = [
                round(rng.gauss(x, sigma * scale))
                for x, scale in zip(center, scales, strict=True)
            ]
            w[15] = min(110, max(20, w[15]))
            pop.append(w)
        ranked = rank(
            f"g{generation}",
            pop,
            games(seed + generation * (2 if coins else 1), 2 if coins else 1, 125000),
        )
        finalists.append(ranked[0])
        center = [round(mean(values)) for values in zip(*ranked[:3], strict=True)]
    best = rank(
        "valid", finalists + [center], games(seed + 100, 3 if coins else 2, 175000)
    )[0]
    (
        folder
        / (
            "campaign_v20.txt"
            if joint
            else "campaign_v19.txt"
            if coins
            else "campaign_v18.txt"
            if garrisons
            else "campaign_v17.txt"
        )
    ).write_text(magic + " ".join(map(str, best)) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--jobs", type=int, default=16)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--garrisons", action="store_true")
    mode.add_argument("--coins", action="store_true")
    mode.add_argument("--joint-coins", action="store_true")
    args = parser.parse_args()
    base = args.folder.resolve()
    base.mkdir(parents=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        train(base, pool, args.garrisons, args.coins, args.joint_coins)
