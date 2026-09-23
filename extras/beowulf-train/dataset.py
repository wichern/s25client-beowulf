import glob
import json
import os
from typing import List, Tuple

import numpy as np
import torch
from torch.utils.data import Dataset


def discover_npz(data_dir: str) -> List[str]:
    paths = sorted(glob.glob(os.path.join(data_dir, "*.npz")))
    if not paths:
        raise FileNotFoundError(f"No .npz files found in {data_dir}")
    return paths


def _meta_path(npz_path: str) -> str:
    return os.path.splitext(npz_path)[0] + ".json"


def read_schema(data_dir: str) -> Tuple[int, int]:
    """(global_size G, candidate_feature_dim F) from the first dataset's metadata."""
    paths = discover_npz(data_dir)
    with open(_meta_path(paths[0])) as f:
        meta = json.load(f)["metadata"]
    return int(meta["global_size"]), int(meta["candidate_feature_dim"])


class BuildLocationDataset(Dataset):
    """Flattened build-location samples from one or more replay-sim .npz files.

    Item = one build decision:
        building_type: int
        global:        float32[G]
        candidates:    float32[c_i, F]   (only valid candidates, ragged)
        chosen:        int               (0 <= chosen < c_i)
    """

    def __init__(self, npz_paths: List[str]):
        self.global_dim = None
        self.candidate_dim = None
        self.building_type: List[int] = []
        self.globals: List[np.ndarray] = []
        self.candidates: List[np.ndarray] = []
        self.chosen: List[int] = []

        for path in npz_paths:
            g_dim, c_dim = self._check_schema(_meta_path(path))
            data = np.load(path)
            bt, gl = data["building_type"], data["global"]
            cand, vc, cc = data["candidates"], data["valid_count"], data["chosen_candidate"]
            if gl.shape[1] != g_dim or cand.shape[2] != c_dim:
                raise ValueError(f"Array/metadata dim mismatch in {path}")
            for i in range(len(bt)):
                c, choice = int(vc[i]), int(cc[i])
                if c <= 0 or choice < 0 or choice >= c:
                    continue  # skip samples without a usable label
                self.building_type.append(int(bt[i]))
                self.globals.append(gl[i].astype(np.float32))
                self.candidates.append(cand[i, :c, :].astype(np.float32))
                self.chosen.append(choice)

        if not self.chosen:
            raise ValueError("No usable samples found.")

    def _check_schema(self, meta_path: str) -> Tuple[int, int]:
        with open(meta_path) as f:
            meta = json.load(f)["metadata"]
        g_dim, c_dim = int(meta["global_size"]), int(meta["candidate_feature_dim"])
        if self.global_dim is None:
            self.global_dim, self.candidate_dim = g_dim, c_dim
        elif (self.global_dim, self.candidate_dim) != (g_dim, c_dim):
            raise ValueError(
                f"Schema mismatch in {meta_path}: got (G={g_dim}, F={c_dim}), "
                f"expected (G={self.global_dim}, F={self.candidate_dim})."
            )
        return g_dim, c_dim

    def __len__(self) -> int:
        return len(self.chosen)

    def __getitem__(self, idx: int):
        return (self.building_type[idx], self.globals[idx],
                self.candidates[idx], self.chosen[idx])


def read_buildorder_schema(data_dir: str) -> int:
    """global_size G from the first dataset's metadata."""
    paths = discover_npz(data_dir)
    with open(_meta_path(paths[0])) as f:
        meta = json.load(f)["metadata"]
    return int(meta["global_size"])


class BuildOrderDataset(Dataset):
    """Flattened build-order samples from one or more replay-sim .npz files.

    Item = one "what to build next" decision:
        global:  float32[G]  (game/economy state at the decision point)
        chosen:  int         (BuildingType enum value that was actually built)
    """

    def __init__(self, npz_paths: List[str]):
        self.global_dim = None
        self.globals: List[np.ndarray] = []
        self.chosen: List[int] = []

        for path in npz_paths:
            g_dim = self._check_schema(_meta_path(path))
            data = np.load(path)
            gl, cb = data["global"], data["chosen_building"]
            if gl.shape[1] != g_dim:
                raise ValueError(f"Array/metadata dim mismatch in {path}")
            for i in range(len(cb)):
                self.globals.append(gl[i].astype(np.float32))
                self.chosen.append(int(cb[i]))

        if not self.chosen:
            raise ValueError("No usable samples found.")

    def _check_schema(self, meta_path: str) -> int:
        with open(meta_path) as f:
            meta = json.load(f)["metadata"]
        g_dim = int(meta["global_size"])
        if self.global_dim is None:
            self.global_dim = g_dim
        elif self.global_dim != g_dim:
            raise ValueError(
                f"Schema mismatch in {meta_path}: got (G={g_dim}), expected (G={self.global_dim})."
            )
        return g_dim

    def __len__(self) -> int:
        return len(self.chosen)

    def __getitem__(self, idx: int):
        return self.globals[idx], self.chosen[idx]


def collate_buildorder(batch):
    globals_, chosen = zip(*batch)
    return {
        "global": torch.from_numpy(np.stack(globals_).astype(np.float32)),
        "chosen": torch.tensor(chosen, dtype=torch.long),
    }


def collate(batch):
    """Pad ragged candidate lists to the batch max and build a validity mask."""
    building_type, globals_, candidates, chosen = zip(*batch)
    b = len(batch)
    f_dim = candidates[0].shape[1]
    c_max = max(c.shape[0] for c in candidates)

    global_t = torch.from_numpy(np.stack(globals_).astype(np.float32))
    cand_t = torch.zeros((b, c_max, f_dim), dtype=torch.float32)
    mask_t = torch.zeros((b, c_max), dtype=torch.bool)
    for i, c in enumerate(candidates):
        n = c.shape[0]
        cand_t[i, :n] = torch.from_numpy(c)
        mask_t[i, :n] = True

    return {
        "building_type": torch.tensor(building_type, dtype=torch.long),
        "global": global_t,
        "candidates": cand_t,
        "mask": mask_t,
        "chosen": torch.tensor(chosen, dtype=torch.long),
    }
