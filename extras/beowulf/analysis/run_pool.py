#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.9"
# dependencies = [
#     "textual>=0.60",
# ]
# ///
"""Play the games of several benchmarks (benchmark.py argument lists) in one shared pool of workers.

Running benchmarks one after another (e.g. eval_protocol.sh map by map) leaves most cores idle: each
benchmark starts only its own few games and then waits for the slowest one. Here all games of all
benchmarks go into one queue, longest first (by max GF), so the cores stay busy until the end of the
whole batch. Afterwards every benchmark is summarized exactly like benchmark.py does (summary.json),
and the games themselves are identical (same commands and seeds).

    ./analysis/run_pool.py <spec file> [--jobs N]

The spec file has one JSON list of benchmark.py arguments per line (written by eval_protocol.sh with
EVAL_POOL_FILE set, see analysis/eval_batch.sh). Resumable like benchmark.py --skip-existing.
"""
from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import benchmark  # noqa: E402


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("spec_file", type=Path)
    ap.add_argument("--jobs", "-j", type=int, default=int(os.environ.get("JOBS", os.cpu_count() or 1)))
    args = ap.parse_args()

    specs = []
    with open(args.spec_file) as f:
        for line in f:
            if line.strip():
                specs.append(benchmark.parse_args(json.loads(line)))
    if not specs:
        print("nothing to do")
        return 0

    games = []
    binary = None
    for spec in specs:
        out_dir = spec.out_dir.resolve()
        out_dir.mkdir(parents=True, exist_ok=True)
        if not benchmark.check_out_dir(spec, out_dir):
            return 1
        binary = benchmark.find_battle_binary(spec)
        if binary is None:
            return 1
        benchmark.write_json_atomic(out_dir / "benchmark_args.json",
                                    {k: (str(v) if isinstance(v, Path) else v) for k, v in vars(spec).items()})
        games += benchmark.make_games(spec, out_dir, binary)
    # Longest games first (stable: otherwise in benchmark order).
    games.sort(key=lambda g: -g[2])
    benchmark.run_games(binary, games, args.jobs, f"from {len(specs)} benchmark(s)")

    for spec in specs:
        out_dir = spec.out_dir.resolve()
        summary = benchmark.summarize(spec, out_dir)
        benchmark.write_json_atomic(out_dir / "summary.json", summary)
        print(f"{out_dir}: score {summary['score'] if summary['score'] is not None else float('nan'):.2f} "
              f"({summary['games']} games)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
