// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "notifications/notifications.h"
#include "gameTypes/GoodTypes.h"
#include "gameTypes/MapCoordinates.h"

/// Lifecycle of an armory for observers such as the headless benchmark.
struct ArmoryNote
{
    ENABLE_NOTIFICATION(ArmoryNote);

    enum Type
    {
        Authorized,
        Queued,
        WorkerAssigned,
        WorkerArrived,
        WorkerLost,
        InputDelivered,
        SwordReady,
        SwordOnFlag,
        ShieldOnFlag
    };

    Type type;
    unsigned player;
    MapPoint pos;
    GoodType ware = GoodType::Nothing;
    bool inputsReady = false;
};
