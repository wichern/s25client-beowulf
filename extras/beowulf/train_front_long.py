# SPDX-License-Identifier: GPL-2.0-or-later
"""Fit BWFR4 on long paired continuations and compare against BWFR2 and BWFR3."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

from common.feature_names import ALL_BUILDING_TYPES
from train_front_value import ROOT, TEST, TRAIN, V2, compare, series

NTYPES = len(ALL_BUILDING_TYPES)
END = 4 + 13 + NTYPES


def read_pairs(directory):
    data, maps = [], []
    for path in sorted(directory.glob("*.txt")):
        if not path.stat().st_size:
            continue
        rows = np.loadtxt(path, ndmin=2)
        a, b = rows[::2], rows[1::2]
        if (
            rows.shape[1] != END + 15 + NTYPES
            or len(a) != len(b)
            or not np.isfinite(rows).all()
            or not np.array_equal(a[:, :3], b[:, :3])
            or not np.array_equal(a[:, 4:END], b[:, 4:END])
            or not np.all(a[:, 3] == 1)
            or not np.all(b[:, 3] == -1)
            or not np.all(
                (rows[:, END] - rows[:, 0] == 20000) | (rows[:, END + 1] != 0)
            )
        ):
            raise ValueError(f"Incomplete or mismatched long trials in {path}")
        data.append(rows)
        maps.extend([path.name.split("-")[0]] * len(a))
    rows = np.vstack(data)
    return rows[::2], rows[1::2], np.asarray(maps)


def fit(output):
    attack, wait, maps = read_pairs(output / "fit")
    x = attack[:, 4:END].copy()
    x[:, 12] = 0  # Never train on V3's hand-written importance.
    delta = attack[:, END:] - wait[:, END:]
    win, land, military, buildings = delta[:, 1:5].T
    own, kills, captures, lost, enemy, deaths, counters, destroyed = delta[:, 7:15].T
    complete = (attack[:, END] == wait[:, END]) & (
        attack[:, END] - attack[:, 0] == 20000
    )
    production = own - enemy
    # Estimate production differences associated with a net removal of each type.
    # Condition on captures to reduce confounding by shifts in territory.
    actual = delta[:, 15:]
    design = np.column_stack((captures - counters, actual))[complete]

    def estimate(mask):
        z = design[mask]
        return np.linalg.solve(
            z.T @ z + 40 * np.eye(NTYPES + 1), z.T @ production[complete][mask]
        )[1:]

    impact = estimate(slice(None))
    # Diagnostics only. Refit without each map to flag estimates driven by one scenario.
    held_out = {name: estimate(maps[complete] != name) for name in TRAIN}
    # Use this only as a weak prior. Not every visible building will fall.
    prior = np.zeros(x.shape[1])
    prior[13:] = impact / 120
    utility = (
        land / 150
        + military / 10
        + buildings / 5
        + production / 60
        + (kills - deaths) / 4
        + (captures - counters) / 2
        + (destroyed - lost) / 3
    )
    # A shorter game produces fewer goods even when the attack wins.
    labels = 16 * win + np.where(complete, np.clip(utility, -12, 12), 0)
    scale = np.maximum(1, x.std(axis=0))
    z = x / scale
    ridge = 60 * np.eye(x.shape[1])
    ridge[0, 0] = 0
    weights = (
        prior + np.linalg.solve(z.T @ z + ridge, z.T @ (labels - x @ prior)) / scale
    )
    weights = np.rint(weights * 1000).astype(int)
    report = {
        name: {
            "visible": int(np.count_nonzero(x[:, 13 + i])),
            "changed": int(np.count_nonzero(actual[complete, i])),
            "production": float(impact[i]),
            "without_map": {key: float(values[i]) for key, values in held_out.items()},
            "weight": int(weights[13 + i]),
        }
        for i, name in enumerate(ALL_BUILDING_TYPES)
    }
    (output / "buildings.json").write_text(json.dumps(report, indent=2))
    print(
        "Pairs",
        len(x),
        "full",
        complete.sum(),
        "better",
        (labels > 0).sum(),
        "worse",
        (labels < 0).sum(),
    )
    for name, values in [
        ("deaths", deaths),
        ("counters", counters),
        ("lost", lost),
        ("production", production),
    ]:
        print(
            name,
            "more",
            (values[complete] > 0).sum(),
            "less",
            (values[complete] < 0).sum(),
        )
    return weights, x @ weights


def select(pool, output):
    weights, scores = fit(output)
    choices = []
    for i, threshold in enumerate(
        [0, round(np.median(scores)), round(np.percentile(scores, 75))]
    ):
        path = output / f"model-{i}.txt"
        path.write_text(
            V2.read_text().replace("BWFR2", "BWFR4").rstrip()
            + "\n"
            + " ".join(map(str, weights))
            + f"\n{threshold}\n"
        )
        choices.append(path)
    results = compare(
        pool, output, "select", choices, TRAIN[:4], [79110, 79111], 160000
    )
    best = max(range(len(choices)), key=lambda i: results[i]["score"])
    print("selected", choices[best])
    model = output / "value.txt"
    model.write_text(choices[best].read_text())
    return model


def evaluate(pool, output, model):
    for phase, seed, limit in [("test", 79200, 200000), ("long", 79300, 400000)]:
        compare(
            pool,
            output,
            phase,
            [V2, ROOT / "front_v3.txt", model],
            TEST,
            range(seed, seed + 3),
            limit,
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--jobs", type=int, default=18)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        jobs = series(
            pool, output / "fit", V2, TRAIN, range(79100, 79108), 170000, "long"
        )
        for job in jobs:
            job.result()
        evaluate(pool, output, select(pool, output))
