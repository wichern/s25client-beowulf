# SPDX-License-Identifier: GPL-2.0-or-later
"""Learn the value of attacking now from paired Linux simulator continuations."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import mean
from subprocess import DEVNULL, run

import numpy as np

from train_front_risk import BINARY, ROOT, TEST, TRAIN

V2 = ROOT / "front_v2.txt"


def game(folder, policy, name, seed, seat, limit, trials):
    path = folder / f"{name}-{seed}-{seat}.json"
    players = ("beowulf", "aijh") if seat == 0 else ("aijh", "beowulf")
    cmd = [
        BINARY,
        "--map",
        "<RTTR_RTTR>/MAPS/OTHER/" + name,
        "--objective",
        "domination",
        "--ai",
        players[0],
        "--ai",
        players[1],
        "--maxGF",
        str(limit),
        "--random_init",
        str(seed),
        "--random_ai_init",
        str(seed),
        "--result-json",
        path,
        "--beowulf-front-policy",
        policy,
        "--trace-building-removal",
    ]
    if trials == "multi":
        cmd.append("--multi-target-trials")
    if trials in ("long", "multi"):
        cmd.append("--long-front-trials")
    if trials:
        cmd.extend(["--front-trials", path.with_suffix(".txt")])
    run(cmd, cwd=ROOT, check=True, stdout=DEVNULL)
    return path


def series(pool, folder, model, maps, seeds, limit, trials=False):
    folder.mkdir()
    return [
        pool.submit(game, folder, model, name, seed, seat, limit, trials)
        for name in maps
        for seed in seeds
        for seat in (0, 1)
    ]


def collect(pool, output):
    jobs = series(pool, output / "fit", V2, TRAIN, range(78100, 78105), 150000, True)
    for job in jobs:
        path = job.result()
        print(
            path.name,
            len(path.with_suffix(".txt").read_text().splitlines()) // 2,
            flush=True,
        )


def fit(directory):
    data = []
    for path in sorted(directory.glob("*.txt")):
        if not path.stat().st_size:
            continue
        rows = np.loadtxt(path, ndmin=2)
        a, b = rows[::2], rows[1::2]
        if (
            rows.shape[1] != 24
            or len(a) != len(b)
            or not np.array_equal(a[:, :3], b[:, :3])
            or not np.array_equal(a[:, 4:17], b[:, 4:17])
            or not np.all(a[:, 3] == 1)
            or not np.all(b[:, 3] == -1)
        ):
            raise ValueError(f"Incomplete or mismatched continuations in {path}")
        data.append(rows)
    rows = np.vstack(data)
    attack, wait = rows[::2], rows[1::2]
    x = attack[:, 4:17]
    win, land, military, buildings, destruction, _ = (attack[:, 18:] - wait[:, 18:]).T
    # The first term learns timing. The second explicitly rewards valuable targets even if
    # the waiting branch eventually takes the same building. Both are fit into one score.
    timing = 12 * win + land / 75 + military / 6 + buildings / 3
    strategic = np.clip(destruction, -12, 12) / 3 + np.minimum(attack[:, -1], 12)
    print(
        "Pairs", len(x), "direct strategic destruction", int((attack[:, -1] > 0).sum())
    )
    result = []
    for bonus in (False, True):
        inputs = x.copy()
        if not bonus:
            inputs[:, -1] = 0
        scale = np.maximum(1, inputs.std(axis=0))
        z = inputs / scale
        ridge = np.eye(z.shape[1]) * 25
        ridge[0, 0] = 0
        labels = np.clip(timing, -15, 15) + (strategic if bonus else 0)
        weights = np.linalg.solve(z.T @ z + ridge, z.T @ labels) / scale
        weights = np.rint(weights * 1000).astype(int)
        print(
            "weights",
            weights,
            "quantiles",
            np.percentile(x @ weights, [0, 15, 30, 50, 100]),
        )
        result.append((weights, x @ weights))
    return result


def export(path, weights, threshold):
    path.write_text(
        V2.read_text().replace("BWFR2", "BWFR3").rstrip()
        + "\n"
        + " ".join(map(str, weights))
        + f"\n{threshold}\n"
    )
    return path


def summarize(paths):
    games = []
    for path in paths:
        data = json.loads(path.read_text())
        name, seed, seat = path.stem.split("-")
        seat = int(seat)
        own, rival = (data["players"][i] for i in (seat, 1 - seat))
        assert own["ai"] == "beowulf" and rival["ai"] == "aijh"
        a, b = own["stats"]["country"], rival["stats"]["country"]
        outcome = (
            1 if data["winner"] == seat else -1 if data["winner"] is not None else 0
        )
        events = [
            e
            for e in data["building_removal_events"]
            if e["completed"]
            and e["event"] in ("territory_capture", "attacker_razed")
            and e["importance"]
        ]
        games.append(
            dict(
                map=name,
                seed=seed,
                seat=seat,
                gf=data["gf"],
                outcome=outcome,
                score=outcome or (a - b) / max(1, a + b),
                lead=not outcome and data["leader"] == seat,
                destroyed=sum(e["player"] != seat for e in events),
                lost=sum(e["player"] == seat for e in events),
                net=sum(
                    e["importance"] * (1 if e["player"] != seat else -1) for e in events
                ),
                **own["front_policy"],
            )
        )
    totals = {
        k: sum(g[k] for g in games)
        for k in (
            "lead",
            "destroyed",
            "lost",
            "net",
            "attack",
            "evaluated",
            "declined",
            "valuable",
        )
    }
    totals.update(
        score=mean(g["score"] for g in games),
        wins=sum(g["outcome"] == 1 for g in games),
        losses=sum(g["outcome"] == -1 for g in games),
    )
    return dict(**totals, games=games)


def compare(pool, output, phase, models, maps, seeds, limit):
    batches = [
        series(pool, output / f"{phase}-{i}", model, maps, seeds, limit)
        for i, model in enumerate(models)
    ]
    results = []
    for i, jobs in enumerate(batches):
        item = summarize([job.result() for job in jobs])
        print(phase, i, {k: v for k, v in item.items() if k != "games"}, flush=True)
        results.append(item)
    (output / f"{phase}.json").write_text(json.dumps(results, indent=2))
    return results


def evaluate(pool, output):
    models = fit(output / "fit")
    levels = (0, 15, 35)
    choices = []
    for i, (weights, scores) in enumerate(models):
        choices.append(
            [
                export(
                    output / f"model-{i}-{level}.txt",
                    weights,
                    0 if not level else round(np.percentile(scores, level)),
                )
                for level in levels
            ]
        )
    results = compare(
        pool, output, "select", choices[0] + choices[1], TRAIN[:4], [78110], 120000
    )
    selected = []
    for i, arm in enumerate(choices):
        index = max(range(len(arm)), key=lambda j: results[i * len(arm) + j]["score"])
        print("selected", arm[index], flush=True)
        path = output / ("value.txt" if i else "timing.txt")
        path.write_text(arm[index].read_text())
        selected.append(path)
    compare(pool, output, "test", [V2, *selected], TEST, range(78200, 78203), 200000)
    compare(pool, output, "long", [V2, *selected], TEST, range(78300, 78303), 400000)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--jobs", type=int, default=16)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        collect(pool, output)
        evaluate(pool, output)
