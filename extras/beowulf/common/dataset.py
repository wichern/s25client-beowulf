import glob
import json
import os
from typing import List, Optional, Tuple

import numpy as np
import torch
from torch.utils.data import Dataset

from .returns import AWRConfig, NormStats, compute_returns_for_file, compute_weights_from_returns, metric_weight_vector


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
    """Flattened build-location samples from one or more replay-data-extraction .npz files.

    Item = one build decision:
        building_type: int
        global:        float32[G]
        candidates:    float32[c_i, F]   (only valid candidates, ragged)
        chosen:        int               (0 <= chosen < c_i)
        weight:        float             (AWR sample weight, 1.0 unless awr_config is given)
    """

    def __init__(self, npz_paths: List[str], awr_config: Optional[AWRConfig] = None,
                 norm_stats: Optional[NormStats] = None):
        self.global_dim = None
        self.candidate_dim = None
        self.building_type: List[int] = []
        self.globals: List[np.ndarray] = []
        self.candidates: List[np.ndarray] = []
        self.chosen: List[int] = []
        self.weights: np.ndarray

        weight_vec = metric_weight_vector(awr_config) if awr_config else None
        gf_list: List[np.ndarray] = []
        returns_list: List[np.ndarray] = []
        has_horizon_list: List[np.ndarray] = []

        for path in npz_paths:
            g_dim, c_dim = self._check_schema(_meta_path(path))
            data = np.load(path)
            bt, gl = data["building_type"], data["global"]
            cand, vc, cc = data["candidates"], data["valid_count"], data["chosen_candidate"]
            if gl.shape[1] != g_dim or cand.shape[2] != c_dim:
                raise ValueError(f"Array/metadata dim mismatch in {path}")
            kept_gf, kept_player = [], []
            for i in range(len(bt)):
                c, choice = int(vc[i]), int(cc[i])
                if c <= 0 or choice < 0 or choice >= c:
                    continue  # skip samples without a usable label
                self.building_type.append(int(bt[i]))
                self.globals.append(gl[i].astype(np.float32))
                self.candidates.append(cand[i, :c, :].astype(np.float32))
                self.chosen.append(choice)
                if awr_config:
                    kept_gf.append(int(data["gf"][i]))
                    kept_player.append(int(data["player_id"][i]))

            if awr_config and kept_gf:
                kept_gf_arr = np.array(kept_gf, dtype=np.int64)
                kept_player_arr = np.array(kept_player, dtype=np.int64)
                r, has_h = compute_returns_for_file(data["metrics"], data["metrics_gf"], kept_gf_arr,
                                                     kept_player_arr, norm_stats, weight_vec,
                                                     awr_config.horizon_gf)
                gf_list.append(kept_gf_arr)
                returns_list.append(r)
                has_horizon_list.append(has_h)

        if not self.chosen:
            raise ValueError("No usable samples found.")

        if awr_config:
            gf_all = np.concatenate(gf_list)
            returns_all = np.concatenate(returns_list)
            has_horizon_all = np.concatenate(has_horizon_list)
            self.weights, self.awr_beta = compute_weights_from_returns(returns_all, has_horizon_all,
                                                                       gf_all, awr_config)
        else:
            self.weights = np.ones(len(self.chosen), dtype=np.float32)
            self.awr_beta = None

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
                self.candidates[idx], self.chosen[idx], float(self.weights[idx]))


def read_feature_version(data_dir: str) -> int:
    """Observation layout (beowulf::FeatureVersion) of the datasets; files written before the field
    existed are version 5."""
    paths = discover_npz(data_dir)
    with open(_meta_path(paths[0])) as f:
        meta = json.load(f)["metadata"]
    return int(meta.get("feature_version", 5))


def read_buildorder_schema(data_dir: str) -> int:
    """global_size G from the first dataset's metadata."""
    paths = discover_npz(data_dir)
    with open(_meta_path(paths[0])) as f:
        meta = json.load(f)["metadata"]
    return int(meta["global_size"])


# Datasets written before the NoOp class existed have no "num_classes"/"noop_label" metadata; they
# only contain "build X" samples over the 40 BuildingType values.
LEGACY_BUILDORDER_NUM_CLASSES = 40


