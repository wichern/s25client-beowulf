#!/bin/bash


set -e

cmake --build ../../build_Release --target beowulf-battle replay-data-extraction

# 1. Imitation Learning
./data/generate_replays.py --count 100
./data/generate_dataset.py .tmp/replays

./train_buildlocation.py --data-dir .tmp/build_location_dataset \
    --out .tmp/out/buildlocation_model --epochs 50 --device cpu
./train_buildorder.py --data-dir .tmp/build_order_dataset \
    --out .tmp/out/buildorder_model --epochs 50 --hidden 256 256 --device cpu

cp .tmp/out/buildlocation_model.bin ../../libs/s25main/ai/beowulf/buildlocation_model.bin
cp .tmp/out/buildorder_model.bin ../../libs/s25main/ai/beowulf/buildorder_model.bin

# 2. Advantage-weighted regression
./train_buildlocation.py --data-dir .tmp/build_location_dataset \
    --out .tmp/out/buildlocation_model_awr --epochs 50 --device cpu \
    --weight-by awr --init-from .tmp/out/buildlocation_model
./train_buildorder.py --data-dir .tmp/build_order_dataset \
    --out .tmp/out/buildorder_model_awr --epochs 50 --hidden 256 256 --device cpu \
    --weight-by awr --init-from .tmp/out/buildorder_model

cp .tmp/out/buildlocation_model_awr.bin ../../libs/s25main/ai/beowulf/buildlocation_model.bin
cp .tmp/out/buildorder_model_awr.bin ../../libs/s25main/ai/beowulf/buildorder_model.bin