"""Turns the per-replay economy-metrics time series (see `common_cpp/EconomyMetrics.h`,
`replay-data-extraction/DatasetWriter.h`) into per-sample Advantage-Weighted-Regression weights
for `train_buildorder.py`/`train_buildlocation.py` (`--weight-by awr`). See
`AGENTS.md` -> Chapter 2 for the full formulas and rationale.

    Phi(t)  = sum_k w_k * normalize(m_k(t))            (cumulative metrics: log1p before z-score)
    R_t     = Phi(t + H) - Phi(t)                       (H = --horizon-gf)
    A_t     = R_t - b(t)                                (baseline b = mean R per exact GF value)
    w_t     = min(exp(A_t / beta), max_weight)          (beta = --beta or std(A) over the split)

Samples too close to the end of their replay to reach a full H-GF horizon get a neutral weight of
1.0 (plain IL) instead of being dropped or extrapolated.
"""
from __future__ import annotations

import json
import os
from dataclasses import dataclass
from typing import Dict, List, Optional, Sequence, Tuple

import numpy as np

from .metrics import CUMULATIVE_METRICS, METRIC_NAMES

# A GF bucket needs at least this many AIJH reference samples before its mean/std are trusted;
# buckets are per exact GF value (replays share the same decision-interval cadence), so in
# practice almost every bucket across a handful of replays clears this easily.
_MIN_SAMPLES_PER_BUCKET = 3
_AIJH_AI_NAME = "aijh"


@dataclass
class AWRConfig:
    metric_weights: Dict[str, float]
    horizon_gf: int = 8000
    beta: Optional[float] = None  # None = auto (std of advantages over the split)
    max_weight: float = 20.0


@dataclass
class NormStats:
    """Per-exact-GF-value mean/std of the (log1p-transformed) metric vectors, fit from AIJH
    reference players. `gfs` is sorted ascending; `mean`/`std` are [len(gfs), M]."""
    gfs: np.ndarray
    mean: np.ndarray
    std: np.ndarray


def add_awr_cli_args(ap) -> None:
    """Shared --weight-by/--metric-weights/--horizon-gf/--beta/--max-weight flags for
    train_buildorder.py/train_buildlocation.py."""
    ap.add_argument("--weight-by", choices=["none", "awr"], default="none",
                    help="none = plain imitation learning (default); awr = weight each sample by "
                         "its advantage-weighted-regression weight (see AGENTS.md -> Chapter 2)")
    ap.add_argument("--metric-weights", nargs="+", default=[], metavar="NAME=VALUE",
                    help="Override default per-metric Phi weights (common/metrics.py "
                         "DEFAULT_METRIC_WEIGHTS), e.g. --metric-weights produced_wood=0.0 "
                         "military=2.0. Only used with --weight-by awr.")
    ap.add_argument("--horizon-gf", type=int, default=8000,
                    help="AWR return horizon H in game frames: R_t = Phi(t+H) - Phi(t) (default: 8000)")
    ap.add_argument("--beta", type=float, default=None,
                    help="AWR temperature beta for w_t = exp(advantage / beta) (default: auto = "
                         "std of advantages over the split)")
    ap.add_argument("--max-weight", type=float, default=20.0,
                    help="Cap on AWR sample weights (default: 20.0)")


def parse_metric_weights(pairs: Sequence[str]) -> Dict[str, float]:
    """Parse `--metric-weights NAME=VALUE ...` overrides on top of DEFAULT_METRIC_WEIGHTS."""
    from .metrics import DEFAULT_METRIC_WEIGHTS  # local import to avoid a cycle with metrics.py

    weights = dict(DEFAULT_METRIC_WEIGHTS)
    for pair in pairs:
        if "=" not in pair:
            raise ValueError(f"--metric-weights expects NAME=VALUE, got {pair!r}")
        name, value = pair.split("=", 1)
        if name not in weights:
            raise ValueError(f"Unknown metric name {name!r} in --metric-weights. "
                              f"Valid names: {list(weights)}")
        weights[name] = float(value)
    return weights


def awr_config_from_args(args) -> AWRConfig:
    return AWRConfig(metric_weights=parse_metric_weights(args.metric_weights),
                      horizon_gf=args.horizon_gf, beta=args.beta, max_weight=args.max_weight)


def metric_weight_vector(config: AWRConfig) -> np.ndarray:
    """config.metric_weights (by name) as a float32[M] vector in METRIC_NAMES order."""
    missing = [n for n in config.metric_weights if n not in METRIC_NAMES]
    if missing:
        raise ValueError(f"Unknown metric name(s) in --metric-weights: {missing}. "
                          f"Valid names: {METRIC_NAMES}")
    return np.array([config.metric_weights.get(n, 0.0) for n in METRIC_NAMES], dtype=np.float32)


