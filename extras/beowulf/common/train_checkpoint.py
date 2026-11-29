"""Per-epoch training checkpoints for the IL/AWR trainers (train_buildorder.py, train_buildlocation.py).

The training PC may be shut down at any time (see jobs/jobs.py), so after every epoch the trainers
save `<out>.ckpt.pt`: model + optimizer state, the epoch, the best score so far and the RNG states.
`--resume` continues from it, so a stopped run loses at most the epoch in progress. The file is
written atomically (temp file + rename), so a power cut never leaves a truncated checkpoint.
"""
from __future__ import annotations

import os
import random

import numpy as np
import torch


def checkpoint_path(out_prefix: str) -> str:
    return out_prefix + ".ckpt.pt"


def save(out_prefix: str, model: torch.nn.Module, optimizer: torch.optim.Optimizer, epoch: int,
         best: float, best_epoch: int, args: dict) -> None:
    path = checkpoint_path(out_prefix)
    state = {
        "model": model.state_dict(),
        "optimizer": optimizer.state_dict(),
        "epoch": epoch,
        "best": best,
        "best_epoch": best_epoch,
        "args": args,
        "rng": {
            "python": random.getstate(),
            "numpy": np.random.get_state(),
            "torch": torch.get_rng_state(),
            "cuda": torch.cuda.get_rng_state_all() if torch.cuda.is_available() else None,
        },
    }
    tmp = path + ".tmp"
    torch.save(state, tmp)
    os.replace(tmp, path)


def load(out_prefix: str, model: torch.nn.Module, optimizer: torch.optim.Optimizer):
    """Restore a checkpoint into model/optimizer. Returns (epoch, best, best_epoch), or None if
    there is no checkpoint."""
    path = checkpoint_path(out_prefix)
    if not os.path.exists(path):
        return None
    state = torch.load(path, map_location="cpu", weights_only=False)
    model.load_state_dict(state["model"])
    optimizer.load_state_dict(state["optimizer"])
    rng = state.get("rng") or {}
    if "python" in rng:
        random.setstate(rng["python"])
    if "numpy" in rng:
        np.random.set_state(rng["numpy"])
    if "torch" in rng:
        torch.set_rng_state(rng["torch"])
    if rng.get("cuda") is not None and torch.cuda.is_available():
        torch.cuda.set_rng_state_all(rng["cuda"])
    return state["epoch"], state["best"], state["best_epoch"]
