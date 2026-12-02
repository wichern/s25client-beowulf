// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/BuildLocations.h"
#include "GamePlayer.h"
#include "ai/beowulf/Helper.h"
#include "ai/beowulf/RoadBuilder.h"
#include "buildings/nobBaseWarehouse.h"
#include "buildings/nobMilitary.h"
#include "helpers/MaxEnumValue.h"
#include "pathfinding/PathConditionRoad.h"
#include "world/GameWorldBase.h"
#include <algorithm>

namespace beowulf {

BuildLocations::BuildLocations(const GameWorldBase& gwb, unsigned char playerId, bool confirm, unsigned maxLocations)
    : gwb_(gwb), playerId_(playerId), confirm_(confirm), maxLocations_(maxLocations)
{
    map_.resize(gwb_.getSize());
}

BuildLocations::~BuildLocations() {}

namespace {
    /// True if the territory of the military building reaches the border, i.e. there is a node not owned by
    /// the player right outside of its military radius.
    bool isAtTerritoryBorder(const GameWorldBase& gwb, const nobMilitary& bld, unsigned char playerId)
    {
        const auto owner = static_cast<uint8_t>(playerId + 1);
        for(const MapPoint& pt : gwb.getPointsInRadius(bld.getPos(), bld.getMilitaryRadius() + 1))
        {
            if(gwb.getNode(pt).owner != owner)
                return true;
        }
        return false;
    }
} // namespace

std::vector<std::pair<MapPoint, unsigned>> BuildLocations::getSearchCenters(const GameWorldBase& gwb,
                                                                            unsigned char playerId)
{
    std::vector<std::pair<MapPoint, unsigned>> centers;
    const auto& buildings = gwb.getPlayer(playerId).getBuildingRegister();
    for(const nobBaseWarehouse* wh : buildings.getStorehouses())
        centers.emplace_back(wh->getFlagPos(), WarehouseSearchRadius);
    for(const nobMilitary* bld : buildings.getMilitaryBuildings())
    {
        if(isAtTerritoryBorder(gwb, *bld, playerId))
            centers.emplace_back(bld->getFlagPos(), BorderMilitarySearchRadius);
    }
    return centers;
}

void BuildLocations::calculateForPlayer(BuildingQuality minBq, bool forMilitary)
{
    const auto centers = getSearchCenters(gwb_, playerId_);

    // 1. Per center: all points of sufficient BQ within its radius, in BFS order (cheap, no road check).
    // The search areas of the centers overlap a lot (neighbouring border military buildings), so whether
    // a road segment is possible and whether a point is usable are evaluated once per call and cached;
    // both don't depend on the center.
    RoadBuilder roads(gwb_);
    enum : uint8_t
    {
        Unknown = 0,
        No,
        Yes
    };
    std::vector<uint8_t> edgeCache(
      static_cast<size_t>(gwb_.getSize().x) * gwb_.getSize().y * helpers::NumEnumValues_v<Direction>, Unknown);
    std::vector<uint8_t> pointCache(static_cast<size_t>(gwb_.getSize().x) * gwb_.getSize().y, Unknown);
    const auto roadPossible = [&](const MapPoint& pt, Direction dir) {
        uint8_t& cached = edgeCache[gwb_.getIdx(pt) * helpers::NumEnumValues_v<Direction> + static_cast<unsigned>(dir)];
        if(cached == Unknown)
            cached = (roads.hasRoad(pt, dir) || roads.isRoadPossible(pt, dir)) ? Yes : No;
        return cached == Yes;
    };
    const auto usable = [&](const MapPoint& pt) {
        uint8_t& cached = pointCache[gwb_.getIdx(pt)];
        if(cached == Unknown)
            cached = (!gwb_.isInsideComputerBarrier(pt) && canUseBq(gwb_.getBQ(pt, playerId_), minBq)
                      && !(forMilitary && gwb_.isMilitaryBuildingNearNode(pt, playerId_))) ?
                       Yes :
                       No;
        return cached == Yes;
    };
    std::vector<std::vector<MapPoint>> pointsPerCenter;
    pointsPerCenter.reserve(centers.size());
    for(const auto& [center, radius] : centers)
    {
        std::vector<MapPoint>& points = pointsPerCenter.emplace_back();
        breadthFirstSearch(
          map_, center,
          [&, center = center, radius = radius](const MapPoint& pt, Direction dir) {
              return gwb_.calcDistance(center, pt) <= radius && roadPossible(pt, dir);
          },
          [&](const MapPoint& pt) {
              if(usable(pt))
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
            tryAdd(pt, gwb_.getBQ(pt, playerId_), centers[i].first);
        }
        if(!anyLeft)
            break;
    }
}

void BuildLocations::tryAdd(const MapPoint& pt, BuildingQuality bq, const MapPoint& start)
{
    // If we don't need to confirm, just add the location
    if(!confirm_)
    {
        locations_.push_back({pt, bq});
        return;
    }

    RoadBuilder roadsPreview(gwb_, pt, bq);
    // Check if we can still connect that connection if we place a building.
    MapPoint flag = gwb_.getNeighbour(pt, Direction::SouthEast);
    if(roadsPreview.canConnect(flag, start))
    {
        locations_.push_back({pt, bq});
    } else if(bq == BuildingQuality::Castle)
    {
        RoadBuilder roadsPreview2(gwb_, pt, BuildingQuality::House);
        // maybe we could connect a smaller building
        if(roadsPreview2.canConnect(flag, start))
            locations_.push_back({pt, BuildingQuality::House});
    }
}

void BuildLocations::calculate(const MapPoint& start, BuildingQuality minBq, unsigned maxDistance)
{
    RTTR_Assert(start.isValid());

    RoadBuilder roads(gwb_);

    breadthFirstSearch(
      map_, start,
      // condition
      [&](const MapPoint& pt, Direction dir) {
          if(locations_.size() >= maxLocations_)
              return false;

          if(gwb_.calcDistance(start, pt) > maxDistance)
              return false;

          // Check if there is a road already OR we could build one.
          return roads.hasRoad(pt, dir) || roads.isRoadPossible(pt, dir);
      },
      // action
      [&](const MapPoint& pt) {
          RTTR_Assert(pt.isValid());
          // Already handled by a search from another start
          if(map_[pt].visited)
              return;
          if(locations_.size() >= maxLocations_)
              return;
          if(gwb_.isInsideComputerBarrier(pt))
              return;

          map_[pt].visited = true;
          const BuildingQuality bq = gwb_.getBQ(pt, playerId_);

          // If the building quality is not sufficient, skip this point (mines only fit on mine spots, and
          // Mine < Hut in the enum, so a plain comparison would accept every hut spot for a mine)
          if(!canUseBq(bq, minBq))
              return;

          tryAdd(pt, bq, start);
      });
}

std::vector<MapPoint> BuildLocations::get(BuildingQuality minBq) const
{
    std::vector<MapPoint> ret;

    for(auto const& [pt, bq] : locations_)
        if(canUseBq(bq, minBq))
            ret.push_back(pt);

    return ret;
}

unsigned BuildLocations::getSum() const
{
    // @todo: precompute this value in calculate() and store it in a member variable to avoid recalculating it every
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

unsigned BuildLocations::getSize() const
{
    return locations_.size();
}

} // namespace beowulf