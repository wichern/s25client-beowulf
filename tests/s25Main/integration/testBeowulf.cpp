// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AsciiMap.h"
#include "PointOutput.h"
#include "ai/AIInterface.h"
#include "ai/beowulf/Beowulf.h"
#include "ai/beowulf/BuildLocationModel.h"
#include "ai/beowulf/BuildLocations.h"
#include "ai/beowulf/BuildOrderModel.h"
#include "ai/beowulf/DeconstructionPlanner.h"
#include "ai/beowulf/EconomyManager.h"
#include "ai/beowulf/GameObserver.h"
#include "ai/beowulf/ModelAttack.h"
#include "ai/beowulf/RoadBuilder.h"
#include "ai/beowulf/SupplyGuard.h"
#include "buildings/noBuildingSite.h"
#include "buildings/nobHQ.h"
#include "enum_cast.hpp"
#include "factories/AIFactory.h"
#include "factories/BuildingFactory.h"
#include "figures/nofPassiveSoldier.h"
#include "network/GameMessage_Chat.h"
#include "notifications/BuildingNote.h"
#include "worldFixtures/WorldWithGCExecution.h"
#include "worldFixtures/terrainHelpers.h"
#include "nodeObjs/noFlag.h"
#include "nodeObjs/noGranite.h"
#include "nodeObjs/noTree.h"
#include "gameTypes/BuildingCount.h"
#include "gameData/BuildingProperties.h"
#include "gameData/SettingTypeConv.h"
#include <boost/filesystem/operations.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/test/unit_test.hpp>
#include <array>
#include <cstdint>
#include <set>

BOOST_AUTO_TEST_SUITE(BeowulfBuildLocations)

using BiggerWorldWithGCExecution = WorldWithGCExecution<1, 24, 22>;

BOOST_FIXTURE_TEST_CASE(RemovalPreviewMatchesActualOwnership, BiggerWorldWithGCExecution)
{
    const auto* hq = world.getPlayer(curPlayer).getHQ();
    BOOST_REQUIRE(hq);
    const auto changed = world.territoryChangesOnRemoval(*hq);
    BOOST_REQUIRE(!changed.empty());
    std::set<unsigned> expected;
    for(const auto pt : changed)
    {
        BOOST_TEST(world.getNode(pt).owner == curPlayer + 1);
        expected.insert(world.getIdx(pt));
    }
    const auto before = world.getPointsInRadiusWithCenter(hqPos, 10);
    std::set<unsigned> owned;
    for(const auto pt : before)
        if(world.getNode(pt).owner == curPlayer + 1)
            owned.insert(world.getIdx(pt));
    world.destroyNO(hqPos);
    for(const auto pt : before)
        if(world.getNode(pt).owner == curPlayer + 1)
            owned.erase(world.getIdx(pt));
    BOOST_TEST(owned == expected);
}

BOOST_FIXTURE_TEST_CASE(EmptyMap, BiggerWorldWithGCExecution)
{
    std::unique_ptr<AIPlayer> beowulf(AIFactory::create(AI::Info(AI::Type::Beowulf, AI::Level::Hard), 0, world));

    // Counting found locations on an empty map.
    {
        beowulf::BuildLocations bl(world, beowulf->getPlayerId());
        bl.calculate(beowulf->player.getHQ()->getFlagPos(), BuildingQuality::Hut);
        // AsciiMap map(beowulf->getAIInterface().gwb);
        // map.drawPlayer(beowulf->getPlayerId());
        // for (auto const& [pt, bq] : bl.getAll())
        //     map.drawBq(pt, bq);
        // map.write();

        // Check for duplicates
        std::set<unsigned> set;
        for(const MapPoint& pt : bl.get(BuildingQuality::Hut))
        {
            unsigned idx = world.getIdx(pt);
            BOOST_REQUIRE(set.find(idx) == set.end());
            set.insert(idx);
        }

        BOOST_REQUIRE_EQUAL(bl.get(BuildingQuality::Hut).size(), bl.getSize());
        BOOST_REQUIRE_EQUAL(bl.get(BuildingQuality::Castle).size(), 181);
        BOOST_REQUIRE_EQUAL(bl.get(BuildingQuality::House).size(), 190);
        BOOST_REQUIRE_EQUAL(bl.getSum(), 561);
    }

    // Calling calculate() a second time should lead to the same results.
    {
        beowulf::BuildLocations bl(world, beowulf->getPlayerId());
        bl.calculate(beowulf->getAIInterface().getHeadquarter()->getFlagPos(), BuildingQuality::Hut);

        // no duplicates:
        std::set<unsigned> set;
        for(const MapPoint& pt : bl.get(BuildingQuality::Hut))
        {
            unsigned idx = world.getIdx(pt);
            BOOST_REQUIRE(set.find(idx) == set.end());
            set.insert(idx);
        }

        BOOST_REQUIRE_EQUAL(bl.get(BuildingQuality::Hut).size(), bl.getSize());
        BOOST_REQUIRE_EQUAL(bl.get(BuildingQuality::Castle).size(), 181);
        BOOST_REQUIRE_EQUAL(bl.get(BuildingQuality::House).size(), 190);
        BOOST_REQUIRE_EQUAL(bl.getSum(), 561);
    }

    // Create a territory with a non reachable section.
    // Non reachable build locations should not be returned by BuildLocations.
    {
        world.setNO({13, 3}, new noTree({13, 3}, 0, 3));
        world.setNO({14, 4}, new noTree({14, 4}, 0, 3));
        world.setNO({14, 5}, new noTree({14, 5}, 0, 3));
        world.setNO({15, 6}, new noTree({15, 6}, 0, 3));
        world.setNO({15, 7}, new noTree({15, 7}, 0, 3));
        world.setNO({16, 7}, new noTree({16, 7}, 0, 3));
        world.setNO({17, 7}, new noTree({17, 7}, 0, 3));
        world.setNO({18, 7}, new noTree({18, 7}, 0, 3));

        world.initAfterLoad();

        beowulf::BuildLocations bl(world, beowulf->getPlayerId());
        bl.calculate(beowulf->getAIInterface().getHeadquarter()->getFlagPos(), BuildingQuality::Hut);

        // no duplicates:
        std::set<unsigned> set;
        for(const MapPoint& pt : bl.get(BuildingQuality::Hut))
        {
            unsigned idx = world.getIdx(pt);
            BOOST_REQUIRE(set.find(idx) == set.end());
            set.insert(idx);
        }

        // AsciiMap map(world);
        // map.drawPlayer(beowulf->getPlayerId());
        // for (auto const& [pt, bq] : bl.getAll())
        //     map.drawBq(pt, bq);
        // map.write();

        BOOST_REQUIRE_EQUAL(bl.get(BuildingQuality::Hut).size(), bl.getSize());
        BOOST_REQUIRE_EQUAL(bl.get(BuildingQuality::Castle).size(), 151);
        BOOST_REQUIRE_EQUAL(bl.get(BuildingQuality::House).size(), 160);
        BOOST_REQUIRE_EQUAL(bl.getSum(), 481);
    }
}

// calculateForPlayer searches around the HQ and every military building at the territory border, never
// returns a location twice and respects the location cap.
BOOST_FIXTURE_TEST_CASE(CalculateForPlayerUsesAllSearchCenters, BiggerWorldWithGCExecution)
{
    const auto centersBefore = beowulf::BuildLocations::getSearchCenters(world, curPlayer);
    BOOST_REQUIRE_EQUAL(centersBefore.size(), 1u);
    BOOST_TEST(centersBefore.front().first == world.getNeighbour(hqPos, Direction::SouthEast));

    // Only the HQ: same as a single search around its flag
    {
        beowulf::BuildLocations single(world, curPlayer);
        single.calculate(centersBefore.front().first, BuildingQuality::Hut,
                         beowulf::BuildLocations::WarehouseSearchRadius);
        beowulf::BuildLocations all(world, curPlayer);
        all.calculateForPlayer(BuildingQuality::Hut);
        BOOST_TEST((all.get() == single.get()));
    }

    // No mine spots on this flat map: mines must not be offered on hut/house/castle spots
    {
        beowulf::BuildLocations mines(world, curPlayer);
        mines.calculateForPlayer(BuildingQuality::Mine);
        BOOST_TEST(mines.getSize() == 0u);
    }

    // A (not yet occupied, hence without own territory) military building is always at the border
    const MapPoint milPt = hqPos + MapPoint(4, 0);
    BOOST_REQUIRE(BuildingFactory::createBuilding(world, BuildingType::Barracks, milPt, curPlayer, Nation::Romans));
    const auto centers = beowulf::BuildLocations::getSearchCenters(world, curPlayer);
    BOOST_REQUIRE_EQUAL(centers.size(), 2u);
    BOOST_TEST(centers[1].first == world.getNeighbour(milPt, Direction::SouthEast));
    BOOST_TEST(centers[1].second == beowulf::BuildLocations::BorderMilitarySearchRadius);

    constexpr unsigned maxLocations = 20;
    beowulf::BuildLocations bl(world, curPlayer, true, maxLocations);
    bl.calculateForPlayer(BuildingQuality::Hut);
    BOOST_TEST(bl.getSize() == maxLocations);
    // Round robin: the nearest locations of the military building are included although the HQ alone
    // would fill the cap
    beowulf::BuildLocations nearMil(world, curPlayer, true, 3);
    nearMil.calculate(centers[1].first, BuildingQuality::Hut, centers[1].second);
    const std::vector<MapPoint> all = bl.get();
    for(const MapPoint& pt : nearMil.get())
        BOOST_TEST((std::find(all.begin(), all.end(), pt) != all.end()));
    std::set<unsigned> set;
    for(const MapPoint& pt : bl.get(BuildingQuality::Hut))
        BOOST_TEST(set.insert(world.getIdx(pt)).second);
}

