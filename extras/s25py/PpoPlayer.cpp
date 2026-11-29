// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PpoPlayer.h"

#include "EventManager.h"
#include "ai/beowulf/BuildLocations.h"
#include "ai/beowulf/BuildOrderModel.h" // BuildOrderDecisionIntervalGf, BuildOrderNoOpIndex
#include "ai/beowulf/GameObserver.h"
#include "ai/beowulf/RoadBuilder.h"
#include "helpers/MaxEnumValue.h"
#include "notifications/BuildingNote.h"
#include "notifications/RoadNote.h"
#include "world/GameWorld.h"
#include "gameData/BuildingConsts.h"
#include "gameData/BuildingProperties.h"

namespace s25py {

namespace {
    /// Interval of the periodic FixRoadNetwork run (in addition to the notification-triggered one).
    /// Mirrors beowulf::Beowulf's constant of the same name/value.
    constexpr unsigned FixRoadNetworkIntervalGf = 1000;
    /// Commands are executed with a delay of a few network frames; until then FixRoadNetwork must
    /// not handle the affected flags again. Mirrors beowulf::Beowulf.
    constexpr unsigned PendingCommandTimeoutGf = 500;

    /// Mirrors beowulf::Beowulf's MaxBuildsPerInterval: a single BuildOrder interval may queue
    /// multiple building placements. Keeping the same constant ensures comparable behaviour.
    constexpr unsigned MaxBuildsPerInterval = 5;

    /// True if a building (site) already exists at pt, i.e. a queued SetBuildingSite was executed.
    bool IsPlacedInWorld(const GameWorldBase& gwb, const MapPoint& pt)
    {
        const NodalObjectType no = gwb.GetNO(pt)->GetType();
        return no == NodalObjectType::Building || no == NodalObjectType::Buildingsite;
    }

