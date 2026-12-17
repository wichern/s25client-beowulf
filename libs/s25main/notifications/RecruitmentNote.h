// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "notifications/notifications.h"
#include "gameTypes/MapCoordinates.h"

struct RecruitmentNote
{
    ENABLE_NOTIFICATION(RecruitmentNote);
    unsigned player;
    MapPoint warehouse;
    unsigned count;
};

struct PromotionNote
{
    ENABLE_NOTIFICATION(PromotionNote);
    unsigned player;
};