// For military buildings, points next to another military building (where SetBuildingSite always fails)
// are skipped before the location cap. Filtering them only afterwards left no candidate when the cap was
// filled with the points nearest to the centers, i.e. next to the border military buildings.
BOOST_FIXTURE_TEST_CASE(CalculateForPlayerForMilitarySkipsPointsNearMilitaryBeforeCap, BiggerWorldWithGCExecution)
{
    const MapPoint milPt = hqPos + MapPoint(4, 0);
    BOOST_REQUIRE(BuildingFactory::createBuilding(world, BuildingType::Barracks, milPt, curPlayer, Nation::Romans));

    constexpr unsigned maxLocations = 20;
    beowulf::BuildLocations plain(world, curPlayer, true, maxLocations);
    plain.calculateForPlayer(BuildingQuality::Hut);
    const std::vector<MapPoint> plainPts = plain.get();
    // Precondition of the regression: the capped plain search contains points blocked for military
    const auto numBlocked = std::count_if(plainPts.begin(), plainPts.end(), [&](const MapPoint& pt) {
        return world.isMilitaryBuildingNearNode(pt, curPlayer);
    });
    BOOST_TEST_REQUIRE(numBlocked > 0);

    beowulf::BuildLocations military(world, curPlayer, true, maxLocations);
    military.calculateForPlayer(BuildingQuality::Hut, true);
    BOOST_TEST(military.getSize() == maxLocations);
    for(const MapPoint& pt : military.get())
        BOOST_TEST(!world.isMilitaryBuildingNearNode(pt, curPlayer));
}

BOOST_AUTO_TEST_SUITE_END()

//-----------------------------------------------------------------------------

BOOST_AUTO_TEST_SUITE(BeowulfRoadBuilder)

using BiggerWorldWithGCExecution = WorldWithGCExecution<1, 24, 22>;

BOOST_FIXTURE_TEST_CASE(RemovalPreviewMatchesActualOwnership, BiggerWorldWithGCExecution)
{
    const auto* hq = world.getPlayer(curPlayer).getHQ();
    BOOST_REQUIRE(hq);
    const auto changed = world.territoryChangesOnRemoval(*hq);
    BOOST_REQUIRE(!changed.empty());
    std::set<unsigned> expected;
    for(const auto pt : changed)
    {
        BOOST_TEST(world.getNode(pt).owner == curPlayer + 1);
        expected.insert(world.getIdx(pt));
    }
    const auto before = world.getPointsInRadiusWithCenter(hqPos, 10);
    std::set<unsigned> owned;
    for(const auto pt : before)
        if(world.getNode(pt).owner == curPlayer + 1)
            owned.insert(world.getIdx(pt));
    world.destroyNO(hqPos);
    for(const auto pt : before)
        if(world.getNode(pt).owner == curPlayer + 1)
            owned.erase(world.getIdx(pt));
    BOOST_TEST(owned == expected);
}

BOOST_FIXTURE_TEST_CASE(EmptyMap, BiggerWorldWithGCExecution)
{
    std::unique_ptr<AIPlayer> beowulf(AIFactory::create(AI::Info(AI::Type::Beowulf, AI::Level::Hard), 0, world));

    MapPoint hqFlag = beowulf->getAIInterface().getHeadquarter()->getFlagPos();

    beowulf::RoadBuilder builder(world);

    // Can connect flag to itself
    BOOST_REQUIRE(builder.canConnect(hqFlag, hqFlag));

    // Can connect two flags
    world.SetFlag({17, 12}, beowulf->getPlayerId());
    BOOST_REQUIRE(builder.canConnect({15, 12}, hqFlag));

    // Can connect two non existing points
    BOOST_REQUIRE(builder.canConnect({16, 12}, {10, 14}));

    AsciiMap map(beowulf->getAIInterface().gwb);
    map.drawPlayer(beowulf->getPlayerId());
    map.write();

    std::vector<Direction> route;
    BOOST_REQUIRE(builder.findConnectionToNearestFlag({17, 12}, &route, beowulf::RoadBuilder::ShortestNoFlags));
    world.BuildRoad(beowulf->getPlayerId(), false, {17, 12}, route);

    map.clear();
    map.drawPlayer(beowulf->getPlayerId());
    map.write();

    std::vector<MapPoint> flags;
    world.SetFlag({20, 12}, beowulf->getPlayerId());
    BOOST_REQUIRE(
      builder.findConnectionToNearestFlag({20, 12}, &route, beowulf::RoadBuilder::ShortestTwoSegmentFlags, &flags));
    world.BuildRoad(beowulf->getPlayerId(), false, {20, 12}, route);
    for(const auto& flag : flags)
        world.SetFlag(flag, beowulf->getPlayerId());

    map.clear();
    map.drawPlayer(beowulf->getPlayerId());
    map.write();

    world.SetFlag({14, 13}, beowulf->getPlayerId());
    BOOST_REQUIRE(builder.findConnectionToNearestFlag({14, 13}, &route, beowulf::RoadBuilder::ShortestNoFlags));
    world.BuildRoad(beowulf->getPlayerId(), false, {14, 13}, route);

    map.clear();
    map.drawPlayer(beowulf->getPlayerId());
    map.write();

    // Using anticipated buildings at 19,9
    beowulf::RoadBuilder builder_anticipated(world, {19, 9}, BuildingQuality::House);
    BOOST_REQUIRE(
      builder_anticipated.findConnectionToNearestFlag({20, 10}, &route, beowulf::RoadBuilder::ShortestNoFlags));
    world.SetFlag({20, 10}, beowulf->getPlayerId());
    world.BuildRoad(beowulf->getPlayerId(), false, {20, 10}, route);

    map.clear();
    map.drawPlayer(beowulf->getPlayerId());
    map.write();
}

BOOST_AUTO_TEST_SUITE_END()

//-----------------------------------------------------------------------------

BOOST_AUTO_TEST_SUITE(BeowulfFixRoadNetwork)

namespace {
using FixRoadWorld = WorldWithGCExecution<1, 24, 22>;

void fixAndExecute(GameWorld& world, AIPlayer& ai)
{
    beowulf::RoadBuilder(world).fixRoadNetwork(ai.getAIInterface());
    for(gc::GameCommandPtr& gc : ai.fetchGameCommands())
        gc->execute(world, ai.getPlayerId());
}

bool hasOtherRoadThanBuilding(const noFlag& flag)
{
    for(const auto dir : helpers::EnumRange<Direction>{})
    {
        if(dir != Direction::NorthWest && flag.getRoute(dir))
            return true;
    }
    return false;
}
} // namespace

BOOST_FIXTURE_TEST_CASE(ReserveOneSoldierPerMilitarySite, FixRoadWorld)
{
    struct Builder : beowulf::Beowulf
    {
        using Beowulf::allowsBuildingAt;
        using Beowulf::Beowulf;
        using Beowulf::onConstructionOrdered;
    };
    Builder ai(curPlayer, world, AI::Level::Hard);
    auto* hq = world.getPlayer(curPlayer).getHQ();
    hq->clear();
    hq->setRealReserve(0, 0);
    const auto pos = world.getNeighbour(hqPos, Direction::SouthEast) + MapPoint(4, -2);
    BOOST_TEST(!ai.allowsBuildingAt(BuildingType::Barracks, pos));
    BOOST_TEST(ai.allowsBuildingAt(BuildingType::Forester, pos));
    PeopleCounts recruit{};
    recruit[Job::Private] = 1;
    hq->addToInventory(recruit, true);
    BOOST_TEST_REQUIRE(ai.allowsBuildingAt(BuildingType::Barracks, pos));
    ai.onConstructionOrdered(BuildingType::Barracks, pos);
    BOOST_TEST(!ai.allowsBuildingAt(BuildingType::Watchtower, pos));
    world.SetBuildingSite(BuildingType::Barracks, pos, curPlayer);
    BOOST_REQUIRE(world.getSpecObj<noBuildingSite>(pos));
    BOOST_TEST(!ai.allowsBuildingAt(BuildingType::Watchtower, pos));
    hq->addToInventory(recruit, true);
    BOOST_TEST(ai.allowsBuildingAt(BuildingType::Watchtower, pos));
}

// A chain of flags without buildings ending in a dead end is removed completely, the HQ flag stays.
BOOST_FIXTURE_TEST_CASE(RemovesDeadEndRoads, FixRoadWorld)
{
    beowulf::Beowulf ai(curPlayer, world, AI::Level::Hard);
    const MapPoint hqFlag = world.getNeighbour(hqPos, Direction::SouthEast);
    const MapPoint flag1 = hqFlag + MapPoint(3, 0);
    const MapPoint flag2 = flag1 + MapPoint(2, 0);
    world.SetFlag(flag1, curPlayer);
    world.SetFlag(flag2, curPlayer);
    world.BuildRoad(curPlayer, false, hqFlag, std::vector<Direction>(3, Direction::East));
    world.BuildRoad(curPlayer, false, flag1, std::vector<Direction>(2, Direction::East));
    BOOST_REQUIRE(world.getSpecObj<noFlag>(flag1)->getRoute(Direction::East));

    fixAndExecute(world, ai);

    BOOST_TEST(!world.getSpecObj<noFlag>(flag1));
    BOOST_TEST(!world.getSpecObj<noFlag>(flag2));
    BOOST_TEST_REQUIRE(world.getSpecObj<noFlag>(hqFlag));
    BOOST_TEST(!world.getSpecObj<noFlag>(hqFlag)->getRoute(Direction::East));
}

// Flags of buildings and roads connecting them are kept.
BOOST_FIXTURE_TEST_CASE(KeepsUsedRoads, FixRoadWorld)
{
    beowulf::Beowulf ai(curPlayer, world, AI::Level::Hard);
    const MapPoint hqFlag = world.getNeighbour(hqPos, Direction::SouthEast);
    const MapPoint flagPos = hqFlag + MapPoint(4, 0);
    BuildingFactory::createBuilding(world, BuildingType::Woodcutter, world.getNeighbour(flagPos, Direction::NorthWest),
                                    curPlayer, Nation::Romans);
    world.BuildRoad(curPlayer, false, hqFlag, std::vector<Direction>(4, Direction::East));

    fixAndExecute(world, ai);

    BOOST_TEST_REQUIRE(world.getSpecObj<noFlag>(flagPos));
    BOOST_TEST(world.getSpecObj<noFlag>(flagPos)->getRoute(Direction::West));
}

