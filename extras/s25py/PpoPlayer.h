// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/AIPlayer.h"
#include "ai/beowulf/DeconstructionPlanner.h"
#include "ai/beowulf/EconomyManager.h"
#include "ai/beowulf/ExpansionGuard.h"
#include "ai/beowulf/Helper.h"
#include "ai/beowulf/Observation.h"
#include "ai/beowulf/SupplyGuard.h"
#include "notifications/Subscription.h"
#include "gameTypes/BuildingType.h"
#include "gameTypes/MapCoordinates.h"

#include <map>
#include <vector>

struct BuildingNote;
struct RoadNote;

namespace s25py {

/// Kind of decision PpoPlayer is currently waiting on an externally-supplied action to resolve.
enum class PendingDecisionType
{
    None,
    BuildOrder,
    BuildLocation,
};

/// Training-only AIPlayer driven entirely by externally-injected actions instead of an internal
/// model: unlike beowulf::Beowulf (which this mirrors structurally -- same decision points, same
/// road-connection/economy plumbing), it pauses at every BuildOrder/BuildLocation decision point
/// and waits for GameEnvironment::step() to supply a choice via applyAction() instead of resolving
/// it with a loaded model. Deliberately not registered with AIFactory/AI::Type: it is a pure
/// training construct, constructed directly by GameEnvironment::reset() for the designated
/// PPO-agent player slot (see extras/beowulf/AGENTS.md's Chapter 3 "Infra decision").
class PpoPlayer : public AIPlayer
{
public:
    /// 'decisionIntervalGf': GFs between two BuildOrder decision points (0 = use
    /// beowulf::BuildOrderDecisionIntervalGf, the interval the bundled models were trained with).
    PpoPlayer(unsigned char playerId, const GameWorldBase& gwb, AI::Level level, unsigned decisionIntervalGf = 0);
    ~PpoPlayer() override;

    void runGF(unsigned gf, bool gfisnwf) override;
    void onChatMessage(unsigned /*sendPlayerId*/, ChatDestination, const std::string& /*msg*/) override {}

    /// None if not currently waiting for an action (e.g. between decision intervals).
    PendingDecisionType getPendingDecisionType() const { return pending_.type; }

    /// Observation for the currently pending decision (as computed when the decision was raised).
    /// Default-constructed (empty) if getPendingDecisionType() == None.
    const beowulf::Observation& getPendingObservation() const { return pending_.observation; }

    /// Building type of the currently pending BuildLocation decision (meaningless otherwise).
    BuildingType getPendingBuildingType() const { return pending_.buildingType; }

    /// Action mask for the currently pending BuildOrder decision (empty otherwise).
    const std::vector<float>& getPendingActionMask() const { return pending_.actionMask; }

    /// Observe global features at 'gf' (used to provide global features when the episode ended
    /// and no decision is currently pending).
    beowulf::Observation observeGlobal(unsigned gf) const;

    /// Resolve the currently pending decision with an externally-supplied choice. Does nothing if
    /// getPendingDecisionType() == None.
    ///  - BuildOrder: 'choice' is a BuildingType (cast to int) to build next, or < 0 for "build
    ///    nothing now" (noOp). Choosing a buildable type immediately raises a follow-up
    ///    BuildLocation decision (no GF advances in between) instead of going idle; if no build
    ///    location candidate exists for that type, the decision is dropped (treated like noOp).
    ///  - BuildLocation: 'choice' is an index into getPendingObservation()'s candidates (0-based),
    ///    or out of range / negative to skip placing this building after all.
    void applyAction(int choice);

    /// Per-episode building-site counters (diagnostics for the PPO training loop).
    struct BuildingSiteStats
    {
        unsigned queued = 0;        ///< SetBuildingSite commands queued by resolveBuildLocation
        unsigned added = 0;         ///< confirmed via BuildingNote::BuildingSiteAdded
        unsigned failed = 0;        ///< BuildingNote::SetBuildingSiteFailed
        unsigned unconnectable = 0; ///< placed, but demolished again since no road was possible
    };
    const BuildingSiteStats& getBuildingSiteStats() const { return buildingSiteStats_; }

private:
    void onNotification(const BuildingNote& note);
    void onNotification(const RoadNote& note);
    std::vector<Subscription> notificationSubscriptions_;

    /// Raise a BuildOrder decision (caches the current observation and action mask). Called at
    /// every decision interval and again right after a placed building while the per-interval
    /// build budget isn't exhausted.
    void raiseBuildOrderDecision(unsigned gf);
    void resolveBuildOrder(int choice);
    void resolveBuildLocation(int choice);

    /// Mirrors beowulf::Beowulf::connectBuildingSite: connect a confirmed building site to the
    /// road network, demolishing it again if no connection is possible.
    void connectBuildingSite(const MapPoint& pos, BuildingType type);
    /// Mirrors beowulf::Beowulf::fixRoadNetwork.
    void fixRoadNetwork(unsigned gf);
    void setPendingFlag(const MapPoint& flagPt);

    struct PendingDecision
    {
        PendingDecisionType type = PendingDecisionType::None;
        BuildingType buildingType = BuildingType::Nothing9;
        std::vector<MapPoint> candidates; ///< only valid for BuildLocation
        beowulf::Observation observation;
        unsigned gf = 0;               ///< GF the decision was raised at
        std::vector<float> actionMask; ///< BuildOrder-only action mask (see types.h)
        bool forced = false;           ///< type forced by the Expansion-/SupplyGuard (only allowed action)
    };
    PendingDecision pending_;

    beowulf::DeconstructionPlanner deconstructionPlanner_;
    beowulf::EconomyManager economyManager_;
    /// Same rules as in beowulf::Beowulf, applied via the BuildOrder action mask.
    beowulf::ExpansionGuard expansionGuard_;
    beowulf::SupplyGuard supplyGuard_;

    const unsigned decisionIntervalGf_;
    BuildingSiteStats buildingSiteStats_;

    /// True if 'pt' is within distance 2 of a building site queued but possibly not yet executed
    /// (same rule as beowulf::Beowulf::selectBuildLocation).
    bool isNearPendingBuildSite(const MapPoint& pt) const;

    /// How many builds have been queued so far this BuildOrder interval (mirrors beowulf).
    unsigned buildsThisInterval_ = 0;

    /// Same bookkeeping as beowulf::Beowulf (see there for the detailed rationale): queued but
    /// possibly not-yet-executed commands aren't reflected in world state yet, so these track them
    /// to avoid planning conflicting roads/buildings within or across pending decisions.
    std::map<MapPoint, unsigned, beowulf::MapPointComp> pendingFlags_;
    std::map<MapPoint, unsigned, beowulf::MapPointComp> pendingBuildSites_;
    std::map<MapPoint, unsigned, beowulf::MapPointComp> pendingRoadTiles_;
    bool roadNetworkDirty_ = false;
};

} // namespace s25py
