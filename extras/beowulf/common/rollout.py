"""Rollout workers for PPO (beowulf actor): torch-free, so every worker process stays small.

The C++ actor (beowulf::Beowulf in training mode, s25py.GameEnvironment.run_episode) samples every
decision from the exported .bin policies and records it with its log-probability. The worker only
turns the recorded steps into Step objects with shaped rewards; values are filled in by the learner
(ppo.fill_values), which also exports the policies once per iteration (ppo.export_policy_files).
Importing torch here would cost every worker ~0.5 GB (measured), most of a worker's memory.

The legacy step-by-step PpoPlayer actor (task["actor"] == "ppoplayer") still runs in common/ppo.py
and imports torch on demand.
"""
from __future__ import annotations

import faulthandler
import os
import time
from concurrent.futures import ProcessPoolExecutor, as_completed
from concurrent.futures.process import BrokenProcessPool
import multiprocessing
import sys
from contextlib import contextmanager
from dataclasses import dataclass, field
from typing import List, Optional, Sequence, Tuple

import numpy as np

from .metrics import METRIC_NAMES
from .returns import NormStats, phi_single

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



def relative_military_phi(own: np.ndarray, opponent: Optional[np.ndarray], coef: float) -> float:
    """Extra potential coef * log((own + c) / (opponent + c)) of the military metric (rank-weighted
    soldiers), clipped to +-2: the absolute military in Phi lets PPO trade soldiers for land as long as
    nobody fights; relative to the opponent, falling behind costs."""
    if not coef or opponent is None or len(opponent) == 0:
        return 0.0
    from .metrics import METRIC_NAMES
    m = METRIC_NAMES.index("military")
    return float(coef * np.clip(np.log((own[m] + 10.0) / (opponent[m] + 10.0)), -2.0, 2.0))


def relative_land_phi(own: np.ndarray, opponent: Optional[np.ndarray], coef: float) -> float:
    """Extra potential coef * log((own + c) / (opponent + c)) of the land ("country") metric, clipped to +-2:
    the same quantity the timeout land reward scores at the end, as a dense signal between decisions
    (e.g. whether an attack gained or lost land relative to the opponent)."""
    if not coef or opponent is None or len(opponent) == 0:
        return 0.0
    from .metrics import METRIC_NAMES
    m = METRIC_NAMES.index("country")
    return float(coef * np.clip(np.log((own[m] + 50.0) / (opponent[m] + 50.0)), -2.0, 2.0))


def timeout_land_reward(own: np.ndarray, opponent: np.ndarray, scale: float) -> float:
    """tanh(scale * log(own land / opponent land)) from the "country" metric: +-1 like a win/loss for a
    clear land lead at the end of a truncated game, ~0 for a draw."""
    from .metrics import METRIC_NAMES
    c = METRIC_NAMES.index("country")
    return float(np.tanh(scale * np.log((own[c] + 1.0) / (opponent[c] + 1.0))))


# Each milestone pays once per game. Its reward falls linearly to zero at the deadline.
# Weapons in the engine's production statistic include swords and shields.
SUPPLY_MILESTONES = (
    ((("produced_boards", 30),), 25_000, 0.15),
    ((("produced_food", 10),), 35_000, 0.10),
    ((("mined_coal", 4), ("produced_iron", 4)), 45_000, 0.25),
    ((("produced_weapons", 2),), 55_000, 0.40),
    ((("produced_beer", 4), ("produced_weapons", 4)), 70_000, 0.50),
)


def supply_milestone_rewards(metrics: np.ndarray, frames: np.ndarray, scale: float) -> np.ndarray:
    """Assign the first observation of each new milestone to the preceding decision."""
    rewards = np.zeros(len(frames) - 1, dtype=np.float64)
    for targets, deadline, weight in SUPPLY_MILESTONES:
        before_deadline = int(np.searchsorted(frames, deadline))
        if before_deadline < 2:
            continue
        columns = [METRIC_NAMES.index(name) for name, _ in targets]
        thresholds = [value for _, value in targets]
        reached = np.flatnonzero(np.all(metrics[:before_deadline, columns] >= thresholds, axis=1))
        if len(reached) and reached[0] > 0:
            i = reached[0]
            rewards[i - 1] += scale * weight * (1.0 - frames[i] / deadline)
    return rewards


