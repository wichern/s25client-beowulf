// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/beowulf/Observation.h"
#include "gameTypes/BuildingType.h"

#include <boost/filesystem/path.hpp>

#include <vector>

namespace beowulf {

/// @brief Loads and evaluates a build-order classifier MLP trained by the beowulf-train pipeline.
///
/// The model scores every building type from the current global/economy state with a plain MLP
/// (no per-candidate ranking, unlike BuildLocationModel): y = W @ x + b per layer, ReLU between
/// hidden layers, mirroring the numpy reference forward in extras/beowulf-train/export.py
/// (numpy_forward_buildorder). Weights are loaded from the compact little-endian ".bin" format
/// also written by that pipeline, so the core library needs no npz/json/zlib dependencies.
class BuildOrderModel
{
public:
    BuildOrderModel() = default;

    /// Load the binary model (<prefix>.bin). Returns false if the file is missing or malformed;
    /// on failure the model stays unloaded.
    bool Load(const boost::filesystem::path& file);

    bool IsLoaded() const { return loaded_; }

    unsigned GetGlobalDim() const { return globalDim_; }
    unsigned GetNumBuildingTypes() const { return numBuildingTypes_; }

    /// Score every building type given the current build-order observation. Returns
    /// GetNumBuildingTypes() scores, or an empty vector if the model is not loaded or the
    /// observation dimensions do not match.
    std::vector<float> Score(const Observation& obs) const;

    /// Building types ordered by descending model score (best first). Empty if the model isn't
    /// loaded or the observation doesn't match.
    std::vector<BuildingType> RankBuildingTypes(const Observation& obs) const;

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
    unsigned numBuildingTypes_ = 0;
    std::vector<Layer> layers_;
};

} // namespace beowulf
