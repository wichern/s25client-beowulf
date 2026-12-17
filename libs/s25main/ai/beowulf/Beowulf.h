// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/aijh/AIPlayerJH.h"
#include "ai/beowulf/ExpansionGuard.h"
#include "ai/beowulf/FrontPolicy.h"
#include "ai/beowulf/Helper.h"
#include "ai/beowulf/ModelAttack.h"
#include "ai/beowulf/ModelBuildOrder.h"
#include "ai/beowulf/ModelPlacement.h"
#include "ai/beowulf/ModelSupply.h"
#include "ai/beowulf/SupplyGuard.h"
#include "notifications/Subscription.h"
#include "gameTypes/BuildingType.h"
#include "gameTypes/MapCoordinates.h"
#include <boost/filesystem/path.hpp>
#include <array>
#include <functional>
#include <map>
#include <optional>
#include <set>

namespace beowulf {

/// Beowulf: a computer player whose building decisions are learned.
///
/// It is built on AIJH and reuses its infrastructure (job queue, road building and connecting building
/// sites, economy settings, attacks, demolition). Only the decision points AIPlayerJH exposes are made
/// differently:
/// - what to build (and which military building): the BuildOrderModel, via build tokens
///   (ModelBuildOrder) that AIJH's planner and jobs may spend,
/// - where to build: the BuildLocationModel (ModelPlacement), choosing among the candidates of
///   GameObserver::observeBuildLocations once AIJH's own feasibility checks for that type passed.
/// Plain AIJH (AIJH::AIPlayerJH) is not affected by any of this.
///
/// Each decision falls back to AIJH's rules when its model is missing or disabled
/// (setUseBuildOrderModel/setUseBuildLocationModel), which is also how the components are ablated.
class Beowulf : public AIJH::AIPlayerJH
{
public:
    Beowulf(unsigned char playerId, const GameWorldBase& gwb, AI::Level level);
    ~Beowulf() override;
    void applyBundledCampaign();

    /// Replace the bundled models (loaded by the constructor from the default paths). False if the file
    /// is missing or malformed; the decision then falls back to AIJH's rules.
    bool loadBuildOrderModel(const boost::filesystem::path& file);
    bool loadBuildLocationModel(const boost::filesystem::path& file);
    static boost::filesystem::path getDefaultBuildOrderModelPath();
    static boost::filesystem::path getSplitBuildOrderModelPath();
    static boost::filesystem::path getDefaultBuildLocationModelPath();
    static boost::filesystem::path getDefaultSupplyModelPath();

