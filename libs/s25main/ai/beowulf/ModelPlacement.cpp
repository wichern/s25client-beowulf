// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/ModelPlacement.h"
#include "ai/beowulf/GameObserver.h"
#include "EventManager.h"
#include "world/GameWorld.h"
#include <algorithm>
#include <numeric>

namespace beowulf {

std::optional<MapPoint> ModelPlacement::select(const GameWorld& world, unsigned char playerId, BuildingType type)
{
    const unsigned gf = world.getEvMgr().getCurrentGF();
    recent_.erase(std::remove_if(recent_.begin(), recent_.end(),
                                 [gf](const auto& entry) { return entry.second + PendingGf < gf; }),
                  recent_.end());

    const GameObserver observer(world, playerId, gf);
    std::vector<MapPoint> candidatePoints;
    const Observation obs = observer.observeBuildLocations(type, &candidatePoints);
    if(candidatePoints.empty())
    {
        ++numFallbacks_;
        ++perType_[type].noCandidates;
        return MapPoint::invalid();
    }
    const std::vector<float> scores = model_.score(obs, type);
    if(scores.size() != candidatePoints.size())
    {
        ++numFallbacks_;
        ++perType_[type].notScored;
        return std::nullopt;
    }

    std::vector<unsigned> order(candidatePoints.size());
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), [&scores](unsigned a, unsigned b) { return scores[a] > scores[b]; });
    for(const unsigned idx : order)
    {
        const MapPoint pt = candidatePoints[idx];
        const bool pending = std::any_of(recent_.begin(), recent_.end(), [&](const auto& entry) {
            return world.calcDistance(pt, entry.first) <= 2;
        });
        if(!pending)
        {
            recent_.emplace_back(pt, gf);
            ++numSelected_;
            ++perType_[type].selected;
            return pt;
        }
    }
    ++numFallbacks_;
    ++perType_[type].allPending;
    return MapPoint::invalid();
}

} // namespace beowulf
