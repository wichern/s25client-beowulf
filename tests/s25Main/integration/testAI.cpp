// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PointOutput.h"
#include "RttrForeachPt.h"
#include "ai/AIPlayer.h"
#include "ai/aijh/AIConstruction.h"
#include "ai/aijh/AIPlayerJH.h"
#include "buildings/noBuilding.h"
#include "buildings/noBuildingSite.h"
#include "buildings/nobBaseWarehouse.h"
#include "buildings/nobMilitary.h"
#include "factories/AIFactory.h"
#include "factories/BuildingFactory.h"
#include "helpers/EnumRange.h"
#include "helpers/containerUtils.h"
#include "network/GameMessage_Chat.h"
#include "notifications/NodeNote.h"
#include "worldFixtures/WorldWithGCExecution.h"
#include "worldFixtures/terrainHelpers.h"
#include "nodeObjs/noFlag.h"
#include "nodeObjs/noTree.h"
#include "gameTypes/GameTypesOutput.h"
#include "gameTypes/MineResourceBehavior.h"
#include "gameTypes/Resource.h"
#include "gameData/BuildingProperties.h"
#include "gameData/MilitaryConsts.h"
#include "gameData/WorldDescription.h"
#include "rttr/test/random.hpp"
#include <boost/test/unit_test.hpp>
#include <functional>
#include <memory>
#include <set>

namespace {
// We need border land
using BiggerWorldWithGCExecution = WorldWithGCExecution<1, 24, 22>;
using EmptyWorldFixture1P = WorldFixture<CreateEmptyWorld, 1>;
using EmptyWorldFixture2P = WorldFixture<CreateEmptyWorld, 2>;

template<class T_Col>
inline bool containsBldType(const T_Col& collection, BuildingType type)
{
    return helpers::containsIf(collection,
                               [type](const noBaseBuilding* bld) { return bld->getBuildingType() == type; });
}

inline bool playerHasBld(const GamePlayer& player, BuildingType type)
{
    const BuildingRegister& blds = player.getBuildingRegister();
    if(containsBldType(blds.getBuildingSites(), type))
        return true;
    if(BuildingProperties::isMilitary(type))
        return containsBldType(blds.getMilitaryBuildings(), type);
    if(BuildingProperties::isWareHouse(type)) // Includes harbors
        return containsBldType(blds.getStorehouses(), type);
    return !blds.getBuildings(type).empty();
}

DescIdx<TerrainDesc> getMineableTerrain(const WorldDescription& desc)
{
    const auto terrain = desc.terrain.find([](const TerrainDesc& t) { return t.is(ETerrain::Mineable); });
    BOOST_TEST_REQUIRE(terrain);
    return terrain;
}

void makeWorldMineable(GameWorld& world)
{
    const DescIdx<TerrainDesc> mineableTerrain = getMineableTerrain(world.getDescription());
    RTTR_FOREACH_PT(MapPoint, world.getSize())
    {
        MapNode& node = world.getNodeWriteable(pt);
        node.t1 = node.t2 = mineableTerrain;
        node.resources = Resource();
    }
    world.initAfterLoad();
}

// Mark every node as a usable, owned, reachable build spot so the AI's position search only depends on the
// mine resource behavior under test and not on unrelated terrain/ownership state.
void initAIJhNodes(AIJH::AIPlayerJH& aijh, const GameWorld& world, const unsigned player)
{
    RTTR_FOREACH_PT(MapPoint, world.getSize())
    {
        AIJH::Node& node = aijh.getAINode(pt);
        node.bq = world.getBQ(pt, player);
        node.owned = true;
        node.reachable = true;
        node.farmed = false;
    }
}

struct MockAI final : public AIPlayer
{
    MockAI(unsigned char playerId, const GameWorldBase& gwb, const AI::Level level) : AIPlayer(playerId, gwb, level) {}
    // LCOV_EXCL_START
    void runGF(unsigned /*gf*/, bool /*gfisnwf*/) override {}
    void onChatMessage(unsigned /*sendPlayerId*/, ChatDestination, const std::string& /*msg*/) override {}
    // LCOV_EXCL_STOP
};
} // namespace

// Note game command execution is emulated to be like the ones send via network:
// Run "Network Frame" then execute GCs from last NWF
// Also use "HARD" AI for faster execution
BOOST_AUTO_TEST_SUITE(AI)

