// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/ExpansionGuard.h"
#include "ai/AIInterface.h"
#include "buildings/noBuildingSite.h"
#include <limits>

namespace beowulf {

namespace {
    bool IsCheapMilitary(BuildingType type)
    {
        return type == BuildingType::Barracks || type == BuildingType::Guardhouse;
    }

    bool IsActive(const AIInterface& aii) { return aii.GetMilitaryBuildings().empty(); }
} // namespace

boost::optional<BuildingType> ExpansionGuard::GetForcedBuilding(const AIInterface& aii, unsigned gf) const
{
    if(!IsActive(aii))
        return boost::none;
    if(lastAttemptGf_ != std::numeric_limits<unsigned>::max() && gf < lastAttemptGf_ + RetryIntervalGf)
        return boost::none;
    for(const noBuildingSite* site : aii.GetBuildingSites())
    {
        if(IsCheapMilitary(site->GetBuildingType()))
            return boost::none;
    }
    for(const BuildingType type : {BuildingType::Barracks, BuildingType::Guardhouse})
    {
        if(aii.CanBuildBuildingtype(type))
            return type;
    }
    return boost::none;
}

bool ExpansionGuard::IsBlocked(const AIInterface& aii, BuildingType type) const
{
    return (type == BuildingType::Watchtower || type == BuildingType::Fortress) && IsActive(aii)
           && (aii.CanBuildBuildingtype(BuildingType::Barracks) || aii.CanBuildBuildingtype(BuildingType::Guardhouse));
}

} // namespace beowulf
