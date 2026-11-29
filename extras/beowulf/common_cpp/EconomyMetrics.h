// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "gameTypes/StatisticTypes.h"

#include <array>
#include <string>
#include <vector>

class GameWorldBase;

namespace beowulf {

/// Economic metrics per player used to rate how well a player develops (AWR training targets and
/// benchmarks, see README.md). Order is fixed and mirrored by
/// extras/beowulf/common/metrics.py.
///
/// Deliberately not included: produced water (too easy to produce), produced tools (too many
/// tools just waste resources) and boats.
enum class EconomyMetric : unsigned
{
    Country,           ///< territory size (level)
    ProducedWood,      ///< cumulative
    ProducedBoards,    ///< cumulative
    ProducedStones,    ///< cumulative
    ProducedFood,      ///< fish, bread and meat (cumulative)
    ProducedBeer,      ///< cumulative
    MinedCoal,         ///< cumulative
    MinedIronOre,      ///< cumulative
    MinedGoldOre,      ///< cumulative
    ProducedIron,      ///< cumulative
    ProducedCoins,     ///< cumulative
    ProducedWeapons,   ///< swords and shields (cumulative)
    Military,          ///< weighted soldier count (level)
    Productivity,      ///< average productivity in percent (level)
    OpenBuildingSites, ///< level
    TerritoryResources ///< weighted remaining iron/gold/coal/granite amount in the territory
                       ///< (gold x2.0, iron/coal x1.0, granite x0.5; level)
};
constexpr unsigned NumEconomyMetrics = static_cast<unsigned>(EconomyMetric::TerritoryResources) + 1;

/// snake_case names of all metrics in EconomyMetric order (for JSON/npz metadata).
const std::array<const char*, NumEconomyMetrics>& getEconomyMetricNames();

/// Default per-metric weight for computeWeightedPotential (see AGENTS.md -> Chapter 2 "Return and
/// advantage"). Mirrors `common/metrics.py`'s `DEFAULT_METRIC_WEIGHTS`: everything is 1.0 except
/// produced_wood (0, weaker signal than boards/stones), open_building_sites (-1, a backlog
/// penalty) and territory_resources (0.2, a state rather than a yield).
const std::array<float, NumEconomyMetrics>& getDefaultEconomyMetricWeights();

/// Weighted sum of 'metrics' (as returned by EconomyMetricsTracker::Get) using 'weights' (defaults
/// to getDefaultEconomyMetricWeights()). This is `phi` from the Chapter 2/3 potential-based reward
/// shaping (`gamma * phi(s') - phi(s)`); unlike the AWR training pipeline (which log1p's cumulative
/// metrics and z-normalizes them per exact GF using statistics fit from a reference dataset), this
/// is a cheap, dataset-free approximation meant for in-process reward shaping (extras/s25py), not a
/// drop-in replacement for common/returns.py's offline computation.
float computeWeightedPotential(const std::vector<float>& metrics,
                               const std::array<float, NumEconomyMetrics>& weights = getDefaultEconomyMetricWeights());

/// @brief Collects EconomyMetric values for all players.
///
/// The game only keeps per-step production counts (reset every statistic step, i.e. every 30 s of
/// game time), so the tracker accumulates them into running totals. Update() must therefore be
/// called at least once per statistic step, e.g. every decision interval.
class EconomyMetricsTracker
{
public:
    explicit EconomyMetricsTracker(unsigned numPlayers);

    /// Accumulate the production of all statistic steps finished since the last call.
    void Update(const GameWorldBase& world);

    /// Current metric values of 'playerId' in EconomyMetric order. Call Update() first.
    std::vector<float> Get(const GameWorldBase& world, unsigned playerId) const;

private:
    struct PlayerState
    {
        bool initialized = false;
        unsigned lastStatIndex = 0;
        std::array<unsigned, NUM_STAT_MERCHANDISE_TYPES> totals{};
    };
    std::vector<PlayerState> players_;
};

} // namespace beowulf
