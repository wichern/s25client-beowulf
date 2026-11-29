// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AsciiMap.h"
#include "PointOutput.h"
#include "ai/AIInterface.h"
#include "ai/beowulf/Beowulf.h"
#include "ai/beowulf/BuildLocations.h"
#include "ai/beowulf/GameObserver.h"
#include "ai/beowulf/RoadBuilder.h"
#include "ai/beowulf/SupplyGuard.h"
#include "buildings/noBuildingSite.h"
#include "buildings/nobHQ.h"
#include "enum_cast.hpp"
#include "factories/AIFactory.h"
#include "factories/BuildingFactory.h"
#include "network/GameMessage_Chat.h"
#include "notifications/BuildingNote.h"
#include "worldFixtures/WorldWithGCExecution.h"
#include "nodeObjs/noFlag.h"
#include "nodeObjs/noGranite.h"
#include "nodeObjs/noTree.h"
#include "gameTypes/BuildingCount.h"
#include "gameData/BuildingProperties.h"
#include <boost/filesystem/operations.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/test/unit_test.hpp>
#include <array>
#include <cstdint>
#include <set>

BOOST_AUTO_TEST_SUITE(BeowulfBuildLocations)

using BiggerWorldWithGCExecution = WorldWithGCExecution<1, 24, 22>;

BOOST_FIXTURE_TEST_CASE(EmptyMap, BiggerWorldWithGCExecution)
{
    std::unique_ptr<AIPlayer> beowulf(AIFactory::Create(AI::Info(AI::Type::Beowulf, AI::Level::Hard), 0, world));

    // Counting found locations on an empty map.
    {
        beowulf::BuildLocations bl(world, beowulf->GetPlayerId());
        bl.Calculate(beowulf->player.GetHQ()->GetFlagPos(), BuildingQuality::Hut);
        // AsciiMap map(beowulf->getAIInterface().gwb);
        // map.drawPlayer(beowulf->GetPlayerId());
        // for (auto const& [pt, bq] : bl.GetAll())
        //     map.drawBq(pt, bq);
        // map.write();

        // Check for duplicates
        std::set<unsigned> set;
        for(const MapPoint& pt : bl.Get(BuildingQuality::Hut))
        {
            unsigned idx = world.GetIdx(pt);
            BOOST_REQUIRE(set.find(idx) == set.end());
            set.insert(idx);
        }

        BOOST_REQUIRE_EQUAL(bl.Get(BuildingQuality::Hut).size(), bl.GetSize());
        BOOST_REQUIRE_EQUAL(bl.Get(BuildingQuality::Castle).size(), 181);
        BOOST_REQUIRE_EQUAL(bl.Get(BuildingQuality::House).size(), 190);
        BOOST_REQUIRE_EQUAL(bl.GetSum(), 561);
    }

    // Calling Calculate() a second time should lead to the same results.
    {
        beowulf::BuildLocations bl(world, beowulf->GetPlayerId());
        bl.Calculate(beowulf->getAIInterface().GetHeadquarter()->GetFlagPos(), BuildingQuality::Hut);

        // no duplicates:
        std::set<unsigned> set;
        for(const MapPoint& pt : bl.Get(BuildingQuality::Hut))
        {
            unsigned idx = world.GetIdx(pt);
            BOOST_REQUIRE(set.find(idx) == set.end());
            set.insert(idx);
        }

        BOOST_REQUIRE_EQUAL(bl.Get(BuildingQuality::Hut).size(), bl.GetSize());
        BOOST_REQUIRE_EQUAL(bl.Get(BuildingQuality::Castle).size(), 181);
        BOOST_REQUIRE_EQUAL(bl.Get(BuildingQuality::House).size(), 190);
        BOOST_REQUIRE_EQUAL(bl.GetSum(), 561);
    }

    // Create a territory with a non reachable section.
    // Non reachable build locations should not be returned by BuildLocations.
    {
        world.SetNO({13, 3}, new noTree({13, 3}, 0, 3));
        world.SetNO({14, 4}, new noTree({14, 4}, 0, 3));
        world.SetNO({14, 5}, new noTree({14, 5}, 0, 3));
        world.SetNO({15, 6}, new noTree({15, 6}, 0, 3));
        world.SetNO({15, 7}, new noTree({15, 7}, 0, 3));
        world.SetNO({16, 7}, new noTree({16, 7}, 0, 3));
        world.SetNO({17, 7}, new noTree({17, 7}, 0, 3));
        world.SetNO({18, 7}, new noTree({18, 7}, 0, 3));

        world.InitAfterLoad();

        beowulf::BuildLocations bl(world, beowulf->GetPlayerId());
        bl.Calculate(beowulf->getAIInterface().GetHeadquarter()->GetFlagPos(), BuildingQuality::Hut);

        // no duplicates:
        std::set<unsigned> set;
        for(const MapPoint& pt : bl.Get(BuildingQuality::Hut))
        {
            unsigned idx = world.GetIdx(pt);
            BOOST_REQUIRE(set.find(idx) == set.end());
            set.insert(idx);
        }

        // AsciiMap map(world);
        // map.drawPlayer(beowulf->GetPlayerId());
        // for (auto const& [pt, bq] : bl.GetAll())
        //     map.drawBq(pt, bq);
        // map.write();

        BOOST_REQUIRE_EQUAL(bl.Get(BuildingQuality::Hut).size(), bl.GetSize());
        BOOST_REQUIRE_EQUAL(bl.Get(BuildingQuality::Castle).size(), 151);
        BOOST_REQUIRE_EQUAL(bl.Get(BuildingQuality::House).size(), 160);
        BOOST_REQUIRE_EQUAL(bl.GetSum(), 481);
    }
}

