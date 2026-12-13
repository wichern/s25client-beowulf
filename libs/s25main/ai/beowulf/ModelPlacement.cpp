// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/ModelPlacement.h"
#include "EventManager.h"
#include "ai/beowulf/GameObserver.h"
#include "ai/random.h"
#include "world/GameWorld.h"
#include <algorithm>
#include <numeric>

namespace beowulf {

bool ModelPlacement::isPending(const GameWorld& world, MapPoint pt, unsigned gf) const
{
    return std::any_of(recent_.begin(), recent_.end(), [&](const auto& entry) {
        return entry.second + PendingGf >= gf && world.calcDistance(pt, entry.first) <= 2;
    });
}

bool ModelPlacement::hasUsableCandidate(const GameWorld& world, unsigned char playerId, BuildingType type) const
{
    const unsigned gf = world.getEvMgr().getCurrentGF();
    GameObserver observer(world, playerId, gf, model_.getFeatureVersion());
    observer.setUsableLandGain(usableLandGain_);
    std::vector<MapPoint> candidates;
    const auto obs = observer.observeBuildLocations(type, &candidates);
    if(candidates.empty())
        return false;
    // A scorer that cannot read the observation uses AIJH's position.
    if(model_.score(obs, type).size() != candidates.size())
        return true;
    return std::any_of(candidates.begin(), candidates.end(), [&](MapPoint pt) { return !isPending(world, pt, gf); });
}

std::optional<MapPoint> ModelPlacement::select(const GameWorld& world, unsigned char playerId, BuildingType type)
{
    const unsigned gf = world.getEvMgr().getCurrentGF();
    recent_.erase(
      std::remove_if(recent_.begin(), recent_.end(), [gf](const auto& entry) { return entry.second + PendingGf < gf; }),
      recent_.end());

    GameObserver observer(world, playerId, gf, model_.getFeatureVersion());
    observer.setUsableLandGain(usableLandGain_);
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

    if(sampling_)
    {
        // Training mode: sample among the candidates that aren't next to a pending spot.
        std::vector<unsigned> allowed;
        for(unsigned i = 0; i < candidatePoints.size(); ++i)
        {
            if(!isPending(world, candidatePoints[i], gf))
                allowed.push_back(i);
        }
        if(allowed.empty())
        {
            ++numFallbacks_;
            ++perType_[type].allPending;
            return MapPoint::invalid();
        }
        std::vector<float> logits;
        logits.reserve(allowed.size());
        for(const unsigned i : allowed)
            logits.push_back(scores[i]);
        const int choice = sampleMaskedSoftmax(logits, {}, AI::getRandomGenerator(),
                                               policyTemperature_ > 0.f ? policyTemperature_ : 1.f);
        const unsigned idx = allowed[static_cast<unsigned>(choice)];
        if(listener_)
        {
            DecisionRecord record;
            record.kind = DecisionRecord::Kind::BuildLocation;
            record.gf = gf;
            record.buildingType = type;
            record.action = choice;
            record.logProb = maskedLogSoftmax(logits, {}, choice, policyTemperature_ > 0.f ? policyTemperature_ : 1.f);
            record.observation.global = obs.global;
            record.observation.candidateFeatureDim = obs.candidateFeatureDim;
            record.observation.numCandidates = static_cast<unsigned>(allowed.size());
            record.observation.candidates.reserve(allowed.size() * obs.candidateFeatureDim);
            for(const unsigned i : allowed)
            {
                const auto first = obs.candidates.begin() + static_cast<std::ptrdiff_t>(i * obs.candidateFeatureDim);
                record.observation.candidates.insert(record.observation.candidates.end(), first,
                                                     first + obs.candidateFeatureDim);
            }
            listener_(std::move(record));
        }
        recent_.emplace_back(candidatePoints[idx], gf);
        ++numSelected_;
        ++perType_[type].selected;
        return candidatePoints[idx];
    }

    std::vector<unsigned> order(candidatePoints.size());
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), [&scores](unsigned a, unsigned b) { return scores[a] > scores[b]; });
    for(const unsigned idx : order)
    {
        const MapPoint pt = candidatePoints[idx];
        if(!isPending(world, pt, gf))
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
