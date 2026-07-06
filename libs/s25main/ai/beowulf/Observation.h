// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <vector>
#include <cstdint>

namespace beowulf {

/// @brief Observation structure for the game environment.
struct Observation
{
    std::vector<float> global;
    std::vector<float> candidates;

    uint32_t numCandidates;
    uint32_t candidateFeatureDim;
};

} // namespace beowulf
