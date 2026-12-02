// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "helpers/EnumArray.h"
#include "gameTypes/BuildingType.h"

#include <limits>

namespace beowulf {

/// GF of the last building site of each type a player placed (BuildingNote::BuildingSiteAdded). Feeds the
/// "time since last order" inputs of FeatureVersion::V7, so it must be updated the same way in the game
/// (beowulf::Beowulf) and in replay-data-extraction.
class BuildHistory
{
public:
    static constexpr unsigned Never = std::numeric_limits<unsigned>::max();

    BuildHistory()
    {
        for(unsigned& gf : lastSiteGf_)
            gf = Never;
    }

    void onSiteAdded(BuildingType type, unsigned gf) { lastSiteGf_[type] = gf; }
    unsigned lastSiteGf(BuildingType type) const { return lastSiteGf_[type]; }

private:
    helpers::EnumArray<unsigned, BuildingType> lastSiteGf_;
};

} // namespace beowulf
