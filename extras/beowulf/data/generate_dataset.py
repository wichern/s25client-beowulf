#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.9"
# dependencies = [
#     "textual>=0.60",
# ]
# ///
"""Generate build-location training data (via `replay-data-extraction`) from all replays in a directory.

Runs `replay-data-extraction <replay>` once for every replay file found in --replay-dir (e.g. produced by
generate_replays.py), in parallel (one per CPU core by default). Each invocation writes a
`<replay-basename>.npz` / `.json` dataset file into `build_location_dataset/` and
`build_order_dataset/` under --out-dir (default: extras/beowulf/.tmp/, see
extras/beowulf/AGENTS.md for details on the dataset format and how to train on it afterwards).
Since several replay-data-extraction processes can't share a single live progress display, this script shows
an htop-style overview instead: one progress bar per worker slot (parsed from replay-data-extraction's own
live percentage) plus one overall progress bar (replays completed/total). Each replay's full
replay-data-extraction output is written to a log file next to it.

Example:
    ./data/generate_dataset.py replays
"""
from __future__ import annotations

import argparse
import os
import queue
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

_REPO_ROOT = Path(__file__).resolve().parents[3]
_BUILD_DIR_CANDIDATES = ["build_Release", "build", "build_Debug"]

# Matches the "<gf> │ <percent>%" columns of replay-data-extraction's live progress table, e.g. "12,345 │  42.0% │".
_PERCENT_RE = re.compile(r"(\d+(?:\.\d+)?)\s*%")


def find_binary(name: str) -> Optional[Path]:
    for build_dir in _BUILD_DIR_CANDIDATES:
        candidate = _REPO_ROOT / build_dir / "bin" / name
        if candidate.exists():
            return candidate
    found = shutil.which(name)
    return Path(found) if found else None


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("replay_dir", type=Path,
                         help="Directory containing *.replay files (e.g. produced by generate_replays.py)")
    parser.add_argument("--replay-data-extraction", type=Path, default=None,
                         help="Path to the replay-data-extraction binary (auto-detected under "
                              "build_Release/build/build_Debug if omitted)")
    parser.add_argument("--feature-version", type=int, default=5,
                        help="Observation layout passed to replay-data-extraction (5 or 6, default: 5)")
    parser.add_argument("--pattern", default="*.replay", help="Glob pattern for replay files (default: *.replay)")
    parser.add_argument("--skip-existing", action="store_true",
                         help="Resume: skip replays that were already extracted successfully into --out-dir "
                              "(marker files in <out-dir>/.extracted/)")
    parser.add_argument("--jobs", "-j", type=int, default=os.cpu_count() or 1,
                         help="Number of replays to process in parallel (default: number of CPU cores). "
                              "replay-data-extraction itself is single-threaded per replay, so running several "
                              "concurrently makes full use of multi-core machines.")
    parser.add_argument("--out-dir", type=Path, default=Path(__file__).resolve().parents[1] / ".tmp",
                         help="Directory replay-data-extraction runs in, so build_location_dataset/ and "
                              "build_order_dataset/ are created under it (default: extras/beowulf/.tmp)")
    return parser.parse_args()


def run_replay(slot_pool: "queue.Queue[int]", ui: ProgressUI, extractor_bin: Path, replay: Path, out_dir: Path,
               feature_version: int = 5) -> int:
    """Process a single replay in a free worker slot, streaming replay-data-extraction's output line-by-line to
    update that slot's progress bar (parsed from the percentage replay-data-extraction already prints) and to a
    per-replay log file (full console output can't be shown directly since several replays are
    processed in parallel)."""
    slot = slot_pool.get()
    log_path = replay.parent / (replay.stem + ".dataset.log")
    try:
        ui.start_slot(slot, replay.name)
        with open(log_path, "w") as log_file, subprocess.Popen(
            [str(extractor_bin), str(replay), "--out-dir", str(out_dir), "--feature-version", str(feature_version)],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", bufsize=1
        ) as proc:
            for line in proc.stdout:
                log_file.write(line)
                match = _PERCENT_RE.search(line)
                if match:
                    ui.update_slot(slot, float(match.group(1)) / 100.0)
            returncode = proc.wait()
    finally:
        slot_pool.put(slot)

    ui.finish_slot(slot, returncode == 0)
    if returncode != 0:
        print(f"error: replay-data-extraction exited with code {returncode} for {replay.name} (see {log_path})",
              file=sys.stderr)
    else:
        # Completion marker for --skip-existing: the .npz files are written incrementally, so their
        # mere existence doesn't prove the extraction finished (e.g. after a power cut).
        marker = done_marker(out_dir, replay)
        marker.parent.mkdir(parents=True, exist_ok=True)
        marker.touch()
    return returncode


def done_marker(out_dir: Path, replay: Path) -> Path:
    return out_dir / ".extracted" / (replay.stem + ".done")


def main() -> int:
    args = parse_args()

    extractor_bin = args.replay_data_extraction or find_binary("replay-data-extraction")
    if extractor_bin is None or not extractor_bin.exists():
        print("error: could not find the 'replay-data-extraction' binary. Build it first "
              "(cmake --build <builddir> --target replay-data-extraction) or pass --replay-data-extraction <path>.", file=sys.stderr)
        return 1

    if not args.replay_dir.is_dir():
        print(f"error: {args.replay_dir} is not a directory", file=sys.stderr)
        return 1

    replays = sorted(p.resolve() for p in args.replay_dir.glob(args.pattern))
    if not replays:
        print(f"error: no files matching '{args.pattern}' found in {args.replay_dir}", file=sys.stderr)
        return 1

    args.out_dir.mkdir(parents=True, exist_ok=True)

    if args.skip_existing:
        todo = [r for r in replays if not done_marker(args.out_dir, r).exists()]
        if len(todo) < len(replays):
            print(f"Skipping {len(replays) - len(todo)} already extracted replay(s)")
        replays = todo
        if not replays:
            print("Nothing to do")
            return 0

    num_workers = max(1, min(args.jobs, len(replays)))
    print(f"Processing {len(replays)} replay(s) using up to {num_workers} parallel worker(s) "
          f"(binary: {extractor_bin}, out-dir: {args.out_dir}) ...")

    slot_pool: "queue.Queue[int]" = queue.Queue()
    for slot in range(num_workers):
        slot_pool.put(slot)

    ui = ProgressUI(num_slots=num_workers, total_jobs=len(replays))

    failures = []

    def work() -> None:
        with ThreadPoolExecutor(max_workers=num_workers) as executor:
            futures = {executor.submit(run_replay, slot_pool, ui, extractor_bin, replay, args.out_dir,
                                       args.feature_version): replay
                       for replay in replays}
            for future in as_completed(futures):
                if future.result() != 0:
                    failures.append(futures[future])

    ui.run(work)

    succeeded = len(replays) - len(failures)
    print(f"Done. Processed {succeeded}/{len(replays)} replay(s) successfully.")
    if failures:
        print("Failed replays: " + ", ".join(str(f) for f in failures), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
