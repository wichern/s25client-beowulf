"""PPO self-play training for the Beowulf BuildOrder/BuildLocation policies (Chapter 3). See
`extras/beowulf/train_ppo.py` for the CLI/learner loop and `AGENTS.md` -> Chapter 3 for the
design rationale. This module holds everything reusable: the potential-based reward, the
environment worker (runs one episode per task in a persistent subprocess pool), GAE, and the
PPO losses/update.

Game-time discounting: the discount between two decisions is `gamma ** (delta_gf /
DISCOUNT_UNIT_GF)`, i.e. `gamma` is per BuildOrder interval (50 GF), and zero-GF follow-ups
(BuildOrder -> BuildLocation, multi-build) aren't discounted at all. Per-*decision* discounting
made the shaped return depend on the number of decisions: each step adds `(gamma - 1) * Phi`,
so with Phi < 0 (behind AIJH) the policy learned to farm reward by placing more buildings.
With game-time discounting the discounted shaping telescopes to `gamma^(T/50) Phi_T - Phi_0`
independent of how many decisions were taken.
"""
from __future__ import annotations

import faulthandler
import multiprocessing
import os
import time
from concurrent.futures import ProcessPoolExecutor, as_completed
from concurrent.futures.process import BrokenProcessPool
from dataclasses import dataclass
from typing import Dict, List, Optional, Sequence, Tuple

import numpy as np
import torch
import torch.nn as nn

from .model import BuildOrderClassifier, CandidateScorer
from .returns import NormStats, phi_single
from .value_model import ValueMLP, make_context_onehot

# Feature dimensions are fixed by the engine/bridge (see extras/s25py/Readme.md); not derived at
# runtime since the learner process must never construct a GameEnvironment (see module docstring
# in train_ppo.py) and so can't read them from s25py directly.
BUILDORDER_GLOBAL_DIM = 196
BUILDLOCATION_GLOBAL_DIM = 84
CANDIDATE_FEATURE_DIM = 14
NUM_BUILDING_TYPES = 40
NUM_BUILDORDER_CLASSES = NUM_BUILDING_TYPES + 1  # + NoOp
VALUE_CONTEXT_DIM = NUM_BUILDING_TYPES + 1  # make_context_onehot: 0 = no commit, 1+type = BuildLocation

# Masked-out logits are replaced with this (large but finite) negative value before constructing
# a Categorical, in both the worker and the learner -- torch.distributions.Categorical.entropy()/
# kl_divergence() compute `probs * logits` internally, and 0 * (-inf) is NaN even though the
# corresponding probability is exactly zero. -1e9 is far enough below any real logit that softmax
# still assigns ~0 probability to masked entries. Keep this value identical everywhere it's used.
MASK_NEG = -1e9

# `gamma` is the discount per this many game frames (= BuildOrderDecisionIntervalGf).
DISCOUNT_UNIT_GF = 50


def discount_for(gamma: float, gf: int, next_gf: int) -> float:
    return float(gamma ** ((next_gf - gf) / DISCOUNT_UNIT_GF))


def build_networks(hidden_bo: Sequence[int], hidden_bl: Sequence[int], hidden_value: Sequence[int]
                   ) -> Tuple[BuildOrderClassifier, CandidateScorer, ValueMLP]:
    bo_net = BuildOrderClassifier(BUILDORDER_GLOBAL_DIM, NUM_BUILDORDER_CLASSES, tuple(hidden_bo))
    bl_net = CandidateScorer(BUILDLOCATION_GLOBAL_DIM, CANDIDATE_FEATURE_DIM, tuple(hidden_bl),
                             num_building_types=0, building_embed_dim=0)
    value_net = ValueMLP(BUILDORDER_GLOBAL_DIM, VALUE_CONTEXT_DIM, list(hidden_value))
    return bo_net, bl_net, value_net


