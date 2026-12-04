#!/usr/bin/env bash
# Copyright (C) 2005 - 2025 Settlers Freaks <sf-team at siedler25.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later
#
# The frozen evaluation protocol: every model/rule change is judged with exactly this benchmark, so
# results are comparable over time and on the progress dashboard.
#
#   ./analysis/eval_protocol.sh <variant> [--quick | --long | --small] [-- <extra benchmark.py args>]
#
# e.g.
#   ./analysis/eval_protocol.sh awr_v3_bundled
#   ./analysis/eval_protocol.sh awr_v3_noguards -- --beowulf-supply-guard off --beowulf-expansion-guard off
#   ./analysis/eval_protocol.sh aijh_mirror -- --ai-a aijh
#
# Protocol (from full_training/config.sh, overridable via env like there): TRAIN_MAPS + HOLDOUT_MAPS,
# OBJECTIVE (domination), BENCH_COUNT games per map (seats alternate), BENCH_GF (100k), seeds
# BENCH_SEED + game index. Results: .tmp/eval/<variant>/<map>/ (summary.json + per-game JSONs), plus
# .tmp/eval/<variant>/variant.json (what was run). --quick: BENCH_COUNT=4, first train map only
# (smoke test; not comparable). --long: 8 games per map at 400k GF (~5.5 h game time) instead of
# 24 at 100k, for the late game and whether time-limit leads turn into wins. --small: the four
# smallest 2-player land maps (32x48 .. 96x32, SMALL_MAPS) instead of TRAIN_MAPS + HOLDOUT_MAPS, where
# the players meet within minutes (none of the protocol maps is that small).
#
# Resumable (benchmark.py --skip-existing per map), so it's safe to run under jobs/jobs.py and to
# stop/resume at any point. Concurrency: JOBS parallel games (default: all cores). With EVAL_POOL_FILE
# set, the games are only queued there (one benchmark per line) and played later by run_pool.py in a
# pool shared with other variants -- use analysis/eval_batch.sh for that, it keeps all cores busy.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BEOWULF_DIR="$(cd "$HERE/.." && pwd)"
REPO_DIR="$(cd "$BEOWULF_DIR/../.." && pwd)"

variant="${1:?usage: eval_protocol.sh <variant> [--quick] [-- benchmark args]}"
shift
quick=0
long=0
if [[ "${1:-}" == "--quick" ]]; then quick=1; shift; fi
small=0
if [[ "${1:-}" == "--long" ]]; then long=1; shift; fi
if [[ "${1:-}" == "--small" ]]; then small=1; shift; fi
if [[ "${1:-}" == "--" ]]; then shift; fi
extra=("$@")

# shellcheck source=../full_training/config.sh
source "$BEOWULF_DIR/full_training/config.sh"
if [[ $long == 1 ]]; then
    # Long games: whether time-limit leads turn into wins, and the late game (100k GF ends ~95 % of the
    # games by the time limit). Fewer games, so a complement to the standard protocol, not a replacement.
    BENCH_COUNT=8
    BENCH_GF=400000
fi
if [[ $small == 1 ]]; then
    TRAIN_MAPS=(
        "<RTTR_RTTR>/MAPS/NEW/TueranTuer.SWD"
        "<RTTR_RTTR>/MAPS/OTHER/Iceland1.swd"
        "<RTTR_RTTR>/MAPS/OTHER/ZIMA.SWD"
        "<RTTR_RTTR>/MAPS/OTHER/Feuertaufe.swd"
    )
    HOLDOUT_MAPS=()
fi
if [[ $quick == 1 ]]; then
    BENCH_COUNT=4
    TRAIN_MAPS=("${TRAIN_MAPS[0]}")
    HOLDOUT_MAPS=()
fi

out="$BEOWULF_DIR/.tmp/eval/$variant"
mkdir -p "$out"
python3 - "$out/variant.json" "$variant" "$quick" "$OBJECTIVE" "$BENCH_COUNT" "$BENCH_GF" "$BENCH_SEED" \
    "$(git -C "$REPO_DIR" rev-parse --short HEAD)" "${#TRAIN_MAPS[@]}" "${TRAIN_MAPS[@]}" \
    "${HOLDOUT_MAPS[@]}" -- "${extra[@]}" <<'EOF'
import json, os, sys
from datetime import datetime, timezone
a = sys.argv[1:]
path, variant, quick, objective, count, gf, seed, commit, n_train = a[:9]
rest = a[9:]
split = rest.index("--")
maps, extra = rest[:split], rest[split + 1:]
n_train = int(n_train)
data = {"variant": variant, "quick": quick == "1", "objective": objective, "count": int(count),
        "max_gf": int(gf), "seed_start": int(seed), "commit": commit,
        "train_maps": maps[:n_train], "holdout_maps": maps[n_train:], "benchmark_args": extra,
        "started": datetime.now(timezone.utc).isoformat(timespec="seconds")}
old = {}
if os.path.exists(path):
    with open(path) as f:
        old = json.load(f)
    data["started"] = old.get("started", data["started"])
tmp = path + ".tmp"
with open(tmp, "w") as f:
    json.dump(data, f, indent=2)
os.replace(tmp, path)
EOF

cd "$BEOWULF_DIR"
for map in "${TRAIN_MAPS[@]}" "${HOLDOUT_MAPS[@]}"; do
    name="$(basename "$map")"
    name="${name%.*}"
    bench_args=(--beowulf-battle "$BUILD_DIR/bin/beowulf-battle" --map "$map" \
        --objective "$OBJECTIVE" --count "$BENCH_COUNT" --max-gf "$BENCH_GF" --seed-start "$BENCH_SEED" \
        --jobs "$JOBS" --skip-existing --out-dir "$out/$name" "${extra[@]}")
    if [[ -n "${EVAL_POOL_FILE:-}" ]]; then
        python3 -c 'import json, sys; print(json.dumps(sys.argv[1:]))' "${bench_args[@]}" >> "$EVAL_POOL_FILE"
        continue
    fi
    echo "=== [$(date +%T)] $variant: $name"
    ./analysis/benchmark.py "${bench_args[@]}"
done
if [[ -n "${EVAL_POOL_FILE:-}" ]]; then
    echo "=== $variant: queued in $EVAL_POOL_FILE"
    exit 0
fi
echo "=== [$(date +%T)] $variant: done"
