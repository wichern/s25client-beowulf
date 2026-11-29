// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "EconomyMetrics.h"

#include "BuildingRegister.h"
#include "GamePlayer.h"
#include "RTTR_Assert.h"
#include "RttrForeachPt.h"
#include "world/GameWorldBase.h"
#include "gameTypes/Resource.h"

namespace beowulf {

namespace {
    /// Index into GamePlayer::Statistic::merchandiseData (see GamePlayer::IncreaseMerchandiseStatistic)
    /// per metric, or -1 for metrics that are not production counts.
    constexpr std::array<int, NumEconomyMetrics> MerchandiseIndex = {
      -1, // Country
      0,  // ProducedWood
      1,  // ProducedBoards
      2,  // ProducedStones
      3,  // ProducedFood
      5,  // ProducedBeer
      6,  // MinedCoal
      7,  // MinedIronOre
      8,  // MinedGoldOre
      9,  // ProducedIron
      10, // ProducedCoins
      12, // ProducedWeapons
      -1, // Military
      -1, // Productivity
      -1, // OpenBuildingSites
      -1, // TerritoryResources
    };

    /// Gold is the scarcest/most valuable raw resource (coins -> recruiting/upgrading soldiers),
    /// granite is comparatively abundant and only used for building, so it is weighted down.
    constexpr float GoldWeight = 2.0f;
    constexpr float IronWeight = 1.0f;
    constexpr float CoalWeight = 1.0f;
    constexpr float GraniteWeight = 0.5f;

    float countTerritoryResources(const GameWorldBase& world, unsigned playerId)
    {
        const auto owner = static_cast<uint8_t>(playerId + 1);
        float amount = 0.f;
        RTTR_FOREACH_PT(MapPoint, world.getSize())
        {
            const MapNode& node = world.getNode(pt);
            if(node.owner != owner)
                continue;
            const auto resAmount = static_cast<float>(node.resources.getAmount());
            switch(node.resources.getType())
            {
                case ResourceType::Iron: amount += IronWeight * resAmount; break;
                case ResourceType::Gold: amount += GoldWeight * resAmount; break;
                case ResourceType::Coal: amount += CoalWeight * resAmount; break;
                case ResourceType::Granite: amount += GraniteWeight * resAmount; break;
                default: break;
            }
        }
        return amount;
    }
} // namespace

const std::array<const char*, NumEconomyMetrics>& getEconomyMetricNames()
{
    static const std::array<const char*, NumEconomyMetrics> names = {
      "country",    "produced_wood",  "produced_boards",     "produced_stones",    "produced_food",  "produced_beer",
      "mined_coal", "mined_iron_ore", "mined_gold_ore",      "produced_iron",      "produced_coins", "produced_weapons",
      "military",   "productivity",   "open_building_sites", "territory_resources"};
    return names;
}

const std::array<float, NumEconomyMetrics>& getDefaultEconomyMetricWeights()
{
    static const std::array<float, NumEconomyMetrics> weights = [] {
        std::array<float, NumEconomyMetrics> w;
        w.fill(1.f);
        w[static_cast<unsigned>(EconomyMetric::ProducedWood)] = 0.f;
        w[static_cast<unsigned>(EconomyMetric::OpenBuildingSites)] = -1.f;
        w[static_cast<unsigned>(EconomyMetric::TerritoryResources)] = 0.2f;
        return w;
    }();
    return weights;
}

float computeWeightedPotential(const std::vector<float>& metrics, const std::array<float, NumEconomyMetrics>& weights)
{
    RTTR_Assert(metrics.size() == NumEconomyMetrics);
    float phi = 0.f;
    for(unsigned m = 0; m < NumEconomyMetrics && m < metrics.size(); ++m)
        phi += weights[m] * metrics[m];
    return phi;
}

EconomyMetricsTracker::EconomyMetricsTracker(unsigned numPlayers) : players_(numPlayers) {}

void EconomyMetricsTracker::Update(const GameWorldBase& world)
{
    for(unsigned playerId = 0; playerId < players_.size(); ++playerId)
    {
        PlayerState& state = players_[playerId];
        const GamePlayer::Statistic& stat = world.getPlayer(playerId).getStatistic(StatisticTime::T15Minutes);
        if(!state.initialized)
        {
            state.initialized = true;
            state.lastStatIndex = stat.currentIndex;
            continue;
        }
        // Each statistic step advances currentIndex by one and writes that step's production there.
        const unsigned numNewSteps = (stat.currentIndex + NUM_STAT_STEPS - state.lastStatIndex) % NUM_STAT_STEPS;
        for(unsigned step = 1; step <= numNewSteps; ++step)
        {
            const unsigned slot = (state.lastStatIndex + step) % NUM_STAT_STEPS;
            for(unsigned i = 0; i < NUM_STAT_MERCHANDISE_TYPES; ++i)
                state.totals[i] += stat.merchandiseData[i][slot];
        }
        state.lastStatIndex = stat.currentIndex;
    }
}

std::vector<float> EconomyMetricsTracker::Get(const GameWorldBase& world, unsigned playerId) const
{
    const GamePlayer& player = world.getPlayer(playerId);
    const PlayerState& state = players_.at(playerId);
    std::vector<float> result(NumEconomyMetrics, 0.f);
    for(unsigned m = 0; m < NumEconomyMetrics; ++m)
    {
        if(MerchandiseIndex[m] >= 0)
            result[m] = static_cast<float>(state.totals[MerchandiseIndex[m]]);
    }
    const auto set = [&result](EconomyMetric m, float value) { result[static_cast<unsigned>(m)] = value; };
    set(EconomyMetric::Country, static_cast<float>(player.getStatisticCurrentValue(StatisticType::Country)));
    set(EconomyMetric::Military, static_cast<float>(player.getStatisticCurrentValue(StatisticType::Military)));
    set(EconomyMetric::Productivity, static_cast<float>(player.getStatisticCurrentValue(StatisticType::Productivity)));
    set(EconomyMetric::OpenBuildingSites, static_cast<float>(player.getBuildingRegister().getBuildingSites().size()));
    set(EconomyMetric::TerritoryResources, countTerritoryResources(world, playerId));
    return result;
}

} // namespace beowulf