def read_buildorder_classes(data_dir: str) -> Tuple[int, Optional[int]]:
    """(num_classes, noop_label or None) from the first dataset's metadata."""
    paths = discover_npz(data_dir)
    with open(_meta_path(paths[0])) as f:
        meta = json.load(f)["metadata"]
    noop = meta.get("noop_label")
    return int(meta.get("num_classes", LEGACY_BUILDORDER_NUM_CLASSES)), (int(noop) if noop is not None else None)


class BuildOrderDataset(Dataset):
    """Build-order samples from one or more replay-data-extraction .npz files, kept as two contiguous arrays
    (a dataset with NoOp samples easily has ~20k samples per replay, i.e. millions in total).

    Item = one decision interval of one player:
        global:  float32[G]  (game/economy state at the decision point)
        chosen:  int         (BuildingType enum value that was built, or the NoOp label =
                              "built nothing in this interval", see metadata "noop_label")
        weight:  float       (AWR sample weight, all 1.0 unless awr_config is given)
    """

    def __init__(self, npz_paths: List[str], awr_config: Optional[AWRConfig] = None,
                 norm_stats: Optional[NormStats] = None):
        self.global_dim = None
        self.num_classes = None
        globals_: List[np.ndarray] = []
        chosen: List[np.ndarray] = []

        weight_vec = metric_weight_vector(awr_config) if awr_config else None
        gf_list: List[np.ndarray] = []
        returns_list: List[np.ndarray] = []
        has_horizon_list: List[np.ndarray] = []

        for path in npz_paths:
            g_dim = self._check_schema(_meta_path(path))
            data = np.load(path)
            gl, cb = data["global"], data["chosen_building"]
            if len(cb) == 0:
                continue
            if gl.shape[1] != g_dim:
                raise ValueError(f"Array/metadata dim mismatch in {path}")
            globals_.append(gl.astype(np.float32, copy=False))
            chosen.append(cb.astype(np.int64))

            if awr_config:
                gf_arr = data["gf"].astype(np.int64)
                player_arr = data["player_id"].astype(np.int64)
                r, has_h = compute_returns_for_file(data["metrics"], data["metrics_gf"], gf_arr,
                                                     player_arr, norm_stats, weight_vec,
                                                     awr_config.horizon_gf)
                gf_list.append(gf_arr)
                returns_list.append(r)
                has_horizon_list.append(has_h)

        if not chosen:
            raise ValueError("No usable samples found.")
        self.globals = np.concatenate(globals_)
        self.chosen = np.concatenate(chosen)

        if awr_config:
            gf_all = np.concatenate(gf_list)
            returns_all = np.concatenate(returns_list)
            has_horizon_all = np.concatenate(has_horizon_list)
            self.weights, self.awr_beta = compute_weights_from_returns(returns_all, has_horizon_all,
                                                                       gf_all, awr_config)
        else:
            self.weights = np.ones(len(self.chosen), dtype=np.float32)
            self.awr_beta = None

    def _check_schema(self, meta_path: str) -> int:
        with open(meta_path) as f:
            meta = json.load(f)["metadata"]
        g_dim = int(meta["global_size"])
        num_classes = int(meta.get("num_classes", LEGACY_BUILDORDER_NUM_CLASSES))
        if self.global_dim is None:
            self.global_dim = g_dim
            self.num_classes = num_classes
        elif self.global_dim != g_dim or self.num_classes != num_classes:
            raise ValueError(
                f"Schema mismatch in {meta_path}: got (G={g_dim}, classes={num_classes}), expected "
                f"(G={self.global_dim}, classes={self.num_classes}). Don't mix datasets with and "
                "without NoOp samples; regenerate them with the current replay-data-extraction."
            )
        return g_dim

    def __len__(self) -> int:
        return len(self.chosen)

    def __getitem__(self, idx: int):
        return self.globals[idx], self.chosen[idx], float(self.weights[idx])


def collate_buildorder(batch):
    globals_, chosen, weight = zip(*batch)
    return {
        "global": torch.from_numpy(np.stack(globals_).astype(np.float32)),
        "chosen": torch.tensor(chosen, dtype=torch.long),
        "weight": torch.tensor(weight, dtype=torch.float32),
    }


def collate(batch):
    """Pad ragged candidate lists to the batch max and build a validity mask."""
    building_type, globals_, candidates, chosen, weight = zip(*batch)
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
        "weight": torch.tensor(weight, dtype=torch.float32),
    }
