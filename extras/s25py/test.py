#!/usr/bin/env python3
"""Minimal smoke test for the s25py PPO bridge.

Drives a single episode with a random policy (NoOp most of the time, occasionally
trying to build a Woodcutter) to exercise both decision types (BuildOrder and
BuildLocation) and confirm the bridge produces sane observations/rewards without
crashing. See Readme.md for required environment setup (RTTR_PREFIX_DIR, etc.).
"""

import random
import numpy as np

import s25py


def main():
    print(s25py.version())

    settings = s25py.GameSettings()
    settings.mapPath = "<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd"
    settings.aiTypes = [s25py.AIType.Beowulf, s25py.AIType.Default]
    settings.ppoPlayerId = 0  # player slot 0 is driven by this script, not AIFactory
    settings.maxGameFrames = 6000
    settings.objective = s25py.GameObjective.TotalDomination
    settings.randomSeed = 1
    settings.saveReplay = False

    env = s25py.GameEnvironment()
    result = env.reset(settings)

    steps = 0
    total_reward = 0.0
    builds_placed = 0
    last_buildorder_mask = None
    while not result.terminated and not result.truncated:
        obs = result.observation
        if obs.type == s25py.ObservationType.BuildOrder:
            # Observe action_mask and sample only valid building types (last index = NoOp)
            mask = np.array(obs.action_mask)
            last_buildorder_mask = mask.copy()
            valid_types = np.nonzero(mask[:s25py.NUM_BUILDING_TYPES])[0]
            if random.random() < 0.3 and len(valid_types) > 0:
                choice = int(random.choice(valid_types))
                action = s25py.Action(s25py.ActionType.BuildOrder, choice)
            else:
                action = s25py.Action(s25py.ActionType.BuildOrder, int(s25py.BUILD_ORDER_NOOP_INDEX))
        elif obs.type == s25py.ObservationType.BuildLocation:
            choice = random.randrange(obs.numCandidates) if obs.numCandidates > 0 else s25py.NO_OP
            # Count attempted placements (only BuildLocation actually queues a site)
            if choice >= 0 and choice < obs.numCandidates:
                builds_placed += 1
            action = s25py.Action(s25py.ActionType.BuildLocation, choice)
        else:
            raise RuntimeError(f"Unexpected observation type: {obs.type}")

        result = env.step(action)
        total_reward += result.reward
        steps += 1

    print(f"Episode finished after {steps} decisions: terminated={result.terminated} "
          f"truncated={result.truncated} total_reward={total_reward:.3f}")

    print(f"Builds placed (BuildLocation choices): {builds_placed}")
    print("Final metrics:", dict(zip(s25py.ECONOMY_METRIC_NAMES, list(result.metrics))))
    print(f"Final GF: {result.gf}  won={result.won}")

    assert len(result.observation.global_) > 0
    assert last_buildorder_mask is not None
    assert last_buildorder_mask.shape[0] == s25py.NUM_BUILDING_TYPES + 1
    assert last_buildorder_mask[-1] == 1.0


if __name__ == "__main__":
    main()
