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
    /// Interval of the periodic fixRoadNetwork run (in addition to the notification-triggered one).
    /// Mirrors beowulf::Beowulf's constant of the same name/value.
    constexpr unsigned FixRoadNetworkIntervalGf = 1000;
    /// Commands are executed with a delay of a few network frames; until then fixRoadNetwork must
    /// not handle the affected flags again. Mirrors beowulf::Beowulf.
    constexpr unsigned PendingCommandTimeoutGf = 500;

    /// Mirrors beowulf::Beowulf's MaxBuildsPerInterval: a single BuildOrder interval may queue
    /// multiple building placements. Keeping the same constant ensures comparable behaviour.
    constexpr unsigned MaxBuildsPerInterval = 5;

    /// True if a building (site) already exists at pt, i.e. a queued SetBuildingSite was executed.
    bool isPlacedInWorld(const GameWorldBase& gwb, const MapPoint& pt)
    {
        const NodalObjectType no = gwb.getNO(pt)->getType();
        return no == NodalObjectType::Building || no == NodalObjectType::Buildingsite;
    }

    /// Drop entries whose queued command is old enough to have been executed (or dropped) by now.
    void pruneExpired(std::map<MapPoint, unsigned, beowulf::MapPointComp>& pending, unsigned gf)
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
    NotificationManager& notifications = gwb.getNotifications();
    notificationSubscriptions_.push_back(
      notifications.subscribe<BuildingNote>([this, playerId](const BuildingNote& note) {
          if(note.player == playerId)
              onNotification(note);
      }));
    notificationSubscriptions_.push_back(notifications.subscribe<RoadNote>([this, playerId](const RoadNote& note) {
        if(note.player == playerId)
            onNotification(note);
    }));
}

PpoPlayer::~PpoPlayer() = default;

void PpoPlayer::runGF(unsigned gf, bool gfisnwf)
{
    (void)gfisnwf;
    economyManager_.runGF(gf);
    if(gf % decisionIntervalGf_ == 0)
    {
        // Equivalent to gf % FixRoadNetworkIntervalGf == 0 for the default interval, but still
        // fires about once per FixRoadNetworkIntervalGf for intervals that don't divide it.
        if(roadNetworkDirty_ || gf % FixRoadNetworkIntervalGf < decisionIntervalGf_)
            fixRoadNetwork(gf);
        buildsThisInterval_ = 0;
        raiseBuildOrderDecision(gf);
    }
}

void PpoPlayer::fixRoadNetwork(unsigned gf)
{
    roadNetworkDirty_ = false;
    pruneExpired(pendingFlags_, gf);
    beowulf::RoadBuilder roadBuilder(gwb);
    roadBuilder.fixRoadNetwork(
      getAIInterface(), [this](const MapPoint& pt) { return pendingFlags_.count(pt) > 0; },
      [this, gf](const MapPoint& pt) { pendingFlags_[pt] = gf; });
}

void PpoPlayer::setPendingFlag(const MapPoint& flagPt)
{
    pendingFlags_[flagPt] = gwb.getEvMgr().getCurrentGF();
}

