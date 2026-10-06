// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "gameTypes/BuildingType.h"

#include <vector>

namespace s25py {

enum class ActionType : int
{
    BuildOrder = 0,
    BuildLocation = 1,
};

/// Mirrors PpoPlayer's PendingDecisionType plus a "no decision pending" case (e.g. the episode
/// just ended).
enum class ObservationType : int
{
    None = 0,
    BuildOrder,
    BuildLocation,
};

/// Sentinel for Action::choice meaning "build nothing now" (BuildOrder) / "skip placing this
/// building" (BuildLocation).
constexpr int NoOpChoice = -1;

struct Action
{
    ActionType type;
    /// BuildOrder: a BuildingType (cast to int) to build next, or NoOpChoice.
    /// BuildLocation: index into the pending observation's candidates, or NoOpChoice.
    int choice = NoOpChoice;
};

/// Observation for the currently pending decision point. Mirrors beowulf::Observation's layout
/// (see libs/s25main/ai/beowulf/Observation.h) so a future PPO head stays feature-compatible with
/// the IL/AWR models trained by extras/beowulf -- no second, parallel feature-layout mirror
/// needed.
struct Observation
{
    ObservationType type = ObservationType::None;

    std::vector<float> global;     ///< global/game-state feature vector (present if type != None)
    std::vector<float> candidates; ///< flat [numCandidates * candidateFeatureDim], BuildLocation only
    unsigned numCandidates = 0;
    unsigned candidateFeatureDim = 0;

    /// Building type the pending BuildLocation decision is for (meaningless otherwise).
    BuildingType buildingType = BuildingType::Nothing9;

    /// BuildOrder-only action mask: size == NUM_BUILDING_TYPES + 1 (last index = NoOp).
    /// For i < NUM_BUILDING_TYPES: 1.f iff BuildingProperties::IsValid(BuildingType(i)) &&
    /// aii.CanBuildBuildingtype(BuildingType(i)), else 0.f. Last element is always 1.f.
    std::vector<float> actionMask;
};

struct StepResult
{
    /// Observation for the newly pending decision (type == None if the episode just ended).
    Observation observation;
    float reward;

    bool terminated; ///< True if the episode has ended (e.g., game over)
    bool truncated;  ///< True if the episode was truncated (e.g., time limit reached)

    /// Raw economy metrics (see extras/beowulf/common_cpp/EconomyMetrics.h). Always present;
    /// call metricsTracker.Update(world) before Get() on the C++ side (GameEnvironment does).
    std::vector<float> metrics;
    /// Same metrics for the first non-PPO player; only filled when the episode ended
    /// (terminated or truncated), empty otherwise.
    std::vector<float> opponentMetrics;
    unsigned gf = 0;  ///< Current game frame when this StepResult was produced.
    bool won = false; ///< True iff terminated && the PPO player is not defeated.

    /// Cumulative per-episode building-site counters of the PPO player (see
    /// PpoPlayer::BuildingSiteStats): queued SetBuildingSite commands, confirmed sites, failed
    /// placements and sites demolished again because no road could be built.
    unsigned buildingSitesQueued = 0;
    unsigned buildingSitesAdded = 0;
    unsigned buildingSitesFailed = 0;
    unsigned buildingSitesUnconnectable = 0;
};

} // namespace s25py