// CalculateForPlayer searches around the HQ and every military building at the territory border, never
// returns a location twice and respects the location cap.
BOOST_FIXTURE_TEST_CASE(CalculateForPlayerUsesAllSearchCenters, BiggerWorldWithGCExecution)
{
    const auto centersBefore = beowulf::BuildLocations::GetSearchCenters(world, curPlayer);
    BOOST_REQUIRE_EQUAL(centersBefore.size(), 1u);
    BOOST_TEST(centersBefore.front().first == world.GetNeighbour(hqPos, Direction::SouthEast));

    // Only the HQ: same as a single search around its flag
    {
        beowulf::BuildLocations single(world, curPlayer);
        single.Calculate(centersBefore.front().first, BuildingQuality::Hut,
                         beowulf::BuildLocations::WarehouseSearchRadius);
        beowulf::BuildLocations all(world, curPlayer);
        all.CalculateForPlayer(BuildingQuality::Hut);
        BOOST_TEST((all.Get() == single.Get()));
    }

    // No mine spots on this flat map: mines must not be offered on hut/house/castle spots
    {
        beowulf::BuildLocations mines(world, curPlayer);
        mines.CalculateForPlayer(BuildingQuality::Mine);
        BOOST_TEST(mines.GetSize() == 0u);
    }

    // A (not yet occupied, hence without own territory) military building is always at the border
    const MapPoint milPt = hqPos + MapPoint(4, 0);
    BOOST_REQUIRE(BuildingFactory::CreateBuilding(world, BuildingType::Barracks, milPt, curPlayer, Nation::Romans));
    const auto centers = beowulf::BuildLocations::GetSearchCenters(world, curPlayer);
    BOOST_REQUIRE_EQUAL(centers.size(), 2u);
    BOOST_TEST(centers[1].first == world.GetNeighbour(milPt, Direction::SouthEast));
    BOOST_TEST(centers[1].second == beowulf::BuildLocations::BorderMilitarySearchRadius);

    constexpr unsigned maxLocations = 20;
    beowulf::BuildLocations bl(world, curPlayer, true, maxLocations);
    bl.CalculateForPlayer(BuildingQuality::Hut);
    BOOST_TEST(bl.GetSize() == maxLocations);
    // Round robin: the nearest locations of the military building are included although the HQ alone
    // would fill the cap
    beowulf::BuildLocations nearMil(world, curPlayer, true, 3);
    nearMil.Calculate(centers[1].first, BuildingQuality::Hut, centers[1].second);
    const std::vector<MapPoint> all = bl.Get();
    for(const MapPoint& pt : nearMil.Get())
        BOOST_TEST((std::find(all.begin(), all.end(), pt) != all.end()));
    std::set<unsigned> set;
    for(const MapPoint& pt : bl.Get(BuildingQuality::Hut))
        BOOST_TEST(set.insert(world.GetIdx(pt)).second);
}

// For military buildings, points next to another military building (where SetBuildingSite always fails)
// are skipped before the location cap. Filtering them only afterwards left no candidate when the cap was
// filled with the points nearest to the centers, i.e. next to the border military buildings.
BOOST_FIXTURE_TEST_CASE(CalculateForPlayerForMilitarySkipsPointsNearMilitaryBeforeCap, BiggerWorldWithGCExecution)
{
    const MapPoint milPt = hqPos + MapPoint(4, 0);
    BOOST_REQUIRE(BuildingFactory::CreateBuilding(world, BuildingType::Barracks, milPt, curPlayer, Nation::Romans));

    constexpr unsigned maxLocations = 20;
    beowulf::BuildLocations plain(world, curPlayer, true, maxLocations);
    plain.CalculateForPlayer(BuildingQuality::Hut);
    const std::vector<MapPoint> plainPts = plain.Get();
    // Precondition of the regression: the capped plain search contains points blocked for military
    const auto numBlocked = std::count_if(plainPts.begin(), plainPts.end(), [&](const MapPoint& pt) {
        return world.IsMilitaryBuildingNearNode(pt, curPlayer);
    });
    BOOST_TEST_REQUIRE(numBlocked > 0);

    beowulf::BuildLocations military(world, curPlayer, true, maxLocations);
    military.CalculateForPlayer(BuildingQuality::Hut, true);
    BOOST_TEST(military.GetSize() == maxLocations);
    for(const MapPoint& pt : military.Get())
        BOOST_TEST(!world.IsMilitaryBuildingNearNode(pt, curPlayer));
}

BOOST_AUTO_TEST_SUITE_END()

//-----------------------------------------------------------------------------

BOOST_AUTO_TEST_SUITE(BeowulfRoadBuilder)

using BiggerWorldWithGCExecution = WorldWithGCExecution<1, 24, 22>;

