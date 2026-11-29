// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

/*
 * Returning all possible build locations can be too much in late game and open worlds.
 * Question: Which build locations are important?
 *
 * Solution #1
 * - Return the N highest rated build locations for each of the optimization parameters:
 *      BuildingQuality, available Resources, distance to warehouse, distance to enemy
 */

#include "world/NodeMapBase.h"
#include "gameTypes/BuildingQuality.h"

#include <array>
#include <vector>

class GameWorldBase;

namespace beowulf {

class World;

class BuildLocations
{
public:
    BuildLocations(const GameWorldBase& gwb, unsigned char playerId,
                   bool confirm = true, // if true, we will check if the road network can still be connected if we build
                                        // a building at that location
                   unsigned maxLocations = 256);
    ~BuildLocations();

    /// Search radius around warehouses (HQ, storehouses, harbors) in calculateForPlayer.
    static constexpr unsigned WarehouseSearchRadius = 40;
    /// Search radius around military buildings at the territory border in calculateForPlayer.
    static constexpr unsigned BorderMilitarySearchRadius = 20;
    /// Calculate all possible build locations starting from a flag of the road network we want to build for.
    /// Can be called several times with different starts: locations found before are not added again.
    void Calculate(const MapPoint& start, BuildingQuality minBq, unsigned maxDistance = 30);
    /// Calculate the build locations of the whole player: around the flags of all warehouses and of all
    /// military buildings at the territory border (see getSearchCenters). The centers contribute
    /// their nearest locations in turns (round robin), so each gets an equal share of the location cap. Used by
    /// Beowulf and by replay-data-extraction's dataset generation alike, so the chosen location never influences
    /// the candidate set.
    /// forMilitary: skip points where no military building may be placed (another military building nearby,
    /// see GameWorldBase::isMilitaryBuildingNearNode) *before* the location cap. Filtering only afterwards
    /// left no candidate at all for barracks/guardhouses whenever the cap was filled with the points nearest
    /// to the centers -- which are the border military buildings themselves.
    void calculateForPlayer(BuildingQuality minBq, bool forMilitary = false);
    /// Search centers of calculateForPlayer: flag positions and search radius, in a deterministic order
    /// (warehouses first, then military buildings, each in building register order).
    static std::vector<std::pair<MapPoint, unsigned>> getSearchCenters(const GameWorldBase& gwb,
                                                                       unsigned char playerId);

    std::vector<MapPoint> Get(BuildingQuality minBq = BuildingQuality::Hut) const;
    const std::vector<std::pair<MapPoint, BuildingQuality>>& getAll() const { return locations_; }

    /// Get total amount of building quality available.
    unsigned getSum() const;
    unsigned getSize() const;

private:
    /// Add 'pt' if a building of quality 'bq' there can still be connected to 'start' (if confirm_).
    void tryAdd(const MapPoint& pt, BuildingQuality bq, const MapPoint& start);

    const GameWorldBase& gwb_;
    const unsigned char playerId_;
    const bool confirm_;
    const unsigned maxLocations_;

    struct Node
    {
        bool visited = false;
    };

    NodeMapBase<Node> map_;
    std::vector<std::pair<MapPoint, BuildingQuality>> locations_;
};

} // namespace beowulf