// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/beowulf/BuildOrderModel.h"
#include "gameTypes/BuildingType.h"
#include "helpers/EnumArray.h"
#include "helpers/OptionalEnum.h"
#include <boost/filesystem/path.hpp>
#include <vector>

class GameWorld;

namespace beowulf {

/// "What to build" by the BuildOrder model alone, for AIs other than Beowulf.
///
/// Used for the phase-1 hybrid experiment "what = model, where = AIJH" (see extras/beowulf/PROGRESS.md).
/// Every BuildOrderDecisionIntervalGf GF it makes the same decision as Beowulf::TryBuildNext with the
/// guards off: build iff U < P(build), then the top-ranked types, one each, re-drawing the build
/// decision before every further one, up to MaxBuildsPerDecision. Each decided type becomes a
/// "token" that the host AI may spend on one building site of that type within TokenLifetimeGf.
class ModelBuildOrder
{
public:
    static constexpr unsigned MaxBuildsPerDecision = 5;
    static constexpr unsigned TokenLifetimeGf = 500;

    bool Load(const boost::filesystem::path& file) { return model_.Load(file); }
    bool IsLoaded() const { return model_.IsLoaded(); }

    /// Make a new decision if a decision interval started at `gf`; drops expired tokens. Returns the
    /// newly granted types (empty most of the time).
    std::vector<BuildingType> Update(const GameWorld& world, unsigned char playerId, unsigned gf);

    /// Is there an unspent token for this type?
    bool HasToken(BuildingType type) const;
    /// The military type of the oldest unspent military token, if any.
    helpers::OptionalEnum<BuildingType> MilitaryToken() const;
    /// A building site of `type` was ordered: spend its token (for a military type whose token was
    /// for another military type, e.g. after the host upgraded the size, spend that one).
    void Spend(BuildingType type);

    /// Statistics: per type, tokens granted / spent.
    const helpers::EnumArray<unsigned, BuildingType>& Granted() const { return granted_; }
    const helpers::EnumArray<unsigned, BuildingType>& Spent() const { return spent_; }

private:
    struct Token
    {
        BuildingType type;
        unsigned expiresGf;
    };

    BuildOrderModel model_;
    std::vector<Token> tokens_;
    helpers::EnumArray<unsigned, BuildingType> granted_{};
    helpers::EnumArray<unsigned, BuildingType> spent_{};
};

} // namespace beowulf
