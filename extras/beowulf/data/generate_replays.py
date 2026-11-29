#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.9"
# dependencies = [
#     "textual>=0.60",
# ]
# ///
"""Generate self-play replays using the `beowulf-battle` binary.

Games between the rule-based AIJH bots are recorded; their build-order/build-location
decisions are what the Beowulf models learn to imitate (see
extras/beowulf/replay-data-extraction/rl-discussion.md), so replays recorded here can be fed into
`generate_dataset.py` to build a training set.

Multiple maps, player counts, game-frame limits and win conditions (objectives) can be
combined: every value given (repeatably) for `--map`, `--players`, `--max-gf` and
`--objective` forms one axis, and this script generates `--count` replays for the
Cartesian product of all axes. The map name, player count, GF limit and objective used
for a given replay are always encoded in its filename so datasets mixing many
configurations stay traceable back to how they were produced.

Games run in parallel (one per CPU core by default). Since several beowulf-battle
processes can't share a single live progress display, this script shows an
htop-style overview instead: one progress bar per worker slot (current game's
GF/maxGF) plus one overall progress bar (games completed/total). Each game's
full beowulf-battle output is written to a `.log` file next to its replay.

Example (single, fixed map):
    ./data/generate_replays.py --count 50 --out-dir .tmp/replays

Example (several maps and objectives combined; --players/--max-gf/--objective apply to every
--map given, so only combine maps that support the same player count(s)):
    ./data/generate_replays.py --count 10 --out-dir .tmp/replays \\
        --map "<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd" \\
        --map "<RTTR_RTTR>/MAPS/OTHER/Eigen2.swd" \\
        --objective domination --objective conquer

Example (a 3-player map, with 3 'aijh' players):
    ./data/generate_replays.py --count 10 --out-dir .tmp/replays \\
        --map "<RTTR_RTTR>/MAPS/OTHER/trio.swd" --players 3
"""
from __future__ import annotations

import argparse
import itertools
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

# Scripts live in subfolders; make the shared `common` package importable when run directly.
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from common.progress_ui import ProgressUI

# A small, well-known 2-player map (also used by the engine's own integration tests).
DEFAULT_MAP = "<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd"

_REPO_ROOT = Path(__file__).resolve().parents[3]
# Prefer an optimized build: beowulf-battle is single-threaded per game, so wall-clock time for a batch
# of games benefits far more from a Release build than from parallelism alone.
_BUILD_DIR_CANDIDATES = ["build_Release", "build", "build_Debug"]

# Matches the "GF <number>" column of beowulf-battle's live progress table, e.g. "GF     12,345 |".
_GF_RE = re.compile(r"GF\s+([\d.,]+)")


def find_binary(name: str) -> Optional[Path]:
    for build_dir in _BUILD_DIR_CANDIDATES:
        candidate = _REPO_ROOT / build_dir / "bin" / name
        if candidate.exists():
            return candidate
    found = shutil.which(name)
    return Path(found) if found else None


# Any run of characters that isn't alnum/'-'/'_' becomes a single '_' in the filename-safe map
# name (map paths may contain "<RTTR_RTTR>/MAPS/OTHER/..." placeholders/slashes).
_SANITIZE_RE = re.compile(r"[^A-Za-z0-9_-]+")


def sanitize_map_name(map_path: str) -> str:
    """Turn a (possibly placeholder-prefixed) map path into a short, filename-safe stem."""
    stem = Path(map_path).stem
    return _SANITIZE_RE.sub("_", stem).strip("_") or "map"


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--beowulf-battle", type=Path, default=None,
                         help="Path to the beowulf-battle binary (auto-detected under "
                              "build_Release/build/build_Debug if omitted)")
    parser.add_argument("--map", action="append", default=None,
                         help=f"Map to play on, repeatable for multiple maps (default: {DEFAULT_MAP}). Every "
                              "combination of --map/--players/--objective/--max-gf forms one axis; --count "
                              "replays are generated per combination. --players/--max-gf/--objective apply "
                              "to every --map given, so only combine maps that support the same player "
                              "count(s).")
    parser.add_argument("--ai", action="append", default=None,
                         help="Pool of AI player types to cycle through when filling a game's player slots, "
                              "repeatable (aijh|dummy). Default: ['aijh'] (i.e. every player is 'aijh').")
    parser.add_argument("--players", action="append", type=int, default=None,
                         help="Number of players/AI slots per game, repeatable for multiple player counts "
                              "(default: 2)")
    parser.add_argument("--count", type=int, default=20,
                         help="Number of games/replays to generate per map/players/objective/max-gf "
                              "combination (default: 20)")
    parser.add_argument("--out-dir", type=Path,
                         default=Path(__file__).resolve().parents[1] / ".tmp" / "replays",
                         help="Directory to write replay files to (default: extras/beowulf/.tmp/replays)")
    parser.add_argument("--max-gf", action="append", type=int, default=None,
                         help="Maximum number of game frames per game, repeatable for multiple limits "
                              "(default: 50000)")
    parser.add_argument("--objective", action="append", choices=["domination", "conquer"], default=None,
                         help="Game objective, repeatable for multiple objectives (default: conquer)")
    parser.add_argument("--seed-start", type=int, default=None,
                         help="If set, use deterministic, incrementing seeds (seed-start + game index) "
                              "instead of random seeds, for reproducibility")
    parser.add_argument("--skip-existing", action="store_true",
                         help="Skip games whose replay file already exists")
    parser.add_argument("--jobs", "-j", type=int, default=os.cpu_count() or 1,
                         help="Number of games to run in parallel (default: number of CPU cores). "
                              "beowulf-battle itself is single-threaded per game, so running several games "
                              "concurrently makes full use of multi-core machines.")
    return parser.parse_args()


