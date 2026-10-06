// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "world/MapBase.h"
#include "nodeObjs/noBase.h"
#include "gameTypes/BuildingQuality.h"
#include "gameTypes/Direction.h"

#include <functional>
#include <vector>

class AIInterface;
class GameWorldBase;

namespace beowulf {

class RoadBuilder
{
public:
    RoadBuilder(const GameWorldBase& gwb, const MapPoint& anticipatedPt = MapPoint(),
                BuildingQuality anticipatedBq = BuildingQuality::Nothing);
    ~RoadBuilder();

    // Check if two points could be connected with roads when 'anticipatedPt' would have a building of size
    // 'anticipatedBq'. Does not check whether start or dest are flags or could have flags.
    bool CanConnect(const MapPoint& start, const MapPoint& dest) const;
    bool CanConnectToAFlag(const MapPoint& start) const;

    /// Check if we can build a segment from 'pt' in 'dir'. Assumes that we can start at 'pt'.
    bool IsRoadPossible(const MapPoint& pt, Direction dir) const;

    bool HasFlag(const MapPoint& pt) const;
    bool HasRoad(const MapPoint& pt, Direction dir) const;

    bool IsConnected(const MapPoint& pt, bool buildingFlag = false) const;
    // bool IsConnectedTo(const MapPoint& start, const MapPoint& dest) const;

    enum Strategy
    {
        ShortestNoFlags = 0,
        ShortestTwoSegmentFlags,
        ShortestAsManyFlagsAsPossible
    };

    /// 'isBlocked' additionally excludes points from the route, e.g. because they are already used
    /// by a road queued (but not yet executed/visible in gwb_) for another building placed earlier
    /// in the same decision interval.
    bool FindConnectionToNearestFlag(const MapPoint& flag, std::vector<Direction>* route,
                                     Strategy strategy = ShortestNoFlags, std::vector<MapPoint>* flags = nullptr,
                                     const std::function<bool(const MapPoint&)>& isBlocked = {});

    /// Repair the road network of the player controlled by 'aii' (commands are only queued):
    /// 1. Remove dead-end flags (no building, at most one road) together with their road,
    ///    recursively along the road (circles are kept).
    /// 2. Connect buildings and building sites that are not connected to a warehouse to the network.
    /// 3. Demolish building sites that can't be connected (finished buildings are kept).
    /// Flags for which 'isPending' returns true are skipped, e.g. because a command for them is
    /// already queued but not yet executed. 'onCommandQueued' is called with the flag of every
    /// command queued here.
    void FixRoadNetwork(AIInterface& aii, const std::function<bool(const MapPoint&)>& isPending = {},
                        const std::function<void(const MapPoint&)>& onCommandQueued = {});

private:
    const GameWorldBase& gwb_;
    const MapPoint anticipatedPt_;
    BuildingQuality anticipatedBq_;

    BuildingQuality GetBQ(const MapPoint& pt) const;
    BlockingManner GetBM(const MapPoint& pt) const;
};

} // namespace beowulf