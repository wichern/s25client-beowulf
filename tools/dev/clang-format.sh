#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Runs clang-format v10 (the version enforced by .github/workflows/static-analysis.yml) on the
# given files, regardless of what is or isn't on PATH.
#
# Usage:
#   tools/dev/clang-format.sh -i path/to/file.cpp [more files...]   # format in place
#   tools/dev/clang-format.sh --dry-run path/to/file.cpp            # check only, no changes
#
# Resolution order for the clang-format v10 binary:
#   1. $CLANG_FORMAT_BIN if set
#   2. clang-format-10 / clang-format on PATH, if it reports version 10
#   3. ~/.local/bin/clang-format, if it reports version 10 (installed by this script via pip)
#   4. `pip install --user clang-format==10.0.1` (portable prebuilt wheel), then use that
#
# Rationale for pip: apt's clang-format-10 package needs sudo / matching distro, and hunting for a
# stray v10 binary from an unrelated toolchain (e.g. an NDK) is fragile. The `clang-format` PyPI
# wheel bundles the real LLVM binary for the pinned version and installs without root.

set -euo pipefail

is_v10() {
    "$1" --version 2>/dev/null | grep -q 'version 10\.'
}

find_binary() {
    if [[ -n "${CLANG_FORMAT_BIN:-}" ]] && is_v10 "$CLANG_FORMAT_BIN"; then
        echo "$CLANG_FORMAT_BIN"
        return 0
    fi
    for candidate in clang-format-10 clang-format; do
        if command -v "$candidate" >/dev/null 2>&1 && is_v10 "$candidate"; then
            command -v "$candidate"
            return 0
        fi
    done
    if [[ -x "$HOME/.local/bin/clang-format" ]] && is_v10 "$HOME/.local/bin/clang-format"; then
        echo "$HOME/.local/bin/clang-format"
        return 0
    fi
    return 1
}

BIN="$(find_binary || true)"
if [[ -z "$BIN" ]]; then
    echo "clang-format v10 not found, installing via pip (--user)..." >&2
    pip install --user 'clang-format==10.0.1' >&2
    BIN="$HOME/.local/bin/clang-format"
    if ! is_v10 "$BIN"; then
        echo "error: installed clang-format at $BIN is not v10" >&2
        exit 1
    fi
fi

exec "$BIN" "$@"
