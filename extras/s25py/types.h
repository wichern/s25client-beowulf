// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "gameTypes/BuildingType.h"

#include <vector>

namespace s25py {

enum class ActionType : int
{
    SetBuildingSite = 0,
};

enum class ObservationType : int
{
    Strategic = 0,
    BuildOrder,
    BuildLocation,
    Combat
};

struct Action
{
    ActionType type;
    int arg0;
    int arg1;
    int arg2;
};

struct StepResult
{
    float reward;
    bool terminated; // True if the episode has ended (e.g., game over)
    bool truncated;  // True if the episode was truncated (e.g., time limit reached)
};

/// @brief Observation structure for the game environment.
/// @details
/// Examples
///   - global features: shape = {64} (64 features)
///   - build location candidates: shape = {128, 32} (128 candidates, each with 32 features)
///   - map observation: shape = {64, 64, 10} (64x64 map with 10 channels)
struct Observation
{
    std::vector<float> data;
    std::vector<unsigned> shape;

    // For observations with variable number of valid entries (e.g., build location candidates)
    // when -1, the entry is invalid and should be ignored.
    int validCount = -1;
};

} // namespace s25py