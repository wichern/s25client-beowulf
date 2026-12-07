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
independent of how many decisions were taken. GAE's lambda is applied the same way by default
(`lambda ** (delta_gf / DISCOUNT_UNIT_GF)`, `lambda_mode="gametime"`): per-decision lambda with
~3000 decisions per 50k-GF episode only looked a few hundred GF ahead.

Policy modes (task["policy_mode"]):
- "sample": sample type (incl. NoOp) and location from the policy's softmax (PPO training).
- "sample_type": sample the type like "sample", argmax location -- the same distribution as in-game
  Beowulf with `--beowulf-temperature 1` (evaluation only).
- "runtime": what `beowulf::Beowulf::TryBuildNext` does in the game -- build iff
  U < 1 - p(NoOp), then the argmax building type and argmax location (evaluation only).
"""
from __future__ import annotations

import time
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
class FeatureLayout:
    """Input dimensions and observation layouts (beowulf::FeatureVersion) of the two policies. Set once
    per process from the initial models (set_layout), also in every rollout worker (via the task)."""

    def __init__(self):
        self.bo_global, self.bl_global, self.cand = 196, 84, 15  # FeatureVersion V5
        self.bo_version, self.bl_version = 5, 5

    def as_dict(self) -> dict:
        return dict(self.__dict__)


LAYOUT = FeatureLayout()


def set_layout(bo_global: int, bl_global: int, cand: int, bo_version: int, bl_version: int) -> None:
    LAYOUT.bo_global, LAYOUT.bl_global, LAYOUT.cand = int(bo_global), int(bl_global), int(cand)
    LAYOUT.bo_version, LAYOUT.bl_version = int(bo_version), int(bl_version)


def layout_from_models(bo_prefix: str, bl_prefix: str) -> dict:
    """Layout of exported models (<prefix>.json; models without "feature_version" are V5)."""
    import json
    with open(bo_prefix + ".json") as f:
        bo = json.load(f)
    with open(bl_prefix + ".json") as f:
        bl = json.load(f)
    return dict(bo_global=bo["global_dim"], bl_global=bl["global_dim"], cand=bl["candidate_dim"],
                bo_version=bo.get("feature_version", 5), bl_version=bl.get("feature_version", 5))
from .rollout import (DISCOUNT_UNIT_GF, NUM_BUILDING_TYPES, NUM_BUILDORDER_CLASSES, POLICY_MODES,  # noqa: F401,E402
                      VALUE_CONTEXT_DIM, MASK_NEG, EpisodeResult, RolloutPool, Step, discount_for, lambda_factor,
                      relative_military_phi, shaped_reward)

def build_networks(hidden_bo: Sequence[int], hidden_bl: Sequence[int], hidden_value: Sequence[int]
                   ) -> Tuple[BuildOrderClassifier, CandidateScorer, ValueMLP]:
    bo_net = BuildOrderClassifier(LAYOUT.bo_global, NUM_BUILDORDER_CLASSES, tuple(hidden_bo))
    bl_net = CandidateScorer(LAYOUT.bl_global, LAYOUT.cand, tuple(hidden_bl),
                             num_building_types=0, building_embed_dim=0)
    value_net = ValueMLP(LAYOUT.bo_global, VALUE_CONTEXT_DIM, list(hidden_value))
    return bo_net, bl_net, value_net


def value_forward(value_net: ValueMLP, global_feats: torch.Tensor, ctx: torch.Tensor) -> torch.Tensor:
    """ValueMLP (like CandidateScorer/BuildOrderClassifier) only exposes its layers via `.mlp`,
    not a `forward()` -- call `.mlp` directly like `common/value_model.py`'s own
    `numpy_forward_value`/export code does, for the same [global || context] input order."""
    return value_net.mlp(torch.cat([global_feats, ctx], dim=-1)).squeeze(-1)


def _sample_buildorder(bo_net: BuildOrderClassifier, global_np: np.ndarray, mask_np: np.ndarray,
                       mode: str = "sample") -> Tuple[int, float, torch.distributions.Categorical, torch.Tensor]:
    g = torch.from_numpy(global_np.astype(np.float32)).unsqueeze(0)
    mask = torch.from_numpy(mask_np.astype(bool)).unsqueeze(0)
    logits = bo_net(g)
    masked = logits.masked_fill(~mask, MASK_NEG)
    dist = torch.distributions.Categorical(logits=masked)
    if mode == "runtime":
        noop = NUM_BUILDORDER_CLASSES - 1
        build_prob = 1.0 - float(dist.probs[0, noop].item())
        if float(torch.rand(1).item()) < build_prob:
            action = masked[:, :noop].argmax(dim=-1)
        else:
            action = torch.tensor([noop])
    else:
        action = dist.sample()
    logp = dist.log_prob(action)
    return int(action.item()), float(logp.item()), dist, g


def _sample_buildlocation(bl_net: CandidateScorer, global_np: np.ndarray, candidates_np: np.ndarray,
                          mode: str = "sample") -> Tuple[int, float, torch.distributions.Categorical, torch.Tensor]:
    g = torch.from_numpy(global_np.astype(np.float32)).unsqueeze(0)
    cand = torch.from_numpy(candidates_np.astype(np.float32)).unsqueeze(0)
    mask = torch.ones((1, candidates_np.shape[0]), dtype=torch.bool)
    scores = bl_net(g, cand, mask)
    scores = torch.nan_to_num(scores, neginf=MASK_NEG)
    dist = torch.distributions.Categorical(logits=scores)
    action = scores.argmax(dim=-1) if mode in ("runtime", "sample_type") else dist.sample()
    logp = dist.log_prob(action)
    return int(action.item()), float(logp.item()), dist, g


def _collect_episode_task(task: dict) -> EpisodeResult:
    """Runs inside a worker process (persistent pool, see _worker_init). `task` carries
    everything needed to build fresh (CPU) nets from the current state dicts and settings; the
    only persistent, reused-across-episodes object is the worker's GameEnvironment (_WORKER_ENV)."""
    from . import rollout
    s25py = rollout.s25py
    env = rollout._WORKER_ENV
    torch.set_num_threads(1)  # we parallelize across processes, not within

    if "layout" in task:
        set_layout(**task["layout"])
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
    mode = task.get("policy_mode", "sample")
    failed_site_penalty = task.get("failed_site_penalty", 0.0)

    ppo_player_id = task["episode_index"] % 2
    settings = s25py.GameSettings()
    settings.mapPath = task["map_path"]
    settings.aiTypes = [s25py.AIType.Default, s25py.AIType.Default]
    settings.ppoPlayerId = ppo_player_id
    settings.aiLevel = s25py.AILevel.Hard
    settings.maxGameFrames = task["max_gf"]
    settings.decisionIntervalGf = task.get("decision_interval_gf", 0)
    settings.objective = getattr(s25py.GameObjective, task["objective"])
    settings.randomSeed = task["seed"]
    settings.saveReplay = False

    # Episodes are reproducible from their seed (engine, AI and action sampling).
    torch.manual_seed(task["seed"])
    t_start = time.time()
    steps: List[Step] = []
    buildings_placed = 0
    bo_steps = 0
    noop_steps = 0
    type_counts = np.zeros(NUM_BUILDORDER_CLASSES, dtype=np.int64)

    with torch.no_grad():
        result = env.reset(settings)
        prev_phi = phi_single(result.metrics, result.gf, norm_stats, weight_vec)
        prev_bad_sites = 0
        pending_bo_global: Optional[np.ndarray] = None

        while not (result.terminated or result.truncated):
            obs = result.observation
            if obs.type == s25py.ObservationType.BuildOrder:
                global_np = np.asarray(obs.global_, dtype=np.float32)
                mask_np = np.asarray(obs.action_mask, dtype=np.float32) > 0.5
                action, logp, _, _ = _sample_buildorder(bo_net, global_np, mask_np, mode)
                bo_steps += 1
                type_counts[action] += 1
                if action == NUM_BUILDORDER_CLASSES - 1:
                    noop_steps += 1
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
                action, logp, _, _ = _sample_buildlocation(bl_net, global_np, candidates_np, mode)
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
            step.next_gf = next_result.gf
            reward, phi_next = shaped_reward(prev_phi, next_result.metrics, next_result.gf,
                                             next_result.reward, norm_stats, weight_vec, step.discount,
                                             terminal_coef)
            # Failed / unconnectable sites only show up once the queued command was executed, i.e.
            # a few steps later; GAE propagates the penalty back to the deciding step.
            bad_sites = next_result.buildingSitesFailed + next_result.buildingSitesUnconnectable
            reward -= failed_site_penalty * (bad_sites - prev_bad_sites)
            prev_bad_sites = bad_sites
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
        map_path=task["map_path"],
        seed=task["seed"],
        opponent_final_metrics=np.asarray(result.opponent_metrics, dtype=np.float32),
        opponent_final_phi=(phi_single(result.opponent_metrics, result.gf, norm_stats, weight_vec)
                            if len(result.opponent_metrics) else float("nan")),
        sites_queued=int(result.buildingSitesQueued),
        sites_added=int(result.buildingSitesAdded),
        sites_failed=int(result.buildingSitesFailed),
        sites_unconnectable=int(result.buildingSitesUnconnectable),
        bo_steps=bo_steps,
        noop_steps=noop_steps,
        type_counts=type_counts,
    )


