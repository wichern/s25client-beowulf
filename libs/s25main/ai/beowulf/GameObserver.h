// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/beowulf/BuildHistory.h"
#include "ai/beowulf/Observation.h"

#include "gameTypes/BuildingType.h"
#include "gameTypes/Direction.h"
#include "gameTypes/MapCoordinates.h"
#include "gameTypes/Resource.h"

#include <cstdint>
#include <memory>
#include <vector>

class GameWorld;

namespace beowulf {

// Collects the current game state for a given player and GF and provides it in a format that can be used by the AI
class GameObserver
{
    // V6 caps. Distances and counts are normalized logarithmically (normalizeLog), so the near range
    // keeps its resolution while far values still differ (V5 saturated many of them).
    static constexpr unsigned MaxGameDurationGf = 400000;
    static constexpr unsigned MaxDistanceV6 = 128;
    static constexpr unsigned MaxTerritoryObjectCountV6 = 3000;
    static constexpr unsigned MaxTerritoryResourceAmountV6 = 30000;
    static constexpr unsigned MaxBuildLocationsPerQualityV6 = 3000;
    static constexpr unsigned MaxMissingTroops = 200;
    static constexpr unsigned MaxRecruits = 200;
    static constexpr unsigned MaxEnemyMilitary = 100;
    static constexpr unsigned MaxFlagDistance = 10;
    // V7
    static constexpr unsigned TrendSteps = 10; // statistic steps (30 s each) for production and trends
    static constexpr unsigned MaxProducedGoods = 300;
    static constexpr unsigned MaxGfSinceOrder = 20000;
    static constexpr unsigned MaxLostSpotSize = 20;
    /// Sum over the spots within this radius of the building qualities a building would remove.
    static constexpr unsigned BlockedSpotsRadius = 2;
    // V8
    static constexpr unsigned MaxFreeMilitarySpots = 2000;

    static constexpr unsigned MaxEarlyGameDurationGf =
      100000; // after this GF, we consider the game to be in the "late" phase
    static constexpr unsigned MaxDistanceToHQ =
      1000; // after this distance, we consider the building to be "far away" from the HQ
    static constexpr unsigned MaxDistanceToNearestBuilding =
      100; // after this distance, we consider the building to be "far away" from the nearest building of the same type
    static constexpr unsigned MaxDistanceToNearestEnemyMilitary =
      100; // after this distance, we consider the building to be "far away" from the nearest enemy military building
    static constexpr unsigned MaxDistanceToNearestEnemyBorder =
      30; // after this distance, we consider the building to be "far away" from the nearest enemy catapult
    static constexpr unsigned MaxDistanceToNearestEnemyCatapult =
      100; // after this distance, we consider the building to be "far away" from the nearest enemy catapult
    static constexpr unsigned MaxDistanceToBorder =
      30; // after this distance, we consider the building to be "far away" from the nearest border
    static constexpr unsigned MaxDistanceToNearestWarehouse =
      100; // after this distance, we consider the building to be "far away" from the nearest warehouse
    static constexpr unsigned MaxDistanceToNearestMilitary =
      10; // after this distance, we consider the building to be "far away" from the nearest military building
    static constexpr unsigned MaxResources =
      100; // after this amount, we consider the resource to be "abundant" in the surrounding area
    static constexpr unsigned MaxTerritoryResourceAmount =
      3000; // after this amount, we consider a raw resource (ore/stone/water/fish) to be "abundant" within the player's
            // whole territory
    static constexpr unsigned MaxTerritoryObjectCount =
      300; // after this count, we consider trees/animals to be "abundant" within the player's whole territory
    static constexpr unsigned MaxBuildLocationCandidates =
      1024; // location cap of the build-location observation (mine types on mountainous maps have ~700 candidates)
    static constexpr unsigned MaxBuildLocationsPerQuality =
      300; // after this count, we consider a building quality to be "abundant" within the player's whole territory

    // Caps of the (heavy-tailed) count features, normalized logarithmically (see normalizeLog). Derived from
    // the AIJH datasets (99th percentiles: goods up to ~5400 (water), jobs up to ~2000 (helpers), buildings
    // per type up to 27, sites per type up to 5, sites in total 21).
    static constexpr unsigned MaxInventoryGoods = 5000;
    static constexpr unsigned MaxInventoryJobs = 2000;
    static constexpr unsigned MaxBuildingsPerType = 30;
    static constexpr unsigned MaxBuildingSitesPerType = 10;
    static constexpr unsigned MaxBuildingSitesTotal = 40;
    static constexpr unsigned MaxSoldiersPerRank = 200;
    static constexpr unsigned MaxMilitaryBuildings = 60;
    static constexpr unsigned MaxEnemyMilitaryNearby = 30;
    static constexpr unsigned MaxUnoccupiedBuildings = 30;
    /// Enemy military buildings within this distance of an own military building/warehouse count as a threat
    static constexpr unsigned EnemyMilitaryNearbyDistance = 20;

public:
    GameObserver(const GameWorld& world, uint8_t playerId, unsigned gf,
                 FeatureVersion featureVersion = FeatureVersion::V5);

