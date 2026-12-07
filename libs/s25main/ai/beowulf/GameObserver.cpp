// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/GameObserver.h"

#include "NodalObjectTypes.h"
#include "RttrForeachPt.h"
#include "addons/const_addons.h"
#include "ai/AIInterface.h"
#include "ai/AIPlayer.h"
#include "ai/beowulf/BQCalculatorPreview.h"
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
#include "helpers/EnumRange.h"
#include "helpers/MaxEnumValue.h"
#include "pathfinding/PathConditionHuman.h"
#include "nodeObjs/noFlag.h"
#include "nodeObjs/noGranite.h"
#include "gameTypes/BuildingQuality.h"
#include "gameTypes/GO_Type.h"
#include "gameData/BuildingConsts.h"
#include "gameData/BuildingProperties.h"
#include "gameData/GameConsts.h"
#include "gameData/JobConsts.h"
#include "gameData/MapConsts.h"
#include "gameData/TerrainDesc.h"
#include "gameData/ShieldConsts.h"

#include "GamePlayer.h"
#include "world/GameWorld.h"
#include "gameTypes/JobTypes.h"
#include "gameTypes/StatisticTypes.h"
#include "gameData/MilitaryConsts.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <set>

namespace {
std::vector<BuildingType> getBuildingsExpectingGood(GoodType good)
{
    std::vector<BuildingType> result;
    for(BuildingType bt : helpers::enumRange<BuildingType>())
        if(helpers::contains(BLD_WORK_DESC[bt].waresNeeded, good))
            result.push_back(bt);
    return result;
}

std::vector<BuildingType> getBuildingsProducingGood(GoodType good)
{
    std::vector<BuildingType> result;
    for(BuildingType bt : helpers::enumRange<BuildingType>())
        if(holds_alternative<GoodType>(BLD_WORK_DESC[bt].producedWare)
           && get<GoodType>(BLD_WORK_DESC[bt].producedWare) == good)
            result.push_back(bt);
    return result;
}
} // namespace