def value_forward(value_net: ValueMLP, global_feats: torch.Tensor, ctx: torch.Tensor) -> torch.Tensor:
    """ValueMLP (like CandidateScorer/BuildOrderClassifier) only exposes its layers via `.mlp`,
    not a `forward()` -- call `.mlp` directly like `common/value_model.py`'s own
    `numpy_forward_value`/export code does, for the same [global || context] input order."""
    return value_net.mlp(torch.cat([global_feats, ctx], dim=-1)).squeeze(-1)


def shaped_reward(prev_phi: float, metrics: np.ndarray, gf: int, terminal_reward: float,
                  norm_stats: NormStats, weight_vec: np.ndarray, discount: float,
                  terminal_coef: float) -> Tuple[float, float]:
    """r_t = discount_t * Phi(s_{t+1}) - Phi(s_t) + terminal_coef * terminal_reward, with
    discount_t = discount_for(gamma, gf_t, gf_{t+1}).

    `prev_phi` = Phi(s_t) (from the previous step, or the reset() result for t=0); `metrics`/`gf`
    describe s_{t+1} (the StepResult returned by the env.step() call that just resolved this
    decision). Returns (reward, Phi(s_{t+1})) so the caller can feed the latter back in as the
    next step's `prev_phi`.
    """
    phi_next = phi_single(metrics, gf, norm_stats, weight_vec)
    reward = discount * phi_next - prev_phi + terminal_coef * terminal_reward
    return reward, phi_next


@dataclass
class Step:
    """One recorded BuildOrder or BuildLocation decision."""
    kind: int  # 0 = BuildOrder, 1 = BuildLocation
    policy_global: np.ndarray  # [196] (BO) or [84] (BL)
    action_mask: Optional[np.ndarray]  # [41] bool, BO only
    candidates: Optional[np.ndarray]  # [C, 14], BL only
    building_type: int  # BL only (meaningless for BO)
    value_global: np.ndarray  # [196], always the BuildOrder global of the current state
    value_ctx: int  # -1 for BO steps, buildingType for BL steps
    action: int
    logp: float
    value: float
    reward: float = 0.0
    gf: int = 0
    discount: float = 1.0  # to the next step (or the bootstrap state), see discount_for()


@dataclass
class EpisodeResult:
    steps: List[Step]
    bootstrap_value: float
    total_shaped_return: float
    final_phi: float
    final_metrics: np.ndarray
    buildings_placed: int
    won: bool
    terminated: bool
    truncated: bool
    num_steps: int
    wall_time: float
    ppo_player_id: int


# --- Worker (subprocess) ----------------------------------------------------------------------
# Set by _worker_init exactly once per worker process; module-level so the picklable task function
# below can reach it without capturing a closure (required for multiprocessing's "spawn" context).
_WORKER_ENV = None


def _worker_init(build_dir: str) -> None:
    """Pool initializer: pin to one torch thread (we parallelize across processes, not within),
    point RttrConfig at the build dir, import s25py and construct ONE persistent GameEnvironment
    reused for every episode this worker process runs. See train_ppo.py's module docstring for
    why GameEnvironment must never be constructed in the main (learner) process."""
    global _WORKER_ENV
    import torch as _torch
    _torch.set_num_threads(1)
    # Native crashes in the engine would otherwise kill the worker without any trace.
    faulthandler.enable()

    os.environ["RTTR_PREFIX_DIR"] = build_dir
    import sys
    lib_dir = os.path.join(build_dir, "lib")
    if lib_dir not in sys.path:
        sys.path.insert(0, lib_dir)

    import s25py  # noqa: F401  (imported for its side effect of being available as a global)
    globals()["s25py"] = s25py

    if list(s25py.ECONOMY_METRIC_NAMES) != list(__import__("common.metrics", fromlist=["METRIC_NAMES"]).METRIC_NAMES):
        raise RuntimeError("s25py.ECONOMY_METRIC_NAMES != common/metrics.py's METRIC_NAMES -- "
                            "the Python metrics mirror is out of date, see AGENTS.md -> Chapter 2.")

    _WORKER_ENV = s25py.GameEnvironment()