BOOST_FIXTURE_TEST_CASE(EmptyMap, BiggerWorldWithGCExecution)
{
    std::unique_ptr<AIPlayer> beowulf(AIFactory::Create(AI::Info(AI::Type::Beowulf, AI::Level::Hard), 0, world));

    MapPoint hqFlag = beowulf->getAIInterface().GetHeadquarter()->GetFlagPos();

    beowulf::RoadBuilder builder(world);

    // Can connect flag to itself
    BOOST_REQUIRE(builder.CanConnect(hqFlag, hqFlag));

    // Can connect two flags
    world.SetFlag({17, 12}, beowulf->GetPlayerId());
    BOOST_REQUIRE(builder.CanConnect({15, 12}, hqFlag));

    // Can connect two non existing points
    BOOST_REQUIRE(builder.CanConnect({16, 12}, {10, 14}));

    AsciiMap map(beowulf->getAIInterface().gwb);
    map.drawPlayer(beowulf->GetPlayerId());
    map.write();

    std::vector<Direction> route;
    BOOST_REQUIRE(builder.FindConnectionToNearestFlag({17, 12}, &route, beowulf::RoadBuilder::ShortestNoFlags));
    world.BuildRoad(beowulf->GetPlayerId(), false, {17, 12}, route);

    map.clear();
    map.drawPlayer(beowulf->GetPlayerId());
    map.write();

    std::vector<MapPoint> flags;
    world.SetFlag({20, 12}, beowulf->GetPlayerId());
    BOOST_REQUIRE(
      builder.FindConnectionToNearestFlag({20, 12}, &route, beowulf::RoadBuilder::ShortestTwoSegmentFlags, &flags));
    world.BuildRoad(beowulf->GetPlayerId(), false, {20, 12}, route);
    for(const auto& flag : flags)
        world.SetFlag(flag, beowulf->GetPlayerId());

    map.clear();
    map.drawPlayer(beowulf->GetPlayerId());
    map.write();

    world.SetFlag({14, 13}, beowulf->GetPlayerId());
    BOOST_REQUIRE(builder.FindConnectionToNearestFlag({14, 13}, &route, beowulf::RoadBuilder::ShortestNoFlags));
    world.BuildRoad(beowulf->GetPlayerId(), false, {14, 13}, route);

    map.clear();
    map.drawPlayer(beowulf->GetPlayerId());
    map.write();

    // Using anticipated buildings at 19,9
    beowulf::RoadBuilder builder_anticipated(world, {19, 9}, BuildingQuality::House);
    BOOST_REQUIRE(
      builder_anticipated.FindConnectionToNearestFlag({20, 10}, &route, beowulf::RoadBuilder::ShortestNoFlags));
    world.SetFlag({20, 10}, beowulf->GetPlayerId());
    world.BuildRoad(beowulf->GetPlayerId(), false, {20, 10}, route);

    map.clear();
    map.drawPlayer(beowulf->GetPlayerId());
    map.write();
}

BOOST_AUTO_TEST_SUITE_END()

//-----------------------------------------------------------------------------

BOOST_AUTO_TEST_SUITE(BeowulfFixRoadNetwork)

namespace {
using FixRoadWorld = WorldWithGCExecution<1, 24, 22>;

void FixAndExecute(GameWorld& world, AIPlayer& ai)
{
    beowulf::RoadBuilder(world).FixRoadNetwork(ai.getAIInterface());
    for(gc::GameCommandPtr& gc : ai.FetchGameCommands())
        gc->Execute(world, ai.GetPlayerId());
}

bool HasOtherRoadThanBuilding(const noFlag& flag)
{
    for(const auto dir : helpers::EnumRange<Direction>{})
    {
        if(dir != Direction::NorthWest && flag.GetRoute(dir))
            return true;
    }
    return false;
}
} // namespace

// A chain of flags without buildings ending in a dead end is removed completely, the HQ flag stays.
BOOST_FIXTURE_TEST_CASE(RemovesDeadEndRoads, FixRoadWorld)
{
    beowulf::Beowulf ai(curPlayer, world, AI::Level::Hard);
    const MapPoint hqFlag = world.GetNeighbour(hqPos, Direction::SouthEast);
    const MapPoint flag1 = hqFlag + MapPoint(3, 0);
    const MapPoint flag2 = flag1 + MapPoint(2, 0);
    world.SetFlag(flag1, curPlayer);
    world.SetFlag(flag2, curPlayer);
    world.BuildRoad(curPlayer, false, hqFlag, std::vector<Direction>(3, Direction::East));
    world.BuildRoad(curPlayer, false, flag1, std::vector<Direction>(2, Direction::East));
    BOOST_REQUIRE(world.GetSpecObj<noFlag>(flag1)->GetRoute(Direction::East));

    FixAndExecute(world, ai);

    BOOST_TEST(!world.GetSpecObj<noFlag>(flag1));
    BOOST_TEST(!world.GetSpecObj<noFlag>(flag2));
    BOOST_TEST_REQUIRE(world.GetSpecObj<noFlag>(hqFlag));
    BOOST_TEST(!world.GetSpecObj<noFlag>(hqFlag)->GetRoute(Direction::East));
}

