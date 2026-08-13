// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/beowulf/GameStateCollector.h"
#include "gameTypes/GameSettingTypes.h"
#include "gameTypes/MapCoordinates.h"

#include <boost/nowide/filesystem.hpp>

#include <string>

class GlobalGameSettings;

// @todo: define max num candidates, max num global features, max num candidate features, etc. and use them to preallocate the vectors in the DatasetWriter
class DatasetWriter
{
public:
    DatasetWriter() = default;
    ~DatasetWriter() = default;

    void Begin();
    void AddBuildLocationSample(BuildingType type, const beowulf::Observation& obs, unsigned candidateIndex);
    void Finish(const boost::filesystem::path& output_directory, const std::string& basename, const GlobalGameSettings& settings);

private:    
    std::vector<unsigned> buildingTypes_;
    std::vector<std::vector<float>> global_observations_;
    std::vector<std::vector<std::vector<float>>> candidate_observations_;
    std::vector<unsigned> valid_candidate_counts_;
    std::vector<unsigned> candidateIndices_;
};
