"""Human-readable names for the fixed-order observation vectors produced by
`libs/s25main/ai/beowulf/GameObserver.cpp`.

There is no metadata in the exported `.npz`/`.json` files that names individual features (they
are plain float vectors), so the layouts below mirror `GameObserver.cpp` by hand. If that file's
`Fill*` methods, `helpers::enumRange<...>` order, or the enum definitions in
`libs/s25main/gameTypes/{GoodTypes,JobTypes,BuildingType}.h` change, these lists need updating to
match -- there is intentionally no cleverness here, just a 1:1 transcription so
`sensitivity_analysis.py` can label which raw input index is which.
"""
from __future__ import annotations

from typing import List

# gameTypes/GoodTypes.h: enum class GoodType, 0..Armor (Nothing is excluded by enumRange's
# MaxEnumValue == Armor).
GOOD_TYPES: List[str] = [
    "Beer", "Tongs", "Hammer", "Axe", "Saw", "PickAxe", "Shovel", "Crucible", "RodAndLine",
    "Scythe", "WaterEmpty", "Water", "Cleaver", "Rollingpin", "Bow", "Boat", "Sword", "Iron",
    "Flour", "Fish", "Bread", "ShieldRomans", "Wood", "Boards", "Stones", "ShieldVikings",
    "ShieldAfricans", "Grain", "Coins", "Gold", "IronOre", "Coal", "Meat", "Ham",
    "ShieldJapanese", "Grapes", "Wine", "Skins", "Leather", "Armor",
]

# gameTypes/JobTypes.h: enum class Job, 0..LeatherWorker.
JOB_TYPES: List[str] = [
    "Helper", "Woodcutter", "Fisher", "Forester", "Carpenter", "Stonemason", "Hunter", "Farmer",
    "Miller", "Baker", "Butcher", "Miner", "Brewer", "PigBreeder", "DonkeyBreeder", "IronFounder",
    "Minter", "Metalworker", "Armorer", "Builder", "Planer", "Private", "PrivateFirstClass",
    "Sergeant", "Officer", "General", "Geologist", "Shipwright", "Scout", "PackDonkey",
    "BoatCarrier", "CharBurner", "Winegrower", "Vintner", "TempleServant", "Skinner", "Tanner",
    "LeatherWorker",
]

# gameTypes/BuildingType.h: enum class BuildingType, 0..HarborBuilding. "Nothing9" (index 30) is
# filtered out by BuildingProperties::IsValid() in GameObserver::FillPlayerBuildings, matching
# `helpers::enumRange<BuildingType>()` there.
ALL_BUILDING_TYPES: List[str] = [
    "Headquarters", "Barracks", "Guardhouse", "Skinner", "Watchtower", "Vineyard", "Winery",
    "Temple", "Tannery", "Fortress", "GraniteMine", "CoalMine", "IronMine", "GoldMine",
    "LookoutTower", "LeatherWorks", "Catapult", "Woodcutter", "Fishery", "Quarry", "Forester",
    "Slaughterhouse", "Hunter", "Brewery", "Armory", "Metalworks", "Ironsmelter", "Charburner",
    "PigFarm", "Storehouse", "Nothing9", "Mill", "Bakery", "Sawmill", "Mint", "Well", "Shipyard",
    "Farm", "DonkeyBreeder", "HarborBuilding",
]
VALID_BUILDING_TYPES: List[str] = [bt for bt in ALL_BUILDING_TYPES if bt != "Nothing9"]

# BuildOrder model outputs: one per BuildingType, plus "build nothing now" (beowulf::BuildOrderNoOpIndex,
# BuildOrderModel.h). Legacy models without NoOp have exactly len(ALL_BUILDING_TYPES) outputs.
BUILD_ORDER_CLASSES: List[str] = ALL_BUILDING_TYPES + ["NoOp"]


def generic_global_state_names() -> List[str]:
    """GameObserver::FillGenericGlobalState (4 features)."""
    return ["gf_progress", "map_width", "map_height", "num_players"]


def player_inventory_names() -> List[str]:
    """GameObserver::FillPlayerInventory: one count per GoodType, then per Job (log-normalized)."""
    return [f"inventory_good[{name}]" for name in GOOD_TYPES] + \
           [f"inventory_job[{name}]" for name in JOB_TYPES]


def player_buildings_names() -> List[str]:
    """GameObserver::FillPlayerBuildings: one count per valid BuildingType, then one open-building-site
    count per valid BuildingType, then the total number of open building sites."""
    return ([f"building_count[{name}]" for name in VALID_BUILDING_TYPES]
            + [f"building_site_count[{name}]" for name in VALID_BUILDING_TYPES]
            + ["building_site_count_total"])


def player_territory_names() -> List[str]:
    """GameObserver::FillPlayerTerritory (15 features, fixed order)."""
    return [
        "territory_trees", "territory_animals", "territory_iron", "territory_gold",
        "territory_coal", "territory_granite", "territory_water", "territory_fish",
        "territory_bq_flag", "territory_bq_mine", "territory_bq_hut", "territory_bq_house",
        "territory_bq_castle", "territory_bq_harbor", "distance_to_nearest_enemy",
    ]