BOOST_FIXTURE_TEST_CASE(PlayerHasBld_IsCorrect, EmptyWorldFixture1P)
{
    const GamePlayer& player = world.getPlayer(0);
    BOOST_TEST(playerHasBld(player, BuildingType::Headquarters));
    MapPoint pos = player.getHQPos();
    for(const auto bld : {BuildingType::Woodcutter, BuildingType::Barracks, BuildingType::Storehouse})
    {
        pos = world.makeMapPoint(pos + Position(2, 0));
        BOOST_TEST_INFO(bld);
        BOOST_TEST(!playerHasBld(player, bld));
        BuildingFactory::createBuilding(world, bld, pos, player.getPlayerId(), Nation::Romans);
        BOOST_TEST_INFO(bld);
        BOOST_TEST(playerHasBld(player, bld));
    }
}

BOOST_FIXTURE_TEST_CASE(AIChat, EmptyWorldFixture2P)
{
    MockAI ai(1, world, AI::Level::Easy);
    ai.getAIInterface().chat("Hello players!");
    ai.getAIInterface().chat("2nd Message!", ChatDestination::Allies);
    const auto msgs = ai.getAIInterface().fetchChatMessages();
    BOOST_TEST_REQUIRE(msgs.size() == 2u);
    BOOST_TEST(msgs[0]->player == 1u);
    BOOST_TEST(msgs[0]->destination == ChatDestination::All);
    BOOST_TEST(msgs[0]->text == "Hello players!");
    BOOST_TEST(msgs[1]->player == 1u);
    BOOST_TEST(msgs[1]->destination == ChatDestination::Allies);
    BOOST_TEST(msgs[1]->text == "2nd Message!");
    // Messages cleared by first call
    BOOST_TEST(ai.getAIInterface().fetchChatMessages().empty());
    // Can readd
    const auto dest = rttr::test::randomEnum<ChatDestination>();
    ai.getAIInterface().chat("Hello again!", dest);
    // Iterate just like in executeNWF function
    for(auto& msg : ai.getAIInterface().fetchChatMessages())
    {
        BOOST_TEST(msg->player == 1u);
        BOOST_TEST(msg->destination == dest);
        BOOST_TEST(msg->text == "Hello again!");
    }
}

BOOST_FIXTURE_TEST_CASE(GetHeadquarter_AfterHQDestroyed, EmptyWorldFixture2P)
{
    MockAI ai(1, world, AI::Level::Easy);
    BOOST_TEST(ai.getAIInterface().getHeadquarter());
    world.destroyNO(world.getPlayer(1).getHQPos());
    // HQ position is invalid now, must not be used to access the world
    BOOST_TEST(!ai.getAIInterface().getHeadquarter());
}

