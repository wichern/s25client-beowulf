#!/usr/bin/env bash
# Copyright (C) 2005 - 2025 Settlers Freaks <sf-team at siedler25.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later
#
# One-time setup of a fresh checkout for full_training/run.sh: submodules, Release build of the
# training binaries + s25py, uv Python environment (torch with CUDA if available), sanity checks.
#
#   INSTALL_APT=1 ./extras/beowulf/full_training/setup.sh   # also apt-get the build dependencies
#
# Original Settlers II game data is NOT needed (headless games only use the RTTR maps/data).
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$HERE/../../.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$REPO_DIR/build_Release}"
JOBS="${JOBS:-$(nproc)}"

if [[ "${INSTALL_APT:-0}" == 1 ]]; then
    sudo apt-get update
    sudo apt-get install -y --no-install-recommends build-essential cmake git curl python3-dev \
        libboost-all-dev libsdl2-dev libsdl2-mixer-dev libcurl4-openssl-dev libbz2-dev \
        libminiupnpc-dev liblua5.2-dev gettext
fi
if ! command -v uv >/dev/null; then
    echo "Installing uv (Python package/runner used by all training scripts) ..."
    curl -LsSf https://astral.sh/uv/install.sh | sh
    export PATH="$HOME/.local/bin:$PATH"
fi
command -v python3-config >/dev/null || { echo "python3-config missing (install python3-dev)"; exit 1; }

cd "$REPO_DIR"
git submodule update --init --recursive

# s25py is built for the interpreter python3-config belongs to; the training scripts must run on
# the very same Python (uv picks it via UV_PYTHON, see env.sh).
if [[ ! -f "$BUILD_DIR/CMakeCache.txt" ]]; then
    cmake -S "$REPO_DIR" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release -DRTTR_ENABLE_WERROR=OFF \
        -DRTTR_BUILD_UPDATER=OFF -DBUILD_TESTING=OFF
fi
cmake --build "$BUILD_DIR" --target beowulf-battle replay-data-extraction s25py -j "$JOBS"
# The binaries look for maps/game data in <build>/share/s25rttr/RTTR, which only `cmake --install`
# populates -- link the source data instead.
if [[ ! -e "$BUILD_DIR/share/s25rttr/RTTR" ]]; then
    mkdir -p "$BUILD_DIR/share/s25rttr"
    ln -s "$REPO_DIR/data/RTTR" "$BUILD_DIR/share/s25rttr/RTTR"
fi

source "$HERE/env.sh"
echo "Python for training scripts: $UV_PYTHON"
ls "$BUILD_DIR"/lib/s25py*.so

cd "$REPO_DIR/extras/beowulf"
# Warm uv's script environments (downloads torch once) and check CUDA + s25py.
./train_buildorder.py --help >/dev/null
./data/generate_replays.py --help >/dev/null
uv run --script train_ppo.py --help >/dev/null
uv run --with numpy --with torch python - <<EOF
import sys, torch
sys.path.insert(0, "$BUILD_DIR/lib")
print("python", sys.version.split()[0], "| torch", torch.__version__, "| cuda available:", torch.cuda.is_available(),
      "|", torch.cuda.get_device_name(0) if torch.cuda.is_available() else "-")
import s25py
assert hasattr(s25py, "GameEnvironment"), f"wrong s25py module: {s25py}"
print("s25py OK:", s25py.__file__)
EOF
# Headless game smoke test.
"$BUILD_DIR/bin/beowulf-battle" --map "<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd" --ai beowulf --ai aijh \
    --objective conquer --maxGF 2000 --random_init 1 --random_ai_init 1 >/dev/null
echo "Setup OK. Next: ./extras/beowulf/full_training/run.sh --quick smoke   (then a real run)"
