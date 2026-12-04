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

import faulthandler
import multiprocessing
import os
import time
from concurrent.futures import ProcessPoolExecutor, as_completed
from concurrent.futures.process import BrokenProcessPool
from dataclasses import dataclass, field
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

POLICY_MODES = ("sample", "sample_type", "runtime")


def discount_for(gamma: float, gf: int, next_gf: int) -> float:
    return float(gamma ** ((next_gf - gf) / DISCOUNT_UNIT_GF))


def lambda_factor(lam: float, gf: int, next_gf: int, mode: str) -> float:
    """GAE lambda between two decisions: per decision ("decision") or per game time ("gametime",
    same units as discount_for)."""
    if mode == "decision":
        return lam
    if mode == "gametime":
        return float(lam ** ((next_gf - gf) / DISCOUNT_UNIT_GF))
    raise ValueError(f"unknown lambda mode {mode!r}")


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


def relative_military_phi(own: np.ndarray, opponent: Optional[np.ndarray], coef: float) -> float:
    """Extra potential coef * log((own + c) / (opponent + c)) of the military metric (rank-weighted
    soldiers), clipped to +-2: the absolute military in Phi lets PPO trade soldiers for land as long as
    nobody fights; relative to the opponent, falling behind costs."""
    if not coef or opponent is None or len(opponent) == 0:
        return 0.0
    from .metrics import METRIC_NAMES
    m = METRIC_NAMES.index("military")
    return float(coef * np.clip(np.log((own[m] + 10.0) / (opponent[m] + 10.0)), -2.0, 2.0))


def shaped_reward(prev_phi: float, metrics: np.ndarray, gf: int, terminal_reward: float,
                  norm_stats: NormStats, weight_vec: np.ndarray, discount: float,
                  terminal_coef: float, phi_extra: float = 0.0) -> Tuple[float, float]:
    """r_t = discount_t * Phi(s_{t+1}) - Phi(s_t) + terminal_coef * terminal_reward, with
    discount_t = discount_for(gamma, gf_t, gf_{t+1}).

    `prev_phi` = Phi(s_t) (from the previous step, or the reset() result for t=0); `metrics`/`gf`
    describe s_{t+1} (the StepResult returned by the env.step() call that just resolved this
    decision). Returns (reward, Phi(s_{t+1})) so the caller can feed the latter back in as the
    next step's `prev_phi`.
    """
    phi_next = phi_single(metrics, gf, norm_stats, weight_vec) + phi_extra
    reward = discount * phi_next - prev_phi + terminal_coef * terminal_reward
    return reward, phi_next


@dataclass
class Step:
    """One recorded BuildOrder or BuildLocation decision."""
    kind: int  # 0 = BuildOrder, 1 = BuildLocation
    policy_global: np.ndarray  # [196] (BO) or [84] (BL)
    action_mask: Optional[np.ndarray]  # [41] bool, BO only
    candidates: Optional[np.ndarray]  # [C, LAYOUT.cand], BL only
    building_type: int  # BL only (meaningless for BO)
    value_global: np.ndarray  # [196], always the BuildOrder global of the current state
    value_ctx: int  # -1 for BO steps, buildingType for BL steps
    action: int
    logp: float
    value: float
    reward: float = 0.0
    gf: int = 0
    discount: float = 1.0  # to the next step (or the bootstrap state), see discount_for()
    next_gf: int = 0  # GF of the next step (or the bootstrap state), for game-time lambda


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
    seed: int = 0
    map_path: str = ""
    # Diagnostics (see PpoPlayer::BuildingSiteStats).
    sites_queued: int = 0
    sites_added: int = 0
    sites_failed: int = 0
    sites_unconnectable: int = 0
    bo_steps: int = 0
    noop_steps: int = 0
    type_counts: Optional[np.ndarray] = None  # [NUM_BUILDORDER_CLASSES], chosen BO actions
    opponent_final_metrics: Optional[np.ndarray] = None  # first non-PPO player, at episode end
    opponent_final_phi: float = 0.0
    # Imitation targets: BuildOrder types forced by a rule-based guard (settings.supplyGuard), as
    # (policy_global, action_mask, action). Not policy samples, so not part of `steps`.
    teacher_steps: List[Tuple[np.ndarray, np.ndarray, int]] = field(default_factory=list)
    # ModelSupply decisions: (global, action_mask, action (-1 without a supply model), rule label, gf).
    supply_steps: List[Tuple[np.ndarray, np.ndarray, int, int, int]] = field(default_factory=list)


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
    import signal as _signal
    # A graceful stop (Ctrl+C or jobs.py stop -> SIGINT to the whole process group) is handled by
    # the learner, which finishes the current iteration; workers must keep running until then.
    _signal.signal(_signal.SIGINT, _signal.SIG_IGN)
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
    if not hasattr(s25py, "GameEnvironment"):
        # extras/ is on sys.path, so extras/s25py/ is picked up as a namespace package when the
        # compiled module doesn't match this interpreter (e.g. built for 3.10, running 3.12).
        raise RuntimeError(f"No usable compiled s25py in {lib_dir} for Python "
                           f"{sys.version_info.major}.{sys.version_info.minor}; run with the "
                           f"interpreter s25py was built for, e.g. `UV_PYTHON=3.10 ./train_ppo.py ...`")

    if list(s25py.ECONOMY_METRIC_NAMES) != list(__import__("common.metrics", fromlist=["METRIC_NAMES"]).METRIC_NAMES):
        raise RuntimeError("s25py.ECONOMY_METRIC_NAMES != common/metrics.py's METRIC_NAMES -- "
                            "the Python metrics mirror is out of date, see AGENTS.md -> Chapter 2.")

    _WORKER_ENV = s25py.GameEnvironment()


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
    s25py = globals()["s25py"]
    env = _WORKER_ENV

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