def sustained_supply_rewards(metrics, opponent, frames, record, horizon, scale):
    """Columns: mine deliveries, output, recruits, promotions, early chains, military lead."""
    rewards = np.zeros((len(frames) - 1, 6), dtype=np.float64)
    window = 10_000
    # Fixed horizon keeps the reward per window independent of the time of defeat/victory.
    ends = np.arange(window, frames[-1] + 1, window)
    idx = np.searchsorted(frames, ends)
    samples = np.r_[0, idx]
    weight = window / horizon

    def total(name):
        return metrics[:, METRIC_NAMES.index(name)] - metrics[0, METRIC_NAMES.index(name)]

    def events(times):
        counts = np.searchsorted(times, frames, side="right")
        return counts - counts[0]

    coal, ore, iron = (total(k) for k in ("mined_coal", "mined_iron_ore", "produced_iron"))
    recruits, promotions = events(record.recruit_frames), events(record.promotion_frames)
    food = events(record.mine_food_frames)

    def rate(series, target):
        return np.clip(np.diff(series[samples]) / target, 0, 1)

    def pay(column, values):
        # Sparse decisions can span several windows.
        np.add.at(rewards[:, column], idx - 1, weight * values)

    pay(0, 0.30 * np.minimum(rate(food, 6), rate(coal + ore, 6)))
    pay(1, 0.15 * (rate(coal, 8) + rate(ore, 4) + rate(iron, 4)))
    pay(2, 0.40 * rate(recruits, 3))
    pay(3, 0.30 * rate(promotions, 5))
    m = METRIC_NAMES.index("military")
    own, other = metrics[idx, m], opponent[idx, m]
    pay(5, (ends >= 50_000) * (own - other) / (own + other + 20))

    forging = (coal > 0) & (ore > 0) & (iron > 0)
    recruiting = forging & (total("produced_weapons") >= 2) & (total("produced_beer") > 0) & (recruits > 0)
    upgrading = (total("mined_gold_ore") > 0) & (total("produced_coins") > 0) & (promotions > 0)
    for chain, bonus in ((recruiting, 0.40), (upgrading, 0.20)):
        hits = np.flatnonzero(chain & (frames < 100_000))
        if hits.size:
            first = hits[0]
            rewards[first - 1, 4] += bonus * (1 - frames[first] / 100_000)
    return rewards * scale


def opening_examples(steps):
    """One auxiliary target per missing type, without forcing any rollout action."""
    from .feature_names import ALL_BUILDING_TYPES, build_order_names

    names = build_order_names(7)
    missing = {
        ALL_BUILDING_TYPES.index(name): (names.index(f"building_count[{name}]"),
                                         names.index(f"building_site_count[{name}]"))
        for name in ("Ironsmelter", "CoalMine", "IronMine")
    }
    for step in steps:
        if step.gf > 20_000 or not missing:
            break
        if step.kind != 0 or step.gf < 6_000 or step.action == NUM_BUILDORDER_CLASSES - 1:
            continue
        if len(step.policy_global) != len(names):
            raise ValueError("Opening examples require feature version 7")
        for action, (count, site) in list(missing.items()):
            if step.policy_global[count] or step.policy_global[site]:
                del missing[action]
            elif step.action_mask[action]:
                yield step.policy_global, step.action_mask, action
                del missing[action]
                break


def conversion_rewards(metrics, opponent, frames, record, horizon):
    """Reward an early smelter, throughput, recruitment and subsequent territory gains."""
    rewards = np.zeros(len(frames) - 1)

    def total(name):
        values = metrics[:, METRIC_NAMES.index(name)]
        return values - values[0]

    iron = total("produced_iron")
    for amount, deadline, bonus in ((1, 35_000, 0.65), (6, 50_000, 0.35)):
        hit = np.flatnonzero((iron >= amount) & (frames < deadline))
        if hit.size:
            i = hit[0]
            rewards[i - 1] += bonus * (1 - frames[i] / deadline)

    # Overlapping windows allow for transit and processing between buildings.
    ends = np.arange(20_000, frames[-1] + 1, 10_000)
    end = np.searchsorted(frames, ends)
    start = np.searchsorted(frames, ends - 20_000)

    def flow(series, target):
        return np.clip((series[end] - series[start]) / target, 0, 1)

    smelted = flow(iron, 10)
    forged = np.minimum(smelted, flow(total("produced_weapons"), 6))
    recruits = np.searchsorted(record.recruit_frames, frames, side="right")
    recruited = np.minimum(forged, flow(recruits, 3))
    # No separate mining bonus. An unproductive interval after startup costs points
    # even if a player never starts mining, so withholding inputs cannot help.
    stalled = (ends >= 40_000) & (smelted == 0)
    throughput = 0.5 * smelted + 0.4 * forged + 0.6 * recruited - 0.5 * stalled
    np.add.at(rewards, end - 1, throughput * 10_000 / horizon)

    # Count each change once. Losses of territory also count after production stalls.
    country = METRIC_NAMES.index("country")
    own, other = metrics[:, country], opponent[:, country]
    share = own / np.maximum(1, own + other)
    active = (iron > 0) & (total("produced_weapons") >= 2) & (recruits > recruits[0])
    rewards += 2 * np.diff(share) * active[:-1]
    return rewards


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
    kind: int  # 0 = BuildOrder, 1 = BuildLocation, 2 = Supply, 3 = Attack (candidates = wait + targets)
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
    attacks: int = 0  # attacks Beowulf launched (attack decisions other than wait)
    supply_bonus: float = 0.0
    sustained_components: tuple = (0.0,) * 6
    usable_land: int = 0  # owned land without water at the end (beowulf actor only)
    opponent_usable_land: int = 0
    # Imitation targets: BuildOrder types forced by a rule-based guard (settings.supplyGuard), as
    # (policy_global, action_mask, action). Not policy samples, so not part of `steps`.
    teacher_steps: List[Tuple[np.ndarray, np.ndarray, int]] = field(default_factory=list)
    # ModelSupply decisions: (global, action_mask, action (-1 without a supply model), rule label, gf).
    supply_steps: List[Tuple[np.ndarray, np.ndarray, int, int, int]] = field(default_factory=list)
    # BuildOrder global of the final state if the episode was truncated (value bootstrap, filled in by
    # the learner: ppo.fill_values), else None.
    bootstrap_global: Optional[np.ndarray] = None


