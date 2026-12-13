// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "notifications/notifications.h"
#include "gameTypes/GoodTypes.h"

struct ToolWorkNote
{
    ENABLE_NOTIFICATION(ToolWorkNote);
    unsigned player;
    GoodType tool;
    unsigned uncovered;
    bool explicitOrder;
    bool reserve;
};
