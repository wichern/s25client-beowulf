// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/ModelAttack.h"
#include "ai/AIInterface.h"
#include "ai/beowulf/GameObserver.h"
#include "ai/random.h"
#include "buildings/nobBaseWarehouse.h"
#include "buildings/nobMilitary.h"
#include "helpers/containerUtils.h"
#include "world/GameWorld.h"
#include "gameData/MilitaryConsts.h"
#include <algorithm>
#include <limits>

namespace beowulf {

namespace {
    /// Soldier strength normalization: about ten soldiers of medium rank.
    constexpr float StrengthScale = 50.f;
    constexpr float CountScale = 10.f;

    void defenders(const nobBaseMilitary& target, unsigned& count, unsigned& strength)
    {
        count = strength = 0;
        if(target.getGOT() == GO_Type::NobMilitary)
        {
            const auto& mil = static_cast<const nobMilitary&>(target);
            count = mil.getNumTroops();
            strength = mil.getSoldiersStrength();
        } else if(const auto* warehouse = dynamic_cast<const nobBaseWarehouse*>(&target))
        {
            for(unsigned rank = 0; rank < NUM_SOLDIER_RANKS; ++rank)
            {
                const unsigned n = warehouse->getNumRealFigures(SOLDIER_JOBS[rank]);
                count += n;
                strength += HITPOINTS[rank] * n;
            }
        }
    }
} // namespace

bool ModelAttack::load(const boost::filesystem::path& file)
{
    BuildLocationModel model;
    if(!model.load(file) || model.getCandidateDim() != CandidateDim || model.usesBuildingEmbedding())
        return false;
    model_ = std::move(model);
    return true;
}

std::vector<ModelAttack::Option> ModelAttack::gatherOptions(const GameWorld& world, const AIInterface& aii,
                                                            bool includeBlocked)
{
    // Targets as in AIPlayerJH::tryToAttack, but searched from every own frontier building (AIJH checks a
    // random subset of at most 40) and without its shuffling.
    std::vector<Option> options;
    for(const nobMilitary* milBld : aii.getMilitaryBuildings())
    {
        if(milBld->getFrontierDistance() == FrontierDistance::Far)
            continue;
        const MapPoint src = milBld->getPos();
        for(const nobBaseMilitary* target : world.lookForMilitaryBuildings(src, 2))
        {
            if(target->getGOT() == GO_Type::NobMilitary && static_cast<const nobMilitary*>(target)->isNewBuilt())
                continue;
            const MapPoint dest = target->getPos();
            const unsigned distance = world.calcDistance(src, dest);
            if(distance >= BASE_ATTACKING_DISTANCE || !aii.isPlayerAttackable(target->getPlayer())
               || !aii.isVisible(dest))
                continue;
            const auto it =
              std::find_if(options.begin(), options.end(), [target](const Option& o) { return o.target == target; });
            if(it != options.end())
            {
                it->distance = std::min(it->distance, distance);
                continue;
            }
            Option opt;
            opt.target = target;
            opt.pos = dest;
            opt.distance = distance;
            options.push_back(opt);
        }
    }

    std::vector<Option> allowed;
    for(Option& opt : options)
    {
        for(const nobBaseMilitary* own : world.lookForMilitaryBuildings(opt.pos, 2))
        {
            if(own->getPlayer() != aii.getPlayerId() || own->getGOT() != GO_Type::NobMilitary)
                continue;
            const auto& myMil = static_cast<const nobMilitary&>(*own);
            if(myMil.isUnderAttack())
                continue;
            unsigned newAttackers;
            opt.attackersStrength += myMil.getSoldiersStrengthForAttack(opt.pos, newAttackers);
            opt.attackers += newAttackers;
        }
        if(!includeBlocked && opt.attackers == 0)
            continue;
        defenders(*opt.target, opt.defenders, opt.defendersStrength);
        const bool isMilitary = opt.target->getGOT() == GO_Type::NobMilitary;
        // Mask: no attack on an occupied warehouse with less strength than its defenders.
        if(!includeBlocked && !isMilitary && opt.defenders > 0 && opt.attackersStrength <= opt.defendersStrength)
            continue;
        // AIJH (level Hard) attacks a military building only with more strength than its troops.
        opt.worthwhile = opt.attackers
                         && (isMilitary ? opt.defenders > 0 && opt.attackersStrength > opt.defendersStrength :
                                          !opt.defenders || opt.attackersStrength > opt.defendersStrength);
        allowed.push_back(opt);
    }
    std::stable_sort(allowed.begin(), allowed.end(),
                     [](const Option& a, const Option& b) { return a.distance < b.distance; });
    if(allowed.size() > MaxTargets)
        allowed.resize(MaxTargets);
    return allowed;
}

std::vector<float> ModelAttack::candidateFeatures(const GameWorld& world, const AIInterface& aii, const Option& opt)
{
    std::vector<float> f(CandidateDim, 0.f);
    const GO_Type got = opt.target->getGOT();
    const bool isMilitary = got == GO_Type::NobMilitary;
    f[1] = isMilitary ? 1.f : 0.f;
    f[2] = got == GO_Type::NobHq ? 1.f : 0.f;
    f[3] = got == GO_Type::NobHarborbuilding ? 1.f : 0.f;
    f[4] = (!isMilitary && got != GO_Type::NobHq && got != GO_Type::NobHarborbuilding) ? 1.f : 0.f;
    if(isMilitary)
    {
        switch(opt.target->getBuildingType())
        {
            case BuildingType::Barracks: f[5] = 1.f; break;
            case BuildingType::Guardhouse: f[6] = 1.f; break;
            case BuildingType::Watchtower: f[7] = 1.f; break;
            case BuildingType::Fortress: f[8] = 1.f; break;
            default: break;
        }
    }
    f[9] = static_cast<float>(opt.defenders) / CountScale;
    f[10] = static_cast<float>(opt.defendersStrength) / StrengthScale;
    f[11] = static_cast<float>(opt.attackers) / CountScale;
    f[12] = static_cast<float>(opt.attackersStrength) / StrengthScale;
    f[13] = static_cast<float>(opt.attackersStrength)
            / static_cast<float>(std::max(1u, opt.attackersStrength + opt.defendersStrength));
    f[14] = opt.defenders == 0 ? 1.f : 0.f;
    f[15] = static_cast<float>(opt.distance) / BASE_ATTACKING_DISTANCE;
    f[16] = opt.target->isUnderAttack() ? 1.f : 0.f;
    f[17] = opt.worthwhile ? 1.f : 0.f;
    f[18] = static_cast<float>(opt.target->getMilitaryRadius()) / 12.f;
    // Enemy military buildings around the target (counter-attack and recapture risk).
    unsigned support = 0;
    for(const nobBaseMilitary* other : world.lookForMilitaryBuildings(opt.pos, 2))
    {
        if(other != opt.target && other->getPlayer() == opt.target->getPlayer()
           && world.calcDistance(other->getPos(), opt.pos) < BASE_ATTACKING_DISTANCE)
            ++support;
    }
    f[19] = static_cast<float>(support) / CountScale;
    (void)aii;
    return f;
}

int ModelAttack::ruleLabel(const std::vector<Option>& options)
{
    // AIJH: an HQ/harbor without soldiers first, otherwise a random target, attacked if worthwhile.
    std::vector<int> worthwhile;
    for(unsigned i = 0; i < options.size(); ++i)
    {
        if(options[i].target->getGOT() != GO_Type::NobMilitary && options[i].defenders == 0)
            return static_cast<int>(i) + 1;
        if(options[i].worthwhile)
            worthwhile.push_back(static_cast<int>(i) + 1);
    }
    if(worthwhile.empty())
        return 0;
    return worthwhile[std::uniform_int_distribution<size_t>(0, worthwhile.size() - 1)(AI::getRandomGenerator())];
}

std::optional<ModelAttack::Option> ModelAttack::decide(const GameWorld& world, const AIInterface& aii, unsigned gf,
                                                       FeatureVersion fallbackVersion)
{
    const std::vector<Option> options = gatherOptions(world, aii);
    if(options.empty())
        return std::nullopt;

    GameObserver observer(world, aii.getPlayerId(), gf,
                          model_.isLoaded() ? model_.getFeatureVersion() : fallbackVersion);
    observer.setBuildHistory(buildHistory_);
    Observation obs;
    obs.global = observer.observeBuildOrder().global;
    obs.numCandidates = static_cast<uint32_t>(options.size() + 1);
    obs.candidateFeatureDim = CandidateDim;
    obs.candidates.assign(CandidateDim, 0.f);
    obs.candidates[0] = 1.f; // wait
    for(const Option& opt : options)
    {
        const std::vector<float> f = candidateFeatures(world, aii, opt);
        obs.candidates.insert(obs.candidates.end(), f.begin(), f.end());
    }

    const int label = ruleLabel(options);
    int action = -1;
    double logProb = 0.;
    if(model_.isLoaded())
    {
        const std::vector<float> scores = model_.score(obs, BuildingType::Barracks);
        if(scores.size() == obs.numCandidates)
        {
            if(sampling_)
            {
                const float temperature = policyTemperature_ > 0.f ? policyTemperature_ : 1.f;
                action = sampleMaskedSoftmax(scores, {}, AI::getRandomGenerator(), temperature);
                logProb = maskedLogSoftmax(scores, {}, action, temperature);
            } else
                action = static_cast<int>(std::max_element(scores.begin(), scores.end()) - scores.begin());
        }
    }

    if(listener_)
    {
        DecisionRecord record;
        record.kind = DecisionRecord::Kind::Attack;
        record.gf = gf;
        record.observation = std::move(obs);
        record.action = action;
        record.logProb = logProb;
        record.teacherAction = label;
        listener_(std::move(record));
    }

    // Without a usable model (label-only recording) the rule decides.
    const int chosen = action >= 0 ? action : label;
    if(chosen <= 0)
        return std::nullopt;
    ++numAttacks_;
    return options[static_cast<size_t>(chosen - 1)];
}

} // namespace beowulf
