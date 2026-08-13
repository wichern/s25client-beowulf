// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "world/MapBase.h"
#include "helpers/EnumRange.h"
#include "gameTypes/Direction.h"
#include "gameTypes/BuildingType.h"
#include "gameData/BuildingProperties.h"

#include <vector>
#include <queue>
#include <map>

namespace beowulf {

struct MapPointComp
{
    bool operator()(const MapPoint& lhs, const MapPoint& rhs) const {
        return (lhs.y < rhs.y) || ((lhs.y == rhs.y) && (lhs.x < rhs.x));
    }
};

inline Direction OppositeDirection(Direction dir) {
    return dir + 3;
}

// generic DFS search
template<typename Condition, typename Action>
void DepthFirstSearch(
        const MapBase& world,
        const MapPoint& start,
        Condition condition,
        Action action)
{
    std::vector<bool> visited;
    visited.resize(world.GetSize().x * world.GetSize().y);

    std::vector<MapPoint> pts;
    pts.push_back(start);
    visited[world.GetIdx(start)] = true;

    while (!pts.empty()) {
        MapPoint cur(pts.back());
        pts.pop_back();
        action(cur);

        for (const auto dir : helpers::EnumRange<Direction>{}) {
            MapPoint next = world.GetNeighbour(cur, dir);
            unsigned next_idx = world.GetIdx(next);
            if (!visited[next_idx] && condition(cur, dir)) {
                pts.push_back(next);
                visited[next_idx] = true;
            }
        }
    }
}

// generic BFS search
template<typename Condition, typename Action>
void BreadthFirstSearch(
        const MapBase& world,
        const MapPoint& start,
        Condition condition,
        Action action)
{
    std::vector<bool> visited;
    visited.resize(world.GetSize().x * world.GetSize().y);

    std::queue<MapPoint> pts;
    pts.push(start);
    visited[world.GetIdx(start)] = true;

    while (!pts.empty()) {
        MapPoint cur = pts.front();
        pts.pop();

        action(cur);

        for (const auto dir : helpers::EnumRange<Direction>{}) {
            MapPoint next = world.GetNeighbour(cur, dir);
            unsigned next_idx = world.GetIdx(next);
            if (!visited[next_idx] && condition(cur, dir)) {
                pts.push(next);
                visited[next_idx] = true;
            }
        }
    }
}

// generic A* search
//
// @param start     Start point
// @param world     World
// @param route     found route (optional)
// @param condition edge condition
// @param end       end condition  (e.g. [&](const MapPoint& pt) { return pt == dest; })
// @param heuristic A* heuristic (e.g. [&](const MapPoint& pt) { return gwb.CalcDistance(pt, dest); })
// @param cost      Cost function (e.g. [&](const MapPoint& pt, Direction dir) { return 1; })
template<typename Condition, typename End, typename Heuristic, typename Cost>
bool FindPath(
        const MapPoint& start,
        const MapBase& world,
        std::vector<Direction>* route,
        Condition condition,
        End end,
        Heuristic heuristic,
        Cost cost)
{
    typedef unsigned distance_t;
    typedef unsigned cost_t;
    typedef std::tuple<MapPoint, cost_t, distance_t> front_pos_t;

    struct PosCompare
    {
        bool operator()(const front_pos_t& l, const front_pos_t& r) const
        { return std::get<1>(l) > std::get<1>(r); }
    };
    std::priority_queue<front_pos_t, std::vector<front_pos_t>, PosCompare> frontier;

    // Flat, index-based state (world.GetIdx) instead of std::map for O(1) access.
    const unsigned numNodes = world.GetSize().x * world.GetSize().y;
    std::vector<bool> visited(numNodes, false);
    std::vector<cost_t> cost_so_far(numNodes, 0);
    std::vector<Direction> came_from(numNodes, Direction::West);

    const unsigned startIdx = world.GetIdx(start);
    visited[startIdx] = true;
    cost_so_far[startIdx] = 0;
    MapPoint dest;

    frontier.push({ start, 0, 1 });

    while (!frontier.empty()) {
        MapPoint cur;
        distance_t len;
        std::tie(cur, std::ignore, len) = frontier.top();
        frontier.pop();

        if (cur != start && end(cur)) {
            dest = cur;
            break;
        }

        const cost_t curCost = cost_so_far[world.GetIdx(cur)];

        for (const auto dir : helpers::EnumRange<Direction>{}) {
            if (!condition(cur, dir, len))
                continue;

            MapPoint next = world.GetNeighbour(cur, dir);
            const unsigned nextIdx = world.GetIdx(next);
            const cost_t new_cost = curCost + cost(cur, dir);
            if (!visited[nextIdx] || new_cost < cost_so_far[nextIdx])
            {
                visited[nextIdx] = true;
                cost_so_far[nextIdx] = new_cost;
                frontier.push({ next, new_cost + heuristic(next), len + 1 });
                came_from[nextIdx] = dir;
            }
        }
    }

    if (!dest.isValid())
        return false;

    if (route) {
        std::vector<Direction> reverse;
        MapPoint cur = dest;
        while (cur != start) {
            Direction dir = came_from[world.GetIdx(cur)];
            reverse.push_back(dir);
            cur = world.GetNeighbour(cur, OppositeDirection(dir));
        }

        route->clear();
        route->reserve(reverse.size());
        for (int i = reverse.size() - 1; i >= 0; --i)
            route->push_back(reverse[i]);
    }

    return true;
}

inline unsigned BuildingTypeWithoutUnused2I(BuildingType bld) {
    RTTR_Assert(BuildingProperties::IsValid(bld));
    unsigned ret = 0u;
    for(const auto i : helpers::enumRange<BuildingType>()) {
        if (bld == i)
            return ret;
        if (BuildingProperties::IsValid(i))
            ret++;
    }
    RTTR_Assert(false);
    return ret;
}

inline BuildingType BuildingTypeWithoutUnused(unsigned bld) {
    for(const auto i : helpers::enumRange<BuildingType>()) {
        if (!BuildingProperties::IsValid(i))
            continue;
        if (0 == bld)
            return i;
        bld--;
    }
    RTTR_Assert(false);
    return BuildingType::Nothing9;
}

} // namespace beowulf