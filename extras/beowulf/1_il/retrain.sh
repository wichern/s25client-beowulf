#!/bin/bash
# Step 1 (imitation learning): replays -> datasets -> train both models -> install into the engine.
# All paths are relative to extras/beowulf, regardless of where this script is invoked from.

set -e
cd "$(dirname "$0")/.."

cmake --build ../../build_Release --target beowulf-battle replay-sim

# Default: Bergruft (1v1), conquer objective -> .tmp/replays/Bergruft_p2_gf500000_conquer_0000.replay, ...
#./data/generate_replays.py --count 100 --out-dir .tmp/replays

./data/generate_dataset.py .tmp/replays
# -> .tmp/build_location_dataset/<name>.{npz,json}  (BuildLocation samples)
# -> .tmp/build_order_dataset/<name>.{npz,json}     (BuildOrder samples)

# use cuda for training if available, otherwise fall back to cpu
if python3 -c "import torch, sys; sys.exit(0 if torch.cuda.is_available() else 1)" 2>/dev/null; then
    DEVICE=cuda
else
    DEVICE=cpu
fi
echo "Using device: $DEVICE"

./1_il/train_buildlocation.py --data-dir .tmp/build_location_dataset \
    --out .tmp/out/buildlocation_model --epochs 50 --device $DEVICE
# -> .tmp/out/buildlocation_model.{npz,json,bin}

./1_il/train_buildorder.py --data-dir .tmp/build_order_dataset \
    --out .tmp/out/buildorder_model --epochs 50 --hidden 256 256 --device $DEVICE
# -> .tmp/out/buildorder_model.{npz,json,bin}

echo "Copying trained models to the engine directory..."
cp .tmp/out/buildlocation_model.bin ../../libs/s25main/ai/beowulf/buildlocation_model.bin
cp .tmp/out/buildorder_model.bin ../../libs/s25main/ai/beowulf/buildorder_model.bin
