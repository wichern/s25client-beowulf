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
#include "buildings/nobBaseMilitary.h"
#include "buildings/nobHQ.h"
#include "buildings/nobMilitary.h"
#include "helpers/containerUtils.h"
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
#include "gameData/MilitaryConsts.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace beowulf {

namespace {
    /// Interval of the periodic fixRoadNetwork run (in addition to the notification-triggered one).
    constexpr unsigned FixRoadNetworkIntervalGf = 1000;
    /// Commands are executed with a delay of a few network frames; until then fixRoadNetwork must not
    /// handle the affected flags again.
    constexpr unsigned PendingCommandTimeoutGf = 500;
    /// Maximum number of buildings tryBuildNext places in a single decision interval. AIJH places
    /// several per interval too (replay-data-extraction already labels such bursts against a single
    /// interval-start observation), so this just lifts Beowulf's own cap to match what the BuildOrder
    /// model was trained on, without needing a new dataset/model format.
    constexpr unsigned MaxBuildsPerInterval = 5;
    /// How often tryAttack looks for an attack opportunity. Coarser than BuildOrderDecisionIntervalGf
    /// since scanning all military buildings/targets is comparatively expensive and attacks don't
    /// need frame-perfect timing.
    constexpr unsigned AttackDecisionIntervalGf = 200;
    /// Rule-of-thumb limit on how many of our own military buildings tryAttack inspects per call, to
    /// keep its cost bounded for players with many buildings (mirrors AIPlayerJH::TryToAttack's
    /// `limit`/random-chance throttle, simplified to a hard cap since Beowulf already runs this only
    /// every AttackDecisionIntervalGf rather than every GF).
    constexpr unsigned MaxMilitaryBuildingsToScan = 40;

    /// True if a building (site) already exists at pt, i.e. a queued SetBuildingSite was executed.
    bool isPlacedInWorld(const GameWorldBase& gwb, const MapPoint& pt)
    {
        const NodalObjectType no = gwb.getNO(pt)->getType();
        return no == NodalObjectType::Building || no == NodalObjectType::Buildingsite;
    }

