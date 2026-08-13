// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DatasetWriter.h"

#include "GlobalGameSettings.h"

#include "cnpy.h"
#include "nlohmann/json.hpp"

#include <fstream>

void DatasetWriter::Begin()
{
    buildingTypes_.clear();
    global_observations_.clear();
    candidateIndices_.clear();
}

void DatasetWriter::AddBuildLocationSample(BuildingType type, const beowulf::Observation& obs, unsigned candidateIndex)
{
    buildingTypes_.push_back(type);
    observations_.push_back(obs);
    candidateIndices_.push_back(candidateIndex);
}

void DatasetWriter::Finish(const boost::filesystem::path& output_directory, const std::string& basename, const GlobalGameSettings& settings)
{
    // Save the settings and metadata to a JSON file
    nlohmann::json j;
    j["settings"] = settings;
    j["metadata"]["num_samples"] = buildingTypes_.size();

    if (!observations_.empty())
    {
        j["metadata"]["global_size"] = observations_.front().global.size();
        j["metadata"]["num_candidates"] = observations_.front().candidates.size();
        j["metadata"]["candidate_size"] = observations_.front().candidates.empty() ? 0 : observations_.front().candidates.front().size();
    }

    std::ofstream ofs(output_directory / (basename + ".json"));
    ofs << j.dump(4);

    // Save the observations to a .npz file
    std::vector<float> obs_data;
    for (const auto& obs : observations_)
    {
        obs_data.insert(obs_data.end(), obs.global.begin(), obs.global.end());
        for (const auto& candidate : obs.candidates)
            obs_data.insert(obs_data.end(), candidate.begin(), candidate.end());
    }

    std::vector<unsigned> building_type_data;
    building_type_data.reserve(buildingTypes_.size());
    for (const auto type : buildingTypes_)
        building_type_data.push_back(static_cast<unsigned>(type));

    const auto globalSize = observations_.empty() ? 0u : static_cast<unsigned>(observations_.front().global.size());
    const auto numCandidates = observations_.empty() ? 0u : static_cast<unsigned>(observations_.front().candidates.size());
    const auto candidateSize = (observations_.empty() || observations_.front().candidates.empty()) ? 0u
                                                                                                      : static_cast<unsigned>(observations_.front().candidates.front().size());
    const auto sampleWidth = globalSize + numCandidates * candidateSize;

    const std::string npzFile = (output_directory / (basename + ".npz")).string();
    cnpy::npz_save(npzFile, "observations", obs_data.data(), {observations_.size(), static_cast<size_t>(sampleWidth)}, "w");
    cnpy::npz_save(npzFile, "building_types", building_type_data.data(), {building_type_data.size()}, "a");
    cnpy::npz_save(npzFile, "candidate_indices", candidateIndices_.data(), {candidateIndices_.size()}, "a");
}


