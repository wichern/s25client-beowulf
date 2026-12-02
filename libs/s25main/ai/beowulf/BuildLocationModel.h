// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/beowulf/Observation.h"
#include "gameTypes/BuildingType.h"
#include "gameTypes/MapCoordinates.h"

#include <boost/filesystem/path.hpp>

#include <vector>

namespace beowulf {

/// @brief Loads and evaluates a build-location scoring MLP trained by the extras/beowulf pipeline.
///
/// The model scores each candidate location of an Observation with a permutation-invariant,
/// shared MLP over the concatenation [global ++ candidate (++ building embedding)]. It mirrors
/// the numpy reference forward in extras/beowulf/common/export.py (y = W @ x + b per layer, ReLU
/// between hidden layers). Weights are loaded from the compact little-endian ".bin" format also
/// written by that pipeline, so the core library needs no npz/json/zlib dependencies.
class BuildLocationModel
{
public:
    BuildLocationModel() = default;

    /// Load the binary model (<prefix>.bin). Returns false if the file is missing or malformed;
    /// on failure the model stays unloaded.
    bool load(const boost::filesystem::path& file);

    bool isLoaded() const { return loaded_; }
    /// Observation layout the model was trained with.
    FeatureVersion getFeatureVersion() const { return featureVersion_; }

    unsigned getGlobalDim() const { return globalDim_; }
    unsigned getCandidateDim() const { return candidateDim_; }
    bool usesBuildingEmbedding() const { return useEmbed_; }

    /// score every candidate of the observation. Returns obs.numCandidates scores, or an empty
    /// vector if the model is not loaded or the observation dimensions do not match.
    std::vector<float> score(const Observation& obs, BuildingType type) const;

    /// Index of the highest scoring candidate, or -1 if no selection is possible.
    int selectCandidate(const Observation& obs, BuildingType type) const;

    /// Pick the MapPoint of the best candidate. candidatePoints must be parallel to the
    /// observation candidates (as returned by GameObserver::BuildLocations). Returns
    /// MapPoint::invalid() if no selection is possible.
    MapPoint selectBuildLocation(const Observation& obs, BuildingType type,
                                 const std::vector<MapPoint>& candidatePoints) const;

private:
    struct Layer
    {
        unsigned inDim = 0;
        unsigned outDim = 0;
        std::vector<float> weights; //< row-major [outDim, inDim]
        std::vector<float> bias;    //< [outDim]
    };

    /// Forward pass for a single candidate; returns its raw score.
    float scoreCandidate(const Observation& obs, unsigned candidateIdx, BuildingType type) const;

    bool loaded_ = false;
    FeatureVersion featureVersion_ = FeatureVersion::V5;
    unsigned globalDim_ = 0;
    unsigned candidateDim_ = 0;
    unsigned embedDim_ = 0;
    unsigned numBuildingTypes_ = 0;
    bool useEmbed_ = false;
    std::vector<Layer> layers_;
    std::vector<float> embed_; //< row-major [numBuildingTypes_, embedDim_]
};

} // namespace beowulf