    /// Use the models (default) or AIJH's rules for "what" / "where" (ablations).
    void setUseBuildOrderModel(bool use) { useBuildOrderModel_ = use; }
    void setUseBuildLocationModel(bool use) { useBuildLocationModel_ = use; }
    /// Which buildings the BuildLocation model places (the others use AIJH's spot): diagnostics.
    enum class PlacementScope
    {
        All,
        Military,
        Economy
    };
    void setBuildLocationScope(PlacementScope scope) { placementScope_ = scope; }
    /// Sample the first building type of a decision from softmax(scores / T); 0 (default) = best-ranked.
    void setExplorationTemperature(float temperature) { buildOrder_.setTemperature(temperature); }
    /// GFs between two BuildOrder decisions (0 = the interval the bundled models were trained with).
    void setBuildOrderDecisionInterval(unsigned gf) { buildOrder_.setDecisionInterval(gf); }
    /// See ModelBuildOrder::setExpiredTokenCooldown (0 = off).
    void setExpiredTokenCooldown(unsigned gf) { buildOrder_.setExpiredTokenCooldown(gf); }
    /// Before granting a token, check with AIJH's position search that the type can be placed at all
    /// (an infeasible type passes its slot to the next-ranked one).
    void setFeasibilityCheck(bool enabled) { feasibilityCheck_ = enabled; }
    void setArmorySiteCheck(bool enabled) { armorySiteCheck_ = enabled; }
    void setArmoryPlacementExperiments(bool reserve, bool checkRoad)
    {
        reserveArmorySite_ = reserve;
        checkArmoryRoad_ = checkRoad;
    }
    void setPreferProtectedMineSites(bool enabled) { preferProtectedMineSites_ = enabled; }
    // BWT1 uses the first nine entries. BWT2 also considers the recruitment chain.
    using TimberWeights = std::array<int, 15>;
    void setTimberWeights(const TimberWeights& weights)
    {
        timberWeights_ = weights;
        learnedTimber_ = true;
    }
    void requireGarrison(bool enabled) { requireGarrison_ = enabled; }
    unsigned unstaffedOrders() const { return unstaffedOrders_; }
    unsigned dryOrders() const { return dryOrders_; }
    void setTimberPolicy(bool earlyForesters, bool limitMints)
    {
        earlyForesters_ = earlyForesters;
        limitMints_ = limitMints;
    }
    // BWR2 extends the 15 BWR1 industry weights with the planning horizon (k GF)
    // and four strength margins in percentage points.
    using RecruitmentWeights = std::array<int, 20>;
    void setRecruitmentWeights(const RecruitmentWeights& weights)
    {
        recruitmentWeights_ = weights;
        learnedRecruitment_ = true;
    }
    void setEarlyBrewing(bool well, bool brewery)
    {
        earlyWell_ = well;
        earlyBrewery_ = brewery;
    }
    unsigned getProtectedMineSelections() const { return protectedMineSelections_; }
    static constexpr unsigned MineSupplyStartGf = 100000;
    void setMineSupplyExperiments(bool food, bool replacement)
    {
        mineFoodProduction_ = food;
        replaceMiningSupply_ = replacement;
    }
    /// When the location model has no candidate for a spot AIJH found valid, use AIJH's spot (instead of
    /// not building).
    void setNoCandidateFallback(bool enabled) { noCandidateFallback_ = enabled; }
    /// Training mode for reinforcement learning (extras/s25py): sample the decisions from the models'
    /// distributions instead of the runtime decoding, and report each to `listener`.
    void setTrainingMode(bool sampling, const DecisionListener& listener, float policyTemperature = 0.f)
    {
        buildOrder_.setSampling(sampling, listener, policyTemperature);
        placement_.setSampling(sampling && !unifiedConstruction_, listener, policyTemperature);
        supply_.setSampling(sampling, listener, policyTemperature);
        attack_.setSampling(sampling, listener, policyTemperature);
    }
    /// Rule-based guards (off by default; the baselines were better without): the ExpansionGuard forces a
    /// cheap military building while there is none and blocks watchtowers/fortresses until then, the
    /// SupplyGuard forces missing buildings of the food/iron/weapons/beer/coin chain.
    void setExpansionGuardEnabled(bool enabled) { expansionGuardEnabled_ = enabled; }
    void setSupplyGuardEnabled(bool enabled) { supplyGuardEnabled_ = enabled; }
    /// Select bundled weights and decoding before loading overrides or running the first frame.
    bool setUnifiedConstruction(bool enabled);
    bool usesUnifiedConstruction() const { return unifiedConstruction_ && usesBuildOrderModel(); }
    /// The ExpansionGuard's mask (no watchtower/fortress before the first military building), active with
    /// the ExpansionGuard or a supply model. On by default; off only for measuring it.
    void setEarlyMilitaryMask(bool enabled) { earlyMilitaryMask_ = enabled; }
    /// Don't attack an occupied headquarters/harbor/storehouse with less soldier strength than its
    /// defenders (AIJH checks the strength only for military buildings, so early on small maps it keeps
    /// sending soldiers against a full enemy HQ until its own HQ is empty). On by default; small maps
    /// 0.22 -> 0.39 vs. AIJH, protocol maps unchanged.
    void setWarehouseAttackCheck(bool enabled) { warehouseAttackCheck_ = enabled; }
    /// Site budget (masks, the model still chooses among the allowed types): with `militaryRule`, no new
    /// military site while there are at least as many military sites as military buildings + 3 (AIJH's
    /// BuildingPlanner::wantMoreMilitaryBlds); with `maxOpenSites` > 0, no new site at all while that many
    /// own sites are open (including ordered ones). Beowulf ran ~14 open sites at 5-10k GF vs. AIJH's 8-9
    /// with the same board output. Both off by default.
    /// With `exemptMilitary`, the maxOpenSites limit doesn't apply to military types (expansion goes on).
    /// With `boardsPerExtraSite` > 0, every that many boards in storage allow one more open site.
    void setSiteBudget(unsigned maxOpenSites, bool militaryRule, bool exemptMilitary = false,
                       unsigned boardsPerExtraSite = 0)
    {
        maxOpenSites_ = maxOpenSites;
        militarySiteRule_ = militaryRule;
        openSitesExemptMilitary_ = exemptMilitary;
        boardsPerExtraSite_ = boardsPerExtraSite;
    }
    /// Location feature military_land_gain counts only usable land, no water (default off, see GameObserver).
    void setUsableLandGain(bool enabled) { placement_.setUsableLandGain(enabled); }