def _sample_buildorder(bo_net: BuildOrderClassifier, global_np: np.ndarray, mask_np: np.ndarray
                       ) -> Tuple[int, float, torch.distributions.Categorical, torch.Tensor]:
    g = torch.from_numpy(global_np.astype(np.float32)).unsqueeze(0)
    mask = torch.from_numpy(mask_np.astype(bool)).unsqueeze(0)
    logits = bo_net(g)
    masked = logits.masked_fill(~mask, MASK_NEG)
    dist = torch.distributions.Categorical(logits=masked)
    action = dist.sample()
    logp = dist.log_prob(action)
    return int(action.item()), float(logp.item()), dist, g


def _sample_buildlocation(bl_net: CandidateScorer, global_np: np.ndarray, candidates_np: np.ndarray
                          ) -> Tuple[int, float, torch.distributions.Categorical, torch.Tensor]:
    g = torch.from_numpy(global_np.astype(np.float32)).unsqueeze(0)
    cand = torch.from_numpy(candidates_np.astype(np.float32)).unsqueeze(0)
    mask = torch.ones((1, candidates_np.shape[0]), dtype=torch.bool)
    scores = bl_net(g, cand, mask)
    scores = torch.nan_to_num(scores, neginf=MASK_NEG)
    dist = torch.distributions.Categorical(logits=scores)
    action = dist.sample()
    logp = dist.log_prob(action)
    return int(action.item()), float(logp.item()), dist, g