// Flags of buildings and roads connecting them are kept.
BOOST_FIXTURE_TEST_CASE(KeepsUsedRoads, FixRoadWorld)
{
    beowulf::Beowulf ai(curPlayer, world, AI::Level::Hard);
    const MapPoint hqFlag = world.GetNeighbour(hqPos, Direction::SouthEast);
    const MapPoint flagPos = hqFlag + MapPoint(4, 0);
    BuildingFactory::CreateBuilding(world, BuildingType::Woodcutter, world.GetNeighbour(flagPos, Direction::NorthWest),
                                    curPlayer, Nation::Romans);
    world.BuildRoad(curPlayer, false, hqFlag, std::vector<Direction>(4, Direction::East));

    FixAndExecute(world, ai);

    BOOST_TEST_REQUIRE(world.GetSpecObj<noFlag>(flagPos));
    BOOST_TEST(world.GetSpecObj<noFlag>(flagPos)->GetRoute(Direction::West));
}

// Building sites and buildings without a road to a warehouse get connected.
BOOST_FIXTURE_TEST_CASE(ConnectsDisconnectedBuildings, FixRoadWorld)
{
    beowulf::Beowulf ai(curPlayer, world, AI::Level::Hard);
    const MapPoint hqFlag = world.GetNeighbour(hqPos, Direction::SouthEast);
    const MapPoint sitePos = hqFlag + MapPoint(4, -2);
    const MapPoint bldPos = hqFlag + MapPoint(-4, 2);
    world.SetBuildingSite(BuildingType::Woodcutter, sitePos, curPlayer);
    BuildingFactory::CreateBuilding(world, BuildingType::Quarry, bldPos, curPlayer, Nation::Romans);
    const auto* siteFlag = world.GetSpecObj<noFlag>(world.GetNeighbour(sitePos, Direction::SouthEast));
    const auto* bldFlag = world.GetSpecObj<noFlag>(world.GetNeighbour(bldPos, Direction::SouthEast));
    BOOST_TEST_REQUIRE(siteFlag);
    BOOST_TEST_REQUIRE(bldFlag);
    BOOST_TEST_REQUIRE(!HasOtherRoadThanBuilding(*siteFlag));
    BOOST_TEST_REQUIRE(!HasOtherRoadThanBuilding(*bldFlag));

    FixAndExecute(world, ai);

    BOOST_TEST(world.GetSpecObj<noBuildingSite>(sitePos));
    BOOST_TEST(HasOtherRoadThanBuilding(*siteFlag));
    BOOST_TEST(HasOtherRoadThanBuilding(*bldFlag));
    BOOST_TEST(ai.getAIInterface().FindPathOnRoads(*siteFlag, *world.GetSpecObj<noFlag>(hqFlag)));
    BOOST_TEST(ai.getAIInterface().FindPathOnRoads(*bldFlag, *world.GetSpecObj<noFlag>(hqFlag)));
}

// A building site that can't be connected is demolished, a finished building is kept.
BOOST_FIXTURE_TEST_CASE(DemolishesUnconnectableBuildingSite, FixRoadWorld)
{
    beowulf::Beowulf ai(curPlayer, world, AI::Level::Hard);
    const MapPoint hqFlag = world.GetNeighbour(hqPos, Direction::SouthEast);
    const MapPoint sitePos = hqFlag + MapPoint(4, -2);
    const MapPoint bldPos = hqFlag + MapPoint(-4, 2);
    world.SetBuildingSite(BuildingType::Woodcutter, sitePos, curPlayer);
    BuildingFactory::CreateBuilding(world, BuildingType::Quarry, bldPos, curPlayer, Nation::Romans);
    for(const MapPoint& pos : {sitePos, bldPos})
    {
        const MapPoint flagPt = world.GetNeighbour(pos, Direction::SouthEast);
        for(const auto dir : helpers::EnumRange<Direction>{})
        {
            const MapPoint pt = world.GetNeighbour(flagPt, dir);
            if(dir != Direction::NorthWest && world.GetNode(pt).obj == nullptr)
                world.SetNO(pt, new noGranite(GraniteType::One, 5));
        }
    }

    FixAndExecute(world, ai);

    BOOST_TEST(!world.GetSpecObj<noBuildingSite>(sitePos));
    BOOST_TEST(!world.GetSpecObj<noFlag>(world.GetNeighbour(sitePos, Direction::SouthEast)));
    BOOST_TEST(world.GetSpecObj<noBuilding>(bldPos));
}

BOOST_AUTO_TEST_SUITE_END()

//-----------------------------------------------------------------------------