namespace beowulf {

GameObserver::GameObserver(const GameWorld& world, uint8_t playerId, unsigned gf, FeatureVersion featureVersion)
    : world_(world), playerId_(playerId), gf_(gf), featureVersion_(featureVersion)
{}

Observation GameObserver::observeBuildLocations(BuildingType type, std::vector<MapPoint>* buildLocationPoints) const
{
    Observation result;
    fillGenericGlobalState(result);
    fillPlayerInventory(result);

    beowulf::BuildLocations buildLocations(world_, playerId_, true, MaxBuildLocationCandidates);
    // Candidates around all warehouses and border military buildings (same for Beowulf and dataset
    // generation, so the chosen location doesn't influence the candidate set).
    buildLocations.calculateForPlayer(BUILDING_SIZE[type], BuildingProperties::isMilitary(type));

    // @todo: what are reasonable max values?
    result.global.push_back(normalize(buildLocations.getSum(), 0, 500));
    result.global.push_back(normalize(buildLocations.getSize(), 0, MaxBuildLocationCandidates));

    // Military buildings can't be placed close to another military building (see
    // GameWorld::SetBuildingSite); such candidates would always fail. Filtered only here, after the
    // global features above, so those stay identical to what the bundled models were trained with.
    std::vector<MapPoint> points;
    for(const auto& [pt, bq] : buildLocations.getAll())
    {
        if(BuildingProperties::isMilitary(type) && world_.isMilitaryBuildingNearNode(pt, playerId_))
            continue;
        points.push_back(pt);
    }

    result.numCandidates = 0;
    for(const MapPoint& pt : points)
    {
        if(featureVersion_ == FeatureVersion::V5)
            fillBuildLocationsCandidateState(result, pt, type);
        else
            fillBuildLocationsCandidateStateV6(result, pt, type);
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

Observation GameObserver::observeBuildOrder() const
{
    Observation result;
    fillGenericGlobalState(result);
    fillPlayerInventory(result);
    fillPlayerBuildings(result);
    fillPlayerTerritory(result);
    fillPlayerMilitary(result);
    fillPlayerEconomy(result);
    if(featureVersion_ >= FeatureVersion::V7)
        fillPlayerTrends(result);
    if(featureVersion_ >= FeatureVersion::V8)
        fillPlayerMilitarySpace(result);

    result.numCandidates = 0;
    result.candidateFeatureDim = 0;

    return result;
}

void GameObserver::fillGenericGlobalState(Observation& result) const
{
    const auto& world = world_;

    result.global.push_back(normalize(gf_, 0, MaxEarlyGameDurationGf));
    result.global.push_back(normalize(world.getWidth(), 0, MAX_MAP_SIZE));
    result.global.push_back(normalize(world.getHeight(), 0, MAX_MAP_SIZE));
    if(featureVersion_ == FeatureVersion::V5)
        result.global.push_back(normalize(world.getNumPlayers(), 0, world.getNumPlayers()));
    else
    {
        // V5's num_players was always 1 (normalized by itself) and the time saturated at 100k GF.
        result.global.push_back(normalize(world.getNumPlayers(), 0, MAX_PLAYERS));
        result.global.push_back(normalize(gf_, 0, MaxGameDurationGf));
    }
}

void GameObserver::fillPlayerInventory(Observation& result) const
{
    const auto& world = world_;
    const GamePlayer& player = world.getPlayer(playerId_);

    const auto& inv = player.getInventory();
    if(featureVersion_ == FeatureVersion::V5)
    {
        for(auto good : helpers::enumRange<GoodType>())
            result.global.push_back(normalizeLog(inv[good], MaxInventoryGoods));
    } else
    {
        // V6: one shield count for all nations (each nation stores its own shield type), so a model
        // trained with Romans sees the same input for every nation.
        unsigned shields = 0;
        for(auto good : helpers::enumRange<GoodType>())
        {
            if(convertShields(good) == GoodType::ShieldRomans)
                shields += inv[good];
            else
                result.global.push_back(normalizeLog(inv[good], MaxInventoryGoods));
        }
        result.global.push_back(normalizeLog(shields, MaxInventoryGoods));
    }
    for(auto job : helpers::enumRange<Job>())
        result.global.push_back(normalizeLog(inv[job], MaxInventoryJobs));
}

void GameObserver::fillPlayerBuildings(Observation& result) const
{
    const auto& world = world_;
    const GamePlayer& player = world.getPlayer(playerId_);

    // getBuildingRegister().getBuildings(bt) only supports "usual" building types (it asserts
    // otherwise); getBuildingNums() aggregates counts for all categories (usual, warehouses,
    // military, harbors) and is therefore safe to call for every valid BuildingType.
    const BuildingCount counts = player.getBuildingRegister().getBuildingNums();
    for(auto bt : helpers::enumRange<BuildingType>())
        if(BuildingProperties::isValid(bt))
            result.global.push_back(normalizeLog(counts.buildings[bt], MaxBuildingsPerType));
    // Open building sites per type (and in total): without them, a pending site is indistinguishable
    // from "not built at all", which makes the model order the same building type again and again.
    for(auto bt : helpers::enumRange<BuildingType>())
        if(BuildingProperties::isValid(bt))
            result.global.push_back(normalizeLog(counts.buildingSites[bt], MaxBuildingSitesPerType));
    result.global.push_back(normalizeLog(static_cast<unsigned>(player.getBuildingRegister().getBuildingSites().size()),
                                         MaxBuildingSitesTotal));
}

void GameObserver::fillPlayerMilitary(Observation& result) const
{
    const auto& world = world_;
    const GamePlayer& player = world.getPlayer(playerId_);
    const auto& buildings = player.getBuildingRegister();

    // Soldiers per rank: in warehouses, then in military buildings
    const auto& inv = player.getInventory();
    for(const Job job : SOLDIER_JOBS)
        result.global.push_back(normalizeLog(inv[job], MaxSoldiersPerRank));
    std::array<unsigned, NUM_SOLDIER_RANKS> soldiersInBuildings{};
    // Military buildings per FrontierDistance (Far, Mid, Harbor, Near)
    helpers::EnumArray<unsigned, FrontierDistance> numByFrontierDistance{};
    for(const nobMilitary* bld : buildings.getMilitaryBuildings())
    {
        ++numByFrontierDistance[bld->getFrontierDistance()];
        for(const auto& soldier : bld->getTroops())
            ++soldiersInBuildings[std::min<unsigned>(soldier.getRank(), NUM_SOLDIER_RANKS - 1)];
    }
    for(const unsigned num : soldiersInBuildings)
        result.global.push_back(normalizeLog(num, MaxSoldiersPerRank));
    for(const unsigned num : numByFrontierDistance)
        result.global.push_back(normalizeLog(num, MaxMilitaryBuildings));

    // Threat: visible enemy military buildings near own military buildings/warehouses
    std::vector<MapPoint> ownPositions;
    for(const nobMilitary* bld : buildings.getMilitaryBuildings())
        ownPositions.push_back(bld->getPos());
    for(const nobBaseWarehouse* wh : buildings.getStorehouses())
        ownPositions.push_back(wh->getPos());
    unsigned enemyMilitaryNearby = 0;
    unsigned ownLand = player.getStatisticCurrentValue(StatisticType::Country);
    unsigned maxEnemyLand = 0;
    for(unsigned otherId = 0; otherId < world.getNumPlayers(); ++otherId)
    {
        const GamePlayer& other = world.getPlayer(otherId);
        if(otherId == playerId_ || !other.isUsed() || other.isDefeated() || player.isAlly(otherId))
            continue;
        maxEnemyLand = std::max(maxEnemyLand, other.getStatisticCurrentValue(StatisticType::Country));
        for(const nobMilitary* enemyBld : other.getBuildingRegister().getMilitaryBuildings())
        {
            const MapPoint enemyPos = enemyBld->getPos();
            if(world.calcVisiblityWithAllies(enemyPos, playerId_) == Visibility::Invisible)
                continue;
            if(std::any_of(ownPositions.begin(), ownPositions.end(), [&](const MapPoint& pos) {
                   return world.calcDistance(pos, enemyPos) <= EnemyMilitaryNearbyDistance;
               }))
                ++enemyMilitaryNearby;
        }
    }
    result.global.push_back(normalizeLog(enemyMilitaryNearby, MaxEnemyMilitaryNearby));
    // Own share of the land compared to the strongest enemy (0.5 = equal)
    result.global.push_back(ownLand + maxEnemyLand == 0 ? 0.5f :
                                                          static_cast<float>(ownLand) / (ownLand + maxEnemyLand));
    if(featureVersion_ == FeatureVersion::V5)
        return;

    // V6: soldier demand and supply. Missing troops = free places in own military buildings;
    // recruits = soldiers the warehouses could make from beer, swords and shields right now.
    unsigned missingTroops = 0;
    for(const nobMilitary* bld : buildings.getMilitaryBuildings())
        missingTroops += bld->getMaxTroopsCt() - std::min(bld->getMaxTroopsCt(), bld->getNumTroops());
    unsigned shields = 0;
    for(const GoodType shield : SHIELD_TYPES)
        shields = std::max(shields, inv[shield]); // SHIELD_TYPES lists Japanese shields twice
    const unsigned recruits = std::min({inv[GoodType::Beer], inv[GoodType::Sword], shields});
    // All visible enemy military buildings (V5 only counts those near own buildings).
    result.global.push_back(normalizeLog(missingTroops, MaxMissingTroops));
    result.global.push_back(normalizeLog(recruits, MaxRecruits));
    result.global.push_back(normalizeLog(static_cast<unsigned>(getPositions().enemyMilitary.size()), MaxEnemyMilitary));
}

void GameObserver::fillPlayerEconomy(Observation& result) const
{
    const GamePlayer& player = world_.getPlayer(playerId_);
    const auto& buildings = player.getBuildingRegister();
    const auto& inv = player.getInventory();

    unsigned unoccupied = 0;
    // Unoccupied buildings whose worker can't be recruited right now (no worker and no tool in store)
    unsigned missingTool = 0;
    unsigned productivitySum = 0;
    unsigned numOccupied = 0;
    for(const auto bt : helpers::enumRange<BuildingType>())
    {
        if(!BuildingProperties::isValid(bt) || !BuildingProperties::isUsual(bt))
            continue;
        for(const nobUsual* bld : buildings.getBuildings(bt))
        {
            if(bld->hasWorker())
            {
                productivitySum += bld->getProductivity();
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
    for(const nobMilitary* bld : buildings.getMilitaryBuildings())
    {
        if(bld->getNumTroops() == 0)
            ++unoccupiedMilitary;
    }
    result.global.push_back(normalizeLog(unoccupied, MaxUnoccupiedBuildings));
    result.global.push_back(normalizeLog(missingTool, MaxUnoccupiedBuildings));
    result.global.push_back(normalizeLog(unoccupiedMilitary, MaxUnoccupiedBuildings));
    result.global.push_back(numOccupied == 0 ? 0.f : normalize(productivitySum / numOccupied, 0, 100));
    if(featureVersion_ == FeatureVersion::V5)
        return;

    // V6: occupied buildings that produce nothing (missing input wares), in total and for mines (food).
    unsigned idle = 0;
    unsigned idleMines = 0;
    for(const auto bt : helpers::enumRange<BuildingType>())
    {
        if(!BuildingProperties::isValid(bt) || !BuildingProperties::isUsual(bt))
            continue;
        for(const nobUsual* bld : buildings.getBuildings(bt))
        {
            if(bld->hasWorker() && bld->getProductivity() == 0)
            {
                ++idle;
                if(BuildingProperties::isMine(bt))
                    ++idleMines;
            }
        }
    }
    result.global.push_back(normalizeLog(idle, MaxUnoccupiedBuildings));
    result.global.push_back(normalizeLog(idleMines, MaxUnoccupiedBuildings));
}

void GameObserver::fillPlayerTerritory(Observation& result) const
{
    const auto& world = world_;
    const GamePlayer& player = world.getPlayer(playerId_);
    const uint8_t playerOwner = static_cast<uint8_t>(playerId_ + 1);
    const MapPoint hqPos = player.getHQPos();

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

    RTTR_FOREACH_PT(MapPoint, world.getSize())
    {
        const MapNode& node = world.getNode(pt);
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

            if(const auto* obj = world.getNO(pt))
            {
                if(obj->getType() == NodalObjectType::Tree)
                    ++trees;
                else if(obj->getType() == NodalObjectType::Animal)
                    ++animals;
            }
            // Animals are figures, not nodal objects: V5 always counted 0.
            if(featureVersion_ != FeatureVersion::V5)
            {
                for(const auto& figure : world.getFigures(pt))
                {
                    if(figure.getGOT() == GO_Type::Animal)
                        ++animals;
                }
            }

            switch(world.getBQ(pt, playerId_))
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
            distanceToNearestEnemy = std::min(distanceToNearestEnemy, world.calcDistance(hqPos, pt));
    }

    if(featureVersion_ != FeatureVersion::V5)
    {
        for(const unsigned count : {trees, animals})
            result.global.push_back(normalizeLog(count, MaxTerritoryObjectCountV6));
        for(const unsigned amount : {iron, gold, coal, granite, water, fish})
            result.global.push_back(normalizeLog(amount, MaxTerritoryResourceAmountV6));
        for(const unsigned count : {bqFlag, bqMine, bqHut, bqHouse, bqCastle, bqHarbor})
            result.global.push_back(normalizeLog(count, MaxBuildLocationsPerQualityV6));
        result.global.push_back(normalizeLog(distanceToNearestEnemy, MaxDistanceV6));
        return;
    }
    result.global.push_back(normalize(trees, 0, MaxTerritoryObjectCount));
    result.global.push_back(normalize(animals, 0, MaxTerritoryObjectCount));
    result.global.push_back(normalize(iron, 0, MaxTerritoryResourceAmount));
    result.global.push_back(normalize(gold, 0, MaxTerritoryResourceAmount));
    result.global.push_back(normalize(coal, 0, MaxTerritoryResourceAmount));
    result.global.push_back(normalize(granite, 0, MaxTerritoryResourceAmount));
    result.global.push_back(normalize(water, 0, MaxTerritoryResourceAmount));
    result.global.push_back(normalize(fish, 0, MaxTerritoryResourceAmount));

    result.global.push_back(normalize(bqFlag, 0, MaxBuildLocationsPerQuality));
    result.global.push_back(normalize(bqMine, 0, MaxBuildLocationsPerQuality));
    result.global.push_back(normalize(bqHut, 0, MaxBuildLocationsPerQuality));
    result.global.push_back(normalize(bqHouse, 0, MaxBuildLocationsPerQuality));
    result.global.push_back(normalize(bqCastle, 0, MaxBuildLocationsPerQuality));
    result.global.push_back(normalize(bqHarbor, 0, MaxBuildLocationsPerQuality));

    result.global.push_back(normalize(distanceToNearestEnemy, 0, MAX_MAP_SIZE));
}

void GameObserver::fillBuildLocationsCandidateState(Observation& result, const MapPoint& pt, BuildingType type) const
{
    const auto& world = world_;
    const GamePlayer& player = world.getPlayer(playerId_);
    const uint8_t playerOwner = static_cast<uint8_t>(playerId_ + 1);

    // Distance to HQ
    unsigned distance = world.calcDistance(pt, player.getHQPos());
    result.candidates.push_back(normalize(distance, 0, MaxDistanceToHQ));

    // Distance to nearest building of the same type
    distance = distanceToNearest(pt, playerId_, {type});
    result.candidates.push_back(normalize(distance, 0, MaxDistanceToNearestBuilding));

    // Distance to nearest building that consumes the goods produced by this building type
    if(holds_alternative<GoodType>(BLD_WORK_DESC[type].producedWare))
    {
        const GoodType producedGood = get<GoodType>(BLD_WORK_DESC[type].producedWare);
        const auto consumingBuildingTypes = getBuildingsExpectingGood(producedGood);
        distance = distanceToNearest(pt, playerId_, consumingBuildingTypes);
        result.candidates.push_back(normalize(distance, 0, MaxDistanceToNearestBuilding));
    } else
        result.candidates.push_back(-1.0f); // no producing building

    // Distance to nearest warehouse
    static const std::vector<BuildingType> warehouseTypes = {BuildingType::Headquarters, BuildingType::HarborBuilding,
                                                             BuildingType::Storehouse};
    distance = distanceToNearest(pt, playerId_, warehouseTypes);
    result.candidates.push_back(normalize(distance, 0, MaxDistanceToNearestBuilding));

    // Distance to nearest farm
    distance = distanceToNearest(pt, playerId_, {BuildingType::Farm});
    result.candidates.push_back(normalize(distance, 0, nofFarmhand::getWorkRadius(world_.getGGS(), Job::Farmer) + 2));

    // In case the building needs raw materials, get the available materials in the surrounding area
    unsigned numResources = availableResources(pt, type);
    result.candidates.push_back(normalize(numResources, 0, MaxResources));

    // collect stats about sourrounding (BuildingQualities, Visible vs Fogged, enemy buildings, etc.)
    unsigned foggedCount = 0;
    unsigned enemyTerritory = 0;
    unsigned ownedTerritory = 0;
    unsigned distanceToEnemy = std::numeric_limits<unsigned>::max();
    unsigned distanceToBorder = std::numeric_limits<unsigned>::max();
    unsigned distanceToNearestEnemyMilitary = std::numeric_limits<unsigned>::max();
    unsigned distanceToNearestEnemyCatapult = std::numeric_limits<unsigned>::max();
    unsigned distanceToNearestMilitary = std::numeric_limits<unsigned>::max();
    const auto& pointsInRadius = world.getPointsInRadius(pt, 10);
    for(const MapPoint& nb : pointsInRadius)
    {
        const MapNode& node = world.getNode(nb);
        const uint8_t info = getNodeInfo(nb);
        if(info & NodeFogged)
            foggedCount++;
        if(node.owner == playerOwner)
            ownedTerritory++;
        else if(node.owner != 0)
        {
            enemyTerritory++;
            distanceToEnemy = std::min(distanceToEnemy, world.calcDistance(pt, nb));
        } else
            distanceToBorder = std::min(distanceToBorder, world.calcDistance(pt, nb));

        if(info & (NodeMilitaryBuilding | NodeEnemyCatapult))
        {
            const unsigned distance = world.calcDistance(pt, nb);
            if(info & NodeMilitaryBuilding)
                distanceToNearestMilitary = std::min(distanceToNearestMilitary, distance);
            if(info & NodeEnemyMilitaryBuilding)
                distanceToNearestEnemyMilitary = std::min(distanceToNearestEnemyMilitary, distance);
            else if(info & NodeEnemyCatapult)
                distanceToNearestEnemyCatapult = std::min(distanceToNearestEnemyCatapult, distance);
        }
    }
    result.candidates.push_back(normalize(foggedCount, 0, pointsInRadius.size()));
    result.candidates.push_back(normalize(ownedTerritory, 0, pointsInRadius.size()));
    result.candidates.push_back(normalize(enemyTerritory, 0, pointsInRadius.size()));
    result.candidates.push_back(normalize(distanceToEnemy, 0, MaxDistanceToNearestEnemyBorder));
    result.candidates.push_back(normalize(distanceToBorder, 0, MaxDistanceToBorder));
    result.candidates.push_back(normalize(distanceToNearestEnemyMilitary, 0, MaxDistanceToNearestEnemyMilitary));
    result.candidates.push_back(normalize(distanceToNearestEnemyCatapult, 0, MaxDistanceToNearestEnemyCatapult));
    result.candidates.push_back(normalize(distanceToNearestMilitary, 0, MaxDistanceToNearestMilitary));
    result.candidates.push_back(militaryLandGain(pt, type));
}

void GameObserver::fillBuildLocationsCandidateStateV6(Observation& result, const MapPoint& pt, BuildingType type) const
{
    const auto& world = world_;
    const GamePlayer& player = world.getPlayer(playerId_);
    const uint8_t playerOwner = static_cast<uint8_t>(playerId_ + 1);
    const Positions& positions = getPositions();

    result.candidates.push_back(normalizeLog(world.calcDistance(pt, player.getHQPos()), MaxDistanceV6));
    result.candidates.push_back(normalizeLog(distanceToNearest(pt, playerId_, {type}), MaxDistanceV6));

    // Consumers of the produced ware: a flag whether there is such a ware, then the distance (V5 used -1
    // for "no ware" in the same feature).
    if(holds_alternative<GoodType>(BLD_WORK_DESC[type].producedWare))
    {
        const GoodType producedGood = get<GoodType>(BLD_WORK_DESC[type].producedWare);
        result.candidates.push_back(1.f);
        result.candidates.push_back(
          normalizeLog(distanceToNearest(pt, playerId_, getBuildingsExpectingGood(producedGood)), MaxDistanceV6));
    } else
    {
        result.candidates.push_back(0.f);
        result.candidates.push_back(1.f);
    }

    // V5's distanceToNearest skipped warehouses (not "usual" buildings), so this was always 1.
    result.candidates.push_back(normalizeLog(distanceToNearestOf(pt, positions.ownWarehouses), MaxDistanceV6));
    result.candidates.push_back(normalizeLog(distanceToNearest(pt, playerId_, {BuildingType::Farm}), MaxDistanceV6));
    result.candidates.push_back(normalizeLog(availableResources(pt, type), 2 * MaxResources));

    unsigned foggedCount = 0;
    unsigned enemyTerritory = 0;
    unsigned ownedTerritory = 0;
    unsigned distanceToEnemy = std::numeric_limits<unsigned>::max();
    unsigned distanceToBorder = std::numeric_limits<unsigned>::max();
    unsigned distanceToFlag = std::numeric_limits<unsigned>::max();
    const MapPoint flagPt = world.getNeighbour(pt, Direction::SouthEast);
    const auto& pointsInRadius = world.getPointsInRadius(pt, 10);
    for(const MapPoint& nb : pointsInRadius)
    {
        const MapNode& node = world.getNode(nb);
        const uint8_t info = getNodeInfo(nb);
        if(info & NodeFogged)
            foggedCount++;
        if(node.owner == playerOwner)
            ownedTerritory++;
        else if(node.owner != 0)
        {
            enemyTerritory++;
            distanceToEnemy = std::min(distanceToEnemy, world.calcDistance(pt, nb));
        } else
            distanceToBorder = std::min(distanceToBorder, world.calcDistance(pt, nb));
        if(info & NodeOwnFlag)
            distanceToFlag = std::min(distanceToFlag, world.calcDistance(flagPt, nb));
    }
    // Distances within the scanned radius; "none in the radius" maps to 1.
    const auto radiusDistance = [](unsigned distance) {
        return distance > 10 ? 1.f : static_cast<float>(distance) / 11.f;
    };
    result.candidates.push_back(normalize(foggedCount, 0, pointsInRadius.size()));
    result.candidates.push_back(normalize(ownedTerritory, 0, pointsInRadius.size()));
    result.candidates.push_back(normalize(enemyTerritory, 0, pointsInRadius.size()));
    result.candidates.push_back(radiusDistance(distanceToEnemy));
    result.candidates.push_back(radiusDistance(distanceToBorder));
    result.candidates.push_back(normalizeLog(distanceToNearestOf(pt, positions.enemyMilitary), MaxDistanceV6));
    result.candidates.push_back(normalizeLog(distanceToNearestOf(pt, positions.enemyCatapults), MaxDistanceV6));
    result.candidates.push_back(normalizeLog(distanceToNearestOf(pt, positions.ownMilitary), MaxDistanceV6));
    result.candidates.push_back(militaryLandGain(pt, type));

    // Road connection: distance from the building's flag to the nearest own flag (0 = the flag exists).
    result.candidates.push_back(distanceToFlag > MaxFlagDistance ?
                                  1.f :
                                  static_cast<float>(distanceToFlag) / static_cast<float>(MaxFlagDistance + 1));

    // Spot size wasted: quality of the spot above what the building needs (a hut on a castle spot).
    const auto sizeRank = [](BuildingQuality bq) -> unsigned {
        switch(bq)
        {
            case BuildingQuality::Hut: return 1;
            case BuildingQuality::House: return 2;
            case BuildingQuality::Castle:
            case BuildingQuality::Harbor: return 3;
            default: return 0;
        }
    };
    const unsigned spotRank = sizeRank(world.getBQ(pt, playerId_));
    const unsigned neededRank = sizeRank(BUILDING_SIZE[type]);
    result.candidates.push_back(
      spotRank > neededRank && neededRank > 0 ? static_cast<float>(spotRank - neededRank) / 2.f : 0.f);
    if(featureVersion_ < FeatureVersion::V7)
        return;

    // V7: building qualities the building would take from the spots around it (compact building). Mine
    // spots don't count (rank 0).
    {
        const BuildingQuality ownBq = BUILDING_SIZE[type];
        const BQCalculatorPreview bqc(world, pt, ownBq == BuildingQuality::Mine ? BuildingQuality::Hut : ownBq);
        unsigned lost = 0;
        for(const MapPoint& nb : world.getPointsInRadius(pt, BlockedSpotsRadius))
        {
            if(nb == pt)
                continue;
            const unsigned before = sizeRank(world.getBQ(nb, playerId_));
            if(before == 0)
                continue;
            const unsigned after =
              std::min(before, sizeRank(bqc(nb, [&](const MapPoint& pos) { return world.isOnRoad(pos); })));
            lost += before - after;
        }
        result.candidates.push_back(normalizeLog(lost, MaxLostSpotSize));
    }

    // V7: distance to the suppliers of the input wares (mean over the wares; warehouses supply all).
    const auto& waresNeeded = BLD_WORK_DESC[type].waresNeeded;
    if(waresNeeded.empty())
    {
        result.candidates.push_back(0.f);
        result.candidates.push_back(1.f);
    } else
    {
        float sum = 0.f;
        for(unsigned i = 0; i < waresNeeded.size(); ++i)
        {
            const GoodType good = waresNeeded[i];
            const unsigned distance = std::min(distanceToNearest(pt, playerId_, getBuildingsProducingGood(good)),
                                               distanceToNearestOf(pt, positions.ownWarehouses));
            sum += normalizeLog(distance, MaxDistanceV6);
        }
        result.candidates.push_back(1.f);
        result.candidates.push_back(sum / static_cast<float>(waresNeeded.size()));
    }
}

void GameObserver::fillPlayerMilitarySpace(Observation& result) const
{
    BuildLocations locations(world_, playerId_, false, std::numeric_limits<unsigned>::max());
    locations.calculateForPlayer(BuildingQuality::Hut, true);
    unsigned huts = 0, houses = 0, castles = 0;
    for(const auto& [pt, bq] : locations.getAll())
    {
        huts += canUseBq(bq, BuildingQuality::Hut) ? 1 : 0;
        houses += canUseBq(bq, BuildingQuality::House) ? 1 : 0;
        castles += canUseBq(bq, BuildingQuality::Castle) ? 1 : 0;
    }
    result.global.push_back(normalizeLog(huts, MaxFreeMilitarySpots));
    result.global.push_back(normalizeLog(houses, MaxFreeMilitarySpots));
    result.global.push_back(normalizeLog(castles, MaxFreeMilitarySpots));
}

void GameObserver::fillPlayerTrends(Observation& result) const
{
    const auto& world = world_;
    const GamePlayer& player = world.getPlayer(playerId_);
    // The 15-minute statistic holds one entry per 30 s step; entries before the game start are 0.
    const auto valueBefore = [](const GamePlayer::Statistic& stat, StatisticType type, unsigned steps) {
        return stat.data[type][(stat.currentIndex + NUM_STAT_STEPS - steps) % NUM_STAT_STEPS];
    };
    const GamePlayer::Statistic& own = player.getStatistic(StatisticTime::T15Minutes);

    // Goods produced in the last TrendSteps steps, per statistic category (wood, boards, stones, food,
    // water, beer, coal, iron ore, gold, iron, coins, tools, weapons, boats).
    for(unsigned i = 0; i < NUM_STAT_MERCHANDISE_TYPES; ++i)
    {
        unsigned produced = 0;
        for(unsigned step = 0; step < TrendSteps; ++step)
            produced += own.merchandiseData[i][(own.currentIndex + NUM_STAT_STEPS - step) % NUM_STAT_STEPS];
        result.global.push_back(normalizeLog(produced, MaxProducedGoods));
    }

    // Relative change of land and military over the last TrendSteps steps, own and of the strongest enemy.
    const auto trend = [&](const GamePlayer::Statistic& stat, StatisticType type) {
        const float now = static_cast<float>(valueBefore(stat, type, 0));
        const float before = static_cast<float>(valueBefore(stat, type, TrendSteps));
        return std::clamp((now - before) / std::max(before, 10.f), -1.f, 1.f);
    };
    const GamePlayer* strongestEnemy = nullptr;
    for(unsigned otherId = 0; otherId < world.getNumPlayers(); ++otherId)
    {
        const GamePlayer& other = world.getPlayer(otherId);
        if(otherId == playerId_ || !other.isUsed() || other.isDefeated() || player.isAlly(otherId))
            continue;
        if(!strongestEnemy
           || other.getStatisticCurrentValue(StatisticType::Country)
                > strongestEnemy->getStatisticCurrentValue(StatisticType::Country))
            strongestEnemy = &other;
    }
    for(const StatisticType type : {StatisticType::Country, StatisticType::Military})
    {
        result.global.push_back(trend(own, type));
        result.global.push_back(strongestEnemy ? trend(strongestEnemy->getStatistic(StatisticTime::T15Minutes), type) :
                                                 0.f);
    }

    // Time since the last building site of each type (1 = never / long ago).
    for(const auto bt : helpers::enumRange<BuildingType>())
    {
        if(!BuildingProperties::isValid(bt))
            continue;
        const unsigned last = buildHistory_ ? buildHistory_->lastSiteGf(bt) : BuildHistory::Never;
        result.global.push_back(last == BuildHistory::Never || last > gf_ ? 1.f :
                                                                            normalizeLog(gf_ - last, MaxGfSinceOrder));
    }
}

const GameObserver::Positions& GameObserver::getPositions() const
{
    if(positions_)
        return *positions_;
    positions_ = std::make_unique<Positions>();
    const GamePlayer& player = world_.getPlayer(playerId_);
    for(const nobBaseWarehouse* wh : player.getBuildingRegister().getStorehouses())
        positions_->ownWarehouses.push_back(wh->getPos());
    for(const nobMilitary* bld : player.getBuildingRegister().getMilitaryBuildings())
        positions_->ownMilitary.push_back(bld->getPos());
    for(unsigned otherId = 0; otherId < world_.getNumPlayers(); ++otherId)
    {
        const GamePlayer& other = world_.getPlayer(otherId);
        if(otherId == playerId_ || !other.isUsed() || player.isAlly(otherId))
            continue;
        const auto isVisible = [&](const MapPoint& pos) {
            return world_.calcVisiblityWithAllies(pos, playerId_) != Visibility::Invisible;
        };
        for(const nobMilitary* bld : other.getBuildingRegister().getMilitaryBuildings())
        {
            if(isVisible(bld->getPos()))
                positions_->enemyMilitary.push_back(bld->getPos());
        }
        for(const nobUsual* bld : other.getBuildingRegister().getBuildings(BuildingType::Catapult))
        {
            if(isVisible(bld->getPos()))
                positions_->enemyCatapults.push_back(bld->getPos());
        }
    }
    return *positions_;
}

unsigned GameObserver::distanceToNearestOf(const MapPoint& pt, const std::vector<MapPoint>& positions) const
{
    unsigned distance = std::numeric_limits<unsigned>::max();
    for(const MapPoint& pos : positions)
        distance = std::min(distance, world_.calcDistance(pt, pos));
    return distance;
}

unsigned GameObserver::availableStones(const MapPoint& pt, unsigned radius) const
{
    const auto& world = world_;
    // Stone piles block walking, so look at the neighbours of every reachable point; each pile once.
    if(stoneSeen_.empty())
        stoneSeen_.resize(static_cast<size_t>(world.getSize().x) * world.getSize().y, 0);
    ++stoneSeenStamp_;
    unsigned amount = 0;
    depthFirstSearch(
      world, pt,
      [&](const MapPoint& pt2, Direction dir) {
          if(world.calcDistance(pt, pt2) > radius)
              return false;
          return isWalkableEdge(pt2, dir);
      },
      [&](const MapPoint& pt2) {
          for(const Direction dir : helpers::EnumRange<Direction>{})
          {
              const MapPoint nb = world.getNeighbour(pt2, dir);
              if(world.calcDistance(pt, nb) > radius)
                  continue;
              unsigned& seen = stoneSeen_[world.getIdx(nb)];
              if(seen == stoneSeenStamp_)
                  continue;
              seen = stoneSeenStamp_;
              if(const auto* granite = dynamic_cast<const noGranite*>(world.getNO(nb)))
                  amount += granite->getSize() + 1;
          }
      });
    return amount;
}

unsigned GameObserver::freeSpace(const MapPoint& pt, unsigned radius) const
{
    unsigned amount = 0;
    for(const MapPoint& curPt : world_.getPointsInRadiusWithCenter(pt, radius))
    {
        const noBase* obj = world_.getNO(curPt);
        if(!obj || obj->getType() == NodalObjectType::Nothing)
            ++amount;
    }
    return amount;
}

bool GameObserver::isWalkableEdge(const MapPoint& pt, Direction dir) const
{
    if(walkableEdges_.empty())
        walkableEdges_.resize(
          static_cast<size_t>(world_.getSize().x) * world_.getSize().y * helpers::NumEnumValues_v<Direction>, 0);
    uint8_t& cached =
      walkableEdges_[world_.getIdx(pt) * helpers::NumEnumValues_v<Direction> + static_cast<unsigned>(dir)];
    if(cached == 0)
    {
        const PathConditionHuman walkable(world_);
        cached = (walkable.isNodeOk(pt) && walkable.isEdgeOk(pt, dir)) ? 2 : 1;
    }
    return cached == 2;
}

uint8_t GameObserver::getNodeInfo(const MapPoint& pt) const
{
    if(nodeInfo_.empty())
        nodeInfo_.resize(static_cast<size_t>(world_.getSize().x) * world_.getSize().y, 0);
    uint8_t& info = nodeInfo_[world_.getIdx(pt)];
    if(info & NodeInfoKnown)
        return info;
    info = NodeInfoKnown;
    if(world_.calcVisiblityWithAllies(pt, playerId_) == Visibility::FogOfWar)
        info |= NodeFogged;
    if(const auto* flag = world_.getSpecObj<noFlag>(pt))
    {
        if(flag->getPlayer() == playerId_)
            info |= NodeOwnFlag;
    }
    if(const auto* building = world_.getSpecObj<noBuilding>(pt))
    {
        const bool military = BuildingProperties::isMilitary(building->getBuildingType());
        if(military)
            info |= NodeMilitaryBuilding;
        if(building->getPlayer() != playerId_)
        {
            if(military)
                info |= NodeEnemyMilitaryBuilding;
            else if(building->getBuildingType() == BuildingType::Catapult)
                info |= NodeEnemyCatapult;
        }
    }
    return info;
}

float GameObserver::militaryLandGain(const MapPoint& pt, BuildingType type) const
{
    unsigned radius;
    switch(type)
    {
        case BuildingType::Barracks: radius = MILITARY_RADIUS[0]; break;
        case BuildingType::Guardhouse: radius = MILITARY_RADIUS[1]; break;
        case BuildingType::Watchtower: radius = MILITARY_RADIUS[2]; break;
        case BuildingType::Fortress: radius = MILITARY_RADIUS[3]; break;
        default: return 0.f;
    }
    const uint8_t playerOwner = static_cast<uint8_t>(playerId_ + 1);
    const auto points = world_.getPointsInRadiusWithCenter(pt, radius);
    unsigned notOwned = 0;
    for(const MapPoint& curPt : points)
    {
        if(world_.getNode(curPt).owner != playerOwner && (!usableLandGain_ || isUsableLand(world_, curPt)))
            ++notOwned;
    }
    return points.empty() ? 0.f : static_cast<float>(notOwned) / static_cast<float>(points.size());
}

bool GameObserver::isUsableLand(const GameWorld& world, const MapPoint& pt)
{
    return world.hasTerrain(pt, [](const TerrainDesc& desc) { return desc.is(ETerrain::Walkable); });
}

unsigned GameObserver::countUsableLand(const GameWorld& world, unsigned playerId)
{
    const auto owner = static_cast<uint8_t>(playerId + 1);
    unsigned count = 0;
    RTTR_FOREACH_PT(MapPoint, world.getSize())
    {
        if(world.getNode(pt).owner == owner && isUsableLand(world, pt))
            ++count;
    }
    return count;
}

float GameObserver::normalizeLog(unsigned value, unsigned max)
{
    return std::min(1.f, static_cast<float>(std::log1p(value) / std::log1p(max)));
}

float GameObserver::normalize(unsigned value, unsigned min, unsigned max) const
{
    if(value < min)
        return 0.0f;
    if(value > max)
        return 1.0f;
    return static_cast<float>(value - min) / static_cast<float>(max - min);
}

unsigned GameObserver::distanceToNearest(const MapPoint& pt, uint8_t playerId,
                                         const std::vector<BuildingType>& buildingTypes) const
{
    unsigned distance = std::numeric_limits<unsigned>::max();
    for(const BuildingType buildingType : buildingTypes)
        if(BuildingProperties::isUsual(buildingType))
            for(const auto* bld : world_.getPlayer(playerId).getBuildingRegister().getBuildings(buildingType))
                distance = std::min(distance, world_.calcDistance(pt, bld->getPos()));
    return distance;
}

unsigned GameObserver::availableResources(const MapPoint& pt, BuildingType type) const
{
    const auto& world = world_;
    const uint8_t playerOwner = static_cast<uint8_t>(playerId_ + 1);

    switch(type)
    {
        case BuildingType::Woodcutter:
            return availableWalkableResources(pt, ResourceType::Nothing,
                                              nofFarmhand::getWorkRadius(world_.getGGS(), Job::Woodcutter));
        case BuildingType::Fishery:
            // Fish live in the water, which isn't walkable: count all points in the radius.
            return availableResources(pt, ResourceType::Fish, nofFarmhand::getWorkRadius(world_.getGGS(), Job::Fisher));
        case BuildingType::Quarry:
            // Surface stone piles; ResourceType::Granite is the underground resource of granite mines.
            return availableStones(pt, nofFarmhand::getWorkRadius(world_.getGGS(), Job::Stonemason));
        case BuildingType::GraniteMine: return availableResources(pt, ResourceType::Granite, 2);
        case BuildingType::Forester: return freeSpace(pt, nofFarmhand::getWorkRadius(world_.getGGS(), Job::Forester));
        case BuildingType::IronMine: return availableResources(pt, ResourceType::Iron, 2);
        case BuildingType::GoldMine: return availableResources(pt, ResourceType::Gold, 2);
        case BuildingType::CoalMine: return availableResources(pt, ResourceType::Coal, 2);
        case BuildingType::Well: return availableResources(pt, ResourceType::Water, 2);
        case BuildingType::Vineyard:
            return availableResources(pt, ResourceType::Nothing,
                                      nofFarmhand::getWorkRadius(world_.getGGS(), Job::Winegrower));
        case BuildingType::Farm:
        {
            unsigned radius = nofFarmhand::getWorkRadius(world_.getGGS(), Job::Farmer);
            unsigned amount = 0;
            depthFirstSearch(
              world, pt,
              [&](const MapPoint& pt2, Direction dir) {
                  if(world.calcDistance(pt, pt2) > radius)
                      return false;
                  return isWalkableEdge(pt2, dir);
              },
              [&](const MapPoint& pt2) {
                  if(world.getNode(pt2).owner != playerOwner)
                      return;
                  if(nofFarmer::getNewFieldPointQuality(world, pt2) == nofFarmhand::PointQuality::Class2)
                      ++amount;
              });
            return amount;
        }
        default: return 0;
    }
}

unsigned GameObserver::availableResources(const MapPoint& pt, ResourceType type, unsigned radius) const
{
    unsigned amount = 0;
    for(const MapPoint& curPt : world_.getPointsInRadiusWithCenter(pt, radius))
    {
        const Resource resource = world_.getNode(curPt).resources;
        if(type == ResourceType::Nothing)
        {
            if(resource.getType() == ResourceType::Nothing)
                ++amount;
        } else if(resource.getType() == type)
            amount += resource.getAmount();
    }
    return amount;
}

unsigned GameObserver::availableWalkableResources(const MapPoint& pt, ResourceType type, unsigned radius) const
{
    const auto& world = world_;
    unsigned amount = 0;

    depthFirstSearch(
      world, pt,
      [&](const MapPoint& pt2, Direction dir) {
          if(world.calcDistance(pt, pt2) > radius)
              return false;
          return isWalkableEdge(pt2, dir);
      },
      [&](const MapPoint& pt2) {
          if(type == ResourceType::Nothing)
          {
              if(world.getNO(pt2) && world.getNO(pt2)->getType() == NodalObjectType::Tree)
                  ++amount;
              return;
          }

          const Resource resource = world.getNode(pt2).resources;
          if(resource.getType() == type)
              amount += resource.getAmount();
      });

    return amount;
}

} // namespace beowulf