// Building sites and buildings without a road to a warehouse get connected.
BOOST_FIXTURE_TEST_CASE(ConnectsDisconnectedBuildings, FixRoadWorld)
{
    beowulf::Beowulf ai(curPlayer, world, AI::Level::Hard);
    const MapPoint hqFlag = world.getNeighbour(hqPos, Direction::SouthEast);
    const MapPoint sitePos = hqFlag + MapPoint(4, -2);
    const MapPoint bldPos = hqFlag + MapPoint(-4, 2);
    world.SetBuildingSite(BuildingType::Woodcutter, sitePos, curPlayer);
    BuildingFactory::createBuilding(world, BuildingType::Quarry, bldPos, curPlayer, Nation::Romans);
    const auto* siteFlag = world.getSpecObj<noFlag>(world.getNeighbour(sitePos, Direction::SouthEast));
    const auto* bldFlag = world.getSpecObj<noFlag>(world.getNeighbour(bldPos, Direction::SouthEast));
    BOOST_TEST_REQUIRE(siteFlag);
    BOOST_TEST_REQUIRE(bldFlag);
    BOOST_TEST_REQUIRE(!hasOtherRoadThanBuilding(*siteFlag));
    BOOST_TEST_REQUIRE(!hasOtherRoadThanBuilding(*bldFlag));

    fixAndExecute(world, ai);

    BOOST_TEST(world.getSpecObj<noBuildingSite>(sitePos));
    BOOST_TEST(hasOtherRoadThanBuilding(*siteFlag));
    BOOST_TEST(hasOtherRoadThanBuilding(*bldFlag));
    BOOST_TEST(ai.getAIInterface().findPathOnRoads(*siteFlag, *world.getSpecObj<noFlag>(hqFlag)));
    BOOST_TEST(ai.getAIInterface().findPathOnRoads(*bldFlag, *world.getSpecObj<noFlag>(hqFlag)));
}

// A building site that can't be connected is demolished, a finished building is kept.
BOOST_FIXTURE_TEST_CASE(DemolishesUnconnectableBuildingSite, FixRoadWorld)
{
    beowulf::Beowulf ai(curPlayer, world, AI::Level::Hard);
    const MapPoint hqFlag = world.getNeighbour(hqPos, Direction::SouthEast);
    const MapPoint sitePos = hqFlag + MapPoint(4, -2);
    const MapPoint bldPos = hqFlag + MapPoint(-4, 2);
    world.SetBuildingSite(BuildingType::Woodcutter, sitePos, curPlayer);
    BuildingFactory::createBuilding(world, BuildingType::Quarry, bldPos, curPlayer, Nation::Romans);
    for(const MapPoint& pos : {sitePos, bldPos})
    {
        const MapPoint flagPt = world.getNeighbour(pos, Direction::SouthEast);
        for(const auto dir : helpers::EnumRange<Direction>{})
        {
            const MapPoint pt = world.getNeighbour(flagPt, dir);
            if(dir != Direction::NorthWest && world.getNode(pt).obj == nullptr)
                world.setNO(pt, new noGranite(GraniteType::One, 5));
        }
    }

    fixAndExecute(world, ai);

    BOOST_TEST(!world.getSpecObj<noBuildingSite>(sitePos));
    BOOST_TEST(!world.getSpecObj<noFlag>(world.getNeighbour(sitePos, Direction::SouthEast)));
    BOOST_TEST(world.getSpecObj<noBuilding>(bldPos));
}

BOOST_AUTO_TEST_SUITE_END()

//-----------------------------------------------------------------------------

namespace {
/// A building site's flag always has a route to the building itself (Direction::NorthWest, set up
/// by noBaseBuilding's constructor). Any *other* route means Beowulf successfully connected the site
/// to the road network (see Beowulf::TryConnectPendingBuildingSite).
void writeU32(boost::nowide::ofstream& os, uint32_t v)
{
    const std::array<char, 4> bytes = {static_cast<char>(v & 0xFF), static_cast<char>((v >> 8) & 0xFF),
                                       static_cast<char>((v >> 16) & 0xFF), static_cast<char>((v >> 24) & 0xFF)};
    os.write(bytes.data(), bytes.size());
}

/// Writes a single-layer BuildOrderModel (".bin", see BuildOrderModel::Load) that ignores its input
/// and always scores 'type' highest and noOp lowest, i.e. always builds 'type'.
boost::filesystem::path writeAlwaysBuildModel(size_t globalDim, BuildingType type)
{
    const unsigned numOut = beowulf::BuildOrderNoOpIndex + 1;
    const boost::filesystem::path file =
      boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("bwbo-%%%%-%%%%.bin");
    boost::nowide::ofstream os(file.string(), std::ios::binary);
    os.write("BWBO", 4);
    for(const uint32_t v : {1u, static_cast<uint32_t>(globalDim), numOut, 1u, static_cast<uint32_t>(globalDim), numOut})
        writeU32(os, v); // version, global_dim, num_building_types, num_layers, layer0 in/out
    const std::vector<float> weights(numOut * globalDim, 0.f);
    std::vector<float> bias(numOut, 0.f);
    bias[rttr::enumCast(type)] = 10.f;
    bias[beowulf::BuildOrderNoOpIndex] = -10.f;
    os.write(reinterpret_cast<const char*>(weights.data()),
             static_cast<std::streamsize>(weights.size() * sizeof(float)));
    os.write(reinterpret_cast<const char*>(bias.data()), static_cast<std::streamsize>(bias.size() * sizeof(float)));
    return file;
}

bool isConnectedToRoadNetwork(const noBuildingSite& site)
{
    const noFlag* flag = site.getFlag();
    for(const auto dir : helpers::EnumRange<Direction>{})
    {
        if(dir != Direction::NorthWest && flag->getRoute(dir))
            return true;
    }
    return false;
}
} // namespace

BOOST_AUTO_TEST_SUITE(BeowulfAgent)

using BiggerWorldWithGCExecution = WorldWithGCExecution<1, 24, 22>;

namespace {
/// Runs the AI like the game loop does (the commands of one NWF are executed after it) for at most maxGF
/// GFs or until done() returns true.
template<class T_Done>
void runAI(WorldWithGCExecution<1, 24, 22>& fixture, AIPlayer& ai, unsigned maxGF, T_Done done)
{
    for(unsigned gf = 0; gf < maxGF && !done();)
    {
        std::vector<gc::GameCommandPtr> aiGcs = ai.fetchGameCommands();
        for(unsigned i = 0; i < 5; i++, gf++)
        {
            fixture.em.executeNextGF();
            ai.runGF(fixture.em.getCurrentGF(), i == 0);
        }
        for(gc::GameCommandPtr& gc : aiGcs)
            gc->execute(fixture.world, fixture.curPlayer);
    }
}

/// A Beowulf whose BuildOrderModel always wants `wanted` (synthetic model: these tests check the wiring,
/// not the trained model, whose decisions on a tiny synthetic world are arbitrary).
std::unique_ptr<beowulf::Beowulf> createAlwaysBuild(WorldWithGCExecution<1, 24, 22>& fixture, BuildingType wanted)
{
    auto ai = std::make_unique<beowulf::Beowulf>(fixture.curPlayer, fixture.world, AI::Level::Hard);
    BOOST_REQUIRE(ai->setUnifiedConstruction(false));
    const boost::filesystem::path modelFile = writeAlwaysBuildModel(
      beowulf::GameObserver(fixture.world, fixture.curPlayer, 0).observeBuildOrder().global.size(), wanted);
    BOOST_TEST_REQUIRE(ai->loadBuildOrderModel(modelFile));
    boost::filesystem::remove(modelFile);
    return ai;
}

std::multiset<BuildingType> siteTypes(const GameWorld& world, unsigned char player)
{
    std::multiset<BuildingType> types;
    for(const noBuildingSite* site : world.getPlayer(player).getBuildingRegister().getBuildingSites())
        types.insert(site->getBuildingType());
    return types;
}

void placeTrees(GameWorld& world, const MapPoint& center)
{
    for(const MapPoint& pt : world.getPointsInRadius(center, 2))
    {
        if(!world.getNode(pt).obj)
            world.setNO(pt, new noTree(pt, 0, 3));
    }
    world.initAfterLoad();
}
} // namespace

// The factory creates Beowulf for AI::Type::Beowulf, on top of AIJH.
BOOST_FIXTURE_TEST_CASE(FactoryCreatesBeowulf, BiggerWorldWithGCExecution)
{
    auto ai = AIFactory::create(AI::Info(AI::Type::Beowulf, AI::Level::Hard), curPlayer, world);
    auto* bundled = dynamic_cast<beowulf::Beowulf*>(ai.get());
    BOOST_REQUIRE(bundled);
    BOOST_TEST(bundled->getGarrisonStats() != nullptr);
    auto training =
      AIFactory::create(AI::Info(AI::Type::Beowulf, AI::Level::Hard), curPlayer, world, AIFactory::Profile::Training);
    BOOST_TEST(static_cast<beowulf::Beowulf*>(training.get())->getGarrisonStats() == nullptr);
    BOOST_TEST(dynamic_cast<AIJH::AIPlayerJH*>(ai.get()));
}

// Without a usable BuildOrderModel, Beowulf decides what to build by AIJH's rules (and still builds).
BOOST_FIXTURE_TEST_CASE(WithoutBuildOrderModelUsesAIJHRules, BiggerWorldWithGCExecution)
{
    placeTrees(world, hqPos + MapPoint(4, 0));
    beowulf::Beowulf ai(curPlayer, world, AI::Level::Hard);
    // load() resets the "loaded" state first, even on failure.
    BOOST_REQUIRE(!ai.loadBuildOrderModel("/does/not/exist.bin"));
    BOOST_TEST(!ai.usesBuildOrderModel());
    const auto& sites = world.getPlayer(curPlayer).getBuildingRegister().getBuildingSites();
    runAI(*this, ai, 2000, [&] { return !sites.empty(); });
    BOOST_TEST(!sites.empty());
}

// With the model, Beowulf builds only what the model decided (a decision grants the top-ranked type and,
// while the build draws succeed, the next ones; with this synthetic model the woodcutter is always first)
// -- AIJH alone would choose its own types -- and AIJH's infrastructure connects the sites.
BOOST_FIXTURE_TEST_CASE(BuildsWhatTheModelWantsAndConnectsIt, BiggerWorldWithGCExecution)
{
    placeTrees(world, hqPos + MapPoint(4, 0));
    auto ai = createAlwaysBuild(*this, BuildingType::Woodcutter);
    const auto& sites = world.getPlayer(curPlayer).getBuildingRegister().getBuildingSites();
    runAI(*this, *ai, 4000, [&] { return sites.size() >= 2; });
    BOOST_REQUIRE(sites.size() >= 2u);
    for(const BuildingType type : siteTypes(world, curPlayer))
        BOOST_TEST(ai->getBuildOrder().granted()[type] > 0u);
    BOOST_TEST(ai->getBuildOrder().spent()[BuildingType::Woodcutter] >= 1u);

    // Give AIJH's connect jobs time to build the roads of the sites placed so far.
    const std::vector<MapPoint> placed = [&] {
        std::vector<MapPoint> pts;
        for(const noBuildingSite* site : sites)
            pts.push_back(site->getPos());
        return pts;
    }();
    runAI(*this, *ai, 1000, [] { return false; });
    for(const MapPoint& pt : placed)
    {
        const auto* site = world.getSpecObj<noBuildingSite>(pt);
        if(site) // may already be finished
            BOOST_TEST(isConnectedToRoadNetwork(*site));
    }
}

