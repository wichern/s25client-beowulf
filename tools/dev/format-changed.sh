#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Formats all changed (staged, unstaged and untracked) C/C++ files with clang-format v10, but only
# within the directories the CI "StyleAndFormatting" job actually checks (see
# .github/workflows/static-analysis.yml), so files outside that scope are left untouched.
#
# Usage:
#   tools/dev/format-changed.sh              # format changed files in place
#   tools/dev/format-changed.sh --check       # exit 1 if any changed file needs reformatting

set -euo pipefail
cd "$(git rev-parse --show-toplevel)"

SCOPE='^(extras|libs|tests|external/libendian|external/liblobby|external/libsiedler2|external/libutil|external/mygettext|external/s25edit|external/s25update)/'

mapfile -t FILES < <(
    { git diff --name-only --diff-filter=ACMR HEAD;
      git ls-files --others --exclude-standard; } |
    sort -u |
    grep -E "$SCOPE" |
    grep -E '\.(c|cc|cpp|h|hpp)$' || true
)

if [[ ${#FILES[@]} -eq 0 ]]; then
    echo "No changed C/C++ files in the formatted scope."
    exit 0
fi

if [[ "${1:-}" == "--check" ]]; then
    status=0
    for f in "${FILES[@]}"; do
        [[ -f "$f" ]] || continue
        if ! diff -q <(tools/dev/clang-format.sh "$f") "$f" >/dev/null; then
            echo "needs formatting: $f"
            status=1
        fi
    done
    exit $status
fi

existing=()
for f in "${FILES[@]}"; do
    [[ -f "$f" ]] && existing+=("$f")
done
if [[ ${#existing[@]} -gt 0 ]]; then
    tools/dev/clang-format.sh -i "${existing[@]}"
    printf 'Formatted %d file(s).\n' "${#existing[@]}"
fi
