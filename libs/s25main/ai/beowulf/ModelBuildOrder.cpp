// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/ModelBuildOrder.h"
#include "ai/beowulf/GameObserver.h"
#include "ai/random.h"
#include "notifications/ArmoryDiagnostics.h"
#include "notifications/SupplyProducerNote.h"
#include "world/GameWorld.h"
#include "gameData/BuildingProperties.h"
#include <algorithm>
#include <cmath>
#include <random>

namespace beowulf {

std::vector<BuildingType> ModelBuildOrder::update(const GameWorld& world, unsigned char playerId, unsigned gf,
                                                  const std::function<bool(BuildingType)>& isAllowed,
                                                  const std::function<bool(BuildingType)>& isFeasible)
{
    for(const Token& t : tokens_)
    {
        if(t.expiresGf <= gf)
        {
            ++expired_[t.type];
            if(t.type == BuildingType::Armory)
                world.getNotifications().publish(ArmoryJobNote{"permit_expired", playerId, MapPoint::invalid()});
            else if(isMiningSupplyProducer(t.type))
                world.getNotifications().publish(MiningOrderNote{"permit_expired", playerId, t.type});
            if(expiredTokenCooldownGf_)
                maskedUntilGf_[t.type] = gf + expiredTokenCooldownGf_;
        }
    }
    tokens_.erase(std::remove_if(tokens_.begin(), tokens_.end(), [gf](const Token& t) { return t.expiresGf <= gf; }),
                  tokens_.end());
    std::vector<BuildingType> newTypes;
    if(gf % decisionIntervalGf_ != 0 || !model_.isLoaded())
        return newTypes;

    GameObserver observer(world, playerId, gf, model_.getFeatureVersion());
    observer.setBuildHistory(buildHistory_);
    Observation obs = observer.observeBuildOrder();
    const std::vector<float> scores = model_.score(obs);
    if(scores.empty())
        return newTypes;

    auto& rng = AI::getRandomGenerator();
    if(sampling_ || singleDecision_)
    {
        // Sample over the allowed classes, including noOp.
        std::vector<float> mask(scores.size(), 0.f);
        for(unsigned i = 0; i < scores.size(); ++i)
        {
            if(i == BuildOrderNoOpIndex)
                mask[i] = 1.f;
            else
            {
                const auto type = static_cast<BuildingType>(i);
                if(BuildingProperties::isValid(type) && isAllowed(type) && maskedUntilGf_[type] <= gf
                   && (!singleDecision_ || !hasToken(type)))
                    mask[i] = 1.f;
            }
        }
        // Factorized: build with the unmasked build probability (as at runtime), type from the tempered
        // softmax over the allowed types, each type at most once per decision.
        const bool factorized = !singleDecision_ && policyTemperature_ > 0.f;
        const float buildProbability = factorized ? model_.buildProbability(scores) : 0.f;
        // Same as BuildOrderModel::buildProbability, in double for the recorded log-probability.
        const double logNoOp = factorized ? maskedLogSoftmax(scores, {}, static_cast<int>(BuildOrderNoOpIndex)) : 0.;
        const double logBuild = std::log(std::max(-std::expm1(logNoOp), 1e-30));
        const unsigned draws = singleDecision_ ? 1 : MaxBuildsPerDecision;
        for(unsigned draw = 0; draw < draws; ++draw)
        {
            int action;
            double logProb;
            if(factorized)
            {
                std::vector<float> typeMask = mask;
                typeMask[BuildOrderNoOpIndex] = 0.f;
                const bool anyType = std::any_of(typeMask.begin(), typeMask.end(), [](float m) { return m > 0.5f; });
                if(!anyType || std::uniform_real_distribution<float>(0.f, 1.f)(rng) >= buildProbability)
                {
                    action = static_cast<int>(BuildOrderNoOpIndex);
                    logProb = anyType ? logNoOp : 0.;
                } else
                {
                    action = sampleMaskedSoftmax(scores, typeMask, rng, policyTemperature_);
                    logProb = logBuild + maskedLogSoftmax(scores, typeMask, action, policyTemperature_);
                }
            } else
            {
                action = sampleMaskedSoftmax(scores, mask, rng);
                logProb = listener_ ? maskedLogSoftmax(scores, mask, action) : 0.;
            }
            if(listener_)
            {
                DecisionRecord record;
                record.kind = DecisionRecord::Kind::BuildOrder;
                record.gf = gf;
                record.observation = obs;
                record.actionMask = mask;
                record.action = action;
                record.logProb = logProb;
                listener_(std::move(record));
            }
            if(action < 0 || static_cast<unsigned>(action) == BuildOrderNoOpIndex)
                break;
            const auto type = static_cast<BuildingType>(action);
            if(singleDecision_ && isFeasible && !isFeasible(type))
            {
                ++infeasible_[type];
                break;
            }
            newTypes.push_back(type);
            grant(type, gf);
            if(factorized)
                mask[static_cast<unsigned>(action)] = 0.f;
        }
        return newTypes;
    }
    const float buildProbability = model_.buildProbability(scores);
    if(std::uniform_real_distribution<float>(0.f, 1.f)(rng) >= buildProbability)
        return newTypes;

    std::vector<BuildingType> ranked;
    for(const BuildingType type : model_.rankBuildingTypes(scores))
    {
        if(BuildingProperties::isValid(type) && isAllowed(type) && maskedUntilGf_[type] <= gf)
            ranked.push_back(type);
    }
    if(temperature_ > 0.f && !ranked.empty())
    {
        // Exploration (e.g. for AWR training data): sample the first type from softmax(scores / T);
        // the rest keeps its order.
        std::vector<double> weights;
        weights.reserve(ranked.size());
        const float best = scores[static_cast<unsigned>(ranked.front())];
        for(const BuildingType type : ranked)
            weights.push_back(std::exp((scores[static_cast<unsigned>(type)] - best) / temperature_));
        const auto idx = std::discrete_distribution<size_t>(weights.begin(), weights.end())(rng);
        std::rotate(ranked.begin(), ranked.begin() + idx, ranked.begin() + idx + 1);
    }

    unsigned feasibilityChecks = 0;
    for(const BuildingType type : ranked)
    {
        if(newTypes.size() >= MaxBuildsPerDecision)
            break;
        if(isFeasible)
        {
            if(feasibilityChecks++ >= MaxFeasibilityChecks)
                break;
            if(!isFeasible(type))
            {
                ++infeasible_[type];
                continue;
            }
        }
        // Every type beyond the first re-draws the build decision, so a burst's length follows the
        // model's calibrated build probability.
        if(!newTypes.empty() && std::uniform_real_distribution<float>(0.f, 1.f)(rng) >= buildProbability)
            break;
        newTypes.push_back(type);
        grant(type, gf);
    }
    return newTypes;
}

void ModelBuildOrder::reportTeacher(const GameWorld& world, unsigned char playerId, unsigned gf, BuildingType type,
                                    const std::function<bool(BuildingType)>& isAllowed)
{
    if(!listener_ || !model_.isLoaded())
        return;
    GameObserver observer(world, playerId, gf, model_.getFeatureVersion());
    observer.setBuildHistory(buildHistory_);
    DecisionRecord record;
    record.kind = DecisionRecord::Kind::BuildOrder;
    record.gf = gf;
    record.observation = observer.observeBuildOrder();
    record.actionMask.assign(BuildOrderNoOpIndex + 1, 0.f);
    record.actionMask[BuildOrderNoOpIndex] = 1.f;
    for(unsigned i = 0; i < BuildOrderNoOpIndex; ++i)
    {
        const auto t = static_cast<BuildingType>(i);
        if(BuildingProperties::isValid(t) && isAllowed(t) && maskedUntilGf_[t] <= gf)
            record.actionMask[i] = 1.f;
    }
    record.actionMask[static_cast<unsigned>(type)] = 1.f;
    record.action = static_cast<int>(type);
    record.teacher = true;
    listener_(std::move(record));
}

void ModelBuildOrder::grant(BuildingType type, unsigned gf)
{
    tokens_.push_back({type, gf + TokenLifetimeGf});
    ++granted_[type];
}

void ModelBuildOrder::refund(BuildingType type, unsigned gf)
{
    // Half the lifetime, so a type that keeps failing doesn't keep being retried.
    tokens_.push_back({type, gf + TokenLifetimeGf / 2});
    if(spent_[type] > 0)
        --spent_[type];
    ++refunded_[type];
}

bool ModelBuildOrder::hasToken(BuildingType type) const
{
    return std::any_of(tokens_.begin(), tokens_.end(), [type](const Token& t) { return t.type == type; });
}

helpers::OptionalEnum<BuildingType> ModelBuildOrder::militaryToken() const
{
    const auto it = std::find_if(tokens_.begin(), tokens_.end(),
                                 [](const Token& t) { return BuildingProperties::isMilitary(t.type); });
    if(it == tokens_.end())
        return std::nullopt;
    return it->type;
}

void ModelBuildOrder::spend(BuildingType type)
{
    auto it = std::find_if(tokens_.begin(), tokens_.end(), [type](const Token& t) { return t.type == type; });
    if(it == tokens_.end() && BuildingProperties::isMilitary(type))
        it = std::find_if(tokens_.begin(), tokens_.end(),
                          [](const Token& t) { return BuildingProperties::isMilitary(t.type); });
    if(it == tokens_.end())
        return;
    ++spent_[it->type];
    tokens_.erase(it);
}

} // namespace beowulf