SOLDIER_RANKS: List[str] = ["Private", "PrivateFirstClass", "Sergeant", "Officer", "General"]
# buildings/nobMilitary.h: enum class FrontierDistance
FRONTIER_DISTANCES: List[str] = ["Far", "Mid", "Harbor", "Near"]


def player_military_names() -> List[str]:
    """GameObserver::FillPlayerMilitary (16 features)."""
    return ([f"soldiers_in_warehouses[{r}]" for r in SOLDIER_RANKS]
            + [f"soldiers_in_military_buildings[{r}]" for r in SOLDIER_RANKS]
            + [f"military_buildings[{d}]" for d in FRONTIER_DISTANCES]
            + ["enemy_military_nearby", "land_share_vs_strongest_enemy"])


def player_economy_names() -> List[str]:
    """GameObserver::FillPlayerEconomy (4 features)."""
    return ["unoccupied_buildings", "unoccupied_buildings_missing_tool", "unoccupied_military_buildings",
            "mean_productivity"]


def build_order_global_feature_names() -> List[str]:
    """Full 196-dim global feature vector used by GameObserver::BuildOrder()."""
    return (generic_global_state_names() + player_inventory_names()
            + player_buildings_names() + player_territory_names()
            + player_military_names() + player_economy_names())


def build_location_global_feature_names() -> List[str]:
    """Full 84-dim global feature vector used by GameObserver::BuildLocations()."""
    return (generic_global_state_names() + player_inventory_names()
            + ["build_locations_sum", "build_locations_size"])


def build_location_candidate_feature_names() -> List[str]:
    """Per-candidate feature vector from GameObserver::fillBuildLocationsCandidateState (15
    features, fixed order)."""
    return [
        "distance_to_hq", "distance_to_nearest_same_type", "distance_to_nearest_consumer",
        "distance_to_nearest_warehouse", "distance_to_nearest_farm", "available_resources",
        "fogged_count", "owned_territory", "enemy_territory", "distance_to_enemy",
        "distance_to_border", "distance_to_nearest_enemy_military",
        "distance_to_nearest_enemy_catapult", "distance_to_nearest_military", "military_land_gain",
    ]


# --- FeatureVersion V6 (GameObserver with beowulf::FeatureVersion::V6) ---------------------------------
# Same blocks as V5 with fixes (see GameObserver.cpp); the functions below take the version.
SHIELD_GOODS = {"ShieldRomans", "ShieldVikings", "ShieldAfricans", "ShieldJapanese"}


def _generic_names(version: int) -> List[str]:
    names = generic_global_state_names()
    return names + ["gf_progress_long"] if version >= 6 else names


def _inventory_names(version: int) -> List[str]:
    if version < 6:
        return player_inventory_names()
    goods = [f"inventory_good[{name}]" for name in GOOD_TYPES if name not in SHIELD_GOODS]
    return goods + ["inventory_good[Shields]"] + [f"inventory_job[{name}]" for name in JOB_TYPES]


def _military_names(version: int) -> List[str]:
    names = player_military_names()
    return names + ["missing_troops", "possible_recruits", "enemy_military_visible"] if version >= 6 else names


def _economy_names(version: int) -> List[str]:
    names = player_economy_names()
    return names + ["idle_buildings", "idle_mines"] if version >= 6 else names


# GamePlayer::increaseMerchandiseStatistic categories (NUM_STAT_MERCHANDISE_TYPES).
MERCHANDISE_STATS: List[str] = ["Wood", "Boards", "Stones", "Food", "Water", "Beer", "Coal", "IronOre", "Gold",
                                "Iron", "Coins", "Tools", "Weapons", "Boats"]


def _trend_names(version: int) -> List[str]:
    """V7: GameObserver::fillPlayerTrends."""
    if version < 7:
        return []
    return ([f"produced_5min[{m}]" for m in MERCHANDISE_STATS]
            + ["trend_land_own", "trend_land_enemy", "trend_military_own", "trend_military_enemy"]
            + [f"gf_since_order[{b}]" for b in VALID_BUILDING_TYPES])


def build_order_names(version: int = 5) -> List[str]:
    """BuildOrder global features of the given FeatureVersion."""
    return (_generic_names(version) + _inventory_names(version) + player_buildings_names()
            + player_territory_names() + _military_names(version) + _economy_names(version)
            + _trend_names(version)
            + (["free_military_spots[Hut]", "free_military_spots[House]", "free_military_spots[Castle]"]
               if version >= 8 else []))


def build_location_global_names(version: int = 5) -> List[str]:
    return _generic_names(version) + _inventory_names(version) + ["build_locations_sum", "build_locations_size"]


def build_location_candidate_names(version: int = 5) -> List[str]:
    if version < 6:
        return build_location_candidate_feature_names()
    return [
        "distance_to_hq", "distance_to_nearest_same_type", "has_consumer", "distance_to_nearest_consumer",
        "distance_to_nearest_warehouse", "distance_to_nearest_farm", "available_resources",
        "fogged_count", "owned_territory", "enemy_territory", "distance_to_enemy",
        "distance_to_border", "distance_to_nearest_enemy_military",
        "distance_to_nearest_enemy_catapult", "distance_to_nearest_own_military", "military_land_gain",
        "distance_to_own_flag", "wasted_spot_size",
    ] + (["blocked_spot_size", "needs_input", "distance_to_suppliers"] if version >= 7 else [])
