#!/usr/bin/env bash
# Copyright (C) 2005 - 2025 Settlers Freaks <sf-team at siedler25.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Full multi-map Beowulf training pipeline: IL (ch. 1) -> exploration + AWR (ch. 2) -> PPO (ch. 3),
# with real-runtime benchmarks vs. AIJH of every stage on training *and* held-out maps, a report and
# a log bundle for later analysis. Run full_training/setup.sh once first.
#
#   ./extras/beowulf/full_training/run.sh [--quick] [RUN_NAME]
#
# Everything goes to extras/beowulf/.tmp/full/<RUN_NAME>/ (default name: date-time). The run is
# resumable: re-running with the same RUN_NAME skips finished stages (markers in .done/) and resumes
# PPO from its last checkpoint. Delete .done/<stage> to redo a stage. --quick = tiny smoke test.
# Configuration: full_training/config.sh (all values overridable by environment variables).
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BEOWULF_DIR="$(cd "$HERE/.." && pwd)"
REPO_DIR="$(cd "$HERE/../../.." && pwd)"

QUICK=0
RUN_NAME=""
for arg in "$@"; do
    case "$arg" in
        --quick) QUICK=1 ;;
        -h|--help) sed -n '2,15p' "$0"; exit 0 ;;
        -*) echo "unknown option $arg" >&2; exit 1 ;;
        *) RUN_NAME="$arg" ;;
    esac
done
RUN_NAME="${RUN_NAME:-$(date +%Y%m%d-%H%M%S)}"

if [[ $QUICK == 1 ]]; then
    : "${BENCH_COUNT:=2}" "${BENCH_GF:=20000}"
    : "${REPLAY_COUNT:=2}" "${REPLAY_GFS:=30000}" "${IL_EPOCHS:=2}"
    : "${EXPLORE_COUNT:=2}" "${EXPLORE_GF:=30000}" "${AWR_EPOCHS:=2}"
    : "${PPO_ITERATIONS:=2}" "${PPO_EPISODES:=4}" "${PPO_MAX_GF:=20000}" "${PPO_EVAL_EVERY:=2}"
    : "${PPO_EVAL_EPISODES:=2}" "${PPO_EXPORT_EVERY:=1}"
fi
# Environment variables can't hold arrays: accept space-separated map lists.
[[ -n "${TRAIN_MAPS:-}" && "$(declare -p TRAIN_MAPS)" != "declare -a"* ]] && read -ra TRAIN_MAPS <<< "$TRAIN_MAPS"
[[ -n "${HOLDOUT_MAPS:-}" && "$(declare -p HOLDOUT_MAPS)" != "declare -a"* ]] && read -ra HOLDOUT_MAPS <<< "$HOLDOUT_MAPS"
# shellcheck source=config.sh
source "$HERE/config.sh"
if [[ -n "${CONFIG:-}" ]]; then
    # shellcheck disable=SC1090
    source "$CONFIG"
fi
if [[ $QUICK == 1 ]]; then
    TRAIN_MAPS=("${TRAIN_MAPS[@]:0:2}")
    HOLDOUT_MAPS=("${HOLDOUT_MAPS[@]:0:1}")
fi
source "$HERE/env.sh"

RUN="$BEOWULF_DIR/.tmp/full/$RUN_NAME"
mkdir -p "$RUN/logs" "$RUN/.done" "$RUN/models" "$RUN/bench" "$RUN/replays" "$RUN/datasets"
# Two drivers on the same run directory overwrite each other's benchmarks/models (happened in run1).
exec 9> "$RUN/.lock"
if ! flock -n 9; then
    echo "error: another run.sh is already working on $RUN (lock $RUN/.lock)" >&2
    exit 1
fi
cd "$BEOWULF_DIR"
DEVICE_ARGS=()
[[ "$DEVICE" != auto ]] && DEVICE_ARGS=(--device "$DEVICE")

echo "Run directory: $RUN"
echo "Log of this driver: $RUN/logs/run.log"
exec > >(tee -a "$RUN/logs/run.log") 2>&1

# --- helpers ---------------------------------------------------------------------------------------
label() { local b; b="$(basename "$1")"; echo "${b%.*}"; }
train_maps() { cat "$RUN/maps_train.txt"; }
all_maps() { cat "$RUN/maps_train.txt" "$RUN/maps_holdout.txt"; }

