// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "gameTypes/BuildingType.h"
#include "gameTypes/GoodTypes.h"
#include "gameTypes/MapCoordinates.h"

class AIInterface;
class nobMilitary;

namespace beowulf {

/// @brief Rule-based economy settings: tool production, military settings, ware distribution, coins,
/// troop limits of the upgrade building and forester/granite mine production.
///
/// These settings are not learned (yet), but the imitated player (AIJH) adjusts them all the time.
/// Without them, e.g. no tools are ordered, so new buildings stay without workers. The rules mirror
/// AIJH (AIPlayerJH::InitDistribution, AdjustSettings, CalcMilSettings, MilUpgradeOptim,
/// CheckForester, CheckGranitMine, HandleNewMilitaryBuildingOccupied) minus everything that manages
/// roads, which Beowulf does not do.
class EconomyManager
{
public:
    explicit EconomyManager(AIInterface& aii);

    void RunGF(unsigned gf);

    /// Called on BuildingNote::Captured, i.e. when a new military building got its first soldiers.
    void OnMilitaryBuildingOccupied(const MapPoint& pt);

    /// Upgrade building (inland watchtower/fortress connected to the road system) or nullptr.
    const nobMilitary* FindUpgradeBuilding() const;

    /// Inland military setting (index 5) from how many soldiers are available, see
    /// AIPlayerJH::CalcMilSettings.
    unsigned CalcInlandMilitarySetting() const;

private:
    void InitDistribution();
    void AdjustToolSettings();
    void AdjustMilitarySettings();
    void OptimizeMilitaryUpgrades();
    void CheckForester();
    void CheckGraniteMine();

    /// Number of buildings incl. building sites of 'type' (AIJH: BuildingPlanner::GetNumBuildings).
    unsigned GetNumBuildings(BuildingType type) const;
    unsigned AmountInStorage(GoodType good) const;
    bool HasFrontierBuildings() const;
    BuildingType GetBiggestAllowedMilitaryBuilding() const;

    AIInterface& aii_;
    bool initialized_ = false;
};

} // namespace beowulf
