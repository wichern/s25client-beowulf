// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/GameStateCollector.h"

#include "ai/AIInterface.h"
#include "ai/AIPlayer.h"
#include "ai/beowulf/Helper.h"
#include "ai/beowulf/BuildLocations.h"
#include "buildings/nobBaseWarehouse.h"
#include "buildings/nobHQ.h"
#include "gameData/BuildingConsts.h"
#include "gameData/BuildingProperties.h"
#include "gameData/GameConsts.h"
#include "gameData/JobConsts.h"
#include "pathfinding/PathConditionHuman.h"
#include "figures/nofFarmhand.h"

#include "Game.h"
#include "GamePlayer.h"

namespace beowulf {

GameStateCollector::GameStateCollector(Game& game, unsigned playerId, unsigned gf)
    : game_(game), playerId_(playerId), gf_(gf)
{
}

Observation GameStateCollector::GetBuildLocationObservation(BuildingType type) const
{
    // @todo: Should I normalize all values?

    Observation result;

    const auto& world = game_.world_;
    const GamePlayer& player = world.GetPlayer(playerId_);

    BuildLocations buildLocations(game_.world_, playerId_);
    buildLocations.Calculate(
        player.GetHQ()->GetFlagPos(),
        BUILDING_SIZE[type],
        /*confirm*/ true,
        /*maxLocations*/ 100);

    // 1. Collect global game state
    result.global.push_back(static_cast<float>(playerId_));
    result.global.push_back(static_cast<float>(gf_));
    result.global.push_back(static_cast<float>(type));

    result.global.push_back(static_cast<float>(world.GetWidth()));
    result.global.push_back(static_cast<float>(world.GetHeight()));
    result.global.push_back(static_cast<float>(world.GetNumPlayers())); // @todo: should this be compared to maximum number of players on given map?

    // 2. Collect player state that might be relevant for build location decisions
    const auto& inv = player.GetInventory();
    for(auto good : helpers::enumRange<GoodType>())
        result.global.push_back(static_cast<float>(inv[good]));
    for(auto job : helpers::enumRange<Job>())
        result.global.push_back(static_cast<float>(inv[job]));
    result.global.push_back(static_cast<float>(buildLocations.GetSum()));
    result.global.push_back(static_cast<float>(buildLocations.GetSize()));
    
    const auto& buildings = player.GetBuildingRegister();
    for(auto bt : helpers::enumRange<BuildingType>())
        if (BuildingProperties::IsUsual(bt))
            result.global.push_back(static_cast<float>(buildings.GetBuildings(bt).size()));

    // Get all possible building sites for the given building type
    const auto& buildingSites = buildLocations.GetAll();
    result.numCandidates = buildingSites.size();
    for(const auto& [pt, bq] : buildingSites)
        GetBuildLocationObservation(result, pt, world.CalcDistance(player.GetHQPos(), pt));

    RTTR_Assert(result.candidates.size() % result.numCandidates == 0);
    result.candidateFeatureDim = result.candidates.size() / result.numCandidates;

    return result;
}

void GameStateCollector::GetBuildLocationObservation(Observation& result, const MapPoint& pt, unsigned distance_to_hq) const
{
    result.candidates.push_back(static_cast<float>(distance_to_hq));
    
    const auto& world = game_.world_;
    PathConditionHuman walkable(world);
    const unsigned MaxWalkDistance = std::max({
        nofFarmhand::GetWorkRadius(Job::Woodcutter),
        nofFarmhand::GetWorkRadius(Job::Stonemason),
        nofFarmhand::GetWorkRadius(Job::Fisher)});

    // has water
    result.candidates.push_back(world.GetNode(pt).resources.getType() == ResourceType::Water ? 1.0f : 0.0f);

    // count trees, granite, fish
    float& trees = result.candidates.emplace_back(0.0f);
    float& granite = result.candidates.emplace_back(0.0f);
    float& fish = result.candidates.emplace_back(0.0f);

    // Check all walkable destinations for trees, granite, fish and animals
    DepthFirstSearch(world, pt,
    // condition (walkable)
    [&](const MapPoint& pt2, Direction dir)
    { 
        if (world.CalcDistance(pt, pt2) > MaxWalkDistance)
            return false;
        return walkable.IsNodeOk(pt2) && walkable.IsEdgeOk(pt2, dir);
    },
    // action
    [&](const MapPoint& pt2)
    {
        const noBase* no = world.GetNO(pt2);
        const MapNode& node = world.GetNode(pt2);

        const unsigned distance = world.CalcDistance(pt, pt2);

        if (no && world.CalcVisiblityWithAllies(pt2, playerId_) == Visibility::Visible) {
            switch (no->GetType())
            {
            case NodalObjectType::Tree:
            {
                if (distance <= nofFarmhand::GetWorkRadius(Job::Woodcutter))
                    trees += 1.0f;
            } break;
            case NodalObjectType::Granite:
            {
                if (distance <= nofFarmhand::GetWorkRadius(Job::Stonemason))
                    granite += 1.0f;
            } break;
            default: break;
            }

            if (node.resources.getType() == ResourceType::Fish)
                if (distance <= nofFarmhand::GetWorkRadius(Job::Fisher))
                    fish += static_cast<float>(node.resources.getAmount());
            
            // @todo: animals
        }
    }
    );
}

} // namespace beowulf
