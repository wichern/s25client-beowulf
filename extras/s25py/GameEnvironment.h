// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Game.h"
#include "ai/AIPlayer.h"

#include "types.h"

#include <string>
#include <vector>

class GameWorld;
class GlobalGameSettings;
class EventManager;

namespace s25py {

struct GameSettings
{
    std::string mapPath;
    std::vector<AI::Type> aiTypes;
    unsigned maxGameFrames = 0; // 0 means no limit
    GameObjective objective = GameObjective::TotalDomination;
    unsigned randomSeed = 0;
    bool saveReplay = true;
};

struct GameEnvironmentImpl;

class GameEnvironment
{
public:
    GameEnvironment();
    ~GameEnvironment();

    void reset(const GameSettings& settings);
    StepResult step(const Action& action);
    Observation getObservation(ObservationType type) const;

private:
    std::unique_ptr<GameEnvironmentImpl> impl_;
};

} // namespace s25py