def _collect_episode_task(task: dict) -> EpisodeResult:
    """Runs inside a worker process (persistent pool, see _worker_init). `task` carries
    everything needed to build fresh (CPU) nets from the current state dicts and settings; the
    only persistent, reused-across-episodes object is the worker's GameEnvironment (_WORKER_ENV)."""
    s25py = globals()["s25py"]
    env = _WORKER_ENV

    bo_net, bl_net, value_net = build_networks(task["hidden_bo"], task["hidden_bl"], task["hidden_value"])
    bo_net.load_state_dict(task["bo_state"])
    bl_net.load_state_dict(task["bl_state"])
    value_net.load_state_dict(task["value_state"])
    bo_net.eval()
    bl_net.eval()
    value_net.eval()

    norm_stats = NormStats(gfs=task["norm_gfs"], mean=task["norm_mean"], std=task["norm_std"])
    weight_vec = task["weight_vec"]
    gamma = task["gamma"]
    terminal_coef = task["terminal_coef"]

    ppo_player_id = task["episode_index"] % 2
    settings = s25py.GameSettings()
    settings.mapPath = task["map_path"]
    settings.aiTypes = [s25py.AIType.Default, s25py.AIType.Default]
    settings.ppoPlayerId = ppo_player_id
    settings.aiLevel = s25py.AILevel.Hard
    settings.maxGameFrames = task["max_gf"]
    settings.objective = getattr(s25py.GameObjective, task["objective"])
    settings.randomSeed = task["seed"]
    settings.saveReplay = False

    # Episodes are reproducible from their seed (engine, AI and action sampling).
    torch.manual_seed(task["seed"])
    t_start = time.time()
    steps: List[Step] = []
    buildings_placed = 0

    with torch.no_grad():
        result = env.reset(settings)
        prev_phi = phi_single(result.metrics, result.gf, norm_stats, weight_vec)
        pending_bo_global: Optional[np.ndarray] = None

        while not (result.terminated or result.truncated):
            obs = result.observation
            if obs.type == s25py.ObservationType.BuildOrder:
                global_np = np.asarray(obs.global_, dtype=np.float32)
                mask_np = np.asarray(obs.action_mask, dtype=np.float32) > 0.5
                action, logp, _, _ = _sample_buildorder(bo_net, global_np, mask_np)
                pending_bo_global = global_np
                step = Step(kind=0, policy_global=global_np, action_mask=mask_np, candidates=None,
                           building_type=-1, value_global=global_np, value_ctx=-1, action=action,
                           logp=logp, value=float(value_forward(
                               value_net, torch.from_numpy(global_np).unsqueeze(0),
                               torch.from_numpy(make_context_onehot(VALUE_CONTEXT_DIM, None)).unsqueeze(0)).item()),
                           gf=result.gf)
                act = s25py.Action(s25py.ActionType.BuildOrder, action)
            elif obs.type == s25py.ObservationType.BuildLocation:
                global_np = np.asarray(obs.global_, dtype=np.float32)
                candidates_np = np.asarray(obs.candidates, dtype=np.float32).reshape(
                    obs.numCandidates, obs.candidateFeatureDim)
                building_type = int(obs.buildingType)
                action, logp, _, _ = _sample_buildlocation(bl_net, global_np, candidates_np)
                value_global = pending_bo_global if pending_bo_global is not None else global_np
                ctx_np = make_context_onehot(VALUE_CONTEXT_DIM, building_type)
                step = Step(kind=1, policy_global=global_np, action_mask=None, candidates=candidates_np,
                           building_type=building_type, value_global=value_global, value_ctx=building_type,
                           action=action, logp=logp, value=float(value_forward(
                               value_net, torch.from_numpy(value_global).unsqueeze(0),
                               torch.from_numpy(ctx_np).unsqueeze(0)).item()),
                           gf=result.gf)
                act = s25py.Action(s25py.ActionType.BuildLocation, action)
                if action >= 0:
                    buildings_placed += 1
            else:
                raise RuntimeError(f"Unexpected observation type during an active episode: {obs.type}")

            next_result = env.step(act)
            step.discount = discount_for(gamma, result.gf, next_result.gf)
            reward, phi_next = shaped_reward(prev_phi, next_result.metrics, next_result.gf,
                                             next_result.reward, norm_stats, weight_vec, step.discount,
                                             terminal_coef)
            step.reward = reward
            steps.append(step)
            prev_phi = phi_next
            result = next_result

        # Episode ended: result.observation.global_ is the BuildOrder-style (196-dim) global for
        # bootstrapping (GameEnvironment always fills it in on terminal/truncated StepResults).
        if result.truncated and not result.terminated:
            final_global = np.asarray(result.observation.global_, dtype=np.float32)
            ctx_np = make_context_onehot(VALUE_CONTEXT_DIM, None)
            bootstrap_value = float(value_forward(
                value_net, torch.from_numpy(final_global).unsqueeze(0),
                torch.from_numpy(ctx_np).unsqueeze(0)).item())
        else:
            bootstrap_value = 0.0

    return EpisodeResult(
        steps=steps,
        bootstrap_value=bootstrap_value,
        total_shaped_return=float(sum(s.reward for s in steps)),
        final_phi=prev_phi,
        final_metrics=np.asarray(result.metrics, dtype=np.float32),
        buildings_placed=buildings_placed,
        won=bool(result.won),
        terminated=bool(result.terminated),
        truncated=bool(result.truncated),
        num_steps=len(steps),
        wall_time=time.time() - t_start,
        ppo_player_id=ppo_player_id,
    )


