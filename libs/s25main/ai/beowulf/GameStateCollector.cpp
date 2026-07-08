// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/GameStateCollector.h"

#include "ai/AIInterface.h"
#include "ai/AIPlayer.h"
#include "ai/beowulf/Helper.h"
#include "ai/beowulf/BuildLocations.h"
#include "buildings/noBuilding.h"
#include "buildings/nobBaseWarehouse.h"
#include "buildings/nobHQ.h"
#include "gameData/BuildingConsts.h"
#include "gameData/BuildingProperties.h"
#include "gameData/GameConsts.h"
#include "gameData/JobConsts.h"
#include "pathfinding/PathConditionHuman.h"
#include "figures/nofFarmhand.h"
#include "buildings/nobUsual.h"

#include "Game.h"
#include "GamePlayer.h"

namespace {
std::vector<BuildingType> GetBuildingsExpectingGood(GoodType good)
{
    std::vector<BuildingType> result;
    for (BuildingType bt : helpers::enumRange<BuildingType>())
        if (helpers::contains(BLD_WORK_DESC[bt].waresNeeded, good))
            result.push_back(bt);
    return result;
}

unsigned GetDistanceToNearestBuildingType(const GameWorldBase& world, const MapPoint& pt, unsigned playerId, const std::vector<BuildingType>& buildingTypes)
{
    unsigned ret = std::numeric_limits<unsigned>::max();
    for (const BuildingType buildingType : buildingTypes)
        for (const auto* bld : world.GetPlayer(playerId).GetBuildingRegister().GetBuildings(buildingType))
            ret = std::min(ret, world.CalcDistance(pt, bld->GetPos()));
    return ret;
}

float ConvertDistance(const unsigned distance)
{
    if (distance == std::numeric_limits<unsigned>::max())
        return -1.0f;
    return static_cast<float>(distance);
}
}

