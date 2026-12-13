// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/beowulf/BuildLocationModel.h"
#include "ai/beowulf/DecisionRecord.h"
#include "helpers/EnumArray.h"
#include "gameTypes/BuildingType.h"
#include "gameTypes/MapCoordinates.h"
#include <boost/filesystem/path.hpp>
#include <optional>
#include <utility>
#include <vector>

class GameWorld;

namespace beowulf {

/// "Where to build" by the BuildLocation model alone, for AIs other than Beowulf.
///
/// Used for the phase-1 hybrid experiment "what = AIJH, where = model" (see extras/beowulf/PROGRESS.md):
/// AIJH keeps deciding which building to build and when (including its own feasibility checks), and
/// only the spot is chosen here, exactly like Beowulf::selectBuildLocation does with the model: the
/// best-scored candidate of GameObserver::BuildLocations for that type.
class ModelPlacement
{
public:
    bool load(const boost::filesystem::path& file) { return model_.load(file); }
    bool isLoaded() const { return model_.isLoaded(); }
    /// Training mode: sample the spot from softmax(scores) over the candidates that aren't next to a
    /// pending one (instead of taking the best), and report it to `listener`.
    /// See DecisionRecord.h for the meaning of `policyTemperature`.
    void setSampling(bool sampling, DecisionListener listener, float policyTemperature = 0.f)
    {
        sampling_ = sampling;
        listener_ = std::move(listener);
        policyTemperature_ = policyTemperature;
    }

    /// Best-scored candidate for `type`, skipping points within distance 2 of a spot this object
    /// returned in the last PendingGf GFs (an ordered building site only appears in the world a few
    /// GFs later, so it isn't excluded from the candidates yet). Invalid if there is no candidate;
    /// std::nullopt if the model can't decide at all (e.g. its input dimensions don't match the
    /// observation), so the caller can fall back to another placement instead of building nothing.
    std::optional<MapPoint> select(const GameWorld& world, unsigned char playerId, BuildingType type);
    bool hasUsableCandidate(const GameWorld& world, unsigned char playerId, BuildingType type) const;
    /// See GameObserver::setUsableLandGain.
    void setUsableLandGain(bool usable) { usableLandGain_ = usable; }

    /// How often select() found a spot / had none (then the caller builds nothing there).
    unsigned numSelected() const { return numSelected_; }
    unsigned numFallbacks() const { return numFallbacks_; }
    /// Per building type: (selected, no candidate at all, model couldn't score, all candidates pending).
    struct TypeCounts
    {
        unsigned selected = 0, noCandidates = 0, notScored = 0, allPending = 0;
    };
    const helpers::EnumArray<TypeCounts, BuildingType>& perType() const { return perType_; }

private:
    bool isPending(const GameWorld& world, MapPoint pt, unsigned gf) const;
    static constexpr unsigned PendingGf = 200;

    BuildLocationModel model_;
    std::vector<std::pair<MapPoint, unsigned>> recent_; //< (point, gf) returned by select()
    bool sampling_ = false;
    bool usableLandGain_ = false;
    float policyTemperature_ = 0.f;
    DecisionListener listener_;
    unsigned numSelected_ = 0;
    unsigned numFallbacks_ = 0;
    helpers::EnumArray<TypeCounts, BuildingType> perType_{};
};

} // namespace beowulf
