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

void DeconstructionPlanner::OnNoMoreResources(const MapPoint& pt, BuildingType type)
{
    const auto* building = aii_.gwb.GetSpecObj<noBuilding>(pt);
    if(!building || building->GetPlayer() != aii_.GetPlayerId() || building->GetBuildingType() != type)
        return;
    if(type == BuildingType::Woodcutter && IsWoodcutterSupportedByForester(pt))
        return;
    Demolish(pt);
}

bool DeconstructionPlanner::IsWoodcutterSupportedByForester(const MapPoint& pt) const
{
    const GameWorldBase& world = aii_.gwb;
    const unsigned radius = RES_RADIUS[AIResource::Wood];
    for(const nobUsual* forester : aii_.GetBuildings(BuildingType::Forester))
    {
        const unsigned distToForester = world.CalcDistance(pt, forester->GetPos());
        if(distToForester > radius)
            continue;
        unsigned closerWoodcutters = 0;
        for(const nobUsual* woodcutter : aii_.GetBuildings(BuildingType::Woodcutter))
        {
            if(woodcutter->GetPos() == pt || world.CalcDistance(woodcutter->GetPos(), pt) > radius)
                continue;
            if(world.CalcDistance(woodcutter->GetPos(), forester->GetPos()) <= distToForester)
                ++closerWoodcutters;
        }
        if(closerWoodcutters < 2)
            return true;
    }
    return false;
}

void DeconstructionPlanner::Demolish(const MapPoint& pt)
{
    const auto* building = aii_.gwb.GetSpecObj<noBuilding>(pt);
    if(!building)
        return;
    const noFlag* flag = building->GetFlag();
    unsigned numOtherRoads = 0;
    for(const Direction dir : helpers::EnumRange<Direction>{})
    {
        if(dir != Direction::NorthWest && flag->GetRoute(dir))
            ++numOtherRoads;
    }
    if(numOtherRoads <= 1)
        aii_.DestroyFlag(flag);
    else
        aii_.DestroyBuilding(pt);
}

} // namespace beowulf
