// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DatasetWriter.h"

#include "GlobalGameSettings.h"
#include "addons/Addon.h"

#include "cnpy.h"
#include "nlohmann/json.hpp"

#include <algorithm>
#include <cstdint>
#include <fstream>

namespace {
nlohmann::json SettingsToJson(const GlobalGameSettings& settings)
{
    nlohmann::json j;
    j["speed"] = static_cast<unsigned>(settings.speed);
    j["objective"] = static_cast<unsigned>(settings.objective);
    j["startWares"] = static_cast<unsigned>(settings.startWares);
    j["lockedTeams"] = settings.lockedTeams;
    j["exploration"] = static_cast<unsigned>(settings.exploration);
    j["teamView"] = settings.teamView;
    j["randomStartPosition"] = settings.randomStartPosition;

    nlohmann::json addons = nlohmann::json::array();
    for(unsigned i = 0; i < settings.getNumAddons(); ++i)
    {
        unsigned status = 0;
        const Addon* addon = settings.getAddon(i, status);
        if(!addon)
            continue;
        addons.push_back({{"id", static_cast<unsigned>(addon->getId())}, {"name", addon->getName()}, {"status", status}});
    }
    j["addons"] = std::move(addons);
    return j;
}
} // namespace

void DatasetWriter::Begin()
{
    samples_.clear();
    buildOrderSamples_.clear();
}

void DatasetWriter::AddBuildLocationSample(BuildingType type, const beowulf::Observation& obs, unsigned chosenCandidateIndex)
{
    BuildLocationSample sample;
    sample.buildingType = static_cast<unsigned>(type);
    sample.global = obs.global;
    sample.candidates = obs.candidates;
    sample.numCandidates = obs.numCandidates;
    sample.candidateFeatureDim = obs.candidateFeatureDim;
    sample.chosenCandidate = chosenCandidateIndex;
    samples_.push_back(std::move(sample));
}

void DatasetWriter::AddBuildOrderSample(BuildingType chosenType, const beowulf::Observation& obs)
{
    BuildOrderSample sample;
    sample.global = obs.global;
    sample.chosenBuilding = static_cast<unsigned>(chosenType);
    buildOrderSamples_.push_back(std::move(sample));
}

void DatasetWriter::FinishBuildLocation(const boost::filesystem::path& output_directory, const std::string& basename, const GlobalGameSettings& settings)
{
    const size_t numSamples = samples_.size();

    // Determine the (constant) global and candidate feature dimensions and the maximum number of
    // candidates so we can pad the candidate array to a rectangular shape.
    uint32_t globalSize = 0;
    uint32_t candidateFeatureDim = 0;
    uint32_t maxCandidates = 0;
    for (const auto& sample : samples_)
    {
        globalSize = std::max(globalSize, static_cast<uint32_t>(sample.global.size()));
        candidateFeatureDim = std::max(candidateFeatureDim, sample.candidateFeatureDim);
        maxCandidates = std::max(maxCandidates, sample.numCandidates);
    }

    // Save the settings and metadata to a JSON file.
    nlohmann::json j;
    j["settings"] = SettingsToJson(settings);
    j["metadata"]["num_samples"] = numSamples;
    j["metadata"]["global_size"] = globalSize;
    j["metadata"]["candidate_feature_dim"] = candidateFeatureDim;
    j["metadata"]["max_candidates"] = maxCandidates;

    std::ofstream ofs(output_directory / (basename + ".json"));
    ofs << j.dump(4);

    // Assemble the per-sample arrays.
    std::vector<uint32_t> buildingType(numSamples);
    std::vector<uint32_t> validCount(numSamples);
    std::vector<uint32_t> chosenCandidate(numSamples);
    std::vector<float> global(numSamples * globalSize, 0.0f);
    std::vector<float> candidates(numSamples * maxCandidates * candidateFeatureDim, 0.0f);

    for (size_t i = 0; i < numSamples; ++i)
    {
        const BuildLocationSample& sample = samples_[i];
        buildingType[i] = sample.buildingType;
        validCount[i] = sample.numCandidates;
        chosenCandidate[i] = sample.chosenCandidate;

        std::copy(sample.global.begin(), sample.global.end(), global.begin() + i * globalSize);

        // Copy candidate by candidate so shorter samples are zero padded to candidateFeatureDim.
        const size_t sampleBase = i * maxCandidates * candidateFeatureDim;
        for (unsigned c = 0; c < sample.numCandidates; ++c)
        {
            const size_t srcBase = c * sample.candidateFeatureDim;
            const size_t dstBase = sampleBase + c * candidateFeatureDim;
            for (unsigned f = 0; f < sample.candidateFeatureDim; ++f)
                candidates[dstBase + f] = sample.candidates[srcBase + f];
        }
    }

    const std::string npzFile = (output_directory / (basename + ".npz")).string();
    cnpy::npz_save(npzFile, "building_type", buildingType.data(), {numSamples}, "w");
    cnpy::npz_save(npzFile, "global", global.data(), {numSamples, static_cast<size_t>(globalSize)}, "a");
    cnpy::npz_save(npzFile, "candidates", candidates.data(),
                   {numSamples, static_cast<size_t>(maxCandidates), static_cast<size_t>(candidateFeatureDim)}, "a");
    cnpy::npz_save(npzFile, "valid_count", validCount.data(), {numSamples}, "a");
    cnpy::npz_save(npzFile, "chosen_candidate", chosenCandidate.data(), {numSamples}, "a");
}

void DatasetWriter::FinishBuildOrder(const boost::filesystem::path& output_directory, const std::string& basename, const GlobalGameSettings& settings)
{
    const size_t numSamples = buildOrderSamples_.size();

    uint32_t globalSize = 0;
    for (const auto& sample : buildOrderSamples_)
        globalSize = std::max(globalSize, static_cast<uint32_t>(sample.global.size()));

    nlohmann::json j;
    j["settings"] = SettingsToJson(settings);
    j["metadata"]["num_samples"] = numSamples;
    j["metadata"]["global_size"] = globalSize;

    std::ofstream ofs(output_directory / (basename + ".json"));
    ofs << j.dump(4);

    std::vector<uint32_t> chosenBuilding(numSamples);
    std::vector<float> global(numSamples * globalSize, 0.0f);

    for (size_t i = 0; i < numSamples; ++i)
    {
        const BuildOrderSample& sample = buildOrderSamples_[i];
        chosenBuilding[i] = sample.chosenBuilding;
        std::copy(sample.global.begin(), sample.global.end(), global.begin() + i * globalSize);
    }

    const std::string npzFile = (output_directory / (basename + ".npz")).string();
    cnpy::npz_save(npzFile, "global", global.data(), {numSamples, static_cast<size_t>(globalSize)}, "w");
    cnpy::npz_save(npzFile, "chosen_building", chosenBuilding.data(), {numSamples}, "a");
}
