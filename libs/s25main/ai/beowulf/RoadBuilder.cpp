// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/RoadBuilder.h"
#include "ai/beowulf/Helper.h"
#include "ai/beowulf/BQCalculatorPreview.h"
#include "ai/beowulf/RoadBuilder.h"
#include "world/GameWorldBase.h"
#include "nodeObjs/noFlag.h"
#include "pathfinding/PathConditionRoad.h"

namespace beowulf {

RoadBuilder::RoadBuilder(
    const GameWorldBase& gwb,
    const MapPoint& anticipatedPt,
    BuildingQuality anticipatedBq)
: gwb_(gwb)
, anticipatedPt_(anticipatedPt)
, anticipatedBq_(anticipatedBq)
{
}

RoadBuilder::~RoadBuilder()
{

}

bool RoadBuilder::CanConnect(
    const MapPoint& start,
    const MapPoint& dest) const
{
    if (start == dest)
        return true;

    return beowulf::FindPath(start, gwb_, nullptr,
    // Condition
    [&](const MapPoint& pt, Direction dir, unsigned /*len*/)
    {
        return HasRoad(pt, dir) || IsRoadPossible(pt, dir);
    },
    // End
    [&](const MapPoint& pt)
    {
        // The search can end if we found a way to any flag of the destination
        // road network.
        return pt == dest;
    },
    // Heuristic
    [&](const MapPoint& pt)
    {
        return gwb_.CalcDistance(pt, dest);
    },
    // Cost
    [&](const MapPoint& /*pt*/, Direction /*dir*/)
    {
        return 1;
    });
}

bool RoadBuilder::CanConnectToAFlag(const MapPoint& start) const
{
    return beowulf::FindPath(start, gwb_, nullptr,
    // Condition
    [&](const MapPoint& pt, Direction dir, unsigned /*len*/)
    {
        return IsRoadPossible(pt, dir);
    },
    // End
    [&](const MapPoint& pt)
    {
        auto* no = gwb_.GetNO(pt);
        return no && no->GetType() == NodalObjectType::Flag;
    },
    // Heuristic
    [&](const MapPoint& pt)
    {
        return gwb_.CalcDistance(pt, start);
    },
    // Cost
    [&](const MapPoint& /*pt*/, Direction /*dir*/)
    {
        return 1;
    });
}

bool RoadBuilder::IsRoadPossible(
    const MapPoint& pt,
    Direction dir) const
{
    MapPoint dest = gwb_.GetNeighbour(pt, dir);

    // If 'pt' already has more than one road and we can't place a flag then a road is impossible.
    if (!HasFlag(pt)) {
        for (const auto d : helpers::EnumRange<Direction>{}) {
            if (HasRoad(pt, d)) {
                if (GetBQ(pt) < BuildingQuality::Flag)
                    return false;
                break;
            }
        }
    }

    if (HasFlag(dest)) {
        // Do we need to place a flag at pt?
        unsigned roads = 0;
        for (const auto d : helpers::EnumRange<Direction>{}) {
            if (HasRoad(pt, d))
                roads++;
        }
        if (roads >= 2)
            return false;

        return true;
    }

    // If dest already has roads, we need to check whether we can place a flag
    // and not need to place a flag from where we come.
    for (const auto d : helpers::EnumRange<Direction>{}) {
        if (HasRoad(dest, d)) {
            // Can we place a flag at dest?
            if (GetBQ(dest) < BuildingQuality::Flag)
                return false;

            // Do we need to place a flag at pt?
            unsigned roads = 0;
            for (const auto d2 : helpers::EnumRange<Direction>{}) {
                if (HasRoad(pt, d2))
                    roads++;
            }
            if (roads >= 2)
                return false;

            return true;
        }
    }

    if (GetBM(dest) != BlockingManner::None)
        return false;

    if (!gwb_.IsPlayerTerritory(dest))
        return false;

    return gwb_.IsRoadAvailable(false, dest);
}


bool RoadBuilder::HasFlag(const MapPoint& pt) const
{
    return gwb_.GetSpecObj<noFlag>(pt) != nullptr;
}

bool RoadBuilder::HasRoad(const MapPoint& pt, Direction dir) const
{
    PointRoad road = gwb_.GetPointRoad(pt, dir);
    return road == PointRoad::Normal || road == PointRoad::Donkey;
}

BuildingQuality RoadBuilder::GetBQ(const MapPoint& pt) const
{
    BQCalculatorPreview bqc(gwb_, anticipatedPt_, anticipatedBq_);
    return bqc(pt, [&](const MapPoint& pos) { return gwb_.IsOnRoad(pos); });
}

BlockingManner RoadBuilder::GetBM(const MapPoint& pt) const
{
    if (pt == anticipatedPt_)
        return BlockingManner::Building;
    
    // Check for castle extensions
    if (anticipatedBq_ == BuildingQuality::Castle)
        for (auto dir = Direction::East; dir > Direction::NorthEast; dir = dir + 1)
            if (gwb_.GetNeighbour(pt, dir) == anticipatedPt_)
                return BlockingManner::Single;

    return gwb_.GetNO(pt)->GetBM();
}

bool RoadBuilder::FindConnectionToNearestFlag(
    const MapPoint& flagPos,
    std::vector<Direction>* route,
    Strategy strategy,
    std::vector<MapPoint>* flags)
{
    RTTR_Assert(flagPos.isValid());

    bool ret = beowulf::FindPath(flagPos, gwb_, route,
    // Condition
    [&](const MapPoint& pt, Direction dir, unsigned len)
    {
        switch (strategy)
        {
        case ShortestTwoSegmentFlags:
        {
            if (!IsRoadPossible(pt, dir))
                return false;

            // every second element shall get a flag
            if (len % 2u == 0u)
                return GetBQ(pt) != BuildingQuality::Nothing;

            return true;
        } break;
        default:
        {
            return IsRoadPossible(pt, dir);
        } break;
        }
    },
    // End
    [&](const MapPoint& pt)
    {
        // The search can end if we found a way to any flag of the destination
        // road network.
        auto* no = gwb_.GetNO(pt);
        if (no && no->GetType() == NodalObjectType::Flag)
            return true;  // has flag
        
        // is on road and we can build a flag?
        return IsConnected(pt) && GetBQ(pt) == BuildingQuality::Flag;
    },
    // Heuristic
    [&](const MapPoint& pt)
    {
        return gwb_.CalcDistance(pt, flagPos);
    },
    // Cost
    [&](const MapPoint& /*pt*/, Direction /*dir*/)
    {
        return 1;
    });

    // place flags along route
    if (ret && route && flags) {
        switch (strategy)
        {
        case ShortestTwoSegmentFlags:
        {
            MapPoint pt = flagPos;
            for (unsigned i = 0u; i < route->size(); ++i) {
                if (i != 0u && i % 2u == 0u)
                    flags->push_back(pt);
                pt = gwb_.GetNeighbour(pt, (*route)[i]);
            }
        } break;
        
        case ShortestAsManyFlagsAsPossible:
        {
            MapPoint pt = flagPos;
            for (unsigned i = 0u; i < route->size(); ++i) {
                if (GetBQ(pt) != BuildingQuality::Nothing)
                    flags->push_back(pt);
                pt = gwb_.GetNeighbour(pt, (*route)[i]);
            }
        } break;
        case ShortestNoFlags:
        default:
            break;
        }
    }

    return ret;
}

bool RoadBuilder::IsConnected(const MapPoint& pt, bool buildingFlag) const
{
    for (const auto dir : helpers::enumRange<Direction>())
        if ((!buildingFlag || dir != Direction::NorthWest) && HasRoad(pt, dir))
            return true;
    return false;
}

} // namespace beowulf
