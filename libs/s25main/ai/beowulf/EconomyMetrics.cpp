// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/EconomyMetrics.h"

#include "GamePlayer.h"
#include "BuildingRegister.h"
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

unsigned CountTerritoryResources(const GameWorldBase& world, unsigned playerId)
{
    const auto owner = static_cast<uint8_t>(playerId + 1);
    unsigned amount = 0;
    RTTR_FOREACH_PT(MapPoint, world.GetSize())
    {
        const MapNode& node = world.GetNode(pt);
        if(node.owner != owner)
            continue;
        switch(node.resources.getType())
        {
            case ResourceType::Iron:
            case ResourceType::Gold:
            case ResourceType::Coal:
            case ResourceType::Granite: amount += node.resources.getAmount(); break;
            default: break;
        }
    }
    return amount;
}
} // namespace

const std::array<const char*, NumEconomyMetrics>& GetEconomyMetricNames()
{
    static const std::array<const char*, NumEconomyMetrics> names = {
      "country",       "produced_wood", "produced_boards", "produced_stones",     "produced_food",
      "produced_beer", "mined_coal",    "mined_iron_ore",  "mined_gold_ore",      "produced_iron",
      "produced_coins", "produced_weapons", "military",    "productivity",        "open_building_sites",
      "territory_resources"};
    return names;
}

EconomyMetricsTracker::EconomyMetricsTracker(unsigned numPlayers) : players_(numPlayers) {}

void EconomyMetricsTracker::Update(const GameWorldBase& world)
{
    for(unsigned playerId = 0; playerId < players_.size(); ++playerId)
    {
        PlayerState& state = players_[playerId];
        const GamePlayer::Statistic& stat = world.GetPlayer(playerId).GetStatistic(StatisticTime::T15Minutes);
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
    const GamePlayer& player = world.GetPlayer(playerId);
    const PlayerState& state = players_.at(playerId);
    std::vector<float> result(NumEconomyMetrics, 0.f);
    for(unsigned m = 0; m < NumEconomyMetrics; ++m)
    {
        if(MerchandiseIndex[m] >= 0)
            result[m] = static_cast<float>(state.totals[MerchandiseIndex[m]]);
    }
    const auto set = [&result](EconomyMetric m, unsigned value) {
        result[static_cast<unsigned>(m)] = static_cast<float>(value);
    };
    set(EconomyMetric::Country, player.GetStatisticCurrentValue(StatisticType::Country));
    set(EconomyMetric::Military, player.GetStatisticCurrentValue(StatisticType::Military));
    set(EconomyMetric::Productivity, player.GetStatisticCurrentValue(StatisticType::Productivity));
    set(EconomyMetric::OpenBuildingSites,
        static_cast<unsigned>(player.GetBuildingRegister().GetBuildingSites().size()));
    set(EconomyMetric::TerritoryResources, CountTerritoryResources(world, playerId));
    return result;
}

} // namespace beowulf
