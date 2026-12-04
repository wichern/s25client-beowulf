#!/usr/bin/env bash
# Copyright (C) 2005 - 2026 Settlers Freaks <sf-team at siedler25.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Run several eval_protocol.sh evaluations as one batch: all their games go into one shared pool
# (analysis/run_pool.py), longest first, so all JOBS cores stay busy instead of waiting map by map
# for the slowest game. Results are the same as with separate eval_protocol.sh calls.
#
#   ./analysis/eval_batch.sh <batch name> <<'EOF'
#   long_supply4 --long -- --beowulf-supply-model /path/supply_model.bin
#   BENCH_SEED=7000 long_s7_supply4 --long -- --beowulf-supply-model /path/supply_model.bin
#   supply4_beowulf -- --beowulf-supply-model /path/supply_model.bin
#   EOF
#
# One evaluation per line: optional VAR=value environment assignments (e.g. BENCH_SEED), then the
# eval_protocol.sh arguments. Arguments are split at whitespace (no quoting, no paths with spaces).
# Resumable: the queue is rebuilt on every run and finished games are skipped.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BEOWULF_DIR="$(cd "$HERE/.." && pwd)"

batch="${1:?usage: eval_batch.sh <batch name> < evaluations (one per line)}"
dir="$BEOWULF_DIR/.tmp/eval_batches"
mkdir -p "$dir"
pool_file="$dir/$batch.jsonl"
: > "$pool_file"

cd "$BEOWULF_DIR"
while read -r -a words; do
    [[ ${#words[@]} -eq 0 || "${words[0]}" == \#* ]] && continue
    envs=()
    while [[ ${#words[@]} -gt 0 && "${words[0]}" =~ ^[A-Z_][A-Z0-9_]*= ]]; do
        envs+=("${words[0]}")
        words=("${words[@]:1}")
    done
    env "${envs[@]}" EVAL_POOL_FILE="$pool_file" ./analysis/eval_protocol.sh "${words[@]}"
done

echo "=== [$(date +%T)] batch $batch: $(wc -l < "$pool_file") benchmark(s)"
./analysis/run_pool.py "$pool_file"
echo "=== [$(date +%T)] batch $batch: done"
