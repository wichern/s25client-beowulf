// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/AIPlayer.h"
#include "ai/beowulf/BuildLocationModel.h"
#include "ai/beowulf/BuildOrderModel.h"
#include "ai/beowulf/DeconstructionPlanner.h"
#include "ai/beowulf/EconomyManager.h"
#include "ai/beowulf/ExpansionGuard.h"
#include "ai/beowulf/Helper.h"
#include "ai/beowulf/SupplyGuard.h"
#include "notifications/Subscription.h"
#include "gameTypes/BuildingType.h"
#include "gameTypes/MapCoordinates.h"

#include <boost/filesystem/path.hpp>

#include <map>
#include <vector>

struct BuildingNote;
struct ExpeditionNote;
struct NodeNote;
struct PlayerNodeNote;
struct ResourceNote;
struct RoadNote;
struct ShipNote;
struct ToolNote;

namespace beowulf {

class Beowulf : public AIPlayer
{
public:
    Beowulf(const unsigned char playerId, const GameWorldBase& gwb, const AI::Level level);
    ~Beowulf() override;

    void RunGF(const unsigned gf, bool gfisnwf) override;
    void OnChatMessage(unsigned /*sendPlayerId*/, ChatDestination, const std::string& /*msg*/) override {}

    /// Load a BuildLocationModel trained by the extras/beowulf pipeline. Once loaded, it is used
    /// to score/select build-location candidates instead of the rule-based fallback. Returns false (and
    /// leaves the fallback in place) if the file is missing or malformed.
    /// The bundled model (GetDefaultBuildLocationModelPath()) is already loaded by the constructor;
    /// this is only needed to replace it with another one (ai-battle --beowulf-buildlocation-model,
    /// tests, experiments).
    bool LoadBuildLocationModel(const boost::filesystem::path& file);

    /// Path of the model that is automatically loaded on construction (relative to the repository source
    /// directory), so no manual model file selection is required to try out a trained model.
    static boost::filesystem::path GetDefaultBuildLocationModelPath();

    /// Load a BuildOrderModel trained by the extras/beowulf pipeline. Once loaded, it is used to
    /// rank building types ("what to build next") instead of the fixed rule-based EconomyBuildOrder.
    /// Returns false (and leaves the fallback in place) if the file is missing or malformed.
    /// Like LoadBuildLocationModel(), the bundled model is already loaded by the constructor; this
    /// is only needed to replace it (ai-battle --beowulf-buildorder-model, tests, experiments).
    bool LoadBuildOrderModel(const boost::filesystem::path& file);

    /// Path of the build-order model that is automatically loaded on construction (relative to the
    /// repository source directory), so no manual model file selection is required to try out a
    /// trained model.
    static boost::filesystem::path GetDefaultBuildOrderModelPath();

    /// Temperature for sampling the building type from softmax(scores / T) instead of taking the
    /// best-ranked one. 0 (default) = no exploration. Used to generate more diverse training data.
    void SetExplorationTemperature(float temperature) { explorationTemperature_ = temperature; }

    /// Use the BuildLocationModel (default) or the rule-based fallback even if a model is loaded
    /// (ablation, to isolate the contribution of the BuildOrder model).
    void SetUseBuildLocationModel(bool use) { useBuildLocationModel_ = use; }

    /// GFs between two BuildOrder decisions (default: BuildOrderDecisionIntervalGf, the interval the
    /// bundled models were trained with). Must match the interval a PPO policy was trained with.
    void SetBuildOrderDecisionInterval(unsigned gf) { decisionIntervalGf_ = gf ? gf : BuildOrderDecisionIntervalGf; }

    /// Enable (default) or disable the rule-based EconomyManager (tools, military settings, ...).
    void SetEconomyManagementEnabled(bool enabled) { economyManagementEnabled_ = enabled; }

    /// Enable (default) or disable the rule-based ExpansionGuard (cheap military building first).
    void SetExpansionGuardEnabled(bool enabled) { expansionGuardEnabled_ = enabled; }

    /// Enable (default) or disable the rule-based SupplyGuard (minimum food/iron/weapons/beer/coin chain).
    void SetSupplyGuardEnabled(bool enabled) { supplyGuardEnabled_ = enabled; }

private:
    void OnNotification(const BuildingNote& note);
    void OnNotification(const ExpeditionNote& note);
    void OnNotification(const NodeNote& note);
    void OnNotification(const PlayerNodeNote& note);
    void OnNotification(const RoadNote& note);
    void OnNotification(const ShipNote& note);
    void OnNotification(const ResourceNote& note);
    void OnNotification(const ToolNote& note);
    std::vector<Subscription> notificationSubscriptions_;