# --- Learner side of the torch-free rollout workers (common/rollout.py) -------------------------

ATTACK_CANDIDATE_DIM = 20  # beowulf::ModelAttack::CandidateDim


def export_policy_files(export_dir: str, bo_net: BuildOrderClassifier, bl_net: CandidateScorer,
                        supply_net: Optional[BuildOrderClassifier] = None,
                        attack_net: Optional[CandidateScorer] = None) -> Dict[str, object]:
    """Export the current policies as .bin for the C++ actor in the rollout workers (once per iteration
    instead of once per episode in every worker). Returns task["policy_files"]."""
    import os
    from .export import export_buildorder_model, export_model
    os.makedirs(export_dir, exist_ok=True)
    files: Dict[str, object] = {"bo": os.path.join(export_dir, "buildorder_model.bin"),
                                "bl": os.path.join(export_dir, "buildlocation_model.bin")}
    export_buildorder_model(bo_net, files["bo"][:-4], LAYOUT.bo_global, NUM_BUILDORDER_CLASSES,
                            feature_version=LAYOUT.bo_version)
    export_model(bl_net, files["bl"][:-4], LAYOUT.bl_global, LAYOUT.cand, feature_version=LAYOUT.bl_version)
    if supply_net is not None:
        files["supply"] = os.path.join(export_dir, "supply_model.bin")
        files["supply_trained"] = True
        export_buildorder_model(supply_net, files["supply"][:-4], supply_net.mlp[0].in_features,
                                NUM_BUILDORDER_CLASSES, feature_version=LAYOUT.bo_version)
    if attack_net is not None:
        files["attack"] = os.path.join(export_dir, "attack_model.bin")
        files["attack_trained"] = True
        export_model(attack_net, files["attack"][:-4], LAYOUT.bo_global, ATTACK_CANDIDATE_DIM,
                     feature_version=LAYOUT.bo_version)
    return files


