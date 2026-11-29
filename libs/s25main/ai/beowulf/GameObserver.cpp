// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/GameObserver.h"

#include "NodalObjectTypes.h"
#include "RttrForeachPt.h"
#include "addons/const_addons.h"
#include "ai/AIInterface.h"
#include "ai/AIPlayer.h"
#include "ai/beowulf/BuildLocations.h"
#include "ai/beowulf/Helper.h"
#include "buildings/noBuilding.h"
#include "buildings/nobBaseWarehouse.h"
#include "buildings/nobHQ.h"
#include "buildings/nobMilitary.h"
#include "buildings/nobUsual.h"
#include "figures/nofFarmer.h"
#include "figures/nofFarmhand.h"
#include "figures/nofForester.h"
#include "figures/nofPassiveSoldier.h"
#include "pathfinding/PathConditionHuman.h"
#include "gameTypes/BuildingQuality.h"
#include "gameData/BuildingConsts.h"
#include "gameData/BuildingProperties.h"
#include "gameData/GameConsts.h"
#include "gameData/JobConsts.h"
#include "gameData/MapConsts.h"

#include "GamePlayer.h"
#include "world/GameWorld.h"
#include "gameTypes/JobTypes.h"
#include "gameTypes/StatisticTypes.h"
#include "gameData/MilitaryConsts.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace {
std::vector<BuildingType> GetBuildingsExpectingGood(GoodType good)
{
    std::vector<BuildingType> result;
    for(BuildingType bt : helpers::enumRange<BuildingType>())
        if(helpers::contains(BLD_WORK_DESC[bt].waresNeeded, good))
            result.push_back(bt);
    return result;
}
} // namespace

