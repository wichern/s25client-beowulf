// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/EconomyManager.h"

#include "GamePlayer.h"
#include "GlobalGameSettings.h"
#include "addons/const_addons.h"
#include "ai/AIInterface.h"
#include "buildings/nobBaseWarehouse.h"
#include "buildings/nobMilitary.h"
#include "buildings/nobUsual.h"
#include "helpers/EnumRange.h"
#include "world/GameWorldBase.h"
#include "nodeObjs/noFlag.h"
#include "gameTypes/JobTypes.h"
#include "gameTypes/SettingsTypes.h"
#include "gameData/BuildingConsts.h"
#include "gameData/JobConsts.h"
#include "gameData/MilitaryConsts.h"
#include "gameData/ToolConsts.h"
#include <array>

namespace beowulf {

namespace {
    /// Same intervals as AIPlayerJH::runGF.
    constexpr unsigned AdjustSettingsIntervalGf = 150;
    constexpr unsigned MilitaryUpgradeIntervalGf = 73;
    constexpr unsigned CheckProductionIntervalGf = 1500;

    /// AIPlayerJH::getNumPlannedConnectedInlandMilitaryBlds
    unsigned getNumPlannedConnectedInlandMilitaryBlds(const AIInterface& aii)
    {
        return std::max<unsigned>(6u, aii.getMilitaryBuildings().size() / 5u);
    }

