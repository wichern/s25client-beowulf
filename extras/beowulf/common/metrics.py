"""Mirrors `extras/beowulf/common_cpp/EconomyMetrics.h`'s `EconomyMetric` enum (order and names),
used by `common/returns.py` to turn the per-replay metrics time series into AWR sample weights.

There is no metadata in the exported `.npz` files that names individual metric indices (the
`.json` "metric_names" field has the names, but not which ones are cumulative or what the default
weights should be), so `METRIC_NAMES` below is a 1:1 transcription of the C++ enum order. If
`EconomyMetric` changes, update this file to match -- `GetEconomyMetricNames()` in
`EconomyMetrics.cpp` is the source of truth.
"""
from __future__ import annotations

from typing import Dict, List

# EconomyMetrics.h: enum class EconomyMetric, in order. Must match GetEconomyMetricNames().
METRIC_NAMES: List[str] = [
    "country",
    "produced_wood",
    "produced_boards",
    "produced_stones",
    "produced_food",
    "produced_beer",
    "mined_coal",
    "mined_iron_ore",
    "mined_gold_ore",
    "produced_iron",
    "produced_coins",
    "produced_weapons",
    "military",
    "productivity",
    "open_building_sites",
    "territory_resources",
]

# Running totals (reset only by the tracker's own accumulation, never going down) vs. "level"
# metrics that can go down (territory size, military, productivity, backlog, territory
# resources). Cumulative metrics get log1p(x) before z-normalizing (see common/returns.py) since
# they grow roughly monotonically and span a couple of orders of magnitude over a game.
CUMULATIVE_METRICS = {
    "produced_wood", "produced_boards", "produced_stones", "produced_food", "produced_beer",
    "mined_coal", "mined_iron_ore", "mined_gold_ore", "produced_iron", "produced_coins",
    "produced_weapons",
}

# Default per-metric Phi weights (see AGENTS.md -> Chapter 2). Everything defaults to 1.0 except:
#  - produced_wood: a raw input immediately consumed by sawmills to make boards (the actual
#    building material actually used by builders); weaker signal than produced_boards/
#    produced_stones, so it is excluded from Phi by default.
#  - open_building_sites: a backlog/penalty metric -- more open sites is worse, not better.
#  - territory_resources: a state, not a yield (mining *lowers* it), so a large weight here would
#    penalize mining; kept small so it mostly only matters as a tiebreaker/potential signal.
DEFAULT_METRIC_WEIGHTS: Dict[str, float] = {name: 1.0 for name in METRIC_NAMES}
DEFAULT_METRIC_WEIGHTS["produced_wood"] = 0.0
DEFAULT_METRIC_WEIGHTS["open_building_sites"] = -1.0
DEFAULT_METRIC_WEIGHTS["territory_resources"] = 0.2