class RolloutPool:
    """Persistent spawn-based worker pool that survives worker crashes. A crashed worker breaks
    the whole ProcessPoolExecutor and fails every in-flight episode (which one crashed can't be
    told apart), so all unfinished episodes are logged to `crash_log` and retried with new seeds
    in a fresh pool."""

    RetrySeedOffset = 1_000_000_000

    def __init__(self, workers: int, build_dir: str, crash_log: str, max_retries: int = 3):
        self.workers = workers
        self.build_dir = build_dir
        self.crash_log = crash_log
        self.max_retries = max_retries
        self._executor = self._create()

    def _create(self) -> ProcessPoolExecutor:
        return ProcessPoolExecutor(self.workers, mp_context=multiprocessing.get_context("spawn"),
                                   initializer=_worker_init, initargs=(self.build_dir,))

    def run(self, tasks: Sequence[dict]) -> List[EpisodeResult]:
        results: List[EpisodeResult] = []
        pending = list(tasks)
        for attempt in range(self.max_retries + 1):
            futures = {self._executor.submit(_collect_episode_task, t): t for t in pending}
            pending = []
            for future in as_completed(futures):
                try:
                    results.append(future.result())
                except BrokenProcessPool:
                    pending.append(futures[future])
            if not pending:
                return results
            seeds = sorted(t["seed"] for t in pending)
            print(f"  worker crashed; {len(pending)} unfinished episodes (seeds {seeds}) logged to "
                  f"{self.crash_log}, retrying with new seeds", flush=True)
            with open(self.crash_log, "a") as f:
                f.write(" ".join(f"{t['seed']}:{t['episode_index'] % 2}" for t in pending) + "\n")
            self._executor.shutdown(wait=False, cancel_futures=True)
            self._executor = self._create()
            for t in pending:
                t["seed"] = (t["seed"] + self.RetrySeedOffset) % 2**32
        raise RuntimeError(f"Episodes still crashing after {self.max_retries} retries")

    def close(self) -> None:
        self._executor.shutdown(wait=True)


# --- GAE ---------------------------------------------------------------------------------------

def compute_gae(rewards: Sequence[float], values: Sequence[float], discounts: Sequence[float],
                bootstrap_value: float, lam: float) -> Tuple[np.ndarray, np.ndarray]:
    """Per-episode GAE with per-step (game-time) discounts, see module docstring; lambda is
    applied per decision. `bootstrap_value` already
    encodes the terminated-vs-truncated distinction (0.0 if terminated, V(final state) if
    truncated), so no extra "done" mask is needed beyond appending it as V_T."""
    t = len(rewards)
    values_ext = list(values) + [bootstrap_value]
    advantages = np.zeros(t, dtype=np.float32)
    gae = 0.0
    for i in reversed(range(t)):
        delta = rewards[i] + discounts[i] * values_ext[i + 1] - values_ext[i]
        gae = delta + discounts[i] * lam * gae
        advantages[i] = gae
    returns = advantages + np.asarray(values, dtype=np.float32)
    return advantages, returns


# --- PPO update ----------------------------------------------------------------------------------

@dataclass
class PPOConfig:
    gamma: float = 0.999
    gae_lambda: float = 0.95
    terminal_coef: float = 5.0
    clip: float = 0.2
    ent_coef: float = 1e-3
    kl_coef: float = 0.02
    lr_policy: float = 3e-5
    lr_value: float = 3e-4
    epochs: int = 4
    minibatch: int = 2048
    max_grad_norm: float = 0.5
    target_kl: float = 0.03
    value_warmup_iters: int = 3


@dataclass
class FlatStep:
    """One decision flattened for the update, with GAE advantage/return attached."""
    kind: int
    policy_global: np.ndarray
    action_mask: Optional[np.ndarray]
    candidates: Optional[np.ndarray]
    value_global: np.ndarray
    value_ctx: int
    action: int
    old_logp: float
    old_value: float
    advantage: float
    ret: float


def flatten_episodes(episodes: Sequence[EpisodeResult], lam: float) -> List[FlatStep]:
    flat: List[FlatStep] = []
    for ep in episodes:
        rewards = [s.reward for s in ep.steps]
        values = [s.value for s in ep.steps]
        discounts = [s.discount for s in ep.steps]
        advantages, returns = compute_gae(rewards, values, discounts, ep.bootstrap_value, lam)
        for s, adv, ret in zip(ep.steps, advantages, returns):
            flat.append(FlatStep(kind=s.kind, policy_global=s.policy_global, action_mask=s.action_mask,
                                 candidates=s.candidates, value_global=s.value_global, value_ctx=s.value_ctx,
                                 action=s.action, old_logp=s.logp, old_value=s.value,
                                 advantage=float(adv), ret=float(ret)))
    return flat