BOOST_FIXTURE_TEST_CASE(KeepBQUpdated, BiggerWorldWithGCExecution)
{
    addStartResources();
    // Place some trees to reduce BQ at some points
    RTTR_FOREACH_PT(MapPoint, world.getSize())
    {
        if(pt.x % 4 == 0 && pt.y % 2 == 0 && world.getNode(pt).bq == BuildingQuality::Castle
           && world.calcDistance(pt, hqPos) > 6)
            world.setNO(pt, new noTree(pt, 0, 3));
    }
    world.initAfterLoad();

    auto ai = AIFactory::create(AI::Info(AI::Type::Default, AI::Level::Hard), curPlayer, world);
    const AIJH::AIPlayerJH& aijh = static_cast<AIJH::AIPlayerJH&>(*ai);

    const auto assertBqEqualOnWholeMap = [this, &aijh](const unsigned lineNr) {
        BOOST_TEST_CONTEXT("Line #" << lineNr)
        RTTR_FOREACH_PT(MapPoint, world.getSize())
        {
            BOOST_TEST_INFO(pt);
            BOOST_TEST(this->world.getBQ(pt, curPlayer) == aijh.getAINode(pt).bq);
        }
    };
    const auto assertBqEqualAround = [this, &aijh](const unsigned lineNr, MapPoint pt, unsigned radius) {
        BOOST_TEST_CONTEXT("Line #" << lineNr)
        world.checkPointsInRadius(
          pt, radius,
          [&](const MapPoint curPt, unsigned) {
              BOOST_TEST_INFO(curPt);
              BOOST_TEST(this->world.getBQ(curPt, curPlayer) == aijh.getAINode(curPt).bq);
              return false;
          },
          true);
    };

    // 100GFs for initialization
    for(unsigned gf = 0; gf < 100; ++gf)
    {
        em.executeNextGF();
        ai->runGF(em.getCurrentGF(), true);
    }
    assertBqEqualOnWholeMap(__LINE__);

    // Set and destroy flag everywhere possible
    std::vector<MapPoint> possibleFlagNodes;
    RTTR_FOREACH_PT(MapPoint, world.getSize())
    {
        if(world.getBQ(pt, curPlayer) != BuildingQuality::Nothing && !world.isFlagAround(pt))
            possibleFlagNodes.push_back(pt);
    }
    for(const MapPoint flagPos : possibleFlagNodes)
    {
        this->SetFlag(flagPos);
        BOOST_TEST_REQUIRE(world.getSpecObj<noFlag>(flagPos));
        em.executeNextGF();
        ai->runGF(em.getCurrentGF(), true);
        assertBqEqualAround(__LINE__, flagPos, 3);

        this->DestroyFlag(flagPos);
        BOOST_TEST_REQUIRE(!world.getSpecObj<noFlag>(flagPos));
        em.executeNextGF();
        ai->runGF(em.getCurrentGF(), true);
        assertBqEqualAround(__LINE__, flagPos, 3);
    }

    // Build road
    const MapPoint flagPos = world.makeMapPoint(world.getNeighbour(hqPos, Direction::SouthEast) + Position(4, 0));
    this->BuildRoad(world.getNeighbour(hqPos, Direction::SouthEast), false, std::vector<Direction>(4, Direction::East));
    BOOST_TEST_REQUIRE(world.getSpecObj<noFlag>(flagPos)->getRoute(Direction::West));
    em.executeNextGF();
    ai->runGF(em.getCurrentGF(), true);
    assertBqEqualAround(__LINE__, flagPos, 6);

    // Destroy road and flag
    this->DestroyFlag(flagPos);
    em.executeNextGF();
    ai->runGF(em.getCurrentGF(), true);
    assertBqEqualAround(__LINE__, flagPos, 6);

    // Build building
    const MapPoint bldPos = world.makeMapPoint(hqPos + Position(5, 0));
    this->SetBuildingSite(bldPos, BuildingType::Barracks);
    BOOST_TEST_REQUIRE(world.getSpecObj<noBuildingSite>(bldPos));
    em.executeNextGF();
    ai->runGF(em.getCurrentGF(), true);
    assertBqEqualAround(__LINE__, bldPos, 6);

    this->BuildRoad(world.getNeighbour(bldPos, Direction::SouthEast), false,
                    std::vector<Direction>(5, Direction::West));
    em.executeNextGF();
    ai->runGF(em.getCurrentGF(), true);
    RTTR_EXEC_TILL(2000, world.getSpecObj<noBuilding>(bldPos));
    em.executeNextGF();
    ai->runGF(em.getCurrentGF(), false);
    assertBqEqualOnWholeMap(__LINE__);

    // Gain land
    const nobMilitary* bld = world.getSpecObj<nobMilitary>(bldPos);
    for(unsigned i = 0; i < 500; i++)
    {
        em.executeNextGF();
        ai->runGF(em.getCurrentGF(), false);
        if(bld->getNumTroops() > 0u)
            break;
    }
    BOOST_TEST_REQUIRE(bld->getNumTroops() > 0u);
    assertBqEqualOnWholeMap(__LINE__);

    // Move the boundary by one node
    std::set<MapPoint, MapPointLess> outerBoundaryNodes;
    std::vector<MapPoint> borderNodes;
    RTTR_FOREACH_PT(MapPoint, world.getSize())
    {
        if(world.isBorderNode(pt, curPlayer + 1))
        {
            borderNodes.push_back(pt);
            world.checkPointsInRadius(
              pt, 1,
              [&outerBoundaryNodes, &world = this->world, curPlayer = this->curPlayer](const MapPoint curPt, unsigned) {
                  if(world.getNode(curPt).owner != curPlayer + 1)
                      outerBoundaryNodes.insert(curPt);
                  return false;
              },
              false);
        }
    }
    // Once to outside
    for(const MapPoint pt : outerBoundaryNodes)
        world.setOwner(pt, curPlayer + 1);
    world.recalcBorderStones(Position(0, 0), Extent(world.getSize()));
    for(const MapPoint pt : outerBoundaryNodes)
        world.getNotifications().publish(NodeNote(NodeNote::Owner, pt));
    em.executeNextGF();
    ai->runGF(em.getCurrentGF(), false);
    assertBqEqualOnWholeMap(__LINE__);

    // And back
    for(const MapPoint pt : outerBoundaryNodes)
        world.setOwner(pt, 0);
    world.recalcBorderStones(Position(0, 0), Extent(world.getSize()));
    for(const MapPoint pt : outerBoundaryNodes)
        world.getNotifications().publish(NodeNote(NodeNote::Owner, pt));
    em.executeNextGF();
    ai->runGF(em.getCurrentGF(), false);
    assertBqEqualOnWholeMap(__LINE__);

    // And once to inside
    for(const MapPoint pt : borderNodes)
        world.setOwner(pt, 0);
    world.recalcBorderStones(Position(0, 0), Extent(world.getSize()));
    for(const MapPoint pt : borderNodes)
        world.getNotifications().publish(NodeNote(NodeNote::Owner, pt));
    em.executeNextGF();
    ai->runGF(em.getCurrentGF(), false);
    assertBqEqualOnWholeMap(__LINE__);
}

