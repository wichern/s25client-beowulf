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

    bool HasPoint() const;
    MapPoint GetPoint() const;

    bool HasBuildingType() const;
    BuildingType GetBuildingType() const;

    bool HasSoldiersCount() const;
    uint32_t GetSoldiersCount() const;

    bool HasStrongSoldiers() const;
    bool GetStrongSoldiers() const;

private:
    const Coords* GetCoords() const;
    const BaseAttack* GetBaseAttack() const;

    const GameCommand& cmd_;
};

} // namespace gc
