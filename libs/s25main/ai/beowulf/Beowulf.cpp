// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/Beowulf.h"
#include "EventManager.h"
#include "RttrConfig.h"
#include "ai/AIInterface.h"
#include "ai/aijh/AIConstruction.h"
#include "ai/aijh/AIResourceMap.h"
#include "ai/beowulf/BQCalculatorPreview.h"
#include "ai/random.h"
#include "buildings/noBuildingSite.h"
#include "buildings/nobBaseWarehouse.h"
#include "buildings/nobMilitary.h"
#include "notifications/ArmoryDiagnostics.h"
#include "notifications/ArmoryNote.h"
#include "notifications/BrewingNote.h"
#include "notifications/BuildingNote.h"
#include "notifications/SupplyProducerNote.h"
#include "world/GameWorld.h"
#include "gameData/BuildingConsts.h"
#include "gameData/BuildingProperties.h"
#include "gameData/MilitaryConsts.h"
#include <algorithm>
#include <array>
#include <tuple>

namespace beowulf {

namespace {
    /// The buildings AIJH's planner also places around military buildings, not only around warehouses
    /// (the resource gatherers at the start of AIPlayerJH::planNewBuildings' list).
    bool isPlacedAroundMilitary(BuildingType type)
    {
        switch(type)
        {
            case BuildingType::HarborBuilding:
            case BuildingType::Shipyard:
            case BuildingType::Sawmill:
            case BuildingType::Forester:
            case BuildingType::Farm:
            case BuildingType::Fishery:
            case BuildingType::Woodcutter:
            case BuildingType::Quarry:
            case BuildingType::GoldMine:
            case BuildingType::IronMine:
            case BuildingType::CoalMine:
            case BuildingType::GraniteMine:
            case BuildingType::Hunter:
            case BuildingType::Charburner:
            case BuildingType::Storehouse: return true;
            default: return false;
        }
    }
} // namespace

Beowulf::Beowulf(const unsigned char playerId, const GameWorldBase& gwb, const AI::Level level)
    : AIPlayerJH(playerId, gwb, level)
{
    buildOrder_.load(getDefaultBuildOrderModelPath());
    placement_.load(getDefaultBuildLocationModelPath());
    supply_.load(getDefaultSupplyModelPath());
    buildOrder_.setBuildHistory(&buildHistory_);
    supply_.setBuildHistory(&buildHistory_);
    attack_.setBuildHistory(&buildHistory_);
    subBuildingNotes_ = gwb.getNotifications().subscribe<BuildingNote>([this, playerId](const BuildingNote& note) {
        if(note.player != playerId)
            return;
        if(note.type == BuildingNote::Constructed && note.bld == BuildingType::Armory)
        {
            firstArmoryBuilt_ = true;
            reservedArmory_ = MapPoint::invalid();
        }
        if(note.type == BuildingNote::BuildingSiteAdded)
            buildHistory_.onSiteAdded(note.bld, getWorld().getEvMgr().getCurrentGF());
        const auto it = orderedSites_.find(note.pos);
        if(it == orderedSites_.end())
            return;
        if(note.type == BuildingNote::SetBuildingSiteFailed && usesBuildOrderModel())
            buildOrder_.refund(it->second, getWorld().getEvMgr().getCurrentGF());
        if(note.type == BuildingNote::SetBuildingSiteFailed || note.type == BuildingNote::BuildingSiteAdded)
            orderedSites_.erase(it);
    });
}

Beowulf::~Beowulf() = default;

bool Beowulf::loadBuildOrderModel(const boost::filesystem::path& file)
{
    return buildOrder_.load(file) && (!unifiedConstruction_ || buildOrder_.hasNoOp());
}

bool Beowulf::loadBuildLocationModel(const boost::filesystem::path& file)
{
    return placement_.load(file);
}

boost::filesystem::path Beowulf::getDefaultBuildOrderModelPath()
{
    return RttrConfig::getSourceDir() / "libs" / "s25main" / "ai" / "beowulf" / "buildorder_model.bin";
}

boost::filesystem::path Beowulf::getDefaultBuildLocationModelPath()
{
    return RttrConfig::getSourceDir() / "libs" / "s25main" / "ai" / "beowulf" / "buildlocation_model.bin";
}

boost::filesystem::path Beowulf::getDefaultSupplyModelPath()
{
    return RttrConfig::getSourceDir() / "libs" / "s25main" / "ai" / "beowulf" / "supply_model.bin";
}

bool Beowulf::setUnifiedConstruction(bool enabled)
{
    if(enabled && (!buildOrder_.isLoaded() || !buildOrder_.hasNoOp()))
        return false;
    unifiedConstruction_ = enabled;
    buildOrder_.setSingleDecision(enabled);
    return true;
}

void Beowulf::onRunGF(const unsigned gf)
{
    if(!usesBuildOrderModel())
        return;
    // AIPlayer only exposes the abstract GameWorldBase, but the game always constructs AIs with its
    // concrete GameWorld (AIFactory), which GameObserver needs.
    const auto& world = static_cast<const GameWorld&>(getWorld());
    const AIInterface& aii = getInterface();

    if(reserveArmorySite_ && gf % 500 == 0)
        updateArmoryReservation(gf);
    const auto isAllowed = [this, &aii](BuildingType type) {
        // The ExpansionGuard's blocking (no watchtower/fortress before the first military building) is a
        // mask, also used with the learned supply decision (which imitates its forcing part).
        return aii.canBuildBuildingtype(type) && !isOverSiteBudget(aii, type)
               && !(!unifiedConstruction_ && earlyMilitaryMask_ && (expansionGuardEnabled_ || supply_.isLoaded())
                    && expansionGuard_.isBlocked(aii, type));
    };
    if(!unifiedConstruction_)
    {
        if(expansionGuardEnabled_)
        {
            if(const auto forced = expansionGuard_.getForcedBuilding(aii, gf))
            {
                expansionGuard_.noteAttempt(gf);
                supply_.noteGranted(*forced, gf);
                buildOrder_.reportTeacher(world, getPlayerId(), gf, *forced, isAllowed);
                buildOrder_.grant(*forced, gf);
                queueJobsFor(*forced);
            }
        }
        if(supplyGuardEnabled_)
        {
            if(const auto forced = supplyGuard_.getForcedBuilding(aii, gf))
            {
                supplyGuard_.noteAttempt(*forced, gf);
                supply_.noteGranted(*forced, gf);
                buildOrder_.reportTeacher(world, getPlayerId(), gf, *forced, isAllowed);
                buildOrder_.grant(*forced, gf);
                queueJobsFor(*forced);
            }
        }

        if(const auto supplied = supply_.update(world, aii, gf, buildOrder_.getFeatureVersion(), isAllowed))
        {
            supply_.noteGranted(*supplied, gf);
            buildOrder_.grant(*supplied, gf);
            queueJobsFor(*supplied);
        }
    }

    const auto feasible = [this, &world](BuildingType type) {
        if(type == BuildingType::Armory && armorySiteCheck_)
            return isFeasible(type)
                   && (!usesBuildLocationModel() || placementScope_ == PlacementScope::Military || noCandidateFallback_
                       || placement_.hasUsableCandidate(world, getPlayerId(), type));
        return !feasibilityCheck_ || isFeasible(type);
    };
    for(const BuildingType type : buildOrder_.update(
          world, getPlayerId(), gf, isAllowed,
          feasibilityCheck_ || armorySiteCheck_ ? std::function<bool(BuildingType)>(feasible) : nullptr))
        queueJobsFor(type);
    if(earlyWell_ || earlyBrewery_)
        grantEarlyBrewingOrders(gf, isAllowed);
    if(mineFoodProduction_ || replaceMiningSupply_)
        grantMiningSupplyOrders(gf, isAllowed);
}

void Beowulf::grantMiningSupplyOrders(unsigned gf, const std::function<bool(BuildingType)>& isAllowed)
{
    constexpr unsigned reviewInterval = 500;
    if(gf % reviewInterval != 0 || (!replaceMiningSupply_ && gf < MineSupplyStartGf))
        return;

    constexpr std::array<std::pair<BuildingType, unsigned>, 3> industries{
      {{BuildingType::CoalMine, 3}, {BuildingType::IronMine, 2}, {BuildingType::Ironsmelter, 2}}};
    const auto& player = getWorld().getPlayer(getPlayerId());
    const auto counts = player.getBuildingRegister().getBuildingNums();
    if(replaceMiningSupply_)
    {
        for(const auto& [type, cap] : industries)
            replacementTargets_[type] = std::max(replacementTargets_[type], std::min(cap, counts.buildings[type]));
    }
    if(gf < MineSupplyStartGf)
        return;

    const auto canGrant = [&](BuildingType type) {
        return !buildOrder_.hasToken(type) && isAllowed(type) && isFeasible(type);
    };
    const auto grant = [&](BuildingType type, const char* cause) {
        getWorld().getNotifications().publish(MiningOrderNote{cause, getPlayerId(), type});
        buildOrder_.grant(type, gf);
        queueJobsFor(type);
    };
    if(replaceMiningSupply_)
    {
        for(const auto& [type, cap] : industries)
        {
            if(gf >= nextReplacementGf_[type]
               && counts.buildings[type] + counts.buildingSites[type] < replacementTargets_[type] && canGrant(type))
            {
                constexpr unsigned replacementRetryInterval = 6000;
                nextReplacementGf_[type] = gf + replacementRetryInterval;
                grant(type, "replacement_authorized");
                break;
            }
        }
    }

    if(!mineFoodProduction_)
        return;
    const unsigned mines = counts.buildings[BuildingType::CoalMine] + counts.buildings[BuildingType::IronMine];
    const auto& inventory = player.getInventory();
    const unsigned food = inventory[GoodType::Fish] + inventory[GoodType::Meat] + inventory[GoodType::Bread];
    if(food >= std::min(12u, 2 * mines))
        return;
    const auto fishery = BuildingType::Fishery;
    const auto hunter = BuildingType::Hunter;
    if(counts.buildingSites[fishery] || counts.buildingSites[hunter] || buildOrder_.hasToken(fishery)
       || buildOrder_.hasToken(hunter) || counts.buildings[fishery] + counts.buildings[hunter] >= 5)
        return;
    for(const auto type : {fishery, hunter})
    {
        if(canGrant(type))
        {
            grant(type, "mine_food_authorized");
            break;
        }
    }
}

void Beowulf::grantEarlyBrewingOrders(unsigned gf, const std::function<bool(BuildingType)>& isAllowed)
{
    constexpr unsigned firstWellGf = 8000;
    constexpr unsigned firstBreweryGf = 12000;
    constexpr unsigned lastEarlyOrderGf = 40000;
    constexpr unsigned retryIntervalGf = 1000;
    if(gf < firstWellGf || gf > lastEarlyOrderGf || gf % retryIntervalGf != 0)
        return;

    const auto& player = getWorld().getPlayer(getPlayerId());
    const auto counts = player.getBuildingRegister().getBuildingNums();
    const auto exists = [&](BuildingType type) { return counts.buildings[type] || counts.buildingSites[type]; };
    const auto grantFirst = [&](BuildingType type) {
        if(buildHistory_.lastSiteGf(type) != BuildHistory::Never || exists(type) || buildOrder_.hasToken(type)
           || !isAllowed(type) || !isFeasible(type))
            return;
        buildOrder_.grant(type, gf);
        queueJobsFor(type);
    };

    if(earlyWell_)
        grantFirst(BuildingType::Well);
    if(earlyBrewery_ && gf >= firstBreweryGf && exists(BuildingType::Farm))
        grantFirst(BuildingType::Brewery);
}

bool Beowulf::isFeasible(const BuildingType type)
{
    // Same anchors as queueJobsFor (and AIJH's planner): storehouses, and military buildings for military
    // types and the buildings AIJH also places around them. Feasible if AIJH's own position search finds a
    // spot around any of them -- otherwise a token for it could never be spent.
    const AIInterface& aii = getInterface();
    const bool military = BuildingProperties::isMilitary(type);
    if(military || type != BuildingType::Storehouse)
    {
        for(const nobBaseWarehouse* wh : aii.getStorehouses())
        {
            if(findPositionByRules(type, wh->getPos()).isValid())
                return true;
        }
    }
    if(military || isPlacedAroundMilitary(type))
    {
        for(const nobMilitary* bld : aii.getMilitaryBuildings())
        {
            if(findPositionByRules(type, bld->getPos()).isValid())
                return true;
        }
    }
    return false;
}

void Beowulf::queueJobsFor(const BuildingType type)
{
    if(type == BuildingType::Armory)
        getWorld().getNotifications().publish(ArmoryNote{ArmoryNote::Authorized, getPlayerId(), MapPoint::invalid()});
    else if(type == BuildingType::Brewery)
        getWorld().getNotifications().publish(BreweryOrderNote{"authorized", getPlayerId()});
    else if(isMiningSupplyProducer(type))
        getWorld().getNotifications().publish(MiningOrderNote{"authorized", getPlayerId(), type});
    const AIInterface& aii = getInterface();
    if(BuildingProperties::isMilitary(type))
    {
        // AIJH also queues military jobs itself every planning round; its chooseMilitaryBuildingType
        // returns the token's type.
        if(!aii.getMilitaryBuildings().empty())
            addMilitaryBuildJob(AI::randomElement(aii.getMilitaryBuildings())->getPos());
        else if(!aii.getStorehouses().empty())
            addMilitaryBuildJob(aii.getStorehouses().front()->getPos());
        return;
    }
    // A storehouse is never placed within 15 of another storehouse, so only around military buildings.
    if(type != BuildingType::Storehouse)
        addBuildJobAroundEveryWarehouse(type);
    if(isPlacedAroundMilitary(type))
        addBuildJobAroundEveryMilBld(type);
}

bool Beowulf::isBuildingWanted(const BuildingType type) const
{
    if(!usesBuildOrderModel())
        return AIPlayerJH::isBuildingWanted(type);
    return buildOrder_.hasToken(type);
}

helpers::OptionalEnum<BuildingType> Beowulf::chooseMilitaryBuildingType(const MapPoint pt)
{
    if(!usesBuildOrderModel())
        return AIPlayerJH::chooseMilitaryBuildingType(pt);
    return buildOrder_.militaryToken();
}

MapPoint Beowulf::preferProtectedMineSite(BuildingType type, MapPoint preferred)
{
    const auto& world = getWorld();
    const auto& player = world.getPlayer(getPlayerId());
    const auto& buildings = player.getBuildingRegister();
    const auto siteSafety = [&](MapPoint pt) {
        const auto covers = [&](const nobBaseMilitary* building) {
            return building->getMilitaryRadius()
                   && world.calcDistance(building->getPos(), pt) <= building->getMilitaryRadius();
        };
        bool inlandSupport = false;
        unsigned cover = 0;
        for(const auto* building : buildings.getMilitaryBuildings())
        {
            if(building->isNewBuilt() || !covers(building))
                continue;
            ++cover;
            if(building->getFrontierDistance() != FrontierDistance::Near)
                inlandSupport = true;
        }
        for(const auto* warehouse : buildings.getStorehouses())
        {
            if(covers(warehouse))
            {
                inlandSupport = true;
                ++cover;
            }
        }
        unsigned hostileDistance = 9;
        unsigned borderDepth = 4;
        world.checkPointsInRadius(
          pt, 8,
          [&](MapPoint nearby, unsigned distance) {
              const unsigned owner = world.getNode(nearby).owner;
              if(owner != getPlayerId() + 1u)
                  borderDepth = std::min(borderDepth, distance);
              if(!owner || !player.isAttackable(owner - 1))
                  return false;
              hostileDistance = distance;
              return true;
          },
          false);
        return std::make_tuple(hostileDistance > 4, inlandSupport, std::min(cover, 2u), hostileDistance, borderDepth);
    };

    const auto baselineSafety = siteSafety(preferred);
    const auto& resourceMap = getResMap(type == BuildingType::CoalMine ? AIResource::Coal : AIResource::Ironore);
    constexpr unsigned alternativeRadius = 6;
    const int minimumResourceValue = std::max(1, resourceMap[preferred] * 3 / 4);
    const MapPoint alternative =
      resourceMap.findBestPosition(preferred, BuildingQuality::Mine, alternativeRadius, minimumResourceValue,
                                   [&](MapPoint pt) { return siteSafety(pt) > baselineSafety; });
    if(!alternative.isValid())
        return preferred;
    ++protectedMineSelections_;
    return alternative;
}

void Beowulf::updateArmoryReservation(unsigned gf)
{
    if(gf < 1000)
        return;
    if(firstArmoryBuilt_ || gf > 180000)
    {
        reservedArmory_ = MapPoint::invalid();
        return;
    }
    const auto& aii = getInterface();
    if(reservedArmory_.isValid()
       && canUseBq(aii.getBuildingQuality(reservedArmory_), BUILDING_SIZE[BuildingType::Armory])
       && allowsBuildingAt(BuildingType::Armory, reservedArmory_))
        return;
    reservedArmory_ = MapPoint::invalid();
    const auto counts = getWorld().getPlayer(getPlayerId()).getBuildingRegister().getBuildingNums();
    if(counts.buildingSites[BuildingType::Armory] || counts.buildings[BuildingType::Armory])
        return;
    for(const auto* wh : aii.getStorehouses())
    {
        reservedArmory_ = findPositionByRules(BuildingType::Armory, wh->getPos());
        if(reservedArmory_.isValid())
        {
            getWorld().getNotifications().publish(ArmoryJobNote{"site_reserved", getPlayerId(), reservedArmory_});
            return;
        }
    }
}

bool Beowulf::allowsBuildingAt(BuildingType type, MapPoint pos)
{
    if(type == BuildingType::Armory)
        return !checkArmoryRoad_ || getConstruction().canConnectArmorySite(pos);
    if(!reservedArmory_.isValid())
        return true;
    const auto& world = getWorld();
    if(world.calcDistance(reservedArmory_, pos) > 3)
        return true;
    if(pos == reservedArmory_ || pos == world.getNeighbour(reservedArmory_, Direction::SouthEast))
        return false;
    const BQCalculatorPreview preview(world, pos, BUILDING_SIZE[type]);
    return canUseBq(preview(reservedArmory_, [&](MapPoint pt) { return world.isOnRoad(pt); }),
                    BUILDING_SIZE[BuildingType::Armory]);
}

MapPoint Beowulf::chooseBuildingPosition(const BuildingType type, const MapPoint aijhChoice)
{
    const auto& aii = getInterface();
    if(type == BuildingType::Armory && reservedArmory_.isValid()
       && canUseBq(aii.getBuildingQuality(reservedArmory_), BUILDING_SIZE[type])
       && allowsBuildingAt(type, reservedArmory_))
        return reservedArmory_;
    MapPoint preferred = chooseDefaultBuildingPosition(type, aijhChoice);
    if(preferProtectedMineSites_ && preferred.isValid()
       && (type == BuildingType::CoalMine || type == BuildingType::IronMine))
        preferred = preferProtectedMineSite(type, preferred);
    if(preferred.isValid() && ((type == BuildingType::Armory && checkArmoryRoad_) || reservedArmory_.isValid())
       && !allowsBuildingAt(type, preferred))
    {
        if(type == BuildingType::Armory)
            getWorld().getNotifications().publish(ArmoryJobNote{"road_precheck_rejected", getPlayerId(), preferred});
        return aijhChoice;
    }
    return preferred;
}

MapPoint Beowulf::chooseDefaultBuildingPosition(const BuildingType type, const MapPoint aijhChoice)
{
    if(!usesBuildLocationModel())
        return aijhChoice;
    const bool military = BuildingProperties::isMilitary(type);
    if((placementScope_ == PlacementScope::Military && !military)
       || (placementScope_ == PlacementScope::Economy && military))
        return aijhChoice;
    // A model that can't score the observation (e.g. trained with other features) must not stall the
    // AI: use AIJH's spot then.
    const auto spot = placement_.select(static_cast<const GameWorld&>(getWorld()), getPlayerId(), type);
    if(!spot)
        return aijhChoice;
    // No candidate of the model's own search although AIJH found a valid spot (frequent for military
    // buildings late in the game): optionally use AIJH's spot instead of not building at all.
    if(!spot->isValid() && noCandidateFallback_)
        return aijhChoice;
    return *spot;
}

void Beowulf::onConstructionOrdered(const BuildingType type, const MapPoint pt)
{
    if(type == BuildingType::Armory && pt == reservedArmory_)
        getWorld().getNotifications().publish(ArmoryJobNote{"reserved_site_used", getPlayerId(), pt});
    if(type == BuildingType::Brewery)
        getWorld().getNotifications().publish(BreweryOrderNote{"queued", getPlayerId(), pt});
    else if(isMiningSupplyProducer(type))
        getWorld().getNotifications().publish(MiningOrderNote{"queued", getPlayerId(), type, pt});
    if(usesBuildOrderModel())
    {
        buildOrder_.spend(type);
        orderedSites_[pt] = type;
    }
}

void Beowulf::tryToAttack()
{
    if(!attack_.isActive())
    {
        AIPlayerJH::tryToAttack();
        return;
    }
    const auto& world = static_cast<const GameWorld&>(getWorld());
    AIInterface& aii = getInterface();
    if(const auto option = attack_.decide(world, aii, world.getEvMgr().getCurrentGF(), buildOrder_.getFeatureVersion()))
        aii.Attack(option->pos, option->attackers, true);
}

bool Beowulf::isAttackWorthwhile(const nobBaseMilitary& target, const unsigned attackersCount,
                                 const unsigned attackersStrength) const
{
    if(warehouseAttackCheck_)
    {
        if(const auto* warehouse = dynamic_cast<const nobBaseWarehouse*>(&target))
        {
            unsigned defendersStrength = 0;
            for(unsigned rank = 0; rank < NUM_SOLDIER_RANKS; ++rank)
                defendersStrength += HITPOINTS[rank] * warehouse->getNumRealFigures(SOLDIER_JOBS[rank]);
            if(attackersStrength <= defendersStrength)
                return false;
        }
    }
    return AIPlayerJH::isAttackWorthwhile(target, attackersCount, attackersStrength);
}

bool Beowulf::isOverSiteBudget(const AIInterface& aii, BuildingType type) const
{
    if(maxOpenSites_ == 0 && !militarySiteRule_)
        return false;
    const auto& sites = aii.getBuildingSites();
    if(maxOpenSites_ > 0 && !(openSitesExemptMilitary_ && BuildingProperties::isMilitary(type)))
    {
        const unsigned limit =
          maxOpenSites_ + (boardsPerExtraSite_ > 0 ? amountInStorage(GoodType::Boards) / boardsPerExtraSite_ : 0u);
        if(sites.size() + orderedSites_.size() >= limit)
            return true;
    }
    if(militarySiteRule_ && BuildingProperties::isMilitary(type))
    {
        auto militarySites =
          static_cast<unsigned>(std::count_if(sites.begin(), sites.end(), [](const noBuildingSite* site) {
              return BuildingProperties::isMilitary(site->getBuildingType());
          }));
        for(const auto& entry : orderedSites_)
            militarySites += BuildingProperties::isMilitary(entry.second) ? 1u : 0u;
        if(militarySites >= aii.getMilitaryBuildings().size() + 3)
            return true;
    }
    return false;
}

} // namespace beowulf