namespace {
/// A building site's flag always has a route to the building itself (Direction::NorthWest, set up
/// by noBaseBuilding's constructor). Any *other* route means Beowulf successfully connected the site
/// to the road network (see Beowulf::TryConnectPendingBuildingSite).
void WriteU32(boost::nowide::ofstream& os, uint32_t v)
{
    const std::array<char, 4> bytes = {static_cast<char>(v & 0xFF), static_cast<char>((v >> 8) & 0xFF),
                                       static_cast<char>((v >> 16) & 0xFF), static_cast<char>((v >> 24) & 0xFF)};
    os.write(bytes.data(), bytes.size());
}

/// Writes a single-layer BuildOrderModel (".bin", see BuildOrderModel::Load) that ignores its input
/// and always scores 'type' highest and NoOp lowest, i.e. always builds 'type'.
boost::filesystem::path WriteAlwaysBuildModel(size_t globalDim, BuildingType type)
{
    const unsigned numOut = beowulf::BuildOrderNoOpIndex + 1;
    const boost::filesystem::path file =
      boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("bwbo-%%%%-%%%%.bin");
    boost::nowide::ofstream os(file.string(), std::ios::binary);
    os.write("BWBO", 4);
    for(const uint32_t v : {1u, static_cast<uint32_t>(globalDim), numOut, 1u, static_cast<uint32_t>(globalDim), numOut})
        WriteU32(os, v); // version, global_dim, num_building_types, num_layers, layer0 in/out
    const std::vector<float> weights(numOut * globalDim, 0.f);
    std::vector<float> bias(numOut, 0.f);
    bias[rttr::enum_cast(type)] = 10.f;
    bias[beowulf::BuildOrderNoOpIndex] = -10.f;
    os.write(reinterpret_cast<const char*>(weights.data()),
             static_cast<std::streamsize>(weights.size() * sizeof(float)));
    os.write(reinterpret_cast<const char*>(bias.data()), static_cast<std::streamsize>(bias.size() * sizeof(float)));
    return file;
}

bool IsConnectedToRoadNetwork(const noBuildingSite& site)
{
    const noFlag* flag = site.GetFlag();
    for(const auto dir : helpers::EnumRange<Direction>{})
    {
        if(dir != Direction::NorthWest && flag->GetRoute(dir))
            return true;
    }
    return false;
}
} // namespace

BOOST_AUTO_TEST_SUITE(BeowulfEconomyAgent)

using BiggerWorldWithGCExecution = WorldWithGCExecution<1, 24, 22>;

// Without a (usable) BuildOrderModel, Beowulf must not fall back to any fixed build order anymore:
// it should send a single chat warning and otherwise build nothing.
BOOST_FIXTURE_TEST_CASE(NoBuildOrderModelWarnsAndBuildsNothing, BiggerWorldWithGCExecution)
{
    beowulf::Beowulf ai(curPlayer, world, AI::Level::Hard);

    // BuildOrderModel::Load() always resets its "loaded" state first, even on failure, so loading a
    // non-existing file reliably forces the "no model" scenario regardless of whether the real,
    // bundled model was auto-loaded on construction.
    BOOST_REQUIRE(!ai.LoadBuildOrderModel("/does/not/exist.bin"));

    for(unsigned gf = 0; gf < 500; ++gf)
    {
        em.ExecuteNextGF();
        ai.RunGF(em.GetCurrentGF(), gf % 20 == 0);
    }

    BOOST_TEST(world.GetPlayer(curPlayer).GetBuildingRegister().GetBuildingSites().empty());

    const auto chatMsgs = ai.getAIInterface().FetchChatMessages();
    BOOST_REQUIRE_EQUAL(chatMsgs.size(), 1u); // sent once, not spammed every decision interval
    BOOST_TEST(!chatMsgs.front()->text.empty());
}

// End-to-end check that Beowulf::RunGF actually wires the BuildOrderModel, BuildLocations, the
// (rule-based fallback of) BuildLocationModel and RoadBuilder together: it should place multiple
// buildings (including several of the same type -- there is no "only one per type" restriction
// anymore, see TryBuildType) and connect each of them to the road network one decision tick after
// placement (see TryConnectPendingBuildingSite).
BOOST_FIXTURE_TEST_CASE(RunGFBuildsAndConnectsMultipleBuildings, BiggerWorldWithGCExecution)
{
    // Place a few trees so wood-dependent buildings have resources nearby.
    for(const MapPoint& pt : world.GetPointsInRadius(hqPos + MapPoint(4, 0), 2))
    {
        if(!world.GetNode(pt).obj)
            world.SetNO(pt, new noTree(pt, 0, 3));
    }
    world.InitAfterLoad();

    auto ai = AIFactory::Create(AI::Info(AI::Type::Beowulf, AI::Level::Hard), curPlayer, world);
    // Use a synthetic model that always wants woodcutters: this test checks the wiring, not the
    // trained model (whose decisions on this tiny synthetic world are arbitrary).
    const boost::filesystem::path modelFile = WriteAlwaysBuildModel(
      beowulf::GameObserver(world, curPlayer, 0).BuildOrder().global.size(), BuildingType::Woodcutter);
    BOOST_TEST_REQUIRE(static_cast<beowulf::Beowulf&>(*ai).LoadBuildOrderModel(modelFile));
    boost::filesystem::remove(modelFile);

    const auto& buildingSites = world.GetPlayer(curPlayer).GetBuildingRegister().GetBuildingSites();
    for(unsigned gf = 0; gf < 4000;)
    {
        std::vector<gc::GameCommandPtr> aiGcs = ai->FetchGameCommands();
        for(unsigned i = 0; i < 5; i++, gf++)
        {
            em.ExecuteNextGF();
            ai->RunGF(em.GetCurrentGF(), i == 0);
        }
        for(gc::GameCommandPtr& gc : aiGcs)
            gc->Execute(world, curPlayer);

        if(buildingSites.size() >= 3)
            break;
    }

    BOOST_REQUIRE(buildingSites.size() >= 3);

    // Give the most recently queued site one more decision interval to be verified & connected.
    for(unsigned i = 0; i < 60; ++i)
    {
        em.ExecuteNextGF();
        ai->RunGF(em.GetCurrentGF(), i == 0);
    }
    // Twice: sites placed by the first batch only get their road commands (queued from the
    // BuildingSiteAdded notification) in the second one.
    for(unsigned i = 0; i < 2; ++i)
    {
        for(gc::GameCommandPtr& gc : ai->FetchGameCommands())
            gc->Execute(world, curPlayer);
    }

    for(const noBuildingSite* site : buildingSites)
        BOOST_TEST(IsConnectedToRoadNetwork(*site));
}

