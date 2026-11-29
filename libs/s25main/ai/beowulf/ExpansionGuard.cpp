// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/ExpansionGuard.h"
#include "ai/AIInterface.h"
#include "buildings/noBuildingSite.h"
#include <limits>

namespace beowulf {

namespace {
    bool isCheapMilitary(BuildingType type)
    {
        return type == BuildingType::Barracks || type == BuildingType::Guardhouse;
    }

    bool isActive(const AIInterface& aii) { return aii.getMilitaryBuildings().empty(); }
} // namespace

boost::optional<BuildingType> ExpansionGuard::getForcedBuilding(const AIInterface& aii, unsigned gf) const
{
    if(!isActive(aii))
        return boost::none;
    if(lastAttemptGf_ != std::numeric_limits<unsigned>::max() && gf < lastAttemptGf_ + RetryIntervalGf)
        return boost::none;
    for(const noBuildingSite* site : aii.getBuildingSites())
    {
        if(isCheapMilitary(site->getBuildingType()))
            return boost::none;
    }
    for(const BuildingType type : {BuildingType::Barracks, BuildingType::Guardhouse})
    {
        if(aii.canBuildBuildingtype(type))
            return type;
    }
    return boost::none;
}

bool ExpansionGuard::isBlocked(const AIInterface& aii, BuildingType type) const
{
    return (type == BuildingType::Watchtower || type == BuildingType::Fortress) && isActive(aii)
           && (aii.canBuildBuildingtype(BuildingType::Barracks) || aii.canBuildBuildingtype(BuildingType::Guardhouse));
}

} // namespace beowulf
