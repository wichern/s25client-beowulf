// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "gameTypes/BuildingType.h"
#include <boost/optional.hpp>
#include <limits>

class AIInterface;

namespace beowulf {

/// @brief Rule-based early-expansion safeguard, applied on top of the BuildOrder model.
///
/// In run1 (see extras/beowulf/AGENTS.md) Beowulf often stalled at the start: it either built no
/// military building at all or queued several watchtowers/fortresses at once, none of which got
/// finished before AIJH had expanded with cheap barracks/guardhouses. As long as the player has no
/// finished military building, this
///  - forces a cheap military building (barracks, else guardhouse) unless one is already under
///    construction, and
///  - blocks the expensive ones (watchtower, fortress).
///
/// Shared by beowulf::Beowulf (runtime) and s25py::PpoPlayer (PPO training, via its action mask) so
/// training and runtime behave the same.
class ExpansionGuard
{
public:
    /// Type to build now, if any. Not repeated within RetryIntervalGf after noteAttempt(), since a
    /// queued site only shows up in the world after a few network frames.
    boost::optional<BuildingType> getForcedBuilding(const AIInterface& aii, unsigned gf) const;
    /// Whether `type` must not be built right now.
    bool isBlocked(const AIInterface& aii, BuildingType type) const;
    /// getForcedBuilding()'s type was (tried to be) queued at `gf`.
    void noteAttempt(unsigned gf) { lastAttemptGf_ = gf; }

    static constexpr unsigned RetryIntervalGf = 500;

private:
    unsigned lastAttemptGf_ = std::numeric_limits<unsigned>::max();
};

} // namespace beowulf