@torch.no_grad()
def fill_values(episodes: Sequence[EpisodeResult], value_net: ValueMLP, batch: int = 8192) -> None:
    """Value estimates of every step and the bootstrap values (the workers leave them at 0)."""
    dev = next(value_net.parameters()).device
    steps = [s for e in episodes for s in e.steps]
    for start in range(0, len(steps), batch):
        part = steps[start:start + batch]
        g = torch.from_numpy(np.stack([s.value_global for s in part])).to(dev)
        ctx = torch.from_numpy(np.stack([make_context_onehot(VALUE_CONTEXT_DIM, None if s.value_ctx < 0
                                                             else s.value_ctx) for s in part])).to(dev)
        for s, v in zip(part, value_forward(value_net, g, ctx).reshape(-1).cpu().numpy()):
            s.value = float(v)
    for e in episodes:
        if e.bootstrap_global is not None:
            g = torch.from_numpy(e.bootstrap_global).unsqueeze(0).to(dev)
            ctx = torch.from_numpy(make_context_onehot(VALUE_CONTEXT_DIM, None)).unsqueeze(0).to(dev)
            e.bootstrap_value = float(value_forward(value_net, g, ctx).item())


# --- GAE ---------------------------------------------------------------------------------------

def compute_gae(rewards: Sequence[float], values: Sequence[float], discounts: Sequence[float],
                bootstrap_value: float, lam) -> Tuple[np.ndarray, np.ndarray]:
    """Per-episode GAE with per-step (game-time) discounts, see module docstring. `lam` is either
    a scalar (applied per decision) or a per-step sequence of lambda factors (see lambda_factor).
    `bootstrap_value` already encodes the terminated-vs-truncated distinction (0.0 if terminated,
    V(final state) if truncated), so no extra "done" mask is needed beyond appending it as V_T."""
    t = len(rewards)
    values_ext = list(values) + [bootstrap_value]
    lams = [float(lam)] * t if np.isscalar(lam) else list(lam)
    advantages = np.zeros(t, dtype=np.float32)
    gae = 0.0
    for i in reversed(range(t)):
        delta = rewards[i] + discounts[i] * values_ext[i + 1] - values_ext[i]
        gae = delta + discounts[i] * lams[i] * gae
        advantages[i] = gae
    returns = advantages + np.asarray(values, dtype=np.float32)
    return advantages, returns


