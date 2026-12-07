// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DatasetWriter.h"
#include "EconomyMetrics.h"
#include "ai/beowulf/BuildOrderModel.h"

#include "GlobalGameSettings.h"
#include "addons/Addon.h"

#include "cnpy.h"
#include "nlohmann/json.hpp"

#include <algorithm>
#include <cstdint>
#include <fstream>

namespace {
nlohmann::json settingsToJson(const GlobalGameSettings& settings)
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
        addons.push_back(
          {{"id", static_cast<unsigned>(addon->getId())}, {"name", addon->getName()}, {"status", status}});
    }
    j["addons"] = std::move(addons);
    return j;
}
} // namespace

void DatasetWriter::begin()
{
    samples_.clear();
    buildOrderSamples_.clear();
    metricsGf_.clear();
    metrics_.clear();
}

void DatasetWriter::truncate(unsigned gf)
{
    samples_.erase(std::remove_if(samples_.begin(), samples_.end(), [gf](const auto& s) { return s.gf >= gf; }),
                   samples_.end());
    buildOrderSamples_.erase(std::remove_if(buildOrderSamples_.begin(), buildOrderSamples_.end(),
                                            [gf](const auto& s) { return s.gf >= gf; }),
                             buildOrderSamples_.end());
    if(!metricsGf_.empty())
    {
        const size_t stepSize = metrics_.size() / metricsGf_.size();
        size_t keep = 0;
        while(keep < metricsGf_.size() && metricsGf_[keep] < gf)
            ++keep;
        metricsGf_.resize(keep);
        metrics_.resize(keep * stepSize);
    }
}

void DatasetWriter::keepPlayers(const std::vector<bool>& keep)
{
    const auto drop = [&keep](unsigned player) { return player >= keep.size() || !keep[player]; };
    samples_.erase(std::remove_if(samples_.begin(), samples_.end(), [&](const auto& s) { return drop(s.playerId); }),
                   samples_.end());
    buildOrderSamples_.erase(std::remove_if(buildOrderSamples_.begin(), buildOrderSamples_.end(),
                                            [&](const auto& s) { return drop(s.playerId); }),
                             buildOrderSamples_.end());
}

void DatasetWriter::addMetricsStep(unsigned gf, std::vector<float> metrics)
{
    metricsGf_.push_back(gf);
    metrics_.insert(metrics_.end(), metrics.begin(), metrics.end());
}

void DatasetWriter::addMetricsMetadata(nlohmann::json& j) const
{
    j["metadata"]["metric_names"] = beowulf::getEconomyMetricNames();
    nlohmann::json players = nlohmann::json::array();
    for(unsigned i = 0; i < players_.size(); ++i)
        players.push_back({{"id", i}, {"name", players_[i].name}, {"ai", players_[i].ai}});
    j["metadata"]["players"] = std::move(players);
}

void DatasetWriter::writeMetrics(const std::string& npzFile) const
{
    const size_t numSteps = metricsGf_.size();
    const size_t numMetrics = beowulf::NumEconomyMetrics;
    const size_t numPlayers = numSteps ? metrics_.size() / (numSteps * numMetrics) : players_.size();
    cnpy::npz_save(npzFile, "metrics", metrics_.data(), {numSteps, numPlayers, numMetrics}, "a");
    cnpy::npz_save(npzFile, "metrics_gf", metricsGf_.data(), {numSteps}, "a");
}

void DatasetWriter::addBuildLocationSample(BuildingType type, const beowulf::Observation& obs,
                                           unsigned chosenCandidateIndex, unsigned gf, unsigned playerId)
{
    BuildLocationSample sample;
    sample.buildingType = static_cast<unsigned>(type);
    sample.global = obs.global;
    sample.candidates = obs.candidates;
    sample.numCandidates = obs.numCandidates;
    sample.candidateFeatureDim = obs.candidateFeatureDim;
    sample.chosenCandidate = chosenCandidateIndex;
    sample.gf = gf;
    sample.playerId = playerId;
    samples_.push_back(std::move(sample));
}

void DatasetWriter::addBuildOrderSample(BuildingType chosenType, const beowulf::Observation& obs, unsigned gf,
                                        unsigned playerId)
{
    addBuildOrderSample(static_cast<unsigned>(chosenType), obs, gf, playerId);
}

void DatasetWriter::addBuildOrderNoOpSample(const beowulf::Observation& obs, unsigned gf, unsigned playerId)
{
    addBuildOrderSample(beowulf::BuildOrderNoOpIndex, obs, gf, playerId);
}

void DatasetWriter::addBuildOrderSample(unsigned label, const beowulf::Observation& obs, unsigned gf, unsigned playerId)
{
    BuildOrderSample sample;
    sample.global = obs.global;
    sample.chosenBuilding = label;
    sample.gf = gf;
    sample.playerId = playerId;
    buildOrderSamples_.push_back(std::move(sample));
}

unsigned DatasetWriter::getNumDroppedBuildLocationSamples() const
{
    unsigned sum = 0;
    for(unsigned count : droppedBuildLocationSamples_)
        sum += count;
    return sum;
}

