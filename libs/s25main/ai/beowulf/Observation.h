// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>
#include <vector>

namespace beowulf {

/// Layout of the observation vectors produced by GameObserver. Every model file states the layout it
/// was trained with (model files of format version 1 predate this field and use V5).
enum class FeatureVersion : uint32_t
{
    V5 = 5,
    V6 = 6,
    V7 = 7,
    V8 = 8,
};
constexpr bool isSupportedFeatureVersion(uint32_t version)
{
    return version >= static_cast<uint32_t>(FeatureVersion::V5) && version <= static_cast<uint32_t>(FeatureVersion::V8);
}

/// @brief Observation structure for the game environment.
struct Observation
{
    std::vector<float> global;
    std::vector<float> candidates;

    uint32_t numCandidates;
    uint32_t candidateFeatureDim;
};

} // namespace beowulf
