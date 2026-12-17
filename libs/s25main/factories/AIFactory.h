// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>

class GameWorldBase;
class AIPlayer;
namespace AI {
struct Info;
}

class AIFactory
{
public:
    AIFactory() = delete;

    // Training tools load their own campaign weights and need independent ablations.
    enum class Profile
    {
        Game,
        Training
    };

    static std::unique_ptr<AIPlayer> create(const AI::Info& aiInfo, unsigned playerId, const GameWorldBase& world,
                                            Profile profile = Profile::Game);
};
