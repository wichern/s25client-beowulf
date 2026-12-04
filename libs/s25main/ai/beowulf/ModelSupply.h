// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/beowulf/BuildHistory.h"
#include "ai/beowulf/BuildOrderModel.h"
#include "ai/beowulf/DecisionRecord.h"
#include "helpers/EnumArray.h"
#include "helpers/OptionalEnum.h"
#include "gameTypes/BuildingType.h"
#include <boost/filesystem/path.hpp>
#include <array>
#include <functional>
#include <vector>

class AIInterface;
class GameWorld;

namespace beowulf {

/// Learned supply decision: "which building of the food/beer/iron/weapons/coin chain is missing, if
/// any?", made every DecisionIntervalGf *in addition* to the BuildOrder decision (like the rule-based
/// SupplyGuard, whose forced builds come on top of the policy's choices; imitating the guard inside the
/// single BuildOrder decision crowds out expansion instead).
///
/// The model uses the BuildOrder model format (one output per BuildingType + noOp), restricted by a
/// mask to noOp and the supply types. Runtime: argmax. Training mode: sampled, and every decision is
/// reported with the SupplyGuard rule's choice in the same state as `teacherAction` (imitation label).
/// The label is reported even without a loaded model (data collection with the guard).
/// Before the first military building it imitates the ExpansionGuard instead (Barracks / Guardhouse).
class ModelSupply
{
public:
    static constexpr unsigned DecisionIntervalGf = 250;
    /// Extra inputs appended to the BuildOrder observation: per supply type (SupplyTypes order) the time
    /// since its last grant, min(1, (gf - last) / SupplyGuard::RetryIntervalGf), 1 if never granted. The
    /// rule's retry timers are otherwise invisible to the model. Models trained without them (global dim
    /// of the plain observation) still work.
    static constexpr unsigned NumSupplyTypes = 11;
    /// Since v3 the timers also cover the cheap military types (Barracks, Guardhouse) of the expansion
    /// phase: while the player has no military building, the decision may only choose those, imitating
    /// the ExpansionGuard (a first cheap military building, unless one is already under construction).
    static constexpr unsigned NumTimerInputs = NumSupplyTypes + 2;

    bool load(const boost::filesystem::path& file) { return model_.load(file); }
    void unload() { model_ = BuildOrderModel(); }
    bool isLoaded() const { return model_.isLoaded(); }
    const BuildOrderModel& getModel() const { return model_; }
    void setBuildHistory(const BuildHistory* history) { buildHistory_ = history; }
    /// See DecisionRecord.h for the meaning of `policyTemperature`.
    void setSampling(bool sampling, DecisionListener listener, float policyTemperature = 0.f)
    {
        sampling_ = sampling;
        listener_ = std::move(listener);
        policyTemperature_ = policyTemperature;
    }

    /// The supply types the model may choose (everything SupplyGuard::getMissing can return).
    static bool isSupplyType(BuildingType type);
    static const std::array<BuildingType, NumSupplyTypes>& supplyTypes();

    /// Decide at a decision GF. `fallbackVersion` is the observation layout used when no model is loaded
    /// (label-only recording). Returns the type to build, if any (the host grants and queues it).
    helpers::OptionalEnum<BuildingType> update(const GameWorld& world, const AIInterface& aii, unsigned gf,
                                               FeatureVersion fallbackVersion,
                                               const std::function<bool(BuildingType)>& isAllowed);
    /// A type was granted at `gf` (by this model or by a guard): its retry timer for the imitation label
    /// starts.
    void noteGranted(BuildingType type, unsigned gf);

    const helpers::EnumArray<unsigned, BuildingType>& granted() const { return granted_; }

private:
    /// The SupplyGuard rule's choice now (same minimums, gates and retry interval), or noOp.
    int ruleLabel(const AIInterface& aii, unsigned gf, const std::vector<float>& mask) const;

    BuildOrderModel model_;
    const BuildHistory* buildHistory_ = nullptr;
    bool sampling_ = false;
    float policyTemperature_ = 0.f;
    DecisionListener listener_;
    helpers::EnumArray<unsigned, BuildingType> lastGrantGf_{};
    helpers::EnumArray<bool, BuildingType> everGranted_{};
    helpers::EnumArray<unsigned, BuildingType> granted_{};
};

} // namespace beowulf