    bool isConnectedToRoadSystem(const noFlag& flag)
    {
        for(const auto dir : helpers::EnumRange<Direction>{})
        {
            if(dir != Direction::NorthWest && flag.getRoute(dir))
                return true;
        }
        return false;
    }
} // namespace

EconomyManager::EconomyManager(AIInterface& aii) : aii_(aii) {}

void EconomyManager::runGF(unsigned gf)
{
    if(!aii_.getHeadquarter() && aii_.getStorehouses().empty())
        return;

    const unsigned playerId = aii_.getPlayerId();
    if(!initialized_)
    {
        initialized_ = true;
        initDistribution();
    }
    if((gf + playerId * 17) % MilitaryUpgradeIntervalGf == 0)
        optimizeMilitaryUpgrades();
    if((gf + playerId * 13) % CheckProductionIntervalGf == 0)
    {
        checkForester();
        checkGraniteMine();
    }
    if((gf + playerId * 11) % AdjustSettingsIntervalGf == 0)
    {
        adjustToolSettings();
        adjustMilitarySettings();
    }
}

void EconomyManager::initDistribution()
{
    // AIPlayerJH::initDistribution
    Distributions goodSettings;
    goodSettings[0] = 10; // food granite
    goodSettings[1] = 10; // food coal
    goodSettings[2] = 10; // food iron
    goodSettings[3] = 10; // food gold
    goodSettings[4] = 2;  // food temple

    goodSettings[5] = 10; // grain mill
    goodSettings[6] = 10; // grain pigfarm
    goodSettings[7] = 10; // grain donkeybreeder
    goodSettings[8] = 10; // grain brewery
    goodSettings[9] = 10; // grain charburner

    goodSettings[10] = 10; // iron armory
    goodSettings[11] = 10; // iron metalworks

    goodSettings[12] = 10; // coal armory
    goodSettings[13] = 10; // coal ironsmelter
    goodSettings[14] = 10; // coal mint

    goodSettings[15] = 10; // wood sawmill
    goodSettings[16] = 10; // wood charburner
    goodSettings[17] = 2;  // wood vineyard

    goodSettings[18] = 10; // boards new buildings
    goodSettings[19] = 4;  // boards metalworks
    goodSettings[20] = 2;  // boards shipyard
    goodSettings[21] = 1;  // boards tannery

    goodSettings[22] = 10; // water bakery
    goodSettings[23] = 10; // water brewery
    goodSettings[24] = 10; // water pigfarm
    goodSettings[25] = 10; // water donkeybreeder
    goodSettings[26] = 2;  // water vineyard

    goodSettings[27] = 8; // ham slaughterhouse
    goodSettings[28] = 3; // ham skinner
    aii_.ChangeDistribution(goodSettings);
}

void EconomyManager::adjustToolSettings()
{
    // AIPlayerJH::adjustSettings (tool part)
    if(getNumBuildings(BuildingType::Metalworks) == 0u)
        return;

    const Inventory& inventory = aii_.getInventory();
    const BuildingCount counts = aii_.gwb.getPlayer(aii_.getPlayerId()).getBuildingRegister().getBuildingNums();
    ToolSettings toolsettings{};
    const auto calcToolPriority = [&](const Tool tool) -> unsigned {
        const GoodType good = TOOL_TO_GOOD[tool];
        unsigned numToolsAvailable = inventory[good];
        // Find missing jobs for buildings
        for(const auto job : helpers::enumRange<Job>())
        {
            if(JOB_CONSTS[job].tool != good)
                continue;
            unsigned numBuildingsRequiringWorker = 0;
            for(const auto bld : helpers::enumRange<BuildingType>())
            {
                if(BLD_WORK_DESC[bld].job == job)
                    numBuildingsRequiringWorker += counts.buildings[bld] + counts.buildingSites[bld];
            }
            if(numBuildingsRequiringWorker > inventory[job])
            {
                const unsigned requiredTools = numBuildingsRequiringWorker - inventory[job];
                // Slightly higher priority if we don't have any tool at all.
                if(requiredTools > numToolsAvailable)
                    return (inventory[good] == 0) ? 4 : 2;
                numToolsAvailable -= requiredTools;
            }
        }
        return 0;
    };
    // Basic tools to produce stone, boards and iron are very important to have, do those first
    for(const Tool tool : {Tool::Axe, Tool::Saw, Tool::PickAxe, Tool::Crucible})
        toolsettings[tool] = calcToolPriority(tool);
    // Set some minima
    if(inventory[GoodType::Saw] + inventory[Job::Carpenter] < 2)
        toolsettings[Tool::Saw] = 10;
    if(inventory[GoodType::Axe] + inventory[Job::Woodcutter] < 2)
        toolsettings[Tool::Axe] = 10;
    if(inventory[GoodType::PickAxe] + inventory[Job::Stonemason] < 2)
        toolsettings[Tool::PickAxe] = 7;
    // Only if we haven't ordered any basic tool, we may order other tools
    if(toolsettings[Tool::Axe] == 0 && toolsettings[Tool::PickAxe] == 0 && toolsettings[Tool::Saw] == 0
       && toolsettings[Tool::Crucible] == 0)
    {
        for(const Tool tool : {Tool::Hammer, Tool::Scythe, Tool::Rollingpin, Tool::Shovel, Tool::Tongs, Tool::Cleaver,
                               Tool::RodAndLine, Tool::Bow})
        {
            toolsettings[tool] = calcToolPriority(tool);
        }
        // Always have at least one of those in stock for other stuff
        for(const Tool tool : {Tool::Hammer, Tool::Shovel, Tool::Tongs})
        {
            if(inventory[TOOL_TO_GOOD[tool]] == 0)
                toolsettings[tool] = std::max<unsigned>(toolsettings[tool], 1u);
        }
        // We want about 12 woodcutters, so if we don't have axes produce some
        if(inventory[GoodType::Axe] == 0 && inventory[Job::Woodcutter] < 12)
            toolsettings[Tool::Axe] = (toolsettings[Tool::Axe] == 0) ? 4 : 7;
    }

    const GamePlayer& player = aii_.gwb.getPlayer(aii_.getPlayerId());
    for(const auto tool : helpers::enumRange<Tool>())
    {
        if(toolsettings[tool] != player.getToolPriority(tool))
        {
            aii_.ChangeTools(toolsettings);
            break;
        }
    }
}

void EconomyManager::adjustMilitarySettings()
{
    // AIPlayerJH::adjustSettings (military part)
    const Inventory& inventory = aii_.getInventory();
    const GlobalGameSettings& ggs = aii_.gwb.getGGS();
    const GamePlayer& player = aii_.gwb.getPlayer(aii_.getPlayerId());

    MilitarySettings milSettings;
    milSettings[0] = 10;
    // if we have a front send strong soldiers first else weak first to make upgrading easier
    milSettings[1] = hasFrontierBuildings() ? 5 : 0;
    milSettings[2] = 4;
    milSettings[3] = 5;
    // interior 0bar full if we have an upgrade building and gold (or produce gold) else 1 soldier each
    milSettings[4] = findUpgradeBuilding()
                         && (inventory[GoodType::Coins] > 0
                             || (inventory[GoodType::Gold] > 0 && inventory[GoodType::Coal] > 0
                                 && !aii_.getBuildings(BuildingType::Mint).empty())) ?
                       8 :
                       0;
    milSettings[6] = ggs.isEnabled(AddonId::SEA_ATTACK) ? 8 : 0;
    milSettings[5] = calcInlandMilitarySetting();
    milSettings[7] = 8; // front: 100%
    if(player.getMilitarySetting(5) != milSettings[5] || player.getMilitarySetting(6) != milSettings[6]
       || player.getMilitarySetting(4) != milSettings[4] || player.getMilitarySetting(1) != milSettings[1])
        aii_.ChangeMilitary(milSettings);
}

unsigned EconomyManager::calcInlandMilitarySetting() const
{
    // AIPlayerJH::CalcMilSettings
    // how many troops are required to fill inland buildings at settings 4,5,6,7,8
    std::array<unsigned, 5> inlandTroops{};
    unsigned numSoldiers = 0;
    for(const auto job : SOLDIER_JOBS)
        numSoldiers += aii_.getInventory().people[job];

    const unsigned numShouldStayConnected = getNumPlannedConnectedInlandMilitaryBlds(aii_);
    unsigned count = 0;
    unsigned soldierInUseFixed = 0;
    const nobMilitary* upgradeBld = findUpgradeBuilding();
    const std::list<nobMilitary*>& militaryBuildings = aii_.getMilitaryBuildings();
    for(const nobMilitary* milBld : militaryBuildings)
    {
        const FrontierDistance distance = milBld->getFrontierDistance();
        if(distance == FrontierDistance::Near || distance == FrontierDistance::Harbor
           || (distance == FrontierDistance::Far
               && (count + numShouldStayConnected > militaryBuildings.size() || milBld == upgradeBld)))
        {
            soldierInUseFixed += milBld->calcRequiredNumTroops(FrontierDistance::Mid, 8);
        } else if(distance == FrontierDistance::Mid)
        {
            for(unsigned i = 0; i < inlandTroops.size(); i++)
                inlandTroops[i] += milBld->calcRequiredNumTroops(FrontierDistance::Mid, 4 + i);
        } else
            soldierInUseFixed++;
        count++;
    }

    const GamePlayer& player = aii_.gwb.getPlayer(aii_.getPlayerId());
    unsigned result = 8;
    while(result > 4)
    {
        // Enough soldiers for this setting (or just enough and it is the current one)? Else try the next lower
        if(soldierInUseFixed + inlandTroops[result - 4] < numSoldiers * 10 / 11
           || (player.getMilitarySetting(5) >= result && soldierInUseFixed + inlandTroops[result - 4] < numSoldiers))
            break;
        result--;
    }
    return result;
}

const nobMilitary* EconomyManager::findUpgradeBuilding() const
{
    // AIPlayerJH::updateUpgradeBuilding (without reconnecting unconnected candidates)
    if(aii_.getStorehouses().empty())
        return nullptr;
    for(const nobMilitary* milBld : aii_.getMilitaryBuildings())
    {
        const BuildingType bld = milBld->getBuildingType();
        if((bld == BuildingType::Watchtower || bld == BuildingType::Fortress)
           && milBld->getFrontierDistance() == FrontierDistance::Far && isConnectedToRoadSystem(*milBld->getFlag()))
            return milBld;
    }
    return nullptr;
}

void EconomyManager::optimizeMilitaryUpgrades()
{
    // AIPlayerJH::MilUpgradeOptim, without the road handling (sending out inland troops by cutting roads)
    const nobMilitary* upgradeBld = findUpgradeBuilding();
    const unsigned maxRank = aii_.gwb.getGGS().getMaxMilitaryRank();
    for(const nobMilitary* milBld : aii_.getMilitaryBuildings())
    {
        if(!upgradeBld)
        {
            if(milBld->isGoldDisabled() && milBld->getFrontierDistance() != FrontierDistance::Far)
                aii_.SetCoinsAllowed(milBld->getPos(), true);
        } else if(milBld != upgradeBld)
        {
            if(!milBld->isGoldDisabled())
                aii_.SetCoinsAllowed(milBld->getPos(), false);
        } else
        {
            if(milBld->isGoldDisabled())
                aii_.SetCoinsAllowed(milBld->getPos(), true);
            // Keep 0 max rank soldiers, 1 of each other rank and fill the rest with privates
            if(milBld->getTroopLimit(0) != milBld->getMaxTroopsCt())
                aii_.SetTroopLimit(milBld->getPos(), 0, milBld->getMaxTroopsCt());
            for(unsigned rank = 1; rank < maxRank; ++rank)
            {
                if(milBld->getTroopLimit(rank) != 1)
                    aii_.SetTroopLimit(milBld->getPos(), rank, 1);
            }
            if(milBld->getTroopLimit(maxRank) != 0)
                aii_.SetTroopLimit(milBld->getPos(), maxRank, 0);
        }
    }
}

void EconomyManager::onMilitaryBuildingOccupied(const MapPoint& pt)
{
    // AIPlayerJH::handleNewMilitaryBuildingOccupied (coin part)
    const auto* mil = aii_.gwb.getSpecObj<nobMilitary>(pt);
    if(!mil || mil->getPlayer() != aii_.getPlayerId())
        return;
    if(mil->getFrontierDistance() != FrontierDistance::Far)
    {
        if(mil->isGoldDisabled())
            aii_.SetCoinsAllowed(pt, true);
    } else if((mil->getBuildingType() == BuildingType::Barracks || mil->getBuildingType() == BuildingType::Guardhouse)
              && mil->getBuildingType() != getBiggestAllowedMilitaryBuilding())
    {
        if(!mil->isGoldDisabled())
            aii_.SetCoinsAllowed(pt, false);
    }
}

void EconomyManager::checkForester()
{
    // AIPlayerJH::checkForester: pause the first forester early on so its trees don't block the
    // space needed for the first military buildings. Kept although the build order is learned: the
    // BuildOrderModel can only decide whether/when to build a forester, not pause it, and its
    // training data (AIJH games) was generated with this rule active.
    const std::list<nobUsual*>& foresters = aii_.getBuildings(BuildingType::Forester);
    if(foresters.empty())
        return;
    const bool stop =
      foresters.size() < 2 && aii_.getMilitaryBuildings().size() < 3 && aii_.getBuildingSites().size() < 3;
    if(foresters.front()->isProductionDisabled() == stop)
        return;
    aii_.SetProductionEnabled(foresters.front()->getPos(), !stop);
}

void EconomyManager::checkGraniteMine()
{
    // AIPlayerJH::CheckGranitMine: stop granite mines when there are many stones (100+ and at least 15 per warehouse)
    const unsigned stones = amountInStorage(GoodType::Stones);
    const bool enableProduction = stones < 100 || stones < 15 * aii_.getStorehouses().size();
    for(const nobUsual* mine : aii_.getBuildings(BuildingType::GraniteMine))
    {
        if(mine->isProductionDisabled() == enableProduction)
            aii_.SetProductionEnabled(mine->getPos(), enableProduction);
    }
}

unsigned EconomyManager::getNumBuildings(BuildingType type) const
{
    const BuildingCount counts = aii_.gwb.getPlayer(aii_.getPlayerId()).getBuildingRegister().getBuildingNums();
    return counts.buildings[type] + counts.buildingSites[type];
}

unsigned EconomyManager::amountInStorage(GoodType good) const
{
    unsigned counter = 0;
    for(const nobBaseWarehouse* wh : aii_.getStorehouses())
        counter += wh->getInventory().goods[good];
    return counter;
}

bool EconomyManager::hasFrontierBuildings() const
{
    for(const nobMilitary* milBld : aii_.getMilitaryBuildings())
    {
        if(milBld->getFrontierDistance() != FrontierDistance::Far)
            return true;
    }
    return false;
}

BuildingType EconomyManager::getBiggestAllowedMilitaryBuilding() const
{
    for(const BuildingType type :
        {BuildingType::Fortress, BuildingType::Watchtower, BuildingType::Guardhouse, BuildingType::Barracks})
    {
        if(aii_.canBuildBuildingtype(type))
            return type;
    }
    return BuildingType::Barracks;
}

} // namespace beowulf