// ExpansionGuard: without a finished military building a model that only wants watchtowers gets a
// barracks instead of any watchtower.
BOOST_FIXTURE_TEST_CASE(ExpansionGuardForcesCheapMilitaryFirst, BiggerWorldWithGCExecution)
{
    auto* hq = world.getPlayer(curPlayer).getHQ();
    hq->setRealReserve(0, 0);
    PeopleCounts recruit{};
    recruit[Job::Private] = 1;
    hq->addToInventory(recruit, true);
    auto ai = createAlwaysBuild(*this, BuildingType::Watchtower);
    ai->setExpansionGuardEnabled(true);
    // Short enough for the barracks not to be finished (which would end the guard).
    runAI(*this, *ai, 600, [&] { return !siteTypes(world, curPlayer).empty(); });
    const auto types = siteTypes(world, curPlayer);
    BOOST_TEST(types.count(BuildingType::Barracks) >= 1u);
    BOOST_TEST(types.count(BuildingType::Watchtower) == 0u);
    BOOST_TEST(types.count(BuildingType::Fortress) == 0u);
}

BOOST_FIXTURE_TEST_CASE(ExpansionGuardCanBeDisabled, BiggerWorldWithGCExecution)
{
    auto* hq = world.getPlayer(curPlayer).getHQ();
    hq->setRealReserve(0, 0);
    PeopleCounts recruit{};
    recruit[Job::Private] = 1;
    hq->addToInventory(recruit, true);
    auto ai = createAlwaysBuild(*this, BuildingType::Watchtower);
    ai->setExpansionGuardEnabled(false);
    ai->unloadSupplyModel(); // its expansion phase masks watchtowers too
    runAI(*this, *ai, 4000, [&] { return !siteTypes(world, curPlayer).empty(); });
    const auto types = siteTypes(world, curPlayer);
    BOOST_TEST(types.count(BuildingType::Barracks) == 0u);
    BOOST_TEST(types.count(BuildingType::Watchtower) >= 1u);
}

BOOST_FIXTURE_TEST_CASE(OneConstructionDecisionByDefault, BiggerWorldWithGCExecution)
{
    using Agent = beowulf::Beowulf;
    using Kind = beowulf::DecisionRecord::Kind;
    Agent ai(curPlayer, world, AI::Level::Hard);
    BOOST_REQUIRE(ai.usesUnifiedConstruction());
    BOOST_CHECK(!ai.getSupply().isLoaded());
    BOOST_CHECK(!ai.loadSupplyModel(Agent::getDefaultSupplyModelPath()));
    unsigned decisions = 0;
    ai.setTrainingMode(false, [&](beowulf::DecisionRecord&& record) {
        BOOST_CHECK(record.kind != Kind::Supply);
        if(record.kind != Kind::BuildOrder)
            return;
        ++decisions;
        BOOST_TEST(record.gf == decisions * beowulf::BuildOrderDecisionIntervalGf);
        BOOST_REQUIRE_EQUAL(record.actionMask.size(), beowulf::BuildOrderNoOpIndex + 1);
        BOOST_TEST(record.actionMask.back() == 1.f);
        BOOST_REQUIRE(record.action >= 0);
        BOOST_TEST(record.actionMask.at(record.action) == 1.f);
    });
    runAI(*this, ai, 500, [] { return false; });
    BOOST_TEST(decisions == 10u);
}

BOOST_FIXTURE_TEST_CASE(SplitConstructionIsOptIn, BiggerWorldWithGCExecution)
{
    beowulf::Beowulf ai(curPlayer, world, AI::Level::Hard);
    BOOST_REQUIRE(ai.setUnifiedConstruction(false));
    BOOST_CHECK(!ai.usesUnifiedConstruction());
    BOOST_CHECK(ai.getSupply().isLoaded());
    BOOST_REQUIRE(ai.setUnifiedConstruction(true));
    BOOST_CHECK(ai.usesUnifiedConstruction());
    BOOST_CHECK(!ai.getSupply().isLoaded());
}

// The legacy supply decision replaces the ExpansionGuard: before the first military building it may only
// choose a cheap one (or nothing), and watchtowers/fortresses stay masked. (Whether it builds one in this
// artificial world is up to the model: supply v4 waits here, in real games it follows the guard's rule in
// 98 % of these decisions.)
BOOST_FIXTURE_TEST_CASE(SupplyModelMasksExpensiveMilitaryFirst, BiggerWorldWithGCExecution)
{
    auto ai = createAlwaysBuild(*this, BuildingType::Watchtower);
    BOOST_TEST_REQUIRE(ai->getSupply().isLoaded());
    std::vector<int> actions;
    ai->setTrainingMode(false, [&](beowulf::DecisionRecord&& record) {
        if(record.kind == beowulf::DecisionRecord::Kind::Supply)
            actions.push_back(record.action);
    });
    runAI(*this, *ai, 2000, [] { return false; });
    BOOST_TEST(!actions.empty());
    for(const int action : actions)
    {
        BOOST_TEST_INFO("supply action " << action);
        BOOST_TEST((action == static_cast<int>(beowulf::BuildOrderNoOpIndex)
                    || action == static_cast<int>(BuildingType::Barracks)
                    || action == static_cast<int>(BuildingType::Guardhouse)));
    }
    const auto types = siteTypes(world, curPlayer);
    BOOST_TEST(types.count(BuildingType::Watchtower) == 0u);
    BOOST_TEST(types.count(BuildingType::Fortress) == 0u);
}

// Economy settings come from AIJH (adjustSettings): no frontier -> weak soldiers first, 3 = 5.
BOOST_FIXTURE_TEST_CASE(UsesAIJHEconomySettings, BiggerWorldWithGCExecution)
{
    const GamePlayer& player = world.getPlayer(curPlayer);
    BOOST_TEST_REQUIRE(player.getMilitarySetting(1) == 3u);
    auto ai = createAlwaysBuild(*this, BuildingType::Woodcutter);
    runAI(*this, *ai, 400, [] { return false; });
    BOOST_TEST(player.getMilitarySetting(1) == 0u);
    BOOST_TEST(player.getMilitarySetting(3) == 5u);
}

// SupplyGuard rule: AIJH-like minimums, gated by game time, beer chain first.
BOOST_AUTO_TEST_CASE(SupplyGuardMissingTypes)
{
    using beowulf::SupplyGuard;
    using Types = std::vector<BuildingType>;
    BuildingCount counts{};
    BOOST_TEST(SupplyGuard::getMissing(counts, SupplyGuard::MinesFromGf - 1).empty());
    BOOST_TEST((SupplyGuard::getMissing(counts, SupplyGuard::MinesFromGf)
                == Types{BuildingType::Farm, BuildingType::CoalMine, BuildingType::IronMine}));
    // Sites count too; no brewery without a farm, the well comes first then.
    counts.buildingSites[BuildingType::Farm] = 1;
    counts.buildings[BuildingType::CoalMine] = 1;
    counts.buildings[BuildingType::IronMine] = 1;
    BOOST_TEST((SupplyGuard::getMissing(counts, SupplyGuard::BeerFromGf).front() == BuildingType::Brewery));
    counts.buildingSites[BuildingType::Farm] = 0;
    BOOST_TEST((SupplyGuard::getMissing(counts, SupplyGuard::BeerFromGf).front() == BuildingType::Well));
    // Everything there: nothing missing.
    for(const BuildingType bt : {BuildingType::Brewery, BuildingType::Ironsmelter, BuildingType::Armory,
                                 BuildingType::Mill, BuildingType::Bakery, BuildingType::GoldMine, BuildingType::Mint})
        counts.buildings[bt] = 1;
    counts.buildings[BuildingType::Well] = 2;
    counts.buildings[BuildingType::Farm] = 3;
    BOOST_TEST(
      (SupplyGuard::getMissing(counts, SupplyGuard::BeerFromGf) == Types{BuildingType::CoalMine})); // for iron + gold
    counts.buildings[BuildingType::CoalMine] = 2;
    BOOST_TEST(SupplyGuard::getMissing(counts, SupplyGuard::BeerFromGf).empty());
}

// SupplyGuard only acts after the first military building and retries each type only after
// RetryIntervalGf, so an unplaceable type doesn't block the others.
BOOST_FIXTURE_TEST_CASE(SupplyGuardForcing, BiggerWorldWithGCExecution)
{
    std::vector<gc::GameCommandPtr> gcs;
    const AIInterface aii(world, gcs, curPlayer);
    beowulf::SupplyGuard guard;
    const unsigned gf = beowulf::SupplyGuard::BeerFromGf;
    BOOST_TEST(!guard.getForcedBuilding(aii, gf));

    const MapPoint milPt = hqPos + MapPoint(4, 4);
    BOOST_TEST_REQUIRE(
      BuildingFactory::createBuilding(world, BuildingType::Barracks, milPt, curPlayer, Nation::Romans));
    const auto forced = guard.getForcedBuilding(aii, gf);
    BOOST_TEST_REQUIRE(forced.has_value());
    BOOST_TEST((*forced == BuildingType::Well));
    guard.noteAttempt(*forced, gf);
    BOOST_TEST((*guard.getForcedBuilding(aii, gf + 1) == BuildingType::Farm));
    BOOST_TEST((*guard.getForcedBuilding(aii, gf + beowulf::SupplyGuard::RetryIntervalGf) == BuildingType::Well));
}

// EconomyManager and DeconstructionPlanner are Beowulf's former rule-based settings/demolition (ports of
// AIJH), now only used by s25py's PpoPlayer.
namespace {
void runEconomyManager(WorldWithGCExecution<1, 24, 22>& fixture, unsigned numGFs)
{
    std::vector<gc::GameCommandPtr> gcs;
    AIInterface aii(fixture.world, gcs, fixture.curPlayer);
    beowulf::EconomyManager economy(aii);
    for(unsigned gf = 0; gf < numGFs; ++gf)
    {
        fixture.em.executeNextGF();
        economy.runGF(fixture.em.getCurrentGF());
        for(gc::GameCommandPtr& gc : gcs)
            gc->execute(fixture.world, fixture.curPlayer);
        gcs.clear();
    }
}
} // namespace

