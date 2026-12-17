# SPDX-License-Identifier: GPL-2.0-or-later
"""Measure marginal mine expansion returns against paired AIJH games."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from random import Random
from statistics import mean

from analysis.evaluate_campaign import ROOT, run
from train_campaign_supply import CLAIM_STARTS, score
from train_joint_campaign import games

# First two deposit weights also govern ordinary mine replacement. Freeze them
# so every candidate can use the same no-expansion counterfactual.
V25 = (ROOT / "campaign_v25.txt").read_text().split()
TRAIN = [
    (m, s, i, 225000)
    for m, s, i, _ in games(250200, 10, 1)
    if (m[0], s % 100, i)
    in {
        ("S", 0, 1),
        ("W", 0, 0),
        ("W", 0, 1),
        ("S", 1, 1),
        ("W", 1, 0),
        ("E", 2, 0),
        ("W", 2, 0),
        ("S", 3, 0),
        ("W", 3, 0),
        ("E", 4, 0),
        ("S", 4, 1),
        ("W", 5, 0),
        ("W", 5, 1),
        ("W", 6, 0),
        ("W", 7, 0),
        ("W", 7, 1),
        ("W", 8, 0),
        ("W", 9, 1),
    }
]
TRAIN += [(m, s, i, 225000) for m, s, i, _ in CLAIM_STARTS[:6]]
VALID = games(260100, 2, 225000)
TEST = games(260200, 10, 400000)


TEST27 = games(270200, 10, 400000)
# First twelve V26 test starts with at least one directed order in either arm.
VALID27 = [
    s
    for s in TEST
    if (s[0][0], s[1] % 100, s[2])
    in {
        ("S", 0, 1),
        ("W", 0, 1),
        ("S", 1, 1),
        ("W", 1, 1),
        ("S", 2, 0),
        ("W", 2, 0),
        ("S", 3, 0),
        ("E", 4, 1),
        ("W", 4, 1),
        ("W", 5, 1),
        ("S", 6, 0),
        ("W", 6, 0),
    }
]


def model_text(weights, gate):
    prefix = ["BWR10", *V25[1:]] if gate else V25[:-11]
    return " ".join(prefix + list(map(str, weights))) + "\n"


def batch(pool, folder, weights, starts, gate=False):
    folder.mkdir(parents=True)
    model = folder / "model.txt"
    model.write_text(model_text(weights, gate))
    return [pool.submit(run, folder, model, s, True) for s in starts]


def controls(pool, base, gate=False):
    # Earliest directed expansion at 1000000 GF, beyond all game horizons.
    weights = [1000, *V25[-10:]]
    for job in batch(
        pool,
        base / "control",
        weights,
        TRAIN + VALID27 + TEST27 if gate else TRAIN + VALID + TEST,
    ):
        job.result()


def load(folder, start):
    m, s, i, _ = start
    return json.loads((folder / f"{m}-{s}-{i}.json").read_text())


def production(g, seat, end):
    amounts = dict.fromkeys(
        ("GoodType::Coal", "GoodType::IronOre", "GoodType::Iron"), 0
    )
    for e in g["supply_producer_events"]:
        if (
            e["gf"] <= end
            and e["player"] == seat
            and e["event"] == "output"
            and e.get("ware") in amounts
        ):
            amounts[e["ware"]] += 1
    recruits = sum(
        e["count"]
        for e in g["recruitment_events"]
        if e["player"] == seat and e["gf"] <= end
    )
    return (*amounts.values(), recruits)


def delta(game, control, seat):
    # Compare equal time at risk even when one side has already won.
    end = min(game["gf"], control["gf"])
    return tuple(
        x - y
        for x, y in zip(
            production(game, seat, end), production(control, seat, end), strict=True
        )
    )


def bonus(changes):
    coal, ore, iron, recruits = changes

    def bounded(x):
        return max(-1, min(1, x))

    # Extra ore alone earns little. Reward concurrent increases along the chain.
    joint = max(0, min(max(coal, ore) / 15, iron / 6, recruits / 3, 1))
    return (
        0.12 * bounded(coal / 25)
        + 0.18 * bounded(ore / 15)
        + 0.25 * bounded(iron / 10)
        + 0.65 * bounded(recruits / 5)
        + 0.35 * joint
    )


def train(pool, base, gate=False, reference=None):
    rng = Random(2601)
    center = list(map(int, V25[-11:]))
    limits = [
        (20, 80),
        (1, 8),
        (1, 15),
        (1, 15),
        (0, 6),
        (0, 12),
        (1, 12),
        (0, 2),
        (0, 60),
        (2, 12),
        (1, 10),
    ]
    scales = [9, 1, 3, 3, 1, 2, 2, 1, 10, 2, 2]

    if gate:
        rng = Random(2701)
        center = [25, 2, 3, 4, 3, 5]
        limits = [(-100, 100)] + [(1, 15)] * 5
        scales = [24, 2, 3, 3, 3, 4]

    def rank(label, pop, starts):
        folders = [base / f"{label}-{i}" for i in range(len(pop))]
        jobs = [
            batch(pool, f, w, starts, gate) for f, w in zip(folders, pop, strict=True)
        ]
        values = [[] for _ in pop]
        data = []
        for j, start in enumerate(starts):
            control = load(reference or base / "control", start)
            seat = start[2]
            for i, f in enumerate(folders):
                jobs[i][j].result()
                g = load(f, start)
                changes = delta(g, control, seat)
                reward = score(g, seat) + (bonus(changes) if g["winner"] is None else 0)
                values[i].append(reward)
                data.append((start, i, reward, changes))
        (base / f"{label}.json").write_text(json.dumps(data))
        order = sorted(range(len(pop)), key=lambda i: mean(values[i]), reverse=True)
        print(label, order, [round(mean(v), 4) for v in values], flush=True)
        return [pop[i] for i in order]

    finalists = []
    for g, sigma in enumerate((1.6, 1.2, 0.8)):
        pop = [center]
        for _ in range(3):
            pop.append(
                [
                    min(hi, max(lo, round(rng.gauss(x, sigma * k))))
                    for x, k, (lo, hi) in zip(center, scales, limits, strict=True)
                ]
            )
        ranked = rank(f"g{g}", pop, TRAIN[g::3])
        finalists.append(ranked[0])
        center = [round(mean(col)) for col in zip(*ranked[:2], strict=True)]
    best = rank("valid", finalists + [center], VALID27 if gate else VALID)[0]
    (base / ("campaign_v27.txt" if gate else "campaign_v26.txt")).write_text(
        model_text(best, gate)
    )


def report(base, gate=False):
    version = "v27" if gate else "v26"
    rows = []
    for start in TEST27 if gate else TEST:
        seat = start[2]
        gameset = [
            load(f, start)
            for f in (base / "control", base / "eval/v25", base / "eval" / version)
        ]
        end = min(g["gf"] for g in gameset)
        values = [production(g, seat, end) for g in gameset]
        orders = [g["players"][seat]["deposit_orders"] for g in gameset]
        if orders[0]:
            raise ValueError(f"Unexpected control expansion at {start}")
        rows.append(
            {"start": start, "end": end, "orders": orders, "production": values}
        )
    (base / "returns.json").write_text(json.dumps(rows, indent=2))
    for group in ("all", "orders"):
        subset = [r for r in rows if group == "all" or any(r["orders"])]
        for i, name in enumerate(("control", "v25", version)):
            totals = [
                sum(col)
                for col in zip(*(r["production"][i] for r in subset), strict=True)
            ]
            print(group, name, len(subset), sum(r["orders"][i] for r in subset), totals)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("mode", choices=("controls", "train", "report"))
    parser.add_argument("--gate", action="store_true", help="Train V27 on top of V25")
    parser.add_argument(
        "--reference",
        type=Path,
        help="Reuse matching training and validation control files",
    )
    args = parser.parse_args()
    if args.mode == "report":
        report(args.folder.resolve(), args.gate)
        raise SystemExit
    with ThreadPoolExecutor(16) as pool:
        if args.mode == "controls":
            controls(pool, args.folder.resolve(), args.gate)
        else:
            train(pool, args.folder.resolve(), args.gate, args.reference)
