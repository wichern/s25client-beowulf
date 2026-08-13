// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/GameStateCollector.h"

#include "ai/AIInterface.h"
#include "ai/AIPlayer.h"
#include "ai/beowulf/Helper.h"
#include "ai/beowulf/BuildLocations.h"
#include "addons/const_addons.h"
#include "buildings/noBuilding.h"
#include "buildings/nobBaseWarehouse.h"
#include "buildings/nobHQ.h"
#include "gameData/BuildingConsts.h"
#include "gameData/BuildingProperties.h"
#include "gameData/GameConsts.h"
#include "gameData/JobConsts.h"
#include "gameData/MapConsts.h"
#include "pathfinding/PathConditionHuman.h"
#include "figures/nofFarmer.h"
#include "figures/nofFarmhand.h"
#include "figures/nofForester.h"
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
}

namespace beowulf {

GameObserver::GameObserver(Game& game, uint8_t playerId, unsigned gf)
    : game_(game), playerId_(playerId), gf_(gf)
{
}

Observation GameObserver::BuildLocations(
    const MapPoint& pt,
    BuildingType type,
    std::vector<MapPoint>* buildLocationPoints) const
{
    Observation result;
    FillGenericGlobalState(result);
    FillPlayerInventory(result);

    beowulf::BuildLocations buildLocations(game_.world_, playerId_);
    buildLocations.Calculate(pt, BUILDING_SIZE[type], MaxBuildLocationDistance);

    // @todo: what are reasonable max values?
    result.global.push_back(Normalize(buildLocations.GetSum(), 0, 500));
    result.global.push_back(Normalize(buildLocations.GetSize(), 0, 100));

    result.numCandidates = 0;
    for (const auto& [pt, bq] : buildLocations.GetAll()) {
        FillBuildLocationsCandidateState(result, pt, type);
        result.numCandidates++;
    }

    if (result.numCandidates > 0) {
        RTTR_Assert(result.candidates.size() % result.numCandidates == 0);
        result.candidateFeatureDim = result.candidates.size() / result.numCandidates;
    } else
        result.candidateFeatureDim = 0;

    if (buildLocationPoints)
    {
        buildLocationPoints->clear();
        for(const auto& [pt, bq] : buildLocations.GetAll())
            buildLocationPoints->push_back(pt);
    }

    return result;
}

void GameObserver::FillGenericGlobalState(Observation& result) const
{
    const auto& world = game_.world_;

    result.global.push_back(Normalize(gf_, 0, MaxEarlyGameDurationGf));
    result.global.push_back(Normalize(world.GetWidth(), 0, MAX_MAP_SIZE));
    result.global.push_back(Normalize(world.GetHeight(), 0, MAX_MAP_SIZE));
    result.global.push_back(Normalize(world.GetNumPlayers(), 0, world.GetNumPlayers()));
}

void GameObserver::FillPlayerInventory(Observation& result) const
{
    const auto& world = game_.world_;
    const GamePlayer& player = world.GetPlayer(playerId_);

    const auto& inv = player.GetInventory();
    for(auto good : helpers::enumRange<GoodType>())
        result.global.push_back(static_cast<float>(inv[good]));
    for(auto job : helpers::enumRange<Job>())
        result.global.push_back(static_cast<float>(inv[job]));
}

void GameObserver::FillPlayerBuildings(Observation& result) const
{
    const auto& world = game_.world_;
    const GamePlayer& player = world.GetPlayer(playerId_);

    const auto& buildings = player.GetBuildingRegister();
    for(auto bt : helpers::enumRange<BuildingType>())
        if (BuildingProperties::IsValid(bt))
            result.global.push_back(static_cast<float>(buildings.GetBuildings(bt).size()));
}

void GameObserver::FillBuildLocationsCandidateState(
    Observation& result,
    const MapPoint& pt,
    BuildingType type) const
{
    const auto& world = game_.world_;
    const GamePlayer& player = world.GetPlayer(playerId_);
    const uint8_t playerOwner = static_cast<uint8_t>(playerId_ + 1);

    // Distance to HQ
    unsigned distance = world.CalcDistance(pt, player.GetHQPos());
    result.candidates.push_back(Normalize(distance, 0, MaxDistanceToHQ));

    // Distance to nearest building of the same type
    distance = DistanceToNearest(pt, playerId_, {type});
    result.candidates.push_back(Normalize(distance, 0, MaxDistanceToNearestBuilding));

    // Distance to nearest building that consumes the goods produced by this building type
    if (holds_alternative<GoodType>(BLD_WORK_DESC[type].producedWare))
    {
        const GoodType producedGood = get<GoodType>(BLD_WORK_DESC[type].producedWare);
        const auto consumingBuildingTypes = GetBuildingsExpectingGood(producedGood);
        distance = DistanceToNearest(pt, playerId_, consumingBuildingTypes);
        result.candidates.push_back(Normalize(distance, 0, MaxDistanceToNearestBuilding));
    }
    else
        result.candidates.push_back(-1.0f); // no producing building
        
    // Distance to nearest warehouse
    static const std::vector<BuildingType> warehouseTypes = {
        BuildingType::Headquarters,
        BuildingType::HarborBuilding,
        BuildingType::Storehouse
    };
    distance = DistanceToNearest(pt, playerId_, warehouseTypes);
    result.candidates.push_back(Normalize(distance, 0, MaxDistanceToNearestBuilding));

    // Distance to nearest farm
    distance = DistanceToNearest(pt, playerId_, {BuildingType::Farm});
    result.candidates.push_back(Normalize(distance, 0, nofFarmhand::GetWorkRadius(Job::Farmer) + 2));

    // In case the building needs raw materials, get the available materials in the surrounding area
    unsigned availableResources = AvailableResources(pt, type);
    result.candidates.push_back(Normalize(availableResources, 0, MaxResources));

    // collect stats about sourrounding (BuildingQualities, Visible vs Fogged, enemy buildings, etc.)
    unsigned foggedCount = 0;
    unsigned enemyTerritory = 0;
    unsigned ownedTerritory = 0;
    unsigned distanceToEnemy = std::numeric_limits<unsigned>::max();
    unsigned distanceToBorder = std::numeric_limits<unsigned>::max();
    unsigned distanceToNearestEnemyMilitary = std::numeric_limits<unsigned>::max();
    unsigned distanceToNearestEnemyCatapult = std::numeric_limits<unsigned>::max();
    unsigned distanceToNearestMilitary = std::numeric_limits<unsigned>::max();
    const auto& pointsInRadius = world.GetPointsInRadius(pt, 10);
    for (const MapPoint& nb : pointsInRadius)
    {
        const MapNode& node = world.GetNode(nb);
        if (world.CalcVisiblityWithAllies(nb, playerId_) == Visibility::FogOfWar)
            foggedCount++;
        if (node.owner == playerOwner)
            ownedTerritory++;
        else if (node.owner != 0)
        {
            enemyTerritory++;
            distanceToEnemy = std::min(distanceToEnemy, world.CalcDistance(pt, nb));
        }
        else
            distanceToBorder = std::min(distanceToBorder, world.CalcDistance(pt, nb));
        
        const auto* building = world.GetSpecObj<noBuilding>(nb);
        if (building) {
            const unsigned distance = world.CalcDistance(pt, nb);
            if (BuildingProperties::IsMilitary(building->GetBuildingType()))
                distanceToNearestMilitary = std::min(distanceToNearestMilitary, distance);
            if (building->GetPlayer() != playerId_)
            {
                if (BuildingProperties::IsMilitary(building->GetBuildingType()))
                    distanceToNearestEnemyMilitary = std::min(distanceToNearestEnemyMilitary, distance);
                else if (building->GetBuildingType() == BuildingType::Catapult)
                    distanceToNearestEnemyCatapult = std::min(distanceToNearestEnemyCatapult, distance);
            }
        }
    }
    result.candidates.push_back(Normalize(foggedCount, 0, pointsInRadius.size()));
    result.candidates.push_back(Normalize(ownedTerritory, 0, pointsInRadius.size()));
    result.candidates.push_back(Normalize(enemyTerritory, 0, pointsInRadius.size()));
    result.candidates.push_back(Normalize(distanceToEnemy, 0, MaxDistanceToNearestEnemyBorder));
    result.candidates.push_back(Normalize(distanceToBorder, 0, MaxDistanceToBorder));
    result.candidates.push_back(Normalize(distanceToNearestEnemyMilitary, 0, MaxDistanceToNearestEnemyMilitary));
    result.candidates.push_back(Normalize(distanceToNearestEnemyCatapult, 0, MaxDistanceToNearestEnemyCatapult));
    result.candidates.push_back(Normalize(distanceToNearestMilitary, 0, MaxDistanceToNearestMilitary));
}

float GameObserver::Normalize(unsigned value, unsigned min, unsigned max) const
{
    if (value < min)
        return 0.0f;
    if (value > max)
        return 1.0f;
    return static_cast<float>(value - min) / static_cast<float>(max - min);
}

unsigned GameObserver::DistanceToNearest(const MapPoint& pt, uint8_t playerId, const std::vector<BuildingType>& buildingTypes) const
{
    unsigned distance = std::numeric_limits<unsigned>::max();
    for (const BuildingType buildingType : buildingTypes)
        if (BuildingProperties::IsUsual(buildingType))
            for (const auto* bld : game_.world_.GetPlayer(playerId).GetBuildingRegister().GetBuildings(buildingType))
                distance = std::min(distance, game_.world_.CalcDistance(pt, bld->GetPos()));
    return distance;
}

unsigned GameObserver::AvailableResources(const MapPoint& pt, BuildingType type) const
{
    const auto& world = game_.world_;
    const uint8_t playerOwner = static_cast<uint8_t>(playerId_ + 1);

    switch (type)
    {
        case BuildingType::Woodcutter:
            return AvailableWalkableResources(pt, ResourceType::Nothing, nofFarmhand::GetWorkRadius(Job::Woodcutter));
        case BuildingType::Fishery:
            return AvailableWalkableResources(pt, ResourceType::Fish, nofFarmhand::GetWorkRadius(Job::Fisher));
        case BuildingType::Quarry:
            return AvailableWalkableResources(pt, ResourceType::Granite, nofFarmhand::GetWorkRadius(Job::Stonemason));
        case BuildingType::IronMine:
            return AvailableResources(pt, ResourceType::Iron, 2);
        case BuildingType::GoldMine:
            return AvailableResources(pt, ResourceType::Gold, 2);
        case BuildingType::CoalMine:
            return AvailableResources(pt, ResourceType::Coal, 2);
        case BuildingType::Well:
            return AvailableResources(pt, ResourceType::Water, 2);
        case BuildingType::Vineyard:
            return AvailableResources(pt, ResourceType::Nothing, nofFarmhand::GetWorkRadius(Job::Winegrower));
        case BuildingType::Farm:
        {
            PathConditionHuman walkable(world);
            unsigned radius = nofFarmhand::GetWorkRadius(Job::Farmer);
            unsigned amount = 0;
            DepthFirstSearch(world, pt,
            [&](const MapPoint& pt2, Direction dir)
            {
                if (world.CalcDistance(pt, pt2) > radius)
                    return false;
                return walkable.IsNodeOk(pt2) && walkable.IsEdgeOk(pt2, dir);
            },
            [&](const MapPoint& pt2)
            {
                if (world.GetNode(pt2).owner != playerOwner)
                    return;
                if (nofFarmer::GetNewFieldPointQuality(world, pt2) == nofFarmhand::PointQuality::Class2)
                    ++amount;
            });
            return amount;
        }
        default:
            return 0;
    }
}

unsigned GameObserver::AvailableResources(const MapPoint& pt, ResourceType type, unsigned radius) const
{
    unsigned amount = 0;
    for (const MapPoint& curPt : game_.world_.GetPointsInRadiusWithCenter(pt, radius))
    {
        const Resource resource = game_.world_.GetNode(curPt).resources;
        if (type == ResourceType::Nothing)
        {
            if (resource.getType() == ResourceType::Nothing)
                ++amount;
        }
        else if (resource.getType() == type)
            amount += resource.getAmount();
    }
    return amount;
}

unsigned GameObserver::AvailableWalkableResources(const MapPoint& pt, ResourceType type, unsigned radius) const
{
    const auto& world = game_.world_;
    PathConditionHuman walkable(world);
    unsigned amount = 0;

    DepthFirstSearch(world, pt,
    [&](const MapPoint& pt2, Direction dir)
    {
        if (world.CalcDistance(pt, pt2) > radius)
            return false;
        return walkable.IsNodeOk(pt2) && walkable.IsEdgeOk(pt2, dir);
    },
    [&](const MapPoint& pt2)
    {
        if (type == ResourceType::Nothing)
        {
            if (world.GetNO(pt2) && world.GetNO(pt2)->GetType() == NodalObjectType::Tree)
                ++amount;
            return;
        }

        const Resource resource = world.GetNode(pt2).resources;
        if (resource.getType() == type)
            amount += resource.getAmount();
    });

    return amount;
}

} // namespace beowulf
