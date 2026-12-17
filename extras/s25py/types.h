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

    /// BuildOrder-only action mask: size == NUM_BUILDING_TYPES + 1 (last index = noOp).
    /// For i < NUM_BUILDING_TYPES: 1.f iff BuildingProperties::isValid(BuildingType(i)) &&
    /// aii.canBuildBuildingtype(BuildingType(i)), else 0.f. Last element is always 1.f.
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
    /// call metricsTracker.update(world) before get() on the C++ side (GameEnvironment does).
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

/// One decision of a training-mode Beowulf (see beowulf::DecisionRecord), as recorded by
/// GameEnvironment::runEpisode.
struct RecordedStep
{
    int kind = 0; ///< 0 = BuildOrder, 1 = BuildLocation, 2 = Supply (BuildOrder layout), 3 = Attack (candidates = wait
                  ///< + targets)
    unsigned gf = 0;
    std::vector<float> global;     ///< policy input: BuildOrder (196) or BuildLocation (84) global features
    std::vector<float> candidates; ///< BuildLocation: flat [numCandidates * candidateFeatureDim]
    unsigned numCandidates = 0;
    unsigned candidateFeatureDim = 0;
    std::vector<float> actionMask;      ///< BuildOrder: 41 entries (last = noOp)
    int action = -1;                    ///< BuildOrder: class index (40 = noOp); BuildLocation: candidate index
    int buildingType = -1;              ///< BuildLocation: the type being placed
    std::vector<float> valueGlobal;     ///< BuildOrder global (196) of the state, for the value net
    std::vector<float> metrics;         ///< economy metrics of the player at this GF
    std::vector<float> opponentMetrics; ///< economy metrics of the (first) opponent at this GF
    int teacherAction = -1;             ///< Supply/Attack: the rule's choice (imitation label)
    double logProb = 0.;                ///< log-probability of `action` under the sampling policy
    bool teacher = false; ///< BuildOrder granted by a rule-based guard (imitation target, not a policy sample)
};

/// A whole episode played by a training-mode Beowulf (GameEnvironment::runEpisode).
struct EpisodeRecord
{
    std::vector<RecordedStep> steps;
    bool terminated = false;
    bool truncated = false;
    bool won = false;  ///< terminated and leading (same rule as StepResult::won)
    bool lost = false; ///< the player was defeated
    unsigned gf = 0;   ///< final GF
    std::vector<unsigned> mineFoodFrames, recruitFrames, promotionFrames;
    std::vector<float> finalMetrics;
    std::vector<float> finalGlobal; ///< BuildOrder global at the end (value bootstrap)
    std::vector<float> opponentMetrics;
    unsigned usableLand = 0;           ///< owned land without water/impassable terrain at the end
    unsigned opponentUsableLand = 0;   ///< same for the (first) opponent
    unsigned buildingSitesOrdered = 0; ///< build tokens spent
    unsigned buildingSitesRefunded = 0;
};

} // namespace s25py
