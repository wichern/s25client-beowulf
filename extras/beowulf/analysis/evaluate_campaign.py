# SPDX-License-Identifier: GPL-2.0-or-later
"""Paired campaign outcomes and military diagnostics with the same AIJH opponents."""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from analysis.compare_construction import ROOT, play
from analysis.trace_v16 import compare
from train_joint_campaign import BUILD, V15, V16, games


def run(folder, model, start, supply=False):
    return play(
        folder,
        BUILD,
        False,
        start,
        timber_model=V15,
        recruitment=True,
        garrison=True,
        recruitment_model=model,
        trace_defense=100000,
        timber=True,
        trace_supply=supply,
    )


def evaluate(base, version, pool, seed=170200, pairs=4, supply=False):
    base.mkdir(exist_ok=True, parents=True)
    model = V16 if version == "v16" else ROOT / "campaign_v17.txt"
    if version in (
        "v18",
        "v19",
        "v20",
        "v21",
        "v22",
        "v23",
        "v24",
        "v25",
        "v26",
        "v27",
        "v28",
        "v29",
        "v30",
        "v30b",
    ):
        model = ROOT / f"campaign_{version}.txt"
    if version == "combat":
        model = base / "combat.txt"
        weights = (
            V16.read_text().split()[1:]
            + ["80"]
            + (ROOT / "campaign_v17.txt").read_text().split()[17:]
        )
        model.write_text("BWR2 " + " ".join(weights) + "\n")
    folder = base / version
    folder.mkdir(parents=True)
    jobs = [
        pool.submit(run, folder, model, start, supply)
        for start in games(seed, pairs, 400000)
    ]
    rows = [f.result() for f in jobs]
    (folder / "summary.json").write_text(json.dumps(rows, indent=2))
    print(version, flush=True)
    for name in ["all", *sorted({r["start"][0] for r in rows})]:
        outcomes = [
            r["outcome"] for r in rows if name == "all" or r["start"][0] == name
        ]
        print(name, *(outcomes.count(v) for v in (1, -1, 0)), flush=True)


def transitions(base, old, new):
    def results(label):
        rows = json.loads((base / label / "summary.json").read_text())
        return {tuple(row["start"]): row["outcome"] for row in rows}

    previous, current = results(old), results(new)
    if previous.keys() != current.keys():
        raise ValueError("Comparison requires identical starts")
    for value, label in [(1, "win"), (-1, "loss"), (0, "timeout")]:
        outcomes = [current[s] for s in previous if previous[s] == value]
        print(label, "to W/L/T", *(outcomes.count(v) for v in (1, -1, 0)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument(
        "version",
        choices=[
            "v16",
            "v17",
            "combat",
            "v18",
            "v19",
            "v20",
            "v21",
            "v22",
            "v23",
            "v24",
            "v25",
            "v26",
            "v27",
            "v28",
            "v29",
            "v30",
            "v30b",
        ],
    )
    parser.add_argument("--jobs", type=int, default=16)
    parser.add_argument("--seed", type=int, default=170200)
    parser.add_argument("--pairs", type=int, default=4)
    parser.add_argument("--supply", action="store_true")
    args = parser.parse_args()
    base = args.folder.resolve()
    with ThreadPoolExecutor(args.jobs) as pool:
        evaluate(base, args.version, pool, args.seed, args.pairs, args.supply)
    if all((base / v / "summary.json").exists() for v in ("v28", "v30")):
        transitions(base, "v28", "v30")
        compare(base, args.seed, args.pairs, ("v28", "v30"))
    elif all((base / v / "summary.json").exists() for v in ("v25", "v29")):
        transitions(base, "v25", "v29")
        compare(base, args.seed, args.pairs, ("v25", "v29"))
    elif all((base / v / "summary.json").exists() for v in ("v25", "v28")):
        transitions(base, "v25", "v28")
        compare(base, args.seed, args.pairs, ("v25", "v28"))
    elif all((base / v / "summary.json").exists() for v in ("v25", "v27")):
        transitions(base, "v25", "v27")
        compare(base, args.seed, args.pairs, ("v25", "v27"))
    elif all((base / v / "summary.json").exists() for v in ("v25", "v26")):
        transitions(base, "v25", "v26")
        compare(base, args.seed, args.pairs, ("v25", "v26"))
    elif all((base / v / "summary.json").exists() for v in ("v24", "v25")):
        transitions(base, "v24", "v25")
        compare(base, args.seed, args.pairs, ("v24", "v25"))
    elif all((base / v / "summary.json").exists() for v in ("v21", "v24")):
        transitions(base, "v21", "v24")
        compare(base, args.seed, args.pairs, ("v21", "v24"))
    elif all((base / v / "summary.json").exists() for v in ("v21", "v23")):
        transitions(base, "v21", "v23")
        compare(base, args.seed, args.pairs, ("v21", "v23"))
    elif all((base / v / "summary.json").exists() for v in ("v21", "v22")):
        transitions(base, "v21", "v22")
        compare(base, args.seed, args.pairs, ("v21", "v22"))
    elif all((base / v / "summary.json").exists() for v in ("v20", "v21")):
        transitions(base, "v20", "v21")
        compare(base, args.seed, args.pairs, ("v20", "v21"))
    elif all((base / v / "summary.json").exists() for v in ("v19", "v20")):
        compare(base, args.seed, args.pairs, ("v19", "v20"))
    elif all((base / v / "summary.json").exists() for v in ("v18", "v19")):
        compare(base, args.seed, args.pairs, ("v18", "v19"))
    elif all((base / v / "summary.json").exists() for v in ("v17", "v18")):
        compare(base, args.seed, args.pairs, ("v17", "v18"))
    elif all((base / v / "summary.json").exists() for v in ("v16", "v17")):
        compare(
            base,
            args.seed,
            args.pairs,
            ("v16", "v17", "combat") if args.version == "combat" else ("v16", "v17"),
        )