// Within its adjust interval: no frontier -> weak soldiers first (1 = 0), 3 = 5 (the defaults are 3 and 3).
BOOST_FIXTURE_TEST_CASE(EconomyManagerAdjustsMilitarySettings, BiggerWorldWithGCExecution)
{
    const GamePlayer& player = world.getPlayer(curPlayer);
    BOOST_TEST_REQUIRE(player.getMilitarySetting(1) == 3u);
    BOOST_TEST_REQUIRE(player.getMilitarySetting(3) == 3u);
    runEconomyManager(*this, 400);
    BOOST_TEST(player.getMilitarySetting(1) == 0u);
    BOOST_TEST(player.getMilitarySetting(3) == 5u);
    BOOST_TEST(player.getMilitarySetting(7) == 8u);
}

namespace {
/// Creates a woodcutter whose flag is connected to the HQ flag by a straight road to the east and
/// returns the woodcutter's position.
MapPoint createConnectedWoodcutter(GameWorld& world, unsigned char player, const MapPoint& hqPos)
{
    const MapPoint hqFlag = world.getNeighbour(hqPos, Direction::SouthEast);
    const MapPoint flagPos = hqFlag + MapPoint(4, 0);
    const MapPoint bldPos = world.getNeighbour(flagPos, Direction::NorthWest);
    BuildingFactory::createBuilding(world, BuildingType::Woodcutter, bldPos, player, Nation::Romans);
    world.BuildRoad(player, false, hqFlag, std::vector<Direction>(4, Direction::East));
    BOOST_REQUIRE(world.getSpecObj<noFlag>(flagPos)->getRoute(Direction::West));
    return bldPos;
}

void demolishNoResources(GameWorld& world, unsigned char player, const MapPoint& pos, BuildingType type)
{
    std::vector<gc::GameCommandPtr> gcs;
    AIInterface aii(world, gcs, player);
    beowulf::DeconstructionPlanner planner(aii);
    planner.onNoMoreResources(pos, type);
    for(gc::GameCommandPtr& gc : gcs)
        gc->execute(world, player);
}
} // namespace

// A building without resources whose flag is a dead end is removed together with its flag/road.
BOOST_FIXTURE_TEST_CASE(NoResourcesDemolishesBuildingAndDeadEndFlag, BiggerWorldWithGCExecution)
{
    const MapPoint bldPos = createConnectedWoodcutter(world, curPlayer, hqPos);
    const MapPoint flagPos = world.getNeighbour(bldPos, Direction::SouthEast);
    demolishNoResources(world, curPlayer, bldPos, BuildingType::Woodcutter);
    BOOST_TEST(!world.getSpecObj<noBuilding>(bldPos));
    BOOST_TEST(!world.getSpecObj<noFlag>(flagPos));
}

// If the flag is still part of the road network (more than one other road), only the building goes.
BOOST_FIXTURE_TEST_CASE(NoResourcesKeepsFlagOfThroughRoad, BiggerWorldWithGCExecution)
{
    const MapPoint bldPos = createConnectedWoodcutter(world, curPlayer, hqPos);
    const MapPoint flagPos = world.getNeighbour(bldPos, Direction::SouthEast);
    world.BuildRoad(curPlayer, false, flagPos, std::vector<Direction>(2, Direction::East));
    demolishNoResources(world, curPlayer, bldPos, BuildingType::Woodcutter);
    BOOST_TEST(!world.getSpecObj<noBuilding>(bldPos));
    BOOST_TEST(world.getSpecObj<noFlag>(flagPos));
}

// Woodcutters close to a forester are kept, since the forester will replant (same rule as AIJH).
BOOST_FIXTURE_TEST_CASE(NoResourcesKeepsWoodcutterNearForester, BiggerWorldWithGCExecution)
{
    const MapPoint bldPos = createConnectedWoodcutter(world, curPlayer, hqPos);
    BuildingFactory::createBuilding(world, BuildingType::Forester, bldPos + MapPoint(0, 4), curPlayer, Nation::Romans);
    demolishNoResources(world, curPlayer, bldPos, BuildingType::Woodcutter);
    BOOST_TEST(world.getSpecObj<noBuilding>(bldPos));
}

namespace {
using AttackWorld = WorldWithGCExecution<2, 20, 12>;

nobMilitary& addWatchtower(AttackWorld& fixture, unsigned player, MapPoint pos, unsigned numSoldiers, Job soldierJob)
{
    BOOST_TEST_REQUIRE((fixture.world.getBQ(pos, player) == BuildingQuality::Castle));
    auto* bld = static_cast<nobMilitary*>(
      BuildingFactory::createBuilding(fixture.world, BuildingType::Watchtower, pos, player, Nation::Romans));
    BOOST_TEST_REQUIRE(bld);
    for(unsigned i = 0; i < numSoldiers; i++)
    {
        auto& soldier = fixture.world.addFigure(
          pos, std::make_unique<nofPassiveSoldier>(pos, player, bld, bld, getSoldierRank(soldierJob)));
        fixture.world.getPlayer(player).increaseInventoryJob(soldier.getJobType(), 1);
        soldier.walkToGoal();
    }
    BOOST_TEST_REQUIRE(bld->getNumTroops() == numSoldiers);
    return *bld;
}
} // namespace

BOOST_FIXTURE_TEST_CASE(CampaignCoinsRequirePromotableTroops, AttackWorld)
{
    struct CoinAI : beowulf::Beowulf
    {
        using Beowulf::Beowulf;
        using Beowulf::wantsAdditionalCoins;
    };
    CoinAI ai(0, world, AI::Level::Hard);
    const auto pos = world.makeMapPoint(world.getPlayer(0).getHQPos() + Position(0, 6));
    const auto& tower = addWatchtower(*this, 0, pos, 2, Job::Private);
    BOOST_TEST(!ai.wantsAdditionalCoins(tower));
    ai.setCoinWeights({-1, 0, 1, 0, 0, 0, 0, 0});
    BOOST_TEST(!ai.wantsAdditionalCoins(tower)); // two privates, one distinct rank
    ai.setCoinWeights({-1, 0, 0, 1, 0, 0, 0, 0});
    BOOST_TEST(ai.wantsAdditionalCoins(tower));
    const auto other = world.makeMapPoint(world.getPlayer(1).getHQPos() + Position(0, 6));
    const auto& generals = addWatchtower(*this, 1, other, 2, Job::General);
    ai.setCoinWeights({10, 0, 0, 0, 0, 0, 0, 0});
    BOOST_TEST(!ai.wantsAdditionalCoins(generals));
}

BOOST_FIXTURE_TEST_CASE(CampaignMarginDependsOnAttackerRank, AttackWorld)
{
    struct CampaignAI : beowulf::Beowulf
    {
        using Beowulf::Beowulf;
        using Beowulf::isAttackWorthwhile;
    };
    CampaignAI ai(0, world, AI::Level::Hard);
    const auto pos = world.makeMapPoint(world.getPlayer(1).getHQPos() + Position(0, 6));
    const auto& enemy = addWatchtower(*this, 1, pos, 1, Job::Private);
    CampaignAI::RecruitmentWeights w{};
    w[15] = 80;
    ai.setRecruitmentWeights(w);
    BOOST_TEST(ai.isAttackWorthwhile(enemy, 1, 4));
    w[17] = 100;
    ai.setRecruitmentWeights(w);
    BOOST_TEST(!ai.isAttackWorthwhile(enemy, 1, 4));
    BOOST_TEST(ai.isAttackWorthwhile(enemy, 1, 5));
    BOOST_TEST(ai.isAttackWorthwhile(enemy, 2, 6));
    BOOST_TEST(!ai.isAttackWorthwhile(enemy, 1, 3));
}

BOOST_AUTO_TEST_CASE(FrontScoresAndFeasibility)
{
    using F = beowulf::FrontPolicy;
    F policy;
    F::Features x{10, 10, -5, 0, 0, 0, 8, 0, 0};
    std::array<bool, F::Count> allowed{true, true, true, true};
    BOOST_CHECK(policy.choose(x, allowed) == F::Wait);
    policy.weights[F::Attack][3] = 4;
    policy.weights[F::Reinforce][0] = 1;
    policy.weights[F::Catapult][2] = -3;
    BOOST_CHECK(policy.choose(x, allowed) == F::Catapult);
    allowed[F::Catapult] = false;
    BOOST_CHECK(policy.choose(x, allowed) == F::Reinforce);
    x[3] = 6;
    BOOST_CHECK(policy.choose(x, allowed) == F::Attack);
    allowed[F::Attack] = false;
    allowed[F::Reinforce] = false;
    BOOST_CHECK(policy.choose(x, allowed) == F::Wait);
}

BOOST_FIXTURE_TEST_CASE(FrontValueRewardsVisibleEconomy, AttackWorld)
{
    using F = beowulf::FrontPolicy;
    this->ChangeMilitary(MILITARY_SETTINGS_SCALE);
    const auto own = world.makeMapPoint(world.getPlayer(0).getHQPos() + Position(0, 6));
    const auto enemy = world.makeMapPoint(world.getPlayer(1).getHQPos() + Position(0, 6));
    addWatchtower(*this, 0, own, 6, Job::General);
    addWatchtower(*this, 1, enemy, 1, Job::Private);
    world.makeVisibleAroundPoint(enemy, 1, 0);
    F policy;
    policy.useValue = true;
    policy.valueWeights[8] = -100; // Ignore the enemy HQ.
    policy.valueWeights[12] = 1;
    beowulf::Beowulf ai(0, world, AI::Level::Hard);
    auto decide = [&] {
        static_cast<AIJH::AIPlayerJH&>(ai).tryToAttack();
        return ai.fetchGameCommands();
    };
    ai.setFrontPolicy(policy);
    BOOST_CHECK(decide().empty());
    BOOST_TEST(ai.getFrontStats()->declined == 1u);
    const auto armory = world.makeMapPoint(enemy + Position(3, 0));
    BuildingFactory::createBuilding(world, BuildingType::Armory, armory, 1, Nation::Romans);
    world.makeVisibleAroundPoint(armory, 1, 0);
    BOOST_CHECK(decide().empty()); // Still inside the waiting period.
    ai.setFrontPolicy(policy);
    BOOST_REQUIRE_EQUAL(decide().size(), 1u);
    BOOST_TEST(ai.getFrontStats()->valuable == 1u);
    // BWFR4 ignores the hand-written schedule. Only the matching visible type earns a bonus.
    policy.valueWeights[12] = 0;
    policy.valueWeights[F::legacySize + static_cast<unsigned>(BuildingType::Mint)] = 2;
    ai.setFrontPolicy(policy);
    BOOST_CHECK(decide().empty());
    policy.valueWeights[F::legacySize + static_cast<unsigned>(BuildingType::Armory)] = 1;
    ai.setFrontPolicy(policy);
    BOOST_CHECK_EQUAL(decide().size(), 1u);
    policy.useRisk = true;
    policy.riskLimit = 0;
    ai.setFrontPolicy(policy);
    BOOST_CHECK(decide().empty()); // Even a valuable target cannot override the risk limit.
}