# stage NAME CMD...: run once, log to logs/NAME.log, record status/duration in stages.tsv.
stage() {
    local name="$1"; shift
    if [[ -f "$RUN/.done/$name" ]]; then
        echo "=== [$(date +%T)] $name: already done, skipping"
        return 0
    fi
    echo "=== [$(date +%T)] $name: started (log: logs/$name.log)"
    local start rc
    start=$(date +%s)
    set +e
    echo "##### $(date -Is) $name" >> "$RUN/logs/$name.log"
    ( set -euo pipefail; "$@" ) >> "$RUN/logs/$name.log" 2>&1
    rc=$?
    set -e
    local secs=$(( $(date +%s) - start ))
    if [[ $rc != 0 ]]; then
        printf '%s\tFAILED(%s)\t%s\n' "$name" "$rc" "$secs" >> "$RUN/stages.tsv"
        echo "=== [$(date +%T)] $name: FAILED with exit code $rc after ${secs}s. Last log lines:"
        tail -n 30 "$RUN/logs/$name.log"
        echo "Fix the problem and re-run: $0 $([[ $QUICK == 1 ]] && echo '--quick ')$RUN_NAME"
        exit "$rc"
    fi
    printf '%s\tok\t%s\n' "$name" "$secs" >> "$RUN/stages.tsv"
    touch "$RUN/.done/$name"
    echo "=== [$(date +%T)] $name: done in ${secs}s"
}

# Run "$@" in the background, keeping at most $1 such jobs alive.
throttle() {
    local max="$1"; shift
    while (( $(jobs -rp | wc -l) >= max )); do wait -n || true; done
    "$@" &
}

checkpoints_for() {
    local max="$1" gf out=()
    for gf in 20000 50000 100000 150000 200000; do (( gf < max )) && out+=("$gf"); done
    echo "${out[@]}" "$max"
}

# bench VARIANT [maps-file] -- [benchmark.py beowulf args]: benchmark vs. AIJH on every map, several
# maps in parallel; result dir bench/VARIANT/<map>/.
bench() {
    local variant="$1"; shift
    local per_job=$(( BENCH_COUNT < JOBS ? BENCH_COUNT : JOBS ))
    local parallel=$(( JOBS / per_job > 0 ? JOBS / per_job : 1 ))
    local map out
    mkdir -p "$RUN/bench/$variant"
    while read -r map; do
        out="$RUN/bench/$variant/$(label "$map")"
        [[ -f "$out/summary.json" ]] && continue
        echo "benchmark $variant on $(label "$map") -> $out"
        # shellcheck disable=SC2046
        throttle "$parallel" ./analysis/benchmark.py --beowulf-battle "$BUILD_DIR/bin/beowulf-battle" --map "$map" --objective "$OBJECTIVE" --count "$BENCH_COUNT" \
            --max-gf "$BENCH_GF" --seed-start "$BENCH_SEED" --jobs "$per_job" \
            --checkpoints $(checkpoints_for "$BENCH_GF") --out-dir "$out" "$@" > "$out.log" 2>&1
    done < <(all_maps)
    wait
    local missing=0
    while read -r map; do
        out="$RUN/bench/$variant/$(label "$map")"
        if [[ ! -f "$out/summary.json" ]]; then
            echo "ERROR: no summary for $variant/$(label "$map"), see $out.log"; tail -n 20 "$out.log"; missing=1
        else
            python3 -c "import json,sys; s=json.load(open(sys.argv[1])); c=s['counts']; print(f'  {sys.argv[2]:16s} score {s[\"score\"] if s[\"score\"] is not None else float(\"nan\"):.2f}  W/L/lead/behind/other {c[\"win\"]}/{c[\"loss\"]}/{c[\"timeout_lead\"]}/{c[\"timeout_behind\"]}/{c[\"other\"]}  crashed {s.get(\"crashed\", 0)}')" \
                "$out/summary.json" "$(label "$map")"
        fi
    done < <(all_maps)
    return $missing
}

model_args() { echo --beowulf-buildorder-model "$1/buildorder_model.bin" --beowulf-buildlocation-model "$1/buildlocation_model.bin"; }

