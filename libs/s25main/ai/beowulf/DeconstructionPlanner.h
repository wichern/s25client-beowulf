// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "gameTypes/BuildingType.h"
#include "gameTypes/MapCoordinates.h"

class AIInterface;

namespace beowulf {

/// @brief Rule-based decisions about tearing buildings down again.
///
/// Demolition is rare and has a clear trigger, so it is not learned (unlike the build order). The
/// rules mirror AIJH (AIPlayerJH::HandleNoMoreResourcesReachable).
class DeconstructionPlanner
{
public:
    explicit DeconstructionPlanner(AIInterface& aii);

    /// Called on BuildingNote::NoRessources: tears the building at 'pt' down (together with its
    /// flag/road if that is a dead end), except for woodcutters still supported by a forester.
    void OnNoMoreResources(const MapPoint& pt, BuildingType type);

private:
    /// Whether the woodcutter at 'pt' is one of the 2 closest woodcutters of a nearby forester (the
    /// forester will replant, so the woodcutter only runs out of trees temporarily).
    bool IsWoodcutterSupportedByForester(const MapPoint& pt) const;

    /// Queue the demolition of the building at 'pt'. If its flag is a dead end (no road besides the
    /// one back to the network), the flag is removed instead, which also removes building and road.
    void Demolish(const MapPoint& pt);

    AIInterface& aii_;
};

} // namespace beowulf
