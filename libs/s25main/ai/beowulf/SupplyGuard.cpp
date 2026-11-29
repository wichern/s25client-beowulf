// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/SupplyGuard.h"
#include "GamePlayer.h"
#include "ai/AIInterface.h"
#include "world/GameWorldBase.h"
#include "gameTypes/BuildingCount.h"
#include <algorithm>
#include <limits>

namespace beowulf {

SupplyGuard::SupplyGuard()
{
    std::fill(lastAttemptGf_.begin(), lastAttemptGf_.end(), std::numeric_limits<unsigned>::max());
}

std::vector<BuildingType> SupplyGuard::GetMissing(const BuildingCount& counts, unsigned gf)
{
    const auto num = [&counts](BuildingType type) { return counts.buildings[type] + counts.buildingSites[type]; };
    std::vector<BuildingType> missing;
    const auto require = [&](BuildingType type, unsigned wanted) {
        if(num(type) < wanted)
            missing.push_back(type);
    };

    // Simplified AIJH BuildingPlanner minimums, most urgent (soldier recruitment needs beer) first.
    if(gf >= BeerFromGf)
    {
        if(num(BuildingType::Farm) > 0)
            require(BuildingType::Brewery, 1 + num(BuildingType::Armory) / 6);
        require(BuildingType::Well, std::max(1u, num(BuildingType::Brewery) + num(BuildingType::Bakery)));
        require(BuildingType::Farm,
                num(BuildingType::Brewery) + num(BuildingType::Mill) + num(BuildingType::PigFarm) + 1);
    }
    if(gf >= IronFromGf)
    {
        if(num(BuildingType::IronMine) > 0)
            require(BuildingType::Ironsmelter, 1);
        if(num(BuildingType::Ironsmelter) > 0)
            require(BuildingType::Armory, 1);
        require(BuildingType::Farm, 2);
        require(BuildingType::Well, 1);
        require(BuildingType::Mill, 1);
        if(num(BuildingType::Mill) > 0)
            require(BuildingType::Bakery, 1);
        // Coins promote soldiers (military strength is mostly rank: AIJH ends with ~26 generals).
        require(BuildingType::GoldMine, 1);
        if(num(BuildingType::GoldMine) > 0)
            require(BuildingType::Mint, num(BuildingType::GoldMine));
        require(BuildingType::CoalMine, num(BuildingType::IronMine) + num(BuildingType::GoldMine));
    }
    if(gf >= MinesFromGf)
    {
        require(BuildingType::Farm, 1);
        require(BuildingType::CoalMine, 1);
        require(BuildingType::IronMine, 1);
    }
    return missing;
}

boost::optional<BuildingType> SupplyGuard::GetForcedBuilding(const AIInterface& aii, unsigned gf) const
{
    // Expansion first (see ExpansionGuard).
    if(aii.GetMilitaryBuildings().empty())
        return boost::none;
    const BuildingCount counts = aii.gwb.GetPlayer(aii.GetPlayerId()).GetBuildingRegister().GetBuildingNums();
    for(const BuildingType type : GetMissing(counts, gf))
    {
        const unsigned last = lastAttemptGf_[type];
        if(last != std::numeric_limits<unsigned>::max() && gf < last + RetryIntervalGf)
            continue;
        if(aii.CanBuildBuildingtype(type))
            return type;
    }
    return boost::none;
}

} // namespace beowulf
