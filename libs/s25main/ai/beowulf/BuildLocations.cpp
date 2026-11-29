// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/BuildLocations.h"
#include "GamePlayer.h"
#include "ai/beowulf/Helper.h"
#include "ai/beowulf/RoadBuilder.h"
#include "buildings/nobBaseWarehouse.h"
#include "buildings/nobMilitary.h"
#include "pathfinding/PathConditionRoad.h"
#include "world/GameWorldBase.h"
#include <algorithm>

namespace beowulf {

BuildLocations::BuildLocations(const GameWorldBase& gwb, unsigned char playerId, bool confirm, unsigned maxLocations)
    : gwb_(gwb), playerId_(playerId), confirm_(confirm), maxLocations_(maxLocations)
{
    map_.Resize(gwb_.GetSize());
}

BuildLocations::~BuildLocations() {}

namespace {
    /// True if the territory of the military building reaches the border, i.e. there is a node not owned by
    /// the player right outside of its military radius.
    bool IsAtTerritoryBorder(const GameWorldBase& gwb, const nobMilitary& bld, unsigned char playerId)
    {
        const auto owner = static_cast<uint8_t>(playerId + 1);
        for(const MapPoint& pt : gwb.GetPointsInRadius(bld.GetPos(), bld.GetMilitaryRadius() + 1))
        {
            if(gwb.GetNode(pt).owner != owner)
                return true;
        }
        return false;
    }
} // namespace

std::vector<std::pair<MapPoint, unsigned>> BuildLocations::GetSearchCenters(const GameWorldBase& gwb,
                                                                            unsigned char playerId)
{
    std::vector<std::pair<MapPoint, unsigned>> centers;
    const auto& buildings = gwb.GetPlayer(playerId).GetBuildingRegister();
    for(const nobBaseWarehouse* wh : buildings.GetStorehouses())
        centers.emplace_back(wh->GetFlagPos(), WarehouseSearchRadius);
    for(const nobMilitary* bld : buildings.GetMilitaryBuildings())
    {
        if(IsAtTerritoryBorder(gwb, *bld, playerId))
            centers.emplace_back(bld->GetFlagPos(), BorderMilitarySearchRadius);
    }
    return centers;
}

void BuildLocations::CalculateForPlayer(BuildingQuality minBq, bool forMilitary)
{
    const auto centers = GetSearchCenters(gwb_, playerId_);

    // 1. Per center: all points of sufficient BQ within its radius, in BFS order (cheap, no road check).
    RoadBuilder roads(gwb_);
    std::vector<std::vector<MapPoint>> pointsPerCenter;
    pointsPerCenter.reserve(centers.size());
    for(const auto& [center, radius] : centers)
    {
        std::vector<MapPoint>& points = pointsPerCenter.emplace_back();
        BreadthFirstSearch(
          map_, center,
          [&, center = center, radius = radius](const MapPoint& pt, Direction dir) {
              return gwb_.CalcDistance(center, pt) <= radius
                     && (roads.HasRoad(pt, dir) || roads.IsRoadPossible(pt, dir));
          },
          [&](const MapPoint& pt) {
              if(!gwb_.IsInsideComputerBarrier(pt) && canUseBq(gwb_.GetBQ(pt, playerId_), minBq)
                 && !(forMilitary && gwb_.IsMilitaryBuildingNearNode(pt, playerId_)))
                  points.push_back(pt);
          });
    }

    // 2. Round robin over the centers (k-th nearest point of every center before any (k+1)-th), so every
    // center gets an equal share of the location cap. Only these points get the (expensive) road check.
    for(size_t k = 0; locations_.size() < maxLocations_; ++k)
    {
        bool anyLeft = false;
        for(size_t i = 0; i < centers.size() && locations_.size() < maxLocations_; ++i)
        {
            if(k >= pointsPerCenter[i].size())
                continue;
            anyLeft = true;
            const MapPoint pt = pointsPerCenter[i][k];
            if(map_[pt].visited)
                continue;
            map_[pt].visited = true;
            TryAdd(pt, gwb_.GetBQ(pt, playerId_), centers[i].first);
        }
        if(!anyLeft)
            break;
    }
}

void BuildLocations::TryAdd(const MapPoint& pt, BuildingQuality bq, const MapPoint& start)
{
    // If we don't need to confirm, just add the location
    if(!confirm_)
    {
        locations_.push_back({pt, bq});
        return;
    }

    RoadBuilder roadsPreview(gwb_, pt, bq);
    // Check if we can still connect that connection if we place a building.
    MapPoint flag = gwb_.GetNeighbour(pt, Direction::SouthEast);
    if(roadsPreview.CanConnect(flag, start))
    {
        locations_.push_back({pt, bq});
    } else if(bq == BuildingQuality::Castle)
    {
        RoadBuilder roadsPreview2(gwb_, pt, BuildingQuality::House);
        // maybe we could connect a smaller building
        if(roadsPreview2.CanConnect(flag, start))
            locations_.push_back({pt, BuildingQuality::House});
    }
}

void BuildLocations::Calculate(const MapPoint& start, BuildingQuality minBq, unsigned maxDistance)
{
    RTTR_Assert(start.isValid());

    RoadBuilder roads(gwb_);

    BreadthFirstSearch(
      map_, start,
      // condition
      [&](const MapPoint& pt, Direction dir) {
          if(locations_.size() >= maxLocations_)
              return false;

          if(gwb_.CalcDistance(start, pt) > maxDistance)
              return false;

          // Check if there is a road already OR we could build one.
          return roads.HasRoad(pt, dir) || roads.IsRoadPossible(pt, dir);
      },
      // action
      [&](const MapPoint& pt) {
          RTTR_Assert(pt.isValid());
          // Already handled by a search from another start
          if(map_[pt].visited)
              return;
          if(locations_.size() >= maxLocations_)
              return;
          if(gwb_.IsInsideComputerBarrier(pt))
              return;

          map_[pt].visited = true;
          const BuildingQuality bq = gwb_.GetBQ(pt, playerId_);

          // If the building quality is not sufficient, skip this point (mines only fit on mine spots, and
          // Mine < Hut in the enum, so a plain comparison would accept every hut spot for a mine)
          if(!canUseBq(bq, minBq))
              return;

          TryAdd(pt, bq, start);
      });
}

std::vector<MapPoint> BuildLocations::Get(BuildingQuality minBq) const
{
    std::vector<MapPoint> ret;

    for(auto const& [pt, bq] : locations_)
        if(canUseBq(bq, minBq))
            ret.push_back(pt);

    return ret;
}

unsigned BuildLocations::GetSum() const
{
    // @todo: precompute this value in Calculate() and store it in a member variable to avoid recalculating it every
    // time
    unsigned sum = 0u;

    for(auto const& [pt, bq] : locations_)
    {
        switch(bq)
        {
            case BuildingQuality::Hut:
            case BuildingQuality::Mine: sum += 1; break;
            case BuildingQuality::House: sum += 2; break;
            case BuildingQuality::Castle: sum += 3; break;
            case BuildingQuality::Harbor: sum += 4; break;
            default: break;
        }
    }

    return sum;
}

unsigned BuildLocations::GetSize() const
{
    return locations_.size();
}

} // namespace beowulf