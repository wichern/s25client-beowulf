// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/beowulf/Observation.h"

#include "gameTypes/BuildingType.h"

#include <boost/filesystem/path.hpp>

#include <string>
#include <vector>

class GlobalGameSettings;

// Collects build-location samples during a replay simulation and dumps them as a numpy .npz dataset
// (plus a .json file with metadata and game settings).
//
// Each sample corresponds to a single build decision. The candidates are stored as a list of feature
// vectors of which exactly one is the chosen (i.e. actually built) location. Because the number of
// candidates varies per sample, the candidate array is padded to the maximum number of candidates
// across all samples and the real count is stored in "valid_count".
//
// Layout of the resulting .npz:
//   building_type    uint32  [N]
//   global           float32 [N, G]
//   candidates       float32 [N, C_max, F]   (zero padded)
//   valid_count      uint32  [N]
//   chosen_candidate uint32  [N]
class DatasetWriter
{
public:
    DatasetWriter() = default;
    ~DatasetWriter() = default;

    void Begin();
    void AddBuildLocationSample(BuildingType type, const beowulf::Observation& obs, unsigned chosenCandidateIndex);
    void Finish(const boost::filesystem::path& output_directory, const std::string& basename, const GlobalGameSettings& settings);

private:
    struct BuildLocationSample
    {
        unsigned buildingType = 0;
        std::vector<float> global;
        std::vector<float> candidates; // flat, numCandidates * candidateFeatureDim
        unsigned numCandidates = 0;
        unsigned candidateFeatureDim = 0;
        unsigned chosenCandidate = 0;
    };

    std::vector<BuildLocationSample> samples_;
};
