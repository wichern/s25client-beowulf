// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/beowulf/Observation.h"

#include "gameTypes/BuildingType.h"
#include "gameTypes/MapCoordinates.h"

#include <vector>

class Game;

namespace beowulf {

class GameStateCollector
{
public:
    GameStateCollector(Game& game, unsigned playerId, unsigned gf);
    virtual ~GameStateCollector() = default;
    
    Observation GetBuildLocationObservation(BuildingType type, std::vector<MapPoint>* buildLocationPoints = nullptr) const;

private:
    void GetBuildLocationObservation(Observation& result, BuildingType type, const MapPoint& pt, unsigned distance_to_hq) const;

    Game& game_;
    unsigned playerId_;
    unsigned gf_;
};

} // namespace beowulf