BOOST_AUTO_TEST_CASE(JointFrontMasksUnavailableActions)
{
    using F = beowulf::FrontPolicy;
    F policy;
    F::JointFeatures x{1};
    unsigned mask = 1u << F::Pause;
    for(auto a : {F::Full, F::Partial, F::Transfer, F::Build})
        policy.jointWeights[a][0] = 1 + a;
    BOOST_CHECK(policy.chooseJoint(x, mask) == F::Pause);
    for(auto a : {F::Full, F::Partial, F::Transfer, F::Build})
    {
        mask |= 1u << a;
        BOOST_CHECK(policy.chooseJoint(x, mask) == a);
    }
    policy.jointWeights[F::Pause][0] = 4;
    BOOST_CHECK(policy.chooseJoint(x, mask) == F::Pause);
}

BOOST_AUTO_TEST_CASE(EndgameBudgetAndPlacement)
{
    using F = beowulf::FrontPolicy;
    F policy;
    BOOST_TEST(!policy.scarce(0, 0, 0, false));
    policy.shortage = 12;
    BOOST_TEST(policy.scarce(8, 99, 4, false));
    BOOST_TEST(policy.scarce(99, 8, 4, false));
    BOOST_TEST(!policy.scarce(8, 99, 5, false));
    BOOST_TEST(policy.scarce(8, 99, 5, true));
    BOOST_TEST(!policy.scarce(18, 99, 0, true));
    F::JointFeatures x{};
    BOOST_TEST(policy.chooseJoint(x, 1u << F::Pause, 0, 18000) == F::Pause);
    BOOST_TEST(policy.chooseJoint(x, 1u << F::Build, 0, 18000) == F::Build);
    BOOST_TEST(policy.advantage(x, F::Build, 0, 18000) == 18000);
}

BOOST_AUTO_TEST_CASE(ExpansionWeightsShortagesAndOrdersBeforeExhaustion)
{
    beowulf::FrontPolicy policy;
    BOOST_TEST(!policy.wantsReplacement(0));
    policy.replacementReserve = 8;
    BOOST_TEST(!policy.wantsReplacement(9));
    BOOST_TEST(policy.wantsReplacement(8));
    BOOST_TEST(policy.wantsReplacement(0));
    BOOST_TEST(policy.depositValue(6, 25, true) == 12u);
    BOOST_TEST(policy.depositValue(6, 25, false) == 6u);
    BOOST_TEST(policy.depositValue(6, 40, true) == 6u);
    BOOST_TEST(policy.depositValue(6, 19, false) == 12u);
    BOOST_TEST(policy.depositValue(0, 0, true) == 0u);
}

BOOST_AUTO_TEST_CASE(JointBudgetProtectsScarcePairs)
{
    beowulf::FrontPolicy policy;
    policy.pairReserve = 24;
    policy.protectCoal = true;
    BOOST_TEST(!policy.budget(25, 30, 5, 5, false).pauseIron);
    BOOST_TEST(!policy.budget(0, 10, 5, 5, false).pauseIron);
    BOOST_TEST(!policy.budget(10, 0, 5, 5, false).pauseMint);
    BOOST_TEST(policy.budget(10, 30, 1, 1, false).pauseIron);
    BOOST_TEST(policy.budget(30, 10, 1, 1, false).pauseIron);
    BOOST_TEST(!policy.budget(30, 10, 1, 1, false).pauseMint);
    BOOST_TEST(policy.budget(10, 30, 1, 1, false).pauseMint);
    BOOST_TEST(!policy.budget(10, 30, 1, 1, true).pauseIron);
    BOOST_TEST(!policy.budget(10, 30, 0, 0, false).pauseIron);
    BOOST_TEST(!policy.budget(17, 30, 1, 1, false).pauseIron);
    BOOST_TEST(!policy.budget(10, 30, 0, 0, false).pace);
    policy.reservePeriods = 36;
    BOOST_TEST(policy.budget(10, 30, 0, 0, false).pace);
    BOOST_TEST(!policy.budget(30, 30, 0, 0, false).pace);
    policy.protectCoal = false;
    BOOST_TEST(!policy.budget(10, 30, 1, 1, false).pauseMint);
}

BOOST_AUTO_TEST_CASE(ReserveBudgetUsesCeilingAndReopens)
{
    using F = beowulf::FrontPolicy;
    BOOST_TEST(!F::pauseExtraction(0, 10, 5));
    BOOST_TEST(!F::pauseExtraction(100, 25, 0));
    BOOST_TEST(!F::pauseExtraction(51, 5, 10));
    BOOST_TEST(F::pauseExtraction(51, 6, 10));
    BOOST_TEST(!F::pauseExtraction(51, 6, 5));
    BOOST_TEST(!F::pauseExtraction(1, 0, 36));
    BOOST_TEST(F::pauseExtraction(1, 1, 36));
}

BOOST_AUTO_TEST_CASE(FrontFinishRequiresLeadAndStagnation)
{
    using F = beowulf::FrontPolicy;
    BOOST_TEST(F::stalled(200, 100, 100, true));
    BOOST_TEST(F::stalled(200, 120, 100, true));
    BOOST_TEST(!F::stalled(100, 100, 100, true));
    BOOST_TEST(!F::stalled(200, 99, 100, true));
    BOOST_TEST(!F::stalled(200, 100, 100, false));
    BOOST_TEST(!F::stalled(200, 0, 0, true));

    F policy;
    F::JointFeatures x{1};
    policy.jointWeights[F::Pause][0] = 100;
    const unsigned mask = (1u << F::Pause) | (1u << F::Full);
    BOOST_CHECK(policy.chooseJoint(x, mask) == F::Pause);
    BOOST_CHECK(policy.chooseJoint(x, mask, 100) == F::Pause);
    BOOST_CHECK(policy.chooseJoint(x, mask, 101) == F::Full);
    BOOST_CHECK(policy.chooseJoint(x, 1u << F::Pause, 101) == F::Pause);
    BOOST_TEST(policy.advantage(x, F::Full, 101) == 1);
    BOOST_TEST(policy.advantage(x, F::Partial, 101) == 1);
    BOOST_TEST(policy.advantage(x, F::Build, 101) == -100);
}

BOOST_AUTO_TEST_CASE(FrontConstructionKeepsLegacyDimensions)
{
    using F = beowulf::FrontPolicy;
    F policy;
    BOOST_TEST(policy.inputSize() == 66u);
    policy.useEconomy = true;
    BOOST_TEST(policy.inputSize() == 76u);
    policy.useConstruction = true;
    BOOST_TEST(policy.inputSize() == 84u);
    F::JointFeatures x{1};
    policy.jointWeights[F::Full][0] = 2;
    policy.jointWeights[F::Build][F::economySize] = 1;
    const unsigned mask = (1u << F::Full) | (1u << F::Pause);
    BOOST_CHECK(policy.chooseJoint(x, mask | (1u << F::Build)) == F::Full);
    x[F::economySize] = 5;
    BOOST_CHECK(policy.chooseJoint(x, mask) == F::Full);
    BOOST_CHECK(policy.chooseJoint(x, mask | (1u << F::Build)) == F::Build);
}

BOOST_FIXTURE_TEST_CASE(MultiFrontCanSwitchTarget, AttackWorld)
{
    using F = beowulf::FrontPolicy;
    this->ChangeMilitary(MILITARY_SETTINGS_SCALE);
    const auto own = world.makeMapPoint(world.getPlayer(0).getHQPos() + Position(0, 6));
    const auto enemy = world.makeMapPoint(world.getPlayer(1).getHQPos() + Position(0, 6));
    addWatchtower(*this, 0, own, 6, Job::General);
    addWatchtower(*this, 1, enemy, 1, Job::Private);
    MapPoint other = MapPoint::invalid();
    for(const auto pt : world.getPointsInRadius(enemy, 6))
    {
        if(world.getBQ(pt, 1) == BuildingQuality::Castle && world.calcDistance(pt, own) <= 10)
        {
            other = pt;
            break;
        }
    }
    BOOST_REQUIRE(other.isValid());
    addWatchtower(*this, 1, other, 2, Job::Private);
    world.makeVisibleAroundPoint(enemy, 1, 0);
    world.makeVisibleAroundPoint(other, 1, 0);
    beowulf::Beowulf ai(0, world, AI::Level::Hard);
    F policy;
    policy.unified = policy.multiTarget = policy.sampleMultipleOnly = true;
    unsigned sampled = 0;
    ai.setFrontTrials([&](unsigned, MapPoint, const std::vector<int>&, unsigned) noexcept {
        ++sampled;
        return 0;
    });
    // Prefer the smaller strength margin. Equal shifts of every score must cancel.
    for(auto& row : policy.jointWeights)
        row[2] = 100;
    policy.jointWeights[F::Full][0] = 100;
    policy.jointWeights[F::Full][2] -= 1;
    ai.setFrontPolicy(policy);
    static_cast<AIJH::AIPlayerJH&>(ai).tryToAttack();
    BOOST_TEST(sampled >= 2u);
    BOOST_TEST(ai.getFrontStats()->multi == 1u);
    BOOST_TEST(ai.getFrontStats()->switched == 1u);
    BOOST_TEST(ai.fetchGameCommands().size() == 1u);
}

