// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/BuildLocations.h"
#include "ai/beowulf/Helper.h"
#include "ai/beowulf/RoadBuilder.h"
#include "pathfinding/PathConditionRoad.h"
#include "world/GameWorldBase.h"

namespace beowulf {

BuildLocations::BuildLocations(
    const GameWorldBase& gwb,
    unsigned char playerId,
    bool confirm,
    unsigned maxLocations)
: gwb_(gwb)
, playerId_(playerId)
, confirm_(confirm)
, maxLocations_(maxLocations)
{
    map_.Resize(gwb_.GetSize());
}

BuildLocations::~BuildLocations()
{

}

void BuildLocations::Calculate(const MapPoint& start, BuildingQuality minBq, unsigned maxDistance)
{
    RTTR_Assert(start.isValid());

    if (map_[start].visited)
        return;

    RoadBuilder roads(gwb_);

    BreadthFirstSearch(map_, start,
    // condition
    [&](const MapPoint& pt, Direction dir)
    {
        if (locations_.size() >= maxLocations_)
            return false;

        if (gwb_.CalcDistance(start, pt) > maxDistance)
            return false;

        // Check if there is a road already OR we could build one.
        return roads.HasRoad(pt, dir) || roads.IsRoadPossible(pt, dir);
    },
    // action
    [&](const MapPoint& pt)
    {
        RTTR_Assert(pt.isValid());
        RTTR_Assert(!map_[pt].visited);
        if (locations_.size() >= maxLocations_)
            return;
        if (gwb_.IsInsideComputerBarrier(pt))
            return;

        map_[pt].visited = true;
        BuildingQuality bq = gwb_.GetBQ(pt, playerId_);

        // If the building quality is not sufficient, skip this point
        if (bq == BuildingQuality::Mine && minBq != BuildingQuality::Mine)
            return;
        else if (bq < minBq)
            return;
        
        // If we don't need to confirm, just add the location
        if (!confirm_) {
            locations_.push_back({ pt, BuildingQuality::House });
            return;
        }

        RoadBuilder roadsPreview(gwb_, pt, bq);
        // Check if we can still connect that connection if we place a building.
        MapPoint flag = gwb_.GetNeighbour(pt, Direction::SouthEast);
        if (roadsPreview.CanConnect(flag, start)) {
            locations_.push_back({ pt, bq });
        } else if (bq == BuildingQuality::Castle) {
            RoadBuilder roadsPreview2(gwb_, pt, BuildingQuality::House);
            // maybe we could connect a smaller building
            if (roadsPreview2.CanConnect(flag, start))
                locations_.push_back({ pt, BuildingQuality::House });
        }
    });
}

std::vector<MapPoint> BuildLocations::Get(BuildingQuality minBq) const
{
    std::vector<MapPoint> ret;

    for (auto const& [pt, bq] : locations_)
        if (bq >= minBq)
            ret.push_back(pt);

    return ret;
}

unsigned BuildLocations::GetSum() const
{
    // @todo: precompute this value in Calculate() and store it in a member variable to avoid recalculating it every time
    unsigned sum = 0u;

    for (auto const& [pt, bq] : locations_)
    {
        switch (bq) {
        case BuildingQuality::Hut:
        case BuildingQuality::Mine:
            sum += 1;
            break;
        case BuildingQuality::House:
            sum += 2;
            break;
        case BuildingQuality::Castle:
            sum += 3;
            break;
        case BuildingQuality::Harbor:
            sum += 4;
            break;
        default:
            break;
        }
    }

    return sum;
}

unsigned BuildLocations::GetSize() const
{
    return locations_.size();
}

} // namespace beowulf