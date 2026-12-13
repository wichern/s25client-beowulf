// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "notifications/notifications.h"
#include "gameTypes/MapCoordinates.h"
#include <optional>

class noBaseBuilding;
class noRoadNode;

struct BreweryOrderNote
{
    ENABLE_NOTIFICATION(BreweryOrderNote);
    const char* event;
    unsigned player;
    MapPoint pos = MapPoint::invalid();
};

struct BeerTransportNote
{
    ENABLE_NOTIFICATION(BeerTransportNote);
    const char* event;
    unsigned player;
    unsigned wareId;
    const noRoadNode* location;
    const noBaseBuilding* destination = nullptr;
    std::optional<unsigned> routeLength = std::nullopt;
};
