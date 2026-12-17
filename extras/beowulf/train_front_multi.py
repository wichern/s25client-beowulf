# SPDX-License-Identifier: GPL-2.0-or-later
"""Iterative multi-target front training on common-state continuations."""

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

import numpy as np

from train_front_joint import DIM, END, contrasts
from train_front_value import ROOT, TEST, TRAIN, compare, series

V5 = ROOT / "front_v5.txt"


def initialize(output):
    initial = output / "initial.txt"
    initial.write_text(V5.read_text().replace("BWFR5", "BWFR6"))
    return initial


def collect(pool, output, model, step, focused=False):
    seed = (82100 if focused else 81100) + 10 * step
    jobs = series(
        pool,
        output / f"fit-{step}",
        model,
        TRAIN[:3],
        range(seed, seed + (6 if focused else 4)),
        145000 if focused else 130000,
        "multi" if focused else "long",
    )
    for job in as_completed(jobs):
        path = job.result()
        print(
            path.name,
            len(path.with_suffix(".txt").read_text().splitlines()),
            flush=True,
        )


def groups(directory, end=END, *, horizon=20000, extra=0):
    for path in sorted(directory.glob("*.txt")):
        if not path.stat().st_size:
            continue
        data = np.loadtxt(path, ndmin=2)
        if data.shape[1] != end + 55 + extra or not np.isfinite(data).all():
            raise ValueError(f"Bad trial data in {path}")
        for g in np.split(data, np.flatnonzero(np.diff(data[:, 0])) + 1):
            # One block per target. Only the primary block includes wait and defense.
            blocks = np.split(
                g, np.flatnonzero(np.any(np.diff(g[:, 1:3], axis=0), axis=1)) + 1
            )
            if (
                len(g) < 2
                or len(blocks) > 3
                or len(np.unique(g[:, 1:3], axis=0)) != len(blocks)
                or not np.all((g[:, end] - g[:, 0] == horizon) | (g[:, end + 1] != 0))
            ):
                raise ValueError(f"Invalid frame or target in {path}")
            for idx, block in enumerate(blocks):
                mask = int(block[0, 4])
                actions = [i + 1 for i in range(5) if mask & (1 << i)]
                if (
                    (idx == 0 and not 16 <= mask < 32)
                    or (idx > 0 and mask not in (1, 3))
                    or not np.array_equal(block[:, 3], actions)
                    or not np.all(block[:, 4:end] == block[0, 4:end])
                ):
                    raise ValueError(
                        f"Inconsistent alternatives in {path} at {g[0, 0]}"
                    )
            yield g


def design(group, end=END):
    # Each action has its own target's inputs. A common zero for waiting
    # makes two attacks on different targets directly comparable.
    x = group[:, 5:end].copy()
    x[:, 53] = 0
    actions = np.eye(5)[group[:, 3].astype(int) - 1] - np.eye(5)[4]
    rows = (actions[:, :, None] * x[:, None, :]).reshape(len(x), -1)
    i, j = np.triu_indices(len(group), 1)
    return rows[i] - rows[j]


def update(output, model, step, focused=False):
    trials = list(groups(output / f"fit-{step}"))
    multi = [g for g in trials if np.any(g[:, 4] < 16)]
    print(
        "Round",
        step,
        "states",
        len(trials),
        "multi",
        len(multi),
        "branches",
        sum(map(len, trials)),
        flush=True,
    )
    if focused and len(multi) != len(trials):
        raise ValueError("Unexpected single-target sample")
    if not multi:
        raise ValueError("No cross-target comparisons")
    previous = np.loadtxt(model, skiprows=1).reshape(-1) / 1000
    scale = np.tile(np.maximum(1, np.vstack(trials)[:, 5:END].std(axis=0)), 5)
    features, values = [], []
    for group in trials:
        x = design(group)
        _, y = contrasts(group)
        # Fit a regularized correction to the previous model. Equal weight per state.
        features.append(x / scale / np.sqrt(len(y)))
        values.append((y - x @ previous) / np.sqrt(len(y)))
    a, b = np.vstack(features), np.concatenate(values)
    correction = np.linalg.solve(a.T @ a + 60 * np.eye(5 * DIM), a.T @ b) / scale
    weights = np.rint((previous + correction) * 1000).astype(int).reshape(5, DIM)
    result = output / f"round-{step + 1}.txt"
    with result.open("w") as f:
        print("BWFR6", file=f)
        np.savetxt(f, weights, fmt="%d")
    return result


def evaluate(pool, output, initial, model, focused=False):
    first = 82200 if focused else 81200
    for phase, seed, limit in [("test", first, 200000), ("long", first + 100, 400000)]:
        compare(
            pool,
            output,
            phase,
            [V5, initial, model],
            TEST,
            range(seed, seed + 3),
            limit,
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--jobs", type=int, default=18)
    parser.add_argument(
        "--focused",
        action="store_true",
        help="Continue V6 on multiple-target decisions",
    )
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        initial = model = ROOT / "front_v6.txt" if args.focused else initialize(output)
        for step in range(2):
            collect(pool, output, model, step, args.focused)
            model = update(output, model, step, args.focused)
        evaluate(pool, output, initial, model, args.focused)
