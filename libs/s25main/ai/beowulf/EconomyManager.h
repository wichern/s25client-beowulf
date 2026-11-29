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
/// AIJH (AIPlayerJH::initDistribution, adjustSettings, CalcMilSettings, MilUpgradeOptim,
/// checkForester, CheckGranitMine, handleNewMilitaryBuildingOccupied) minus everything that manages
/// roads, which Beowulf does not do.
class EconomyManager
{
public:
    explicit EconomyManager(AIInterface& aii);

    void runGF(unsigned gf);

    /// Called on BuildingNote::Captured, i.e. when a new military building got its first soldiers.
    void onMilitaryBuildingOccupied(const MapPoint& pt);

    /// Upgrade building (inland watchtower/fortress connected to the road system) or nullptr.
    const nobMilitary* findUpgradeBuilding() const;

    /// Inland military setting (index 5) from how many soldiers are available, see
    /// AIPlayerJH::CalcMilSettings.
    unsigned calcInlandMilitarySetting() const;

private:
    void initDistribution();
    void adjustToolSettings();
    void adjustMilitarySettings();
    void optimizeMilitaryUpgrades();
    void checkForester();
    void checkGraniteMine();

    /// Number of buildings incl. building sites of 'type' (AIJH: BuildingPlanner::GetNumBuildings).
    unsigned getNumBuildings(BuildingType type) const;
    unsigned amountInStorage(GoodType good) const;
    bool hasFrontierBuildings() const;
    BuildingType getBiggestAllowedMilitaryBuilding() const;

    AIInterface& aii_;
    bool initialized_ = false;
};

} // namespace beowulf
