#!/usr/bin/env python3
"""Check that AIJH behaves bit-identically in two builds (e.g. upstream vs. this branch).

Beowulf is built on AIJH's decision points (AIJH::AIPlayerJH's virtual methods), and plain AIJH must not
change because of that. This plays the same AIJH-vs-AIJH games with two ai-battle binaries and compares:
- the replays (AI commands of every GF) after decompressing them and removing the embedded map path,
  which differs between checkouts,
- the final savegames (complete game state) apart from the header (build revision, timestamp).

    ./analysis/check_aijh_identity.py --reference ../../../s25client-upstream/build_Release/bin/ai-battle \\
        --candidate ../../build_Release/bin/ai-battle

Build the reference from upstream/master, e.g. in a git worktree; set -DRTTR_REVISION=<hash> when
configuring it, since CMake's git revision detection fails in worktrees. Exit code 0 = identical.
Standard library only.
"""
from __future__ import annotations

import argparse
import bz2
import os
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

MAPS = ["Bergruft.swd", "Yy.swd", "DUELL.SWD", "Suempfe.swd"]
SAVE_HEADER_BYTES = 64  # revision string and timestamp live in the first bytes of the savegame header


def play(binary: Path, map_name: str, seed: int, max_gf: int, out: Path) -> tuple[Path, Path]:
    replay, save = out.with_suffix(".rpl"), out.with_suffix(".sav")
    subprocess.run([str(binary), "--map", f"<RTTR_RTTR>/MAPS/OTHER/{map_name}", "--ai", "aijh", "--ai", "aijh",
                    "--objective", "domination", "--maxGF", str(max_gf), "--random_init", str(seed),
                    "--random_ai_init", str(seed), "--replay", str(replay), "--save", str(save)],
                   cwd=binary.parent, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
    return replay, save


def replay_payload(path: Path, map_name: str) -> bytes:
    """The decompressed replay without the embedded map path (a 4-byte length-prefixed string that ends
    with the map file name; it differs between checkouts)."""
    data = path.read_bytes()
    payload = bz2.decompress(data[data.index(b"BZh9"):])
    end = payload.find(b"/MAPS/OTHER/" + map_name.encode())
    if end < 0:
        raise ValueError(f"{path}: map path not found")
    end += len(b"/MAPS/OTHER/" + map_name.encode())
    for start in range(end - 1, max(4, end - 4096), -1):
        n = struct.unpack_from("<I", payload, start - 4)[0]
        if n in (end - start, end - start + 1):  # with or without the terminating NUL
            return payload[:start - 4] + payload[start + n:]
    raise ValueError(f"{path}: length prefix of the map path not found")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--reference", type=Path, required=True, help="ai-battle built from upstream")
    ap.add_argument("--candidate", type=Path, required=True, help="ai-battle built from this branch")
    ap.add_argument("--seeds", type=int, nargs="+", default=[11, 22, 33])
    ap.add_argument("--max-gf", type=int, default=100000)
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 1)
    args = ap.parse_args()

    with tempfile.TemporaryDirectory() as tmp:
        games = [(m, s) for m in MAPS for s in args.seeds]
        tasks = [(b, tag, m, s) for m, s in games for tag, b in (("ref", args.reference), ("cand", args.candidate))]
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            results = list(pool.map(lambda t: play(t[0].resolve(), t[2], t[3], args.max_gf,
                                                   Path(tmp) / f"{t[1]}-{Path(t[2]).stem}-{t[3]}"), tasks))
        ok = True
        for k, (m, s) in enumerate(games):
            (r1, s1), (r2, s2) = results[2 * k], results[2 * k + 1]
            same_replay = replay_payload(r1, m) == replay_payload(r2, m)
            sav1, sav2 = s1.read_bytes(), s2.read_bytes()
            same_save = len(sav1) == len(sav2) and sav1[SAVE_HEADER_BYTES:] == sav2[SAVE_HEADER_BYTES:]
            ok &= same_replay and same_save
            print(f"{m:14s} seed {s:3d}: commands identical={same_replay}, final state identical={same_save}")
    print("AIJH is bit-identical" if ok else "AIJH DIFFERS")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