# --- PPO update ----------------------------------------------------------------------------------

@dataclass
class PPOConfig:
    gamma: float = 0.999
    gae_lambda: float = 0.95
    lambda_mode: str = "gametime"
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
    bc_coef: float = 0.0  # weight of the imitation loss on teacher steps (guard demonstrations)
    bc_minibatch: int = 512
    # Training-mode sampling (beowulf actor, GameSettings.policyTemperature): 0 = legacy softmax over the
    # allowed classes; T > 0 = factorized sampling close to the runtime decoding (see policy_logp_*).
    policy_temperature: float = 0.0
    # > 0: no policy gradient for the build/noOp decision (BuildOrder steps contribute their type choice
    # conditional on building, noOp steps nothing); the build probability is held at the reference
    # policy's by a Bernoulli KL penalty with this weight. Needs policy_temperature > 0.
    freeze_build_prob: float = 0.0


def log_build_noop(logits: torch.Tensor) -> Tuple[torch.Tensor, torch.Tensor]:
    """(log p(build), log p(noOp)) of the factorized BuildOrder sampling (policy_logp_buildorder, T > 0)."""
    log_p_noop = torch.log_softmax(logits, dim=-1)[..., NUM_BUILDORDER_CLASSES - 1]
    return torch.log(torch.clamp(-torch.expm1(log_p_noop), min=1e-30)), log_p_noop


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


def flatten_episodes(episodes: Sequence[EpisodeResult], lam: float, lambda_mode: str = "gametime"
                     ) -> List[FlatStep]:
    flat: List[FlatStep] = []
    for ep in episodes:
        rewards = [s.reward for s in ep.steps]
        values = [s.value for s in ep.steps]
        discounts = [s.discount for s in ep.steps]
        lams = [lambda_factor(lam, s.gf, s.next_gf, lambda_mode) for s in ep.steps]
        advantages, returns = compute_gae(rewards, values, discounts, ep.bootstrap_value, lams)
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