namespace {
/// Creates a woodcutter whose flag is connected to the HQ flag by a straight road to the east and
/// returns the woodcutter's position.
MapPoint CreateConnectedWoodcutter(GameWorld& world, unsigned char player, const MapPoint& hqPos)
{
    const MapPoint hqFlag = world.GetNeighbour(hqPos, Direction::SouthEast);
    const MapPoint flagPos = hqFlag + MapPoint(4, 0);
    const MapPoint bldPos = world.GetNeighbour(flagPos, Direction::NorthWest);
    BuildingFactory::CreateBuilding(world, BuildingType::Woodcutter, bldPos, player, Nation::Romans);
    world.BuildRoad(player, false, hqFlag, std::vector<Direction>(4, Direction::East));
    BOOST_REQUIRE(world.GetSpecObj<noFlag>(flagPos)->GetRoute(Direction::West));
    return bldPos;
}

void PublishNoResourcesAndExecute(GameWorld& world, AIPlayer& ai, unsigned char player, const MapPoint& pos,
                                  BuildingType type)
{
    world.GetNotifications().publish(BuildingNote(BuildingNote::NoRessources, player, pos, type));
    for(gc::GameCommandPtr& gc : ai.FetchGameCommands())
        gc->Execute(world, player);
}
} // namespace

namespace {
/// Runs a Beowulf whose BuildOrderModel always wants `wanted` until it has queued at least
/// `minSites` building sites (or `maxGF` passed) and returns the types of the sites.
std::multiset<BuildingType> RunAlwaysBuild(WorldWithGCExecution<1, 24, 22>& fixture, BuildingType wanted,
                                           bool expansionGuard, size_t minSites, unsigned maxGF = 4000)
{
    beowulf::Beowulf ai(fixture.curPlayer, fixture.world, AI::Level::Hard);
    const boost::filesystem::path modelFile = WriteAlwaysBuildModel(
      beowulf::GameObserver(fixture.world, fixture.curPlayer, 0).BuildOrder().global.size(), wanted);
    BOOST_TEST_REQUIRE(ai.LoadBuildOrderModel(modelFile));
    boost::filesystem::remove(modelFile);
    ai.SetExpansionGuardEnabled(expansionGuard);

    const auto& sites = fixture.world.GetPlayer(fixture.curPlayer).GetBuildingRegister().GetBuildingSites();
    for(unsigned gf = 0; gf < maxGF && sites.size() < minSites;)
    {
        std::vector<gc::GameCommandPtr> aiGcs = ai.FetchGameCommands();
        for(unsigned i = 0; i < 5; i++, gf++)
        {
            fixture.em.ExecuteNextGF();
            ai.RunGF(fixture.em.GetCurrentGF(), i == 0);
        }
        for(gc::GameCommandPtr& gc : aiGcs)
            gc->Execute(fixture.world, fixture.curPlayer);
    }
    std::multiset<BuildingType> types;
    for(const noBuildingSite* site : sites)
        types.insert(site->GetBuildingType());
    return types;
}
} // namespace

// ExpansionGuard: without a finished military building a model that only wants watchtowers gets a
// (single) barracks instead of any watchtower.
BOOST_FIXTURE_TEST_CASE(ExpansionGuardForcesCheapMilitaryFirst, BiggerWorldWithGCExecution)
{
    // Short enough for the barracks not to be finished (which would end the guard).
    const auto types = RunAlwaysBuild(*this, BuildingType::Watchtower, true, 2, 600);
    BOOST_TEST(types.count(BuildingType::Barracks) == 1u);
    BOOST_TEST(types.count(BuildingType::Watchtower) == 0u);
    BOOST_TEST(types.count(BuildingType::Fortress) == 0u);
}

BOOST_FIXTURE_TEST_CASE(ExpansionGuardCanBeDisabled, BiggerWorldWithGCExecution)
{
    const auto types = RunAlwaysBuild(*this, BuildingType::Watchtower, false, 1);
    BOOST_TEST(types.count(BuildingType::Barracks) == 0u);
    BOOST_TEST(types.count(BuildingType::Watchtower) >= 1u);
}

