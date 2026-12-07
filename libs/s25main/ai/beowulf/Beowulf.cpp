// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/Beowulf.h"
#include "EventManager.h"
#include "RttrConfig.h"
#include "ai/AIInterface.h"
#include "ai/random.h"
#include "buildings/noBuildingSite.h"
#include "buildings/nobBaseWarehouse.h"
#include "buildings/nobMilitary.h"
#include "notifications/BuildingNote.h"
#include "world/GameWorld.h"
#include "gameData/BuildingProperties.h"
#include "gameData/MilitaryConsts.h"
#include <algorithm>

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
    return buildOrder_.load(file);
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

void Beowulf::onRunGF(const unsigned gf)
{
    if(!usesBuildOrderModel())
        return;
    // AIPlayer only exposes the abstract GameWorldBase, but the game always constructs AIs with its
    // concrete GameWorld (AIFactory), which GameObserver needs.
    const auto& world = static_cast<const GameWorld&>(getWorld());
    const AIInterface& aii = getInterface();

    const auto isAllowed = [this, &aii](BuildingType type) {
        // The ExpansionGuard's blocking (no watchtower/fortress before the first military building) is a
        // mask, also used with the learned supply decision (which imitates its forcing part).
        return aii.canBuildBuildingtype(type) && !isOverSiteBudget(aii, type)
               && !(earlyMilitaryMask_ && (expansionGuardEnabled_ || supply_.isLoaded())
                    && expansionGuard_.isBlocked(aii, type));
    };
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

    const auto feasible = [this](BuildingType type) { return this->isFeasible(type); };
    for(const BuildingType type :
        buildOrder_.update(world, getPlayerId(), gf, isAllowed,
                           feasibilityCheck_ ? std::function<bool(BuildingType)>(feasible) : nullptr))
        queueJobsFor(type);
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

MapPoint Beowulf::chooseBuildingPosition(const BuildingType type, const MapPoint aijhChoice)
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
    if(const auto option =
         attack_.decide(world, aii, world.getEvMgr().getCurrentGF(), buildOrder_.getFeatureVersion()))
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
        auto militarySites = static_cast<unsigned>(
          std::count_if(sites.begin(), sites.end(), [](const noBuildingSite* site) {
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
