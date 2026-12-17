// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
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
#include <functional>
#include <vector>

class GameWorld;

namespace beowulf {

/// "What to build" by the BuildOrder model, as build tokens for an AI built on AIJH (beowulf::Beowulf).
///
/// Every decision interval it decides like the imitated player: build iff U < P(build), then the
/// top-ranked types (optionally the first one sampled from softmax(scores / T)), one each, re-drawing
/// the build decision before every further one, up to MaxBuildsPerDecision. Each decided type becomes a
/// token the host may spend on one building site of that type within TokenLifetimeGf.
class ModelBuildOrder
{
public:
    static constexpr unsigned MaxBuildsPerDecision = 5;
    static constexpr unsigned TokenLifetimeGf = 500;
    static constexpr unsigned DefaultExpiredTokenCooldownGf = 1000;

    bool load(const boost::filesystem::path& file) { return model_.load(file); }
    void unload() { model_ = BuildOrderModel(); }
    bool isLoaded() const { return model_.isLoaded(); }
    bool hasNoOp() const { return model_.hasNoOp(); }
    FeatureVersion getFeatureVersion() const { return model_.getFeatureVersion(); }
    /// Build history of the player for the observations (FeatureVersion::V7), owned by the host.
    void setBuildHistory(const BuildHistory* history) { buildHistory_ = history; }

    /// Temperature for sampling the first type from softmax(scores / T); 0 (default) = best-ranked.
    void setTemperature(float temperature) { temperature_ = temperature; }
    /// GFs between two decisions (0 = BuildOrderDecisionIntervalGf, what the bundled models were trained with).
    void setDecisionInterval(unsigned gf) { decisionIntervalGf_ = gf ? gf : BuildOrderDecisionIntervalGf; }
    /// GFs a type is masked after one of its tokens expired unspent (the host found no feasible spot,
    /// e.g. no coal in reach for a coal mine), so the decision goes to a type that can be built.
    /// 0 = off.
    void setExpiredTokenCooldown(unsigned gf) { expiredTokenCooldownGf_ = gf; }
    /// Use one categorical draw per interval for both training and play.
    void setSingleDecision(bool enabled) { singleDecision_ = enabled; }
    /// Training mode (reinforcement learning): instead of the runtime decoding, sample up to
    /// MaxBuildsPerDecision classes per decision from softmax(scores) over the allowed classes incl.
    /// "build nothing" (stopping at it), and report every draw to `listener`.
    /// See DecisionRecord.h for the meaning of `policyTemperature`.
    void setSampling(bool sampling, DecisionListener listener, float policyTemperature = 0.f)
    {
        sampling_ = sampling;
        listener_ = std::move(listener);
        policyTemperature_ = policyTemperature;
    }

    /// Make a new decision if a decision interval starts at `gf` and drop expired tokens. `isAllowed`
    /// masks types that must not be chosen now (they are skipped in the ranking). Returns the newly
    /// granted types (empty most of the time).
    /// `isFeasible` (optional, may be expensive) is asked only for the types about to be granted, in
    /// ranking order: an infeasible type is skipped without using up a build draw, so the slot goes to the
    /// next-ranked type. At most MaxFeasibilityChecks per decision in ranked mode.
    /// In single-decision mode, an infeasible sampled action grants no token.
    std::vector<BuildingType> update(const GameWorld& world, unsigned char playerId, unsigned gf,
                                     const std::function<bool(BuildingType)>& isAllowed,
                                     const std::function<bool(BuildingType)>& isFeasible = {});
    static constexpr unsigned MaxFeasibilityChecks = 12;
    /// Grant a token outside the model's decision (rule-based guards).
    void grant(BuildingType type, unsigned gf);
    /// Training mode only: report a type granted by a rule-based guard to the listener as a teacher
    /// decision (DecisionRecord::teacher), with the observation and action mask of a regular decision.
    void reportTeacher(const GameWorld& world, unsigned char playerId, unsigned gf, BuildingType type,
                       const std::function<bool(BuildingType)>& isAllowed);

    /// Is there an unspent token for this type?
    bool hasToken(BuildingType type) const;
    /// The military type of the oldest unspent military token, if any.
    helpers::OptionalEnum<BuildingType> militaryToken() const;
    /// A building site of `type` was ordered: spend its token (for a military type whose token was
    /// for another military type, e.g. after the host upgraded the size, spend that one).
    void spend(BuildingType type);

    /// A building site ordered with a token was rejected by the game (e.g. another military building
    /// nearby): give the token back, so the decision isn't lost.
    void refund(BuildingType type, unsigned gf);

    /// Statistics: per type, tokens granted / spent (net of refunds) / refunded.
    const helpers::EnumArray<unsigned, BuildingType>& granted() const { return granted_; }
    const helpers::EnumArray<unsigned, BuildingType>& spent() const { return spent_; }
    const helpers::EnumArray<unsigned, BuildingType>& refunded() const { return refunded_; }
    /// Statistics: per type, how often the type was skipped as infeasible.
    const helpers::EnumArray<unsigned, BuildingType>& infeasible() const { return infeasible_; }
    /// Statistics: per type, tokens that expired unspent.
    const helpers::EnumArray<unsigned, BuildingType>& expired() const { return expired_; }

private:
    struct Token
    {
        BuildingType type;
        unsigned expiresGf;
    };

    BuildOrderModel model_;
    const BuildHistory* buildHistory_ = nullptr;
    float temperature_ = 0.f;
    bool sampling_ = false;
    bool singleDecision_ = false;
    float policyTemperature_ = 0.f;
    DecisionListener listener_;
    unsigned decisionIntervalGf_ = BuildOrderDecisionIntervalGf;
    std::vector<Token> tokens_;
    unsigned expiredTokenCooldownGf_ = DefaultExpiredTokenCooldownGf;
    helpers::EnumArray<unsigned, BuildingType> maskedUntilGf_{};
    helpers::EnumArray<unsigned, BuildingType> expired_{};
    helpers::EnumArray<unsigned, BuildingType> infeasible_{};
    helpers::EnumArray<unsigned, BuildingType> granted_{};
    helpers::EnumArray<unsigned, BuildingType> spent_{};
    helpers::EnumArray<unsigned, BuildingType> refunded_{};
};

} // namespace beowulf