def _transform(metrics: np.ndarray) -> np.ndarray:
    """log1p the cumulative metric columns (last axis), leave level metrics untouched."""
    out = metrics.astype(np.float32, copy=True)
    for i, name in enumerate(METRIC_NAMES):
        if name in CUMULATIVE_METRICS:
            out[..., i] = np.log1p(np.maximum(out[..., i], 0.0))
    return out


def _meta_path(npz_path: str) -> str:
    return os.path.splitext(npz_path)[0] + ".json"


def load_metrics_npz(npz_path: str) -> Tuple[np.ndarray, np.ndarray, List[str], List[dict]]:
    """(metrics[T,P,M], metrics_gf[T], metric_names, players) for one replay-data-extraction .npz."""
    data = np.load(npz_path)
    metrics, metrics_gf = data["metrics"], data["metrics_gf"]
    with open(_meta_path(npz_path)) as f:
        meta = json.load(f)["metadata"]
    metric_names = list(meta["metric_names"])
    if metric_names != METRIC_NAMES:
        raise ValueError(f"{npz_path}: metric_names {metric_names} != common/metrics.py's "
                          f"METRIC_NAMES {METRIC_NAMES}. Regenerate the dataset or update "
                          "common/metrics.py to match EconomyMetrics.h.")
    players = list(meta["players"])
    return metrics, metrics_gf, metric_names, players


def _nearest_index(sorted_arr: np.ndarray, queries: np.ndarray) -> np.ndarray:
    """Index into sorted_arr nearest to each query (ties broken towards the lower index)."""
    idx = np.clip(np.searchsorted(sorted_arr, queries), 0, len(sorted_arr) - 1)
    idx_prev = np.clip(idx - 1, 0, len(sorted_arr) - 1)
    use_prev = np.abs(sorted_arr[idx_prev] - queries) <= np.abs(sorted_arr[idx] - queries)
    return np.where(use_prev, idx_prev, idx)


def fit_normalization(npz_paths: Sequence[str]) -> NormStats:
    """Fit per-exact-GF mean/std from all `ai == "aijh"` players across the given .npz files."""
    buckets: Dict[int, List[np.ndarray]] = {}
    for path in npz_paths:
        metrics, metrics_gf, _, players = load_metrics_npz(path)
        aijh_idxs = [i for i, p in enumerate(players) if p.get("ai") == _AIJH_AI_NAME]
        if not aijh_idxs:
            continue
        transformed = _transform(metrics)  # [T, P, M]
        for t, gf in enumerate(metrics_gf):
            buckets.setdefault(int(gf), []).extend(transformed[t, p, :] for p in aijh_idxs)

    if not buckets:
        raise ValueError(
            "No players tagged ai=\"aijh\" found in any dataset under the given --data-dir; AWR "
            "normalization needs AIJH reference replays there (see AGENTS.md -> Chapter 2 -> "
            "Data). Use --weight-by none to train without AWR weighting.")

    gfs_sorted = sorted(buckets)
    all_vectors = np.stack([v for vs in buckets.values() for v in vs])
    global_mean, global_std = all_vectors.mean(axis=0), all_vectors.std(axis=0)

    means, stds = [], []
    for gf in gfs_sorted:
        arr = np.stack(buckets[gf])
        if len(arr) < _MIN_SAMPLES_PER_BUCKET:
            # Too few reference samples at this exact GF to trust a per-bucket estimate; fall
            # back to the global (all-GF) stats instead of a noisy/degenerate one.
            means.append(global_mean)
            stds.append(global_std)
        else:
            means.append(arr.mean(axis=0))
            stds.append(arr.std(axis=0))
    std_arr = np.maximum(np.stack(stds), 1e-6)  # avoid division by zero for constant metrics
    return NormStats(gfs=np.array(gfs_sorted, dtype=np.int64), mean=np.stack(means), std=std_arr)



# Clamp for per-metric z-scores before weighting. Several metrics are literally constant (std=0,
# floored to 1e-6 below) across all AIJH reference samples at many early-game GF buckets (e.g.
# nobody has built a brewery/gold mine yet); without this clip, any evaluated sample that differs
# from that degenerate bucket by even a tiny amount produces a z-score in the millions that swamps
# every other (well-behaved) metric in the weighted Phi sum, regardless of --metric-weights.
_Z_SCORE_CLIP = 10.0


