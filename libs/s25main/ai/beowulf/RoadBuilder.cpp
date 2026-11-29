// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/RoadBuilder.h"
#include "RoadSegment.h"
#include "RttrForeachPt.h"
#include "ai/AIInterface.h"
#include "ai/beowulf/BQCalculatorPreview.h"
#include "ai/beowulf/Helper.h"
#include "buildings/nobBaseWarehouse.h"
#include "pathfinding/PathConditionRoad.h"
#include "world/GameWorldBase.h"
#include "nodeObjs/noFlag.h"

namespace beowulf {

RoadBuilder::RoadBuilder(const GameWorldBase& gwb, const MapPoint& anticipatedPt, BuildingQuality anticipatedBq)
    : gwb_(gwb), anticipatedPt_(anticipatedPt), anticipatedBq_(anticipatedBq)
{}

RoadBuilder::~RoadBuilder() {}

bool RoadBuilder::canConnect(const MapPoint& start, const MapPoint& dest) const
{
    if(start == dest)
        return true;

    return beowulf::findPath(
      start, gwb_, nullptr,
      // Condition
      [&](const MapPoint& pt, Direction dir, unsigned /*len*/) { return hasRoad(pt, dir) || isRoadPossible(pt, dir); },
      // End
      [&](const MapPoint& pt) {
          // The search can end if we found a way to any flag of the destination
          // road network.
          return pt == dest;
      },
      // Heuristic
      [&](const MapPoint& pt) { return gwb_.calcDistance(pt, dest); },
      // Cost
      [&](const MapPoint& /*pt*/, Direction /*dir*/) { return 1; });
}

bool RoadBuilder::canConnectToAFlag(const MapPoint& start) const
{
    bool ret = false;
    breadthFirstSearch(
      gwb_, start,
      // Condition
      [&](const MapPoint& pt, Direction dir) { return isRoadPossible(pt, dir); },
      // End
      [&](const MapPoint& pt) {
          auto* no = gwb_.getNO(pt);
          ret = no && no->getType() == NodalObjectType::Flag;
          return ret;
      });
    return ret;
}

bool RoadBuilder::isRoadPossible(const MapPoint& pt, Direction dir) const
{
    MapPoint dest = gwb_.getNeighbour(pt, dir);

    // If 'pt' already has more than one road and we can't place a flag then a road is impossible.
    if(!hasFlag(pt))
    {
        for(const auto d : helpers::EnumRange<Direction>{})
        {
            if(hasRoad(pt, d))
            {
                if(getBQ(pt) < BuildingQuality::Flag)
                    return false;
                break;
            }
        }
    }

    if(hasFlag(dest))
    {
        // Do we need to place a flag at pt?
        unsigned roads = 0;
        for(const auto d : helpers::EnumRange<Direction>{})
        {
            if(hasRoad(pt, d))
                roads++;
        }
        if(roads >= 2)
            return false;

        return true;
    }

    // If dest already has roads, we need to check whether we can place a flag
    // and not need to place a flag from where we come.
    for(const auto d : helpers::EnumRange<Direction>{})
    {
        if(hasRoad(dest, d))
        {
            // Can we place a flag at dest?
            if(getBQ(dest) < BuildingQuality::Flag)
                return false;

            // Do we need to place a flag at pt?
            unsigned roads = 0;
            for(const auto d2 : helpers::EnumRange<Direction>{})
            {
                if(hasRoad(pt, d2))
                    roads++;
            }
            if(roads >= 2)
                return false;

            return true;
        }
    }

    if(getBM(dest) != BlockingManner::None)
        return false;

    if(!gwb_.isPlayerTerritory(dest))
        return false;

    return gwb_.isRoadAvailable(false, dest);
}

bool RoadBuilder::hasFlag(const MapPoint& pt) const
{
    return gwb_.getSpecObj<noFlag>(pt) != nullptr;
}

bool RoadBuilder::hasRoad(const MapPoint& pt, Direction dir) const
{
    PointRoad road = gwb_.getPointRoad(pt, dir);
    return road == PointRoad::Normal || road == PointRoad::Donkey;
}

BuildingQuality RoadBuilder::getBQ(const MapPoint& pt) const
{
    BQCalculatorPreview bqc(gwb_, anticipatedPt_, anticipatedBq_);
    return bqc(pt, [&](const MapPoint& pos) { return gwb_.isOnRoad(pos); });
}

BlockingManner RoadBuilder::getBM(const MapPoint& pt) const
{
    if(pt == anticipatedPt_)
        return BlockingManner::Building;

    // Check for castle extensions
    if(anticipatedBq_ == BuildingQuality::Castle)
        for(auto dir = Direction::East; dir > Direction::NorthEast; dir = dir + 1)
            if(gwb_.getNeighbour(pt, dir) == anticipatedPt_)
                return BlockingManner::Single;

    return gwb_.getNO(pt)->getBM();
}

bool RoadBuilder::findConnectionToNearestFlag(const MapPoint& flagPos, std::vector<Direction>* route, Strategy strategy,
                                              std::vector<MapPoint>* flags,
                                              const std::function<bool(const MapPoint&)>& isBlocked)
{
    RTTR_Assert(flagPos.isValid());

    bool ret = beowulf::findPath(
      flagPos, gwb_, route,
      // Condition
      [&](const MapPoint& pt, Direction dir, unsigned len) {
          if(isBlocked && isBlocked(gwb_.getNeighbour(pt, dir)))
              return false;

          switch(strategy)
          {
              case ShortestTwoSegmentFlags:
              {
                  if(!isRoadPossible(pt, dir))
                      return false;

                  // every second element shall get a flag
                  if(len % 2u == 0u)
                      return getBQ(pt) != BuildingQuality::Nothing;

                  return true;
              }
              break;
              default:
              {
                  return isRoadPossible(pt, dir);
              }
              break;
          }
      },
      // End
      [&](const MapPoint& pt) {
          // The search can end if we found a way to any flag of the destination
          // road network.
          auto* no = gwb_.getNO(pt);
          if(no && no->getType() == NodalObjectType::Flag)
              return true; // has flag

          // is on road and we can build a flag?
          return isConnected(pt) && getBQ(pt) == BuildingQuality::Flag;
      },
      // Heuristic
      [&](const MapPoint& pt) { return gwb_.calcDistance(pt, flagPos); },
      // Cost
      [&](const MapPoint& /*pt*/, Direction /*dir*/) { return 1; });

    // place flags along route
    if(ret && route && flags)
    {
        switch(strategy)
        {
            case ShortestTwoSegmentFlags:
            {
                MapPoint pt = flagPos;
                for(unsigned i = 0u; i < route->size(); ++i)
                {
                    if(i != 0u && i % 2u == 0u)
                        flags->push_back(pt);
                    pt = gwb_.getNeighbour(pt, (*route)[i]);
                }
            }
            break;

            case ShortestAsManyFlagsAsPossible:
            {
                MapPoint pt = flagPos;
                for(unsigned i = 0u; i < route->size(); ++i)
                {
                    if(getBQ(pt) != BuildingQuality::Nothing)
                        flags->push_back(pt);
                    pt = gwb_.getNeighbour(pt, (*route)[i]);
                }
            }
            break;
            case ShortestNoFlags:
            default: break;
        }
    }

    return ret;
}

bool RoadBuilder::isConnected(const MapPoint& pt, bool buildingFlag) const
{
    for(const auto dir : helpers::enumRange<Direction>())
        if((!buildingFlag || dir != Direction::NorthWest) && hasRoad(pt, dir))
            return true;
    return false;
}

void RoadBuilder::fixRoadNetwork(AIInterface& aii, const std::function<bool(const MapPoint&)>& isPending,
                                 const std::function<void(const MapPoint&)>& onCommandQueued)
{
    const unsigned char playerId = aii.getPlayerId();
    const unsigned numNodes = gwb_.getSize().x * gwb_.getSize().y;
    const auto pending = [&](const MapPoint& pt) { return isPending && isPending(pt); };
    const auto queued = [&](const MapPoint& pt) {
        if(onCommandQueued)
            onCommandQueued(pt);
    };
    const auto hasBuilding = [&](const noFlag& flag) {
        const MapPoint bldPt = gwb_.getNeighbour(flag.getPos(), Direction::NorthWest);
        return aii.isObjectTypeOnNode(bldPt, NodalObjectType::Building)
               || aii.isObjectTypeOnNode(bldPt, NodalObjectType::Buildingsite);
    };
    // Roads of 'flag' to other flags (excluding the one to its building)
    const auto forEachRoad = [&](const noFlag& flag, auto&& func) {
        const bool withBuilding = hasBuilding(flag);
        for(const auto dir : helpers::EnumRange<Direction>{})
        {
            if(withBuilding && dir == Direction::NorthWest)
                continue;
            if(const RoadSegment* road = flag.getRoute(dir))
                func(*road, road->getOtherFlag(flag));
        }
    };

    std::vector<const noFlag*> flags;
    RTTR_FOREACH_PT(MapPoint, gwb_.getSize())
    {
        const auto* flag = gwb_.getSpecObj<noFlag>(pt);
        if(flag && flag->getPlayer() == playerId)
            flags.push_back(flag);
    }

    // 1. Remove dead ends. Commands are only queued, so track the resulting state locally.
    std::vector<bool> removed(numNodes, false);
    std::vector<unsigned> numRoads(numNodes, 0);
    std::vector<const noFlag*> deadEnds;
    const auto isDeadEnd = [&](const noFlag& flag) {
        const unsigned idx = gwb_.getIdx(flag.getPos());
        return !removed[idx] && numRoads[idx] <= 1 && !hasBuilding(flag) && !pending(flag.getPos());
    };
    for(const noFlag* flag : flags)
    {
        forEachRoad(*flag, [&](const RoadSegment&, const noFlag&) { ++numRoads[gwb_.getIdx(flag->getPos())]; });
        if(isDeadEnd(*flag))
            deadEnds.push_back(flag);
    }
    while(!deadEnds.empty())
    {
        const noFlag* flag = deadEnds.back();
        deadEnds.pop_back();
        if(!isDeadEnd(*flag))
            continue;
        removed[gwb_.getIdx(flag->getPos())] = true;
        aii.DestroyFlag(flag);
        queued(flag->getPos());
        forEachRoad(*flag, [&](const RoadSegment&, const noFlag& other) {
            const unsigned otherIdx = gwb_.getIdx(other.getPos());
            if(removed[otherIdx])
                return;
            --numRoads[otherIdx];
            if(isDeadEnd(other))
                deadEnds.push_back(&other);
        });
    }

    // 2. Find everything (flags and points on roads) connected to a warehouse.
    std::vector<bool> connectedFlag(numNodes, false);
    std::vector<bool> connectedRoadPt(numNodes, false);
    const auto markConnected = [&](const noFlag& start) {
        std::vector<const noFlag*> todo{&start};
        connectedFlag[gwb_.getIdx(start.getPos())] = true;
        while(!todo.empty())
        {
            const noFlag& flag = *todo.back();
            todo.pop_back();
            forEachRoad(flag, [&](const RoadSegment& road, const noFlag& other) {
                const unsigned otherIdx = gwb_.getIdx(other.getPos());
                if(removed[otherIdx])
                    return;
                MapPoint pt = road.getF1()->getPos();
                for(unsigned i = 0; i + 1 < road.getLength(); ++i)
                {
                    pt = gwb_.getNeighbour(pt, road.getRoute(i));
                    connectedRoadPt[gwb_.getIdx(pt)] = true;
                }
                if(!connectedFlag[otherIdx])
                {
                    connectedFlag[otherIdx] = true;
                    todo.push_back(&other);
                }
            });
        }
    };
    for(const nobBaseWarehouse* wh : aii.getStorehouses())
    {
        if(!connectedFlag[gwb_.getIdx(wh->getFlagPos())])
            markConnected(*wh->getFlag());
    }

    // 3. Connect disconnected buildings, demolish building sites that can't be connected.
    std::vector<bool> blocked(numNodes, false); // points used by roads queued in this call
    for(const noFlag* flag : flags)
    {
        const MapPoint flagPt = flag->getPos();
        const unsigned flagIdx = gwb_.getIdx(flagPt);
        if(connectedFlag[flagIdx] || removed[flagIdx] || !hasBuilding(*flag) || pending(flagPt))
            continue;

        std::vector<Direction> route;
        const bool found = beowulf::findPath(
          flagPt, gwb_, &route,
          [&](const MapPoint& pt, Direction dir, unsigned /*len*/) {
              // A road may neither pass through flags nor cross other roads.
              if(pt != flagPt && (hasFlag(pt) || isConnected(pt)))
                  return false;
              return !blocked[gwb_.getIdx(gwb_.getNeighbour(pt, dir))] && isRoadPossible(pt, dir);
          },
          [&](const MapPoint& pt) {
              const unsigned idx = gwb_.getIdx(pt);
              return connectedFlag[idx] || (connectedRoadPt[idx] && getBQ(pt) == BuildingQuality::Flag);
          },
          [&](const MapPoint& /*pt*/) { return 0u; }, [&](const MapPoint& /*pt*/, Direction /*dir*/) { return 1u; });

        if(found)
        {
            aii.BuildRoad(flagPt, false, route);
            queued(flagPt);
            MapPoint pt = flagPt;
            for(const Direction dir : route)
            {
                pt = gwb_.getNeighbour(pt, dir);
                blocked[gwb_.getIdx(pt)] = true;
            }
            // The whole sub-network of this flag is connected now.
            markConnected(*flag);
            continue;
        }

        const MapPoint bldPt = gwb_.getNeighbour(flagPt, Direction::NorthWest);
        if(!aii.isObjectTypeOnNode(bldPt, NodalObjectType::Buildingsite))
            continue;
        if(numRoads[flagIdx] == 0)
        {
            removed[flagIdx] = true;
            aii.DestroyFlag(flag);
        } else
            aii.DestroyBuilding(bldPt);
        queued(flagPt);
    }
}

} // namespace beowulf
