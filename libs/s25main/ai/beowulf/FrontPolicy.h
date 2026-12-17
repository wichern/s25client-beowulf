// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "gameTypes/BuildingType.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <numeric>

namespace beowulf {

/// Scores actions on a common scale. The nine action inputs are integers in [-10, 10].
struct FrontPolicy
{
    enum Action : unsigned
    {
        Attack,
        Reinforce,
        Catapult,
        Wait,
        Count
    };
    using Features = std::array<int, 9>;
    std::array<Features, Count> weights{};

    // BWFR2 adds an integer logistic regression score for each source after dispatch.
    // Bias, lone soldier, remaining HP, orders, warehouse reserves, other visible enemies,
    // nearest other enemy proximity, distance to target, under attack. These are unscaled.
    using RiskFeatures = std::array<int, 9>;
    RiskFeatures riskWeights{};
    int riskLimit = 0;
    unsigned holdFrames = 0;
    bool useRisk = false;

    // BWFR3 predicts the incremental outcome of attacking now versus waiting.
    // Bias, dispatch count, HP margin, defending HP, distance, high ranks, public coin gap,
    // worst source risk, warehouse, radius, other visible targets, exposed economy, strategic value.
    // BWFR4 appends one visible count per BuildingType and zeros the legacy strategic weight.
    static constexpr unsigned legacySize = 13;
    static constexpr unsigned types = static_cast<unsigned>(maxEnumValue(BuildingType{})) + 1;
    using ValueFeatures = std::array<int, legacySize + types>;
    // BWFR5 scores the five feasible alternatives together, without legacy weights.
    enum JointAction : unsigned
    {
        Full,
        Partial,
        Transfer,
        Build,
        Pause,
        JointCount
    };
    static constexpr unsigned jointSize = legacySize + types + 9 + 4;
    // BWFR7 adds recent throughput, available reserves and public relative strength.
    using EconomyFeatures = std::array<int, 10>;
    static constexpr unsigned economySize = jointSize + EconomyFeatures{}.size();
    // BWFR8 estimates the opportunity cost of an extra construction order.
    using ConstructionFeatures = std::array<int, 8>;
    using JointFeatures = std::array<int, economySize + ConstructionFeatures{}.size()>;
    // BWFR9: conditional finish policy learned from complete games.
    bool useFinish = false;
    int finishBonus = 0;
    bool concentrate = false, conserve = false;
    // BWFR10: deposit budget in five-minute periods, coin cap and surplus control.
    unsigned reservePeriods = 0, coinCap = 0, mineLimit = 0;
    bool limitSurplus = false;
    // BWFR11 reserves matched inputs for future smelting. Zero start disables it.
    unsigned jointStart = 0, pairReserve = 0, sampleWindow = 0;
    bool protectCoal = false;
    struct JointBudget
    {
        bool pauseIron, pauseMint, pace;
    };
    JointBudget budget(unsigned coal, unsigned ore, unsigned recentIron, unsigned recentCoins, bool underPressure) const
    {
        const auto pairs = std::min(coal, ore);
        if(!pairs || pairs > pairReserve)
            return {false, false, false};
        // Recover faster when behind. Excess coal is available to other consumers.
        const unsigned allowance = (pairs + 15) / 16 + unsigned(underPressure);
        return {recentIron >= allowance, protectCoal && coal <= 2 * pairs && recentCoins >= allowance,
                reservePeriods != 0};
    }
    // BWFR12. Zero cost disables reranking, zero reserve disables proactive orders.
    unsigned expansionCost = 0, replacementReserve = 0, minDeposit = 0;
    static unsigned depositValue(unsigned amount, unsigned stock, bool coal)
    {
        return amount * (stock < (coal ? 40u : 20u) ? 2 : 1);
    }
    bool wantsReplacement(unsigned remaining) const { return replacementReserve && remaining <= replacementReserve; }
    // BWFR13. Reserves count usable input pairs and stored iron.
    unsigned shortage = 0, minRank = 0, stoneFloor = 0, maxLandLoss = 0;
    bool allowNeutralEdge = false;
    bool scarce(unsigned coal, unsigned ore, unsigned iron, bool wasScarce) const
    {
        return shortage && std::min(coal, ore) + iron <= shortage + (wasScarce ? 5u : 0u);
    }
    bool useConstruction = false;
    static bool pauseExtraction(unsigned remaining, unsigned recent, unsigned periods)
    {
        return periods && remaining && recent >= (remaining + periods - 1) / periods;
    }
    bool useEconomy = false;
    unsigned inputSize() const
    {
        return useConstruction ? JointFeatures{}.size() : (useEconomy ? economySize : jointSize);
    }
    std::array<JointFeatures, JointCount> jointWeights{};
    bool unified = false;
    bool multiTarget = false;
    bool sampleMultipleOnly = false;

    static bool stalled(unsigned own, unsigned enemy, unsigned previousEnemy, bool ahead)
    {
        return enemy && own > enemy && ahead && enemy >= previousEnemy;
    }

    // Compare each action to waiting at that target. The waiting action is shared.
    std::int64_t advantage(const JointFeatures& x, JointAction action, int bonus = 0, int buildBonus = 0) const
    {
        const auto score = [&](JointAction a) {
            return std::inner_product(x.begin(), x.end(), jointWeights[a].begin(), std::int64_t{0})
                   + ((a == Full || a == Partial) ? bonus : 0) + (a == Build ? buildBonus : 0);
        };
        return score(action) - score(Pause);
    }

    JointAction chooseJoint(const JointFeatures& x, unsigned mask, int bonus = 0, int buildBonus = 0) const
    {
        const auto score = [&](JointAction a) {
            return std::inner_product(x.begin(), x.end(), jointWeights[a].begin(), std::int64_t{0})
                   + ((a == Full || a == Partial) ? bonus : 0) + (a == Build ? buildBonus : 0);
        };
        auto best = Pause;
        for(auto action : {Full, Partial, Transfer, Build})
            if((mask & (1u << action)) && score(action) > score(best))
                best = action;
        return best;
    }

    ValueFeatures valueWeights{};
    int threshold = 0;
    bool useValue = false;
    static constexpr unsigned WaitFrames = 500;

    int value(const ValueFeatures& x) const { return std::inner_product(x.begin(), x.end(), valueWeights.begin(), 0); }

    static int importance(BuildingType type)
    {
        switch(type)
        {
            case BuildingType::Headquarters: return 10;
            case BuildingType::HarborBuilding:
            case BuildingType::Storehouse: return 5;
            case BuildingType::Armory:
            case BuildingType::Ironsmelter:
            case BuildingType::Mint: return 4;
            case BuildingType::GoldMine:
            case BuildingType::IronMine:
            case BuildingType::CoalMine:
            case BuildingType::Catapult: return 3;
            case BuildingType::Sawmill:
            case BuildingType::Brewery:
            case BuildingType::Metalworks: return 2;
            default: return 0;
        }
    }

    bool exposed(const RiskFeatures& x) const
    {
        return useRisk && std::inner_product(x.begin(), x.end(), riskWeights.begin(), 0) >= riskLimit;
    }

    Action choose(const Features& features, const std::array<bool, Count>& allowed) const
    {
        const auto score = [&](Action action) {
            return std::inner_product(features.begin(), features.end(), weights[action].begin(), 0);
        };
        Action best = Wait;
        for(Action action : {Attack, Reinforce, Catapult})
            if(allowed[action] && score(action) > score(best))
                best = action;
        return best;
    }
};

} // namespace beowulf
