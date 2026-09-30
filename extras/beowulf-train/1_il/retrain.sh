#!/bin/bash
# Step 1 (imitation learning): replays -> datasets -> train both models -> install into the engine.
# All paths are relative to extras/beowulf-train, regardless of where this script is invoked from.

set -e
cd "$(dirname "$0")/.."

cmake --build ../../build_Release --target ai-battle replay-sim

# Default: Bergruft (1v1), conquer objective -> replays/Bergruft_p2_gf500000_conquer_0000.replay, ...
#./data/generate_replays.py --count 100 --out-dir replays

./data/generate_dataset.py replays
# -> ../../build_Release/build_location_dataset/<name>.{npz,json}  (BuildLocation samples)
# -> ../../build_Release/build_order_dataset/<name>.{npz,json}     (BuildOrder samples)

# use cuda for training if available, otherwise fall back to cpu
if python3 -c "import torch, sys; sys.exit(0 if torch.cuda.is_available() else 1)" 2>/dev/null; then
    DEVICE=cuda
else
    DEVICE=cpu
fi
echo "Using device: $DEVICE"

./1_il/train_buildlocation.py --data-dir ../../build_Release/build_location_dataset \
    --out out/buildlocation_model --epochs 50 --device $DEVICE
# -> out/buildlocation_model.{npz,json,bin}

./1_il/train_buildorder.py --data-dir ../../build_Release/build_order_dataset \
    --out out/buildorder_model --epochs 50 --hidden 256 256 --device $DEVICE
# -> out/buildorder_model.{npz,json,bin}

echo "Copying trained models to the engine directory..."
cp out/buildlocation_model.bin ../../libs/s25main/ai/beowulf/buildlocation_model.bin
cp out/buildorder_model.bin ../../libs/s25main/ai/beowulf/buildorder_model.bin
