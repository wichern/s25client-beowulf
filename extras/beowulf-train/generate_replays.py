#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.9"
# dependencies = [
#     "textual>=0.60",
# ]
# ///
"""Generate self-play replays using the `ai-battle` binary.

For now we focus on a single, fixed map and 1v1 games between the rule-based
AIJH bots. Their build-order decisions are what the Beowulf build-location
model learns to imitate (see extras/replay-sim/rl-discussion.md), so replays
recorded here can be fed into `generate_dataset.py` to build a training set.

Games run in parallel (one per CPU core by default). Since several ai-battle
processes can't share a single live progress display, this script shows an
htop-style overview instead: one progress bar per worker slot (current game's
GF/maxGF) plus one overall progress bar (games completed/total). Each game's
full ai-battle output is written to a `.log` file next to its replay.

Example:
    ./generate_replays.py --count 50 --out-dir replays
"""
from __future__ import annotations

import argparse
import os
import queue
import random
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path
from typing import Optional

from progress_ui import ProgressUI

# A small, well-known 2-player map (also used by the engine's own integration tests).
DEFAULT_MAP = "<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd"

_REPO_ROOT = Path(__file__).resolve().parents[2]
# Prefer an optimized build: ai-battle is single-threaded per game, so wall-clock time for a batch
# of games benefits far more from a Release build than from parallelism alone.
_BUILD_DIR_CANDIDATES = ["build_Release", "build", "build_Debug"]

# Matches the "GF <number>" column of ai-battle's live progress table, e.g. "GF     12,345 |".
_GF_RE = re.compile(r"GF\s+([\d.,]+)")


def find_binary(name: str) -> Optional[Path]:
    for build_dir in _BUILD_DIR_CANDIDATES:
        candidate = _REPO_ROOT / build_dir / "bin" / name
        if candidate.exists():
            return candidate
    found = shutil.which(name)
    return Path(found) if found else None


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--ai-battle", type=Path, default=None,
                         help="Path to the ai-battle binary (auto-detected under "
                              "build_Release/build/build_Debug if omitted)")
    parser.add_argument("--map", default=DEFAULT_MAP,
                         help=f"Map to play on (default: {DEFAULT_MAP}). We currently focus on a single, "
                              "fixed map for 1v1 games.")
    parser.add_argument("--ai", action="append", default=None,
                         help="AI player type, repeatable (aijh|dummy). Default: two 'aijh' players (1v1)")
    parser.add_argument("--count", type=int, default=20, help="Number of games/replays to generate (default: 20)")
    parser.add_argument("--out-dir", type=Path, default=Path("replays"),
                         help="Directory to write replay files to (default: ./replays)")
    parser.add_argument("--max-gf", type=int, default=500000,
                         help="Maximum number of game frames per game (default: 100000)")
    parser.add_argument("--objective", default="domination", choices=["domination", "conquer"],
                         help="Game objective (default: domination)")
    parser.add_argument("--seed-start", type=int, default=None,
                         help="If set, use deterministic, incrementing seeds (seed-start + game index) "
                              "instead of random seeds, for reproducibility")
    parser.add_argument("--skip-existing", action="store_true",
                         help="Skip games whose replay file already exists")
    parser.add_argument("--jobs", "-j", type=int, default=os.cpu_count() or 1,
                         help="Number of games to run in parallel (default: number of CPU cores). "
                              "ai-battle itself is single-threaded per game, so running several games "
                              "concurrently makes full use of multi-core machines.")
    return parser.parse_args()


def run_game(slot_pool: "queue.Queue[int]", ui: ProgressUI, ai_battle: Path, cmd: list, replay_path: Path,
             max_gf: int) -> int:
    """Run a single ai-battle game in a free worker slot, streaming its output line-by-line to
    update that slot's progress bar (parsed from ai-battle's own live progress table) and to a
    per-game log file (full console output can't be shown directly since several games run in
    parallel)."""
    slot = slot_pool.get()
    log_path = replay_path.with_suffix(".log")
    try:
        ui.start_slot(slot, replay_path.name)
        with open(log_path, "w") as log_file, subprocess.Popen(
            cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1
        ) as proc:
            for line in proc.stdout:
                log_file.write(line)
                match = _GF_RE.search(line)
                if match and max_gf > 0:
                    gf = int(re.sub(r"\D", "", match.group(1)) or 0)
                    ui.update_slot(slot, gf / max_gf)
            returncode = proc.wait()
    finally:
        slot_pool.put(slot)

    ui.finish_slot(slot, returncode == 0)
    if returncode != 0:
        print(f"error: ai-battle exited with code {returncode} for {replay_path.name} (see {log_path})",
              file=sys.stderr)
    return returncode


def main() -> int:
    args = parse_args()

    ai_battle = args.ai_battle or find_binary("ai-battle")
    if ai_battle is None or not ai_battle.exists():
        print("error: could not find the 'ai-battle' binary. Build it first "
              "(cmake --build <builddir> --target ai-battle) or pass --ai-battle <path>.", file=sys.stderr)
        return 1

    ais = args.ai or ["aijh", "aijh"]
    if len(ais) != 2:
        print(f"warning: {len(ais)} AI players given; this script currently focuses on 1v1 games.",
              file=sys.stderr)

    out_dir = args.out_dir.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    jobs = []
    for i in range(args.count):
        replay_path = out_dir / f"replay_{i:04d}.replay"
        if args.skip_existing and replay_path.exists():
            print(f"[{i + 1}/{args.count}] Skipping existing {replay_path}")
            continue

        cmd = [str(ai_battle), "--map", args.map, "--objective", args.objective,
               "--maxGF", str(args.max_gf), "--replay", str(replay_path)]
        for ai in ais:
            cmd += ["--ai", ai]
        # Always pass an explicit seed: ai-battle's own default (wall-clock based) risks near-duplicate
        # seeds when many games are launched in parallel within the same instant.
        seed = args.seed_start + i if args.seed_start is not None else random.SystemRandom().getrandbits(32)
        cmd += ["--random_init", str(seed), "--random_ai_init", str(seed)]

        jobs.append((cmd, replay_path))

    if not jobs:
        print(f"Nothing to do, all {args.count} replay(s) already exist in {out_dir}")
        return 0

    num_workers = max(1, min(args.jobs, len(jobs)))
    print(f"Running {len(jobs)} game(s) using up to {num_workers} parallel worker(s) "
          f"(binary: {ai_battle}) ...")

    slot_pool: "queue.Queue[int]" = queue.Queue()
    for slot in range(num_workers):
        slot_pool.put(slot)

    ui = ProgressUI(num_slots=num_workers, total_jobs=len(jobs))

    failed = 0

    def work() -> None:
        nonlocal failed
        with ThreadPoolExecutor(max_workers=num_workers) as executor:
            futures = [executor.submit(run_game, slot_pool, ui, ai_battle, cmd, replay_path, args.max_gf)
                       for cmd, replay_path in jobs]
            for future in as_completed(futures):
                if future.result() != 0:
                    failed += 1

    ui.run(work)

    print(f"Done. {len(jobs) - failed}/{len(jobs)} game(s) succeeded, replays in {out_dir}")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