def categorical_kl(p: torch.distributions.Categorical, q: torch.distributions.Categorical) -> torch.Tensor:
    """Exact KL(p || q) from the (normalized, finite) log-probs. torch's built-in
    kl_divergence(Categorical, Categorical) returns +inf wherever q's *probability* underflows to 0
    in float32 while p's doesn't, which happens for strongly peaked candidate scores."""
    return (p.probs * (p.logits - q.logits)).sum(-1)


def _masked_buildorder_dist(bo_net: BuildOrderClassifier, global_t: torch.Tensor, mask_t: torch.Tensor
                            ) -> torch.distributions.Categorical:
    logits = bo_net(global_t)
    masked = logits.masked_fill(~mask_t, MASK_NEG)
    return torch.distributions.Categorical(logits=masked)


def _masked_buildlocation_dist(bl_net: CandidateScorer, global_t: torch.Tensor, cand_t: torch.Tensor,
                               mask_t: torch.Tensor) -> torch.distributions.Categorical:
    scores = bl_net(global_t, cand_t, mask_t)
    scores = torch.nan_to_num(scores, neginf=MASK_NEG)
    return torch.distributions.Categorical(logits=scores)


def _stack_buildorder(steps: Sequence[FlatStep]) -> Tuple[torch.Tensor, torch.Tensor, torch.Tensor]:
    g = torch.from_numpy(np.stack([s.policy_global for s in steps]).astype(np.float32))
    mask = torch.from_numpy(np.stack([s.action_mask for s in steps]).astype(bool))
    action = torch.tensor([s.action for s in steps], dtype=torch.long)
    return g, mask, action


def _stack_buildlocation(steps: Sequence[FlatStep]) -> Tuple[torch.Tensor, torch.Tensor, torch.Tensor, torch.Tensor]:
    max_c = max(s.candidates.shape[0] for s in steps)
    g = torch.from_numpy(np.stack([s.policy_global for s in steps]).astype(np.float32))
    cand = np.zeros((len(steps), max_c, CANDIDATE_FEATURE_DIM), dtype=np.float32)
    mask = np.zeros((len(steps), max_c), dtype=bool)
    for i, s in enumerate(steps):
        c = s.candidates.shape[0]
        cand[i, :c] = s.candidates
        mask[i, :c] = True
    action = torch.tensor([s.action for s in steps], dtype=torch.long)
    return g, torch.from_numpy(cand), torch.from_numpy(mask), action


def _stack_value_inputs(steps: Sequence[FlatStep]) -> Tuple[torch.Tensor, torch.Tensor]:
    g = torch.from_numpy(np.stack([s.value_global for s in steps]).astype(np.float32))
    ctx = torch.from_numpy(np.stack([
        make_context_onehot(VALUE_CONTEXT_DIM, None if s.value_ctx < 0 else s.value_ctx) for s in steps
    ]).astype(np.float32))
    return g, ctx


@dataclass
class UpdateStats:
    policy_loss: float = 0.0
    value_loss: float = 0.0
    entropy_bo: float = 0.0
    entropy_bl: float = 0.0
    approx_kl: float = 0.0
    clip_fraction: float = 0.0
    kl_ref: float = 0.0
    explained_variance: float = 0.0
    stopped_early: bool = False
    minibatches: int = 0


def explained_variance(values: np.ndarray, returns: np.ndarray) -> float:
    var_returns = float(np.var(returns))
    if var_returns < 1e-8:
        return 0.0
    return 1.0 - float(np.var(returns - values)) / var_returns


