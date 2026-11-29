#!/usr/bin/env bash
# Copyright (C) 2005 - 2025 Settlers Freaks <sf-team at siedler25.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Watch a replay in the game client (WSLg window), e.g. one prepared by analysis/make_replay.py:
#
#   ./tools/view_replay.sh .tmp/noteworthy/<entry>/game.replay
#   ./tools/view_replay.sh <entry-name>          # looks in .tmp/noteworthy/<entry-name>/game.replay
#
# Needs the original Settlers II data (DATA/ and GFX/) in <build>/share/s25rttr/S2; set S2_DIR to an
# installation once and the links are created automatically (default: /mnt/d/s25rttr_20250122).
# Starts the client detached, so the command returns immediately. Under WSLg the X11/GLX path fails
# (GLXBadContextTag), so SDL is told to use Wayland.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BEOWULF_DIR="$(cd "$HERE/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$BEOWULF_DIR/../../build_Release}"
S2_DIR="${S2_DIR:-/mnt/d/s25rttr_20250122}"

replay="${1:?usage: view_replay.sh <replay file | noteworthy entry name>}"
if [[ ! -f "$replay" && -f "$BEOWULF_DIR/.tmp/noteworthy/$replay/game.replay" ]]; then
    replay="$BEOWULF_DIR/.tmp/noteworthy/$replay/game.replay"
fi
[[ -f "$replay" ]] || { echo "no such replay: $replay" >&2; exit 1; }
replay="$(cd "$(dirname "$replay")" && pwd)/$(basename "$replay")"

s2="$BUILD_DIR/share/s25rttr/S2"
mkdir -p "$s2"
for d in DATA GFX; do
    if [[ ! -e "$s2/$d" ]]; then
        [[ -d "$S2_DIR/$d" ]] || { echo "Settlers II data not found: $S2_DIR/$d (set S2_DIR)" >&2; exit 1; }
        ln -s "$S2_DIR/$d" "$s2/$d"
    fi
done
[[ -x "$BUILD_DIR/bin/s25client" ]] || { echo "build the client first: cmake --build $BUILD_DIR --target s25client" >&2; exit 1; }

notes="$(dirname "$replay")/NOTES.md"
[[ -f "$notes" ]] && sed -n '1,/^## /p' "$notes" | head -20
cd "$BUILD_DIR/bin"
SDL_VIDEODRIVER="${SDL_VIDEODRIVER:-wayland}" setsid nohup ./s25client "$replay" >/dev/null 2>&1 &
echo "s25client started (pid $!) with $replay"
