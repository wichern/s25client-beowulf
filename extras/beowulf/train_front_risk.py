# SPDX-License-Identifier: GPL-2.0-or-later
"""Learn the risk of losing a building after sending its soldiers, then test against AIJH."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import mean
from subprocess import DEVNULL, run

import numpy as np

ROOT = Path(__file__).resolve().parent
BINARY = ROOT.parents[1] / "build_Release/bin/beowulf-battle"
V1 = ROOT / "front_v1.txt"
TRAIN = ("DUELL.SWD", "ZIMA.SWD", "EISBERGE.SWD", "Iceland1.swd", "Feuertaufe.swd")
TEST = ("Eigen2.swd", "Suempfe.swd", "WIRLAND.SWD")
WINDOW = 3000


def play(folder, model, name, seed, seat, limit):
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
        "--trace-military-defense",
        str(limit),
        "--result-json",
        path,
        "--beowulf-front-policy",
        model,
    ]
    run(cmd, cwd=ROOT, check=True, stdout=DEVNULL)
    return path


def series(pool, folder, model, maps, seeds, limit):
    folder.mkdir()
    return [
        pool.submit(play, folder, model, name, seed, seat, limit)
        for name in maps
        for seed in seeds
        for seat in (0, 1)
    ]


def observations(game, seat):
    """One row per departing building and frame. Exclude incomplete follow-up windows."""
    departures = {}
    captures = []
    attacks = []
    for e in game["military_defense_events"]:
        if e.get("attacker") == seat and "source_risk" in e:
            departures[e["source_id"], e["gf"]] = e["source_risk"]
        if e["player"] == seat:
            if e["event"] == "capture":
                captures.append((e["id"], e["gf"]))
            elif e["event"] == "attack_start":
                attacks.append((e["id"], e["gf"]))

    def following(events, building, gf):
        return next(
            ((b, t) for b, t in events if b == building and gf < t <= gf + WINDOW), None
        )

    for (building, gf), x in departures.items():
        if gf + WINDOW > game["gf"]:
            continue
        yield x, following(captures, building, gf), following(attacks, building, gf)


def fit(paths):
    rows = []
    for path in paths:
        game = json.loads(path.read_text())
        seat = int(game["players"][1]["ai"] == "beowulf")
        rows.extend(observations(game, seat))
    x = np.asarray([row[0] for row in rows], dtype=float)
    y = np.asarray([row[1] is not None for row in rows], dtype=float)
    print(
        "departures",
        len(x),
        "lost",
        int(y.sum()),
        "countered",
        sum(r[2] is not None for r in rows),
    )
    for j in range(1, x.shape[1]):
        print(
            j,
            [
                (v, int(y[x[:, j] == v].sum()), int((x[:, j] == v).sum()))
                for v in sorted(set(x[:, j].astype(int).tolist()))[:10]
            ],
        )
    # Newton iterations with ridge shrinkage, leave the intercept unpenalized.
    scale = np.maximum(1, x.std(axis=0))
    z = x / scale
    penalty = np.eye(x.shape[1]) * 5
    penalty[0, 0] = 0
    w = np.zeros(x.shape[1])
    for _ in range(30):
        p = 1 / (1 + np.exp(-z @ w))
        hessian = (z.T * (p * (1 - p))) @ z + penalty
        step = np.linalg.solve(hessian, z.T @ (p - y) + penalty @ w)
        w -= step
        if np.max(np.abs(step)) < 1e-8:
            break
    weights = np.rint(w / scale * 1000).astype(int)
    scores = x @ weights
    print(
        "weights",
        weights,
        "quantiles",
        np.percentile(scores, [0, 50, 75, 85, 90, 95, 99, 100]),
    )
    return weights, scores


def export(folder, weights, limit):
    path = folder / "policy.txt"
    header = V1.read_text().replace("BWFR1", "BWFR2")
    path.write_text(header + " ".join(map(str, weights)) + f"\n{limit}\n")
    return path


def summarize(paths):
    games = []
    for path in paths:
        game = json.loads(path.read_text())
        name, seed, seat = path.stem.split("-")
        seat = int(seat)
        own, rival = (game["players"][i] for i in (seat, 1 - seat))
        assert own["ai"] == "beowulf" and rival["ai"] == "aijh"
        a, b = own["stats"]["country"], rival["stats"]["country"]
        outcome = (
            1 if game["winner"] == seat else -1 if game["winner"] is not None else 0
        )
        events = game["military_defense_events"]
        lost = sum(e["event"] == "capture" and e["player"] == seat for e in events)
        gained = sum(e["event"] == "capture" and e["player"] != seat for e in events)
        rows = list(observations(game, seat))
        # Count a capture just once if several recent departures preceded it.
        linked = len({t for _, t, _ in rows if t is not None})
        games.append(
            dict(
                map=name,
                seed=seed,
                seat=seat,
                gf=game["gf"],
                outcome=outcome,
                lead=not outcome and game["leader"] == seat,
                score=outcome or (a - b) / max(1, a + b),
                lost=lost,
                gained=gained,
                departures=len(rows),
                linked=linked,
                solo=sum(x[1] for x, _, _ in rows),
                exposed=sum(x[8] for x, _, _ in rows),
                **own["front_policy"],
            )
        )
    totals = {
        k: sum(g.get(k, 0) for g in games)
        for k in (
            "departures",
            "linked",
            "solo",
            "exposed",
            "lost",
            "gained",
            "attack",
            "reduced",
            "deferred",
        )
    }
    totals.update(
        score=mean(g["score"] for g in games),
        leads=sum(g["lead"] for g in games),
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


def select(pool, output, paths):
    weights, scores = fit(paths)
    models = []
    for percentile in (75, 85, 95, 98):
        directory = output / f"risk-{percentile}"
        directory.mkdir()
        models.append(
            export(directory, weights, round(np.percentile(scores, percentile)))
        )
    results = compare(pool, output, "select", [V1] + models, TRAIN[:4], [77110], 130000)

    # Prefer wins and territory. Penalize losing sources without rewarding passivity.
    def utility(row):
        return row["score"] - 0.4 * row["linked"] / max(1, row["departures"])

    index = max(range(len(models)), key=lambda i: utility(results[i + 1]))
    best = output / "policy.txt"
    best.write_text(models[index].read_text())
    print("Selected", index + 1, flush=True)
    return best


def test(pool, output, best):
    for phase, first, limit in (("test", 77200, 200000), ("long", 77300, 400000)):
        compare(pool, output, phase, [V1, best], TEST, range(first, first + 3), limit)


def followup(pool, output):
    # Reuse the fitted risk scores. Tune how long to protect a source on a new training seed.
    candidates = []
    for percentile in (85, 95, 98):
        for hold in (500, 1500):
            path = output / f"risk-{percentile}" / f"hold-{hold}.txt"
            path.write_text(
                (path.parent / "policy.txt").read_text().strip() + f" {hold}" + chr(10)
            )
            candidates.append(path)
    results = compare(
        pool, output, "duration", [V1] + candidates, TRAIN[:4], [77111], 130000
    )

    def utility(row):
        return (
            row["score"]
            + 0.02 * (row["gained"] - row["lost"]) / len(row["games"])
            - 0.4 * row["linked"] / max(1, row["departures"])
        )

    index = max(range(len(candidates)), key=lambda i: utility(results[i + 1]))
    best = output / "hold.txt"
    best.write_text(candidates[index].read_text())
    print("Selected", candidates[index], flush=True)
    for phase, first, limit in (("hold", 77210, 200000), ("hold_long", 77310, 400000)):
        compare(pool, output, phase, [V1, best], TEST, range(first, first + 3), limit)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--jobs", type=int, default=16)
    parser.add_argument("--followup", action="store_true")
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        jobs = series(pool, output / "fit", V1, TRAIN, range(77100, 77103), 150000)
        best = select(pool, output, [job.result() for job in jobs])
        test(pool, output, best)
        if args.followup:
            followup(pool, output)


if __name__ == "__main__":
    main()