BOOST_FIXTURE_TEST_CASE(FrontEconomyUsesRecentProduction, AttackWorld)
{
    using F = beowulf::FrontPolicy;
    this->ChangeMilitary(MILITARY_SETTINGS_SCALE);
    auto& player = world.getPlayer(0);
    const auto own = world.makeMapPoint(player.getHQPos() + Position(0, 6));
    auto& tower = addWatchtower(*this, 0, own, 6, Job::General);
    tower.newEnemyMilitaryBuilding(FrontierDistance::Near);
    world.makeVisibleAroundPoint(world.getPlayer(1).getHQPos(), 1, 0);
    for(const auto good : {GoodType::Beer, GoodType::Sword, GoodType::ShieldRomans, GoodType::Iron, GoodType::Coins})
        player.increaseMerchandiseStatistic(good);
    player.statisticStep();
    beowulf::Beowulf ai(0, world, AI::Level::Hard);
    F policy;
    policy.unified = policy.multiTarget = true;
    BOOST_TEST(policy.inputSize() == 66u);
    policy.useEconomy = true;
    policy.jointWeights[F::Full][F::jointSize + 8] = 1;
    std::vector<int> sample;
    ai.setFrontTrials([&](unsigned, MapPoint, const std::vector<int>& x, unsigned) {
        sample = x;
        return 0;
    });
    ai.setFrontPolicy(policy);
    static_cast<AIJH::AIPlayerJH&>(ai).tryToAttack();
    BOOST_REQUIRE_EQUAL(sample.size(), 76u);
    BOOST_TEST(sample[66] == 1);
    BOOST_TEST(sample[67] == 1);
    BOOST_TEST(sample[68] == 2);
    BOOST_TEST(sample[69] == 1);
    BOOST_TEST(sample[74] == 1);
    BOOST_TEST(ai.fetchGameCommands().size() == 1u);
}

BOOST_FIXTURE_TEST_CASE(FocusedTrialsSkipSingleTarget, AttackWorld)
{
    using F = beowulf::FrontPolicy;
    this->ChangeMilitary(MILITARY_SETTINGS_SCALE);
    const auto own = world.makeMapPoint(world.getPlayer(0).getHQPos() + Position(0, 6));
    auto& tower = addWatchtower(*this, 0, own, 6, Job::General);
    tower.newEnemyMilitaryBuilding(FrontierDistance::Near);
    world.makeVisibleAroundPoint(world.getPlayer(1).getHQPos(), 1, 0);
    beowulf::Beowulf ai(0, world, AI::Level::Hard);
    const auto targets = beowulf::ModelAttack::gatherOptions(world, ai.getInterface(), true);
    BOOST_REQUIRE_EQUAL(targets.size(), 1u);
    BOOST_REQUIRE(targets.front().worthwhile);
    F policy;
    policy.unified = policy.multiTarget = policy.sampleMultipleOnly = true;
    ai.setFrontTrials([](unsigned, MapPoint, const std::vector<int>&, unsigned) {
        BOOST_FAIL("A single target must not start a focused trial");
        return 0;
    });
    policy.jointWeights[F::Full][0] = 1;
    ai.setFrontPolicy(policy);
    static_cast<AIJH::AIPlayerJH&>(ai).tryToAttack();
    BOOST_TEST(ai.fetchGameCommands().size() == 1u);
}

BOOST_FIXTURE_TEST_CASE(JointFrontPartialDispatch, AttackWorld)
{
    using F = beowulf::FrontPolicy;
    this->ChangeMilitary(MILITARY_SETTINGS_SCALE);
    const auto own = world.makeMapPoint(world.getPlayer(0).getHQPos() + Position(0, 6));
    const auto enemy = world.makeMapPoint(world.getPlayer(1).getHQPos() + Position(0, 6));
    auto& tower = addWatchtower(*this, 0, own, 6, Job::General);
    addWatchtower(*this, 1, enemy, 1, Job::Private);
    world.makeVisibleAroundPoint(enemy, 1, 0);
    beowulf::Beowulf ai(0, world, AI::Level::Hard);
    F policy;
    policy.unified = true;
    policy.jointWeights[F::Partial][0] = 2;
    policy.jointWeights[F::Full][0] = 1;
    ai.setFrontPolicy(policy);
    static_cast<AIJH::AIPlayerJH&>(ai).tryToAttack();
    auto commands = ai.fetchGameCommands();
    BOOST_REQUIRE_EQUAL(commands.size(), 1u);
    BOOST_TEST(ai.getFrontStats()->reduced == 1u);
    commands.front()->execute(world, 0);
    BOOST_TEST(tower.getNumTroops() == 3u);
}

BOOST_FIXTURE_TEST_CASE(FrontRiskLimitsDepartures, AttackWorld)
{
    using F = beowulf::FrontPolicy;
    this->ChangeMilitary(MILITARY_SETTINGS_SCALE);
    const auto own = world.makeMapPoint(world.getPlayer(0).getHQPos() + Position(0, 6));
    const auto enemy = world.makeMapPoint(world.getPlayer(1).getHQPos() + Position(0, 6));
    auto& tower = addWatchtower(*this, 0, own, 6, Job::General);
    addWatchtower(*this, 1, enemy, 1, Job::Private);
    world.makeVisibleAroundPoint(enemy, 1, 0);
    beowulf::Beowulf ai(0, world, AI::Level::Hard);
    F policy;
    policy.weights[F::Attack][0] = 1;
    policy.riskWeights[1] = 1; // Synthetic model flags exactly one remaining soldier.
    policy.riskLimit = 1;
    const auto attack = [&] {
        ai.setFrontPolicy(policy);
        static_cast<AIJH::AIPlayerJH&>(ai).tryToAttack();
        return ai.fetchGameCommands();
    };
    BOOST_REQUIRE_EQUAL(attack().size(), 1u); // BWFR1 ignores risk.
    policy.useRisk = true;
    policy.riskLimit = 0;
    BOOST_CHECK(attack().empty());
    BOOST_TEST(ai.getFrontStats()->deferred == 1u);
    BOOST_TEST(ai.getFrontStats()->decisions[F::Wait] == 1u);
    policy.riskLimit = 1;
    policy.holdFrames = 500;
    auto commands = attack();
    BOOST_REQUIRE_EQUAL(commands.size(), 1u);
    BOOST_TEST(ai.getFrontStats()->reduced == 1u);
    // Even before the queued command executes, no second dispatch may undo the protection.
    static_cast<AIJH::AIPlayerJH&>(ai).tryToAttack();
    BOOST_CHECK(ai.fetchGameCommands().empty());
    BOOST_TEST(ai.getFrontStats()->deferred == 2u);
    BOOST_TEST(tower.getNumTroops() == 6u);
    commands.front()->execute(world, 0);
    BOOST_TEST(tower.getNumTroops() == 2u);
}

BOOST_FIXTURE_TEST_CASE(FrontPolicyWithoutAttackers, AttackWorld)
{
    const auto pos = world.makeMapPoint(world.getPlayer(0).getHQPos() + Position(0, 6));
    auto& tower = addWatchtower(*this, 0, pos, 1, Job::Private);
    tower.newEnemyMilitaryBuilding(FrontierDistance::Near);
    world.makeVisibleAroundPoint(world.getPlayer(1).getHQPos(), 1, 0);
    beowulf::Beowulf ai(0, world, AI::Level::Hard);
    BOOST_CHECK(!ai.getFrontStats());
    BOOST_CHECK(beowulf::ModelAttack::gatherOptions(world, ai.getInterface()).empty());
    const auto options = beowulf::ModelAttack::gatherOptions(world, ai.getInterface(), true);
    BOOST_REQUIRE(!options.empty());
    BOOST_CHECK(!options.front().worthwhile);
    beowulf::FrontPolicy policy;
    policy.weights[beowulf::FrontPolicy::Attack][0] = 1;
    ai.setFrontPolicy(policy);
    static_cast<AIJH::AIPlayerJH&>(ai).tryToAttack();
    BOOST_TEST(ai.getFrontStats()->decisions[beowulf::FrontPolicy::Wait] == 1u);
    BOOST_CHECK(ai.fetchGameCommands().empty());
}

BOOST_FIXTURE_TEST_CASE(GarrisonLimitsAndRelease, AttackWorld)
{
    const auto hq = world.getPlayer(0).getHQPos();
    auto& left = addWatchtower(*this, 0, world.makeMapPoint(hq + Position(0, 6)), 2, Job::Private);
    auto& right = addWatchtower(*this, 0, world.makeMapPoint(hq + Position(4, 6)), 2, Job::Private);
    left.newEnemyMilitaryBuilding(FrontierDistance::Near);
    right.newEnemyMilitaryBuilding(FrontierDistance::Near);
    world.makeVisibleAroundPoint(world.getPlayer(1).getHQPos(), 1, 0);
    beowulf::Beowulf ai(0, world, AI::Level::Hard);
    BOOST_REQUIRE(!ai.getGarrisonStats());
    auto execute = [&] {
        for(auto& cmd : ai.fetchGameCommands())
            cmd->execute(world, 0);
    };
    ai.setGarrisonWeights({0, 0, 0, 0});
    ai.runGF(1000, false);
    execute();
    BOOST_TEST(ai.getGarrisonStats()->near == 2u);
    BOOST_TEST(ai.getGarrisonStats()->restricted == 0u);
    ai.setGarrisonWeights({-100, 0, 1, 0});
    ai.runGF(2000, false);
    BOOST_TEST_REQUIRE(ai.getGarrisonStats()->restricted == 1u);
    BOOST_TEST(left.getTroopLimit(0) == left.getMaxTroopsCt());
    BOOST_TEST(right.getTroopLimit(0) == right.getMaxTroopsCt());
    execute();
    auto& capped = left.getTroopLimit(0) == 1 ? left : right;
    BOOST_TEST(capped.getTroopLimit(0) == 1u);
    BOOST_TEST(capped.getTroopLimit(1) == 0u);
    ai.setGarrisonWeights({0, 0, 0, 0});
    ai.runGF(3000, false);
    execute();
    for(unsigned rank = 0; rank < NUM_SOLDIER_RANKS; ++rank)
        BOOST_TEST(capped.getTroopLimit(rank) == capped.getMaxTroopsCt());
}

