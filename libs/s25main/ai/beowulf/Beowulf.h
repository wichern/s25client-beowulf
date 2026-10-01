// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/AIPlayer.h"
#include "ai/beowulf/BuildLocationModel.h"
#include "ai/beowulf/BuildOrderModel.h"
#include "ai/beowulf/DeconstructionPlanner.h"
#include "ai/beowulf/EconomyManager.h"
#include "ai/beowulf/Helper.h"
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

    /// Enable (default) or disable the rule-based EconomyManager (tools, military settings, ...).
    void SetEconomyManagementEnabled(bool enabled) { economyManagementEnabled_ = enabled; }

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
    /// Set by notifications that may leave unused roads or disconnected buildings behind; triggers
    /// FixRoadNetwork on the next decision tick.
    bool roadNetworkDirty_ = false;

    /// See SetExplorationTemperature().
    float explorationTemperature_ = 0.f;
    bool useBuildLocationModel_ = true;
    bool economyManagementEnabled_ = true;
};

} // namespace beowulf