# --- stages ----------------------------------------------------------------------------------------
st_env() {
    echo "date: $(date -Is)"; echo "host: $(hostname)"; echo "run: $RUN_NAME quick=$QUICK"
    echo "git: $(git -C "$REPO_DIR" rev-parse HEAD) ($(git -C "$REPO_DIR" rev-parse --abbrev-ref HEAD))"
    echo "cpu: $(nproc) x $(grep -m1 'model name' /proc/cpuinfo | cut -d: -f2 | xargs)"
    echo "mem: $(free -g | awk '/Mem:/{print $2" GB"}')"
    echo "uv: $(uv --version)  UV_PYTHON=$UV_PYTHON"
    command -v nvidia-smi >/dev/null && nvidia-smi --query-gpu=name,memory.total,driver_version --format=csv,noheader
    uv run --with torch python -c "import torch,sys; print('python', sys.version.split()[0], 'torch', torch.__version__, 'cuda', torch.cuda.is_available())"
    echo; echo "--- configuration"
    declare -p JOBS PPO_WORKERS DEVICE BUILD_DIR OBJECTIVE BENCH_COUNT BENCH_GF BENCH_SEED REPLAY_COUNT REPLAY_GFS \
        IL_EPOCHS IL_BO_HIDDEN EXPLORE_COUNT EXPLORE_GF AWR_EPOCHS METRIC_WEIGHTS PPO_METRIC_WEIGHTS PPO_ITERATIONS PPO_EPISODES \
        PPO_MAX_GF PPO_EVAL_EVERY PPO_EVAL_EPISODES PPO_EVAL_MODES PPO_EXPORT_EVERY PPO_ARGS TRAIN_MAPS HOLDOUT_MAPS
    git -C "$REPO_DIR" status --short > "$RUN/git_status.txt"
    git -C "$REPO_DIR" diff HEAD > "$RUN/git_diff.patch"
    echo; echo "uncommitted changes: $(wc -l < "$RUN/git_status.txt") files (git_status.txt, git_diff.patch)"
}

st_build() {
    cmake --build "$BUILD_DIR" --target beowulf-battle replay-data-extraction s25py -j "$JOBS"
}

# Short game per map; maps that fail are dropped (and listed in the log).
st_mapcheck() {
    mkdir -p "$RUN/mapcheck"
    local map
    for map in "${TRAIN_MAPS[@]}" "${HOLDOUT_MAPS[@]}"; do
        throttle "$JOBS" bash -c '"$1" --map "$2" --ai beowulf --ai aijh --objective "$4" --maxGF 5000 \
            --random_init 1 --random_ai_init 1 > "$3.log" 2>&1; echo $? > "$3.rc"' _ \
            "$BUILD_DIR/bin/beowulf-battle" "$map" "$RUN/mapcheck/$(label "$map")" "$OBJECTIVE"
    done
    wait
    : > "$RUN/maps_train.txt"; : > "$RUN/maps_holdout.txt"
    local list file
    for list in train holdout; do
        local -n maps="$( [[ $list == train ]] && echo TRAIN_MAPS || echo HOLDOUT_MAPS )"
        for map in "${maps[@]}"; do
            file="$RUN/mapcheck/$(label "$map")"
            if [[ "$(cat "$file.rc")" == 0 ]]; then
                echo "$map" >> "$RUN/maps_$list.txt"; echo "ok      $list $map"
            else
                echo "FAILED  $list $map (rc $(cat "$file.rc"), see mapcheck/$(label "$map").log) -> dropped"
            fi
        done
        unset -n maps
    done
    [[ -s "$RUN/maps_train.txt" ]] || { echo "no usable training map"; return 1; }
}

st_bench_bundled() { bench bundled; }

st_replays_aijh() {
    local args=() map gf
    while read -r map; do args+=(--map "$map"); done < <(train_maps)
    for gf in $REPLAY_GFS; do args+=(--max-gf "$gf"); done
    ./data/generate_replays.py --beowulf-battle "$BUILD_DIR/bin/beowulf-battle" "${args[@]}" --objective "$OBJECTIVE" --count "$REPLAY_COUNT" \
        --out-dir "$RUN/replays/aijh" --seed-start 1000 --skip-existing --jobs "$JOBS"
    ./data/generate_dataset.py --replay-data-extraction "$BUILD_DIR/bin/replay-data-extraction" "$RUN/replays/aijh" --out-dir "$RUN/datasets/aijh" --jobs "$JOBS"
}

