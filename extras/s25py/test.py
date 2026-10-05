#!/usr/bin/env python3
"""Minimal smoke test for the s25py PPO bridge.

Drives a single episode with a random policy (NoOp most of the time, occasionally
trying to build a Woodcutter) to exercise both decision types (BuildOrder and
BuildLocation) and confirm the bridge produces sane observations/rewards without
crashing. See Readme.md for required environment setup (RTTR_PREFIX_DIR, etc.).
"""

import random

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
    while not result.terminated and not result.truncated:
        obs = result.observation
        if obs.type == s25py.ObservationType.BuildOrder:
            if random.random() < 0.3:
                action = s25py.Action(s25py.ActionType.BuildOrder, int(s25py.BuildingType.Woodcutter))
            else:
                action = s25py.Action(s25py.ActionType.BuildOrder, s25py.NO_OP)
        elif obs.type == s25py.ObservationType.BuildLocation:
            choice = random.randrange(obs.numCandidates) if obs.numCandidates > 0 else s25py.NO_OP
            action = s25py.Action(s25py.ActionType.BuildLocation, choice)
        else:
            raise RuntimeError(f"Unexpected observation type: {obs.type}")

        result = env.step(action)
        total_reward += result.reward
        steps += 1

    print(f"Episode finished after {steps} decisions: terminated={result.terminated} "
          f"truncated={result.truncated} total_reward={total_reward:.3f}")


if __name__ == "__main__":
    main()