def policy_logp_buildorder(logits: torch.Tensor, mask: torch.Tensor, temperature: float) -> torch.Tensor:
    """Log-probabilities of beowulf::ModelBuildOrder's training-mode sampling (DecisionRecord.h).

    temperature 0: softmax over the allowed classes (noOp included). temperature T > 0 (factorized):
    noOp with the model's *unmasked* softmax probability of noOp (= 1 - BuildOrderModel::buildProbability,
    as at runtime; 1 if no type is allowed), otherwise a type from softmax(logits / T) over the allowed
    types."""
    if temperature <= 0:
        return torch.log_softmax(logits.masked_fill(~mask, MASK_NEG), dim=-1)
    noop = NUM_BUILDORDER_CLASSES - 1
    log_p_noop = torch.log_softmax(logits, dim=-1)[..., noop]
    log_p_build = torch.log(torch.clamp(-torch.expm1(log_p_noop), min=1e-30))
    type_mask = mask.clone()
    type_mask[..., noop] = False
    any_type = type_mask.any(dim=-1)
    type_logp = torch.log_softmax((logits / temperature).masked_fill(~type_mask, MASK_NEG), dim=-1)
    out = torch.where(type_mask, log_p_build.unsqueeze(-1) + type_logp, torch.full_like(logits, MASK_NEG))
    out[..., noop] = torch.where(any_type, log_p_noop, torch.zeros_like(log_p_noop))
    return out


def policy_logp_tempered(logits: torch.Tensor, mask: torch.Tensor, temperature: float) -> torch.Tensor:
    """Log-probabilities of a softmax(logits / T) over the allowed entries (T <= 0 means 1): the BuildLocation
    and Supply decisions' training-mode sampling."""
    t = temperature if temperature > 0 else 1.0
    return torch.log_softmax(torch.nan_to_num(logits / t, neginf=MASK_NEG).masked_fill(~mask, MASK_NEG), dim=-1)


def _masked_buildorder_dist(bo_net: BuildOrderClassifier, global_t: torch.Tensor, mask_t: torch.Tensor,
                            temperature: float = 0.0) -> torch.distributions.Categorical:
    return torch.distributions.Categorical(logits=policy_logp_buildorder(bo_net(global_t), mask_t, temperature))


def _masked_supply_dist(supply_net: BuildOrderClassifier, global_t: torch.Tensor, mask_t: torch.Tensor,
                        temperature: float = 0.0) -> torch.distributions.Categorical:
    return torch.distributions.Categorical(logits=policy_logp_tempered(supply_net(global_t), mask_t, temperature))


def _masked_buildlocation_dist(bl_net: CandidateScorer, global_t: torch.Tensor, cand_t: torch.Tensor,
                               mask_t: torch.Tensor, temperature: float = 0.0) -> torch.distributions.Categorical:
    return torch.distributions.Categorical(
        logits=policy_logp_tempered(bl_net(global_t, cand_t, mask_t), mask_t, temperature))


def _stack_buildorder(steps: Sequence[FlatStep]) -> Tuple[torch.Tensor, torch.Tensor, torch.Tensor]:
    g = torch.from_numpy(np.stack([s.policy_global for s in steps]).astype(np.float32))
    mask = torch.from_numpy(np.stack([s.action_mask for s in steps]).astype(bool))
    action = torch.tensor([s.action for s in steps], dtype=torch.long)
    return g, mask, action


def _stack_buildlocation(steps: Sequence[FlatStep], cand_dim: Optional[int] = None
                         ) -> Tuple[torch.Tensor, torch.Tensor, torch.Tensor, torch.Tensor]:
    max_c = max(s.candidates.shape[0] for s in steps)
    g = torch.from_numpy(np.stack([s.policy_global for s in steps]).astype(np.float32))
    cand = np.zeros((len(steps), max_c, cand_dim or LAYOUT.cand), dtype=np.float32)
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
    entropy_attack: float = 0.0
    approx_kl: float = 0.0
    clip_fraction: float = 0.0
    kl_ref: float = 0.0
    explained_variance: float = 0.0
    stopped_early: bool = False
    minibatches: int = 0
    bc_loss: float = float("nan")


