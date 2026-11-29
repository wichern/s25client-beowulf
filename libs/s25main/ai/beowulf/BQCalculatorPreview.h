// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "world/BQCalculator.h"

class World;

namespace beowulf {

/// BQCalculator that computes building qualities as if a building of size 'previewBq' (incl. its
/// flag south-east of it and, for castles, the extension nodes) already stood at 'previewPt'.
/// Used by RoadBuilder to plan the road of a building site that is not placed yet.
class BQCalculatorPreview : public BQCalculator
{
public:
    BQCalculatorPreview(const World& gw, const MapPoint& previewPt, BuildingQuality previewBq);
    virtual ~BQCalculatorPreview() = default;

private:
    BlockingManner getBM(const MapPoint& pt) const override;

    const MapPoint previewPt_;
    BuildingQuality previewBq_;
};

} // namespace beowulf
