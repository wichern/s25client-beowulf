// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameCommandViewer.h"

#include <stdexcept>

namespace gc {

GameCommandViewer::GameCommandViewer(const GameCommandPtr& cmd) : cmd_(*cmd)
{
    if(!cmd)
        throw std::invalid_argument("GameCommandViewer received null command pointer");
}

GCType GameCommandViewer::GetType() const
{
    return cmd_.gcType;
}

const Coords* GameCommandViewer::GetCoords() const
{
    return dynamic_cast<const Coords*>(&cmd_);
}

bool GameCommandViewer::HasPoint() const
{
    return GetCoords() != nullptr;
}

MapPoint GameCommandViewer::GetPoint() const
{
    const Coords* coords = GetCoords();
    if(!coords)
        throw std::logic_error("Game command has no map point payload");
    return coords->pt_;
}

bool GameCommandViewer::HasBuildingType() const
{
    return dynamic_cast<const SetBuildingSite*>(&cmd_) != nullptr;
}

BuildingType GameCommandViewer::GetBuildingType() const
{
    const auto* cmd = dynamic_cast<const SetBuildingSite*>(&cmd_);
    if(!cmd)
        throw std::logic_error("Game command has no building type payload");
    return cmd->bt;
}

const BaseAttack* GameCommandViewer::GetBaseAttack() const
{
    return dynamic_cast<const BaseAttack*>(&cmd_);
}

bool GameCommandViewer::HasSoldiersCount() const
{
    return GetBaseAttack() != nullptr;
}

uint32_t GameCommandViewer::GetSoldiersCount() const
{
    const BaseAttack* attack = GetBaseAttack();
    if(!attack)
        throw std::logic_error("Game command has no soldiers count payload");
    return attack->soldiers_count;
}

bool GameCommandViewer::HasStrongSoldiers() const
{
    return GetBaseAttack() != nullptr;
}

bool GameCommandViewer::GetStrongSoldiers() const
{
    const BaseAttack* attack = GetBaseAttack();
    if(!attack)
        throw std::logic_error("Game command has no strong/weak soldier payload");
    return attack->strong_soldiers;
}

} // namespace gc