    /// Drop entries whose queued command is old enough to have been executed (or dropped) by now.
    void PruneExpired(std::map<MapPoint, unsigned, beowulf::MapPointComp>& pending, unsigned gf)
    {
        for(auto it = pending.begin(); it != pending.end();)
        {
            if(gf >= it->second + PendingCommandTimeoutGf)
                it = pending.erase(it);
            else
                ++it;
        }
    }
} // namespace

PpoPlayer::PpoPlayer(unsigned char playerId, const GameWorldBase& gwb, const AI::Level level,
                     unsigned decisionIntervalGf)
    : AIPlayer(playerId, gwb, level), deconstructionPlanner_(getAIInterface()), economyManager_(getAIInterface()),
      decisionIntervalGf_(decisionIntervalGf ? decisionIntervalGf : beowulf::BuildOrderDecisionIntervalGf)
{
    NotificationManager& notifications = gwb.GetNotifications();
    notificationSubscriptions_.push_back(
      notifications.subscribe<BuildingNote>([this, playerId](const BuildingNote& note) {
          if(note.player == playerId)
              OnNotification(note);
      }));
    notificationSubscriptions_.push_back(notifications.subscribe<RoadNote>([this, playerId](const RoadNote& note) {
        if(note.player == playerId)
            OnNotification(note);
    }));
}

PpoPlayer::~PpoPlayer() = default;

void PpoPlayer::RunGF(unsigned gf, bool gfisnwf)
{
    (void)gfisnwf;
    economyManager_.RunGF(gf);
    if(gf % decisionIntervalGf_ == 0)
    {
        // Equivalent to gf % FixRoadNetworkIntervalGf == 0 for the default interval, but still
        // fires about once per FixRoadNetworkIntervalGf for intervals that don't divide it.
        if(roadNetworkDirty_ || gf % FixRoadNetworkIntervalGf < decisionIntervalGf_)
            FixRoadNetwork(gf);
        buildsThisInterval_ = 0;
        RaiseBuildOrderDecision(gf);
    }
}

void PpoPlayer::FixRoadNetwork(unsigned gf)
{
    roadNetworkDirty_ = false;
    PruneExpired(pendingFlags_, gf);
    beowulf::RoadBuilder roadBuilder(gwb);
    roadBuilder.FixRoadNetwork(
      getAIInterface(), [this](const MapPoint& pt) { return pendingFlags_.count(pt) > 0; },
      [this, gf](const MapPoint& pt) { pendingFlags_[pt] = gf; });
}

void PpoPlayer::SetPendingFlag(const MapPoint& flagPt)
{
    pendingFlags_[flagPt] = gwb.GetEvMgr().GetCurrentGF();
}

void PpoPlayer::RaiseBuildOrderDecision(unsigned gf)
{
    // Shouldn't normally happen (GameEnvironment::step() always resolves the pending decision
    // before advancing GFs again), but guard against raising a second one on top regardless.
    if(pending_.type != PendingDecisionType::None)
        return;
    if(getAIInterface().GetStorehouses().empty())
        return;

    PruneExpired(pendingBuildSites_, gf);

    // AIPlayer only exposes the abstract GameWorldBase, but every real caller (GameEnvironment
    // always constructs this with Game::world_) actually uses a concrete GameWorld, which
    // GameObserver needs internally. Same assumption beowulf::Beowulf relies on.
    const beowulf::GameObserver observer(static_cast<const GameWorld&>(gwb), playerId, gf);

    pending_ = PendingDecision{};
    pending_.type = PendingDecisionType::BuildOrder;
    pending_.gf = gf;
    pending_.observation = observer.BuildOrder();

    // Compute the action mask: one entry per BuildingType + a trailing NoOp class.
    const unsigned numTypes = helpers::NumEnumValues_v<BuildingType>;
    pending_.actionMask.assign(numTypes + 1, 0.f);
    for(unsigned i = 0; i < numTypes; ++i)
    {
        const BuildingType bt = static_cast<BuildingType>(i);
        pending_.actionMask[i] =
          (BuildingProperties::IsValid(bt) && getAIInterface().CanBuildBuildingtype(bt)) ? 1.f : 0.f;
    }
    // NoOp always allowed.
    pending_.actionMask[numTypes] = 1.f;

    // beowulf::ExpansionGuard (same rule as beowulf::Beowulf): block expensive military buildings
    // before the first military building, and force a cheap one by making it the only allowed action
    // (keeps the step a regular BuildOrder decision, it just carries no learning signal).
    for(unsigned i = 0; i < numTypes; ++i)
    {
        if(expansionGuard_.IsBlocked(getAIInterface(), static_cast<BuildingType>(i)))
            pending_.actionMask[i] = 0.f;
    }
    if(const auto forced = expansionGuard_.GetForcedBuilding(getAIInterface(), gf))
    {
        expansionGuard_.NoteAttempt(gf);
        pending_.forced = true;
        pending_.actionMask.assign(numTypes + 1, 0.f);
        pending_.actionMask[static_cast<unsigned>(*forced)] = 1.f;
    } else if(const auto supply = supplyGuard_.GetForcedBuilding(getAIInterface(), gf))
    {
        // beowulf::SupplyGuard, forced the same way.
        supplyGuard_.NoteAttempt(*supply, gf);
        pending_.forced = true;
        pending_.actionMask.assign(numTypes + 1, 0.f);
        pending_.actionMask[static_cast<unsigned>(*supply)] = 1.f;
    }
}

void PpoPlayer::ApplyAction(int choice)
{
    switch(pending_.type)
    {
        case PendingDecisionType::None: break;
        case PendingDecisionType::BuildOrder: ResolveBuildOrder(choice); break;
        case PendingDecisionType::BuildLocation: ResolveBuildLocation(choice); break;
    }
}

void PpoPlayer::ResolveBuildOrder(int choice)
{
    const unsigned gf = pending_.gf;

    // Explicitly treat the model's NoOp output index as NoOp here; older code relied on
    // BuildingProperties::IsValid() rejecting that enum value implicitly, but be explicit.
    if(choice < 0 || static_cast<unsigned>(choice) == beowulf::BuildOrderNoOpIndex)
    {
        // NoOp: go idle, next BuildOrder decision is raised at the next decision interval.
        pending_ = PendingDecision{};
        return;
    }

    const auto type = static_cast<BuildingType>(choice);
    if(!BuildingProperties::IsValid(type) || !getAIInterface().CanBuildBuildingtype(type))
    {
        // Invalid / unbuildable: treat like NoOp.
        pending_ = PendingDecision{};
        return;
    }

    const beowulf::GameObserver observer(static_cast<const GameWorld&>(gwb), playerId, gf);
    std::vector<MapPoint> candidatePoints;
    beowulf::Observation obs = observer.BuildLocations(type, &candidatePoints);
    // Like beowulf::Beowulf::SelectBuildLocation: drop candidates conflicting with a site queued
    // earlier (not executed yet), otherwise multi-builds within one interval pick overlapping
    // spots that silently fail once executed.
    if(!pendingBuildSites_.empty())
    {
        const unsigned dim = obs.candidateFeatureDim;
        std::vector<MapPoint> keptPoints;
        std::vector<float> keptFeatures;
        for(size_t i = 0; i < candidatePoints.size(); ++i)
        {
            if(IsNearPendingBuildSite(candidatePoints[i]))
                continue;
            keptPoints.push_back(candidatePoints[i]);
            keptFeatures.insert(keptFeatures.end(), obs.candidates.begin() + i * dim,
                                obs.candidates.begin() + (i + 1) * dim);
        }
        candidatePoints = std::move(keptPoints);
        obs.candidates = std::move(keptFeatures);
        obs.numCandidates = static_cast<uint32_t>(candidatePoints.size());
    }
    if(candidatePoints.empty())
    {
        // Nothing to build this type on right now -- same as NoOp. If the type was forced, the
        // policy gets its regular decision instead (the guard doesn't force again right away).
        const bool forced = pending_.forced;
        pending_ = PendingDecision{};
        if(forced)
            RaiseBuildOrderDecision(gf);
        return;
    }

    pending_.type = PendingDecisionType::BuildLocation;
    pending_.buildingType = type;
    pending_.candidates = std::move(candidatePoints);
    pending_.observation = std::move(obs);
}

void PpoPlayer::ResolveBuildLocation(int choice)
{
    const unsigned gf = pending_.gf;
    if(choice < 0 || static_cast<size_t>(choice) >= pending_.candidates.size())
    {
        // Skip placing this building after all.
        pending_ = PendingDecision{};
        return;
    }

    const MapPoint chosen = pending_.candidates[static_cast<size_t>(choice)];
    const BuildingType type = pending_.buildingType;
    getAIInterface().SetBuildingSite(chosen, type);
    pendingBuildSites_[chosen] = gf;
    ++buildingSiteStats_.queued;

    // Count this queued build for the current interval.
    ++buildsThisInterval_;

    // End this BuildLocation pending decision now (we've queued the site). If we haven't
    // exhausted the per-interval budget, immediately raise another BuildOrder decision at the
    // same GF (fresh observer & action mask) instead of going idle.
    pending_ = PendingDecision{};
    if(buildsThisInterval_ < MaxBuildsPerInterval)
    {
        RaiseBuildOrderDecision(gf);
        return;
    }

    // Otherwise end the interval and go idle until the next scheduled decision.
}

void PpoPlayer::ConnectBuildingSite(const MapPoint& pos, BuildingType type)
{
    const unsigned gf = gwb.GetEvMgr().GetCurrentGF();
    PruneExpired(pendingRoadTiles_, gf);

    const MapPoint flagPt = gwb.GetNeighbour(pos, Direction::SouthEast);
    getAIInterface().SetFlag(flagPt);
    SetPendingFlag(flagPt);

    const auto isBlocked = [this, &pos](const MapPoint& pt) {
        if(pendingRoadTiles_.count(pt) > 0)
            return true;
        for(const auto& entry : pendingBuildSites_)
        {
            // Like beowulf::Beowulf::ConnectBuildingSite: only siblings not executed yet.
            if(entry.first != pos && gwb.CalcDistance(pt, entry.first) <= 2 && !IsPlacedInWorld(gwb, entry.first))
                return true;
        }
        return false;
    };
    beowulf::RoadBuilder roadBuilder(gwb, pos, BUILDING_SIZE[type]);
    std::vector<Direction> route;
    if(roadBuilder.FindConnectionToNearestFlag(flagPt, &route, beowulf::RoadBuilder::ShortestNoFlags, nullptr,
                                               isBlocked))
    {
        getAIInterface().BuildRoad(flagPt, false, route);
        pendingRoadTiles_[flagPt] = gf;
        MapPoint pt = flagPt;
        for(const Direction dir : route)
        {
            pt = gwb.GetNeighbour(pt, dir);
            pendingRoadTiles_[pt] = gf;
        }
        return;
    }

    // No connection possible (e.g. the surrounding area changed while the command was queued) --
    // tear the now-useless building site down again instead of leaving it stranded.
    getAIInterface().DestroyBuilding(pos);
    ++buildingSiteStats_.unconnectable;
}

bool PpoPlayer::IsNearPendingBuildSite(const MapPoint& pt) const
{
    for(const auto& entry : pendingBuildSites_)
    {
        if(gwb.CalcDistance(pt, entry.first) <= 2)
            return true;
    }
    return false;
}

void PpoPlayer::OnNotification(const BuildingNote& note)
{
    switch(note.type)
    {
        case BuildingNote::BuildingSiteAdded:
            ++buildingSiteStats_.added;
            ConnectBuildingSite(note.pos, note.bld);
            break;
        case BuildingNote::Destroyed:
        case BuildingNote::Lost:
        case BuildingNote::LostLand: roadNetworkDirty_ = true; break;
        case BuildingNote::NoRessources:
            deconstructionPlanner_.OnNoMoreResources(note.pos, note.bld);
            roadNetworkDirty_ = true;
            break;
        case BuildingNote::Captured: economyManager_.OnMilitaryBuildingOccupied(note.pos); break;
        case BuildingNote::SetBuildingSiteFailed: ++buildingSiteStats_.failed; break;
        case BuildingNote::DestructionFailed:
        case BuildingNote::Constructed:
        case BuildingNote::LuaOrder:
        default: break;
    }
}

void PpoPlayer::OnNotification(const RoadNote& note)
{
    if(note.type == RoadNote::ConstructionFailed)
        roadNetworkDirty_ = true;
}

beowulf::Observation PpoPlayer::ObserveGlobal(unsigned gf) const
{
    const beowulf::GameObserver observer(static_cast<const GameWorld&>(gwb), playerId, gf);
    return observer.BuildOrder();
}

} // namespace s25py
