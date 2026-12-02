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

/// Beowulf asks the build-order model for a decision every this many GFs. replay-data-extraction samples the
/// training data (incl. "build nothing" decisions) at the same cadence, so both must stay in sync.
constexpr unsigned BuildOrderDecisionIntervalGf = 50;

/// Output/label index of the extra "build nothing now" (noOp) class, directly after the last
/// BuildingType value. Models with getNumBuildingTypes() == BuildOrderNoOpIndex + 1 have it.
constexpr unsigned BuildOrderNoOpIndex = helpers::NumEnumValues_v<BuildingType>;

/// @brief Loads and evaluates a build-order classifier MLP trained by the extras/beowulf pipeline.
///
/// The model scores every building type from the current global/economy state with a plain MLP
/// (no per-candidate ranking, unlike BuildLocationModel): y = W @ x + b per layer, ReLU between
/// hidden layers, mirroring the numpy reference forward in extras/beowulf/common/export.py
/// (numpy_forward_buildorder). Weights are loaded from the compact little-endian ".bin" format
/// also written by that pipeline, so the core library needs no npz/json/zlib dependencies.
class BuildOrderModel
{
public:
    BuildOrderModel() = default;

    /// Load the binary model (<prefix>.bin). Returns false if the file is missing or malformed;
    /// on failure the model stays unloaded.
    bool load(const boost::filesystem::path& file);

    bool isLoaded() const { return loaded_; }
    /// Observation layout the model was trained with.
    FeatureVersion getFeatureVersion() const { return featureVersion_; }

    unsigned getGlobalDim() const { return globalDim_; }
    unsigned getNumBuildingTypes() const { return numBuildingTypes_; }

    /// score every building type given the current build-order observation. Returns
    /// getNumBuildingTypes() scores, or an empty vector if the model is not loaded or the
    /// observation dimensions do not match.
    std::vector<float> score(const Observation& obs) const;

    /// Whether the model has the extra noOp ("build nothing now") output.
    bool hasNoOp() const { return numBuildingTypes_ == BuildOrderNoOpIndex + 1; }

    /// Probability that anything should be built now: 1 - softmax(scores)[noOp], i.e. noOp is
    /// compared against the *sum* of all building types, not against each type individually
    /// (the latter would almost never build, since the build mass is spread over ~40 types).
    /// 1 for models without noOp output, 0 for empty scores.
    float buildProbability(const std::vector<float>& scores) const;

    /// Building types ordered by descending model score (best first), without the noOp output
    /// (whether to build at all is decided via buildProbability()).
    /// Empty if the model isn't loaded or the observation doesn't match.
    std::vector<BuildingType> rankBuildingTypes(const Observation& obs) const;
    /// Same, for scores already computed via score().
    std::vector<BuildingType> rankBuildingTypes(const std::vector<float>& scores) const;

private:
    struct Layer
    {
        unsigned inDim = 0;
        unsigned outDim = 0;
        std::vector<float> weights; //< row-major [outDim, inDim]
        std::vector<float> bias;    //< [outDim]
    };

    bool loaded_ = false;
    FeatureVersion featureVersion_ = FeatureVersion::V5;
    unsigned globalDim_ = 0;
    unsigned numBuildingTypes_ = 0;
    std::vector<Layer> layers_;
};

} // namespace beowulf