    FeatureVersion getFeatureVersion() const { return featureVersion_; }
    /// Land a player can use: a node with at least one walkable terrain around it (not water, lava or
    /// impassable snow). The engine's land statistic (Country) counts every owned node, water included.
    static bool isUsableLand(const GameWorld& world, const MapPoint& pt);
    /// Owned usable land (isUsableLand) of `playerId`.
    static unsigned countUsableLand(const GameWorld& world, unsigned playerId);
    /// Candidate feature military_land_gain counts only usable land (on) or every node (off, default:
    /// what all current models were trained with; on hurt them in the 2026-12-08 benchmark).
    void setUsableLandGain(bool usable) { usableLandGain_ = usable; }
    /// Build history of the observed player (V7 "time since last order"); without one every type counts
    /// as never ordered.
    void setBuildHistory(const BuildHistory* history) { buildHistory_ = history; }
    virtual ~GameObserver() = default;

    // Create an observation we can use to determine the best build location for a given building type.
    // If buildLocationPoints is not null, it will be filled with the points of the candidate locations.
    Observation observeBuildLocations(BuildingType type, std::vector<MapPoint>* buildLocationPoints = nullptr) const;

    // Create an observation we can use to determine which building type to build next (the "build
    // order" decision). Unlike BuildLocations this is a plain global state (no per-candidate data):
    // numCandidates/candidateFeatureDim are left at 0.
    Observation observeBuildOrder() const;

    // Create an observation we can use to determine the best attack location for a given enemy.
    Observation attackLocations(unsigned enemyPlayerId) const;

private:
    void fillGenericGlobalState(Observation& result) const;
    void fillPlayerInventory(Observation& result) const;
    void fillPlayerBuildings(Observation& result) const;
    void fillPlayerMilitary(Observation& result) const;
    void fillPlayerEconomy(Observation& result) const;
    void fillPlayerTerritory(Observation& result) const;
    /// V7: production of the last minutes, land/military trends, time since the last order per type.
    void fillPlayerTrends(Observation& result) const;
    /// V8: free spots for a new military building by size (hut, house, castle): within the search area of
    /// BuildLocations::calculateForPlayer, not next to another own military building, without road check.
    /// On small maps the territory fills up with small military buildings and big ones no longer fit.
    void fillPlayerMilitarySpace(Observation& result) const;

    void fillBuildLocationsCandidateState(Observation& result, const MapPoint& pt, BuildingType type) const;

    void getBuildLocationObservation(Observation& result, BuildingType type, const MapPoint& pt,
                                     unsigned distance_to_hq) const;

    float normalize(unsigned value, unsigned min, unsigned max) const;
    /// log(1 + value) / log(1 + max), clamped to [0, 1]: keeps small counts (0, 1, 2, ...) distinguishable
    /// while still covering heavy-tailed values up to 'max'.
    static float normalizeLog(unsigned value, unsigned max);

    unsigned distanceToNearest(const MapPoint& pt, uint8_t playerId,
                               const std::vector<BuildingType>& buildingTypes) const;
    /// V6: unlike distanceToNearest, also covers warehouses and military buildings.
    unsigned distanceToNearestOf(const MapPoint& pt, const std::vector<MapPoint>& positions) const;
    /// V6 candidate features (appended after the V5 ones).
    void fillBuildLocationsCandidateStateV6(Observation& result, const MapPoint& pt, BuildingType type) const;
    /// Positions collected once per observer (V6): own warehouses and military buildings, visible enemy
    /// military buildings and catapults.
    struct Positions
    {
        std::vector<MapPoint> ownWarehouses, ownMilitary, enemyMilitary, enemyCatapults;
    };
    const Positions& getPositions() const;

    unsigned availableResources(const MapPoint& pt, BuildingType type) const;
    unsigned availableResources(const MapPoint& pt, ResourceType type, unsigned radius) const;
    unsigned availableWalkableResources(const MapPoint& pt, ResourceType type, unsigned radius) const;
    /// Sum of the sizes of the surface stone piles (quarries) reachable on foot within radius.
    unsigned availableStones(const MapPoint& pt, unsigned radius) const;
    /// Points within radius without a nodal object (space for a forester to plant).
    unsigned freeSpace(const MapPoint& pt, unsigned radius) const;
    /// Share of the points within a military building's radius around pt not owned by us yet, i.e.
    /// the land it would conquer (0 for non-military types).
    float militaryLandGain(const MapPoint& pt, BuildingType type) const;
    bool usableLandGain_ = false;

    /// Per-node facts used by the candidate features, computed on first use. Candidates lie close to
    /// each other, so their surroundings overlap a lot; this observer only lives for one observation.
    enum NodeInfoBits : uint8_t
    {
        NodeInfoKnown = 1 << 0,
        NodeFogged = 1 << 1,
        NodeMilitaryBuilding = 1 << 2,
        NodeEnemyMilitaryBuilding = 1 << 3,
        NodeEnemyCatapult = 1 << 4,
        NodeOwnFlag = 1 << 5,
    };
    uint8_t getNodeInfo(const MapPoint& pt) const;
    /// PathConditionHuman: can a person walk from pt in dir (cached per observation, see nodeInfo_).
    bool isWalkableEdge(const MapPoint& pt, Direction dir) const;

    const GameWorld& world_;
    uint8_t playerId_;
    unsigned gf_;
    FeatureVersion featureVersion_;
    const BuildHistory* buildHistory_ = nullptr;
    mutable std::unique_ptr<Positions> positions_;
    mutable std::vector<uint8_t> nodeInfo_;
    mutable std::vector<uint8_t> walkableEdges_; // 0 = unknown, 1 = no, 2 = yes
    mutable std::vector<unsigned> stoneSeen_;    // availableStones: point already counted in this call
    mutable unsigned stoneSeenStamp_ = 0;
};

} // namespace beowulf