    bool usesBuildOrderModel() const { return useBuildOrderModel_ && buildOrder_.isLoaded(); }
    bool usesBuildLocationModel() const { return useBuildLocationModel_ && placement_.isLoaded(); }
    /// Diagnostics: build tokens and placements so far.
    const ModelBuildOrder& getBuildOrder() const { return buildOrder_; }
    const BuildHistory& getBuildHistory() const { return buildHistory_; }
    const ModelPlacement& getPlacement() const { return placement_; }
    const ModelSupply& getSupply() const { return supply_; }
    /// Only the legacy split mode makes independent supply decisions.
    bool loadSupplyModel(const boost::filesystem::path& file) { return !unifiedConstruction_ && supply_.load(file); }
    void unloadSupplyModel() { supply_.unload(); }
    /// Learned attack decision (ModelAttack). No bundled model: without one (and without recording
    /// decisions) Beowulf attacks with AIJH's rule.
    bool loadAttackModel(const boost::filesystem::path& file) { return attack_.load(file); }
    const ModelAttack& getAttack() const { return attack_; }
    /// Training mode: record attack decisions with AIJH's rule labels also without an attack model (the
    /// rule then attacks through ModelAttack's target search). Off by default.
    void setRecordAttackDecisions(bool record) { attack_.setRecordWithoutModel(record); }
    /// Training mode: sample the attack decision also when the other decisions are not sampled.
    void setAttackSampling(bool sampling) { attack_.setSamplingEnabled(sampling); }

    struct FrontStats
    {
        std::array<unsigned, FrontPolicy::Count> decisions{};
        unsigned sites = 0, completed = 0;
        unsigned scarceChecks = 0, limited = 0, retired = 0, aimed = 0;
        unsigned redirected = 0, minesStarted = 0, minesReady = 0, overlapping = 0;
        unsigned reduced = 0, deferred = 0;
        unsigned evaluated = 0, declined = 0, valuable = 0;
        unsigned multi = 0, switched = 0;
        unsigned windows = 0, stalled = 0, dry = 0, noContact = 0, noChoice = 0, eligible = 0;
    };
    // Zero continues the parent. Legacy trials return +/-1, joint trials return action index + 1.
    using TrialListener = std::function<int(unsigned, MapPoint, const std::vector<int>&, unsigned)>;
    void setFrontTrials(TrialListener listener) { trialListener_ = std::move(listener); }
    static FrontPolicy::RiskFeatures sourceRisk(const GameWorldBase& world, const AIInterface& ai,
                                                const nobMilitary& source, MapPoint target, unsigned leaving,
                                                unsigned leavingStrength);
    void setFrontPolicy(const FrontPolicy& policy)
    {
        holdUntil_.clear();
        waitUntil_ = 0;
        frontPolicy_ = policy;
        useFrontPolicy_ = true;
    }
    const FrontStats* getFrontStats() const { return useFrontPolicy_ ? &frontStats_ : nullptr; }

