// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ai/aijh/AIPlayerJH.h"
#include "ai/beowulf/ExpansionGuard.h"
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
#include <functional>
#include <map>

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

    /// Replace the bundled models (loaded by the constructor from the default paths). False if the file
    /// is missing or malformed; the decision then falls back to AIJH's rules.
    bool loadBuildOrderModel(const boost::filesystem::path& file);
    bool loadBuildLocationModel(const boost::filesystem::path& file);
    static boost::filesystem::path getDefaultBuildOrderModelPath();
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
    /// The ExpansionGuard's mask (no watchtower/fortress before the first military building), active with
    /// the ExpansionGuard or a supply model. On by default; off only for measuring it.
    /// Requires a loaded BuildOrder model with a wait action.
    bool setUnifiedConstruction(bool enabled);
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
    /// Learned supply decision (ModelSupply), made in addition to the BuildOrder decision. The bundled
    /// model is loaded by default; without one Beowulf makes no supply decisions.
    bool loadSupplyModel(const boost::filesystem::path& file) { return supply_.load(file); }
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

protected:
    void onRunGF(unsigned gf) override;
    bool isBuildingWanted(BuildingType type) const override;
    helpers::OptionalEnum<BuildingType> chooseMilitaryBuildingType(MapPoint pt) override;
    MapPoint chooseBuildingPosition(BuildingType type, MapPoint aijhChoice) override;
    bool allowsBuildingAt(BuildingType type, MapPoint pos) override;
    void onConstructionOrdered(BuildingType type, MapPoint pt) override;
    bool isAttackWorthwhile(const nobBaseMilitary& target, unsigned attackersCount,
                            unsigned attackersStrength) const override;
    void tryToAttack() override;

private:
    /// Queue AIJH build jobs for a newly granted token, like AIJH's planner does for wanted types.
    void queueJobsFor(BuildingType type);
    void grantEarlyBrewingOrders(unsigned gf, const std::function<bool(BuildingType)>& isAllowed);
    void grantMiningSupplyOrders(unsigned gf, const std::function<bool(BuildingType)>& isAllowed);
    MapPoint chooseDefaultBuildingPosition(BuildingType type, MapPoint aijhChoice);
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