def _phi_series(metrics: np.ndarray, metrics_gf: np.ndarray, norm_stats: NormStats,
                weight_vec: np.ndarray) -> np.ndarray:
    """Phi(t) for every (timestep, player) of one replay's metrics time series -> [T, P]."""
    transformed = _transform(metrics)  # [T, P, M]
    idx = _nearest_index(norm_stats.gfs, metrics_gf)  # [T]
    z = (transformed - norm_stats.mean[idx][:, None, :]) / norm_stats.std[idx][:, None, :]
    z = np.clip(z, -_Z_SCORE_CLIP, _Z_SCORE_CLIP)
    return np.tensordot(z, weight_vec, axes=([2], [0]))  # [T, P]


def phi_single(metrics: np.ndarray, gf: int, norm_stats: NormStats, weight_vec: np.ndarray) -> float:
    """Phi(s) for a single metric vector `metrics` [M] observed at game frame `gf`. Reuses
    `_transform`/`_nearest_index`/`_Z_SCORE_CLIP` so this can never drift from `_phi_series`
    (used for the AWR dataset path) -- see common/ppo.py for the PPO reward that calls this."""
    transformed = _transform(metrics)  # [M]
    idx = int(_nearest_index(norm_stats.gfs, np.array([gf], dtype=np.int64))[0])
    z = (transformed - norm_stats.mean[idx]) / norm_stats.std[idx]
    z = np.clip(z, -_Z_SCORE_CLIP, _Z_SCORE_CLIP)
    return float(np.dot(z, weight_vec))


def save_norm_stats(path: str, stats: NormStats) -> None:
    """Save a fitted NormStats to a single .npz file (see also load_norm_stats)."""
    np.savez(path, gfs=stats.gfs, mean=stats.mean, std=stats.std)


def load_norm_stats(path: str) -> NormStats:
    """Load a NormStats previously saved with save_norm_stats."""
    data = np.load(path)
    return NormStats(gfs=data["gfs"], mean=data["mean"], std=data["std"])


def compute_returns_for_file(metrics: np.ndarray, metrics_gf: np.ndarray, gf_samples: np.ndarray,
                              player_id_samples: np.ndarray, norm_stats: NormStats,
                              weight_vec: np.ndarray, horizon_gf: int
                              ) -> Tuple[np.ndarray, np.ndarray]:
    """R_t and a has_horizon mask for every sample of one replay (same metrics/metrics_gf series).

    R_t = Phi(t+H) - Phi(t) using the nearest recorded step at/after `gf` and `gf+H`; has_horizon
    is False (R_t = 0, ignored by the caller) when the replay ends before `gf+H`.
    """
    phi = _phi_series(metrics, metrics_gf, norm_stats, weight_vec)  # [T, P]
    n = len(gf_samples)
    t0 = np.searchsorted(metrics_gf, gf_samples, side="left")
    t0 = np.clip(t0, 0, len(metrics_gf) - 1)
    target = gf_samples.astype(np.int64) + int(horizon_gf)
    t1 = np.searchsorted(metrics_gf, target, side="left")
    has_horizon = t1 < len(metrics_gf)
    t1_clipped = np.clip(t1, 0, len(metrics_gf) - 1)

    player_id_samples = player_id_samples.astype(np.int64)
    r = np.zeros(n, dtype=np.float32)
    if n:
        r = phi[t1_clipped, player_id_samples] - phi[t0, player_id_samples]
    r[~has_horizon] = 0.0
    return r.astype(np.float32), has_horizon


def compute_weights_from_returns(returns: np.ndarray, has_horizon: np.ndarray, gf_samples: np.ndarray,
                                  config: AWRConfig) -> Tuple[np.ndarray, float]:
    """Final AWR sample weights from per-sample returns, pooling the baseline/beta over the whole
    split passed in (so they're consistent across files, not just within one replay).

    Returns (weights, beta_used).
    """
    weights = np.ones(len(returns), dtype=np.float32)
    if not np.any(has_horizon):
        return weights, float(config.beta or 1.0)

    valid_gf = gf_samples[has_horizon].astype(np.int64)
    valid_r = returns[has_horizon]
    baseline_by_gf: Dict[int, float] = {}
    for gf in np.unique(valid_gf):
        baseline_by_gf[int(gf)] = float(valid_r[valid_gf == gf].mean())
    baseline = np.array([baseline_by_gf[int(gf)] for gf in valid_gf], dtype=np.float32)
    advantage = valid_r - baseline

    beta = config.beta if config.beta else float(np.std(advantage))
    if beta <= 1e-8:
        beta = 1.0  # degenerate (near-constant advantages): fall back to near-neutral weights

    w = np.minimum(np.exp(advantage / beta), config.max_weight).astype(np.float32)
    weights[has_horizon] = w
    return weights, beta