train_il_awr() {  # train_il_awr OUT_DIR DATA_DIR [extra trainer args]
    local out="$1" data="$2"; shift 2
    mkdir -p "$out"
    # shellcheck disable=SC2086
    ./train_buildorder.py --data-dir "$data/build_order_dataset" --out "$out/buildorder_model" \
        --epochs "$1" --hidden $IL_BO_HIDDEN --no-plot "${DEVICE_ARGS[@]}" "${@:2}" \
        ${INIT:+--init-from "$INIT/buildorder_model"}
    # shellcheck disable=SC2086
    ./train_buildlocation.py --data-dir "$data/build_location_dataset" --out "$out/buildlocation_model" \
        --epochs "$1" --no-plot "${DEVICE_ARGS[@]}" "${@:2}" ${INIT:+--init-from "$INIT/buildlocation_model"}
}

st_il() { INIT="" train_il_awr "$RUN/models/il" "$RUN/datasets/aijh" "$IL_EPOCHS"; }

# Exploration games of the IL model (ch. 2 "v3" recipe): vs. AIJH at T=0.5 and self-play at T=1.0.
st_explore() {
    local per_job=$(( EXPLORE_COUNT < JOBS ? EXPLORE_COUNT : JOBS ))
    local parallel=$(( JOBS / per_job > 0 ? JOBS / per_job : 1 ))
    local map out cfg ai_b temp
    # shellcheck disable=SC2046
    for cfg in vs_aijh_T0.5 self_T1.0; do
        [[ $cfg == vs_aijh_T0.5 ]] && ai_b=aijh temp=0.5 || ai_b=beowulf temp=1.0
        while read -r map; do
            out="$RUN/explore/$cfg/$(label "$map")"
            [[ -f "$out/summary.json" ]] && continue
            mkdir -p "$RUN/explore/$cfg"
            throttle "$parallel" ./analysis/benchmark.py --beowulf-battle "$BUILD_DIR/bin/beowulf-battle" --map "$map" --objective "$OBJECTIVE" --ai-a beowulf \
                --ai-b "$ai_b" --count "$EXPLORE_COUNT" --max-gf "$EXPLORE_GF" --seed-start 20000 --jobs "$per_job" \
                --keep-replays --beowulf-temperature "$temp" $(model_args "$RUN/models/il") \
                --out-dir "$out" > "$out.log" 2>&1
        done < <(train_maps)
    done
    wait
    mkdir -p "$RUN/replays/explore"
    local n=0 r
    for r in "$RUN"/explore/*/*/*.replay; do
        ln -sf "$r" "$RUN/replays/explore/$(basename "$(dirname "$(dirname "$r")")")__$(basename "$r")"
        n=$((n + 1))
    done
    echo "$n exploration replays"
    (( n > 0 ))
    ./data/generate_dataset.py --replay-data-extraction "$BUILD_DIR/bin/replay-data-extraction" "$RUN/replays/explore" --out-dir "$RUN/datasets/explore" --jobs "$JOBS"
}