BOOST_FIXTURE_TEST_CASE(BuildWoodIndustry, WorldWithGCExecution<1>)
{
    // Place a few trees
    for(const MapPoint& pt : world.getPointsInRadius(hqPos + MapPoint(4, 0), 2))
    {
        if(!world.getNode(pt).obj)
            world.setNO(pt, new noTree(pt, 0, 3));
    }
    world.initAfterLoad();

    const GamePlayer& player = world.getPlayer(curPlayer);
    auto ai = AIFactory::create(AI::Info(AI::Type::Default, AI::Level::Hard), curPlayer, world);
    // Build a woodcutter, sawmill and forester at some point
    for(unsigned gf = 0; gf < 2000;)
    {
        std::vector<gc::GameCommandPtr> aiGcs = ai->fetchGameCommands();
        for(unsigned i = 0; i < 5; i++, gf++)
        {
            em.executeNextGF();
            ai->runGF(em.getCurrentGF(), i == 0);
        }
        for(gc::GameCommandPtr& gc : aiGcs)
        {
            gc->execute(world, curPlayer);
        }
        if(playerHasBld(player, BuildingType::Sawmill) && playerHasBld(player, BuildingType::Woodcutter)
           && playerHasBld(player, BuildingType::Forester))
            break;
    }
    BOOST_TEST(playerHasBld(player, BuildingType::Sawmill));
    BOOST_TEST(playerHasBld(player, BuildingType::Woodcutter));
    BOOST_TEST(playerHasBld(player, BuildingType::Forester));
}

namespace {
void forceExpansion(const GamePlayer& player, GameWorld& world)
{
    // No space for saw mill due to altitude diff of 3 in range 2 -> Huts only
    for(unsigned y = 0; y < world.getHeight(); y += 2)
    {
        for(unsigned x = 0; x < world.getWidth(); x += 2)
            world.changeAltitude(MapPoint(x, y), 13);
    }
    RTTR_FOREACH_PT(MapPoint, world.getSize())
    {
        BOOST_TEST_REQUIRE(world.getBQ(pt, player.getPlayerId()) <= BuildingQuality::Hut);
    }
}

void runUntilMilitaryBuildingSiteFound(TestEventManager& em, unsigned curPlayer, GameWorld& world,
                                       const std::list<noBuildingSite*>& bldSites)
{
    auto ai = AIFactory::create(AI::Info(AI::Type::Default, AI::Level::Hard), curPlayer, world);
    for(unsigned gf = 0; gf < 2000;)
    {
        std::vector<gc::GameCommandPtr> aiGcs = ai->fetchGameCommands();
        for(unsigned i = 0; i < 5; i++, gf++)
        {
            em.executeNextGF();
            ai->runGF(em.getCurrentGF(), i == 0);
        }
        for(gc::GameCommandPtr& gc : aiGcs)
        {
            gc->execute(world, curPlayer);
        }
        if(containsBldType(bldSites, BuildingType::Barracks) || containsBldType(bldSites, BuildingType::Guardhouse))
            break;
    }
}
} // namespace

