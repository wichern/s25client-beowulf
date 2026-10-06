# Configuration of full_training/run.sh (sourced). Every variable can be overridden from the
# environment, e.g. `PPO_ITERATIONS=300 ./full_training/run.sh myrun`, or by passing another file
# via `CONFIG=my.sh ./full_training/run.sh myrun` (sourced after this one).

# --- Machine ---------------------------------------------------------------------------------------
: "${JOBS:=$(nproc)}"                       # parallel games / dataset extractions / PPO workers
: "${PPO_WORKERS:=$(( JOBS > 2 ? JOBS - 2 : 1 ))}"   # leave a core or two for the learner
: "${DEVICE:=auto}"                         # IL/AWR/PPO learner: auto (cuda if available) | cuda | cpu
: "${BUILD_DIR:=$REPO_DIR/build_Release}"

# --- Maps ------------------------------------------------------------------------------------------
# 2-player-capable land maps that load and on which AIJH develops normally (screened with
# beowulf-battle, 50k GF). Excluded: Iceland1 (segfault), dv016rmp (fails to load), sea maps.
# Beowulf's bundled (Bergruft-only) models stall at ~2 buildings on Insel3/BORKUM/WAIDHEIL/
# TheGoldenIsland (BuildOrder build probability ~1 %) -- kept on purpose, that's what multi-map
# training should fix.
if [[ -z "${TRAIN_MAPS+x}" ]]; then
    TRAIN_MAPS=(
        "<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd"
        "<RTTR_RTTR>/MAPS/OTHER/DUELL.SWD"
        "<RTTR_RTTR>/MAPS/OTHER/WIRLAND.SWD"
        "<RTTR_RTTR>/MAPS/OTHER/Wiese1.swd"
        "<RTTR_RTTR>/MAPS/OTHER/Yy.swd"
        "<RTTR_RTTR>/MAPS/OTHER/Vulkan2.swd"
        "<RTTR_RTTR>/MAPS/OTHER/STEFFEN5.SWD"
        "<RTTR_RTTR>/MAPS/NEW/SchwarzeMitte.SWD"
        "<RTTR_RTTR>/MAPS/OTHER/AUG.SWD"
        "<RTTR_RTTR>/MAPS/OTHER/DICKEGRE.SWD"
        "<RTTR_RTTR>/MAPS/OTHER/AUSTRALIA.SWD"
        "<RTTR_RTTR>/MAPS/OTHER/EISBERGE.SWD"
        "<RTTR_RTTR>/MAPS/OTHER/ZWEIKAMP.SWD"
        "<RTTR_RTTR>/MAPS/NEW/PikeAndPoke.SWD"
        "<RTTR_RTTR>/MAPS/OTHER/Insel3.swd"
        "<RTTR_RTTR>/MAPS/OTHER/BORKUM.SWD"
    )
fi
# Never trained on, only evaluated/benchmarked (generalization check).
if [[ -z "${HOLDOUT_MAPS+x}" ]]; then
    HOLDOUT_MAPS=(
        "<RTTR_RTTR>/MAPS/OTHER/Eigen2.swd"
        "<RTTR_RTTR>/MAPS/OTHER/WELT_002.SWD"
        "<RTTR_RTTR>/MAPS/OTHER/Suempfe.swd"
        "<RTTR_RTTR>/MAPS/OTHER/WAIDHEIL.SWD"
        "<RTTR_RTTR>/MAPS/OTHER/TheGoldenIsland.swd"
    )
fi
: "${OBJECTIVE:=conquer}"

# --- Benchmarks (real beowulf-battle runtime vs. AIJH, per map, alternating seats) ---------------
: "${BENCH_COUNT:=12}"                      # games per map and variant (even)
: "${BENCH_GF:=100000}"
: "${BENCH_SEED:=5000}"

# --- Chapter 1: imitation learning on AIJH-vs-AIJH replays -----------------------------------------
: "${REPLAY_COUNT:=12}"                     # replays per map and GF limit
: "${REPLAY_GFS:=50000 200000}"             # GF limits (space separated)
: "${IL_EPOCHS:=50}"
: "${IL_BO_HIDDEN:=256 256}"

# --- Chapter 2: AWR on AIJH replays + Beowulf exploration replays (IL model) -----------------------
: "${EXPLORE_COUNT:=6}"                     # games per map and exploration config (even)
: "${EXPLORE_GF:=150000}"
: "${AWR_EPOCHS:=50}"
: "${METRIC_WEIGHTS:=country=0.05 territory_resources=0.02 military=3.0}"

# --- Chapter 3: PPO --------------------------------------------------------------------------------
: "${PPO_ITERATIONS:=200}"
: "${PPO_EPISODES:=64}"                     # per iteration; pairs (both seats) cycle through TRAIN_MAPS
: "${PPO_MAX_GF:=100000}"
: "${PPO_EVAL_EVERY:=10}"
: "${PPO_EVAL_EPISODES:=8}"                 # per map (train + holdout), seat-swapped pairs
: "${PPO_EVAL_MODES:=sample sample_type runtime}"
: "${PPO_EXPORT_EVERY:=5}"
: "${PPO_ARGS:=--lr-policy 1e-4 --ent-coef 0 --kl-coef 0.005 --target-kl 0.02 --gae-lambda 0.995}"