// Once a military building exists, the guard neither forces nor blocks anything.
BOOST_FIXTURE_TEST_CASE(ExpansionGuardInactiveWithMilitaryBuilding, BiggerWorldWithGCExecution)
{
    const MapPoint milPt = hqPos + MapPoint(4, 4);
    BOOST_TEST_REQUIRE(
      BuildingFactory::CreateBuilding(world, BuildingType::Barracks, milPt, curPlayer, Nation::Romans));
    world.RecalcBQAroundPointBig(milPt);
    BOOST_TEST_REQUIRE(!world.GetPlayer(curPlayer).GetBuildingRegister().GetMilitaryBuildings().empty());
    const auto types = RunAlwaysBuild(*this, BuildingType::Watchtower, true, 1);
    BOOST_TEST(types.count(BuildingType::Barracks) == 0u);
    BOOST_TEST(types.count(BuildingType::Watchtower) >= 1u);
}

// SupplyGuard rule: AIJH-like minimums, gated by game time, beer chain first.
BOOST_AUTO_TEST_CASE(SupplyGuardMissingTypes)
{
    using beowulf::SupplyGuard;
    using Types = std::vector<BuildingType>;
    BuildingCount counts{};
    BOOST_TEST(SupplyGuard::GetMissing(counts, SupplyGuard::MinesFromGf - 1).empty());
    BOOST_TEST((SupplyGuard::GetMissing(counts, SupplyGuard::MinesFromGf)
                == Types{BuildingType::Farm, BuildingType::CoalMine, BuildingType::IronMine}));
    // Sites count too; no brewery without a farm, the well comes first then.
    counts.buildingSites[BuildingType::Farm] = 1;
    counts.buildings[BuildingType::CoalMine] = 1;
    counts.buildings[BuildingType::IronMine] = 1;
    BOOST_TEST((SupplyGuard::GetMissing(counts, SupplyGuard::BeerFromGf).front() == BuildingType::Brewery));
    counts.buildingSites[BuildingType::Farm] = 0;
    BOOST_TEST((SupplyGuard::GetMissing(counts, SupplyGuard::BeerFromGf).front() == BuildingType::Well));
    // Everything there: nothing missing.
    for(const BuildingType bt : {BuildingType::Brewery, BuildingType::Ironsmelter, BuildingType::Armory,
                                 BuildingType::Mill, BuildingType::Bakery, BuildingType::GoldMine, BuildingType::Mint})
        counts.buildings[bt] = 1;
    counts.buildings[BuildingType::Well] = 2;
    counts.buildings[BuildingType::Farm] = 3;
    BOOST_TEST(
      (SupplyGuard::GetMissing(counts, SupplyGuard::BeerFromGf) == Types{BuildingType::CoalMine})); // for iron + gold
    counts.buildings[BuildingType::CoalMine] = 2;
    BOOST_TEST(SupplyGuard::GetMissing(counts, SupplyGuard::BeerFromGf).empty());
}

// SupplyGuard only acts after the first military building and retries each type only after
// RetryIntervalGf, so an unplaceable type doesn't block the others.
BOOST_FIXTURE_TEST_CASE(SupplyGuardForcing, BiggerWorldWithGCExecution)
{
    std::vector<gc::GameCommandPtr> gcs;
    const AIInterface aii(world, gcs, curPlayer);
    beowulf::SupplyGuard guard;
    const unsigned gf = beowulf::SupplyGuard::BeerFromGf;
    BOOST_TEST(!guard.GetForcedBuilding(aii, gf));

    const MapPoint milPt = hqPos + MapPoint(4, 4);
    BOOST_TEST_REQUIRE(
      BuildingFactory::CreateBuilding(world, BuildingType::Barracks, milPt, curPlayer, Nation::Romans));
    const auto forced = guard.GetForcedBuilding(aii, gf);
    BOOST_TEST_REQUIRE(forced.has_value());
    BOOST_TEST((*forced == BuildingType::Well));
    guard.NoteAttempt(*forced, gf);
    BOOST_TEST((*guard.GetForcedBuilding(aii, gf + 1) == BuildingType::Farm));
    BOOST_TEST((*guard.GetForcedBuilding(aii, gf + beowulf::SupplyGuard::RetryIntervalGf) == BuildingType::Well));
}

// A building without resources whose flag is a dead end is removed together with its flag/road.
namespace {
/// Runs Beowulf (without a BuildOrderModel, so it only manages settings) for 'numGFs' GFs, executing
/// its commands like the game loop does.
void RunBeowulfSettingsOnly(WorldWithGCExecution<1, 24, 22>& fixture, bool economyEnabled, unsigned numGFs)
{
    beowulf::Beowulf ai(fixture.curPlayer, fixture.world, AI::Level::Hard);
    BOOST_REQUIRE(!ai.LoadBuildOrderModel("/does/not/exist.bin"));
    ai.SetEconomyManagementEnabled(economyEnabled);
    for(unsigned gf = 0; gf < numGFs; ++gf)
    {
        std::vector<gc::GameCommandPtr> aiGcs = ai.FetchGameCommands();
        fixture.em.ExecuteNextGF();
        ai.RunGF(fixture.em.GetCurrentGF(), gf % 20 == 0);
        for(gc::GameCommandPtr& gc : aiGcs)
            gc->Execute(fixture.world, fixture.curPlayer);
    }
}
} // namespace