BOOST_FIXTURE_TEST_CASE(ExpandWhenNoSpace, BiggerWorldWithGCExecution)
{
    const auto& player = world.getPlayer(curPlayer);
    const auto& bldSites = player.getBuildingRegister().getBuildingSites();

    forceExpansion(player, world);
    runUntilMilitaryBuildingSiteFound(em, curPlayer, world, bldSites);

    BOOST_TEST_REQUIRE(
      (containsBldType(bldSites, BuildingType::Barracks) || containsBldType(bldSites, BuildingType::Guardhouse)));
}

BOOST_FIXTURE_TEST_CASE(DoNotBuildMilitaryBuildingsWithinComputerBarrier, BiggerWorldWithGCExecution)
{
    const auto& player = world.getPlayer(curPlayer);
    const auto& bldSites = player.getBuildingRegister().getBuildingSites();

    const auto& barrierPt = player.getHQPos();
    constexpr auto radius = HQ_RADIUS;

    world.setComputerBarrier(barrierPt, radius);
    forceExpansion(player, world);
    runUntilMilitaryBuildingSiteFound(em, curPlayer, world, bldSites);

    BOOST_TEST_REQUIRE(
      !(containsBldType(bldSites, BuildingType::Barracks) || containsBldType(bldSites, BuildingType::Guardhouse)));
}

BOOST_FIXTURE_TEST_CASE(DoBuildMilitaryBuildingsOutsideComputerBarrier, BiggerWorldWithGCExecution)
{
    const auto& player = world.getPlayer(curPlayer);
    const auto& bldSites = player.getBuildingRegister().getBuildingSites();

    auto barrierPt = player.getHQPos();
    // move barrier 2 tiles west of HQ, now military buildings should be buildable to the east
    barrierPt.x -= 2;
    constexpr auto radius = HQ_RADIUS;

    world.setComputerBarrier(barrierPt, radius);
    forceExpansion(player, world);
    runUntilMilitaryBuildingSiteFound(em, curPlayer, world, bldSites);

    BOOST_TEST_REQUIRE(
      (containsBldType(bldSites, BuildingType::Barracks) || containsBldType(bldSites, BuildingType::Guardhouse)));

    for(noBuildingSite* bldSite : bldSites)
        BOOST_TEST_REQUIRE(!world.checkPointsInRadius(
          barrierPt, radius,
          [bldSite](const MapPoint& pt, unsigned) {
              const auto type = bldSite->getBuildingType();
              return (type == BuildingType::Barracks || type == BuildingType::Guardhouse) && pt == bldSite->getPos();
          },
          true));
}

namespace {
/// Run the AI like the game does (commands of one NWF executed after it), for at most maxGf GFs or until done().
template<class T_Done>
void runAI(AIPlayer& ai, TestEventManager& em, GameWorld& world, unsigned playerId, unsigned maxGf, T_Done done)
{
    for(unsigned gf = 0; gf < maxGf;)
    {
        std::vector<gc::GameCommandPtr> aiGcs = ai.fetchGameCommands();
        for(unsigned i = 0; i < 5; i++, gf++)
        {
            em.executeNextGF();
            ai.runGF(em.getCurrentGF(), i == 0);
        }
        for(gc::GameCommandPtr& gc : aiGcs)
            gc->execute(world, playerId);
        if(done())
            break;
    }
}
} // namespace