// ModelAttack: targets near the border with available attackers, AIJH's worthwhile flag, the "wait"
// candidate first, and the rule label when recording without a model.
BOOST_FIXTURE_TEST_CASE(AttackOptionsAndRuleLabel, AttackWorld)
{
    std::array<MapPoint, 2> hq;
    for(unsigned i = 0; i < 2; i++)
    {
        curPlayer = i;
        hq[i] = world.getPlayer(i).getHQPos();
        this->ChangeMilitary(MILITARY_SETTINGS_SCALE);
    }
    curPlayer = 0;
    const MapPoint ownPos = world.makeMapPoint(hq[0] + Position(0, 6));
    const MapPoint weakPos = world.makeMapPoint(hq[1] + Position(0, 6));
    addWatchtower(*this, 0, ownPos, 6, Job::General);
    addWatchtower(*this, 1, weakPos, 1, Job::Private);
    for(unsigned i = 0; i < 2; i++)
    {
        world.makeVisibleAroundPoint(ownPos, 1, i);
        world.makeVisibleAroundPoint(weakPos, 1, i);
        world.makeVisibleAroundPoint(hq[i], 1, 1 - i);
    }

    std::vector<gc::GameCommandPtr> gcs;
    AIInterface aii(world, gcs, curPlayer);
    const auto options = beowulf::ModelAttack::gatherOptions(world, aii);
    const auto weak = std::find_if(options.begin(), options.end(), [&](const auto& o) { return o.pos == weakPos; });
    BOOST_TEST_REQUIRE((weak != options.end()));
    BOOST_TEST(weak->attackers > 0u);
    BOOST_TEST(weak->defenders == 1u);
    BOOST_TEST(weak->worthwhile);
    for(const auto& option : options)
        BOOST_TEST(option.target->getPlayer() == 1u);

    beowulf::ModelAttack attack;
    std::vector<beowulf::DecisionRecord> records;
    attack.setSampling(false, [&](beowulf::DecisionRecord&& record) { records.push_back(std::move(record)); });
    BOOST_TEST(!attack.isActive()); // recording rule decisions is opt-in
    attack.setRecordWithoutModel(true);
    BOOST_TEST(attack.isActive());
    const auto chosen = attack.decide(world, aii, 1000, beowulf::FeatureVersion::V8);
    BOOST_TEST_REQUIRE(records.size() == 1u);
    const auto& record = records.front();
    BOOST_TEST((record.kind == beowulf::DecisionRecord::Kind::Attack));
    BOOST_TEST(record.observation.numCandidates == options.size() + 1u);
    BOOST_TEST(record.observation.candidateFeatureDim == beowulf::ModelAttack::CandidateDim);
    BOOST_TEST(record.observation.candidates[0] == 1.f); // wait
    BOOST_TEST(record.action == -1);                     // no model
    BOOST_TEST(record.teacherAction > 0);                // a worthwhile target exists -> the rule attacks
    BOOST_TEST_REQUIRE(chosen.has_value());
    BOOST_TEST(chosen->worthwhile);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(BeowulfGameObserver)

using BiggerWorldWithGCExecution = WorldWithGCExecution<1, 24, 22>;

// All global features are normalized to [0, 1]; candidate features to [0, 1] or -1 ("not applicable").
BOOST_FIXTURE_TEST_CASE(FeaturesAreNormalized, BiggerWorldWithGCExecution)
{
    // Some military buildings (occupied or not) and a usual building without worker
    BOOST_REQUIRE(BuildingFactory::createBuilding(world, BuildingType::Barracks, hqPos + MapPoint(4, 0), curPlayer,
                                                  Nation::Romans));
    BOOST_REQUIRE(BuildingFactory::createBuilding(world, BuildingType::Woodcutter, hqPos + MapPoint(-4, 0), curPlayer,
                                                  Nation::Romans));

    const beowulf::GameObserver observer(world, curPlayer, 1234);
    const beowulf::Observation buildOrder = observer.observeBuildOrder();
    // generic (4) + inventory (40 goods + 38 jobs) + buildings (2 * 39 + 1) + territory (15) + military (16)
    // + economy (4), see extras/beowulf/common/feature_names.py
    BOOST_TEST(buildOrder.global.size() == 196u);
    for(const float value : buildOrder.global)
        BOOST_TEST((value >= 0.f && value <= 1.f));

    const beowulf::Observation buildLocations = observer.observeBuildLocations(BuildingType::Woodcutter);
    BOOST_TEST(buildLocations.global.size() == 84u);
    for(const float value : buildLocations.global)
        BOOST_TEST((value >= 0.f && value <= 1.f));
    BOOST_TEST_REQUIRE(buildLocations.numCandidates > 0u);
    for(const float value : buildLocations.candidates)
        BOOST_TEST(((value >= 0.f && value <= 1.f) || value == -1.f));
}

// Feature sets V6/V7/V8: sizes as in extras/beowulf/common/feature_names.py; all values in [0, 1] except the V7
// trends (relative changes in [-1, 1]).
BOOST_FIXTURE_TEST_CASE(UsableLandLeavesOutWater, BiggerWorldWithGCExecution)
{
    const unsigned before = beowulf::GameObserver::countUsableLand(world, curPlayer);
    BOOST_TEST(before > 0u);
    // Water on all triangles of the nodes within radius 2 of an owned point: the inner nodes are surrounded
    // by water only and no longer count; the outer ring still touches land.
    const MapPoint lakeCenter = hqPos + MapPoint(5, 2);
    BOOST_TEST_REQUIRE(world.getNode(lakeCenter).owner == curPlayer + 1);
    const auto water = getWaterTerrain(world.getDescription());
    for(const MapPoint pt : world.getPointsInRadiusWithCenter(lakeCenter, 2))
    {
        BOOST_TEST_REQUIRE(world.getNode(pt).owner == curPlayer + 1);
        world.getNodeWriteable(pt).t1 = world.getNodeWriteable(pt).t2 = water;
    }
    BOOST_TEST(!beowulf::GameObserver::isUsableLand(world, lakeCenter));
    unsigned lake = 0;
    for(const MapPoint pt : world.getPointsInRadiusWithCenter(lakeCenter, 2))
        lake += beowulf::GameObserver::isUsableLand(world, pt) ? 0u : 1u;
    BOOST_TEST(lake >= 1u);
    BOOST_TEST(lake < 19u); // the outer ring touches land
    BOOST_TEST(beowulf::GameObserver::countUsableLand(world, curPlayer) == before - lake);
}

BOOST_FIXTURE_TEST_CASE(FeatureVersionsV6V7V8, BiggerWorldWithGCExecution)
{
    BOOST_REQUIRE(BuildingFactory::createBuilding(world, BuildingType::Barracks, hqPos + MapPoint(4, 0), curPlayer,
                                                  Nation::Romans));
    BOOST_REQUIRE(BuildingFactory::createBuilding(world, BuildingType::Woodcutter, hqPos + MapPoint(-4, 0), curPlayer,
                                                  Nation::Romans));
    beowulf::BuildHistory history;
    history.onSiteAdded(BuildingType::Woodcutter, 1000);

    struct Expected
    {
        beowulf::FeatureVersion version;
        size_t buildOrder, buildLocationGlobal, candidate;
    };
    for(const Expected expected :
        {Expected{beowulf::FeatureVersion::V6, 199, 82, 18}, Expected{beowulf::FeatureVersion::V7, 256, 82, 21},
         Expected{beowulf::FeatureVersion::V8, 259, 82, 21}})
    {
        beowulf::GameObserver observer(world, curPlayer, 1234, expected.version);
        observer.setBuildHistory(&history);
        const beowulf::Observation buildOrder = observer.observeBuildOrder();
        BOOST_TEST(buildOrder.global.size() == expected.buildOrder);
        for(const float value : buildOrder.global)
            BOOST_TEST((value >= -1.f && value <= 1.f));
        if(expected.version == beowulf::FeatureVersion::V8)
        {
            // Free military spots (hut, house, castle): some around the HQ, fewer the bigger the building.
            const float huts = buildOrder.global[256], houses = buildOrder.global[257],
                        castles = buildOrder.global[258];
            BOOST_TEST(huts > 0.f);
            BOOST_TEST(houses <= huts);
            BOOST_TEST(castles <= houses);
        }

        const beowulf::Observation buildLocations = observer.observeBuildLocations(BuildingType::Sawmill);
        BOOST_TEST(buildLocations.global.size() == expected.buildLocationGlobal);
        BOOST_TEST_REQUIRE(buildLocations.numCandidates > 0u);
        BOOST_TEST(buildLocations.candidateFeatureDim == expected.candidate);
        for(const float value : buildLocations.candidates)
            BOOST_TEST((value >= 0.f && value <= 1.f));
    }
}

// The bundled models load and their feature layout matches what the observer produces for them.
BOOST_FIXTURE_TEST_CASE(BundledModelsMatchObserver, BiggerWorldWithGCExecution)
{
    beowulf::BuildOrderModel buildOrder;
    BOOST_TEST_REQUIRE(buildOrder.load(beowulf::Beowulf::getDefaultBuildOrderModelPath()));
    beowulf::BuildLocationModel buildLocation;
    BOOST_TEST_REQUIRE(buildLocation.load(beowulf::Beowulf::getDefaultBuildLocationModelPath()));

    const beowulf::GameObserver boObserver(world, curPlayer, 1234, buildOrder.getFeatureVersion());
    BOOST_TEST(buildOrder.score(boObserver.observeBuildOrder()).size() == buildOrder.getNumBuildingTypes());

    const beowulf::GameObserver blObserver(world, curPlayer, 1234, buildLocation.getFeatureVersion());
    const beowulf::Observation obs = blObserver.observeBuildLocations(BuildingType::Woodcutter);
    BOOST_TEST_REQUIRE(obs.numCandidates > 0u);
    BOOST_TEST(buildLocation.score(obs, BuildingType::Woodcutter).size() == obs.numCandidates);

    // The supply model takes the BuildOrder observation plus its timer inputs.
    beowulf::BuildOrderModel supply;
    BOOST_TEST_REQUIRE(supply.load(beowulf::Beowulf::getDefaultSupplyModelPath()));
    const beowulf::GameObserver supplyObserver(world, curPlayer, 1234, supply.getFeatureVersion());
    beowulf::Observation supplyObs = supplyObserver.observeBuildOrder();
    BOOST_TEST(supply.getGlobalDim() == supplyObs.global.size() + beowulf::ModelSupply::NumTimerInputs);
    supplyObs.global.resize(supply.getGlobalDim(), 1.f);
    BOOST_TEST(supply.score(supplyObs).size() == supply.getNumBuildingTypes());
}

BOOST_AUTO_TEST_SUITE_END()
