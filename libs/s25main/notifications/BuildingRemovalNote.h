// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "notifications/notifications.h"
#include "gameTypes/MapCoordinates.h"
#include <optional>

class noBaseBuilding;

struct BuildingRemovalNote
{
    ENABLE_NOTIFICATION(BuildingRemovalNote);
    const char* cause;
    const noBaseBuilding& building;
    std::optional<unsigned> actor;
    const noBaseBuilding* territoryTrigger = nullptr;
    MapPoint affectedNode = MapPoint::invalid();
    std::optional<unsigned> newOwner = std::nullopt;
};