namespace {
/// An AIJH whose decision points are replaced by test callbacks (unset ones keep AIJH's rules).
class DecidingAIJH : public AIJH::AIPlayerJH
{
public:
    using AIPlayerJH::AIPlayerJH;
    std::function<bool(BuildingType)> wanted;
    std::function<helpers::OptionalEnum<BuildingType>()> militaryType;
    std::function<MapPoint(BuildingType, MapPoint)> position;
    std::vector<BuildingType> ordered;
    unsigned numRunGF = 0;

protected:
    void onRunGF(unsigned) override { ++numRunGF; }
    bool isBuildingWanted(BuildingType type) const override
    {
        return wanted ? wanted(type) : AIPlayerJH::isBuildingWanted(type);
    }
    helpers::OptionalEnum<BuildingType> chooseMilitaryBuildingType(MapPoint pt) override
    {
        return militaryType ? militaryType() : AIPlayerJH::chooseMilitaryBuildingType(pt);
    }
    MapPoint chooseBuildingPosition(BuildingType type, MapPoint aijhChoice) override
    {
        return position ? position(type, aijhChoice) : aijhChoice;
    }
    void onConstructionOrdered(BuildingType type, MapPoint) override { ordered.push_back(type); }
};
} // namespace

// The decision points AIs built on AIJH (beowulf::Beowulf) override: chooseBuildingPosition replaces or
// vetoes the spot AIJH found, and is only consulted when AIJH found one.
BOOST_FIXTURE_TEST_CASE(DecisionPoint_ChooseBuildingPosition, WorldWithGCExecution<1>)
{
    DecidingAIJH aijh(curPlayer, world, AI::Level::Hard);
    runAI(aijh, em, world, curPlayer, 10, [] { return false; }); // let the AI initialize its maps

    const MapPoint aijhSpot = aijh.findPositionForBuildingAround(BuildingType::Sawmill, hqPos);
    BOOST_TEST_REQUIRE(aijhSpot.isValid());

    unsigned calls = 0;
    const MapPoint replacement = hqPos + MapPoint(3, 3);
    aijh.position = [&](BuildingType type, MapPoint aijhChoice) {
        ++calls;
        BOOST_TEST(type == BuildingType::Sawmill);
        BOOST_TEST(aijhChoice == aijhSpot);
        return replacement;
    };
    BOOST_TEST(aijh.findPositionForBuildingAround(BuildingType::Sawmill, hqPos) == replacement);
    BOOST_TEST(calls == 1u);

    // An invalid result vetoes the spot.
    aijh.position = [&](BuildingType, MapPoint) {
        ++calls;
        return MapPoint::invalid();
    };
    BOOST_TEST(!aijh.findPositionForBuildingAround(BuildingType::Sawmill, hqPos).isValid());
    BOOST_TEST(calls == 2u);

    // Not consulted when AIJH itself has no spot (no storehouse within 15 of the HQ).
    BOOST_TEST(!aijh.findPositionForBuildingAround(BuildingType::Storehouse, hqPos).isValid());
    BOOST_TEST(calls == 2u);
}

// isBuildingWanted and chooseMilitaryBuildingType decide what AIJH builds; onConstructionOrdered and
// onRunGF are called.
BOOST_FIXTURE_TEST_CASE(DecisionPoint_WhatToBuild, WorldWithGCExecution<1>)
{
    for(const MapPoint& pt : world.getPointsInRadius(hqPos + MapPoint(4, 0), 2))
    {
        if(!world.getNode(pt).obj)
            world.setNO(pt, new noTree(pt, 0, 3));
    }
    world.initAfterLoad();

    const GamePlayer& player = world.getPlayer(curPlayer);
    DecidingAIJH aijh(curPlayer, world, AI::Level::Hard);
    // Only woodcutters and no military building at all; plain AIJH would also build a sawmill, a forester
    // and expand (see BuildWoodIndustry).
    aijh.wanted = [](BuildingType type) { return type == BuildingType::Woodcutter; };
    aijh.militaryType = [] { return std::nullopt; };

    runAI(aijh, em, world, curPlayer, 2000, [] { return false; });

    BOOST_TEST(aijh.numRunGF == 2000u);
    BOOST_TEST(playerHasBld(player, BuildingType::Woodcutter));
    BOOST_TEST(!playerHasBld(player, BuildingType::Sawmill));
    BOOST_TEST(!playerHasBld(player, BuildingType::Forester));
    for(const BuildingType type : BuildingProperties::militaryBldTypes)
        BOOST_TEST(!playerHasBld(player, type));
    BOOST_TEST_REQUIRE(!aijh.ordered.empty());
    for(const BuildingType type : aijh.ordered)
        BOOST_TEST(type == BuildingType::Woodcutter);
}

BOOST_AUTO_TEST_SUITE_END()