def explained_variance(values: np.ndarray, returns: np.ndarray) -> float:
    var_returns = float(np.var(returns))
    if var_returns < 1e-8:
        return 0.0
    return 1.0 - float(np.var(returns - values)) / var_returns


def ppo_update(bo_net: BuildOrderClassifier, bl_net: CandidateScorer, value_net: ValueMLP,
              ref_bo_net: BuildOrderClassifier, ref_bl_net: CandidateScorer,
              policy_opt: torch.optim.Optimizer, value_opt: torch.optim.Optimizer,
              flat_steps: List[FlatStep], cfg: PPOConfig, skip_policy: bool,
              teacher: Optional[Sequence[Tuple[np.ndarray, np.ndarray, int]]] = None,
              supply_net: Optional[BuildOrderClassifier] = None,
              ref_supply_net: Optional[BuildOrderClassifier] = None,
              attack_net: Optional[CandidateScorer] = None,
              ref_attack_net: Optional[CandidateScorer] = None) -> UpdateStats:
    """One iteration's PPO update over all collected (flattened, GAE-annotated) steps.

    `skip_policy=True` (value warm-up) runs value-only updates; the policy forward/ratio/KL
    sanity-check below still runs every minibatch (it validates worker<->learner logp
    consistency and is cheap), it just never calls `policy_opt.step()`.
    """
    dev = next(bo_net.parameters()).device  # learner device (see train_ppo.py --device)
    n = len(flat_steps)
    advantages = np.array([s.advantage for s in flat_steps], dtype=np.float32)
    adv_mean, adv_std = advantages.mean(), advantages.std()
    adv_norm = (advantages - adv_mean) / (adv_std + 1e-8)

    pre_values = np.array([s.old_value for s in flat_steps], dtype=np.float32)
    pre_returns = np.array([s.ret for s in flat_steps], dtype=np.float32)
    ev = explained_variance(pre_values, pre_returns)

    stats = UpdateStats(explained_variance=ev)
    sums: Dict[str, float] = {k: 0.0 for k in
                              ("policy_loss", "value_loss", "entropy_bo", "entropy_bl", "entropy_attack", "approx_kl",
                               "clip_fraction", "kl_ref")}
    counts: Dict[str, int] = {k: 0 for k in sums}

    teacher_t = None
    if teacher and cfg.bc_coef > 0:
        # Conditional on building: the teacher only ever says "build X", so the noOp class is masked
        # out of the imitation softmax. Otherwise imitation teaches the policy to never pass, and it
        # floods the map with sites (teacher run 1: 286 -> 9522 builds per episode).
        teacher_mask = np.stack([t[1] for t in teacher]).astype(bool)
        teacher_mask[:, -1] = False
        teacher_t = (torch.from_numpy(np.stack([t[0] for t in teacher]).astype(np.float32)).to(dev),
                     torch.from_numpy(teacher_mask).to(dev),
                     torch.tensor([t[2] for t in teacher], dtype=torch.long, device=dev))
    bc_sum, bc_count = 0.0, 0

    old_log_build: Dict[int, float] = {}
    if cfg.freeze_build_prob > 0:
        # log p(build) of the rollout policy (= the policy before this update, see the sanity check below).
        bo_idx = [i for i, s in enumerate(flat_steps) if s.kind == 0]
        with torch.no_grad():
            for start in range(0, len(bo_idx), 8192):
                part = bo_idx[start:start + 8192]
                g = torch.from_numpy(np.stack([flat_steps[i].policy_global for i in part]).astype(np.float32)).to(dev)
                lb, _ = log_build_noop(bo_net(g))
                old_log_build.update(zip(part, lb.cpu().numpy().tolist()))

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
            mb_adv = torch.from_numpy(adv_norm[idx]).to(dev)
            mb_ret = torch.from_numpy(pre_returns[idx]).to(dev)

            bo_mb = [s for s in mb if s.kind == 0]
            bl_mb = [s for s in mb if s.kind == 1]
            sup_mb = [s for s in mb if s.kind == 2] if supply_net is not None else []
            att_mb = [s for s in mb if s.kind == 3] if attack_net is not None else []
            entropies_att: List[torch.Tensor] = []

            new_logps, old_logps, ratios, clip_losses, entropies_bo, entropies_bl, kls = [], [], [], [], [], [], []
            freeze_terms: List[torch.Tensor] = []

            if bo_mb:
                g, mask, action = (t.to(dev) for t in _stack_buildorder(bo_mb))
                logits = bo_net(g)
                dist = torch.distributions.Categorical(logits=policy_logp_buildorder(logits, mask, cfg.policy_temperature))
                with torch.no_grad():
                    ref_logits = ref_bo_net(g)
                    ref_dist = torch.distributions.Categorical(
                        logits=policy_logp_buildorder(ref_logits, mask, cfg.policy_temperature))
                new_logp = dist.log_prob(action)
                old_logp = torch.tensor([s.old_logp for s in bo_mb], dtype=torch.float32, device=dev)
                adv = mb_adv[[i for i, s in enumerate(mb) if s.kind == 0]]
                if cfg.freeze_build_prob > 0:
                    # Type choice conditional on building only: noOp steps have ratio 1 and no gradient
                    # (their clip loss is the constant -adv), build steps drop the log p(build) factor.
                    log_build, log_noop = log_build_noop(logits)
                    is_build = action != NUM_BUILDORDER_CLASSES - 1
                    bo_pos = [i for i, s in enumerate(mb) if s.kind == 0]
                    old_lb = torch.tensor([old_log_build[int(idx[i])] for i in bo_pos], dtype=torch.float32, device=dev)
                    log_ratio = torch.where(is_build, (new_logp - log_build) - (old_logp - old_lb),
                                            torch.zeros_like(new_logp))
                    ratio = torch.exp(log_ratio)
                    with torch.no_grad():
                        ref_lb, ref_ln = log_build_noop(ref_logits)
                    bern_kl = (torch.exp(ref_ln) * (ref_ln - log_noop) + torch.exp(ref_lb) * (ref_lb - log_build))
                    freeze_terms.append(bern_kl)
                else:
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
                g, cand, mask, action = (t.to(dev) for t in _stack_buildlocation(bl_mb))
                dist = _masked_buildlocation_dist(bl_net, g, cand, mask, cfg.policy_temperature)
                with torch.no_grad():
                    ref_dist = _masked_buildlocation_dist(ref_bl_net, g, cand, mask, cfg.policy_temperature)
                new_logp = dist.log_prob(action)
                old_logp = torch.tensor([s.old_logp for s in bl_mb], dtype=torch.float32, device=dev)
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

            if sup_mb:
                g, mask, action = (t.to(dev) for t in _stack_buildorder(sup_mb))
                dist = _masked_supply_dist(supply_net, g, mask, cfg.policy_temperature)
                with torch.no_grad():
                    ref_dist = _masked_supply_dist(ref_supply_net, g, mask, cfg.policy_temperature)
                new_logp = dist.log_prob(action)
                old_logp = torch.tensor([s.old_logp for s in sup_mb], dtype=torch.float32, device=dev)
                adv = mb_adv[[i for i, s in enumerate(mb) if s.kind == 2]]
                ratio = torch.exp(new_logp - old_logp)
                clipped = torch.clamp(ratio, 1 - cfg.clip, 1 + cfg.clip) * adv
                new_logps.append(new_logp)
                old_logps.append(old_logp)
                ratios.append(ratio)
                clip_losses.append(-torch.min(ratio * adv, clipped))
                entropies_bo.append(dist.entropy())
                kls.append(categorical_kl(dist, ref_dist))

            if att_mb:
                g, cand, mask, action = (t.to(dev) for t in _stack_buildlocation(att_mb, ATTACK_CANDIDATE_DIM))
                dist = _masked_buildlocation_dist(attack_net, g, cand, mask, cfg.policy_temperature)
                with torch.no_grad():
                    ref_dist = _masked_buildlocation_dist(ref_attack_net, g, cand, mask, cfg.policy_temperature)
                new_logp = dist.log_prob(action)
                old_logp = torch.tensor([s.old_logp for s in att_mb], dtype=torch.float32, device=dev)
                adv = mb_adv[[i for i, s in enumerate(mb) if s.kind == 3]]
                ratio = torch.exp(new_logp - old_logp)
                clipped = torch.clamp(ratio, 1 - cfg.clip, 1 + cfg.clip) * adv
                new_logps.append(new_logp)
                old_logps.append(old_logp)
                ratios.append(ratio)
                clip_losses.append(-torch.min(ratio * adv, clipped))
                entropies_att.append(dist.entropy())
                kls.append(categorical_kl(dist, ref_dist))

            if not ratios:  # no policy step in this minibatch (e.g. attack-only training, value steps only)
                continue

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
            entropy_att_mean = float(torch.cat(entropies_att).mean().item()) if entropies_att else 0.0
            all_entropy = torch.cat(entropies_bo + entropies_bl + entropies_att)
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
                if freeze_terms:
                    policy_loss = policy_loss + cfg.freeze_build_prob * torch.cat(freeze_terms).mean()
                if teacher_t is not None:
                    # Imitation of the guard's forced builds (DAgger with a rule as the expert).
                    pick = torch.randint(0, teacher_t[0].shape[0], (min(cfg.bc_minibatch, teacher_t[0].shape[0]),),
                                         device=dev)
                    bc_dist = _masked_buildorder_dist(bo_net, teacher_t[0][pick], teacher_t[1][pick])
                    bc_loss = -bc_dist.log_prob(teacher_t[2][pick]).mean()
                    policy_loss = policy_loss + cfg.bc_coef * bc_loss
                    bc_sum += float(bc_loss.item())
                    bc_count += 1
                policy_opt.zero_grad()
                if policy_loss.requires_grad:  # False with a frozen BuildOrder and a BL-free minibatch
                    policy_loss.backward()
                nn.utils.clip_grad_norm_(
                    list(bo_net.parameters()) + list(bl_net.parameters())
                    + (list(supply_net.parameters()) if supply_net is not None else [])
                    + (list(attack_net.parameters()) if attack_net is not None else []), cfg.max_grad_norm)
                policy_opt.step()
            else:
                policy_loss = clip_loss_mean - cfg.ent_coef * entropy_mean + cfg.kl_coef * kl_ref_mean

            if not stop:
                vg, vctx = (t.to(dev) for t in _stack_value_inputs(mb))
                value_pred = value_forward(value_net, vg, vctx)
                value_loss = nn.functional.mse_loss(value_pred, mb_ret)
                value_opt.zero_grad()
                value_loss.backward()
                nn.utils.clip_grad_norm_(value_net.parameters(), cfg.max_grad_norm)
                value_opt.step()
            else:
                with torch.no_grad():
                    vg, vctx = (t.to(dev) for t in _stack_value_inputs(mb))
                    value_pred = value_forward(value_net, vg, vctx)
                    value_loss = nn.functional.mse_loss(value_pred, mb_ret)

            sums["policy_loss"] += float(policy_loss.item())
            sums["value_loss"] += float(value_loss.item())
            sums["entropy_bo"] += entropy_bo_mean
            sums["entropy_bl"] += entropy_bl_mean
            sums["entropy_attack"] += entropy_att_mean
            sums["approx_kl"] += approx_kl
            sums["clip_fraction"] += clip_fraction
            sums["kl_ref"] += kl_ref_mean
            for k in counts:
                counts[k] += 1
            stats.minibatches += 1

    for k in sums:
        setattr(stats, k, sums[k] / max(counts[k], 1))
    if bc_count:
        stats.bc_loss = bc_sum / bc_count
    return stats
