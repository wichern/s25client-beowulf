// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/beowulf/BuildHistory.h"
#include "ai/beowulf/BuildLocationModel.h"
#include "ai/beowulf/DecisionRecord.h"
#include "gameTypes/MapCoordinates.h"
#include <boost/filesystem/path.hpp>
#include <optional>
#include <vector>

class AIInterface;
class GameWorld;
class nobBaseMilitary;

namespace beowulf {

/// Learned attack decision: "attack which enemy building now, or wait?", made at AIJH's attack cadence
/// (AIPlayerJH::tryToAttack). Rules only *mask*: a target must be an attackable, visible enemy military
/// building/HQ/harbor near the own border with at least one available attacker (as in AIJH), and an
/// occupied warehouse is not attacked with less strength than its defenders (Beowulf's warehouse check).
/// The network chooses among the remaining targets and "wait".
///
/// The model uses the BuildLocation model format (beowulf::BuildLocationModel, no type embedding): the
/// BuildOrder observation as the global input and one candidate per option, the first candidate being
/// "wait" (feature 0 = 1, rest 0). Runtime: argmax. Training mode: sampled from softmax(scores / T).
/// Every decision is reported with AIJH's rule choice as `teacherAction` (the first worthwhile target in
/// AIJH's priority, i.e. an unoccupied HQ/harbor first, otherwise a random worthwhile one; 0 = wait).
/// The label is also reported without a loaded model (data collection with the rule).
/// v1 attacks with all available soldiers, like AIJH.
class ModelAttack
{
public:
    /// Per-candidate features (see ModelAttack.cpp, candidateFeatures).
    static constexpr unsigned CandidateDim = 20;
    /// Never more than this many target candidates (nearest to the own border first).
    static constexpr unsigned MaxTargets = 63;

    struct Option
    {
        const nobBaseMilitary* target = nullptr;
        MapPoint pos;
        unsigned attackers = 0;
        unsigned attackersStrength = 0;
        unsigned defenders = 0;
        unsigned defendersStrength = 0;
        /// Distance from the nearest own frontier military building.
        unsigned distance = 0;
        /// AIJH would attack it (AIPlayerJH::isAttackWorthwhile at level Hard).
        bool worthwhile = false;
    };

    bool load(const boost::filesystem::path& file);
    void unload() { model_ = BuildLocationModel(); }
    bool isLoaded() const { return model_.isLoaded(); }
    void setBuildHistory(const BuildHistory* history) { buildHistory_ = history; }
    /// See DecisionRecord.h for the meaning of `policyTemperature`.
    void setSampling(bool sampling, DecisionListener listener, float policyTemperature = 0.f)
    {
        sampling_ = sampling;
        listener_ = std::move(listener);
        policyTemperature_ = policyTemperature;
    }
    /// Sample the attack decision even when the other decisions use their runtime decoding (attack-only
    /// reinforcement learning).
    void setSamplingEnabled(bool sampling) { sampling_ = sampling; }
    /// Report decisions to the listener also without a model (rule labels). Off by default, so training
    /// runs of the other decisions keep AIJH's attacks and see no Attack records.
    void setRecordWithoutModel(bool record) { recordWithoutModel_ = record; }
    /// Whether this decision replaces AIJH's rule (a model is loaded or rule decisions are recorded).
    bool isActive() const { return model_.isLoaded() || (recordWithoutModel_ && static_cast<bool>(listener_)); }

    /// With includeBlocked, also return visible targets without a viable attack for defensive decisions.
    static std::vector<Option> gatherOptions(const GameWorld& world, const AIInterface& aii,
                                             bool includeBlocked = false);

    /// Decide. `fallbackVersion` is the observation layout used without a model (label-only recording).
    /// Returns the option to attack, if any (the host sends the command).
    std::optional<Option> decide(const GameWorld& world, const AIInterface& aii, unsigned gf,
                                 FeatureVersion fallbackVersion);

    unsigned getNumAttacks() const { return numAttacks_; }

private:
    static std::vector<float> candidateFeatures(const GameWorld& world, const AIInterface& aii, const Option& opt);
    /// AIJH's choice: index into the candidates (0 = wait).
    static int ruleLabel(const std::vector<Option>& options);

    BuildLocationModel model_;
    const BuildHistory* buildHistory_ = nullptr;
    bool sampling_ = false;
    float policyTemperature_ = 0.f;
    DecisionListener listener_;
    bool recordWithoutModel_ = false;
    unsigned numAttacks_ = 0;
};

} // namespace beowulf
