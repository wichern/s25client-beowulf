// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/beowulf/Observation.h"

#include "helpers/EnumArray.h"
#include "gameTypes/BuildingType.h"

#include "nlohmann/json_fwd.hpp"
#include <boost/filesystem/path.hpp>

#include <string>
#include <vector>

class GlobalGameSettings;

// Collects build-location and build-order samples during a replay simulation and dumps them as
// numpy .npz datasets (plus .json files with metadata and game settings).
//
// BuildLocation: each sample corresponds to a single build decision. The candidates are stored as a
// list of feature vectors of which exactly one is the chosen (i.e. actually built) location. Because
// the number of candidates varies per sample, the candidate array is padded to the maximum number of
// candidates across all samples and the real count is stored in "valid_count".
//
// Layout of the resulting build_location .npz:
//   building_type    uint32  [N]
//   global           float32 [N, G]
//   candidates       float32 [N, C_max, F]   (zero padded)
//   valid_count      uint32  [N]
//   chosen_candidate uint32  [N]
//
// BuildOrder: each sample corresponds to a single "what to build next" decision. There are no
// candidates (it's a plain classification over building types), just the global state and the
// building type that was actually built -- or beowulf::BuildOrderNoOpIndex if the player built
// nothing in that decision interval (see main.cpp).
//
// Layout of the resulting build_order .npz:
//   global           float32 [N, G]
//   chosen_building  uint32  [N]   (BuildingType value, or BuildOrderNoOpIndex = "build nothing")
//   gf               uint32  [N]   (game frame of the observation)
//   player_id        uint32  [N]
//
// Both files additionally contain the per-player economy metrics time series (see
// beowulf::EconomyMetric; names in the .json "metric_names"), used to weight samples for AWR:
//   metrics          float32 [T, P, M]  (sampled every BuildOrderDecisionIntervalGf)
//   metrics_gf       uint32  [T]
// The build_location .npz also has "gf" and "player_id" per sample for that purpose.
class DatasetWriter
{
public:
    DatasetWriter() = default;
    ~DatasetWriter() = default;

    void begin();
    /// Observation layout (beowulf::FeatureVersion), stored in the .json metadata.
    void setFeatureVersion(unsigned featureVersion) { featureVersion_ = featureVersion; }
    void addBuildLocationSample(BuildingType type, const beowulf::Observation& obs, unsigned chosenCandidateIndex,
                                unsigned gf, unsigned playerId);
    /// Record one step of the metrics time series: 'metrics' holds numPlayers * NumEconomyMetrics
    /// values (player-major).
    void addMetricsStep(unsigned gf, std::vector<float> metrics);
    /// Drop every sample and metrics step at or after `gf` (data after a replay desync).
    void truncate(unsigned gf);
    /// Keep only the samples of these players (e.g. the human ones).
    void keepPlayers(const std::vector<bool>& keep);
    /// Count a build-location decision that could not become a sample because the chosen point was
    /// not among the candidates (or no search center existed). Written to the .json metadata.
    void addDroppedBuildLocationSample(BuildingType type) { ++droppedBuildLocationSamples_[type]; }
    /// Total number of dropped build-location decisions.
    unsigned getNumDroppedBuildLocationSamples() const;
    unsigned getNumBuildLocationSamples() const { return static_cast<unsigned>(samples_.size()); }
    /// Players of the game (index = player id) as stored in the .json metadata.
    struct PlayerDesc
    {
        std::string name;
        std::string ai;
    };
    void setPlayers(std::vector<PlayerDesc> players) { players_ = std::move(players); }
    void addBuildOrderSample(BuildingType chosenType, const beowulf::Observation& obs, unsigned gf, unsigned playerId);
    void addBuildOrderNoOpSample(const beowulf::Observation& obs, unsigned gf, unsigned playerId);

    void finishBuildLocation(const boost::filesystem::path& output_directory, const std::string& basename,
                             const GlobalGameSettings& settings);
    void finishBuildOrder(const boost::filesystem::path& output_directory, const std::string& basename,
                          const GlobalGameSettings& settings);

private:
    struct BuildLocationSample
    {
        unsigned buildingType = 0;
        std::vector<float> global;
        std::vector<float> candidates; // flat, numCandidates * candidateFeatureDim
        unsigned numCandidates = 0;
        unsigned candidateFeatureDim = 0;
        unsigned chosenCandidate = 0;
        unsigned gf = 0;
        unsigned playerId = 0;
    };

    struct BuildOrderSample
    {
        std::vector<float> global;
        unsigned chosenBuilding = 0;
        unsigned gf = 0;
        unsigned playerId = 0;
    };

    void addBuildOrderSample(unsigned label, const beowulf::Observation& obs, unsigned gf, unsigned playerId);

    std::vector<BuildLocationSample> samples_;
    std::vector<BuildOrderSample> buildOrderSamples_;
    std::vector<PlayerDesc> players_;
    std::vector<unsigned> metricsGf_;
    std::vector<float> metrics_; // [T, P, M] flattened
    helpers::EnumArray<unsigned, BuildingType> droppedBuildLocationSamples_{};

    void writeMetrics(const std::string& npzFile) const;
    unsigned featureVersion_ = 5;
    void addMetricsMetadata(nlohmann::json& j) const;
};