st_combine() {
    local kind src f
    for kind in build_order_dataset build_location_dataset; do
        mkdir -p "$RUN/datasets/combined/$kind"
        for src in aijh explore; do
            for f in "$RUN/datasets/$src/$kind"/*; do
                ln -sf "$f" "$RUN/datasets/combined/$kind/${src}__$(basename "$f")"
            done
        done
        echo "$kind: $(ls "$RUN/datasets/combined/$kind" | grep -c '\.npz$') episodes"
    done
}

# shellcheck disable=SC2086
st_awr() {
    INIT="$RUN/models/il" train_il_awr "$RUN/models/awr" "$RUN/datasets/combined" "$AWR_EPOCHS" \
        --weight-by awr --metric-weights $METRIC_WEIGHTS
}

st_bench_il() { bench il $(model_args "$RUN/models/il"); }
st_bench_awr() { bench awr $(model_args "$RUN/models/awr"); }

st_ppo() {
    local maps=() eval_maps=() map resume=()
    while read -r map; do maps+=("$map"); done < "$RUN/maps_train.txt"
    while read -r map; do eval_maps+=("$map"); done < <(all_maps)
    [[ -f "$RUN/ppo/checkpoint.pt" ]] && resume=(--resume "$RUN/ppo/checkpoint.pt")
    # shellcheck disable=SC2086
    ./train_ppo.py --out-dir "$RUN/ppo" --build-dir "$BUILD_DIR" \
        --init-buildorder "$RUN/models/awr/buildorder_model" \
        --init-buildlocation "$RUN/models/awr/buildlocation_model" \
        --hidden-bo $IL_BO_HIDDEN \
        --norm-data-dir "$RUN/datasets/combined/build_order_dataset" \
        --map "${maps[@]}" --eval-maps "${eval_maps[@]}" --objective "$OBJECTIVE" \
        --metric-weights $PPO_METRIC_WEIGHTS \
        --iterations "$PPO_ITERATIONS" --episodes-per-iter "$PPO_EPISODES" --workers "$PPO_WORKERS" \
        --max-gf "$PPO_MAX_GF" --export-every "$PPO_EXPORT_EVERY" \
        --eval-every "$PPO_EVAL_EVERY" --eval-episodes "$PPO_EVAL_EPISODES" --eval-modes $PPO_EVAL_MODES \
        "${DEVICE_ARGS[@]}" $PPO_ARGS "${resume[@]}"
}

st_bench_ppo() {
    local final best
    final="$(ls -d "$RUN"/ppo/iter_* | sort | tail -n1)"
    best="$(./analysis/summarize_run.py "$RUN" --best-iter || true)"
    echo "final export: $final; best runtime-eval iteration (land ratio) on train maps: ${best:-none}"
    bench ppo_final $(model_args "$final")
    if [[ -n "$best" ]]; then
        best="$RUN/ppo/$(printf 'iter_%04d' "$best")"
        if [[ -d "$best" ]]; then
            ln -sfn "../ppo/$(basename "$best")" "$RUN/models/ppo_best"
            [[ "$best" != "$final" ]] && bench ppo_best $(model_args "$best")
            bench ppo_best_T1 $(model_args "$best") --beowulf-temperature 1.0
        else
            echo "best iteration $best was not exported (use --export-every dividing --eval-every)"
        fi
    fi
    ln -sfn "../ppo/$(basename "$final")" "$RUN/models/ppo_final"
}

st_report() { ./analysis/summarize_run.py "$RUN"; cat "$RUN/report.md"; }

# Everything needed for analysis, without replays/datasets (big, reproducible from the seeds).
st_bundle() {
    local out="$BEOWULF_DIR/.tmp/full/${RUN_NAME}_logs.tar.gz"
    tar -C "$BEOWULF_DIR/.tmp/full" -czf "$out" \
        --exclude='*.replay' --exclude="$RUN_NAME/replays" --exclude="$RUN_NAME/datasets" \
        "$RUN_NAME"
    ls -lh "$out"
}

stage 00_env st_env
cat "$RUN/logs/00_env.log"
rm -f "$RUN/.done/01_build"   # always (incremental): resumed runs pick up engine fixes
stage 01_build st_build
stage 02_mapcheck st_mapcheck
echo "Train maps:   $(train_maps | while read -r m; do label "$m"; done | xargs)"
echo "Holdout maps: $(cat "$RUN/maps_holdout.txt" | while read -r m; do label "$m"; done | xargs)"
stage 03_bench_bundled st_bench_bundled
stage 04_replays_aijh st_replays_aijh
stage 05_il st_il
stage 06_explore st_explore
stage 07_combine st_combine
stage 08_awr st_awr
stage 09_bench_il st_bench_il
stage 10_bench_awr st_bench_awr
stage 11_ppo st_ppo
stage 12_bench_ppo st_bench_ppo
stage 13_report st_report
rm -f "$RUN/.done/14_bundle"   # always refresh the bundle
stage 14_bundle st_bundle
echo
echo "Finished. Report: $RUN/report.md"
echo "Log bundle to send back: $BEOWULF_DIR/.tmp/full/${RUN_NAME}_logs.tar.gz"
echo "Models: $RUN/models/{il,awr,ppo_best,ppo_final}/ (install by copying the .bin files to libs/s25main/ai/beowulf/)"
