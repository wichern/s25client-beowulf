// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/DeconstructionPlanner.h"

#include "ai/AIInterface.h"
#include "ai/AIResource.h"
#include "buildings/noBuilding.h"
#include "buildings/nobUsual.h"
#include "helpers/EnumRange.h"
#include "nodeObjs/noFlag.h"
#include "world/GameWorldBase.h"

namespace beowulf {

DeconstructionPlanner::DeconstructionPlanner(AIInterface& aii) : aii_(aii) {}

void DeconstructionPlanner::onNoMoreResources(const MapPoint& pt, BuildingType type)
{
    const auto* building = aii_.gwb.getSpecObj<noBuilding>(pt);
    if(!building || building->getPlayer() != aii_.getPlayerId() || building->getBuildingType() != type)
        return;
    if(type == BuildingType::Woodcutter && isWoodcutterSupportedByForester(pt))
        return;
    Demolish(pt);
}

bool DeconstructionPlanner::isWoodcutterSupportedByForester(const MapPoint& pt) const
{
    const GameWorldBase& world = aii_.gwb;
    const unsigned radius = RES_RADIUS[AIResource::Wood];
    for(const nobUsual* forester : aii_.getBuildings(BuildingType::Forester))
    {
        const unsigned distToForester = world.calcDistance(pt, forester->getPos());
        if(distToForester > radius)
            continue;
        unsigned closerWoodcutters = 0;
        for(const nobUsual* woodcutter : aii_.getBuildings(BuildingType::Woodcutter))
        {
            if(woodcutter->getPos() == pt || world.calcDistance(woodcutter->getPos(), pt) > radius)
                continue;
            if(world.calcDistance(woodcutter->getPos(), forester->getPos()) <= distToForester)
                ++closerWoodcutters;
        }
        if(closerWoodcutters < 2)
            return true;
    }
    return false;
}

void DeconstructionPlanner::Demolish(const MapPoint& pt)
{
    const auto* building = aii_.gwb.getSpecObj<noBuilding>(pt);
    if(!building)
        return;
    const noFlag* flag = building->getFlag();
    unsigned numOtherRoads = 0;
    for(const Direction dir : helpers::EnumRange<Direction>{})
    {
        if(dir != Direction::NorthWest && flag->getRoute(dir))
            ++numOtherRoads;
    }
    if(numOtherRoads <= 1)
        aii_.DestroyFlag(flag);
    else
        aii_.DestroyBuilding(pt);
}

} // namespace beowulf