def replay_done_marker(replay_path: Path) -> Path:
    return replay_path.parent / ".done" / (replay_path.stem + ".done")


def replay_is_complete(replay_path: Path) -> bool:
    """A replay is written while the game runs, so after a stop/power-off a partial one exists.
    Finished games get a marker in <out-dir>/.done/ (see adopt_legacy_replays())."""
    return replay_path.exists() and replay_done_marker(replay_path).exists()


def adopt_legacy_replays(out_dir: Path) -> None:
    """Replay directories from before the .done/ markers existed: treat their replays as finished
    once, then create .done/ so later interrupted games are detected."""
    marker_dir = out_dir / ".done"
    if marker_dir.is_dir():
        return
    marker_dir.mkdir(parents=True)
    for replay in out_dir.glob("*.replay"):
        replay_done_marker(replay).touch()


def run_game(slot_pool: "queue.Queue[int]", ui: ProgressUI, beowulf_battle: Path, cmd: list, replay_path: Path,
             max_gf: int) -> int:
    """Run a single beowulf-battle game in a free worker slot, streaming its output line-by-line to
    update that slot's progress bar (parsed from beowulf-battle's own live progress table) and to a
    per-game log file (full console output can't be shown directly since several games run in
    parallel)."""
    slot = slot_pool.get()
    log_path = replay_path.with_suffix(".log")
    try:
        ui.start_slot(slot, replay_path.name)
        with open(log_path, "w") as log_file, subprocess.Popen(
            cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", bufsize=1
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
        print(f"error: beowulf-battle exited with code {returncode} for {replay_path.name} (see {log_path})",
              file=sys.stderr)
    return returncode


def main() -> int:
    args = parse_args()

    beowulf_battle = args.beowulf_battle or find_binary("beowulf-battle")
    if beowulf_battle is None or not beowulf_battle.exists():
        print("error: could not find the 'beowulf-battle' binary. Build it first "
              "(cmake --build <builddir> --target beowulf-battle) or pass --beowulf-battle <path>.", file=sys.stderr)
        return 1

    ai_pool = args.ai or ["aijh"]
    maps = args.map or [DEFAULT_MAP]
    players_counts = args.players or [2]
    objectives = args.objective or ["conquer"]
    max_gfs = args.max_gf or [250000]

    out_dir = args.out_dir.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    adopt_legacy_replays(out_dir)

    combos =list(itertools.product(maps, players_counts, objectives, max_gfs))
    if len(combos) > 1:
        print(f"Generating {args.count} replay(s) each for {len(combos)} combination(s) of "
              f"map/players/objective/max-gf ({len(combos) * args.count} replay(s) total)")

    jobs = []
    game_index = 0
    for map_path, num_players, objective, max_gf in combos:
        # AI slots are filled by cycling through --ai (default: every player is 'aijh'), so a
        # single-value --ai still works unchanged for any player count.
        ais = [ai_pool[p % len(ai_pool)] for p in range(num_players)]
        map_name = sanitize_map_name(map_path)

        for i in range(args.count):
            # Key parameters (map, player count, GF limit, objective) are encoded directly in the
            # filename so replays/datasets mixing many configurations stay traceable.
            replay_path = out_dir / (
                f"{map_name}_p{num_players}_gf{max_gf}_{objective}_{i:04d}.replay"
            )
            if args.skip_existing and replay_is_complete(replay_path):
                print(f"[{game_index + 1}/{len(combos) * args.count}] Skipping existing {replay_path}")
                game_index += 1
                continue

            cmd = [str(beowulf_battle), "--map", map_path, "--objective", objective,
                   "--maxGF", str(max_gf), "--replay", str(replay_path)]
            for ai in ais:
                cmd += ["--ai", ai]
            # Always pass an explicit seed: beowulf-battle's own default (wall-clock based) risks near-duplicate
            # seeds when many games are launched in parallel within the same instant.
            seed = (args.seed_start + game_index if args.seed_start is not None
                    else random.SystemRandom().getrandbits(32))
            cmd += ["--random_init", str(seed), "--random_ai_init", str(seed)]

            jobs.append((cmd, replay_path, max_gf))
            game_index += 1

    total = len(combos) * args.count
    if not jobs:
        print(f"Nothing to do, all {total} replay(s) already exist in {out_dir}")
        return 0

    num_workers = max(1, min(args.jobs, len(jobs)))
    print(f"Running {len(jobs)} game(s) using up to {num_workers} parallel worker(s) "
          f"(binary: {beowulf_battle}) ...")

    slot_pool: "queue.Queue[int]" = queue.Queue()
    for slot in range(num_workers):
        slot_pool.put(slot)

    ui = ProgressUI(num_slots=num_workers, total_jobs=len(jobs))

    failed = 0

    def work() -> None:
        nonlocal failed
        with ThreadPoolExecutor(max_workers=num_workers) as executor:
            def play_and_mark(cmd: list, replay_path: Path, job_max_gf: int) -> int:
                rc = run_game(slot_pool, ui, beowulf_battle, cmd, replay_path, job_max_gf)
                if rc == 0:
                    marker = replay_done_marker(replay_path)
                    marker.parent.mkdir(parents=True, exist_ok=True)
                    marker.touch()
                return rc

            futures = [executor.submit(play_and_mark, cmd, replay_path, job_max_gf)
                       for cmd, replay_path, job_max_gf in jobs]
            for future in as_completed(futures):
                if future.result() != 0:
                    failed += 1

    ui.run(work)

    print(f"Done. {len(jobs) - failed}/{len(jobs)} game(s) succeeded, replays in {out_dir}")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