_POLICY_DIR = None  # per-worker temp dir for the .bin policies handed to the C++ actor


def _collect_beowulf_episode_task(task: dict) -> EpisodeResult:
    """Like _collect_episode_task, but the episode is played by the AIJH-based beowulf::Beowulf in
    training mode inside the C++ game (s25py.GameEnvironment.run_episode): it samples every decision
    from the current policies (exported as .bin) and records it. Log-probabilities, values and the
    shaped rewards are computed here afterwards with the same networks, so the learner sees the same
    Step objects as with the step-by-step PpoPlayer bridge."""
    global _POLICY_DIR
    import tempfile
    from .export import export_buildorder_model, export_model
    s25py = globals()["s25py"]
    env = _WORKER_ENV

    if "layout" in task:
        set_layout(**task["layout"])
    bo_net, bl_net, value_net = build_networks(task["hidden_bo"], task["hidden_bl"], task["hidden_value"])
    bo_net.load_state_dict(task["bo_state"])
    bl_net.load_state_dict(task["bl_state"])
    value_net.load_state_dict(task["value_state"])
    for net in (bo_net, bl_net, value_net):
        net.eval()
    if _POLICY_DIR is None:
        _POLICY_DIR = tempfile.mkdtemp(prefix="beowulf_ppo_policy_")
    bo_prefix = os.path.join(_POLICY_DIR, "buildorder_model")
    bl_prefix = os.path.join(_POLICY_DIR, "buildlocation_model")
    export_buildorder_model(bo_net, bo_prefix, LAYOUT.bo_global, NUM_BUILDORDER_CLASSES,
                            feature_version=LAYOUT.bo_version)
    export_model(bl_net, bl_prefix, LAYOUT.bl_global, LAYOUT.cand, feature_version=LAYOUT.bl_version)
    # Learned supply decision (ModelSupply) as a third policy, if the learner trains one.
    supply_net = None
    if task.get("supply_state") is not None:
        supply_net = BuildOrderClassifier(task["supply_dim"], NUM_BUILDORDER_CLASSES, task["hidden_supply"])
        supply_net.load_state_dict(task["supply_state"])
        supply_net.eval()
        export_buildorder_model(supply_net, os.path.join(_POLICY_DIR, "supply_model"), task["supply_dim"],
                                NUM_BUILDORDER_CLASSES, feature_version=LAYOUT.bo_version)

    norm_stats = NormStats(gfs=task["norm_gfs"], mean=task["norm_mean"], std=task["norm_std"])
    weight_vec = task["weight_vec"]
    gamma = task["gamma"]
    terminal_coef = task["terminal_coef"]
    sampling = task.get("policy_mode", "sample") == "sample"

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
    settings.supplyGuard = bool(task.get("supply_guard", False))
    settings.expansionGuard = bool(task.get("expansion_guard", False))
    if supply_net is not None:
        settings.supplyModel = os.path.join(_POLICY_DIR, "supply_model.bin")
    elif task.get("supply_model"):
        settings.supplyModel = task["supply_model"]
    settings.recordDecisions = bool(task.get("record_decisions", False))
    temperature = float(task.get("policy_temperature", 0.0))
    settings.policyTemperature = temperature

    t_start = time.time()
    rec = env.run_episode(settings, bo_prefix + ".bin", bl_prefix + ".bin", sampling)
    teacher_steps = [(np.asarray(r.global_, dtype=np.float32), np.asarray(r.action_mask, dtype=np.float32) > 0.5,
                      int(r.action)) for r in rec.steps if r.teacher]
    # Supply decisions (kind 2, ModelSupply) are not PPO steps of the BuildOrder/BuildLocation policies.
    supply_steps = [(np.asarray(r.global_, dtype=np.float32), np.asarray(r.action_mask, dtype=np.float32) > 0.5,
                     int(r.action), int(r.teacher_action), int(r.gf)) for r in rec.steps if r.kind == 2]
    # With a trained supply net its sampled decisions are PPO steps too (kind 2), in time order.
    rl_recs = [r for r in rec.steps if not r.teacher
               and (r.kind != 2 or (supply_net is not None and sampling and r.action >= 0))]
    steps: List[Step] = []
    type_counts = np.zeros(NUM_BUILDORDER_CLASSES, dtype=np.int64)
    noop = NUM_BUILDORDER_CLASSES - 1
    with torch.no_grad():
        for r in rl_recs:
            global_np = np.asarray(r.global_, dtype=np.float32)
            # Supply observations carry extra timer inputs after the BuildOrder global.
            value_global = np.asarray(r.value_global, dtype=np.float32)[:LAYOUT.bo_global]
            if r.kind == 2:
                mask_np = np.asarray(r.action_mask, dtype=np.float32) > 0.5
                logits = supply_net(torch.from_numpy(global_np).unsqueeze(0))
                logp = policy_logp_tempered(logits, torch.from_numpy(mask_np).unsqueeze(0), temperature)
                steps.append(Step(kind=2, policy_global=global_np, action_mask=mask_np, candidates=None,
                                  building_type=-1, value_global=value_global, value_ctx=-1, action=int(r.action),
                                  logp=float(logp[0, r.action]), value=0.0, gf=int(r.gf)))
            elif r.kind == 0:
                mask_np = np.asarray(r.action_mask, dtype=np.float32) > 0.5
                logits = bo_net(torch.from_numpy(global_np).unsqueeze(0))
                logp = policy_logp_buildorder(logits, torch.from_numpy(mask_np).unsqueeze(0), temperature)
                type_counts[r.action] += 1
                steps.append(Step(kind=0, policy_global=global_np, action_mask=mask_np, candidates=None,
                                  building_type=-1, value_global=value_global, value_ctx=-1, action=int(r.action),
                                  logp=float(logp[0, r.action]), value=0.0, gf=int(r.gf)))
            else:
                cand = np.asarray(r.candidates, dtype=np.float32).reshape(r.numCandidates, r.candidateFeatureDim)
                cand_mask = torch.ones((1, cand.shape[0]), dtype=torch.bool)
                scores = bl_net(torch.from_numpy(global_np).unsqueeze(0), torch.from_numpy(cand).unsqueeze(0), cand_mask)
                logp = policy_logp_tempered(scores, cand_mask, temperature)
                steps.append(Step(kind=1, policy_global=global_np, action_mask=None, candidates=cand,
                                  building_type=int(r.buildingType), value_global=value_global,
                                  value_ctx=int(r.buildingType), action=int(r.action),
                                  logp=float(logp[0, r.action]), value=0.0, gf=int(r.gf)))
        if steps:
            vg = torch.from_numpy(np.stack([s.value_global for s in steps]))
            ctx = torch.from_numpy(np.stack([make_context_onehot(VALUE_CONTEXT_DIM, None if s.value_ctx < 0 else s.value_ctx)
                                             for s in steps]))
            values = value_forward(value_net, vg, ctx).reshape(-1).numpy()
            for s, v in zip(steps, values):
                s.value = float(v)
        if rec.truncated and not rec.terminated:
            bootstrap_value = float(value_forward(
                value_net, torch.from_numpy(np.asarray(rec.final_global, dtype=np.float32)).unsqueeze(0),
                torch.from_numpy(make_context_onehot(VALUE_CONTEXT_DIM, None)).unsqueeze(0)).item())
        else:
            bootstrap_value = 0.0

    # Shaped rewards between consecutive decisions (the next state of the last step is the episode end).
    terminal_reward = 1.0 if rec.won else (-1.0 if rec.lost else 0.0)
    metrics = [np.asarray(r.metrics, dtype=np.float32) for r in rl_recs]
    final_metrics = np.asarray(rec.final_metrics, dtype=np.float32)
    rel_coef = task.get("relative_military_coef", 0.0)
    opp_metrics = [np.asarray(getattr(r, "opponent_metrics", []), dtype=np.float32) for r in rl_recs]
    opp_final = np.asarray(rec.opponent_metrics, dtype=np.float32)
    prev_phi = (phi_single(metrics[0], rl_recs[0].gf, norm_stats, weight_vec)
                + relative_military_phi(metrics[0], opp_metrics[0], rel_coef)) if steps else \
        phi_single(final_metrics, rec.gf, norm_stats, weight_vec)
    for i, s in enumerate(steps):
        last = i + 1 == len(steps)
        next_gf = int(rec.gf) if last else int(rl_recs[i + 1].gf)
        next_metrics = final_metrics if last else metrics[i + 1]
        next_opp = opp_final if last else opp_metrics[i + 1]
        s.discount = discount_for(gamma, s.gf, next_gf)
        s.next_gf = next_gf
        s.reward, prev_phi = shaped_reward(prev_phi, next_metrics, next_gf, terminal_reward if last else 0.0,
                                           norm_stats, weight_vec, s.discount, terminal_coef,
                                           relative_military_phi(next_metrics, next_opp, rel_coef))
    final_phi = prev_phi if steps else phi_single(final_metrics, rec.gf, norm_stats, weight_vec)

    return EpisodeResult(
        steps=steps,
        bootstrap_value=bootstrap_value,
        total_shaped_return=float(sum(s.reward for s in steps)),
        final_phi=final_phi,
        final_metrics=final_metrics,
        buildings_placed=sum(1 for s in steps if s.kind == 1),
        won=bool(rec.won),
        terminated=bool(rec.terminated),
        truncated=bool(rec.truncated),
        num_steps=len(steps),
        wall_time=time.time() - t_start,
        ppo_player_id=ppo_player_id,
        map_path=task["map_path"],
        seed=task["seed"],
        opponent_final_metrics=np.asarray(rec.opponent_metrics, dtype=np.float32),
        opponent_final_phi=(phi_single(np.asarray(rec.opponent_metrics, dtype=np.float32), rec.gf, norm_stats,
                                       weight_vec) if len(rec.opponent_metrics) else float("nan")),
        sites_queued=int(rec.buildingSitesOrdered + rec.buildingSitesRefunded),
        sites_added=int(rec.buildingSitesOrdered),
        sites_failed=int(rec.buildingSitesRefunded),
        sites_unconnectable=0,
        teacher_steps=teacher_steps,
        supply_steps=supply_steps,
        bo_steps=int(sum(1 for s in steps if s.kind == 0)),
        noop_steps=int(type_counts[noop]),
        type_counts=type_counts,
    )


