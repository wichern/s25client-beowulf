// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "notifications/notifications.h"
#include "gameTypes/BuildingType.h"
#include "gameTypes/GoodTypes.h"
#include "gameTypes/MapCoordinates.h"
#include <limits>
#include <optional>

class noBaseBuilding;
class nobBaseWarehouse;
class Ware;

constexpr bool isArmoryMaterial(GoodType ware)
{
    return ware == GoodType::Iron || ware == GoodType::Coal;
}

struct ArmoryJobNote
{
    ENABLE_NOTIFICATION(ArmoryJobNote);
    const char* event;
    unsigned player;
    MapPoint anchor;
    unsigned buildJobs = 0;
    unsigned connectJobs = 0;
    unsigned openSites = 0;
};

struct ArmorySiteNote
{
    ENABLE_NOTIFICATION(ArmorySiteNote);
    unsigned player;
    MapPoint anchor;
    unsigned owned;
    unsigned rightQuality;
    unsigned reachable;
    unsigned unfarmed;
};

struct ArmoryMaterialOrderNote
{
    ENABLE_NOTIFICATION(ArmoryMaterialOrderNote);
    unsigned player;
    const noBaseBuilding& armory;
    GoodType ware;
    const nobBaseWarehouse* warehouse;
    unsigned routeLength;
    unsigned armoryShare;
    unsigned metalworksShare;
};

struct ArmoryMaterialAllocationNote
{
    ENABLE_NOTIFICATION(ArmoryMaterialAllocationNote);
    const Ware& ware;
    const noBaseBuilding* recipient;
    unsigned winningPoints;
    std::optional<BuildingType> preferred;
    unsigned warePenalty;
};

struct ArmoryMaterialMovementNote
{
    ENABLE_NOTIFICATION(ArmoryMaterialMovementNote);
    const char* event;
    const Ware& ware;
    const noBaseBuilding* destination;
    unsigned routeLength = std::numeric_limits<unsigned>::max();
};