    /// Pick and queue the next building to build, ranked by the BuildOrderModel. Does nothing (beyond
    /// a one-time chat warning) if no (usable) model is loaded.
    void TryBuildNext(unsigned gf);

    /// Attempt to build 'type' (checks buildability, picks a location, queues the building site).
    /// Returns true if a building decision was committed. The road is connected later, once
    /// OnNotification(const BuildingNote&) confirms the site was actually placed.
    bool TryBuildType(BuildingType type, unsigned gf);

    /// Rule-based attack logic (simplified port of AIPlayerJH::TryToAttack): look for attackable
    /// enemy military/HQ/harbor buildings near our own border military buildings, and commit one
    /// attack per call if the attacking strength clears a simple threshold vs. the defenders. This
    /// only exists so Beowulf has a win condition at all; a learned attack agent is future work.
    void TryAttack(unsigned gf);

    /// Called when a BuildingNote::BuildingSiteAdded notification confirms that 'pos' now holds a
    /// building site of 'type'. Connects it to the road system; if no road can be built, the site is
    /// demolished again instead of being left stranded.
    void ConnectBuildingSite(const MapPoint& pos, BuildingType type);

    /// Run RoadBuilder::FixRoadNetwork, skipping flags with recently queued (road) commands.
    void FixRoadNetwork(unsigned gf);

    /// Remember that a command for the flag at 'flagPt' was queued, so FixRoadNetwork doesn't
    /// handle it again before it was executed.
    void SetPendingFlag(const MapPoint& flagPt);

    /// Send a one-time chat message informing that no usable build-order model is available.
    void WarnNoBuildOrderModel();

    /// Pick where to build 'type' among BuildLocations::CalculateForPlayer's candidates. Uses the loaded
    /// model if available, otherwise falls back to the first candidate.
    MapPoint SelectBuildLocation(BuildingType type, unsigned gf) const;

    BuildLocationModel buildLocationModel_;
    BuildOrderModel buildOrderModel_;

    /// Whether WarnNoBuildOrderModel() already sent its chat message (avoid spamming the chat every
    /// decision interval).
    bool buildOrderModelWarningSent_ = false;

    DeconstructionPlanner deconstructionPlanner_;
    EconomyManager economyManager_;

    /// Flags with queued but possibly not yet executed commands -> GF the command was queued.
    std::map<MapPoint, unsigned, MapPointComp> pendingFlags_;
    /// Building sites queued (via SetBuildingSite) but possibly not yet executed -> GF queued.
    /// SetBuildingSite only queues a command, so world state (and thus BuildLocations candidates)
    /// doesn't reflect it until executed; excluded from candidate search so TryBuildNext doesn't
    /// pick the same point twice when placing several buildings within one decision interval.
    std::map<MapPoint, unsigned, MapPointComp> pendingBuildSites_;
    /// Points used by a road just queued (via ConnectBuildingSite) but possibly not yet
    /// executed -> GF queued. Like pendingBuildSites_, this is needed because world state doesn't
    /// reflect queued-but-not-executed BuildRoad commands yet: without it, two buildings placed in
    /// the same decision interval could independently compute routes that reuse the same tile, and
    /// only the first one to actually execute would succeed, leaving the other disconnected.
    std::map<MapPoint, unsigned, MapPointComp> pendingRoadTiles_;
    /// Set by notifications that may leave unused roads or disconnected buildings behind; triggers
    /// FixRoadNetwork on the next decision tick.
    bool roadNetworkDirty_ = false;

    /// See SetExplorationTemperature().
    float explorationTemperature_ = 0.f;
    /// See SetBuildOrderDecisionInterval().
    unsigned decisionIntervalGf_ = BuildOrderDecisionIntervalGf;
    bool useBuildLocationModel_ = true;
    bool economyManagementEnabled_ = true;
    ExpansionGuard expansionGuard_;
    bool expansionGuardEnabled_ = true;
    SupplyGuard supplyGuard_;
    bool supplyGuardEnabled_ = true;
};

} // namespace beowulf
