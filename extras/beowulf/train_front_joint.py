# SPDX-License-Identifier: GPL-2.0-or-later
"""Train one five-action policy on matched, feasible long continuations."""

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

import numpy as np

from train_front_value import ROOT, TEST, TRAIN, compare, series

DIM = 66
END = 5 + DIM
ACTIONS = ("full", "partial", "reinforce", "catapult", "wait")


def export(path, weights):
    with path.open("w") as f:
        print("BWFR5", file=f)
        np.savetxt(f, weights, fmt="%d")
    return path


def collect(pool, output):
    # Fixed continuation, in order of preference: full, partial, build, reinforce, wait.
    initial = np.zeros((5, DIM), dtype=int)
    initial[:, 0] = [4, 3, 1, 2, 0]
    model = export(output / "initial.txt", initial)
    jobs = series(
        pool, output / "fit", model, TRAIN, range(80100, 80104), 145000, "long"
    )
    for job in as_completed(jobs):
        path = job.result()
        print(
            path.name,
            len(path.with_suffix(".txt").read_text().splitlines()),
            flush=True,
        )

    jobs = series(
        pool, output / "extra", model, TRAIN[:2], range(80104, 80112), 165000, "long"
    )
    for job in as_completed(jobs):
        job.result()


def groups(directory):
    for path in sorted(directory.glob("*.txt")):
        if not path.stat().st_size:
            continue
        data = np.loadtxt(path, ndmin=2)
        if data.shape[1] != END + 55 or not np.isfinite(data).all():
            raise ValueError(f"Bad trial data in {path}")
        for group in np.split(data, np.flatnonzero(np.diff(data[:, 0])) + 1):
            mask = int(group[0, 4])
            actions = [i + 1 for i in range(5) if mask & (1 << i)]
            if (
                len(actions) < 2
                or not (16 <= mask < 32)
                or not np.array_equal(group[:, 3], actions)
                or not np.all(group[:, :3] == group[0, :3])
                or not np.all(group[:, 4:END] == group[0, 4:END])
                or not np.all(
                    (group[:, END] - group[:, 0] == 20000) | (group[:, END + 1] != 0)
                )
            ):
                raise ValueError(
                    f"Missing or mismatched continuations in {path} at {group[0, 0]}"
                )
            yield group


def contrasts(group):
    # Every feasible pair is compared within the same decision. Use only the
    # terminal outcome when the available simulation times differ.
    i, j = np.triu_indices(len(group), 1)
    delta = group[i, END:] - group[j, END:]
    win, land, military, buildings = delta[:, 1:5].T
    own, kills, captures, lost, enemy, deaths, counters, destroyed = delta[:, 7:15].T
    utility = (
        land / 150
        + military / 10
        + buildings / 5
        + (own - enemy) / 60
        + (kills - deaths) / 4
        + (captures - counters) / 2
        + (destroyed - lost) / 3
    )
    complete = (delta[:, 0] == 0) & (group[i, END] - group[i, 0] == 20000)
    y = 16 * win + np.where(complete, np.clip(utility, -12, 12), 0)
    actions = np.eye(5)[group[:, 3].astype(int) - 1]
    return actions[i] - actions[j], y


def train(output):
    trials = [g for folder in ("fit", "extra") for g in groups(output / folder)]
    print("States", len(trials), "all five", sum(len(g) == 5 for g in trials))
    x = np.stack([g[0, 5:END] for g in trials])
    # Keep one intercept. The old economic bonus and logistic risk score are disabled.
    assert not x[:, [7, 12]].any()
    x[:, 53] = 0
    scale = np.maximum(1, x.std(axis=0))
    mean = x.mean(axis=0)
    mean[0] = 0
    z = (x - mean) / scale
    design, labels = [], []
    for index, group in enumerate(trials):
        features = z[index]
        diff, y = contrasts(group)
        # Equal total weight per state, independent of how many actions are legal.
        design.append(
            (diff[:, :, None] * features).reshape(len(y), -1) / np.sqrt(len(y))
        )
        labels.append(y / np.sqrt(len(y)))
    a, b = np.vstack(design), np.concatenate(labels)
    print(
        "Pairs",
        len(b),
        "branches by action",
        np.bincount(np.vstack(trials)[:, 3].astype(int))[1:],
    )
    models = []
    for penalty in (10, 60, 300):
        weights = np.linalg.solve(
            a.T @ a + penalty * np.eye(a.shape[1]), a.T @ b
        ).reshape(5, DIM)
        weights /= scale
        weights[:, 0] -= weights @ mean
        models.append(
            export(output / f"joint-{penalty}.txt", np.rint(weights * 1000).astype(int))
        )
    return models


def select(pool, output):
    models = train(output)
    results = compare(pool, output, "select", models, TRAIN[:4], [80120, 80121], 150000)
    best = max(range(len(models)), key=lambda i: results[i]["score"])
    print("selected", models[best], flush=True)
    model = output / "joint.txt"
    model.write_text(models[best].read_text())
    return model


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--jobs", type=int, default=18)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        collect(pool, output)
        model = select(pool, output)
        for phase, seed, limit in [("test", 80200, 200000), ("long", 80300, 400000)]:
            compare(
                pool,
                output,
                phase,
                [ROOT / "front_v3.txt", ROOT / "front_v4.txt", model],
                TEST,
                range(seed, seed + 3),
                limit,
            )