void PpoPlayer::raiseBuildOrderDecision(unsigned gf)
{
    // Shouldn't normally happen (GameEnvironment::step() always resolves the pending decision
    // before advancing GFs again), but guard against raising a second one on top regardless.
    if(pending_.type != PendingDecisionType::None)
        return;
    if(getAIInterface().getStorehouses().empty())
        return;

    pruneExpired(pendingBuildSites_, gf);

    // AIPlayer only exposes the abstract GameWorldBase, but every real caller (GameEnvironment
    // always constructs this with Game::world_) actually uses a concrete GameWorld, which
    // GameObserver needs internally. Same assumption beowulf::Beowulf relies on.
    const beowulf::GameObserver observer(static_cast<const GameWorld&>(gwb), playerId, gf);

    pending_ = PendingDecision{};
    pending_.type = PendingDecisionType::BuildOrder;
    pending_.gf = gf;
    pending_.observation = observer.observeBuildOrder();

    // Compute the action mask: one entry per BuildingType + a trailing noOp class.
    const unsigned numTypes = helpers::NumEnumValues_v<BuildingType>;
    pending_.actionMask.assign(numTypes + 1, 0.f);
    for(unsigned i = 0; i < numTypes; ++i)
    {
        const BuildingType bt = static_cast<BuildingType>(i);
        pending_.actionMask[i] =
          (BuildingProperties::isValid(bt) && getAIInterface().canBuildBuildingtype(bt)) ? 1.f : 0.f;
    }
    // noOp always allowed.
    pending_.actionMask[numTypes] = 1.f;

    // beowulf::ExpansionGuard (same rule as beowulf::Beowulf): block expensive military buildings
    // before the first military building, and force a cheap one by making it the only allowed action
    // (keeps the step a regular BuildOrder decision, it just carries no learning signal).
    for(unsigned i = 0; i < numTypes; ++i)
    {
        if(expansionGuard_.isBlocked(getAIInterface(), static_cast<BuildingType>(i)))
            pending_.actionMask[i] = 0.f;
    }
    if(const auto forced = expansionGuard_.getForcedBuilding(getAIInterface(), gf))
    {
        expansionGuard_.noteAttempt(gf);
        pending_.forced = true;
        pending_.actionMask.assign(numTypes + 1, 0.f);
        pending_.actionMask[static_cast<unsigned>(*forced)] = 1.f;
    } else if(const auto supply = supplyGuard_.getForcedBuilding(getAIInterface(), gf))
    {
        // beowulf::SupplyGuard, forced the same way.
        supplyGuard_.noteAttempt(*supply, gf);
        pending_.forced = true;
        pending_.actionMask.assign(numTypes + 1, 0.f);
        pending_.actionMask[static_cast<unsigned>(*supply)] = 1.f;
    }
}

void PpoPlayer::applyAction(int choice)
{
    switch(pending_.type)
    {
        case PendingDecisionType::None: break;
        case PendingDecisionType::BuildOrder: resolveBuildOrder(choice); break;
        case PendingDecisionType::BuildLocation: resolveBuildLocation(choice); break;
    }
}

void PpoPlayer::resolveBuildOrder(int choice)
{
    const unsigned gf = pending_.gf;

    // Explicitly treat the model's noOp output index as noOp here; older code relied on
    // BuildingProperties::isValid() rejecting that enum value implicitly, but be explicit.
    if(choice < 0 || static_cast<unsigned>(choice) == beowulf::BuildOrderNoOpIndex)
    {
        // noOp: go idle, next BuildOrder decision is raised at the next decision interval.
        pending_ = PendingDecision{};
        return;
    }

    const auto type = static_cast<BuildingType>(choice);
    if(!BuildingProperties::isValid(type) || !getAIInterface().canBuildBuildingtype(type))
    {
        // Invalid / unbuildable: treat like noOp.
        pending_ = PendingDecision{};
        return;
    }

    const beowulf::GameObserver observer(static_cast<const GameWorld&>(gwb), playerId, gf);
    std::vector<MapPoint> candidatePoints;
    beowulf::Observation obs = observer.observeBuildLocations(type, &candidatePoints);
    // Like beowulf::Beowulf::selectBuildLocation: drop candidates conflicting with a site queued
    // earlier (not executed yet), otherwise multi-builds within one interval pick overlapping
    // spots that silently fail once executed.
    if(!pendingBuildSites_.empty())
    {
        const unsigned dim = obs.candidateFeatureDim;
        std::vector<MapPoint> keptPoints;
        std::vector<float> keptFeatures;
        for(size_t i = 0; i < candidatePoints.size(); ++i)
        {
            if(isNearPendingBuildSite(candidatePoints[i]))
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
        // Nothing to build this type on right now -- same as noOp. If the type was forced, the
        // policy gets its regular decision instead (the guard doesn't force again right away).
        const bool forced = pending_.forced;
        pending_ = PendingDecision{};
        if(forced)
            raiseBuildOrderDecision(gf);
        return;
    }

    pending_.type = PendingDecisionType::BuildLocation;
    pending_.buildingType = type;
    pending_.candidates = std::move(candidatePoints);
    pending_.observation = std::move(obs);
}

void PpoPlayer::resolveBuildLocation(int choice)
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
        raiseBuildOrderDecision(gf);
        return;
    }

    // Otherwise end the interval and go idle until the next scheduled decision.
}