// The rule-based EconomyManager (port of AIJH's AdjustSettings) sets the military settings within
// its adjust interval: no frontier -> weak soldiers first (1 = 0), 3 = 5 (the defaults are 3 and 3).
BOOST_FIXTURE_TEST_CASE(EconomyManagerAdjustsMilitarySettings, BiggerWorldWithGCExecution)
{
    const GamePlayer& player = world.GetPlayer(curPlayer);
    BOOST_TEST_REQUIRE(player.GetMilitarySetting(1) == 3u);
    BOOST_TEST_REQUIRE(player.GetMilitarySetting(3) == 3u);

    RunBeowulfSettingsOnly(*this, true, 400);
    BOOST_TEST(player.GetMilitarySetting(1) == 0u);
    BOOST_TEST(player.GetMilitarySetting(3) == 5u);
    BOOST_TEST(player.GetMilitarySetting(7) == 8u);
}

BOOST_FIXTURE_TEST_CASE(EconomyManagerCanBeDisabled, BiggerWorldWithGCExecution)
{
    RunBeowulfSettingsOnly(*this, false, 400);
    const GamePlayer& player = world.GetPlayer(curPlayer);
    BOOST_TEST(player.GetMilitarySetting(1) == 3u);
    BOOST_TEST(player.GetMilitarySetting(3) == 3u);
}

BOOST_FIXTURE_TEST_CASE(NoResourcesDemolishesBuildingAndDeadEndFlag, BiggerWorldWithGCExecution)
{
    beowulf::Beowulf ai(curPlayer, world, AI::Level::Hard);
    const MapPoint bldPos = CreateConnectedWoodcutter(world, curPlayer, hqPos);
    const MapPoint flagPos = world.GetNeighbour(bldPos, Direction::SouthEast);

    PublishNoResourcesAndExecute(world, ai, curPlayer, bldPos, BuildingType::Woodcutter);

    BOOST_TEST(!world.GetSpecObj<noBuilding>(bldPos));
    BOOST_TEST(!world.GetSpecObj<noFlag>(flagPos));
}

// If the flag is still part of the road network (more than one other road), only the building goes.
BOOST_FIXTURE_TEST_CASE(NoResourcesKeepsFlagOfThroughRoad, BiggerWorldWithGCExecution)
{
    beowulf::Beowulf ai(curPlayer, world, AI::Level::Hard);
    const MapPoint bldPos = CreateConnectedWoodcutter(world, curPlayer, hqPos);
    const MapPoint flagPos = world.GetNeighbour(bldPos, Direction::SouthEast);
    world.BuildRoad(curPlayer, false, flagPos, std::vector<Direction>(2, Direction::East));

    PublishNoResourcesAndExecute(world, ai, curPlayer, bldPos, BuildingType::Woodcutter);

    BOOST_TEST(!world.GetSpecObj<noBuilding>(bldPos));
    BOOST_TEST(world.GetSpecObj<noFlag>(flagPos));
}

// Woodcutters close to a forester are kept, since the forester will replant (same rule as AIJH).
BOOST_FIXTURE_TEST_CASE(NoResourcesKeepsWoodcutterNearForester, BiggerWorldWithGCExecution)
{
    beowulf::Beowulf ai(curPlayer, world, AI::Level::Hard);
    const MapPoint bldPos = CreateConnectedWoodcutter(world, curPlayer, hqPos);
    BuildingFactory::CreateBuilding(world, BuildingType::Forester, bldPos + MapPoint(0, 4), curPlayer, Nation::Romans);

    PublishNoResourcesAndExecute(world, ai, curPlayer, bldPos, BuildingType::Woodcutter);

    BOOST_TEST(world.GetSpecObj<noBuilding>(bldPos));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(BeowulfGameObserver)

using BiggerWorldWithGCExecution = WorldWithGCExecution<1, 24, 22>;

// All global features are normalized to [0, 1]; candidate features to [0, 1] or -1 ("not applicable").
BOOST_FIXTURE_TEST_CASE(FeaturesAreNormalized, BiggerWorldWithGCExecution)
{
    // Some military buildings (occupied or not) and a usual building without worker
    BOOST_REQUIRE(BuildingFactory::CreateBuilding(world, BuildingType::Barracks, hqPos + MapPoint(4, 0), curPlayer,
                                                  Nation::Romans));
    BOOST_REQUIRE(BuildingFactory::CreateBuilding(world, BuildingType::Woodcutter, hqPos + MapPoint(-4, 0), curPlayer,
                                                  Nation::Romans));

    const beowulf::GameObserver observer(world, curPlayer, 1234);
    const beowulf::Observation buildOrder = observer.BuildOrder();
    // generic (4) + inventory (40 goods + 38 jobs) + buildings (2 * 39 + 1) + territory (15) + military (16)
    // + economy (4), see extras/beowulf/common/feature_names.py
    BOOST_TEST(buildOrder.global.size() == 196u);
    for(const float value : buildOrder.global)
        BOOST_TEST((value >= 0.f && value <= 1.f));

    const beowulf::Observation buildLocations = observer.BuildLocations(BuildingType::Woodcutter);
    BOOST_TEST(buildLocations.global.size() == 84u);
    for(const float value : buildLocations.global)
        BOOST_TEST((value >= 0.f && value <= 1.f));
    BOOST_TEST_REQUIRE(buildLocations.numCandidates > 0u);
    for(const float value : buildLocations.candidates)
        BOOST_TEST(((value >= 0.f && value <= 1.f) || value == -1.f));
}

BOOST_AUTO_TEST_SUITE_END()