namespace beowulf {

GameStateCollector::GameStateCollector(Game& game, unsigned playerId, unsigned gf)
    : game_(game), playerId_(playerId), gf_(gf)
{
}

Observation GameStateCollector::GetBuildLocationObservation(BuildingType type, std::vector<MapPoint>* buildLocationPoints) const
{
    // @todo: Should I normalize all values?

    Observation result;

    const auto& world = game_.world_;
    const GamePlayer& player = world.GetPlayer(playerId_);

    BuildLocations buildLocations(game_.world_, playerId_);
    buildLocations.Calculate(
        player.GetHQ()->GetFlagPos(),
        BUILDING_SIZE[type],
        /*maxDistance*/ 15);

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
        GetBuildLocationObservation(result, type, pt, world.CalcDistance(player.GetHQPos(), pt));

    RTTR_Assert(result.candidates.size() % result.numCandidates == 0);
    result.candidateFeatureDim = result.candidates.size() / result.numCandidates;

    if (buildLocationPoints)
    {
        buildLocationPoints->clear();
        for(const auto& [pt, bq] : buildingSites)
            buildLocationPoints->push_back(pt);
    }

    return result;
}

void GameStateCollector::GetBuildLocationObservation(Observation& result, BuildingType type, const MapPoint& pt, unsigned distance_to_hq) const
{
    const auto& world = game_.world_;
    //const auto& player = world.GetPlayer(playerId_);

    result.candidates.push_back(static_cast<float>(distance_to_hq));
    result.candidates.push_back(static_cast<float>(BUILDING_SIZE[type]));

    // distance to nearest building of the same type
    unsigned distance_to_nearest_same_type = GetDistanceToNearestBuildingType(world, pt, playerId_, {type});
    result.candidates.push_back(ConvertDistance(distance_to_nearest_same_type));

    // check if this building types produces goods and get the list of building types that consume those goods using BLD_WORK_DESC
    if (holds_alternative<GoodType>(BLD_WORK_DESC[type].producedWare))
    {
        const GoodType producedGood = get<GoodType>(BLD_WORK_DESC[type].producedWare);
        const auto consumingBuildingTypes = GetBuildingsExpectingGood(producedGood);
        unsigned distance_to_nearest_consuming_building = GetDistanceToNearestBuildingType(world, pt, playerId_, consumingBuildingTypes);
        result.candidates.push_back(ConvertDistance(distance_to_nearest_consuming_building));
    }
    else
        result.candidates.push_back(-1.0f); // no producing building

    // distance to nearest warehouse
    static const std::vector<BuildingType> warehouseTypes = {
        BuildingType::Headquarters,
        BuildingType::HarborBuilding,
        BuildingType::Storehouse
    };
    unsigned distance_to_nearest_warehouse = GetDistanceToNearestBuildingType(world, pt, playerId_, warehouseTypes);
    result.candidates.push_back(ConvertDistance(distance_to_nearest_warehouse));
    
    PathConditionHuman walkable(world);
    unsigned maxWalkDistance = 0;
    switch (type)
    {
        case BuildingType::Woodcutter:
            maxWalkDistance = nofFarmhand::GetWorkRadius(Job::Woodcutter);
            break;
        case BuildingType::Fishery:
            maxWalkDistance = nofFarmhand::GetWorkRadius(Job::Fisher);
            break;
        case BuildingType::Quarry:
            maxWalkDistance = nofFarmhand::GetWorkRadius(Job::Stonemason);
            break;
        default:
            maxWalkDistance = 0;
    }

    // has water
    result.candidates.push_back(world.GetNode(pt).resources.getType() == ResourceType::Water ? 1.0f : 0.0f);

    // count trees, granite, fish
    float trees = 0.0f;
    float granite = 0.0f;
    float fish = 0.0f;

    if (maxWalkDistance > 0)
    {
        // Check all walkable destinations for trees, granite, fish and animals
        DepthFirstSearch(world, pt,
        // condition (walkable)
        [&](const MapPoint& pt2, Direction dir)
        { 
            if (world.CalcDistance(pt, pt2) > maxWalkDistance)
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

    result.candidates.push_back(trees);
    result.candidates.push_back(granite);
    result.candidates.push_back(fish);

    // Collect stats about sourrounding (BuildingQualities, Visible vs Fogged, enemy buildings, etc.)
    unsigned foggedCount = 0;
    unsigned enemyTerritory = 0;
    unsigned ownedTerritory = 0;
    unsigned distanceToEnemy = std::numeric_limits<unsigned>::max();
    unsigned distanceToBorder = std::numeric_limits<unsigned>::max();
    unsigned distanceToNearestEnemyMilitary = std::numeric_limits<unsigned>::max();
    unsigned distanceToNearestEnemyCatapult = std::numeric_limits<unsigned>::max();
    for (const MapPoint nb : world.GetPointsInRadius(pt, 10))
    {
        const MapNode& node = world.GetNode(nb);
        const auto* building = world.GetSpecObj<noBuilding>(nb);
        if (world.CalcVisiblityWithAllies(nb, playerId_) == Visibility::FogOfWar)
            foggedCount++;

        if (node.owner == playerId_ + 1)
            ownedTerritory++;
        else if (node.owner != 0)
        {
            enemyTerritory++;
            distanceToEnemy = std::min(distanceToEnemy, world.CalcDistance(pt, nb));
        }
        else
            distanceToBorder = std::min(distanceToBorder, world.CalcDistance(pt, nb));

        if (building && building->GetPlayer() != playerId_)
        {
            const unsigned distance = world.CalcDistance(pt, nb);
            if (BuildingProperties::IsMilitary(building->GetBuildingType()))
                distanceToNearestEnemyMilitary = std::min(distanceToNearestEnemyMilitary, distance);
            else if (building->GetBuildingType() == BuildingType::Catapult)
                distanceToNearestEnemyCatapult = std::min(distanceToNearestEnemyCatapult, distance);
        }
    }

    result.candidates.push_back(static_cast<float>(foggedCount));
    result.candidates.push_back(static_cast<float>(ownedTerritory));
    result.candidates.push_back(static_cast<float>(enemyTerritory));
    result.candidates.push_back(ConvertDistance(distanceToEnemy));
    result.candidates.push_back(ConvertDistance(distanceToBorder));
    result.candidates.push_back(ConvertDistance(distanceToNearestEnemyMilitary));
    result.candidates.push_back(ConvertDistance(distanceToNearestEnemyCatapult));
}

} // namespace beowulf
