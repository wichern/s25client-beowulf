// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/BuildLocations.h"
#include "ai/beowulf/RoadBuilder.h"
#include "ai/beowulf/Beowulf.h"
#include "AsciiMap.h"
#include "factories/AIFactory.h"
#include "buildings/nobHQ.h"
#include "buildings/noBuildingSite.h"
#include "gameData/BuildingProperties.h"
#include "network/GameMessage_Chat.h"
#include "nodeObjs/noTree.h"
#include "worldFixtures/WorldWithGCExecution.h"
#include <boost/test/unit_test.hpp>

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
        for (const MapPoint& pt : bl.Get(BuildingQuality::Hut)) {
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
        for (const MapPoint& pt : bl.Get(BuildingQuality::Hut)) {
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
        for (const MapPoint& pt : bl.Get(BuildingQuality::Hut)) {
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
    BOOST_REQUIRE(builder.FindConnectionToNearestFlag({20, 12}, &route, beowulf::RoadBuilder::ShortestTwoSegmentFlags, &flags));
    world.BuildRoad(beowulf->GetPlayerId(), false, {20, 12}, route);
    for (const auto& flag : flags)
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
    BOOST_REQUIRE(builder_anticipated.FindConnectionToNearestFlag({20, 10}, &route, beowulf::RoadBuilder::ShortestNoFlags));
    world.SetFlag({20, 10}, beowulf->GetPlayerId());
    world.BuildRoad(beowulf->GetPlayerId(), false, {20, 10}, route);
    
    map.clear();
    map.drawPlayer(beowulf->GetPlayerId());
    map.write();
}

BOOST_AUTO_TEST_SUITE_END()

//-----------------------------------------------------------------------------

namespace {
/// A building site's flag always has a route to the building itself (Direction::NorthWest, set up
/// by noBaseBuilding's constructor). Any *other* route means Beowulf successfully connected the site
/// to the road network (see Beowulf::TryConnectPendingBuildingSite).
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
    for(gc::GameCommandPtr& gc : ai->FetchGameCommands())
        gc->Execute(world, curPlayer);

    for(const noBuildingSite* site : buildingSites)
        BOOST_TEST(IsConnectedToRoadNetwork(*site));
}

BOOST_AUTO_TEST_SUITE_END()