void DatasetWriter::finishBuildLocation(const boost::filesystem::path& output_directory, const std::string& basename,
                                        const GlobalGameSettings& settings)
{
    const size_t numSamples = samples_.size();

    // Determine the (constant) global and candidate feature dimensions and the maximum number of
    // candidates so we can pad the candidate array to a rectangular shape.
    uint32_t globalSize = 0;
    uint32_t candidateFeatureDim = 0;
    uint32_t maxCandidates = 0;
    for(const auto& sample : samples_)
    {
        globalSize = std::max(globalSize, static_cast<uint32_t>(sample.global.size()));
        candidateFeatureDim = std::max(candidateFeatureDim, sample.candidateFeatureDim);
        maxCandidates = std::max(maxCandidates, sample.numCandidates);
    }

    // Save the settings and metadata to a JSON file.
    nlohmann::json j;
    j["settings"] = settingsToJson(settings);
    j["metadata"]["num_samples"] = numSamples;
    j["metadata"]["global_size"] = globalSize;
    j["metadata"]["feature_version"] = featureVersion_;
    j["metadata"]["candidate_feature_dim"] = candidateFeatureDim;
    j["metadata"]["max_candidates"] = maxCandidates;
    // Decisions without a sample (chosen point not among the candidates), indexed by BuildingType.
    j["metadata"]["num_dropped_samples"] = getNumDroppedBuildLocationSamples();
    j["metadata"]["dropped_samples_per_type"] =
      std::vector<unsigned>(droppedBuildLocationSamples_.begin(), droppedBuildLocationSamples_.end());
    addMetricsMetadata(j);

    std::ofstream ofs(output_directory / (basename + ".json"));
    ofs << j.dump(4);

    // Assemble the per-sample arrays.
    std::vector<uint32_t> buildingType(numSamples);
    std::vector<uint32_t> validCount(numSamples);
    std::vector<uint32_t> chosenCandidate(numSamples);
    std::vector<uint32_t> gfs(numSamples);
    std::vector<uint32_t> playerIds(numSamples);
    std::vector<float> global(numSamples * globalSize, 0.0f);
    std::vector<float> candidates(numSamples * maxCandidates * candidateFeatureDim, 0.0f);

    for(size_t i = 0; i < numSamples; ++i)
    {
        const BuildLocationSample& sample = samples_[i];
        buildingType[i] = sample.buildingType;
        validCount[i] = sample.numCandidates;
        chosenCandidate[i] = sample.chosenCandidate;
        gfs[i] = sample.gf;
        playerIds[i] = sample.playerId;

        std::copy(sample.global.begin(), sample.global.end(), global.begin() + i * globalSize);

        // Copy candidate by candidate so shorter samples are zero padded to candidateFeatureDim.
        const size_t sampleBase = i * maxCandidates * candidateFeatureDim;
        for(unsigned c = 0; c < sample.numCandidates; ++c)
        {
            const size_t srcBase = c * sample.candidateFeatureDim;
            const size_t dstBase = sampleBase + c * candidateFeatureDim;
            for(unsigned f = 0; f < sample.candidateFeatureDim; ++f)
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
    cnpy::npz_save(npzFile, "gf", gfs.data(), {numSamples}, "a");
    cnpy::npz_save(npzFile, "player_id", playerIds.data(), {numSamples}, "a");
    writeMetrics(npzFile);
}

void DatasetWriter::finishBuildOrder(const boost::filesystem::path& output_directory, const std::string& basename,
                                     const GlobalGameSettings& settings)
{
    const size_t numSamples = buildOrderSamples_.size();

    uint32_t globalSize = 0;
    for(const auto& sample : buildOrderSamples_)
        globalSize = std::max(globalSize, static_cast<uint32_t>(sample.global.size()));

    nlohmann::json j;
    j["settings"] = settingsToJson(settings);
    j["metadata"]["num_samples"] = numSamples;
    j["metadata"]["global_size"] = globalSize;
    j["metadata"]["feature_version"] = featureVersion_;
    j["metadata"]["num_classes"] = beowulf::BuildOrderNoOpIndex + 1;
    j["metadata"]["noop_label"] = beowulf::BuildOrderNoOpIndex;
    j["metadata"]["decision_interval_gf"] = beowulf::BuildOrderDecisionIntervalGf;
    addMetricsMetadata(j);

    std::ofstream ofs(output_directory / (basename + ".json"));
    ofs << j.dump(4);

    std::vector<uint32_t> chosenBuilding(numSamples);
    std::vector<uint32_t> gfs(numSamples);
    std::vector<uint32_t> playerIds(numSamples);
    std::vector<float> global(numSamples * globalSize, 0.0f);

    for(size_t i = 0; i < numSamples; ++i)
    {
        const BuildOrderSample& sample = buildOrderSamples_[i];
        chosenBuilding[i] = sample.chosenBuilding;
        gfs[i] = sample.gf;
        playerIds[i] = sample.playerId;
        std::copy(sample.global.begin(), sample.global.end(), global.begin() + i * globalSize);
    }

    const std::string npzFile = (output_directory / (basename + ".npz")).string();
    cnpy::npz_save(npzFile, "global", global.data(), {numSamples, static_cast<size_t>(globalSize)}, "w");
    cnpy::npz_save(npzFile, "chosen_building", chosenBuilding.data(), {numSamples}, "a");
    cnpy::npz_save(npzFile, "gf", gfs.data(), {numSamples}, "a");
    cnpy::npz_save(npzFile, "player_id", playerIds.data(), {numSamples}, "a");
    writeMetrics(npzFile);
}