def _run_task(task: dict) -> EpisodeResult:
    if task.get("actor", "beowulf") == "beowulf":
        return _collect_beowulf_episode_task(task)
    return _collect_episode_task(task)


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
            futures = {self._executor.submit(_run_task, t): t for t in pending}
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
                f.write(" ".join(f"{t['seed']}:{t['episode_index'] % 2}:{t['map_path']}" for t in pending) + "\n")
            self._executor.shutdown(wait=False, cancel_futures=True)
            self._executor = self._create()
            for t in pending:
                t["seed"] = (t["seed"] + self.RetrySeedOffset) % 2**32
        raise RuntimeError(f"Episodes still crashing after {self.max_retries} retries")

    def close(self) -> None:
        self._executor.shutdown(wait=True)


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


def _stack_buildlocation(steps: Sequence[FlatStep]) -> Tuple[torch.Tensor, torch.Tensor, torch.Tensor, torch.Tensor]:
    max_c = max(s.candidates.shape[0] for s in steps)
    g = torch.from_numpy(np.stack([s.policy_global for s in steps]).astype(np.float32))
    cand = np.zeros((len(steps), max_c, LAYOUT.cand), dtype=np.float32)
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
              ref_supply_net: Optional[BuildOrderClassifier] = None) -> UpdateStats:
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
                              ("policy_loss", "value_loss", "entropy_bo", "entropy_bl", "approx_kl",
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

            new_logps, old_logps, ratios, clip_losses, entropies_bo, entropies_bl, kls = [], [], [], [], [], [], []

            if bo_mb:
                g, mask, action = (t.to(dev) for t in _stack_buildorder(bo_mb))
                dist = _masked_buildorder_dist(bo_net, g, mask, cfg.policy_temperature)
                with torch.no_grad():
                    ref_dist = _masked_buildorder_dist(ref_bo_net, g, mask, cfg.policy_temperature)
                new_logp = dist.log_prob(action)
                old_logp = torch.tensor([s.old_logp for s in bo_mb], dtype=torch.float32, device=dev)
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
                    + (list(supply_net.parameters()) if supply_net is not None else []), cfg.max_grad_norm)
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