# --- Worker (subprocess) ----------------------------------------------------------------------
# Set by _worker_init exactly once per worker process; module-level so the picklable task function
# below can reach it without capturing a closure (required for multiprocessing's "spawn" context).
_WORKER_ENV = None


def _worker_init(build_dir: str) -> None:
    """Pool initializer: point RttrConfig at the build dir, import s25py and construct ONE persistent GameEnvironment
    reused for every episode this worker process runs. See train_ppo.py's module docstring for
    why GameEnvironment must never be constructed in the main (learner) process."""
    global _WORKER_ENV
    import signal as _signal
    # A graceful stop (Ctrl+C or jobs.py stop -> SIGINT to the whole process group) is handled by
    # the learner, which finishes the current iteration; workers must keep running until then.
    _signal.signal(_signal.SIGINT, _signal.SIG_IGN)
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



_POLICY_DIR = None  # legacy: per-worker temp dir (see ppo._collect_episode_task)


def make_context_onehot(context_dim: int, committed_building_type: Optional[int]) -> np.ndarray:
    """Same as value_model.make_context_onehot (torch-free copy): index 0 = no commit, else 1 + type."""
    ctx = np.zeros((context_dim,), dtype=np.float32)
    ctx[0 if committed_building_type is None else 1 + int(committed_building_type)] = 1.0
    return ctx