    // Experimental linear policy. Zero weights observe the unmodified garrisons.
    using ExpansionWeights = std::array<int, 6>;
    void setExpansionWeights(const ExpansionWeights& weights) { expansionWeights_ = weights; }
    using OrderWeights = std::array<int, 8>;
    using LocalWeights = std::array<int, 6>;
    void setLocalWeights(const LocalWeights& weights, unsigned wait)
    {
        localWeights_ = weights;
        waitOrders_ = wait;
    }
    bool usesLocalWeights() const { return localWeights_.has_value(); }
    struct ExpansionDecision
    {
        unsigned gf;
        MapPoint mine;
        OrderWeights features;
        LocalWeights local;
        bool accepted;
    };
    void setOrderWeights(const OrderWeights& weights, unsigned skip)
    {
        orderWeights_ = weights;
        skipOrder_ = skip;
    }
    const auto& expansionDecisions() const { return expansionDecisions_; }
    using MinePlan = std::array<unsigned, 5>;
    void setMinePlan(const MinePlan& plan) { minePlan_ = plan; }
    using DepositPlan = std::array<unsigned, 8>;
    void setDepositPlan(const DepositPlan& plan)
    {
        depositPlan_ = plan;
        frontPolicy_.replacementReserve = plan[0];
        frontPolicy_.minDeposit = plan[1];
    }
    unsigned claimedSites() const { return claimedSites_; }
    unsigned targetedMines() const { return targetedMines_; }
    unsigned depositOrders() const { return depositOrders_; }
    using SupplyPlan = std::array<unsigned, 10>;
    void setSupplyPlan(const SupplyPlan& plan)
    {
        supplyPlan_ = plan;
        frontPolicy_.replacementReserve = plan[0];
        frontPolicy_.minDeposit = plan[1];
        frontPolicy_.expansionCost = plan[2];
    }
    using BreakthroughWeights = std::array<int, 7>;
    void setBreakthroughWeights(const BreakthroughWeights& weights)
    {
        breakthrough_ = weights;
        learnBreakthrough_ = true;
    }
    void setLateFocus(const BreakthroughWeights& weights, unsigned radius)
    {
        setBreakthroughWeights(weights);
        focusRadius_ = radius;
    }
    using FinishWeights = std::array<int, 10>;
    void setFinishWeights(const FinishWeights& weights)
    {
        finishWeights_ = weights;
        learnedFinish_ = true;
    }
    using CoinWeights = std::array<int, 8>;
    void setCoinWeights(const CoinWeights& weights)
    {
        coinWeights_ = weights;
        learnedCoins_ = true;
    }
    void setCampaignGarrisons(std::array<int, 4> weights, int highRank, int inland, int coins)
    {
        setGarrisonWeights(weights);
        rankGarrisons_ = true;
        highRankWeight_ = highRank;
        inlandWeight_ = inland;
        coinWeight_ = coins;
    }
    void setGarrisonWeights(std::array<int, 4> weights)
    {
        garrisonWeights_ = weights;
        manageGarrisons_ = true;
    }
    struct GarrisonStats
    {
        // Building observations with a visible target partition into the four reasons below.
        unsigned samples = 0, near = 0, single = 0, spare = 0, visible = 0, restricted = 0;
        unsigned attacked = 0, understaffed = 0, unavailable = 0, ready = 0;
        // Whole sampling ticks, counted once even with several targets.
        unsigned contact = 0, stalled = 0, stalledWithReserves = 0, stalledWithInlandSurplus = 0;
    };
    const GarrisonStats* getGarrisonStats() const { return manageGarrisons_ ? &garrisonStats_ : nullptr; }

protected:
    void onRunGF(unsigned gf) override;
    bool isBuildingWanted(BuildingType type) const override;
    helpers::OptionalEnum<BuildingType> chooseMilitaryBuildingType(MapPoint pt) override;
    MapPoint chooseBuildingPosition(BuildingType type, MapPoint aijhChoice) override;
    bool allowsBuildingAt(BuildingType type, MapPoint pos) override;
    void onConstructionOrdered(BuildingType type, MapPoint pt) override;
    bool wantsAdditionalCoins(const nobMilitary& building) const override;
    bool isAttackWorthwhile(const nobBaseMilitary& target, unsigned attackersCount,
                            unsigned attackersStrength) const override;
    void tryToAttack() override;

private:
    void decideFront();
    unsigned safeAttackCount(const ModelAttack::Option& target, unsigned gf,
                             FrontPolicy::ValueFeatures* preview = nullptr, std::array<int, 4>* joint = nullptr);
    bool decideAttackValue(const std::vector<ModelAttack::Option>& options, unsigned gf);
    TrialListener trialListener_;
    unsigned nextTrialGf_ = 0, waitUntil_ = 0;
    std::map<unsigned, unsigned> holdUntil_;
    bool useFrontPolicy_ = false;
    FrontPolicy frontPolicy_;
    FrontStats frontStats_;
    unsigned unstaffedOrders_ = 0, dryOrders_ = 0;
    unsigned availableSoldiers() const;
    bool canStaffSite() const;
    TimberWeights timberWeights_{};
    bool learnedTimber_ = false, requireGarrison_ = true;
    bool prioritizeForester(unsigned cutters, unsigned foresters) const;
    bool earlyForesters_ = false, limitMints_ = false;
    bool needsMint(unsigned gf) const;
    void planForesters(unsigned gf);
    void reviewEndgame(unsigned gf);
    unsigned freeStones() const;
    MapPoint endgameSite(MapPoint center);
    bool scarce_ = false;
    unsigned nextRetireGf_ = 0;
    MapPoint retiring_ = MapPoint::invalid();
    void reviewFinish();
    void manageReserves(unsigned gf);
    std::set<unsigned> pausedProducers_;
    unsigned previousEnemyLand_ = 0;
    bool finishing_ = false, conserveSites_ = false;
    unsigned nextCatapultGf_ = 0;
    unsigned restoreGf_ = 0;
    unsigned donorId_ = 0;
    unsigned donorRank_ = 0;
    void updateGarrisons();
    bool manageGarrisons_ = false;
    std::map<MapPoint, std::pair<BuildingType, bool>, MapPointComp> depositTargets_;
    unsigned claimedSites_ = 0, targetedMines_ = 0;
    MinePlan minePlan_{};
    std::optional<ExpansionWeights> expansionWeights_;
    std::optional<OrderWeights> orderWeights_;
    unsigned skipOrder_ = 0;
    unsigned waitOrders_ = 0;
    std::optional<LocalWeights> localWeights_;
    LocalWeights localFeatures(MapPoint mine, MapPoint post) const;
    std::vector<ExpansionDecision> expansionDecisions_;
    std::optional<OrderWeights> orderFeatures(MapPoint mine, BuildingType type, unsigned gain, unsigned remaining,
                                              unsigned gf) const;
    bool shouldExpand(MapPoint mine, BuildingType type, unsigned gain, unsigned remaining) const;
    bool mineFoodFocused_ = false;
    std::map<MapPoint, unsigned, MapPointComp> mineProgress_;
    void reviewClaim(MapPoint pos, BuildingType type, unsigned gf);
    DepositPlan depositPlan_{};
    unsigned nextDepositGf_ = 0, depositOrders_ = 0;
    SupplyPlan supplyPlan_{};
    bool conservingCoal_ = false;
    void updateSupplyPlan();
    BreakthroughWeights breakthrough_{};
    bool learnBreakthrough_ = false;
    std::optional<unsigned> focusRadius_;
    MapPoint focusAnchor_ = MapPoint::invalid();
    bool stalledLead_ = false;
    unsigned stalledTicks_ = 0, focusUntil_ = 0;
    void releaseInland(unsigned gf, unsigned maxLoss, bool neutralEdge);
    void breakStall(unsigned gf, MapPoint anchor);
    FinishWeights finishWeights_{};
    bool learnedFinish_ = false, push_ = false;
    void reviewPush();
    CoinWeights coinWeights_{};
    bool learnedCoins_ = false;
    bool rankGarrisons_ = false;
    int highRankWeight_ = 0, inlandWeight_ = 0, coinWeight_ = 0;
    std::array<int, 4> garrisonWeights_{};
    std::set<unsigned> restrictedGarrisons_;
    GarrisonStats garrisonStats_;

