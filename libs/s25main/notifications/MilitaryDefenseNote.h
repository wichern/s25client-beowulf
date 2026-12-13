// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "notifications/notifications.h"
#include <optional>

class nobMilitary;
class nofSoldier;
class nobBaseMilitary;

struct MilitaryDefenseNote
{
    ENABLE_NOTIFICATION(MilitaryDefenseNote);
    const char* event;
    const nobMilitary& target;
    const nofSoldier* soldier = nullptr;
    const nobBaseMilitary* source = nullptr;
    std::optional<unsigned> attacker = std::nullopt;
};
