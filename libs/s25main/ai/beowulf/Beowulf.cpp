// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/Beowulf.h"
#include "EventManager.h"
#include "GlobalGameSettings.h"
#include "RoadSegment.h"
#include "RttrConfig.h"
#include "RttrForeachPt.h"
#include "addons/const_addons.h"
#include "ai/AIInterface.h"
#include "ai/aijh/AIConstruction.h"
#include "ai/aijh/AIResourceMap.h"
#include "ai/beowulf/BQCalculatorPreview.h"
#include "ai/random.h"
#include "buildings/noBuildingSite.h"
#include "buildings/nobBaseWarehouse.h"
#include "buildings/nobMilitary.h"
#include "buildings/nobUsual.h"
#include "figures/nofCarrier.h"
#include "figures/nofFarmhand.h"
#include "figures/nofPassiveSoldier.h"
#include "notifications/ArmoryDiagnostics.h"
#include "notifications/ArmoryNote.h"
#include "notifications/BrewingNote.h"
#include "notifications/BuildingNote.h"
#include "notifications/SupplyProducerNote.h"
#include "world/GameWorld.h"
#include "nodeObjs/noFlag.h"
#include "nodeObjs/noTree.h"
#include "gameTypes/MineResourceBehavior.h"
#include "gameData/BuildingConsts.h"
#include "gameData/BuildingProperties.h"
#include "gameData/JobConsts.h"
#include "gameData/MilitaryConsts.h"
#include <algorithm>
#include <array>
#include <numeric>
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
    setUnifiedConstruction(true);
    placement_.load(getDefaultBuildLocationModelPath());
    buildOrder_.setBuildHistory(&buildHistory_);
    supply_.setBuildHistory(&buildHistory_);
    attack_.setBuildHistory(&buildHistory_);
    subBuildingNotes_ = gwb.getNotifications().subscribe<BuildingNote>([this, playerId](const BuildingNote& note) {
        if(note.player != playerId)
            return;
        if((useFrontPolicy_ || supplyPlan_[3] || depositPlan_[0])
           && (frontPolicy_.expansionCost || frontPolicy_.replacementReserve))
        {
            if(note.type == BuildingNote::BuildingSiteAdded && BuildingProperties::isMilitary(note.bld))
                frontStats_.redirected += redirected_.erase(note.pos);
            if(note.type == BuildingNote::SetBuildingSiteFailed)
                redirected_.erase(note.pos);
            if(depositPlan_[0] && note.type == BuildingNote::Constructed
               && (note.bld == BuildingType::CoalMine || note.bld == BuildingType::IronMine))
            {
                const auto it = depositTargets_.find(note.pos);
                if(it != depositTargets_.end() && it->second.first == note.bld)
                {
                    if(!it->second.second)
                        ++claimedSites_;
                    ++targetedMines_;
                    if(minePlan_[0])
                    {
                        const auto* mine = getWorld().getSpecObj<nobUsual>(note.pos);
                        if(mine && !getConstruction().isConnectedToRoadSystem(mine->getFlag()))
                            getConstruction().addConnectFlagJob(mine->getFlag());
                    }
                    depositTargets_.erase(it);
                }
            }
            const auto planned = plannedMines_.find(note.pos);
            if(planned != plannedMines_.end() && planned->second == note.bld)
            {
                if(note.type == BuildingNote::BuildingSiteAdded)
                    ++frontStats_.minesStarted;
                if(note.type == BuildingNote::Constructed)
                {
                    ++frontStats_.minesReady;
                    getWorld().getNotifications().publish(
                      MiningOrderNote{"expansion_ready", getPlayerId(), note.bld, note.pos});
                    frontStats_.overlapping += getInterface().getBuildings(note.bld).size() > 1;
                }
                if(note.type == BuildingNote::Constructed || note.type == BuildingNote::Destroyed
                   || note.type == BuildingNote::SetBuildingSiteFailed)
                    plannedMines_.erase(planned);
            }
        }
        if(retiring_.isValid() && note.pos == retiring_
           && (note.type == BuildingNote::Lost || note.type == BuildingNote::DestructionFailed))
        {
            frontStats_.retired += note.type == BuildingNote::Lost;
            retiring_ = MapPoint::invalid();
        }
        if(useFrontPolicy_ && note.bld == BuildingType::Catapult)
        {
            frontStats_.sites += note.type == BuildingNote::BuildingSiteAdded;
            frontStats_.completed += note.type == BuildingNote::Constructed;
        }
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
    if(!buildOrder_.load(file))
        return false;
    if(unifiedConstruction_ && !buildOrder_.hasNoOp())
    {
        buildOrder_.unload();
        return false;
    }
    return true;
}

bool Beowulf::loadBuildLocationModel(const boost::filesystem::path& file)
{
    return placement_.load(file);
}

boost::filesystem::path Beowulf::getDefaultBuildOrderModelPath()
{
    return RttrConfig::getSourceDir() / "libs" / "s25main" / "ai" / "beowulf" / "construction_model.bin";
}

boost::filesystem::path Beowulf::getSplitBuildOrderModelPath()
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

// Keep the game independent of training directories. The exported weights are
// checked against timber_v15.txt and campaign_v21.txt by test_late_focus.py.
void Beowulf::applyBundledCampaign()
{
    requireGarrison(true);
    setTimberWeights({4, 11, -16, 2, -5, 6, -4, -5, 3, 1, -4, 1, 4, 4, -1});
    setRecruitmentWeights({-6, -4, -14, -11, -10, -9, -1, 5, -6, 5, 3, 4, 3, -2, 0, 44, 34, 113, -48, 82});
    setCampaignGarrisons({-1, 3, 3, -4}, 6, -8, -1);
    setCoinWeights({-9, 5, 9, -1, 1, -1, -1, 6});
    setFinishWeights({-8, -2, 0, 17, 7, 6, -12, -137, -112, 2});
}

bool Beowulf::setUnifiedConstruction(bool enabled)
{
    if(enabled == unifiedConstruction_ && buildOrder_.isLoaded())
        return true;
    unifiedConstruction_ = enabled;
    buildOrder_.setSingleDecision(enabled);
    if(enabled)
    {
        supply_.unload();
        return loadBuildOrderModel(getDefaultBuildOrderModelPath());
    }
    supply_.load(getDefaultSupplyModelPath());
    return loadBuildOrderModel(getSplitBuildOrderModelPath());
}

void Beowulf::manageReserves(unsigned gf)
{
    auto& ai = getInterface();
    const auto& world = getWorld();
    const auto& player = world.getPlayer(getPlayerId());
    unsigned coal = 0, ore = 0;
    RTTR_FOREACH_PT(MapPoint, world.getSize())
    {
        const auto& node = world.getNode(pt);
        if(node.owner != getPlayerId() + 1)
            continue;
        if(node.resources.getType() == ResourceType::Coal)
            coal += node.resources.getAmount();
        else if(node.resources.getType() == ResourceType::Iron)
            ore += node.resources.getAmount();
    }
    const auto& stat = player.getStatistic(StatisticTime::T15Minutes);
    const auto recent = [&](unsigned category, unsigned samples = 10) {
        unsigned sum = 0;
        for(unsigned step = 0; step < samples; ++step)
            sum += stat.merchandiseData[category][(stat.currentIndex + NUM_STAT_STEPS - step) % NUM_STAT_STEPS];
        return sum;
    };
    // Ease the budget as the game progresses. Never use the benchmark time limit.
    const auto periods = frontPolicy_.reservePeriods - std::min(frontPolicy_.reservePeriods, (gf - 40000) / 10000);
    std::set<unsigned> paused;
    const auto regulate = [&](BuildingType type, bool stop, bool resume, unsigned limit = 0) {
        const auto& buildings = ai.getBuildings(type);
        const auto eligible = [&](const auto* b) {
            return b->hasWorker() && (!b->isProductionDisabled() || pausedProducers_.count(b->getObjId()));
        };
        // Rotate to avoid pinning the budget to a mine with stalled deliveries.
        const unsigned staffed = limit ? std::count_if(buildings.begin(), buildings.end(), eligible) : 0;
        unsigned index = staffed ? (gf / 6000) % staffed : 0;
        for(const auto* b : buildings)
        {
            const bool managed = pausedProducers_.count(b->getObjId()) != 0;
            if(!managed && b->isProductionDisabled())
                continue;
            const bool queued = staffed > limit && eligible(b) && (index++ % staffed >= limit);
            const bool pause = stop || queued || (managed && !resume);
            if(pause)
                paused.insert(b->getObjId());
            if(pause != b->isProductionDisabled())
                ai.SetProductionEnabled(b->getPos(), !pause);
        }
    };
    using B = BuildingType;
    const bool finiteCoal = isMineResourceDepletable(world.getGGS(), B::CoalMine);
    const bool finiteOre = isMineResourceDepletable(world.getGGS(), B::IronMine);
    const auto limit = periods ? frontPolicy_.mineLimit : 0u;
    if(frontPolicy_.jointStart)
    {
        const auto& inv = ai.getInventory();
        const auto window = frontPolicy_.sampleWindow;
        const bool behind = world.getNumPlayers() == 2
                            && world.getGGS().getSelection(AddonId::STATISTICS_VISIBILITY) == 0
                            && player.getStatisticCurrentValue(StatisticType::Military)
                                 < world.getPlayer(1 - getPlayerId()).getStatisticCurrentValue(StatisticType::Military);
        const auto budget = frontPolicy_.budget(coal + inv[GoodType::Coal], ore + inv[GoodType::IronOre],
                                                recent(9, window), recent(10, window), behind);
        if(frontPolicy_.reservePeriods)
        {
            // Apply the V10 extraction allowance only while matched reserves are low.
            const bool pace = finiteCoal && finiteOre && budget.pace && periods;
            regulate(B::CoalMine, pace && FrontPolicy::pauseExtraction(coal, recent(6), periods), true, pace ? 1 : 0);
            regulate(B::IronMine, pace && FrontPolicy::pauseExtraction(ore, recent(7), periods), true, pace ? 1 : 0);
        }
        regulate(B::Ironsmelter, finiteCoal && finiteOre && budget.pauseIron, true);
        regulate(B::Mint, finiteCoal && finiteOre && budget.pauseMint, true);
        pausedProducers_.swap(paused);
        return;
    }
    regulate(B::CoalMine, finiteCoal && coal <= 150 && FrontPolicy::pauseExtraction(coal, recent(6), periods), true,
             finiteCoal && coal <= 150 ? limit : 0);
    regulate(B::IronMine, finiteOre && ore <= 80 && FrontPolicy::pauseExtraction(ore, recent(7), periods), true,
             finiteOre && ore <= 80 ? limit : 0);
    regulate(B::Mint, finiteCoal && coal <= 150 && frontPolicy_.coinCap && recent(10) >= frontPolicy_.coinCap, true);
    if(frontPolicy_.limitSurplus)
    {
        const auto& inventory = ai.getInventory();
        regulate(B::Brewery, inventory[GoodType::Beer] > 45, inventory[GoodType::Beer] < 20);
        regulate(B::Sawmill, inventory[GoodType::Boards] > 200, inventory[GoodType::Boards] < 100);
    }
    pausedProducers_.swap(paused);
}

void Beowulf::reviewEndgame(unsigned gf)
{
    const auto& world = static_cast<const GameWorld&>(getWorld());
    auto& ai = getInterface();
    using B = BuildingType;
    if(!isMineResourceDepletable(world.getGGS(), B::CoalMine) || !isMineResourceDepletable(world.getGGS(), B::IronMine))
        return;

    unsigned coal = accessible_[B::CoalMine], ore = accessible_[B::IronMine], iron = 0;
    for(const auto* store : ai.getStorehouses())
    {
        coal += store->getNumRealWares(GoodType::Coal);
        ore += store->getNumRealWares(GoodType::IronOre);
        iron += store->getNumRealWares(GoodType::Iron);
    }
    for(const auto* smelter : ai.getBuildings(B::Ironsmelter))
    {
        ore += smelter->getNumWares(0);
        coal += smelter->getNumWares(1);
    }
    scarce_ = frontPolicy_.scarce(coal, ore, iron, scarce_);
    if(!scarce_)
        return;
    ++frontStats_.scarceChecks;
    if(frontPolicy_.maxLandLoss)
        releaseInland(gf, frontPolicy_.maxLandLoss, frontPolicy_.allowNeutralEdge);
}

void Beowulf::releaseInland(unsigned gf, unsigned maxLoss, bool neutralEdge)
{
    auto& ai = getInterface();
    const auto& world = static_cast<const GameWorld&>(getWorld());
    if(gf < nextRetireGf_ || ai.getMilitaryBuildings().size() < 3)
        return;
    nextRetireGf_ = gf + 6000;
    const nobMilitary* best = nullptr;
    unsigned bestLoss = maxLoss;
    for(const auto* b : ai.getMilitaryBuildings())
    {
        if(b->getFrontierDistance() != FrontierDistance::Far || b->isNewBuilt() || !b->isDemolitionAllowed()
           || b->getPos() == UpgradeBldPos || b->isBeingCaptured() || b->isUnderAttack() || b->getNumTroopsOnMission()
           || b->getNumOrderedTroops() || !b->getNumTroops() || b->getNumCoins() || b->getNumArmor()
           || !getConstruction().isConnectedToRoadSystem(b->getFlag()))
            continue;
        const auto changed = world.territoryChangesOnRemoval(*b);
        if(changed.size() > bestLoss
           || std::any_of(changed.begin(), changed.end(), [&](MapPoint pt) { return !ai.isOwnTerritory(pt); }))
            continue;
        // The game also removes structures and roads on newly created borders.
        const auto affected = world.getAllNeighboursUnion(changed);
        if(std::any_of(affected.begin(), affected.end(), [&](MapPoint pt) {
               if(!ai.isOwnTerritory(pt))
                   return !neutralEdge || world.getNode(pt).owner != 0;
               const auto obj = world.getNO(pt)->getType();
               const auto res = world.getNode(pt).resources;
               return world.isOnRoad(pt) || obj == NodalObjectType::Building || obj == NodalObjectType::Buildingsite
                      || obj == NodalObjectType::Flag || res.has(ResourceType::Iron) || res.has(ResourceType::Coal)
                      || res.has(ResourceType::Gold) || res.has(ResourceType::Granite) || res.has(ResourceType::Fish);
           }))
            continue;
        best = b;
        bestLoss = changed.size();
    }
    if(best && ai.DestroyBuilding(best->getPos()))
    {
        retiring_ = best->getPos();
        nextRetireGf_ = gf + 15000;
    }
}

unsigned Beowulf::freeStones() const
{
    unsigned stones = 0;
    for(const auto* store : getInterface().getStorehouses())
        stones += store->getNumRealWares(GoodType::Stones);
    return stones;
}

MapPoint Beowulf::endgameSite(MapPoint center)
{
    constexpr auto cat = BuildingType::Catapult;
    const auto& ai = getInterface();
    const auto& world = getWorld();
    MapPoint best = MapPoint::invalid();
    unsigned bestScore = 0;
    const auto nearby = world.lookForMilitaryBuildings(center, 3);
    for(const auto pt : world.getPointsInRadius(center, 7))
    {
        if(!usableResourceSite(cat, pt) || ai.isBuildingNearby(cat, pt, 7))
            continue;
        unsigned score = 0;
        for(const auto* b : nearby)
        {
            if(b->getGOT() != GO_Type::NobMilitary || !ai.isPlayerAttackable(b->getPlayer())
               || !ai.isVisible(b->getPos()) || static_cast<const nobMilitary*>(b)->isNewBuilt())
                continue;
            const auto distance = world.calcDistance(pt, b->getPos());
            if(distance <= CATAPULT_MAX_TARGET_RANGE)
                score += 1 + CATAPULT_MAX_TARGET_RANGE - distance;
        }
        if(score > bestScore)
        {
            bestScore = score;
            best = pt;
        }
    }
    return best;
}

void Beowulf::reviewFinish()
{
    const auto& world = getWorld();
    if(world.getNumPlayers() != 2 || world.getGGS().getSelection(AddonId::STATISTICS_VISIBILITY) != 0)
        return;
    const auto& own = world.getPlayer(getPlayerId());
    const auto& other = world.getPlayer(1 - getPlayerId());
    const unsigned enemy = other.getStatisticCurrentValue(StatisticType::Country);
    const auto ahead = [&](StatisticType type) {
        return own.getStatisticCurrentValue(type) > other.getStatisticCurrentValue(type);
    };
    finishing_ =
      previousEnemyLand_
      && FrontPolicy::stalled(own.getStatisticCurrentValue(StatisticType::Country), enemy, previousEnemyLand_,
                              ahead(StatisticType::Merchandise) || ahead(StatisticType::Military));
    previousEnemyLand_ = enemy;
    conserveSites_ = false;
    ++frontStats_.windows;
    if(!finishing_)
        return;
    ++frontStats_.stalled;
    const auto& stores = getInterface().getStorehouses();
    const bool dry =
      std::none_of(stores.begin(), stores.end(), [](const auto* store) { return store->getNumSoldiers() > 0; });
    frontStats_.dry += dry;
    const auto choices = ModelAttack::gatherOptions(static_cast<const GameWorld&>(world), getInterface(), true);
    if(choices.empty())
        ++frontStats_.noContact;
    else if(std::none_of(choices.begin(), choices.end(), [](const auto& option) { return option.worthwhile; }))
        ++frontStats_.noChoice;
    else
        ++frontStats_.eligible;
    conserveSites_ = dry && !choices.empty() && frontPolicy_.conserve;
}

bool Beowulf::needsMint(unsigned gf) const
{
    using B = BuildingType;
    const auto& ai = getInterface();
    const auto counts = player.getBuildingRegister().getBuildingNums();
    if(gf < 8000 || !counts.buildings[B::Sawmill] || counts.buildingSites[B::Mint] || buildOrder_.hasToken(B::Mint))
        return false;
    if(!counts.buildings[B::Mint])
        return true;
    unsigned boards = 0, gold = 0, coal = 0;
    for(const auto* store : ai.getStorehouses())
    {
        boards += store->getNumRealWares(GoodType::Boards);
        gold += store->getNumRealWares(GoodType::Gold);
        coal += store->getNumRealWares(GoodType::Coal);
    }
    return boards >= 12 && gold >= 6 && coal >= 6;
}

unsigned Beowulf::availableSoldiers() const
{
    unsigned available = 0;
    for(const auto* store : getInterface().getStorehouses())
        available += store->getNumSoldiers();
    return available;
}

bool Beowulf::canStaffSite() const
{
    const auto& ai = getInterface();
    const unsigned available = availableSoldiers();
    unsigned committed = 0;
    if(!available)
        return false;
    for(const auto* building : ai.getMilitaryBuildings())
        committed += building->isNewBuilt() && !building->getNumOrderedTroops() && !building->getNumTroops();
    for(const auto* site : ai.getBuildingSites())
        committed += BuildingProperties::isMilitary(site->getBuildingType());
    for(const auto& entry : orderedSites_)
        committed += BuildingProperties::isMilitary(entry.second);
    return available > committed;
}

bool Beowulf::prioritizeForester(unsigned cutters, unsigned foresters) const
{
    using B = BuildingType;
    const auto& world = getWorld();
    const auto& ai = getInterface();
    const auto radius = nofFarmhand::getWorkRadius(world.getGGS(), Job::Woodcutter);
    std::set<unsigned> seen;
    int grown = 0, young = 0, idle = 0, demand = 0, boards = 0, logs = 0;
    for(const auto* cutter : ai.getBuildings(B::Woodcutter))
    {
        for(const auto pt : world.getPointsInRadius(cutter->getPos(), radius))
        {
            const auto* obj = world.getNO(pt);
            if(obj->getType() != NodalObjectType::Tree || !ai.isVisible(pt) || !seen.insert(world.getIdx(pt)).second)
                continue;
            const auto* tree = static_cast<const noTree*>(obj);
            if(tree->producesWood())
                ++(tree->isFullyGrown() ? grown : young);
        }
    }
    for(const auto* mill : ai.getBuildings(B::Sawmill))
    {
        logs += mill->getNumWares(0);
        idle += mill->hasWorker() && !mill->isProductionDisabled() && !mill->getNumWares(0);
    }
    for(const auto* store : ai.getStorehouses())
    {
        boards += store->getNumRealWares(GoodType::Boards);
        logs += store->getNumRealWares(GoodType::Wood);
    }
    for(const auto* site : ai.getBuildingSites())
        demand += BUILDING_COSTS[site->getBuildingType()].boards - site->getUsedBoards() - site->getBoards();
    const auto& stock = player.getInventory();
    const auto counts = player.getBuildingRegister().getBuildingNums();
    int industrySites = 0;
    for(const auto type : {B::CoalMine, B::IronMine, B::Ironsmelter, B::Armory, B::Brewery})
        industrySites += counts.buildingSites[type];
    const TimberWeights features{10,
                                 5 * int(cutters),
                                 10 * int(foresters),
                                 std::min(grown, 40),
                                 std::min(young, 40),
                                 10 * idle,
                                 std::min(logs, 20),
                                 std::min(boards, 20),
                                 std::min(demand, 40),
                                 5 * industrySites,
                                 counts.buildings[B::Ironsmelter] ? 10 : 0,
                                 counts.buildings[B::Armory] ? 10 : 0,
                                 std::min(int(stock[GoodType::Iron]), 10),
                                 std::min(int(stock[GoodType::Beer]), 10),
                                 std::min(int(availableSoldiers()), 10)};
    int score = 0;
    for(unsigned i = 0; i < features.size(); ++i)
        score += timberWeights_[i] * features[i];
    return score > 0;
}

void Beowulf::planForesters(unsigned gf)
{
    using B = BuildingType;
    const auto& ai = getInterface();
    const auto counts = player.getBuildingRegister().getBuildingNums();
    const unsigned cutters = counts.buildings[B::Woodcutter] + counts.buildingSites[B::Woodcutter];
    const unsigned target = learnedTimber_ ? 3u : std::min(3u, (cutters + 1) / 2);
    if(!cutters || counts.buildings[B::Forester] >= target || counts.buildingSites[B::Forester]
       || buildOrder_.hasToken(B::Forester) || !ai.canBuildBuildingtype(B::Forester)
       || isOverSiteBudget(ai, B::Forester)
       || (learnedTimber_ && !prioritizeForester(cutters, counts.buildings[B::Forester])))
        return;
    MapPoint best = MapPoint::invalid();
    unsigned bestScore = 0;
    const auto candidate = [&](MapPoint center) {
        const auto spot =
          findBestPosition(center, AIResource::Plantspace, BUILDING_SIZE[B::Forester], 4, 1, [&](MapPoint pt) {
              return !ai.isBuildingNearby(B::Forester, pt, 5) && allowsBuildingAt(B::Forester, pt);
          });
        if(!spot.isValid())
            return;
        const unsigned score = getDensity(spot, AIResource::Plantspace, 5);
        if(score > bestScore)
        {
            bestScore = score;
            best = spot;
        }
    };
    for(const auto* cutter : ai.getBuildings(B::Woodcutter))
        candidate(cutter->getPos());
    for(const auto* site : ai.getBuildingSites())
        if(site->getBuildingType() == B::Woodcutter)
            candidate(site->getPos());
    if(best.isValid())
    {
        buildOrder_.grant(B::Forester, gf);
        addBuildJob(B::Forester, best, true, false);
    }
}

void Beowulf::reviewPush()
{
    const auto& world = getWorld();
    push_ = false;
    if(world.getNumPlayers() != 2 || world.getGGS().getSelection(AddonId::STATISTICS_VISIBILITY) != 0)
        return;
    const auto& other = world.getPlayer(1 - getPlayerId());
    const auto lead = [&](StatisticType type) {
        const int own = player.getStatisticCurrentValue(type);
        const int enemy = other.getStatisticCurrentValue(type);
        return (own - enemy) * 10 / std::max(1, own + enemy);
    };
    const auto& w = finishWeights_;
    const int land = lead(StatisticType::Country);
    const int strength = lead(StatisticType::Military);
    const int current = other.getStatisticCurrentValue(StatisticType::Country);
    const bool stalled = previousEnemyLand_ && unsigned(current) >= previousEnemyLand_;
    previousEnemyLand_ = current;
    stalledLead_ = stalled && land > 0 && (strength >= 0 || lead(StatisticType::Merchandise) > 0);
    push_ = (land > 0 || strength > 0)
            && w[0] + w[1] * land + w[2] * strength + w[3] * stalled + w[4] * (availableSoldiers() == 0) > 0;
}

void Beowulf::updateSupplyPlan()
{
    using B = BuildingType;
    const auto& p = supplyPlan_;
    const auto& ai = getInterface();
    unsigned coal = 0, ore = 0;
    for(const auto* store : ai.getStorehouses())
    {
        coal += store->getNumRealWares(GoodType::Coal);
        ore += store->getNumRealWares(GoodType::IronOre);
    }
    const bool scarceCoal = isMineResourceDepletable(getWorld().getGGS(), B::CoalMine)
                            && coal + accessible_[B::CoalMine] <= p[4] + (conservingCoal_ ? 20 : 0);
    const bool scarceOre = isMineResourceDepletable(getWorld().getGGS(), B::IronMine)
                           && ore + accessible_[B::IronMine] <= p[5] + (conservingCoal_ ? 10 : 0);
    const bool conserve = scarceCoal || scarceOre;
    if(conserve != conservingCoal_)
    {
        conservingCoal_ = conserve;
        if(conserve)
            initDistribution(p[6], p[7], p[8], p[9]);
        else
            initDistribution();
    }
}

void Beowulf::onRunGF(const unsigned gf)
{
    if(!usesBuildOrderModel())
        return;
    // AIPlayer only exposes the abstract GameWorldBase, but the game always constructs AIs with its
    // concrete GameWorld (AIFactory), which GameObserver needs.
    const auto& world = static_cast<const GameWorld&>(getWorld());
    const AIInterface& aii = getInterface();

    if(useFrontPolicy_
       && (frontPolicy_.reservePeriods || frontPolicy_.coinCap || frontPolicy_.limitSurplus || frontPolicy_.jointStart)
       && gf >= std::max(40000u, frontPolicy_.jointStart) && gf % 500 == 0)
        manageReserves(gf);
    if(useFrontPolicy_ && frontPolicy_.useFinish && gf >= 40000 && gf % 10000 == 0)
        reviewFinish();
    if(learnedFinish_ && gf >= 50000 && gf % 5000 == 0)
        reviewPush();
    if((manageGarrisons_
        || (useFrontPolicy_ && frontPolicy_.concentrate && (finishing_ || !restrictedGarrisons_.empty())))
       && gf % 1000 == 0)
        updateGarrisons();
    if(reserveArmorySite_ && gf % 500 == 0)
        updateArmoryReservation(gf);
    if((earlyForesters_ || learnedTimber_) && gf >= 1000 && gf <= 35000 && gf % 1000 == 0)
        planForesters(gf);
    const auto isAllowed = [this, &aii, gf](BuildingType type) {
        if(type == BuildingType::Mint && limitMints_ && !needsMint(gf))
            return false;
        // The ExpansionGuard's blocking (no watchtower/fortress before the first military building) is a
        // mask, also used with the learned supply decision (which imitates its forcing part).
        if(BuildingProperties::isMilitary(type)
           && (conserveSites_ || (push_ && int(availableSoldiers()) < finishWeights_[9])
               || (requireGarrison_ && !canStaffSite())))
            return false;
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
    if((useFrontPolicy_ || supplyPlan_[3] || depositPlan_[0])
       && (frontPolicy_.expansionCost || frontPolicy_.replacementReserve) && gf >= 20000 && gf % 2000 == 0)
        reviewDeposits(gf, isAllowed);
    if(supplyPlan_[3] && gf >= supplyPlan_[3] * 1000 && gf % 2000 == 0)
        updateSupplyPlan();
    if(useFrontPolicy_ && frontPolicy_.shortage && gf >= 40000 && gf % 2000 == 0)
        reviewEndgame(gf);
    if(learnedRecruitment_ && gf >= 6000 && gf <= unsigned(recruitmentWeights_[15]) * 1000 && gf % 1000 == 0)
        prioritizeRecruitment(gf, isAllowed);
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

// Score one extra order against waiting (zero). A brewery needs both water and grain,
// and a recruit needs both pieces of equipment. Count only complete equipment pairs.
void Beowulf::prioritizeRecruitment(unsigned gf, const std::function<bool(BuildingType)>& isAllowed)
{
    using B = BuildingType;
    using G = GoodType;
    const auto& inv = player.getInventory();
    const auto counts = player.getBuildingRegister().getBuildingNums();
    const auto exists = [&](B type) { return counts.buildings[type] || counts.buildingSites[type]; };
    const int beer = inv[G::Beer];
    const int kits = std::min(inv[G::Sword], inv[G::ShieldRomans]);
    struct Stage
    {
        B type;
        int stock;
        bool supplied;
        bool downstream;
    };
    const std::array<Stage, 7> stages{
      {{B::Farm, int(inv[G::Grain]), true, exists(B::Brewery)},
       {B::Well, int(inv[G::Water]), true, exists(B::Brewery)},
       {B::Brewery, beer, exists(B::Farm) && exists(B::Well), kits > 0},
       {B::CoalMine, int(inv[G::Coal]), true, exists(B::Ironsmelter) || exists(B::Armory)},
       {B::IronMine, int(inv[G::IronOre]), true, exists(B::Ironsmelter)},
       {B::Ironsmelter, int(inv[G::Iron]), exists(B::CoalMine) && exists(B::IronMine), exists(B::Armory)},
       {B::Armory, kits, exists(B::Ironsmelter) && exists(B::CoalMine), beer > 0}}};
    const auto& w = recruitmentWeights_;
    int best = 0;
    helpers::OptionalEnum<B> choice;
    for(unsigned i = 0; i < stages.size(); ++i)
    {
        const auto& stage = stages[i];
        const auto type = stage.type;
        const int built = counts.buildings[type];
        if(built >= 3 || counts.buildingSites[type] || buildOrder_.hasToken(type) || !isAllowed(type))
            continue;
        const int gap = i < 3 ? kits - beer : beer - kits;
        const int score = w[i] + w[7] * (built == 0) + w[8] * built + w[9] * (stage.stock == 0)
                          + w[10] * std::min(stage.stock, 6) + w[11] * std::clamp(gap, -4, 4) + w[12] * stage.supplied
                          + w[13] * stage.downstream + w[14] * (gf < 15000);
        if(score > best && isFeasible(type))
        {
            best = score;
            choice = type;
        }
    }
    if(choice)
    {
        buildOrder_.grant(*choice, gf);
        queueJobsFor(*choice);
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

bool Beowulf::usableResourceSite(BuildingType type, MapPoint pt)
{
    const auto& ai = getInterface();
    const auto& node = getAINode(pt);
    return node.reachable && node.owned && !node.farmed && node.bq == ai.getBuildingQuality(pt)
           && canUseBq(node.bq, BUILDING_SIZE[type]) && !getWorld().isInsideComputerBarrier(pt)
           && !ai.isHarborPosClose(pt, 2, true) && allowsBuildingAt(type, pt);
}

void Beowulf::reviewClaim(MapPoint pos, BuildingType type, unsigned gf)
{
    const auto& ai = getInterface();
    const auto& world = getWorld();
    auto& progress = mineProgress_[pos];
    const auto mark = [&](unsigned bit, const char* event) {
        if(!(progress & bit))
        {
            progress |= bit;
            world.getNotifications().publish(MiningOrderNote{event, getPlayerId(), type, pos});
        }
    };
    mark(1, "claimed");
    if(usableResourceSite(type, pos))
    {
        mark(2, "usable");
        if(!(progress & 4) && getConstruction().canConnectSite(pos, type))
            mark(4, "route_possible");
    }
    for(const auto* b : ai.getBuildings(type))
    {
        if(world.calcDistance(b->getPos(), pos) > MINER_RADIUS)
            continue;
        mark(8, "mine_near");
        if(getConstruction().isConnectedToRoadSystem(b->getFlag()))
            mark(16, "mine_connected");
        else if(minePlan_[0] && gf % 10000 == 0)
            getConstruction().addConnectFlagJob(b->getFlag());
        if(b->hasWorker())
            mark(32, "mine_staffed");
    }
}

// Compare a directed expansion with waiting. Use actual warehouse stocks, not
// goods already committed to other buildings. Distance is a lower bound before annexation.
bool Beowulf::shouldExpand(MapPoint mine, BuildingType type, unsigned gain, unsigned remaining) const
{
    if(!expansionWeights_)
        return true;
    const auto f = orderFeatures(mine, type, gain, remaining, 0);
    return f && std::inner_product(expansionWeights_->begin(), expansionWeights_->end(), f->begin(), 0) > 0;
}

std::optional<Beowulf::OrderWeights> Beowulf::orderFeatures(MapPoint mine, BuildingType type, unsigned gain,
                                                            unsigned remaining, unsigned gf) const
{
    const auto& ai = getInterface();
    const auto ware = type == BuildingType::CoalMine ? GoodType::Coal : GoodType::IronOre;
    unsigned food = 0, stock = 0, helpers = 0;
    const nobBaseWarehouse* nearest = nullptr;
    unsigned distance = 0;
    for(const auto* wh : ai.getStorehouses())
    {
        const unsigned d = getWorld().calcDistance(mine, wh->getPos());
        if(!nearest || d < distance)
        {
            nearest = wh;
            distance = d;
        }
        helpers += wh->getNumRealFigures(Job::Helper);
        stock += wh->getNumRealWares(ware);
        food += wh->getNumRealWares(GoodType::Bread) + wh->getNumRealWares(GoodType::Meat)
                + wh->getNumRealWares(GoodType::Fish);
    }
    if(!nearest || !nearest->getFlag())
        return std::nullopt;
    const unsigned mines =
      ai.getBuildings(BuildingType::CoalMine).size() + ai.getBuildings(BuildingType::IronMine).size();
    const int capacity = int(std::min(helpers, 10u)) - int(nearest->getFlag()->getNumWares());
    const int rations = int(std::min(10u, food / (mines + 1)));
    const int reserves = int(std::min(20u, (remaining + stock) / 5));
    return OrderWeights{1,
                        -int(distance),
                        capacity,
                        rations,
                        -reserves,
                        int(std::min(20u, gain / 5)),
                        int(type == BuildingType::IronMine),
                        int(std::min(gf / 25000, 16u))};
}

Beowulf::LocalWeights Beowulf::localFeatures(MapPoint mine, MapPoint post) const
{
    const auto& world = getWorld();
    const auto& ai = getInterface();
    int threats = 0, proximity = 0, defenders = 0;
    for(const auto* b : world.lookForMilitaryBuildings(post, 2))
    {
        if(!BuildingProperties::isMilitary(b->getBuildingType()) || !ai.isVisible(b->getPos()))
            continue;
        const auto* fort = static_cast<const nobMilitary*>(b);
        const int distance = world.calcDistance(post, b->getPos());
        if(distance >= int(BASE_ATTACKING_DISTANCE) || fort->isNewBuilt())
            continue;
        if(b->getPlayer() == getPlayerId())
            defenders += fort->getNumTroops();
        else if(ai.isPlayerAttackable(b->getPlayer()))
        {
            ++threats;
            proximity = std::max(proximity, int(BASE_ATTACKING_DISTANCE) - distance);
        }
    }

    // Sample existing feeder roads around the proposed post and mine. Each
    // carrier reports the fraction of its last measurement interval spent working.
    std::set<const RoadSegment*> roads;
    for(const auto center : {post, mine})
        for(const auto pt : world.getPointsInRadiusWithCenter(center, 10))
        {
            const auto* flag = world.getSpecObj<noFlag>(pt);
            if(!flag || flag->getPlayer() != getPlayerId())
                continue;
            for(const auto* road : flag->getRoutes())
                if(road && road->getLength() > 1)
                    roads.insert(road);
        }
    int total = 0, carriers = 0, peak = 0, vacant = 0;
    for(const auto* road : roads)
    {
        if(!road->hasCarrier(0))
            ++vacant;
        for(unsigned char i = 0; i < 2; ++i)
            if(const auto* carrier = road->getCarrier(i))
            {
                const int load = carrier->getProductivity();
                total += load;
                peak = std::max(peak, load);
                ++carriers;
            }
    }
    return {threats, proximity, defenders, carriers ? total / carriers : -1, peak, vacant};
}

void Beowulf::reviewDeposits(unsigned gf, const std::function<bool(BuildingType)>& allowed)
{
    const auto& ai = getInterface();
    const auto& world = getWorld();
    using B = BuildingType;
    constexpr auto post = B::Barracks;
    const auto& w = depositPlan_;
    const bool expand = w[0] && gf >= nextDepositGf_ && gf >= w[2] * 1000 && availableSoldiers() >= w[3]
                        && !buildOrder_.militaryToken() && allowed(post);
    MapPoint targetMine = MapPoint::invalid();
    B targetType = B::CoalMine;
    unsigned targetGain = 0, targetRemaining = 0;
    for(auto& [pos, mine] : depositTargets_)
    {
        if(!mine.second && ai.isOwnTerritory(pos))
        {
            ++claimedSites_;
            mine.second = true;
        }
        if(mine.second && ai.isOwnTerritory(pos))
            reviewClaim(pos, mine.first, gf);
    }
    MapPoint expansion = MapPoint::invalid();
    int bestScore = 0;
    for(const auto type : {B::CoalMine, B::IronMine})
    {
        if(!isMineResourceDepletable(world.getGGS(), type))
            continue;
        const auto resource = type == B::CoalMine ? ResourceType::Coal : ResourceType::Iron;
        const auto& mines = ai.getBuildings(type);
        std::set<MapPoint, MapPointComp> covered;
        unsigned remaining = 0;
        for(const auto* mine : mines)
        {
            for(const auto pt : world.getPointsInRadiusWithCenter(mine->getPos(), MINER_RADIUS))
            {
                if(!ai.isOwnTerritory(pt) && !ai.isVisible(pt))
                    continue;
                const auto res = world.getNode(pt).resources;
                if(res.has(resource) && covered.insert(pt).second)
                    remaining += res.getAmount();
            }
        }
        accessible_[type] = remaining;
        const auto& sites = ai.getBuildingSites();
        const bool follow =
          minePlan_[0] && std::any_of(depositTargets_.begin(), depositTargets_.end(), [&](const auto& entry) {
              return entry.second.first == type && entry.second.second && ai.isOwnTerritory(entry.first);
          });
        if((!follow && !frontPolicy_.wantsReplacement(remaining)) || gf < nextReplacementGf_[type] || !allowed(type)
           || std::any_of(sites.begin(), sites.end(), [type](const auto* s) { return s->getBuildingType() == type; }))
            continue;
        MapPoint best = MapPoint::invalid();
        unsigned bestYield = 0;
        unsigned bestPriority = 0;
        bool selectedClaim = false;
        std::vector<std::pair<MapPoint, unsigned>> targets;
        RTTR_FOREACH_PT(MapPoint, world.getSize())
        {
            const auto& node = world.getNode(pt);
            const bool neutral = expand && !node.owner && ai.isVisible(pt);
            if(node.bq != BuildingQuality::Mine || (!neutral && !usableResourceSite(type, pt)))
                continue;
            unsigned gain = 0;
            for(const auto p : world.getPointsInRadiusWithCenter(pt, MINER_RADIUS))
            {
                if(covered.count(p) || (!ai.isOwnTerritory(p) && !ai.isVisible(p)))
                    continue;
                const auto res = world.getNode(p).resources;
                if(res.has(resource))
                    gain += res.getAmount();
            }
            if(neutral)
            {
                if(gain >= w[1])
                    targets.emplace_back(pt, gain);
                continue;
            }
            if(depositTargets_.count(pt) && depositTargets_.at(pt).first == type && gain < frontPolicy_.minDeposit
               && !(mineProgress_[pt] & 64))
            {
                mineProgress_[pt] |= 64;
                world.getNotifications().publish(MiningOrderNote{"low_yield", getPlayerId(), type, pt});
            }
            const bool claimed =
              follow && std::any_of(depositTargets_.begin(), depositTargets_.end(), [&](const auto& entry) {
                  return entry.second.first == type && entry.second.second && ai.isOwnTerritory(entry.first)
                         && world.calcDistance(entry.first, pt) <= minePlan_[1];
              });
            if(claimed && gain < minePlan_[0])
                continue;
            if(minePlan_[0] && !claimed
               && (!frontPolicy_.wantsReplacement(remaining) || gain < frontPolicy_.minDeposit))
                continue;
            const unsigned priority = gain + (claimed ? minePlan_[2] : 0);
            if(priority > bestPriority && (!minePlan_[0] || getConstruction().canConnectSite(pt, type)))
            {
                best = pt;
                bestPriority = priority;
                bestYield = gain;
                selectedClaim = claimed;
            }
        }
        if(!selectedClaim && bestYield < frontPolicy_.minDeposit)
        {
            // Search from prospective mine sites, not from an unrelated expansion job.
            const auto& types = BuildingProperties::militaryBldTypes;
            const auto radius = MILITARY_RADIUS[std::find(types.begin(), types.end(), post) - types.begin()];
            for(const auto& [mine, gain] : targets)
            {
                const int yieldScore = int(gain * (type == B::CoalMine ? w[4] : w[5])) - int(remaining * w[6]);
                if(yieldScore <= bestScore || !shouldExpand(mine, type, gain, remaining))
                    continue;
                for(auto pt : world.getPointsInRadius(mine, radius - 1))
                {
                    if(!ai.isOwnTerritory(pt))
                        continue;
                    const int value = yieldScore - int(w[7] * world.calcDistance(pt, mine));
                    if(value <= bestScore || !usableResourceSite(post, pt)
                       || world.isMilitaryBuildingNearNode(pt, getPlayerId())
                       || world.isOnRoad(world.getNeighbour(pt, Direction::SouthEast)))
                        continue;
                    if(minePlan_[0] && !getConstruction().canConnectSite(pt, post))
                        continue;
                    bestScore = value;
                    expansion = pt;
                    targetMine = mine;
                    targetType = type;
                    targetGain = gain;
                    targetRemaining = remaining;
                }
            }
            continue;
        }
        nextReplacementGf_[type] = gf + (selectedClaim ? minePlan_[3] * 1000 : 6000);
        if(!buildOrder_.hasToken(type))
            buildOrder_.grant(type, gf);
        plannedMines_[best] = type;
        addBuildJob(type, best, true, false);
    }
    if(expansion.isValid())
    {
        // Intervene only after the winning site is fixed. Both actions consume one decision interval.
        nextDepositGf_ = gf + 10000;
        if(orderWeights_)
        {
            const auto features = orderFeatures(targetMine, targetType, targetGain, targetRemaining, gf);
            if(!features)
                return;
            LocalWeights local{};
            int value = std::inner_product(orderWeights_->begin(), orderWeights_->end(), features->begin(), 0);
            if(localWeights_)
            {
                local = localFeatures(targetMine, expansion);
                value = std::inner_product(localWeights_->begin(), localWeights_->end(), local.begin(), value);
            }
            const auto index = expansionDecisions_.size() + 1;
            const bool accepted = index != skipOrder_ && index > waitOrders_ && value > 0;
            expansionDecisions_.push_back({gf, targetMine, *features, local, accepted});
            if(!accepted)
                return;
        }
        buildOrder_.grant(post, gf);
        addBuildJob(post, expansion, true, false);
        depositTargets_.emplace(targetMine, std::make_pair(targetType, false));
        if(minePlan_[0] && !mineFoodFocused_)
        {
            initDistribution(10, 10, 10, minePlan_[4], minePlan_[4]);
            mineFoodFocused_ = true;
        }
        ++depositOrders_;
    }
}

MapPoint Beowulf::preferDeposits(BuildingType type, MapPoint preferred)
{
    const auto& ai = getInterface();
    const auto& world = getWorld();
    using B = BuildingType;
    const auto& types = BuildingProperties::militaryBldTypes;
    const auto idx = std::find(types.begin(), types.end(), type) - types.begin();
    const unsigned radius = MILITARY_RADIUS[idx];
    constexpr unsigned search = 5;
    std::vector<std::pair<MapPoint, unsigned>> deposits;
    for(const auto pt : world.getPointsInRadius(preferred, radius + search))
    {
        if(!ai.isVisible(pt) || world.getNode(pt).owner)
            continue;
        const auto res = world.getNode(pt).resources;
        if(!res.has(ResourceType::Coal) && !res.has(ResourceType::Iron))
            continue;
        const bool coal = res.has(ResourceType::Coal);
        const auto mine = coal ? B::CoalMine : B::IronMine;
        if(!isMineResourceDepletable(world.getGGS(), mine))
            continue;
        const unsigned stock = accessible_[mine] + ai.getInventory()[coal ? GoodType::Coal : GoodType::IronOre];
        deposits.emplace_back(pt, FrontPolicy::depositValue(res.getAmount(), stock, coal));
    }
    if(deposits.empty())
        return preferred;
    const auto value = [&](MapPoint pt) {
        unsigned sum = 0;
        for(const auto& item : deposits)
            if(world.calcDistance(pt, item.first) < radius)
                sum += item.second;
        return sum;
    };
    MapPoint best = preferred;
    unsigned score = value(preferred);
    for(const auto pt : world.getPointsInRadius(preferred, search))
    {
        if(!usableResourceSite(type, pt) || world.isMilitaryBuildingNearNode(pt, getPlayerId())
           || world.isOnRoad(world.getNeighbour(pt, Direction::SouthEast)))
            continue;
        const unsigned cost = world.calcDistance(pt, preferred) * frontPolicy_.expansionCost;
        const unsigned gain = value(pt);
        if(gain > score + cost)
        {
            score = gain - cost;
            best = pt;
        }
    }
    if(best != preferred)
        redirected_.insert(best);
    return best;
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
    if(requireGarrison_ && BuildingProperties::isMilitary(type) && !canStaffSite())
        return false;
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
    if((useFrontPolicy_ || supplyPlan_[3]) && frontPolicy_.expansionCost && preferred.isValid()
       && BuildingProperties::isMilitary(type) && getWorld().getEvMgr().getCurrentGF() >= 20000)
        preferred = preferDeposits(type, preferred);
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
    if(BuildingProperties::isMilitary(type) && !canStaffSite())
    {
        ++unstaffedOrders_;
        dryOrders_ += availableSoldiers() == 0;
    }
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

bool Beowulf::wantsAdditionalCoins(const nobMilitary& building) const
{
    if(!learnedCoins_ || building.isNewBuilt() || building.isBeingCaptured())
        return false;
    const unsigned maxRank = getWorld().getGGS().getMaxMilitaryRank();
    std::array<bool, NUM_SOLDIER_RANKS> ranks{};
    int eligible = 0;
    for(const auto& soldier : building.getTroops())
    {
        if(soldier.getRank() < maxRank)
        {
            ranks[soldier.getRank()] = true;
            ++eligible;
        }
    }
    if(!eligible)
        return false;
    // One coin can promote one soldier of each eligible rank.
    const auto& w = coinWeights_;
    return w[0] + w[1] * (building.getFrontierDistance() == FrontierDistance::Near)
             + w[2] * int(std::count(ranks.begin(), ranks.end(), true)) + w[3] * eligible + w[4] * ranks[maxRank - 1]
             + w[5] * building.isUnderAttack() + w[6] * int(building.getNumCoins())
             + w[7] * std::min(5, int(player.getInventory()[GoodType::Coins]))
           > 0;
}

void Beowulf::breakStall(unsigned gf, MapPoint anchor)
{
    const auto& w = breakthrough_;
    focusUntil_ = gf + unsigned(w[1]) * 1000;
    focusAnchor_ = anchor;
    const auto& ai = getInterface();
    if(availableSoldiers() == 0 && w[3] >= 0)
        releaseInland(gf, unsigned(w[3]), false);
    constexpr auto cat = BuildingType::Catapult;
    if(w[4] <= 0 || gf < nextCatapultGf_ || !anchor.isValid() || freeStones() < unsigned(w[4])
       || player.getBuildingRegister().getBuildingNums().buildingSites[cat] || buildOrder_.hasToken(cat)
       || !ai.canBuildCatapult() || !ai.canBuildBuildingtype(cat) || isOverSiteBudget(ai, cat))
        return;
    nextCatapultGf_ = gf + 6000;
    const auto site = endgameSite(anchor);
    if(site.isValid())
    {
        buildOrder_.grant(cat, gf);
        addBuildJob(cat, site, true, false);
    }
}

void Beowulf::updateGarrisons()
{
    auto& ai = getInterface();
    const auto& world = getWorld();
    auto& stats = garrisonStats_;
    ++stats.samples;
    const auto gf = world.getEvMgr().getCurrentGF();
    MapPoint anchor = MapPoint::invalid();
    int anchorScore = 0;
    const auto previousVisible = stats.visible;
    const auto previousReady = stats.ready;
    bool inlandSurplus = false;
    std::map<unsigned, int> scores;
    int best = 0;
    for(const auto* b : ai.getMilitaryBuildings())
    {
        if(b->getFrontierDistance() == FrontierDistance::Far && b->getNumTroops() > 1)
            inlandSurplus = true;
        const bool inland = b->getFrontierDistance() == FrontierDistance::Far;
        if((b->getFrontierDistance() != FrontierDistance::Near && !(rankGarrisons_ && inland)
            && !((push_ || gf < focusUntil_) && b->getFrontierDistance() == FrontierDistance::Mid))
           || b->isNewBuilt() || b->isBeingCaptured())
            continue;
        if(!inland)
        {
            ++stats.near;
            stats.single += b->getNumTroops() <= 1;
            if(b->getNumTroops() > 1)
                stats.spare += b->getNumTroops() - 1;
        }
        int targets = 0, closest = BASE_ATTACKING_DISTANCE;
        bool ready = false;
        for(const auto* target : world.lookForMilitaryBuildings(b->getPos(), 2))
        {
            const auto dest = target->getPos();
            const int distance = world.calcDistance(b->getPos(), dest);
            if(distance >= int(BASE_ATTACKING_DISTANCE) || !ai.isPlayerAttackable(target->getPlayer())
               || !ai.isVisible(dest))
                continue;
            if(target->getGOT() == GO_Type::NobMilitary && static_cast<const nobMilitary*>(target)->isNewBuilt())
                continue;
            closest = std::min(closest, distance);
            ++targets;
            ready = ready || b->getNumSoldiersForAttack(dest) > 0;
        }
        if(!inland && targets)
        {
            ++stats.visible;
            if(b->isUnderAttack())
                ++stats.attacked;
            else if(b->getNumTroops() <= 1)
                ++stats.understaffed;
            else if(!ready)
                ++stats.unavailable;
            else
                ++stats.ready;
        }
        if(b->getPos() == UpgradeBldPos || b->isUnderAttack() || b->getNumTroopsOnMission() || !b->getNumTroops())
            continue;
        const std::array<int, 4> focus{-2, 2, 1, -1};
        const auto& w = finishing_ && frontPolicy_.concentrate ? focus : garrisonWeights_;
        int score = w[0] + w[1] * std::min(4, targets) + w[2] * (int(BASE_ATTACKING_DISTANCE) - closest)
                    + w[3] * int(b->getMaxTroopsCt());
        if(rankGarrisons_)
        {
            unsigned high = 0;
            for(const auto& soldier : b->getTroops())
                high += soldier.getRank() >= 3;
            score += highRankWeight_ * int(high) + inlandWeight_ * inland + coinWeight_ * int(b->getNumCoins());
        }
        if(push_)
            score += targets ? finishWeights_[5] : finishWeights_[6];
        if(learnBreakthrough_ && targets && (!anchor.isValid() || score > anchorScore))
        {
            anchor = b->getPos();
            anchorScore = score;
        }
        if(gf < focusUntil_)
        {
            if(focusRadius_ && world.calcDistance(b->getPos(), focusAnchor_) <= *focusRadius_ && targets)
                score += breakthrough_[2];
            else if(!targets || focusRadius_)
                score -= breakthrough_[2];
        }
        if(scores.empty() || score > best)
            best = score;
        scores.emplace(b->getObjId(), score);
    }

    if(stats.visible != previousVisible)
    {
        ++stats.contact;
        if(stats.ready == previousReady)
        {
            ++stats.stalled;
            stats.stalledWithInlandSurplus += inlandSurplus;
            const auto& stores = ai.getStorehouses();
            stats.stalledWithReserves +=
              std::any_of(stores.begin(), stores.end(), [](const auto* store) { return store->getNumSoldiers() > 0; });
        }
    }

    if(learnBreakthrough_ && gf >= 50000)
    {
        // V30 concentrates only when the opponent has stopped losing territory.
        // Leave the previous breakthrough policy unchanged for older models.
        const bool eligible = !focusRadius_ || (gf >= 80000 && stalledLead_ && anchor.isValid());
        stalledTicks_ =
          eligible && stats.visible != previousVisible && stats.ready == previousReady ? stalledTicks_ + 1 : 0;
        if(stalledTicks_ >= unsigned(breakthrough_[0]) && gf >= focusUntil_)
        {
            breakStall(gf, anchor);
            stalledTicks_ = 0;
        }
    }

    // Always leave the highest-scoring group uncapped. Release only limits we set ourselves.
    std::set<unsigned> restricted;
    for(const auto* b : ai.getMilitaryBuildings())
    {
        const auto it = scores.find(b->getObjId());
        const bool limit =
          it != scores.end() && it->second < (gf < focusUntil_ ? breakthrough_[5] : 0) && it->second < best;
        if(limit)
        {
            restricted.insert(b->getObjId());
            ++stats.restricted;
        } else if(!restrictedGarrisons_.count(b->getObjId()) || b->getPos() == UpgradeBldPos)
            continue;
        // Keep a slot for a private. The engine retains the last soldier of any rank.
        for(unsigned rank = 0; rank < NUM_SOLDIER_RANKS; ++rank)
        {
            const unsigned cap = limit ? unsigned(rank == 0) : b->getMaxTroopsCt();
            if(b->getTroopLimit(rank) != cap)
                ai.SetTroopLimit(b->getPos(), rank, cap);
        }
    }
    restrictedGarrisons_.swap(restricted);
}

FrontPolicy::RiskFeatures Beowulf::sourceRisk(const GameWorldBase& world, const AIInterface& ai,
                                              const nobMilitary& source, MapPoint target, unsigned leaving,
                                              unsigned leavingStrength)
{
    int others = 0, nearest = BASE_ATTACKING_DISTANCE;
    for(const auto* b : world.lookForMilitaryBuildings(source.getPos(), 2))
    {
        if(b->getPos() == target || !BuildingProperties::isMilitary(b->getBuildingType())
           || !ai.isPlayerAttackable(b->getPlayer()) || !ai.isVisible(b->getPos())
           || static_cast<const nobMilitary*>(b)->isNewBuilt())
            continue;
        const int distance = world.calcDistance(source.getPos(), b->getPos());
        if(distance < int(BASE_ATTACKING_DISTANCE))
        {
            ++others;
            nearest = std::min(nearest, distance);
        }
    }
    const auto& stores = ai.getStorehouses();
    const bool reserves =
      std::any_of(stores.begin(), stores.end(), [](const auto* wh) { return wh->getNumSoldiers() > 0; });
    const auto left = source.getNumTroops() - leaving;
    return {1,
            int(left == 1),
            int(source.getSoldiersStrength() - leavingStrength),
            int(source.getNumOrderedTroops()),
            int(reserves),
            std::min(others, 6),
            int(BASE_ATTACKING_DISTANCE) - nearest,
            int(world.calcDistance(source.getPos(), target)),
            int(source.isUnderAttack())};
}

unsigned Beowulf::safeAttackCount(const ModelAttack::Option& target, unsigned gf, FrontPolicy::ValueFeatures* preview,
                                  std::array<int, 4>* joint)
{
    // Match GameWorld::Attack's strongest-first order. The command can only select a prefix.
    struct Candidate
    {
        const nobMilitary* source;
        unsigned rank;
        unsigned distance;
    };
    const auto& world = getWorld();
    std::vector<Candidate> candidates;
    for(const auto* b : world.lookForMilitaryBuildings(target.pos, 3))
    {
        if(b->getPlayer() != getPlayerId() || !BuildingProperties::isMilitary(b->getBuildingType()))
            continue;
        const auto* source = static_cast<const nobMilitary*>(b);
        const auto distance = world.calcDistance(b->getPos(), target.pos);
        for(const auto* soldier : source->getSoldiersForAttack(target.pos))
            candidates.push_back({source, soldier->getRank(), distance});
    }
    std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        return a.rank != b.rank ? a.rank > b.rank : a.distance < b.distance;
    });

    struct Departures
    {
        unsigned count = 0, strength = 0;
    };
    std::map<unsigned, Departures> departing;
    unsigned count = 0, strength = 0;
    int high = 0, worst = -10000;
    unsigned partial = 0;
    for(const auto& candidate : candidates)
    {
        if(count == target.attackers)
            break;
        if(scarce_ && target.defendersStrength && candidate.rank < frontPolicy_.minRank)
        {
            ++frontStats_.limited;
            break;
        }
        const unsigned id = candidate.source->getObjId();
        if(holdUntil_.count(id))
            break;
        auto& sent = departing[id];
        ++sent.count;
        sent.strength += HITPOINTS[candidate.rank];
        const auto x = sourceRisk(world, getInterface(), *candidate.source, target.pos, sent.count, sent.strength);
        if(joint)
        {
            // Exposed sources after dispatch, nearby enemies and available reserves.
            (*joint)[1] = std::max((*joint)[1], x[1] * (1 + x[5]));
            (*joint)[2] = std::max((*joint)[2], x[6]);
            (*joint)[3] = x[4];
        }
        if(frontPolicy_.exposed(x))
        {
            if(!preview && frontPolicy_.holdFrames)
                holdUntil_[id] = gf + frontPolicy_.holdFrames;
            break;
        }
        if(preview)
        {
            high += candidate.rank >= 3;
            worst = std::max(worst, std::inner_product(x.begin(), x.end(), frontPolicy_.riskWeights.begin(), 0));
        }
        ++count;
        strength += HITPOINTS[candidate.rank];
        if(!partial && 2 * count >= target.attackers && strength > target.defendersStrength)
            partial = count;
    }
    if(joint)
        (*joint)[0] = partial < count ? int(partial) : 0;
    else if(strength <= target.defendersStrength)
        return 0;
    if(preview)
    {
        const auto& ai = getInterface();
        const auto owner = target.target->getPlayer();
        const auto coins = [](const GamePlayer& p) {
            const auto& stat = p.getStatistic(StatisticTime::T15Minutes);
            return int(stat.data[StatisticType::Gold][stat.currentIndex]);
        };
        const int gap = world.getGGS().getSelection(AddonId::STATISTICS_VISIBILITY) == 0 ?
                          coins(player) - coins(world.getPlayer(owner)) :
                          0;
        const unsigned radius = target.target->getMilitaryRadius();
        const bool warehouse = target.target->getGOT() != GO_Type::NobMilitary;
        std::array<int, FrontPolicy::types> counts{};
        ++counts[static_cast<unsigned>(target.target->getBuildingType())];
        int other = 0, economy = 0, value = FrontPolicy::importance(target.target->getBuildingType());
        for(const auto pt : world.getPointsInRadius(target.pos, radius + 1))
        {
            if(!ai.isVisible(pt))
                continue;
            const auto* obj = world.getNO(pt);
            if(!obj || obj->getType() != NodalObjectType::Building)
                continue;
            const auto* building = static_cast<const noBaseBuilding*>(obj);
            if(building->getPlayer() != owner)
                continue;
            // Territory transfer cannot raze a neighbouring HQ or harbor (destroyPlayerRests).
            if(BuildingProperties::isMilitary(building->getBuildingType()))
                ++other;
            else if(building->getGOT() != GO_Type::NobHq && building->getGOT() != GO_Type::NobHarborbuilding)
            {
                ++economy;
                ++counts[static_cast<unsigned>(building->getBuildingType())];
                value += FrontPolicy::importance(building->getBuildingType());
            }
        }
        *preview = {1,
                    int(count),
                    int(strength) - int(target.defendersStrength),
                    int(target.defendersStrength),
                    int(target.distance),
                    high,
                    std::clamp(gap, -60, 60),
                    worst / 100,
                    int(warehouse),
                    int(radius),
                    other,
                    std::min(economy, 20),
                    std::min(value, 30)};
        std::copy(counts.begin(), counts.end(), preview->begin() + FrontPolicy::legacySize);
    }
    return count;
}

bool Beowulf::decideAttackValue(const std::vector<ModelAttack::Option>& options, unsigned gf)
{
    if(gf < waitUntil_)
    {
        ++frontStats_.decisions[FrontPolicy::Wait];
        return true;
    }
    const bool trial = trialListener_ && !frontPolicy_.unified && gf >= nextTrialGf_;
    if(!trial && !frontPolicy_.useValue)
        return false;
    const ModelAttack::Option* best = nullptr;
    FrontPolicy::ValueFeatures features{};
    int score = 0;
    for(const auto& option : options)
    {
        if(!option.worthwhile)
            continue;
        FrontPolicy::ValueFeatures x{};
        if(!safeAttackCount(option, gf, &x))
            continue;
        // Alternate nearest and high-impact candidates during training without drawing game RNG.
        const int candidate = trial ? ((gf / 100) % 2 ? x[12] : -int(option.distance)) : frontPolicy_.value(x);
        if(!best || candidate > score)
        {
            best = &option;
            features = x;
            score = candidate;
        }
    }
    if(!best)
        return false;
    bool attack = score > frontPolicy_.threshold;
    if(trial)
    {
        nextTrialGf_ = gf + 2500;
        const int decision = trialListener_(gf, best->pos, {features.begin(), features.end()}, 0);
        if(!decision)
            return false;
        attack = decision > 0;
    }
    ++frontStats_.evaluated;
    if(!attack)
    {
        waitUntil_ = gf + FrontPolicy::WaitFrames;
        ++frontStats_.declined;
        ++frontStats_.decisions[FrontPolicy::Wait];
        return true;
    }
    const auto count = safeAttackCount(*best, gf);
    ++frontStats_.decisions[FrontPolicy::Attack];
    frontStats_.reduced += count < best->attackers;
    frontStats_.valuable += features[12] > 0;
    getInterface().Attack(best->pos, count, true);
    return true;
}

void Beowulf::decideFront()
{
    const auto& world = static_cast<const GameWorld&>(getWorld());
    auto& ai = getInterface();
    const unsigned gf = world.getEvMgr().getCurrentGF();
    for(auto it = holdUntil_.begin(); it != holdUntil_.end();)
    {
        if(gf >= it->second)
            it = holdUntil_.erase(it);
        else
            ++it;
    }
    if(restoreGf_ && gf >= restoreGf_)
    {
        for(const auto* b : ai.getMilitaryBuildings())
        {
            if(b->getObjId() == donorId_ && b->getPos() != UpgradeBldPos)
                ai.SetTroopLimit(b->getPos(), donorRank_, b->getMaxTroopsCt());
        }
        restoreGf_ = 0;
    }
    auto options = ModelAttack::gatherOptions(world, ai, true);
    if(options.empty() || decideAttackValue(options, gf))
        return;
    // Keep target selection fixed while learning the four-way decision.
    const auto priority = [](const ModelAttack::Option& o) {
        return std::make_tuple(o.worthwhile, o.target->getGOT() != GO_Type::NobMilitary && !o.defenders,
                               int(o.attackersStrength) - int(o.defendersStrength));
    };
    if(frontPolicy_.multiTarget)
        std::stable_sort(options.begin(), options.end(),
                         [&](const auto& a, const auto& b) { return priority(a) > priority(b); });
    const auto& target = *std::max_element(options.begin(), options.end(),
                                           [&](const auto& a, const auto& b) { return priority(a) < priority(b); });
    const auto gold = [](const GamePlayer& p) {
        const auto& stat = p.getStatistic(StatisticTime::T15Minutes);
        return int(stat.data[StatisticType::Gold][stat.currentIndex]);
    };
    const bool visible = world.getGGS().getSelection(AddonId::STATISTICS_VISIBILITY) == 0;
    const int gap = visible ? gold(player) - gold(world.getPlayer(target.target->getPlayer())) : 0;
    const nobMilitary* anchor = nullptr;
    const nobMilitary* donor = nullptr;
    unsigned high = 0;
    for(const auto* b : ai.getMilitaryBuildings())
    {
        if(b->isNewBuilt() || b->isBeingCaptured() || b->isUnderAttack())
            continue;
        const auto distance = world.calcDistance(b->getPos(), target.pos);
        if(distance < BASE_ATTACKING_DISTANCE && b->getFrontierDistance() != FrontierDistance::Far)
        {
            if(!anchor || distance < world.calcDistance(anchor->getPos(), target.pos))
                anchor = b;
        }
        const auto soldiers = b->getSoldiersForAttack(target.pos);
        for(const auto* soldier : soldiers)
            high += soldier->getRank() >= 3;
        // A temporary rank limit releases a surplus soldier through the normal warehouse network.
        if(!restoreGf_ && !holdUntil_.count(b->getObjId()) && soldiers.empty() && b->getNumTroops() > 1
           && !b->getNumTroopsOnMission() && !b->getNumOrderedTroops() && b->getPos() != UpgradeBldPos
           && (!donor || b->getNumTroops() > donor->getNumTroops())
           && getConstruction().isConnectedToRoadSystem(b->getFlag()))
            donor = b;
    }
    constexpr auto cat = BuildingType::Catapult;
    const bool targeted = scarce_ && frontPolicy_.stoneFloor;
    const auto stones = targeted ? freeStones() : ai.getInventory()[GoodType::Stones];
    const auto counts = player.getBuildingRegister().getBuildingNums();
    const FrontPolicy::Features features{
      10,
      visible ? 10 : 0,
      std::clamp(gap / 3, -10, 10),
      int(std::min(5u, high)) * 2,
      int(std::min(10u, target.attackers)),
      std::clamp((int(target.attackersStrength) - int(target.defendersStrength)) / 3, -10, 10),
      std::min(10, int(stones / 5)),
      std::min(10, int(counts.buildings[cat]) * 2),
      target.worthwhile ? 10 : 0};
    const bool canBuild = anchor && gf >= nextCatapultGf_ && stones && (!targeted || stones >= frontPolicy_.stoneFloor)
                          && !counts.buildingSites[cat] && !buildOrder_.hasToken(cat) && ai.canBuildCatapult()
                          && ai.canBuildBuildingtype(cat) && !isOverSiteBudget(ai, cat);
    std::array<bool, FrontPolicy::Count> allowed{target.worthwhile, donor && anchor, canBuild, true};
    MapPoint attackPos = target.pos;
    unsigned attackCount = target.attackers;
    FrontPolicy::Action action = FrontPolicy::Wait;
    MapPoint jointSite = MapPoint::invalid();
    if(frontPolicy_.unified)
    {
        using F = FrontPolicy;
        unsigned commonMask = 1u << F::Pause;
        if(donor && anchor && donor != anchor)
            commonMask |= 1u << F::Transfer;
        if(canBuild)
        {
            jointSite = targeted ? endgameSite(anchor->getPos()) : findPositionByRules(cat, anchor->getPos());
            if(jointSite.isValid() && allowsBuildingAt(cat, jointSite))
                commonMask |= 1u << F::Build;
        }
        // Keep one set of defensive alternatives at the main front. Only attacks
        // vary by target, with their own dispatch, exposure and economic context.
        auto choice = F::Pause;
        std::int64_t best = 0;
        unsigned partial = 0, targets = 0;
        // V6 sorts worthwhile targets first. Leave the sampling window open
        // during single-target encounters so the next real choice is captured.
        const bool sampling = trialListener_ && gf >= nextTrialGf_
                              && (!frontPolicy_.useConstruction || (commonMask & (1u << F::Build)))
                              && (!frontPolicy_.sampleMultipleOnly || (options.size() > 1 && options[1].worthwhile));
        for(const auto& option : options)
        {
            const bool primary = &option == &target;
            if(!primary && (!frontPolicy_.multiTarget || !option.worthwhile))
                continue;
            F::ValueFeatures local{};
            std::array<int, 4> dispatch{};
            const unsigned full = safeAttackCount(option, gf, &local, &dispatch);
            local[7] = local[12] = 0;
            auto context = features;
            if(!primary)
            {
                context[2] = std::clamp(local[6] / 3, -10, 10);
                context[3] = std::min(5, local[5]) * 2;
                context[4] = std::min(10, local[1]);
                context[5] = std::clamp(local[2] / 3, -10, 10);
                context[8] = 10;
            }
            F::JointFeatures x{};
            auto end = std::copy(local.begin(), local.end(), x.begin());
            end = std::copy(context.begin(), context.end(), end);
            end = std::copy(dispatch.begin(), dispatch.end(), end);
            if(frontPolicy_.useEconomy)
            {
                const auto& own = player.getStatistic(StatisticTime::T15Minutes);
                const auto produced = [&](unsigned category) {
                    int total = 0;
                    for(unsigned step = 0; step < 10; ++step)
                        total +=
                          own.merchandiseData[category][(own.currentIndex + NUM_STAT_STEPS - step) % NUM_STAT_STEPS];
                    return std::min(total, 30);
                };
                const auto& opponent = world.getPlayer(option.target->getPlayer());
                const auto lead = [&](StatisticType type) {
                    if(!visible)
                        return 0;
                    const int a = player.getStatisticCurrentValue(type);
                    const int b = opponent.getStatisticCurrentValue(type);
                    return 20 * (a - b) / (a + b + 1);
                };
                int reserves = 0;
                for(const auto* store : ai.getStorehouses())
                    reserves += store->getNumSoldiers();
                // Merchandise categories follow GamePlayer::increaseMerchandiseStatistic.
                const int beer = produced(5), weapons = produced(12);
                const int replenishment = std::min(beer, weapons / 2);
                const int military = lead(StatisticType::Military);
                const F::EconomyFeatures economy{produced(9),
                                                 beer,
                                                 weapons,
                                                 produced(10),
                                                 std::min(reserves, 30),
                                                 lead(StatisticType::Merchandise),
                                                 military,
                                                 lead(StatisticType::Country),
                                                 replenishment,
                                                 replenishment * military / 10};
                end = std::copy(economy.begin(), economy.end(), end);
                if(frontPolicy_.useConstruction)
                {
                    const int boards = std::min(40u, amountInStorage(GoodType::Boards));
                    const int stone = std::min(40u, amountInStorage(GoodType::Stones));
                    const int sites = std::min(30, int(ai.getBuildingSites().size() + orderedSites_.size()));
                    const int existing = std::min(10, int(counts.buildings[cat]));
                    const F::ConstructionFeatures construction{boards,
                                                               stone,
                                                               produced(1),
                                                               produced(2),
                                                               sites,
                                                               existing,
                                                               std::max(0, sites - std::min(boards, stone)),
                                                               std::min(20, int(gf / 10000))};
                    std::copy(construction.begin(), construction.end(), end);
                }
            }
            unsigned mask = primary ? commonMask : 0;
            const bool conserve = scarce_ && frontPolicy_.minRank && option.defendersStrength;
            if(option.worthwhile && (conserve ? (full && local[2] > 0) : full == option.attackers))
            {
                ++targets;
                mask |= 1u << F::Full;
                if(dispatch[0])
                    mask |= 1u << F::Partial;
            }
            if(!mask)
                continue;
            const int bonus = finishing_ ? frontPolicy_.finishBonus : 0;
            const int buildBonus = targeted ? 18000 : 0;
            auto candidate = frontPolicy_.chooseJoint(x, mask, bonus, buildBonus);
            int forced = 0;
            if(sampling && mask != (1u << F::Pause))
            {
                nextTrialGf_ = gf + 9000;
                forced = trialListener_(gf, option.pos, {x.begin(), x.begin() + frontPolicy_.inputSize()}, mask);
                if(forced)
                    candidate = static_cast<F::JointAction>(forced - 1);
            }
            const auto score = frontPolicy_.advantage(x, candidate, bonus, buildBonus);
            if(forced || score > best)
            {
                best = score;
                choice = candidate;
                attackPos = option.pos;
                attackCount = full;
                partial = dispatch[0];
            }
            if(forced || !frontPolicy_.multiTarget || targets >= 3)
                break;
        }
        frontStats_.multi += targets > 1;
        frontStats_.switched += attackPos != target.pos;
        ++frontStats_.evaluated;
        if(choice == F::Partial)
        {
            attackCount = partial;
            ++frontStats_.reduced;
        }
        if(choice == F::Pause)
        {
            ++frontStats_.declined;
            waitUntil_ = gf + F::WaitFrames;
        }
        constexpr std::array<F::Action, F::JointCount> actions{F::Attack, F::Attack, F::Reinforce, F::Catapult,
                                                               F::Wait};
        action = actions[choice];
    }
    // Legacy policies check feasibility lazily. Joint actions have already been masked.
    while(!frontPolicy_.unified)
    {
        action = frontPolicy_.choose(features, allowed);
        if(action == FrontPolicy::Attack && frontPolicy_.useRisk)
        {
            attackCount = safeAttackCount(target, gf);
            if(!attackCount)
            {
                ++frontStats_.deferred;
                allowed[action] = false;
                continue;
            }
            if(attackCount < target.attackers)
                ++frontStats_.reduced;
        } else if(action == FrontPolicy::Catapult)
        {
            jointSite = targeted ? endgameSite(anchor->getPos()) : findPositionByRules(cat, anchor->getPos());
            if(!jointSite.isValid() || !allowsBuildingAt(cat, jointSite))
            {
                allowed[action] = false;
                continue;
            }
        }
        break;
    }
    if(action == FrontPolicy::Catapult)
    {
        frontStats_.aimed += targeted;
        buildOrder_.grant(cat, gf);
        addBuildJob(cat, jointSite, true, false);
        nextCatapultGf_ = gf + 3000;
    }
    ++frontStats_.decisions[action];
    if(action == FrontPolicy::Attack)
        ai.Attack(attackPos, attackCount, true);
    else if(action == FrontPolicy::Reinforce)
    {
        donorId_ = donor->getObjId();
        donorRank_ = 0;
        unsigned count = 0;
        for(const auto& soldier : donor->getTroops())
        {
            if(soldier.getRank() > donorRank_)
            {
                donorRank_ = soldier.getRank();
                count = 0;
            }
            count += soldier.getRank() == donorRank_;
        }
        ai.SetTroopLimit(donor->getPos(), donorRank_, count - 1);
        restoreGf_ = gf + 1000;
    }
}

void Beowulf::tryToAttack()
{
    if(useFrontPolicy_)
    {
        decideFront();
        return;
    }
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
    if(!AIPlayerJH::isAttackWorthwhile(target, attackersCount, attackersStrength))
        return false;
    if(learnedRecruitment_ && target.getGOT() == GO_Type::NobMilitary && attackersCount)
    {
        const auto& w = recruitmentWeights_;
        const auto& enemy = static_cast<const nobMilitary&>(target);
        int margin = w[16] + w[17] * (attackersStrength < 5 * attackersCount) + w[18] * (availableSoldiers() < 3)
                     + w[19] * (getWorld().getEvMgr().getCurrentGF() < 50000);
        if(push_)
            margin += finishWeights_[7] + finishWeights_[8] * (attackersStrength >= 5 * attackersCount);
        if(getWorld().getEvMgr().getCurrentGF() < focusUntil_)
            margin += breakthrough_[6];
        if(margin > 0 && 100u * attackersStrength < unsigned(100 + margin) * enemy.getSoldiersStrength())
            return false;
    }
    return true;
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