def _collect_beowulf_episode_task(task: dict) -> EpisodeResult:
    """One episode played by beowulf::Beowulf (training mode) inside the C++ game with the policies the
    learner exported (task["policy_files"]). Log-probabilities come from the C++ sampler; values are
    left at 0 for the learner (ppo.fill_values), which also needs `bootstrap_global`."""
    s25py = globals()["s25py"]
    env = _WORKER_ENV
    files = task["policy_files"]
    bo_global_dim = int(task["layout"]["bo_global"])
    norm_stats = NormStats(gfs=task["norm_gfs"], mean=task["norm_mean"], std=task["norm_std"])
    weight_vec = task["weight_vec"]
    gamma = task["gamma"]
    terminal_coef = task["terminal_coef"]
    sampling = task.get("policy_mode", "sample") == "sample"
    trains_supply = bool(files.get("supply_trained"))
    trains_attack = bool(files.get("attack_trained"))
    # Attack-only RL: the attack decision is sampled while BuildOrder/BuildLocation keep their runtime decoding.
    attack_sample = bool(task.get("attack_sample", False))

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
    if files.get("supply"):
        settings.supplyModel = files["supply"]
    elif task.get("supply_model"):
        settings.supplyModel = task["supply_model"]
    settings.recordDecisions = bool(task.get("record_decisions", False)) or attack_sample
    if files.get("attack"):
        settings.attackModel = files["attack"]
    settings.attackSampling = attack_sample
    settings.maxOpenSites = int(task.get("max_open_sites", 0))
    if task.get("unified_construction"):
        settings.unifiedConstruction = True
    settings.policyTemperature = float(task.get("policy_temperature", 0.0))

    t_start = time.time()
    rec = env.run_episode(settings, files["bo"], files["bl"], sampling)
    teacher_steps = [(np.asarray(r.global_, dtype=np.float32), np.asarray(r.action_mask, dtype=np.float32) > 0.5,
                      int(r.action)) for r in rec.steps if r.teacher]
    supply_steps = [(np.asarray(r.global_, dtype=np.float32), np.asarray(r.action_mask, dtype=np.float32) > 0.5,
                     int(r.action), int(r.teacher_action), int(r.gf)) for r in rec.steps if r.kind == 2]
    # Supply decisions (kind 2) are PPO steps only if the learner trains the supply net.
    # Attack decisions (kind 3) are PPO steps only if the learner trains the attack net and they were sampled.
    attack_sampled = sampling or attack_sample
    num_attacks = sum(1 for r in rec.steps if r.kind == 3 and r.action > 0)
    rl_recs = [r for r in rec.steps if not r.teacher
               and (r.kind != 2 or (trains_supply and sampling and r.action >= 0))
               and (r.kind != 3 or (trains_attack and attack_sampled and r.action >= 0))]
    steps: List[Step] = []
    type_counts = np.zeros(NUM_BUILDORDER_CLASSES, dtype=np.int64)
    noop = NUM_BUILDORDER_CLASSES - 1
    for r in rl_recs:
        global_np = np.asarray(r.global_, dtype=np.float32)
        # Supply observations carry extra timer inputs after the BuildOrder global.
        value_global = np.asarray(r.value_global, dtype=np.float32)[:bo_global_dim]
        if r.kind in (0, 2):
            mask_np = np.asarray(r.action_mask, dtype=np.float32) > 0.5
            if r.kind == 0:
                type_counts[r.action] += 1
            steps.append(Step(kind=int(r.kind), policy_global=global_np, action_mask=mask_np, candidates=None,
                              building_type=-1, value_global=value_global, value_ctx=-1, action=int(r.action),
                              logp=float(r.log_prob), value=0.0, gf=int(r.gf)))
        elif r.kind == 3:
            cand = np.asarray(r.candidates, dtype=np.float32).reshape(r.numCandidates, r.candidateFeatureDim)
            steps.append(Step(kind=3, policy_global=global_np, action_mask=None, candidates=cand,
                              building_type=-1, value_global=value_global, value_ctx=-1, action=int(r.action),
                              logp=float(r.log_prob), value=0.0, gf=int(r.gf)))
        else:
            cand = np.asarray(r.candidates, dtype=np.float32).reshape(r.numCandidates, r.candidateFeatureDim)
            steps.append(Step(kind=1, policy_global=global_np, action_mask=None, candidates=cand,
                              building_type=int(r.buildingType), value_global=value_global,
                              value_ctx=int(r.buildingType), action=int(r.action),
                              logp=float(r.log_prob), value=0.0, gf=int(r.gf)))
    if sampling and task.get("opening_examples"):
        teacher_steps.extend(opening_examples(steps))
    bootstrap_global = (np.asarray(rec.final_global, dtype=np.float32)
                        if rec.truncated and not rec.terminated else None)

    # Shaped rewards between consecutive decisions (the next state of the last step is the episode end).
    terminal_reward = 1.0 if rec.won else (-1.0 if rec.lost else 0.0)
    conversion = task.get("conversion_reward", False)
    if conversion:
        # Domination can end the game before the loser is marked defeated.
        terminal_reward = 1.0 if rec.won else (-1.0 if rec.terminated or rec.lost else 0.0)
        bootstrap_global = None
    metrics = [np.asarray(r.metrics, dtype=np.float32) for r in rl_recs]
    final_metrics = np.asarray(rec.final_metrics, dtype=np.float32)
    timeout_land_scale = float(task.get("timeout_land_reward", 0.0))
    usable_land, opponent_usable_land = int(getattr(rec, "usable_land", 0)), int(getattr(rec, "opponent_usable_land", 0))
    if timeout_land_scale > 0 and bootstrap_global is not None and len(rec.opponent_metrics):
        # Score-like end of a truncated game (the benchmark counts a timeout as won if ahead on land):
        # tanh(scale * log(own land / opponent land)) as terminal reward, no value bootstrap. "usable" land
        # leaves out water (the engine's land statistic counts it, so claiming a lake would pay).
        if task.get("timeout_land_metric", "country") == "usable":
            terminal_reward = float(np.tanh(timeout_land_scale * np.log((usable_land + 1.0) / (opponent_usable_land + 1.0))))
        else:
            terminal_reward = timeout_land_reward(final_metrics, np.asarray(rec.opponent_metrics, dtype=np.float32),
                                                  timeout_land_scale)
        bootstrap_global = None
    rel_coef = task.get("relative_military_coef", 0.0)
    land_coef = task.get("relative_land_coef", 0.0)

    def relative_phi(own, opp):
        return relative_military_phi(own, opp, rel_coef) + relative_land_phi(own, opp, land_coef)
    opp_metrics = [np.asarray(getattr(r, "opponent_metrics", []), dtype=np.float32) for r in rl_recs]
    opp_final = np.asarray(rec.opponent_metrics, dtype=np.float32)
    prev_phi = (phi_single(metrics[0], rl_recs[0].gf, norm_stats, weight_vec)
                + relative_phi(metrics[0], opp_metrics[0])) if steps else \
        phi_single(final_metrics, rec.gf, norm_stats, weight_vec)
    supply_scale = task.get("supply_milestone_reward", 0.0)
    supply_rewards = (supply_milestone_rewards(np.stack([*metrics, final_metrics]),
                                             np.array([s.gf for s in steps] + [int(rec.gf)]), supply_scale)
                      if steps and supply_scale else None)
    if conversion and steps:
        supply_rewards = conversion_rewards(
            np.stack([*metrics, final_metrics]), np.stack([*opp_metrics, opp_final]),
            np.array([s.gf for s in steps] + [int(rec.gf)]), rec, task["max_gf"])
    sustained = None
    if steps and task.get("sustained_supply_reward"):
        sustained = sustained_supply_rewards(
            np.stack([*metrics, final_metrics]), np.stack([*opp_metrics, opp_final]),
            np.array([s.gf for s in steps] + [int(rec.gf)]), rec, task["max_gf"], task["sustained_supply_reward"])
    for i, s in enumerate(steps):
        last = i + 1 == len(steps)
        next_gf = int(rec.gf) if last else int(rl_recs[i + 1].gf)
        next_metrics = final_metrics if last else metrics[i + 1]
        next_opp = opp_final if last else opp_metrics[i + 1]
        s.discount = discount_for(gamma, s.gf, next_gf)
        s.next_gf = next_gf
        s.reward, prev_phi = shaped_reward(prev_phi, next_metrics, next_gf, terminal_reward if last else 0.0,
                                           norm_stats, weight_vec, s.discount, terminal_coef,
                                           relative_phi(next_metrics, next_opp))
        if sustained is not None:
            s.reward += float(sustained[i].sum())
        if supply_rewards is not None:
            s.reward += float(supply_rewards[i])
    final_phi = prev_phi if steps else phi_single(final_metrics, rec.gf, norm_stats, weight_vec)

    return EpisodeResult(
        steps=steps,
        bootstrap_value=0.0,
        bootstrap_global=bootstrap_global,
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
        opponent_final_metrics=opp_final,
        opponent_final_phi=(phi_single(opp_final, rec.gf, norm_stats, weight_vec)
                            if len(rec.opponent_metrics) else float("nan")),
        sites_queued=int(rec.buildingSitesOrdered + rec.buildingSitesRefunded),
        sites_added=int(rec.buildingSitesOrdered),
        sites_failed=int(rec.buildingSitesRefunded),
        sites_unconnectable=0,
        usable_land=usable_land,
        opponent_usable_land=opponent_usable_land,
        teacher_steps=teacher_steps,
        supply_steps=supply_steps,
        bo_steps=int(sum(1 for s in steps if s.kind == 0)),
        attacks=int(num_attacks),
        sustained_components=tuple(sustained.sum(axis=0)) if sustained is not None else (0.0,) * 6,
        supply_bonus=float(supply_rewards.sum()) if supply_rewards is not None else 0.0,
        noop_steps=int(type_counts[noop]),
        type_counts=type_counts,
    )


def _run_task(task: dict) -> EpisodeResult:
    if task.get("actor", "beowulf") == "beowulf":
        return _collect_beowulf_episode_task(task)
    from .ppo import _collect_episode_task  # legacy PpoPlayer actor (imports torch)
    return _collect_episode_task(task)


@contextmanager
def _without_main_import():
    """"spawn" re-imports the parent's main script in every new worker (to unpickle objects defined
    there). The learner scripts import torch, which would cost each worker ~0.5 GB; the tasks only
    reference this module, so hide the script while workers are started."""
    main = sys.modules["__main__"]
    path = main.__dict__.pop("__file__", None)
    try:
        yield
    finally:
        if path is not None:
            main.__file__ = path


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
            with _without_main_import():  # submit() starts the worker processes on demand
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