    /// Drop entries whose queued command is old enough to have been executed (or dropped) by now;
    /// shared by pendingFlags_ and pendingBuildSites_.
    void pruneExpired(std::map<MapPoint, unsigned, MapPointComp>& pending, unsigned gf)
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

Beowulf::Beowulf(const unsigned char playerId, const GameWorldBase& gwb, const AI::Level level)
    : AIPlayer(playerId, gwb, level), deconstructionPlanner_(getAIInterface()), economyManager_(getAIInterface())
{
    NotificationManager& notifications = gwb.getNotifications();
    notificationSubscriptions_.push_back(
      notifications.subscribe<BuildingNote>([this, playerId](const BuildingNote& note) {
          if(note.player == playerId)
              onNotification(note);
      }));
    notificationSubscriptions_.push_back(
      notifications.subscribe<ExpeditionNote>([this, playerId](const ExpeditionNote& note) {
          if(note.player == playerId)
              onNotification(note);
      }));
    notificationSubscriptions_.push_back(
      notifications.subscribe<NodeNote>([this](const NodeNote& note) { onNotification(note); }));
    notificationSubscriptions_.push_back(
      notifications.subscribe<PlayerNodeNote>([this, playerId](const PlayerNodeNote& note) {
          if(note.player == playerId)
              onNotification(note);
      }));
    notificationSubscriptions_.push_back(
      notifications.subscribe<ResourceNote>([this, playerId](const ResourceNote& note) {
          if(note.player == playerId)
              onNotification(note);
      }));
    notificationSubscriptions_.push_back(notifications.subscribe<RoadNote>([this, playerId](const RoadNote& note) {
        if(note.player == playerId)
            onNotification(note);
    }));
    notificationSubscriptions_.push_back(notifications.subscribe<ShipNote>([this, playerId](const ShipNote& note) {
        if(note.player == playerId)
            onNotification(note);
    }));
    notificationSubscriptions_.push_back(notifications.subscribe<ToolNote>([this, playerId](const ToolNote& note) {
        if(note.player == playerId)
            onNotification(note);
    }));

    // Automatically pick up a trained model without requiring callers to pass a path explicitly. If no
    // model has been placed there (yet), we silently keep using the rule-based BuildLocations fallback.
    loadBuildLocationModel(getDefaultBuildLocationModelPath());

    // Same auto-load pattern for the build-order model; silently falls back to the fixed
    // EconomyBuildOrder if no (compatible) model file is present.
    loadBuildOrderModel(getDefaultBuildOrderModelPath());
}

Beowulf::~Beowulf() {}

void Beowulf::runGF(const unsigned gf, bool gfisnwf)
{
    (void)gfisnwf;
    if(economyManagementEnabled_)
        economyManager_.runGF(gf);
    if(gf % decisionIntervalGf_ == 0)
    {
        // Equivalent to gf % FixRoadNetworkIntervalGf == 0 for the default interval, but still
        // fires about once per FixRoadNetworkIntervalGf for intervals that don't divide it.
        if(roadNetworkDirty_ || gf % FixRoadNetworkIntervalGf < decisionIntervalGf_)
            fixRoadNetwork(gf);
        tryBuildNext(gf);
    }
    if(gf % AttackDecisionIntervalGf == 0)
        tryAttack(gf);
}

void Beowulf::fixRoadNetwork(unsigned gf)
{
    roadNetworkDirty_ = false;
    pruneExpired(pendingFlags_, gf);
    RoadBuilder roadBuilder(gwb);
    roadBuilder.fixRoadNetwork(
      getAIInterface(), [this](const MapPoint& pt) { return pendingFlags_.count(pt) > 0; },
      [this, gf](const MapPoint& pt) { pendingFlags_[pt] = gf; });
}

void Beowulf::setPendingFlag(const MapPoint& flagPt)
{
    pendingFlags_[flagPt] = gwb.getEvMgr().getCurrentGF();
}

bool Beowulf::loadBuildLocationModel(const boost::filesystem::path& file)
{
    return buildLocationModel_.Load(file);
}

boost::filesystem::path Beowulf::getDefaultBuildLocationModelPath()
{
    return RttrConfig::getSourceDir() / "libs" / "s25main" / "ai" / "beowulf" / "buildlocation_model.bin";
}

bool Beowulf::loadBuildOrderModel(const boost::filesystem::path& file)
{
    return buildOrderModel_.Load(file);
}

boost::filesystem::path Beowulf::getDefaultBuildOrderModelPath()
{
    return RttrConfig::getSourceDir() / "libs" / "s25main" / "ai" / "beowulf" / "buildorder_model.bin";
}

void Beowulf::tryBuildNext(unsigned gf)
{
    // Build locations are searched around warehouses (incl. HQ) and border military buildings.
    if(getAIInterface().getStorehouses().empty())
        return;

    pruneExpired(pendingBuildSites_, gf);

    if(!buildOrderModel_.isLoaded())
    {
        warnNoBuildOrderModel();
        return;
    }

    // AIPlayer only exposes the abstract GameWorldBase, but every real caller (AIFactory::Create
    // is only ever invoked with Game::world_, and all test fixtures use GameWorld too) actually
    // constructs it with a concrete GameWorld, which GameObserver needs internally.
    const GameObserver observer(static_cast<const GameWorld&>(gwb), playerId, gf);
    const Observation obs = observer.BuildOrder();
    const std::vector<float> scores = buildOrderModel_.score(obs);
    if(scores.empty())
    {
        // Model loaded but couldn't produce a usable ranking (e.g. dimension mismatch).
        warnNoBuildOrderModel();
        return;
    }

    // Rule-based safeguards against stalling at the start (see ExpansionGuard) and against a missing
    // soldier supply chain (see SupplyGuard), independent of the model's build/no-build decision.
    if(expansionGuardEnabled_)
    {
        if(const auto forced = expansionGuard_.getForcedBuilding(getAIInterface(), gf))
        {
            expansionGuard_.noteAttempt(gf);
            tryBuildType(*forced, gf);
        }
    }
    if(supplyGuardEnabled_)
    {
        if(const auto forced = supplyGuard_.getForcedBuilding(getAIInterface(), gf))
        {
            supplyGuard_.noteAttempt(*forced, gf);
            tryBuildType(*forced, gf);
        }
    }

    // Sample the build/no-build decision from the model's (well calibrated) probability, like the
    // imitated player: argmax would compare noOp against each single type and almost never build.
    const float buildProbability = buildOrderModel_.buildProbability(scores);
    if(std::uniform_real_distribution<float>(0.f, 1.f)(AI::getRandomGenerator()) >= buildProbability)
        return;

    std::vector<BuildingType> ranked = buildOrderModel_.rankBuildingTypes(scores);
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

    // Place more than one building per interval, like AIJH does (replay-data-extraction already
    // labels such bursts against this same interval-start observation/ranking, so re-observing
    // between builds isn't needed and would be inconsistent with how the model was trained).
    // Only fall back to a few next-best types if one can't be placed, to not end up building
    // something the model considers unlikely; give up entirely after too many consecutive
    // failures, regardless of how many buildings were already placed this interval.
    constexpr unsigned maxConsecutiveFailures = 3;
    unsigned builds = 0;
    unsigned consecutiveFailures = 0;
    for(auto it = ranked.begin();
        it != ranked.end() && builds < MaxBuildsPerInterval && consecutiveFailures < maxConsecutiveFailures; ++it)
    {
        if(!BuildingProperties::isValid(*it)
           || (expansionGuardEnabled_ && expansionGuard_.isBlocked(getAIInterface(), *it)))
            continue;
        // Every build beyond the first re-draws the same build/no-build decision, so a burst's
        // length roughly follows the model's calibrated build probability instead of always
        // maxing out MaxBuildsPerInterval.
        if(builds > 0 && std::uniform_real_distribution<float>(0.f, 1.f)(AI::getRandomGenerator()) >= buildProbability)
            break;
        if(tryBuildType(*it, gf))
        {
            ++builds;
            consecutiveFailures = 0;
        } else
            ++consecutiveFailures;
    }
}

void Beowulf::warnNoBuildOrderModel()
{
    if(buildOrderModelWarningSent_)
        return;
    buildOrderModelWarningSent_ = true;
    getAIInterface().chat("Beowulf: no usable build-order model available, will not build anything.");
}

bool Beowulf::tryBuildType(BuildingType type, unsigned gf)
{
    if(!getAIInterface().canBuildBuildingtype(type))
        return false;

    const MapPoint chosen = selectBuildLocation(type, gf);
    if(!chosen.isValid())
        return false;

    getAIInterface().SetBuildingSite(chosen, type);
    pendingBuildSites_[chosen] = gf;

    // The road is only built once BuildingNote::BuildingSiteAdded confirms that the site was
    // actually placed (SetBuildingSite is only queued here and may fail silently, e.g. because the
    // BQ changed in the meantime) -- see onNotification(const BuildingNote&) / connectBuildingSite().
    return true;
}

void Beowulf::tryAttack(unsigned gf)
{
    RTTR_UNUSED(gf);
    unsigned undefendedTargets = 0;
    std::vector<const nobBaseMilitary*> potentialTargets;

    const std::list<nobMilitary*>& militaryBuildings = getAIInterface().getMilitaryBuildings();
    const unsigned numMilBlds = militaryBuildings.size();
    for(const nobMilitary* milBld : militaryBuildings)
    {
        // Throttle: on average inspect at most MaxMilitaryBuildingsToScan buildings, regardless of
        // how many we have (mirrors AIPlayerJH::TryToAttack).
        if(!AI::randomChance(numMilBlds, MaxMilitaryBuildingsToScan))
            continue;
        if(milBld->getFrontierDistance() == FrontierDistance::Far)
            continue; // inland, nothing attackable nearby

        const MapPoint src = milBld->getPos();
        for(const nobBaseMilitary* target : gwb.lookForMilitaryBuildings(src, 2))
        {
            if(helpers::contains(potentialTargets, target))
                continue;
            if(target->getGOT() == GO_Type::NobMilitary && static_cast<const nobMilitary*>(target)->isNewBuilt())
                continue; // still "under construction" from the attacker's point of view
            if(gwb.calcDistance(src, target->getPos()) >= BASE_ATTACKING_DISTANCE
               || !getAIInterface().isPlayerAttackable(target->getPlayer())
               || !getAIInterface().isVisible(target->getPos()))
                continue;

            if(target->getGOT() != GO_Type::NobMilitary && !target->defendersAvailable())
            {
                // Undefended HQ/harbor -> very attractive, try these first.
                potentialTargets.insert(potentialTargets.begin(), target);
                ++undefendedTargets;
            } else
                potentialTargets.push_back(target);
        }
    }

    // Shuffle everything but the undefended HQs/harbors so we don't always attack the same target
    // among equally good military-building options.
    std::shuffle(potentialTargets.begin() + undefendedTargets, potentialTargets.end(), AI::getRandomGenerator());

    for(const nobBaseMilitary* target : potentialTargets)
    {
        const MapPoint dest = target->getPos();
        unsigned attackersCount = 0;
        unsigned attackersStrength = 0;
        for(const nobBaseMilitary* ownBld : gwb.lookForMilitaryBuildings(dest, 2))
        {
            if(ownBld->getPlayer() != playerId)
                continue;
            const auto* ownMil = dynamic_cast<const nobMilitary*>(ownBld);
            if(!ownMil || ownMil->isUnderAttack())
                continue;
            unsigned newAttackers = 0;
            attackersStrength += ownMil->getSoldiersStrengthForAttack(dest, newAttackers);
            attackersCount += newAttackers;
        }
        if(attackersCount == 0)
            continue;

        if(target->getGOT() == GO_Type::NobMilitary)
        {
            const auto* enemyTarget = static_cast<const nobMilitary*>(target);
            // Only commit if we clear the defenders, or the building is effectively undefended.
            if(enemyTarget->getNumTroops() > 0 && attackersStrength <= enemyTarget->getSoldiersStrength())
                continue;
        }

        getAIInterface().Attack(dest, attackersCount, true);
        return; // one attack per decision tick is enough for now
    }
}

void Beowulf::connectBuildingSite(const MapPoint& pos, BuildingType type)
{
    const unsigned gf = gwb.getEvMgr().getCurrentGF();
    pruneExpired(pendingRoadTiles_, gf);

    const MapPoint flagPt = gwb.getNeighbour(pos, Direction::SouthEast);
    getAIInterface().SetFlag(flagPt);
    setPendingFlag(flagPt);

    const auto isBlocked = [this, &pos](const MapPoint& pt) {
        if(pendingRoadTiles_.count(pt) > 0)
            return true;
        // Also avoid routing through the footprint of a sibling building chosen earlier in the
        // same decision interval but not yet executed in the world (so gwb_ doesn't know about it
        // yet either) -- otherwise the route could cross a tile that becomes occupied once that
        // sibling's SetBuildingSite actually executes (still within this same batch), silently
        // failing this road once it is executed afterwards. Matches the radius used by
        // selectBuildLocation to keep sibling building footprints apart. Sites that already exist in
        // the world are skipped: the road search sees them anyway, and blocking their surroundings
        // for the whole PendingCommandTimeoutGf made many later sites unconnectable.
        for(const auto& entry : pendingBuildSites_)
        {
            if(entry.first != pos && gwb.calcDistance(pt, entry.first) <= 2 && !isPlacedInWorld(gwb, entry.first))
                return true;
        }
        return false;
    };
    RoadBuilder roadBuilder(gwb, pos, BUILDING_SIZE[type]);
    std::vector<Direction> route;
    if(roadBuilder.findConnectionToNearestFlag(flagPt, &route, RoadBuilder::ShortestNoFlags, nullptr, isBlocked))
    {
        getAIInterface().BuildRoad(flagPt, false, route);
        // Reserve the tiles used by this route (and the flag itself) so a building connected later
        // in the same decision interval doesn't compute a route that reuses them -- see
        // pendingRoadTiles_'s doc comment.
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
    // tear the now-useless building site down again instead of leaving it stranded and unreachable.
    getAIInterface().DestroyBuilding(pos);
}

MapPoint Beowulf::selectBuildLocation(BuildingType type, unsigned gf) const
{
    // SetBuildingSite only queues a command, so a point chosen earlier in the same decision
    // interval (tryBuildNext placing several buildings) doesn't yet show up as occupied in the
    // world state / BuildLocations candidates below -- exclude pending ones (and their immediate
    // surroundings, since BQCalculator considers buildings up to radius 2 away, e.g. for castle
    // extensions) so we don't pick a spot that overlaps/conflicts with one already queued but not
    // yet executed, which would silently fail to place once actually executed.
    const auto isPending = [this](const MapPoint& pt) {
        for(const auto& entry : pendingBuildSites_)
        {
            if(gwb.calcDistance(pt, entry.first) <= 2)
                return true;
        }
        return false;
    };

    if(useBuildLocationModel_ && buildLocationModel_.isLoaded())
    {
        // AIPlayer only exposes the abstract GameWorldBase, but every real caller (AIFactory::Create
        // is only ever invoked with Game::world_, and all test fixtures use GameWorld too) actually
        // constructs it with a concrete GameWorld, which GameObserver needs internally.
        const GameObserver observer(static_cast<const GameWorld&>(gwb), playerId, gf);
        std::vector<MapPoint> candidatePoints;
        const Observation obs = observer.BuildLocations(type, &candidatePoints);
        const std::vector<float> scores = buildLocationModel_.score(obs, type);
        if(scores.size() == candidatePoints.size())
        {
            std::vector<unsigned> order(candidatePoints.size());
            std::iota(order.begin(), order.end(), 0u);
            std::sort(order.begin(), order.end(), [&scores](unsigned a, unsigned b) { return scores[a] > scores[b]; });
            for(const unsigned idx : order)
            {
                if(!isPending(candidatePoints[idx]))
                    return candidatePoints[idx];
            }
            // Every candidate is pending from an earlier build this interval -> fall through to
            // the rule-based fallback below (very unlikely, but better than returning nothing).
        }
        // Model loaded but couldn't score this observation (e.g. dimension mismatch) -> fall
        // through to the rule-based fallback below.
    }

    BuildLocations locations(gwb, playerId);
    locations.calculateForPlayer(BUILDING_SIZE[type], BuildingProperties::isMilitary(type));
    const std::vector<MapPoint> candidates = locations.Get(BUILDING_SIZE[type]);
    const auto it =
      std::find_if(candidates.begin(), candidates.end(), [&isPending](const MapPoint& pt) { return !isPending(pt); });
    return it == candidates.end() ? MapPoint::invalid() : *it;
}

void Beowulf::onNotification(const BuildingNote& note)
{
    switch(note.type)
    {
        case BuildingNote::BuildingSiteAdded:
        {
            connectBuildingSite(note.pos, note.bld);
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
                economyManager_.onMilitaryBuildingOccupied(note.pos);
        }
        break;
        case BuildingNote::Lost:
        {
            roadNetworkDirty_ = true;
        }
        break;
        case BuildingNote::NoRessources:
        {
            deconstructionPlanner_.onNoMoreResources(note.pos, note.bld);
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

void Beowulf::onNotification(const ExpeditionNote& note)
{
    (void)note;
}

void Beowulf::onNotification(const NodeNote& note)
{
    (void)note;
}

void Beowulf::onNotification(const PlayerNodeNote& note)
{
    (void)note;
}

void Beowulf::onNotification(const RoadNote& note)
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
            // in between, or a fixRoadNetwork road collided with another one). Let fixRoadNetwork
            // repair whatever is left disconnected.
            roadNetworkDirty_ = true;
        }
        break;
    }
}

void Beowulf::onNotification(const ShipNote& note)
{
    (void)note;
}

void Beowulf::onNotification(const ResourceNote& note)
{
    (void)note;
}

void Beowulf::onNotification(const ToolNote& note)
{
    (void)note;
}

} // namespace beowulf