def ppo_update(bo_net: BuildOrderClassifier, bl_net: CandidateScorer, value_net: ValueMLP,
              ref_bo_net: BuildOrderClassifier, ref_bl_net: CandidateScorer,
              policy_opt: torch.optim.Optimizer, value_opt: torch.optim.Optimizer,
              flat_steps: List[FlatStep], cfg: PPOConfig, skip_policy: bool) -> UpdateStats:
    """One iteration's PPO update over all collected (flattened, GAE-annotated) steps.

    `skip_policy=True` (value warm-up) runs value-only updates; the policy forward/ratio/KL
    sanity-check below still runs every minibatch (it validates worker<->learner logp
    consistency and is cheap), it just never calls `policy_opt.step()`.
    """
    n = len(flat_steps)
    advantages = np.array([s.advantage for s in flat_steps], dtype=np.float32)
    adv_mean, adv_std = advantages.mean(), advantages.std()
    adv_norm = (advantages - adv_mean) / (adv_std + 1e-8)

    pre_values = np.array([s.old_value for s in flat_steps], dtype=np.float32)
    pre_returns = np.array([s.ret for s in flat_steps], dtype=np.float32)
    ev = explained_variance(pre_values, pre_returns)

    stats = UpdateStats(explained_variance=ev)
    sums: Dict[str, float] = {k: 0.0 for k in
                              ("policy_loss", "value_loss", "entropy_bo", "entropy_bl", "approx_kl",
                               "clip_fraction", "kl_ref")}
    counts: Dict[str, int] = {k: 0 for k in sums}

    first_minibatch_of_run = True
    stop = False
    for epoch in range(cfg.epochs):
        if stop:
            break
        order = np.random.permutation(n)
        for start in range(0, n, cfg.minibatch):
            if stop:
                break
            idx = order[start:start + cfg.minibatch]
            mb = [flat_steps[i] for i in idx]
            mb_adv = torch.from_numpy(adv_norm[idx])
            mb_ret = torch.from_numpy(pre_returns[idx])

            bo_mb = [s for s in mb if s.kind == 0]
            bl_mb = [s for s in mb if s.kind == 1]

            new_logps, old_logps, ratios, clip_losses, entropies_bo, entropies_bl, kls = [], [], [], [], [], [], []

            if bo_mb:
                g, mask, action = _stack_buildorder(bo_mb)
                dist = _masked_buildorder_dist(bo_net, g, mask)
                with torch.no_grad():
                    ref_dist = _masked_buildorder_dist(ref_bo_net, g, mask)
                new_logp = dist.log_prob(action)
                old_logp = torch.tensor([s.old_logp for s in bo_mb], dtype=torch.float32)
                adv = mb_adv[[i for i, s in enumerate(mb) if s.kind == 0]]
                ratio = torch.exp(new_logp - old_logp)
                clipped = torch.clamp(ratio, 1 - cfg.clip, 1 + cfg.clip) * adv
                clip_loss = -torch.min(ratio * adv, clipped)
                entropy = dist.entropy()
                kl = categorical_kl(dist, ref_dist)
                new_logps.append(new_logp)
                old_logps.append(old_logp)
                ratios.append(ratio)
                clip_losses.append(clip_loss)
                entropies_bo.append(entropy)
                kls.append(kl)

            if bl_mb:
                g, cand, mask, action = _stack_buildlocation(bl_mb)
                dist = _masked_buildlocation_dist(bl_net, g, cand, mask)
                with torch.no_grad():
                    ref_dist = _masked_buildlocation_dist(ref_bl_net, g, cand, mask)
                new_logp = dist.log_prob(action)
                old_logp = torch.tensor([s.old_logp for s in bl_mb], dtype=torch.float32)
                adv = mb_adv[[i for i, s in enumerate(mb) if s.kind == 1]]
                ratio = torch.exp(new_logp - old_logp)
                clipped = torch.clamp(ratio, 1 - cfg.clip, 1 + cfg.clip) * adv
                clip_loss = -torch.min(ratio * adv, clipped)
                entropy = dist.entropy()
                kl = categorical_kl(dist, ref_dist)
                new_logps.append(new_logp)
                old_logps.append(old_logp)
                ratios.append(ratio)
                clip_losses.append(clip_loss)
                entropies_bl.append(entropy)
                kls.append(kl)

            all_ratio = torch.cat(ratios)
            all_clip_loss = torch.cat(clip_losses)
            all_kl = torch.cat(kls)
            all_new_logp = torch.cat(new_logps)
            all_old_logp = torch.cat(old_logps)

            if first_minibatch_of_run:
                max_dev = (all_ratio - 1.0).abs().max().item()
                if max_dev >= 1e-3:
                    raise RuntimeError(
                        f"PPO sanity check failed: max|ratio-1|={max_dev:.6g} >= 1e-3 on the very "
                        "first minibatch (no update has happened yet). This means the worker's "
                        "recorded logp doesn't match the learner's freshly computed logp for the "
                        "same (still-unchanged) policy -- check masking/padding/dtype consistency "
                        "between common/ppo.py's worker and learner code paths.")
                first_minibatch_of_run = False

            approx_kl = float((all_old_logp - all_new_logp).mean().item())
            clip_fraction = float(((all_ratio - 1.0).abs() > cfg.clip).float().mean().item())

            entropy_bo_mean = float(torch.cat(entropies_bo).mean().item()) if entropies_bo else 0.0
            entropy_bl_mean = float(torch.cat(entropies_bl).mean().item()) if entropies_bl else 0.0
            kl_ref_mean = float(all_kl.mean().item())
            clip_loss_mean = all_clip_loss.mean()
            all_entropy = torch.cat(entropies_bo + entropies_bl)
            entropy_mean = all_entropy.mean()

            do_policy_step = not skip_policy
            if approx_kl > 1.5 * cfg.target_kl:
                # Early stop: this run's policy has drifted too far from the rollout policy.
                # Per design doc: stop entirely (no further minibatches/epochs get policy *or*
                # value updates this iteration) -- simplest option, avoids partially-applied
                # value updates on a batch whose advantages were computed against a
                # soon-to-be-stale value function anyway.
                stats.stopped_early = True
                stop = True
                do_policy_step = False

            if do_policy_step:
                policy_loss = clip_loss_mean - cfg.ent_coef * entropy_mean + cfg.kl_coef * kl_ref_mean
                policy_opt.zero_grad()
                policy_loss.backward()
                nn.utils.clip_grad_norm_(
                    list(bo_net.parameters()) + list(bl_net.parameters()), cfg.max_grad_norm)
                policy_opt.step()
            else:
                policy_loss = clip_loss_mean - cfg.ent_coef * entropy_mean + cfg.kl_coef * kl_ref_mean

            if not stop:
                vg, vctx = _stack_value_inputs(mb)
                value_pred = value_forward(value_net, vg, vctx)
                value_loss = nn.functional.mse_loss(value_pred, mb_ret)
                value_opt.zero_grad()
                value_loss.backward()
                nn.utils.clip_grad_norm_(value_net.parameters(), cfg.max_grad_norm)
                value_opt.step()
            else:
                with torch.no_grad():
                    vg, vctx = _stack_value_inputs(mb)
                    value_pred = value_forward(value_net, vg, vctx)
                    value_loss = nn.functional.mse_loss(value_pred, mb_ret)

            sums["policy_loss"] += float(policy_loss.item())
            sums["value_loss"] += float(value_loss.item())
            sums["entropy_bo"] += entropy_bo_mean
            sums["entropy_bl"] += entropy_bl_mean
            sums["approx_kl"] += approx_kl
            sums["clip_fraction"] += clip_fraction
            sums["kl_ref"] += kl_ref_mean
            for k in counts:
                counts[k] += 1
            stats.minibatches += 1

    for k in sums:
        setattr(stats, k, sums[k] / max(counts[k], 1))
    return stats
