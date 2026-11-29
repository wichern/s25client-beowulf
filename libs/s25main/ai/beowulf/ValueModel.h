// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/beowulf/Observation.h"
#include "helpers/MaxEnumValue.h"
#include "gameTypes/BuildingType.h"

#include <boost/filesystem/path.hpp>

#include <vector>

namespace beowulf {

/// Simple scalar value estimator MLP for PPO: y = W @ x + b per layer, ReLU between hidden
/// layers, final layer has a single scalar output (no activation). The input is the concatenation
/// of Observation::global and a one-hot context vector of size getContextDim() (index 0 = no
/// committed building type, 1+type = one-hot for that type).
class ValueModel
{
public:
    ValueModel() = default;

    /// Load the binary model (<prefix>.bin). Returns false if the file is missing or malformed;
    /// on failure the model stays unloaded.
    bool Load(const boost::filesystem::path& file);

    bool isLoaded() const { return loaded_; }

    unsigned getGlobalDim() const { return globalDim_; }

    /// Context dim = number of BuildingType enum values + 1 (index 0 = no-commit)
    static constexpr unsigned getContextDim()
    {
        return helpers::NumEnumValues_v<BuildingType> + 1; // number of BuildingType enum values + 1 (index 0 =
                                                           // no-commit)
    }

    /// Evaluate value estimate for the given global features and committed building type (or
    /// negative for none). Returns 0.f if model isn't loaded, global.size() mismatches, or the
    /// committedBuildingTypeOrNegative is out of range.
    float Evaluate(const std::vector<float>& global, int committedBuildingTypeOrNegative) const;

private:
    struct Layer
    {
        unsigned inDim = 0;
        unsigned outDim = 0;
        std::vector<float> weights; //< row-major [outDim, inDim]
        std::vector<float> bias;    //< [outDim]
    };

    bool loaded_ = false;
    unsigned globalDim_ = 0;
    std::vector<Layer> layers_;
};

} // namespace beowulf
