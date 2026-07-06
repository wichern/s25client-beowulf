#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.12"
# dependencies = [
#     "numpy",
#     "torch",
# ]
# ///


import numpy as np
import s25py

env = s25py.GameEnvironment()

def episode():
    ''' Play a game of S25 '''

    settings = s25py.GameSettings()
    settings.mapPath = "<RTTR_RTTR>/MAPS/SEA/AKARTE02.WLD"
    settings.aiTypes = [s25py.AIType.Beowulf, s25py.AIType.Dummy]
    settings.maxGameFrames = 10000


    build_order = [ some build order here ]
    
    env.reset(settings)
    while True:
        env.advance_until(s25py.GameEventType.BuildLocationSelection)
        
        action = s25py.Action()
        if build_order:
            action.type = s25py.ActionType.SetBuildingSite
            action.arg0 = build_order.pop(0)
        else:
            action.type = s25py.ActionType.NoOp
    
        reward, terminated, truncated = env.step(build_order)
        if terminated or truncated:
            break


def main():
    episode()


if __name__ == "__main__":
    main()
