// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "notifications/notifications.h"
#include "gameTypes/BuildingType.h"
#include "gameTypes/GoodTypes.h"
#include "gameTypes/MapCoordinates.h"

class nobUsual;

constexpr bool isBrewingSupplyProducer(BuildingType type)
{
    return type == BuildingType::Brewery || type == BuildingType::Farm || type == BuildingType::Well;
}

constexpr bool isMiningSupplyProducer(BuildingType type)
{
    return type == BuildingType::CoalMine || type == BuildingType::IronMine || type == BuildingType::Ironsmelter;
}

constexpr bool isSupplyProducer(BuildingType type)
{
    return isMiningSupplyProducer(type) || isBrewingSupplyProducer(type);
}

struct MiningOrderNote
{
    ENABLE_NOTIFICATION(MiningOrderNote);
    const char* event;
    unsigned player;
    BuildingType type;
    MapPoint pos = MapPoint::invalid();
};

struct SupplyProducerNote
{
    ENABLE_NOTIFICATION(SupplyProducerNote);
    const char* event;
    const nobUsual& building;
    GoodType ware = GoodType::Nothing;
};
