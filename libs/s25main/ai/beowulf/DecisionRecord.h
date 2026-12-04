// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/beowulf/Observation.h"
#include "gameTypes/BuildingType.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <random>
#include <vector>

namespace beowulf {

/// One decision Beowulf made while sampling from its policies (training mode), reported to a
/// DecisionListener so a reinforcement-learning loop can learn from it (extras/s25py, PPO).
struct DecisionRecord
{
    enum class Kind
    {
        BuildOrder,
        BuildLocation,
        Supply ///< ModelSupply decision (BuildOrder observation and class layout)
    };
    Kind kind = Kind::BuildOrder;
    unsigned gf = 0;
    /// BuildOrder: the build-order observation (global only). BuildLocation: the build-location
    /// observation with exactly the candidates the action was sampled from.
    Observation observation;
    /// BuildOrder only: 1 for allowed classes (BuildingTypes + the noOp class at the end), else 0.
    std::vector<float> actionMask;
    /// BuildOrder: class index (BuildOrderNoOpIndex = build nothing). BuildLocation: candidate index.
    int action = -1;
    /// BuildLocation only: the type being placed.
    BuildingType buildingType = BuildingType::Nothing9;
    /// BuildOrder only: the type was granted by a rule-based guard, not sampled from the policy. A
    /// demonstration for imitation (the learner must not treat it as a policy sample).
    bool teacher = false;
    /// Supply only: the SupplyGuard rule's choice in this state (class index, noOp included), the
    /// imitation label. `action` is -1 if no supply model is loaded.
    int teacherAction = -1;
};
using DecisionListener = std::function<void(DecisionRecord&&)>;

/// Sample an index from softmax(logits) restricted to entries with mask[i] > 0.5 (all if mask is
/// empty). Returns -1 if nothing is allowed.
template<class T_Rng>
int sampleMaskedSoftmax(const std::vector<float>& logits, const std::vector<float>& mask, T_Rng& rng)
{
    float maxLogit = -std::numeric_limits<float>::infinity();
    for(size_t i = 0; i < logits.size(); ++i)
    {
        if(mask.empty() || mask[i] > 0.5f)
            maxLogit = std::max(maxLogit, logits[i]);
    }
    if(maxLogit == -std::numeric_limits<float>::infinity())
        return -1;
    std::vector<double> weights(logits.size(), 0.);
    for(size_t i = 0; i < logits.size(); ++i)
    {
        if(mask.empty() || mask[i] > 0.5f)
            weights[i] = std::exp(static_cast<double>(logits[i] - maxLogit));
    }
    return static_cast<int>(std::discrete_distribution<size_t>(weights.begin(), weights.end())(rng));
}

} // namespace beowulf