    /// Queue AIJH build jobs for a newly granted token, like AIJH's planner does for wanted types.
    void queueJobsFor(BuildingType type);
    RecruitmentWeights recruitmentWeights_{};
    bool learnedRecruitment_ = false;
    void prioritizeRecruitment(unsigned gf, const std::function<bool(BuildingType)>& isAllowed);
    void grantEarlyBrewingOrders(unsigned gf, const std::function<bool(BuildingType)>& isAllowed);
    void grantMiningSupplyOrders(unsigned gf, const std::function<bool(BuildingType)>& isAllowed);
    MapPoint chooseDefaultBuildingPosition(BuildingType type, MapPoint aijhChoice);
    bool usableResourceSite(BuildingType type, MapPoint pt);
    void reviewDeposits(unsigned gf, const std::function<bool(BuildingType)>& allowed);
    MapPoint preferDeposits(BuildingType type, MapPoint preferred);
    helpers::EnumArray<unsigned, BuildingType> accessible_{};
    std::set<MapPoint, MapPointComp> redirected_;
    std::map<MapPoint, BuildingType, MapPointComp> plannedMines_;
    MapPoint preferProtectedMineSite(BuildingType type, MapPoint preferred);
    /// Whether AIJH's position search finds a spot for `type` around any anchor queueJobsFor would use.
    bool isFeasible(BuildingType type);
    bool feasibilityCheck_ = false;
    bool armorySiteCheck_ = false;
    void updateArmoryReservation(unsigned gf);
    bool reserveArmorySite_ = false;
    bool checkArmoryRoad_ = false;
    bool firstArmoryBuilt_ = false;
    MapPoint reservedArmory_ = MapPoint::invalid();
    bool preferProtectedMineSites_ = false;
    bool earlyWell_ = false;
    bool earlyBrewery_ = false;
    bool mineFoodProduction_ = false;
    bool replaceMiningSupply_ = false;
    helpers::EnumArray<unsigned, BuildingType> replacementTargets_{};
    helpers::EnumArray<unsigned, BuildingType> nextReplacementGf_{};
    unsigned protectedMineSelections_ = 0;
    bool noCandidateFallback_ = false;