namespace beowulf {

GameObserver::GameObserver(const GameWorld& world, uint8_t playerId, unsigned gf)
    : world_(world), playerId_(playerId), gf_(gf)
{}

Observation GameObserver::BuildLocations(BuildingType type, std::vector<MapPoint>* buildLocationPoints) const
{
    Observation result;
    FillGenericGlobalState(result);
    FillPlayerInventory(result);

    beowulf::BuildLocations buildLocations(world_, playerId_, true, MaxBuildLocationCandidates);
    // Candidates around all warehouses and border military buildings (same for Beowulf and dataset
    // generation, so the chosen location doesn't influence the candidate set).
    buildLocations.CalculateForPlayer(BUILDING_SIZE[type], BuildingProperties::IsMilitary(type));

    // @todo: what are reasonable max values?
    result.global.push_back(Normalize(buildLocations.GetSum(), 0, 500));
    result.global.push_back(Normalize(buildLocations.GetSize(), 0, MaxBuildLocationCandidates));

    // Military buildings can't be placed close to another military building (see
    // GameWorld::SetBuildingSite); such candidates would always fail. Filtered only here, after the
    // global features above, so those stay identical to what the bundled models were trained with.
    std::vector<MapPoint> points;
    for(const auto& [pt, bq] : buildLocations.GetAll())
    {
        if(BuildingProperties::IsMilitary(type) && world_.IsMilitaryBuildingNearNode(pt, playerId_))
            continue;
        points.push_back(pt);
    }

    result.numCandidates = 0;
    for(const MapPoint& pt : points)
    {
        FillBuildLocationsCandidateState(result, pt, type);
        result.numCandidates++;
    }

    if(result.numCandidates > 0)
    {
        RTTR_Assert(result.candidates.size() % result.numCandidates == 0);
        result.candidateFeatureDim = result.candidates.size() / result.numCandidates;
    } else
        result.candidateFeatureDim = 0;

    if(buildLocationPoints)
        *buildLocationPoints = std::move(points);

    return result;
}

Observation GameObserver::BuildOrder() const
{
    Observation result;
    FillGenericGlobalState(result);
    FillPlayerInventory(result);
    FillPlayerBuildings(result);
    FillPlayerTerritory(result);
    FillPlayerMilitary(result);
    FillPlayerEconomy(result);

    result.numCandidates = 0;
    result.candidateFeatureDim = 0;

    return result;
}

void GameObserver::FillGenericGlobalState(Observation& result) const
{
    const auto& world = world_;

    result.global.push_back(Normalize(gf_, 0, MaxEarlyGameDurationGf));
    result.global.push_back(Normalize(world.GetWidth(), 0, MAX_MAP_SIZE));
    result.global.push_back(Normalize(world.GetHeight(), 0, MAX_MAP_SIZE));
    result.global.push_back(Normalize(world.GetNumPlayers(), 0, world.GetNumPlayers()));
}

void GameObserver::FillPlayerInventory(Observation& result) const
{
    const auto& world = world_;
    const GamePlayer& player = world.GetPlayer(playerId_);

    const auto& inv = player.GetInventory();
    for(auto good : helpers::enumRange<GoodType>())
        result.global.push_back(NormalizeLog(inv[good], MaxInventoryGoods));
    for(auto job : helpers::enumRange<Job>())
        result.global.push_back(NormalizeLog(inv[job], MaxInventoryJobs));
}

void GameObserver::FillPlayerBuildings(Observation& result) const
{
    const auto& world = world_;
    const GamePlayer& player = world.GetPlayer(playerId_);

    // GetBuildingRegister().GetBuildings(bt) only supports "usual" building types (it asserts
    // otherwise); GetBuildingNums() aggregates counts for all categories (usual, warehouses,
    // military, harbors) and is therefore safe to call for every valid BuildingType.
    const BuildingCount counts = player.GetBuildingRegister().GetBuildingNums();
    for(auto bt : helpers::enumRange<BuildingType>())
        if(BuildingProperties::IsValid(bt))
            result.global.push_back(NormalizeLog(counts.buildings[bt], MaxBuildingsPerType));
    // Open building sites per type (and in total): without them, a pending site is indistinguishable
    // from "not built at all", which makes the model order the same building type again and again.
    for(auto bt : helpers::enumRange<BuildingType>())
        if(BuildingProperties::IsValid(bt))
            result.global.push_back(NormalizeLog(counts.buildingSites[bt], MaxBuildingSitesPerType));
    result.global.push_back(NormalizeLog(static_cast<unsigned>(player.GetBuildingRegister().GetBuildingSites().size()),
                                         MaxBuildingSitesTotal));
}

void GameObserver::FillPlayerMilitary(Observation& result) const
{
    const auto& world = world_;
    const GamePlayer& player = world.GetPlayer(playerId_);
    const auto& buildings = player.GetBuildingRegister();

    // Soldiers per rank: in warehouses, then in military buildings
    const auto& inv = player.GetInventory();
    for(const Job job : SOLDIER_JOBS)
        result.global.push_back(NormalizeLog(inv[job], MaxSoldiersPerRank));
    std::array<unsigned, NUM_SOLDIER_RANKS> soldiersInBuildings{};
    // Military buildings per FrontierDistance (Far, Mid, Harbor, Near)
    helpers::EnumArray<unsigned, FrontierDistance> numByFrontierDistance{};
    for(const nobMilitary* bld : buildings.GetMilitaryBuildings())
    {
        ++numByFrontierDistance[bld->GetFrontierDistance()];
        for(const auto& soldier : bld->GetTroops())
            ++soldiersInBuildings[std::min<unsigned>(soldier.GetRank(), NUM_SOLDIER_RANKS - 1)];
    }
    for(const unsigned num : soldiersInBuildings)
        result.global.push_back(NormalizeLog(num, MaxSoldiersPerRank));
    for(const unsigned num : numByFrontierDistance)
        result.global.push_back(NormalizeLog(num, MaxMilitaryBuildings));

    // Threat: visible enemy military buildings near own military buildings/warehouses
    std::vector<MapPoint> ownPositions;
    for(const nobMilitary* bld : buildings.GetMilitaryBuildings())
        ownPositions.push_back(bld->GetPos());
    for(const nobBaseWarehouse* wh : buildings.GetStorehouses())
        ownPositions.push_back(wh->GetPos());
    unsigned enemyMilitaryNearby = 0;
    unsigned ownLand = player.GetStatisticCurrentValue(StatisticType::Country);
    unsigned maxEnemyLand = 0;
    for(unsigned otherId = 0; otherId < world.GetNumPlayers(); ++otherId)
    {
        const GamePlayer& other = world.GetPlayer(otherId);
        if(otherId == playerId_ || !other.isUsed() || other.IsDefeated() || player.IsAlly(otherId))
            continue;
        maxEnemyLand = std::max(maxEnemyLand, other.GetStatisticCurrentValue(StatisticType::Country));
        for(const nobMilitary* enemyBld : other.GetBuildingRegister().GetMilitaryBuildings())
        {
            const MapPoint enemyPos = enemyBld->GetPos();
            if(world.CalcVisiblityWithAllies(enemyPos, playerId_) == Visibility::Invisible)
                continue;
            if(std::any_of(ownPositions.begin(), ownPositions.end(), [&](const MapPoint& pos) {
                   return world.CalcDistance(pos, enemyPos) <= EnemyMilitaryNearbyDistance;
               }))
                ++enemyMilitaryNearby;
        }
    }
    result.global.push_back(NormalizeLog(enemyMilitaryNearby, MaxEnemyMilitaryNearby));
    // Own share of the land compared to the strongest enemy (0.5 = equal)
    result.global.push_back(ownLand + maxEnemyLand == 0 ? 0.5f :
                                                          static_cast<float>(ownLand) / (ownLand + maxEnemyLand));
}

void GameObserver::FillPlayerEconomy(Observation& result) const
{
    const GamePlayer& player = world_.GetPlayer(playerId_);
    const auto& buildings = player.GetBuildingRegister();
    const auto& inv = player.GetInventory();

    unsigned unoccupied = 0;
    // Unoccupied buildings whose worker can't be recruited right now (no worker and no tool in store)
    unsigned missingTool = 0;
    unsigned productivitySum = 0;
    unsigned numOccupied = 0;
    for(const auto bt : helpers::enumRange<BuildingType>())
    {
        if(!BuildingProperties::IsValid(bt) || !BuildingProperties::IsUsual(bt))
            continue;
        for(const nobUsual* bld : buildings.GetBuildings(bt))
        {
            if(bld->HasWorker())
            {
                productivitySum += bld->GetProductivity();
                ++numOccupied;
                continue;
            }
            ++unoccupied;
            const auto job = BLD_WORK_DESC[bt].job;
            if(job && inv[*job] == 0)
            {
                const auto tool = JOB_CONSTS[*job].tool;
                if(tool && inv[*tool] == 0)
                    ++missingTool;
            }
        }
    }
    unsigned unoccupiedMilitary = 0;
    for(const nobMilitary* bld : buildings.GetMilitaryBuildings())
    {
        if(bld->GetNumTroops() == 0)
            ++unoccupiedMilitary;
    }
    result.global.push_back(NormalizeLog(unoccupied, MaxUnoccupiedBuildings));
    result.global.push_back(NormalizeLog(missingTool, MaxUnoccupiedBuildings));
    result.global.push_back(NormalizeLog(unoccupiedMilitary, MaxUnoccupiedBuildings));
    result.global.push_back(numOccupied == 0 ? 0.f : Normalize(productivitySum / numOccupied, 0, 100));
}

void GameObserver::FillPlayerTerritory(Observation& result) const
{
    const auto& world = world_;
    const GamePlayer& player = world.GetPlayer(playerId_);
    const uint8_t playerOwner = static_cast<uint8_t>(playerId_ + 1);
    const MapPoint hqPos = player.GetHQPos();

    // Available raw resources within the player's territory
    unsigned trees = 0;
    unsigned animals = 0;
    unsigned iron = 0;
    unsigned gold = 0;
    unsigned coal = 0;
    unsigned granite = 0;
    unsigned water = 0;
    unsigned fish = 0;

    // Available build locations per BuildingQuality within the player's territory
    unsigned bqFlag = 0;
    unsigned bqMine = 0;
    unsigned bqHut = 0;
    unsigned bqHouse = 0;
    unsigned bqCastle = 0;
    unsigned bqHarbor = 0;

    unsigned distanceToNearestEnemy = std::numeric_limits<unsigned>::max();

    RTTR_FOREACH_PT(MapPoint, world.GetSize())
    {
        const MapNode& node = world.GetNode(pt);
        if(node.owner == playerOwner)
        {
            const Resource resource = node.resources;
            switch(resource.getType())
            {
                case ResourceType::Iron: iron += resource.getAmount(); break;
                case ResourceType::Gold: gold += resource.getAmount(); break;
                case ResourceType::Coal: coal += resource.getAmount(); break;
                case ResourceType::Granite: granite += resource.getAmount(); break;
                case ResourceType::Water: water += resource.getAmount(); break;
                case ResourceType::Fish: fish += resource.getAmount(); break;
                case ResourceType::Nothing: break;
            }

            if(const auto* obj = world.GetNO(pt))
            {
                if(obj->GetType() == NodalObjectType::Tree)
                    ++trees;
                else if(obj->GetType() == NodalObjectType::Animal)
                    ++animals;
            }

            switch(world.GetBQ(pt, playerId_))
            {
                case BuildingQuality::Flag: ++bqFlag; break;
                case BuildingQuality::Mine: ++bqMine; break;
                case BuildingQuality::Hut: ++bqHut; break;
                case BuildingQuality::House: ++bqHouse; break;
                case BuildingQuality::Castle: ++bqCastle; break;
                case BuildingQuality::Harbor: ++bqHarbor; break;
                case BuildingQuality::Nothing: break;
            }
        } else if(node.owner != 0)
            distanceToNearestEnemy = std::min(distanceToNearestEnemy, world.CalcDistance(hqPos, pt));
    }

    result.global.push_back(Normalize(trees, 0, MaxTerritoryObjectCount));
    result.global.push_back(Normalize(animals, 0, MaxTerritoryObjectCount));
    result.global.push_back(Normalize(iron, 0, MaxTerritoryResourceAmount));
    result.global.push_back(Normalize(gold, 0, MaxTerritoryResourceAmount));
    result.global.push_back(Normalize(coal, 0, MaxTerritoryResourceAmount));
    result.global.push_back(Normalize(granite, 0, MaxTerritoryResourceAmount));
    result.global.push_back(Normalize(water, 0, MaxTerritoryResourceAmount));
    result.global.push_back(Normalize(fish, 0, MaxTerritoryResourceAmount));

    result.global.push_back(Normalize(bqFlag, 0, MaxBuildLocationsPerQuality));
    result.global.push_back(Normalize(bqMine, 0, MaxBuildLocationsPerQuality));
    result.global.push_back(Normalize(bqHut, 0, MaxBuildLocationsPerQuality));
    result.global.push_back(Normalize(bqHouse, 0, MaxBuildLocationsPerQuality));
    result.global.push_back(Normalize(bqCastle, 0, MaxBuildLocationsPerQuality));
    result.global.push_back(Normalize(bqHarbor, 0, MaxBuildLocationsPerQuality));

    result.global.push_back(Normalize(distanceToNearestEnemy, 0, MAX_MAP_SIZE));
}

void GameObserver::FillBuildLocationsCandidateState(Observation& result, const MapPoint& pt, BuildingType type) const
{
    const auto& world = world_;
    const GamePlayer& player = world.GetPlayer(playerId_);
    const uint8_t playerOwner = static_cast<uint8_t>(playerId_ + 1);

    // Distance to HQ
    unsigned distance = world.CalcDistance(pt, player.GetHQPos());
    result.candidates.push_back(Normalize(distance, 0, MaxDistanceToHQ));

    // Distance to nearest building of the same type
    distance = DistanceToNearest(pt, playerId_, {type});
    result.candidates.push_back(Normalize(distance, 0, MaxDistanceToNearestBuilding));

    // Distance to nearest building that consumes the goods produced by this building type
    if(holds_alternative<GoodType>(BLD_WORK_DESC[type].producedWare))
    {
        const GoodType producedGood = get<GoodType>(BLD_WORK_DESC[type].producedWare);
        const auto consumingBuildingTypes = GetBuildingsExpectingGood(producedGood);
        distance = DistanceToNearest(pt, playerId_, consumingBuildingTypes);
        result.candidates.push_back(Normalize(distance, 0, MaxDistanceToNearestBuilding));
    } else
        result.candidates.push_back(-1.0f); // no producing building

    // Distance to nearest warehouse
    static const std::vector<BuildingType> warehouseTypes = {BuildingType::Headquarters, BuildingType::HarborBuilding,
                                                             BuildingType::Storehouse};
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
    for(const MapPoint& nb : pointsInRadius)
    {
        const MapNode& node = world.GetNode(nb);
        if(world.CalcVisiblityWithAllies(nb, playerId_) == Visibility::FogOfWar)
            foggedCount++;
        if(node.owner == playerOwner)
            ownedTerritory++;
        else if(node.owner != 0)
        {
            enemyTerritory++;
            distanceToEnemy = std::min(distanceToEnemy, world.CalcDistance(pt, nb));
        } else
            distanceToBorder = std::min(distanceToBorder, world.CalcDistance(pt, nb));

        const auto* building = world.GetSpecObj<noBuilding>(nb);
        if(building)
        {
            const unsigned distance = world.CalcDistance(pt, nb);
            if(BuildingProperties::IsMilitary(building->GetBuildingType()))
                distanceToNearestMilitary = std::min(distanceToNearestMilitary, distance);
            if(building->GetPlayer() != playerId_)
            {
                if(BuildingProperties::IsMilitary(building->GetBuildingType()))
                    distanceToNearestEnemyMilitary = std::min(distanceToNearestEnemyMilitary, distance);
                else if(building->GetBuildingType() == BuildingType::Catapult)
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

float GameObserver::NormalizeLog(unsigned value, unsigned max)
{
    return std::min(1.f, static_cast<float>(std::log1p(value) / std::log1p(max)));
}

float GameObserver::Normalize(unsigned value, unsigned min, unsigned max) const
{
    if(value < min)
        return 0.0f;
    if(value > max)
        return 1.0f;
    return static_cast<float>(value - min) / static_cast<float>(max - min);
}

unsigned GameObserver::DistanceToNearest(const MapPoint& pt, uint8_t playerId,
                                         const std::vector<BuildingType>& buildingTypes) const
{
    unsigned distance = std::numeric_limits<unsigned>::max();
    for(const BuildingType buildingType : buildingTypes)
        if(BuildingProperties::IsUsual(buildingType))
            for(const auto* bld : world_.GetPlayer(playerId).GetBuildingRegister().GetBuildings(buildingType))
                distance = std::min(distance, world_.CalcDistance(pt, bld->GetPos()));
    return distance;
}

unsigned GameObserver::AvailableResources(const MapPoint& pt, BuildingType type) const
{
    const auto& world = world_;
    const uint8_t playerOwner = static_cast<uint8_t>(playerId_ + 1);

    switch(type)
    {
        case BuildingType::Woodcutter:
            return AvailableWalkableResources(pt, ResourceType::Nothing, nofFarmhand::GetWorkRadius(Job::Woodcutter));
        case BuildingType::Fishery:
            return AvailableWalkableResources(pt, ResourceType::Fish, nofFarmhand::GetWorkRadius(Job::Fisher));
        case BuildingType::Quarry:
            return AvailableWalkableResources(pt, ResourceType::Granite, nofFarmhand::GetWorkRadius(Job::Stonemason));
        case BuildingType::IronMine: return AvailableResources(pt, ResourceType::Iron, 2);
        case BuildingType::GoldMine: return AvailableResources(pt, ResourceType::Gold, 2);
        case BuildingType::CoalMine: return AvailableResources(pt, ResourceType::Coal, 2);
        case BuildingType::Well: return AvailableResources(pt, ResourceType::Water, 2);
        case BuildingType::Vineyard:
            return AvailableResources(pt, ResourceType::Nothing, nofFarmhand::GetWorkRadius(Job::Winegrower));
        case BuildingType::Farm:
        {
            PathConditionHuman walkable(world);
            unsigned radius = nofFarmhand::GetWorkRadius(Job::Farmer);
            unsigned amount = 0;
            DepthFirstSearch(
              world, pt,
              [&](const MapPoint& pt2, Direction dir) {
                  if(world.CalcDistance(pt, pt2) > radius)
                      return false;
                  return walkable.IsNodeOk(pt2) && walkable.IsEdgeOk(pt2, dir);
              },
              [&](const MapPoint& pt2) {
                  if(world.GetNode(pt2).owner != playerOwner)
                      return;
                  if(nofFarmer::GetNewFieldPointQuality(world, pt2) == nofFarmhand::PointQuality::Class2)
                      ++amount;
              });
            return amount;
        }
        default: return 0;
    }
}

unsigned GameObserver::AvailableResources(const MapPoint& pt, ResourceType type, unsigned radius) const
{
    unsigned amount = 0;
    for(const MapPoint& curPt : world_.GetPointsInRadiusWithCenter(pt, radius))
    {
        const Resource resource = world_.GetNode(curPt).resources;
        if(type == ResourceType::Nothing)
        {
            if(resource.getType() == ResourceType::Nothing)
                ++amount;
        } else if(resource.getType() == type)
            amount += resource.getAmount();
    }
    return amount;
}

unsigned GameObserver::AvailableWalkableResources(const MapPoint& pt, ResourceType type, unsigned radius) const
{
    const auto& world = world_;
    PathConditionHuman walkable(world);
    unsigned amount = 0;

    DepthFirstSearch(
      world, pt,
      [&](const MapPoint& pt2, Direction dir) {
          if(world.CalcDistance(pt, pt2) > radius)
              return false;
          return walkable.IsNodeOk(pt2) && walkable.IsEdgeOk(pt2, dir);
      },
      [&](const MapPoint& pt2) {
          if(type == ResourceType::Nothing)
          {
              if(world.GetNO(pt2) && world.GetNO(pt2)->GetType() == NodalObjectType::Tree)
                  ++amount;
              return;
          }

          const Resource resource = world.GetNode(pt2).resources;
          if(resource.getType() == type)
              amount += resource.getAmount();
      });

    return amount;
}

} // namespace beowulf