void PpoPlayer::connectBuildingSite(const MapPoint& pos, BuildingType type)
{
    const unsigned gf = gwb.getEvMgr().getCurrentGF();
    pruneExpired(pendingRoadTiles_, gf);

    const MapPoint flagPt = gwb.getNeighbour(pos, Direction::SouthEast);
    getAIInterface().SetFlag(flagPt);
    setPendingFlag(flagPt);

    const auto isBlocked = [this, &pos](const MapPoint& pt) {
        if(pendingRoadTiles_.count(pt) > 0)
            return true;
        for(const auto& entry : pendingBuildSites_)
        {
            // Like beowulf::Beowulf::connectBuildingSite: only siblings not executed yet.
            if(entry.first != pos && gwb.calcDistance(pt, entry.first) <= 2 && !isPlacedInWorld(gwb, entry.first))
                return true;
        }
        return false;
    };
    beowulf::RoadBuilder roadBuilder(gwb, pos, BUILDING_SIZE[type]);
    std::vector<Direction> route;
    if(roadBuilder.findConnectionToNearestFlag(flagPt, &route, beowulf::RoadBuilder::ShortestNoFlags, nullptr,
                                               isBlocked))
    {
        getAIInterface().BuildRoad(flagPt, false, route);
        pendingRoadTiles_[flagPt] = gf;
        MapPoint pt = flagPt;
        for(const Direction dir : route)
        {
            pt = gwb.getNeighbour(pt, dir);
            pendingRoadTiles_[pt] = gf;
        }
        return;
    }

    // No connection possible (e.g. the surrounding area changed while the command was queued) --
    // tear the now-useless building site down again instead of leaving it stranded.
    getAIInterface().DestroyBuilding(pos);
    ++buildingSiteStats_.unconnectable;
}

bool PpoPlayer::isNearPendingBuildSite(const MapPoint& pt) const
{
    for(const auto& entry : pendingBuildSites_)
    {
        if(gwb.calcDistance(pt, entry.first) <= 2)
            return true;
    }
    return false;
}

void PpoPlayer::onNotification(const BuildingNote& note)
{
    switch(note.type)
    {
        case BuildingNote::BuildingSiteAdded:
            ++buildingSiteStats_.added;
            connectBuildingSite(note.pos, note.bld);
            break;
        case BuildingNote::Destroyed:
        case BuildingNote::Lost:
        case BuildingNote::LostLand: roadNetworkDirty_ = true; break;
        case BuildingNote::NoRessources:
            deconstructionPlanner_.onNoMoreResources(note.pos, note.bld);
            roadNetworkDirty_ = true;
            break;
        case BuildingNote::Captured: economyManager_.onMilitaryBuildingOccupied(note.pos); break;
        case BuildingNote::SetBuildingSiteFailed: ++buildingSiteStats_.failed; break;
        case BuildingNote::DestructionFailed:
        case BuildingNote::Constructed:
        case BuildingNote::LuaOrder:
        default: break;
    }
}

void PpoPlayer::onNotification(const RoadNote& note)
{
    if(note.type == RoadNote::ConstructionFailed)
        roadNetworkDirty_ = true;
}

beowulf::Observation PpoPlayer::observeGlobal(unsigned gf) const
{
    const beowulf::GameObserver observer(static_cast<const GameWorld&>(gwb), playerId, gf);
    return observer.observeBuildOrder();
}

} // namespace s25py