    /// Building sites ordered with a token whose execution is still pending -> type. A rejected one
    /// (SetBuildingSiteFailed) gets its token back.
    std::map<MapPoint, BuildingType, MapPointComp> orderedSites_;
    Subscription subBuildingNotes_;

    ModelBuildOrder buildOrder_;
    BuildHistory buildHistory_;
    ModelPlacement placement_;
    ModelSupply supply_;
    ModelAttack attack_;
    bool useBuildOrderModel_ = true;
    bool useBuildLocationModel_ = true;
    PlacementScope placementScope_ = PlacementScope::All;
    ExpansionGuard expansionGuard_;
    bool expansionGuardEnabled_ = false;
    bool unifiedConstruction_ = false;
    bool earlyMilitaryMask_ = true;
    bool warehouseAttackCheck_ = true;
    unsigned maxOpenSites_ = 0;
    bool militarySiteRule_ = false;
    bool openSitesExemptMilitary_ = false;
    unsigned boardsPerExtraSite_ = 0;
    /// True if the site budget (setSiteBudget) forbids a new site of `type` now.
    bool isOverSiteBudget(const AIInterface& aii, BuildingType type) const;
    SupplyGuard supplyGuard_;
    bool supplyGuardEnabled_ = false;
};

} // namespace beowulf
