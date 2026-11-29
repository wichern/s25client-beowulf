// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/ModelBuildOrder.h"
#include "ai/beowulf/GameObserver.h"
#include "ai/random.h"
#include "gameData/BuildingProperties.h"
#include "world/GameWorld.h"
#include <algorithm>
#include <random>

namespace beowulf {

std::vector<BuildingType> ModelBuildOrder::Update(const GameWorld& world, unsigned char playerId, unsigned gf)
{
    tokens_.erase(std::remove_if(tokens_.begin(), tokens_.end(), [gf](const Token& t) { return t.expiresGf <= gf; }),
                  tokens_.end());
    std::vector<BuildingType> newTypes;
    if(gf % BuildOrderDecisionIntervalGf != 0 || !model_.IsLoaded())
        return newTypes;

    const GameObserver observer(world, playerId, gf);
    const std::vector<float> scores = model_.Score(observer.BuildOrder());
    if(scores.empty())
        return newTypes;

    // Same decoding as Beowulf::TryBuildNext (guards off, temperature 0).
    const float buildProbability = model_.BuildProbability(scores);
    auto& rng = AI::getRandomGenerator();
    if(std::uniform_real_distribution<float>(0.f, 1.f)(rng) >= buildProbability)
        return newTypes;
    for(const BuildingType type : model_.RankBuildingTypes(scores))
    {
        if(newTypes.size() >= MaxBuildsPerDecision)
            break;
        if(!BuildingProperties::IsValid(type))
            continue;
        if(!newTypes.empty() && std::uniform_real_distribution<float>(0.f, 1.f)(rng) >= buildProbability)
            break;
        newTypes.push_back(type);
        tokens_.push_back({type, gf + TokenLifetimeGf});
        ++granted_[type];
    }
    return newTypes;
}

bool ModelBuildOrder::HasToken(BuildingType type) const
{
    return std::any_of(tokens_.begin(), tokens_.end(), [type](const Token& t) { return t.type == type; });
}

helpers::OptionalEnum<BuildingType> ModelBuildOrder::MilitaryToken() const
{
    const auto it = std::find_if(tokens_.begin(), tokens_.end(),
                                 [](const Token& t) { return BuildingProperties::IsMilitary(t.type); });
    if(it == tokens_.end())
        return std::nullopt;
    return it->type;
}

void ModelBuildOrder::Spend(BuildingType type)
{
    auto it = std::find_if(tokens_.begin(), tokens_.end(), [type](const Token& t) { return t.type == type; });
    if(it == tokens_.end() && BuildingProperties::IsMilitary(type))
        it = std::find_if(tokens_.begin(), tokens_.end(),
                          [](const Token& t) { return BuildingProperties::IsMilitary(t.type); });
    if(it == tokens_.end())
        return;
    ++spent_[it->type];
    tokens_.erase(it);
}

} // namespace beowulf
