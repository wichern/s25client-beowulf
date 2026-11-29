// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "helpers/EnumArray.h"
#include "gameTypes/BuildingType.h"
#include <boost/optional.hpp>
#include <vector>

class AIInterface;
struct BuildingCount;

namespace beowulf {

/// @brief Rule-based soldier-supply safeguard, applied on top of the BuildOrder model.
///
/// In run2 (see extras/beowulf/AGENTS.md) Beowulf's soldier count stayed at its start value for the
/// whole game: the BuildOrder model's argmax never picks one-off essential buildings (brewery: 0.24 %
/// of AIJH's labels) and the food/iron chain stayed far behind AIJH's. Once the player has a military
/// building, this forces (one at a time) the first missing building of a simplified version of
/// AIJH's BuildingPlanner minimums for mines, food, iron, weapons, beer and coins, gated by game time roughly
/// like AIJH builds them. Every type is retried at most every RetryIntervalGf, so a type that can't be
/// placed (e.g. no mine spot) doesn't block the others.
///
/// Shared by beowulf::Beowulf (runtime) and s25py::PpoPlayer (PPO training, via its action mask) so
/// training and runtime behave the same.
class SupplyGuard
{
public:
    SupplyGuard();

    /// Type to build now, if any.
    boost::optional<BuildingType> GetForcedBuilding(const AIInterface& aii, unsigned gf) const;
    /// GetForcedBuilding()'s `type` was (tried to be) queued at `gf`.
    void NoteAttempt(BuildingType type, unsigned gf) { lastAttemptGf_[type] = gf; }

    /// The pure rule: missing types in priority order for the given counts (buildings + sites) at
    /// `gf`, ignoring retry timers and whether a type is enabled.
    static std::vector<BuildingType> GetMissing(const BuildingCount& counts, unsigned gf);

    static constexpr unsigned RetryIntervalGf = 500;
    static constexpr unsigned MinesFromGf = 6000;
    static constexpr unsigned IronFromGf = 15000;
    static constexpr unsigned BeerFromGf = 25000;

private:
    helpers::EnumArray<unsigned, BuildingType> lastAttemptGf_;
};

} // namespace beowulf
