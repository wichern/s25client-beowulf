// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/Beowulf.h"

#include "EventManager.h"
#include "RttrConfig.h"
#include "ai/beowulf/BuildLocations.h"
#include "ai/beowulf/GameObserver.h"
#include "ai/beowulf/RoadBuilder.h"
#include "ai/random.h"
#include "buildings/nobHQ.h"
#include "notifications/BuildingNote.h"
#include "notifications/ExpeditionNote.h"
#include "notifications/NodeNote.h"
#include "notifications/PlayerNodeNote.h"
#include "notifications/ResourceNote.h"
#include "notifications/RoadNote.h"
#include "notifications/ShipNote.h"
#include "notifications/ToolNote.h"
#include "world/GameWorld.h"
#include "gameData/BuildingConsts.h"
#include "gameData/BuildingProperties.h"

#include <algorithm>
#include <cmath>

namespace beowulf {

namespace {
    /// Interval of the periodic FixRoadNetwork run (in addition to the notification-triggered one).
    constexpr unsigned FixRoadNetworkIntervalGf = 1000;
    /// Commands are executed with a delay of a few network frames; until then FixRoadNetwork must not
    /// handle the affected flags again.
    constexpr unsigned PendingCommandTimeoutGf = 500;
} // namespace

Beowulf::Beowulf(const unsigned char playerId, const GameWorldBase& gwb, const AI::Level level)
    : AIPlayer(playerId, gwb, level), deconstructionPlanner_(getAIInterface()), economyManager_(getAIInterface())
{
    NotificationManager& notifications = gwb.GetNotifications();
    notificationSubscriptions_.push_back(
      notifications.subscribe<BuildingNote>([this, playerId](const BuildingNote& note) {
          if(note.player == playerId)
              OnNotification(note);
      }));
    notificationSubscriptions_.push_back(
      notifications.subscribe<ExpeditionNote>([this, playerId](const ExpeditionNote& note) {
          if(note.player == playerId)
              OnNotification(note);
      }));
    notificationSubscriptions_.push_back(
      notifications.subscribe<NodeNote>([this](const NodeNote& note) { OnNotification(note); }));
    notificationSubscriptions_.push_back(
      notifications.subscribe<PlayerNodeNote>([this, playerId](const PlayerNodeNote& note) {
          if(note.player == playerId)
              OnNotification(note);
      }));
    notificationSubscriptions_.push_back(
      notifications.subscribe<ResourceNote>([this, playerId](const ResourceNote& note) {
          if(note.player == playerId)
              OnNotification(note);
      }));
    notificationSubscriptions_.push_back(notifications.subscribe<RoadNote>([this, playerId](const RoadNote& note) {
        if(note.player == playerId)
            OnNotification(note);
    }));
    notificationSubscriptions_.push_back(notifications.subscribe<ShipNote>([this, playerId](const ShipNote& note) {
        if(note.player == playerId)
            OnNotification(note);
    }));
    notificationSubscriptions_.push_back(notifications.subscribe<ToolNote>([this, playerId](const ToolNote& note) {
        if(note.player == playerId)
            OnNotification(note);
    }));

    // Automatically pick up a trained model without requiring callers to pass a path explicitly. If no
    // model has been placed there (yet), we silently keep using the rule-based BuildLocations fallback.
    LoadBuildLocationModel(GetDefaultBuildLocationModelPath());

    // Same auto-load pattern for the build-order model; silently falls back to the fixed
    // EconomyBuildOrder if no (compatible) model file is present.
    LoadBuildOrderModel(GetDefaultBuildOrderModelPath());
}

Beowulf::~Beowulf() {}

void Beowulf::RunGF(const unsigned gf, bool gfisnwf)
{
    (void)gfisnwf;
    if(economyManagementEnabled_)
        economyManager_.RunGF(gf);
    if(gf % BuildOrderDecisionIntervalGf == 0)
    {
        if(roadNetworkDirty_ || gf % FixRoadNetworkIntervalGf == 0)
            FixRoadNetwork(gf);
        TryBuildNext(gf);
    }
}

void Beowulf::FixRoadNetwork(unsigned gf)
{
    roadNetworkDirty_ = false;
    for(auto it = pendingFlags_.begin(); it != pendingFlags_.end();)
    {
        if(gf >= it->second + PendingCommandTimeoutGf)
            it = pendingFlags_.erase(it);
        else
            ++it;
    }
    RoadBuilder roadBuilder(gwb);
    roadBuilder.FixRoadNetwork(
      getAIInterface(), [this](const MapPoint& pt) { return pendingFlags_.count(pt) > 0; },
      [this, gf](const MapPoint& pt) { pendingFlags_[pt] = gf; });
}

void Beowulf::SetPendingFlag(const MapPoint& flagPt)
{
    pendingFlags_[flagPt] = gwb.GetEvMgr().GetCurrentGF();
}

bool Beowulf::LoadBuildLocationModel(const boost::filesystem::path& file)
{
    return buildLocationModel_.Load(file);
}

boost::filesystem::path Beowulf::GetDefaultBuildLocationModelPath()
{
    return RttrConfig::GetSourceDir() / "libs" / "s25main" / "ai" / "beowulf" / "buildlocation_model.bin";
}

bool Beowulf::LoadBuildOrderModel(const boost::filesystem::path& file)
{
    return buildOrderModel_.Load(file);
}

boost::filesystem::path Beowulf::GetDefaultBuildOrderModelPath()
{
    return RttrConfig::GetSourceDir() / "libs" / "s25main" / "ai" / "beowulf" / "buildorder_model.bin";
}

void Beowulf::TryBuildNext(unsigned gf)
{
    // Build locations are searched around warehouses (incl. HQ) and border military buildings.
    if(getAIInterface().GetStorehouses().empty())
        return;

    if(!buildOrderModel_.IsLoaded())
    {
        WarnNoBuildOrderModel();
        return;
    }

    // AIPlayer only exposes the abstract GameWorldBase, but every real caller (AIFactory::Create
    // is only ever invoked with Game::world_, and all test fixtures use GameWorld too) actually
    // constructs it with a concrete GameWorld, which GameObserver needs internally.
    const GameObserver observer(static_cast<const GameWorld&>(gwb), playerId, gf);
    const Observation obs = observer.BuildOrder();
    const std::vector<float> scores = buildOrderModel_.Score(obs);
    if(scores.empty())
    {
        // Model loaded but couldn't produce a usable ranking (e.g. dimension mismatch).
        WarnNoBuildOrderModel();
        return;
    }

    // Sample the build/no-build decision from the model's (well calibrated) probability, like the
    // imitated player: argmax would compare NoOp against each single type and almost never build.
    const float buildProbability = buildOrderModel_.BuildProbability(scores);
    if(std::uniform_real_distribution<float>(0.f, 1.f)(AI::getRandomGenerator()) >= buildProbability)
        return;

    std::vector<BuildingType> ranked = buildOrderModel_.RankBuildingTypes(scores);
    if(explorationTemperature_ > 0.f && !ranked.empty())
    {
        // Exploration (e.g. for AWR training data): sample the type from softmax(scores / T)
        // instead of taking the best one; the rest keeps its order as fallback.
        std::vector<double> weights;
        weights.reserve(ranked.size());
        const float best = scores[static_cast<unsigned>(ranked.front())];
        for(const BuildingType type : ranked)
            weights.push_back(std::exp((scores[static_cast<unsigned>(type)] - best) / explorationTemperature_));
        const auto idx = std::discrete_distribution<size_t>(weights.begin(), weights.end())(AI::getRandomGenerator());
        std::rotate(ranked.begin(), ranked.begin() + idx, ranked.begin() + idx + 1);
    }

    // Only fall back to a few next-best types if the best one can't be placed, to not end up
    // building something the model considers unlikely.
    constexpr unsigned maxTypesToTry = 3;
    unsigned numTried = 0;
    for(const BuildingType type : ranked)
    {
        if(!BuildingProperties::IsValid(type))
            continue;
        if(TryBuildType(type, gf) || ++numTried >= maxTypesToTry)
            return;
    }
}

void Beowulf::WarnNoBuildOrderModel()
{
    if(buildOrderModelWarningSent_)
        return;
    buildOrderModelWarningSent_ = true;
    getAIInterface().Chat("Beowulf: no usable build-order model available, will not build anything.");
}

bool Beowulf::TryBuildType(BuildingType type, unsigned gf)
{
    if(!getAIInterface().CanBuildBuildingtype(type))
        return false;

    const MapPoint chosen = SelectBuildLocation(type, gf);
    if(!chosen.isValid())
        return false;

    getAIInterface().SetBuildingSite(chosen, type);

    // The road is only built once BuildingNote::BuildingSiteAdded confirms that the site was
    // actually placed (SetBuildingSite is only queued here and may fail silently, e.g. because the
    // BQ changed in the meantime) -- see OnNotification(const BuildingNote&) / ConnectBuildingSite().
    return true; // one building decision per interval is enough for now
}

void Beowulf::ConnectBuildingSite(const MapPoint& pos, BuildingType type)
{
    const MapPoint flagPt = gwb.GetNeighbour(pos, Direction::SouthEast);
    getAIInterface().SetFlag(flagPt);
    SetPendingFlag(flagPt);

    RoadBuilder roadBuilder(gwb, pos, BUILDING_SIZE[type]);
    std::vector<Direction> route;
    if(roadBuilder.FindConnectionToNearestFlag(flagPt, &route))
    {
        getAIInterface().BuildRoad(flagPt, false, route);
        return;
    }

    // No connection possible (e.g. the surrounding area changed while the command was queued) --
    // tear the now-useless building site down again instead of leaving it stranded and unreachable.
    getAIInterface().DestroyBuilding(pos);
}

MapPoint Beowulf::SelectBuildLocation(BuildingType type, unsigned gf) const
{
    if(useBuildLocationModel_ && buildLocationModel_.IsLoaded())
    {
        // AIPlayer only exposes the abstract GameWorldBase, but every real caller (AIFactory::Create
        // is only ever invoked with Game::world_, and all test fixtures use GameWorld too) actually
        // constructs it with a concrete GameWorld, which GameObserver needs internally.
        const GameObserver observer(static_cast<const GameWorld&>(gwb), playerId, gf);
        std::vector<MapPoint> candidatePoints;
        const Observation obs = observer.BuildLocations(type, &candidatePoints);
        const MapPoint modelChoice = buildLocationModel_.SelectBuildLocation(obs, type, candidatePoints);
        if(modelChoice.isValid())
            return modelChoice;
        // Model loaded but couldn't score this observation (e.g. dimension mismatch or no
        // candidates) -> fall through to the rule-based fallback below.
    }

    BuildLocations locations(gwb, playerId);
    locations.CalculateForPlayer(BUILDING_SIZE[type]);
    const std::vector<MapPoint> candidates = locations.Get(BUILDING_SIZE[type]);
    return candidates.empty() ? MapPoint::Invalid() : candidates.front();
}

void Beowulf::OnNotification(const BuildingNote& note)
{
    switch(note.type)
    {
        case BuildingNote::BuildingSiteAdded:
        {
            ConnectBuildingSite(note.pos, note.bld);
        }
        break;
        case BuildingNote::SetBuildingSiteFailed:
        {
            // Nothing to do here -- the next decision tick will just rank and try building again.
        }
        break;
        case BuildingNote::DestructionFailed:
        {
            // We tried to tear down a building site that couldn't be connected to the road system, but
            // even that failed (e.g. race with another player). Nothing more we can do about it.
        }
        break;
        case BuildingNote::Constructed:
        {
        }
        break;
        case BuildingNote::Destroyed:
        {
            roadNetworkDirty_ = true;
        }
        break;
        case BuildingNote::Captured:
        {
            if(economyManagementEnabled_)
                economyManager_.OnMilitaryBuildingOccupied(note.pos);
        }
        break;
        case BuildingNote::Lost:
        {
            roadNetworkDirty_ = true;
        }
        break;
        case BuildingNote::NoRessources:
        {
            deconstructionPlanner_.OnNoMoreResources(note.pos, note.bld);
            roadNetworkDirty_ = true;
        }
        break;
        case BuildingNote::LuaOrder:
        {
        }
        break;
        default:
        case BuildingNote::LostLand:
        {
            roadNetworkDirty_ = true;
        }
        break;
    }
}

void Beowulf::OnNotification(const ExpeditionNote& note)
{
    (void)note;
}

void Beowulf::OnNotification(const NodeNote& note)
{
    (void)note;
}

void Beowulf::OnNotification(const PlayerNodeNote& note)
{
    (void)note;
}

void Beowulf::OnNotification(const RoadNote& note)
{
    switch(note.type)
    {
        case RoadNote::Constructed:
        {
        }
        break;
        case RoadNote::ConstructionFailed:
        {
            // Can legitimately happen as commands are executed with a delay (e.g. the world changed
            // in between, or a FixRoadNetwork road collided with another one). Let FixRoadNetwork
            // repair whatever is left disconnected.
            roadNetworkDirty_ = true;
        }
        break;
    }
}

void Beowulf::OnNotification(const ShipNote& note)
{
    (void)note;
}

void Beowulf::OnNotification(const ResourceNote& note)
{
    (void)note;
}

void Beowulf::OnNotification(const ToolNote& note)
{
    (void)note;
}

} // namespace beowulf
