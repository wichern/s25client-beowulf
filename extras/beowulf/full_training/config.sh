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
# beowulf-battle, 50k GF). Excluded: dv016rmp (fails to load), sea maps.
# run1 (17 train + 5 holdout maps, conquer) spread the 200 PPO iterations too thin and none of the
# variants beat AIJH (scores 0.07-0.18); since run2 we train on a small mix of easy (Yy, EISBERGE,
# STEFFEN5) and hard (Bergruft, DUELL, Vulkan2) maps. Former maps on which Beowulf stalled early
# (Insel3, BORKUM, WAIDHEIL, TheGoldenIsland, ZWEIKAMP, ...) can be re-added via TRAIN_MAPS.
if [[ -z "${TRAIN_MAPS+x}" ]]; then
    TRAIN_MAPS=(
        "<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd"
        "<RTTR_RTTR>/MAPS/OTHER/Yy.swd"
        "<RTTR_RTTR>/MAPS/OTHER/DUELL.SWD"
        "<RTTR_RTTR>/MAPS/OTHER/EISBERGE.SWD"
        "<RTTR_RTTR>/MAPS/OTHER/Vulkan2.swd"
        "<RTTR_RTTR>/MAPS/OTHER/STEFFEN5.SWD"
    )
fi
# Held out from IL/AWR/PPO training, only benchmarked.
if [[ -z "${HOLDOUT_MAPS+x}" ]]; then
    HOLDOUT_MAPS=(
        "<RTTR_RTTR>/MAPS/OTHER/Eigen2.swd"
        "<RTTR_RTTR>/MAPS/OTHER/Suempfe.swd"
    )
fi
# domination (TotalDomination: a player has to own all land) instead of conquer (Conquer3_4): with
# conquer a player holding 3/4 of the land wins, which in run1 ended ~1/4 of the bundled-model games
# after 8-10k GF just because AIJH placed its first military buildings faster.
: "${OBJECTIVE:=domination}"

# --- Benchmarks (real beowulf-battle runtime vs. AIJH, per map, alternating seats) ---------------
: "${BENCH_COUNT:=24}"                      # games per map and variant (even; 12 in run1 with 22 maps)
: "${BENCH_GF:=100000}"
: "${BENCH_SEED:=5000}"

# --- Chapter 1: imitation learning on AIJH-vs-AIJH replays -----------------------------------------
: "${REPLAY_COUNT:=24}"                     # replays per map and GF limit (12 in run1 with 17 maps)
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
# Phi for the PPO reward (z-scored metrics). run2 used METRIC_WEIGHTS (military=3.0, country=0.05): PPO
# chased military, which it couldn't raise, and lost land (the benchmark score) -- now land first.
: "${PPO_METRIC_WEIGHTS:=country=3.0 territory_resources=0.02 military=1.0}"
# --failed-site-penalty: per failed/unconnectable building site (20-30 % of the placements in run2).
: "${PPO_ARGS:=--lr-policy 1e-4 --ent-coef 0 --kl-coef 0.005 --target-kl 0.02 --gae-lambda 0.995 --failed-site-penalty 0.1}"
