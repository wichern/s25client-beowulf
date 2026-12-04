#!/usr/bin/env python3
# Copyright (C) 2005 - 2026 Settlers Freaks <sf-team at siedler25.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later
"""Convert a Beowulf replay so an upstream RTTR client (without Beowulf) can play it.

A replay stores the players' AI type; upstream doesn't know AI::Type::Beowulf and refuses the file.
Replays only contain the game commands (the AIs don't run during playback), so the type is just a
label: this rewrites Beowulf (2) to Default (1) in the player data of a copy. The player name
("Beowulf 0") stays. The game logic of upstream must match the branch's, otherwise the playback
desyncs (the branch only adds notifications to the engine).

    ./tools/replay_for_upstream.py <in.replay | noteworthy entry name> <out.rpl>
"""
import bz2
import struct
import sys
from pathlib import Path

BEOWULF_DIR = Path(__file__).resolve().parents[1]
AI_STATE, TYPE_DEFAULT, TYPE_BEOWULF = 3, 1, 2


def convert(data: bytes) -> bytes:
    start = data.index(b"BZh")
    flag_pos = start - 9
    if data[flag_pos] != 1:
        raise ValueError("replay is not compressed (unexpected layout)")
    uncompressed_size, compressed_size = struct.unpack("<II", data[flag_pos + 1:start])
    if start + compressed_size != len(data):
        raise ValueError("unexpected replay layout (size mismatch)")
    body = bytearray(bz2.decompress(data[start:]))
    if len(body) != uncompressed_size:
        raise ValueError("unexpected uncompressed size")
    # Player data: uint32 serializer length, uint8 player count, then per player
    # state (uint8), [AI: type (uint8), level (uint8)], name (uint32 big-endian length + bytes), ...
    pos = 4
    count = body[pos]
    pos += 1
    changed = 0
    for _ in range(count):
        state = body[pos]
        pos += 1
        if state == 0:  # Free: light data stops here
            continue
        if state == AI_STATE:
            if body[pos] == TYPE_BEOWULF:
                body[pos] = TYPE_DEFAULT
                changed += 1
            pos += 2
        name_len = struct.unpack(">I", body[pos:pos + 4])[0]
        pos += 4 + name_len + 4 + 1 + 4 + 1  # name, portrait, nation, color, team
    if not changed:
        print("note: no Beowulf player found, copying unchanged", file=sys.stderr)
    packed = bz2.compress(bytes(body), 9)
    return data[:flag_pos + 1] + struct.pack("<II", len(body), len(packed)) + packed


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    src = Path(sys.argv[1])
    if not src.is_file():
        src = BEOWULF_DIR / ".tmp" / "noteworthy" / sys.argv[1] / "game.replay"
    out = Path(sys.argv[2])
    out.write_bytes(convert(src.read_bytes()))
    print(f"{src} -> {out}")


if __name__ == "__main__":
    main()
