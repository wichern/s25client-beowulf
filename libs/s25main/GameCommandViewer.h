// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "GameCommand.h"
#include "GameCommands.h"

#include <cstdint>

namespace gc {

/// Read-only typed view on a game command.
///
/// This keeps command payload members non-public while offering extraction helpers
/// for replay tooling and analytics.
class GameCommandViewer
{
public:
    explicit GameCommandViewer(const GameCommandPtr& cmd);

    GCType GetType() const;

    bool hasPoint() const;
    MapPoint getPoint() const;

    bool hasBuildingType() const;
    BuildingType getBuildingType() const;

    bool hasSoldiersCount() const;
    uint32_t getSoldiersCount() const;

    bool hasStrongSoldiers() const;
    bool getStrongSoldiers() const;

private:
    const Coords* getCoords() const;
    const BaseAttack* getBaseAttack() const;

    const GameCommand& cmd_;
};

} // namespace gc
