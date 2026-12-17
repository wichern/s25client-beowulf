// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "HeadlessGame.h"
#include "AsciiMap.h"
#include "EventManager.h"
#include "FindWhConditions.h"
#include "GamePlayer.h"
#include "GlobalGameSettings.h"
#include "PlayerInfo.h"
#include "RttrForeachPt.h"
#include "Savegame.h"
#include "Ware.h"
#include "addons/const_addons.h"
#include "ai/beowulf/Beowulf.h"
#include "ai/beowulf/GameObserver.h"
#include "buildings/nobBaseWarehouse.h"
#include "buildings/nobMilitary.h"
#include "buildings/nobUsual.h"
#include "factories/AIFactory.h"
#include "figures/nofFarmhand.h"
#include "figures/nofPassiveSoldier.h"
#include "helpers/EnumRange.h"
#include "network/PlayerGameCommands.h"
#include "notifications/ArmoryDiagnostics.h"
#include "notifications/ArmoryNote.h"
#include "notifications/BrewingNote.h"
#include "notifications/BuildingNote.h"
#include "notifications/BuildingRemovalNote.h"
#include "notifications/MilitaryDefenseNote.h"
#include "notifications/RecruitmentNote.h"
#include "notifications/SupplyProducerNote.h"
#include "notifications/ToolWorkNote.h"
#include "world/GameWorld.h"
#include "world/MapLoader.h"
#include "nodeObjs/noTree.h"
#include "gameTypes/MapInfo.h"
#include "gameTypes/RoadPathDirection.h"
#include "gameTypes/StatisticTypes.h"
#include "gameData/BuildingConsts.h"
#include "gameData/BuildingProperties.h"
#include "gameData/GameConsts.h"
#include "gameData/JobConsts.h"
#include "gameData/MilitaryConsts.h"
#include "s25util/colors.h"
#include <boost/nowide/fstream.hpp>
#include <boost/nowide/iostream.hpp>
#include <set>
#ifdef __linux__
#    include <cerrno>
#    include <sys/wait.h>
#    include <unistd.h>
#endif
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numeric>
#include <optional>
#include <sstream>
#include <string_view>
#ifdef WIN32
#    include "Windows.h"
#endif

std::vector<PlayerInfo> generatePlayerInfo(const std::vector<AI::Info>& ais);
std::string toString(const std::chrono::milliseconds& time);
std::string humanReadableNumber(unsigned num);

/// How often the live progress display is refreshed. Kept short so that even fast games (which
/// can process thousands of GF per second) still show a few intermediate frames instead of
/// jumping straight from 0% to ~100% between the first and only redraw.
constexpr auto kProgressReportInterval = std::chrono::milliseconds(100);

namespace bfs = boost::filesystem;
namespace bnw = boost::nowide;

using bfs::canonical;

#ifdef WIN32
HANDLE setupStdOut();
#endif

#if defined(__MINGW32__) && !defined(__clang__)
void printConsole(const char* fmt, ...) __attribute__((format(gnu_printf, 1, 2)));
#elif defined __GNUC__
void printConsole(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
#else
void printConsole(const char* fmt, ...);
#endif

HeadlessGame::HeadlessGame(const GlobalGameSettings& ggs, const bfs::path& map, const std::vector<AI::Info>& ais,
                           const bfs::path& luaPath)
    : map_(map), game_(ggs, std::make_unique<EventManager>(0), generatePlayerInfo(ais)), world_(game_.world_),
      em_(*static_cast<EventManager*>(game_.em_.get()))
{
    MapLoader loader(world_);
    if(!loader.load(map))
        throw std::runtime_error("Could not load " + map.string());
    MapLoader::setupResources(world_);

    if(!luaPath.empty())
    {
        if(!loader.loadLuaScript(game_, localState_, luaPath))
            throw std::runtime_error("Failed to load Lua script: " + luaPath.string());
        world_.getLua().setSuppressStdout(true);
        luaPath_ = luaPath;
        bnw::cout << "Lua script loaded: " << luaPath << '\n';
    }

    players_.clear();
    for(unsigned playerId = 0; playerId < world_.getNumPlayers(); ++playerId)
        players_.push_back(
          AIFactory::create(world_.getPlayer(playerId).aiInfo, playerId, world_, AIFactory::Profile::Training));

    world_.initAfterLoad();
    subBuildingNotes_ = world_.getNotifications().subscribe<BuildingNote>([this](const BuildingNote& note) {
        if(note.type == BuildingNote::Lost && note.player < lostMilitaryBuildings_.size())
            ++lostMilitaryBuildings_[note.player];
        const bool brewing = isBrewingSupplyProducer(note.bld);
        if(isSupplyProducer(note.bld) && (brewing ? bool(subBreweryOrders_) : traceRegularSupply_))
        {
            const char* event = nullptr;
            switch(note.type)
            {
                case BuildingNote::BuildingSiteAdded: event = "site_added"; break;
                case BuildingNote::SetBuildingSiteFailed: event = "site_rejected"; break;
                case BuildingNote::Constructed: event = "constructed"; break;
                case BuildingNote::Destroyed: event = "destroyed"; break;
                case BuildingNote::NoRessources: event = "out_of_resource"; break;
                default: break;
            }
            if(event)
            {
                std::ostringstream out;
                out << "{\"event\":\"" << event << "\",\"gf\":" << em_.getCurrentGF() << ",\"player\":" << note.player
                    << ",\"type\":" << static_cast<unsigned>(note.bld) << ",\"x\":" << note.pos.x
                    << ",\"y\":" << note.pos.y << "}";
                auto& events = brewing ? brewingEvents_ : supplyProducerEvents_;
                events.push_back(out.str());
            }
        }
        if(!subArmoryNotes_ || note.bld != BuildingType::Armory)
            return;
        switch(note.type)
        {
            case BuildingNote::BuildingSiteAdded: recordArmoryEvent(note.player, note.pos, "site_added"); break;
            case BuildingNote::SetBuildingSiteFailed: recordArmoryEvent(note.player, note.pos, "site_rejected"); break;
            case BuildingNote::Constructed: recordArmoryEvent(note.player, note.pos, "constructed"); break;
            case BuildingNote::Destroyed: recordArmoryEvent(note.player, note.pos, "destroyed"); break;
            default: break;
        }
    });
}

HeadlessGame::~HeadlessGame()
{
    close();
}

void HeadlessGame::traceArmories()
{
    subArmoryNotes_ = world_.getNotifications().subscribe<ArmoryNote>([this](const ArmoryNote& note) {
        const auto record = [&](const char* event) {
            recordArmoryEvent(note.player, note.pos, event, note.ware, note.inputsReady);
        };
        switch(note.type)
        {
            case ArmoryNote::Authorized: record("authorized"); break;
            case ArmoryNote::Queued: record("queued"); break;
            case ArmoryNote::WorkerAssigned: record("worker_assigned"); break;
            case ArmoryNote::WorkerArrived: record("worker_arrived"); break;
            case ArmoryNote::WorkerLost: record("worker_lost"); break;
            case ArmoryNote::InputDelivered: record("input_delivered"); break;
            case ArmoryNote::SwordReady: record("sword_ready"); break;
            case ArmoryNote::SwordOnFlag: record("sword_on_flag"); break;
            case ArmoryNote::ShieldOnFlag: record("shield_on_flag"); break;
        }
    });
}

void HeadlessGame::setPrioritizeMineGuards(unsigned player, bool enabled)
{
    world_.getPlayer(player).setPrioritizeMineGuards(enabled);
}

void HeadlessGame::setMineFoodPriorityFromGf(unsigned player, unsigned gf)
{
    world_.getPlayer(player).setMineFoodPriorityFromGf(gf);
}

void HeadlessGame::setIronDemandAllocation(unsigned player, bool enabled)
{
    world_.getPlayer(player).setIronDemandAllocation(enabled);
}

void HeadlessGame::setDemandToolProduction(unsigned player, bool enabled, bool reserve)
{
    world_.getPlayer(player).setDemandToolProduction(enabled, reserve);
}

void HeadlessGame::traceTools()
{
    subToolWork_ = world_.getNotifications().subscribe<ToolWorkNote>([this](const ToolWorkNote& note) {
        std::ostringstream out;
        out << "{\"event\":\"tool_started\",\"gf\":" << em_.getCurrentGF() << ",\"player\":" << note.player
            << ",\"tool\":\"" << Ware::goodType2String(note.tool) << "\",\"uncovered\":" << note.uncovered
            << ",\"explicit_order\":" << (note.explicitOrder ? "true" : "false");
        if(note.reserve)
            out << ",\"reserve\":true";
        out << "}";
        toolWorkEvents_.push_back(out.str());
    });
}

void HeadlessGame::traceBuildingRemoval()
{
    subBuildingRemoval_ =
      world_.getNotifications().subscribe<BuildingRemovalNote>([this](const BuildingRemovalNote& note) {
          const auto& b = note.building;
          const MapPoint pos = b.getPos();
          std::ostringstream out;
          out << "{\"event\":\"" << note.cause << "\",\"gf\":" << em_.getCurrentGF()
              << ",\"player\":" << static_cast<unsigned>(b.getPlayer())
              << ",\"type\":" << static_cast<unsigned>(b.getBuildingType()) << ",\"x\":" << pos.x << ",\"y\":" << pos.y
              << ",\"completed\":" << (b.getType() == NodalObjectType::Building ? "true" : "false");
          out << ",\"importance\":" << beowulf::FrontPolicy::importance(b.getBuildingType());
          if(note.actor)
              out << ",\"actor\":" << *note.actor;
          if(note.territoryTrigger)
          {
              const auto& trigger = *note.territoryTrigger;
              const MapPoint pt = trigger.getPos();
              out << ",\"trigger\":[" << pt.x << "," << pt.y
                  << "],\"trigger_type\":" << static_cast<unsigned>(trigger.getBuildingType());
          }
          if(note.affectedNode.isValid())
              out << ",\"affected_node\":[" << note.affectedNode.x << "," << note.affectedNode.y << "]";
          if(note.newOwner)
              out << ",\"new_owner\":" << *note.newOwner;
          out << "}";
          buildingRemovalEvents_.push_back(out.str());
      });
}

namespace {

void writeMilitaryState(std::ostream& out, const nobMilitary& b)
{
    const MapPoint pos = b.getPos();
    std::array<unsigned, NUM_SOLDIER_RANKS> ranks{};
    for(const auto& soldier : b.getTroops())
        ++ranks[soldier.getRank()];
    out << "\"id\":" << b.getObjId() << ",\"x\":" << pos.x << ",\"y\":" << pos.y
        << ",\"type\":" << static_cast<unsigned>(b.getBuildingType())
        << ",\"front\":" << static_cast<unsigned>(b.getFrontierDistance()) << ",\"new\":" << b.isNewBuilt()
        << ",\"garrison\":" << b.getNumTroops() << ",\"strength\":" << b.getSoldiersStrength() << ",\"ranks\":[";
    for(unsigned i = 0; i < ranks.size(); ++i)
        out << (i ? "," : "") << ranks[i];
    out << "],\"desired\":" << b.calcRequiredNumTroops() << ",\"capacity\":" << b.getMaxTroopsCt()
        << ",\"ordered\":" << b.getNumOrderedTroops() << ",\"mission\":" << b.getNumTroopsOnMission()
        << ",\"aggressors\":" << b.getAggressors().size() << ",\"radius\":" << b.getMilitaryRadius();
}

void writeSourceRisk(std::ostream& out, const GameWorldBase& world, const AIInterface& ai,
                     const MilitaryDefenseNote& note)
{
    // Each event precedes one departure. The last event per source and frame describes the remaining garrison.
    const auto& source = static_cast<const nobMilitary&>(*note.source);
    const auto x =
      beowulf::Beowulf::sourceRisk(world, ai, source, note.target.getPos(), 1, HITPOINTS[note.soldier->getRank()]);
    out << ",\"source_id\":" << source.getObjId() << ",\"source_risk\":[";
    for(unsigned i = 0; i < x.size(); ++i)
        out << (i ? "," : "") << x[i];
    out << ']';
}

void writeAttackContext(std::ostream& out, const GameWorld& world, const nobMilitary& b, unsigned attackerId)
{
    // Published before the first soldier leaves. Match the land attack's strongest-first pool.
    std::array<unsigned, NUM_SOLDIER_RANKS> available{};
    for(const auto* source : world.lookForMilitaryBuildings(b.getPos(), 3))
    {
        if(source->getPlayer() != attackerId || !BuildingProperties::isMilitary(source->getBuildingType()))
            continue;
        for(const auto* soldier : static_cast<const nobMilitary*>(source)->getSoldiersForAttack(b.getPos()))
            ++available[soldier->getRank()];
    }
    const auto& attacker = world.getPlayer(attackerId);
    const auto visibleGold = [](const GamePlayer& player) {
        const auto& stat = player.getStatistic(StatisticTime::T15Minutes);
        return stat.data[StatisticType::Gold][stat.currentIndex];
    };
    out << ",\"available_land_ranks\":[";
    for(unsigned i = 0; i < available.size(); ++i)
        out << (i ? "," : "") << available[i];
    out << "],\"attacker_gold\":" << visibleGold(attacker) << ",\"target_gold\":";
    if(world.getGGS().getSelection(AddonId::STATISTICS_VISIBILITY) == 0)
        out << visibleGold(world.getPlayer(b.getPlayer()));
    else
        out << "null";
}

} // namespace

void HeadlessGame::traceMilitaryDefense(unsigned lastGf)
{
    militaryDefenseLastGf_ = lastGf;
    if(!lastGf)
        return;

    subMilitaryDefense_ =
      world_.getNotifications().subscribe<MilitaryDefenseNote>([this](const MilitaryDefenseNote& note) {
          const unsigned gf = em_.getCurrentGF();
          if(gf > militaryDefenseLastGf_)
              return;
          const auto& b = note.target;
          const bool start = std::string_view(note.event) == "attack_start";
          const bool capture = std::string_view(note.event) == "capture";
          std::ostringstream out;
          out << "{\"event\":\"" << note.event << "\",\"gf\":" << gf
              << ",\"player\":" << static_cast<unsigned>(b.getPlayer()) << ',';
          writeMilitaryState(out, b);
          if(note.attacker)
              out << ",\"attacker\":" << *note.attacker;
          if(note.soldier)
              out << ",\"soldier\":" << note.soldier->getObjId()
                  << ",\"rank\":" << static_cast<unsigned>(note.soldier->getRank());
          if(note.source)
          {
              const MapPoint source = note.source->getPos();
              out << ",\"source\":[" << source.x << ',' << source.y
                  << "],\"source_distance\":" << world_.calcDistance(b.getPos(), source);
          }
          if((start || std::string_view(note.event) == "attack_join") && note.attacker && note.source && note.soldier)
              writeSourceRisk(out, world_, players_[*note.attacker]->getAIInterface(), note);
          if(start && note.attacker)
              writeAttackContext(out, world_, b, *note.attacker);
          if(start || capture)
          {
              const auto& owner = world_.getPlayer(b.getPlayer());
              const auto& register_ = owner.getBuildingRegister();
              unsigned reserves = 0, roadLength = 0, reserveRoadLength = 0;
              for(const auto* warehouse : register_.getStorehouses())
                  reserves += warehouse->getNumSoldiers();
              const auto* connected = owner.findWarehouse(b, FW::NoCondition{}, false, false, &roadLength);
              std::array<bool, NUM_SOLDIER_RANKS> anyRank;
              anyRank.fill(true);
              const auto* reserve =
                owner.findWarehouse(b, FW::HasAnyMatchingSoldier(anyRank), false, false, &reserveRoadLength);
              out << ",\"reserves\":" << reserves << ",\"warehouse_road\":";
              if(connected)
                  out << roadLength;
              else
                  out << "null";
              out << ",\"reserve_road\":";
              if(reserve)
                  out << reserveRoadLength;
              else
                  out << "null";
              out << ",\"mines\":[";
              bool first = true;
              for(const auto* mine : register_.getBuildings(BuildingType::CoalMine))
              {
                  const unsigned distance = world_.calcDistance(b.getPos(), mine->getPos());
                  if(distance > b.getMilitaryRadius() + 2)
                      continue;
                  unsigned otherCoverage = 0;
                  for(const auto* other : register_.getMilitaryBuildings())
                  {
                      if(other != &b && !other->isNewBuilt()
                         && world_.calcDistance(other->getPos(), mine->getPos()) <= other->getMilitaryRadius())
                          ++otherCoverage;
                  }
                  for(const auto* warehouse : register_.getStorehouses())
                  {
                      if(warehouse->getMilitaryRadius()
                         && world_.calcDistance(warehouse->getPos(), mine->getPos()) <= warehouse->getMilitaryRadius())
                          ++otherCoverage;
                  }
                  out << (first ? "[" : ",[") << mine->getPos().x << ',' << mine->getPos().y << ',' << distance << ','
                      << otherCoverage << ']';
                  first = false;
              }
              out << ']';
          }
          out << '}';
          militaryDefenseEvents_.push_back(out.str());
      });
}

void HeadlessGame::recordMilitaryDefenseSample(unsigned gf)
{
    std::ostringstream out;
    out << "{\"gf\":" << gf << ",\"players\":[";
    for(unsigned player = 0; player < world_.getNumPlayers(); ++player)
    {
        const auto& buildings = world_.getPlayer(player).getBuildingRegister();
        out << (player ? ",{" : "{") << "\"military\":[";
        bool first = true;
        for(const auto* b : buildings.getMilitaryBuildings())
        {
            out << (first ? "{" : ",{");
            writeMilitaryState(out, *b);
            out << '}';
            first = false;
        }
        out << "],\"mines\":[";
        first = true;
        for(const auto* mine : buildings.getBuildings(BuildingType::CoalMine))
        {
            unsigned coverage = 0, frontierCoverage = 0;
            for(const auto* b : buildings.getMilitaryBuildings())
            {
                if(!b->isNewBuilt() && world_.calcDistance(b->getPos(), mine->getPos()) <= b->getMilitaryRadius())
                {
                    ++coverage;
                    if(b->getFrontierDistance() == FrontierDistance::Near)
                        ++frontierCoverage;
                }
            }
            for(const auto* warehouse : buildings.getStorehouses())
            {
                if(warehouse->getMilitaryRadius()
                   && world_.calcDistance(warehouse->getPos(), mine->getPos()) <= warehouse->getMilitaryRadius())
                    ++coverage;
            }
            out << (first ? "[" : ",[") << mine->getPos().x << ',' << mine->getPos().y << ',' << coverage << ','
                << frontierCoverage << ']';
            first = false;
        }
        unsigned reserves = 0;
        for(const auto* warehouse : buildings.getStorehouses())
            reserves += warehouse->getNumSoldiers();
        out << "],\"reserves\":" << reserves << '}';
    }
    out << "]}";
    militaryDefenseSamples_.push_back(out.str());
}

void HeadlessGame::traceRecruitment()
{
    subRecruitment_ = world_.getNotifications().subscribe<RecruitmentNote>([this](const RecruitmentNote& note) {
        std::ostringstream out;
        out << "{\"gf\":" << em_.getCurrentGF() << ",\"player\":" << note.player << ",\"count\":" << note.count
            << ",\"warehouse\":[" << note.warehouse.x << ',' << note.warehouse.y << "]}";
        recruitmentEvents_.push_back(out.str());
    });
    recordRecruitmentStocks(em_.getCurrentGF());
}

void HeadlessGame::recordRecruitmentStocks(unsigned gf)
{
    std::ostringstream out;
    out << "{\"gf\":" << gf << ",\"players\":[";
    for(unsigned id = 0; id < world_.getNumPlayers(); ++id)
    {
        const auto& player = world_.getPlayer(id);
        const auto& inventory = player.getInventory();
        unsigned soldiers = 0;
        for(const Job job : SOLDIER_JOBS)
            soldiers += inventory[job];
        out << (id ? ",{" : "{") << "\"soldiers\":" << soldiers << ",\"stock\":[" << inventory[GoodType::Sword] << ','
            << inventory[GoodType::ShieldRomans] << ',' << inventory[GoodType::Beer] << ',' << inventory[Job::Helper]
            << "],\"military_setting\":" << static_cast<unsigned>(player.getMilitarySetting(0)) << ",\"warehouses\":[";
        bool first = true;
        for(const auto* warehouse : player.getBuildingRegister().getStorehouses())
        {
            const MapPoint pos = warehouse->getPos();
            out << (first ? "[" : ",[") << pos.x << ',' << pos.y << ',' << warehouse->getNumRealWares(GoodType::Sword)
                << ',' << warehouse->getNumRealWares(GoodType::ShieldRomans) << ','
                << warehouse->getNumRealWares(GoodType::Beer) << ',' << warehouse->getNumRealFigures(Job::Helper)
                << ']';
            first = false;
        }
        out << "]}";
    }
    out << "]}";
    recruitmentStocks_.push_back(out.str());
}

void HeadlessGame::traceSupplyProducers()
{
    traceRegularSupply_ = true;
    subscribeSupplyProducers();
    subMiningOrders_ = world_.getNotifications().subscribe<MiningOrderNote>([this](const MiningOrderNote& note) {
        std::ostringstream out;
        out << "{\"event\":\"" << note.event << "\",\"gf\":" << em_.getCurrentGF() << ",\"player\":" << note.player
            << ",\"type\":" << static_cast<unsigned>(note.type);
        if(note.pos.isValid())
            out << ",\"x\":" << note.pos.x << ",\"y\":" << note.pos.y;
        out << '}';
        miningOrderEvents_.push_back(out.str());
    });
}

void HeadlessGame::subscribeSupplyProducers()
{
    if(subSupplyProducer_)
        return;
    subSupplyProducer_ =
      world_.getNotifications().subscribe<SupplyProducerNote>([this](const SupplyProducerNote& note) {
          const auto& b = note.building;
          const MapPoint pos = b.getPos();
          const auto type = b.getBuildingType();
          const bool brewing = isBrewingSupplyProducer(type);
          if(!(brewing ? bool(subBreweryOrders_) : traceRegularSupply_))
              return;
          std::ostringstream out;
          out << "{\"event\":\"" << note.event << "\",\"gf\":" << em_.getCurrentGF()
              << ",\"player\":" << static_cast<unsigned>(b.getPlayer()) << ",\"type\":" << static_cast<unsigned>(type)
              << ",\"x\":" << pos.x << ",\"y\":" << pos.y;
          if(note.ware != GoodType::Nothing)
              out << ",\"ware\":\"" << Ware::goodType2String(note.ware) << "\"";
          out << ",\"stock\":[";
          for(unsigned i = 0; i < BLD_WORK_DESC[type].waresNeeded.size(); ++i)
              out << (i ? "," : "") << static_cast<unsigned>(b.getNumWares(i));
          out << "]}";
          auto& events = brewing ? brewingEvents_ : supplyProducerEvents_;
          events.push_back(out.str());
      });
}

void HeadlessGame::traceBrewing()
{
    subBreweryOrders_ = world_.getNotifications().subscribe<BreweryOrderNote>([this](const BreweryOrderNote& note) {
        std::ostringstream out;
        out << "{\"event\":\"" << note.event << "\",\"gf\":" << em_.getCurrentGF() << ",\"player\":" << note.player
            << ",\"type\":" << static_cast<unsigned>(BuildingType::Brewery);
        if(note.pos.isValid())
            out << ",\"x\":" << note.pos.x << ",\"y\":" << note.pos.y;
        out << '}';
        brewingEvents_.push_back(out.str());
    });
    subBeerTransport_ = world_.getNotifications().subscribe<BeerTransportNote>([this](const BeerTransportNote& note) {
        std::ostringstream out;
        out << "{\"event\":\"" << note.event << "\",\"gf\":" << em_.getCurrentGF() << ",\"player\":" << note.player
            << ",\"ware_id\":" << note.wareId;
        if(note.location)
        {
            const auto pt = note.location->getPos();
            out << ",\"location\":[" << pt.x << ',' << pt.y << ']';
        }
        if(note.destination)
        {
            const auto pt = note.destination->getPos();
            out << ",\"destination\":[" << pt.x << ',' << pt.y << ']';
        }
        if(note.routeLength)
            out << ",\"route_length\":" << *note.routeLength;
        out << '}';
        beerTransportEvents_.push_back(out.str());
    });
    subscribeSupplyProducers();
}

void HeadlessGame::recordTimber(unsigned gf)
{
    using B = BuildingType;
    const unsigned radius = nofFarmhand::getWorkRadius(world_.getGGS(), Job::Woodcutter);
    for(unsigned id = 0; id < world_.getNumPlayers(); ++id)
    {
        const auto& player = world_.getPlayer(id);
        const auto& buildings = player.getBuildingRegister();
        unsigned wood = 0, boards = 0, empty = 0, logs = 0;
        for(const auto* store : buildings.getStorehouses())
        {
            wood += store->getNumRealWares(GoodType::Wood);
            boards += store->getNumRealWares(GoodType::Boards);
        }
        std::set<unsigned> trees;
        for(const auto* cutter : buildings.getBuildings(B::Woodcutter))
        {
            bool found = false;
            for(const auto pt : world_.getPointsInRadius(cutter->getPos(), radius))
            {
                const auto* obj = world_.getNO(pt);
                if(obj->getType() != NodalObjectType::Tree)
                    continue;
                const auto* tree = static_cast<const noTree*>(obj);
                if(tree->isFullyGrown() && tree->producesWood())
                {
                    trees.insert(world_.getIdx(pt));
                    found = true;
                }
            }
            empty += !found;
        }
        for(const auto* mill : buildings.getBuildings(B::Sawmill))
            logs += mill->getNumWares(0);
        std::ostringstream out;
        out << "{\"gf\":" << gf << ",\"player\":" << id << ",\"stored_wood\":" << wood
            << ",\"stored_boards\":" << boards << ",\"boards\":" << player.getInventory()[GoodType::Boards]
            << ",\"wood\":" << player.getInventory()[GoodType::Wood] << ",\"mill_input\":" << logs
            << ",\"trees\":" << trees.size() << ",\"empty_cutters\":" << empty
            << ",\"sites\":" << buildings.getBuildingSites().size();
        const auto counts = buildings.getBuildingNums();
        const auto record = [&](B type, const char* name) {
            unsigned active = 0;
            for(const auto* b : buildings.getBuildings(type))
                active += b->hasWorker() && !b->isProductionDisabled();
            out << ",\"" << name << "\":[" << buildings.getBuildings(type).size() << ',' << active << ','
                << unsigned(counts.buildingSites[type]) << ']';
        };
        record(B::Forester, "foresters");
        record(B::Woodcutter, "cutters");
        record(B::Sawmill, "mills");
        record(B::Mint, "mints");
        out << '}';
        timber_.push_back(out.str());
    }
}

void HeadlessGame::recordMiningStocks(unsigned gf)
{
    struct Deposits
    {
        unsigned ore = 0;
        unsigned coal = 0;
    };
    std::vector<Deposits> deposits(world_.getNumPlayers() + 1);
    RTTR_FOREACH_PT(MapPoint, world_.getSize())
    {
        const auto& node = world_.getNode(pt);
        auto& remaining = deposits.at(node.owner);
        if(node.resources.getType() == ResourceType::Iron)
            remaining.ore += node.resources.getAmount();
        else if(node.resources.getType() == ResourceType::Coal)
            remaining.coal += node.resources.getAmount();
    }

    std::ostringstream out;
    out << "{\"gf\":" << gf << ",\"neutral_ore\":" << deposits[0].ore << ",\"neutral_coal\":" << deposits[0].coal
        << ",\"players\":[";
    for(unsigned id = 0; id < world_.getNumPlayers(); ++id)
    {
        const auto& inv = world_.getPlayer(id).getInventory();
        const auto& buildings = world_.getPlayer(id).getBuildingRegister();
        unsigned far = 0, occupied = 0, high = 0, total = 0;
        for(const auto* b : buildings.getMilitaryBuildings())
        {
            total += b->getNumTroops();
            if(b->getFrontierDistance() != FrontierDistance::Far || !b->getNumTroops())
                continue;
            ++occupied;
            far += b->getNumTroops();
            for(const auto& soldier : b->getTroops())
                high += soldier.getRank() >= 3;
        }
        // Include deposits across the border, just like nofMiner. Count each tile once.
        const auto inReach = [&](ResourceType resource, BuildingType type) {
            unsigned active = 0, potential = 0;
            const auto& mines = buildings.getBuildings(type);
            RTTR_FOREACH_PT(MapPoint, world_.getSize())
            {
                const auto res = world_.getNode(pt).resources;
                if(!res.has(resource))
                    continue;
                if(std::any_of(mines.begin(), mines.end(),
                               [&](const auto* b) { return world_.calcDistance(pt, b->getPos()) <= MINER_RADIUS; }))
                    active += res.getAmount();
                else if(world_.checkPointsInRadius(
                          pt, MINER_RADIUS,
                          [&](MapPoint pos, unsigned) { return world_.getBQ(pos, id) == BuildingQuality::Mine; }, true))
                    potential += res.getAmount();
            }
            return std::pair{active, potential};
        };
        unsigned storedCoal = 0, storedOre = 0, storedStones = 0, smelterCoal = 0, smelterOre = 0, ready = 0;
        for(const auto* store : buildings.getStorehouses())
        {
            storedCoal += store->getNumRealWares(GoodType::Coal);
            storedOre += store->getNumRealWares(GoodType::IronOre);
            storedStones += store->getNumRealWares(GoodType::Stones);
        }
        for(const auto* smelter : buildings.getBuildings(BuildingType::Ironsmelter))
        {
            smelterOre += smelter->getNumWares(0);
            smelterCoal += smelter->getNumWares(1);
            ready += smelter->getNumWares(0) && smelter->getNumWares(1) && smelter->hasWorker()
                     && !smelter->isProductionDisabled();
        }
        const auto inputs = [&](BuildingType type, unsigned slot) {
            unsigned sum = 0;
            for(const auto* b : buildings.getBuildings(type))
                sum += b->getNumWares(slot);
            return sum;
        };
        const auto coal = inReach(ResourceType::Coal, BuildingType::CoalMine);
        const auto ore = inReach(ResourceType::Iron, BuildingType::IronMine);
        out << (id ? ",{" : "{") << "\"ore_ground\":" << deposits[id + 1].ore
            << ",\"mint_coal\":" << inputs(BuildingType::Mint, 1)
            << ",\"armory_coal\":" << inputs(BuildingType::Armory, 1)
            << ",\"catapult_stones\":" << inputs(BuildingType::Catapult, 0) << ",\"stored_coal\":" << storedCoal
            << ",\"stored_ore\":" << storedOre << ",\"stored_stones\":" << storedStones
            << ",\"smelter_coal\":" << smelterCoal << ",\"smelter_ore\":" << smelterOre
            << ",\"ready_smelters\":" << ready << ",\"coal_ground\":" << deposits[id + 1].coal
            << ",\"mine_coal\":" << coal.first << ",\"site_coal\":" << coal.second << ",\"mine_ore\":" << ore.first
            << ",\"site_ore\":" << ore.second << ",\"garrison\":" << total << ",\"far\":" << far
            << ",\"far_buildings\":" << occupied << ",\"far_high\":" << high << ",\"stones\":" << inv[GoodType::Stones]
            << ",\"iron\":" << inv[GoodType::Iron] << ",\"ore\":" << inv[GoodType::IronOre]
            << ",\"coal\":" << inv[GoodType::Coal] << ",\"fish\":" << inv[GoodType::Fish]
            << ",\"bread\":" << inv[GoodType::Bread] << ",\"meat\":" << inv[GoodType::Meat] << '}';
    }
    out << "]}";
    if(!gf)
        initialMiningStocks_ = out.str();
    else
        miningStocks_.push_back(out.str());
}

void HeadlessGame::recordBrewingStocks(unsigned gf)
{
    std::ostringstream out;
    out << "{\"gf\":" << gf << ",\"players\":[";
    for(unsigned id = 0; id < world_.getNumPlayers(); ++id)
    {
        const auto& player = world_.getPlayer(id);
        const auto& register_ = player.getBuildingRegister();
        const auto& inventory = player.getInventory();
        out << (id ? ",{" : "{") << "\"grain\":" << inventory[GoodType::Grain]
            << ",\"water\":" << inventory[GoodType::Water] << ",\"beer\":" << inventory[GoodType::Beer]
            << ",\"brewers\":" << inventory[Job::Brewer] << ",\"breweries\":[";
        bool first = true;
        for(const auto* b : register_.getBuildings(BuildingType::Brewery))
        {
            const MapPoint pt = b->getPos();
            out << (first ? "{" : ",{") << "\"x\":" << pt.x << ",\"y\":" << pt.y << ",\"worker\":" << b->hasWorker()
                << ",\"assigned\":" << (b->getWorker() != nullptr) << ",\"connected\":" << b->isConnected()
                << ",\"disabled\":" << b->isProductionDisabled()
                << ",\"grain\":" << static_cast<unsigned>(b->getNumWares(0))
                << ",\"water\":" << static_cast<unsigned>(b->getNumWares(1)) << '}';
            first = false;
        }
        out << "],\"warehouses\":[";
        first = true;
        for(const auto* wh : register_.getStorehouses())
        {
            const MapPoint pt = wh->getPos();
            out << (first ? "[" : ",[") << pt.x << ',' << pt.y << ',' << wh->getNumRealWares(GoodType::Grain) << ','
                << wh->getNumRealWares(GoodType::Water) << ',' << wh->getNumRealWares(GoodType::Beer) << ']';
            first = false;
        }
        out << "]}";
    }
    out << "]}";
    brewingStocks_.push_back(out.str());
}

void HeadlessGame::traceArmoryCauses()
{
    if(!subArmoryNotes_)
        traceArmories();

    subArmoryJobs_ = world_.getNotifications().subscribe<ArmoryJobNote>([this](const ArmoryJobNote& note) {
        std::ostringstream out;
        out << "{\"event\":\"" << note.event << "\",\"gf\":" << em_.getCurrentGF() << ",\"player\":" << note.player;
        if(note.anchor.isValid())
            out << ",\"anchor\":[" << note.anchor.x << "," << note.anchor.y << "]";
        out << ",\"build_jobs\":" << note.buildJobs << ",\"connect_jobs\":" << note.connectJobs
            << ",\"open_sites\":" << note.openSites << "}";
        armoryDiagnostics_.push_back(out.str());
    });
    subArmorySites_ = world_.getNotifications().subscribe<ArmorySiteNote>([this](const ArmorySiteNote& note) {
        std::ostringstream out;
        out << "{\"event\":\"site_search_counts\",\"gf\":" << em_.getCurrentGF() << ",\"player\":" << note.player
            << ",\"anchor\":[" << note.anchor.x << "," << note.anchor.y << "],\"owned\":" << note.owned
            << ",\"right_quality\":" << note.rightQuality << ",\"reachable\":" << note.reachable
            << ",\"unfarmed\":" << note.unfarmed << "}";
        armoryDiagnostics_.push_back(out.str());
    });
    subArmoryMaterialOrders_ =
      world_.getNotifications().subscribe<ArmoryMaterialOrderNote>([this](const ArmoryMaterialOrderNote& note) {
          std::ostringstream out;
          const GamePlayer& player = world_.getPlayer(note.player);
          const MapPoint pos = note.armory.getPos();
          const char* material = note.ware == GoodType::Iron ? "iron" : "coal";
          out << "{\"event\":\"" << material << "_request\",\"ware\":\"" << material
              << "\",\"gf\":" << em_.getCurrentGF() << ",\"player\":" << note.player << ",\"destination\":[" << pos.x
              << "," << pos.y << "],\"total_" << material << "\":" << player.getInventory()[note.ware]
              << ",\"armory_share\":" << note.armoryShare << ",\"metalworks_share\":" << note.metalworksShare;
          if(note.warehouse)
          {
              const MapPoint source = note.warehouse->getPos();
              out << ",\"source\":[" << source.x << "," << source.y << "],\"route_length\":" << note.routeLength;
          }
          out << ",\"stocks\":[";
          bool first = true;
          for(const auto* warehouse : player.getBuildingRegister().getStorehouses())
          {
              const MapPoint loc = warehouse->getPos();
              out << (first ? "" : ",") << "[" << loc.x << "," << loc.y << "," << warehouse->getNumRealWares(note.ware)
                  << "]";
              first = false;
          }
          out << "]}";
          armoryDiagnostics_.push_back(out.str());
      });
    subMaterialAllocation_ = world_.getNotifications().subscribe<ArmoryMaterialAllocationNote>(
      [this](const ArmoryMaterialAllocationNote& note) {
          const auto& source = *note.ware.getLocation();
          const auto player = source.getPlayer();
          for(auto* armory : world_.getPlayer(player).getBuildingRegister().getBuildings(BuildingType::Armory))
          {
              const bool connected = armory->isConnected();
              const unsigned demand = armory->calcDistributionPoints(note.ware.type, note.warePenalty);
              unsigned points = demand;
              if(demand && note.preferred)
                  points = *note.preferred == BuildingType::Armory ? demand + 300 : demand > 300 ? demand - 300 : 0;
              unsigned length = 0;
              const bool hasRoute =
                world_.findPathForWareOnRoads(source, *armory, &length, nullptr) != RoadPathDirection::None;
              const MapPoint pos = armory->getPos();
              std::ostringstream out;
              const char* material = note.ware.type == GoodType::Iron ? "iron" : "coal";
              out << "{\"event\":\"" << material << "_armory_option\",\"ware\":\"" << material
                  << "\",\"gf\":" << em_.getCurrentGF() << ",\"player\":" << static_cast<unsigned>(player)
                  << ",\"ware_id\":" << note.ware.getObjId() << ",\"destination\":[" << pos.x << "," << pos.y
                  << "],\"connected\":" << (connected ? "true" : "false") << ",\"demand_points\":" << demand
                  << ",\"priority_points\":" << points << ",\"winning_points\":" << note.winningPoints
                  << ",\"chosen\":" << (note.recipient == armory ? "true" : "false");
              if(hasRoute)
                  out << ",\"route_length\":" << length
                      << ",\"score\":" << (points > length / 2 ? points - length / 2 : 0);
              out << "}";
              armoryDiagnostics_.push_back(out.str());
          }
      });
    subMaterialMovement_ =
      world_.getNotifications().subscribe<ArmoryMaterialMovementNote>([this](const ArmoryMaterialMovementNote& note) {
          const auto* location = note.ware.getLocation();
          const auto player = note.destination ? note.destination->getPlayer() : location->getPlayer();
          std::ostringstream out;
          out << "{\"event\":\"" << note.event << "\",\"ware\":\""
              << (note.ware.type == GoodType::Iron ? "iron" : "coal") << "\",\"gf\":" << em_.getCurrentGF()
              << ",\"player\":" << static_cast<unsigned>(player) << ",\"ware_id\":" << note.ware.getObjId();
          if(location)
          {
              const MapPoint pos = location->getPos();
              out << ",\"location\":[" << pos.x << "," << pos.y << "]";
          }
          if(note.destination)
          {
              const MapPoint pos = note.destination->getPos();
              const auto type = note.destination->getBuildingType();
              const char* target =
                type == BuildingType::Armory ?
                  "armory" :
                  type == BuildingType::Metalworks ?
                  "metalworks" :
                  type == BuildingType::Ironsmelter ?
                  "ironsmelter" :
                  type == BuildingType::Mint ? "mint" : BuildingProperties::isWareHouse(type) ? "warehouse" : "other";
              out << ",\"destination\":[" << pos.x << "," << pos.y << "],\"target\":\"" << target << "\"";
          }
          if(note.routeLength != std::numeric_limits<unsigned>::max())
              out << ",\"route_length\":" << note.routeLength;
          out << "}";
          armoryDiagnostics_.push_back(out.str());
      });
}

void HeadlessGame::recordArmoryEvent(unsigned player, MapPoint pos, const char* event, GoodType ware, bool inputsReady)
{
    armoryEvents_.push_back({em_.getCurrentGF(), player, pos, event, ware, inputsReady});
}

void HeadlessGame::run(unsigned maxGF, const bfs::path& trials, bool longTrials)
{
    AsyncChecksum checksum;
    gameStartTime_ = std::chrono::steady_clock::now();
    lastReportTime_ = gameStartTime_;
    auto nextReport = gameStartTime_ + kProgressReportInterval;

    game_.start(false);

    // A branch inherits the entire AI, outstanding commands, simulation and RNG state.
    // Only the single-threaded Linux trainer forks. Child games never write the parent's replay or result.
    unsigned branchEnd = 0;
#ifdef __linux__
    beowulf::Beowulf* learner = nullptr;
    std::ostringstream row;
    Subscription removals, captures, recruitment;
    bool constructionTrial = false;
    unsigned completed = 0, sites = 0, otherCompleted = 0, recruits = 0;
    unsigned boardsProduced = 0, stonesProduced = 0;
    std::array<int, 2> production{}, conquered{}, lost{};
    std::array<int, beowulf::FrontPolicy::types> removed{};
    unsigned lastIndex = 0;
    int destruction = 0, direct = 0;
    MapPoint goal = MapPoint::invalid();
    if(!trials.empty())
    {
        if(players_.size() != 2 || replay_.isRecording() || !luaPath_.empty() || bfs::exists(trials))
            throw std::invalid_argument("Front trials require 1v1, no Lua or replay, and a new output file");
        for(auto& ai : players_)
            if(auto* candidate = dynamic_cast<beowulf::Beowulf*>(ai.get()))
            {
                if(learner || !candidate->getFrontStats())
                    throw std::invalid_argument("Front trials require one Beowulf with a front policy");
                learner = candidate;
            }
        if(!learner || !bnw::ofstream(trials))
            throw std::invalid_argument("Cannot start front trials");
        recruitment = world_.getNotifications().subscribe<RecruitmentNote>([&](const RecruitmentNote& note) noexcept {
            if(branchEnd && constructionTrial && note.player == learner->getPlayerId())
                recruits += note.count;
        });
        captures = world_.getNotifications().subscribe<BuildingNote>([&](const BuildingNote& note) noexcept {
            if(branchEnd && constructionTrial && note.player == learner->getPlayerId())
            {
                if(note.bld == BuildingType::Catapult)
                {
                    sites += note.type == BuildingNote::BuildingSiteAdded;
                    completed += note.type == BuildingNote::Constructed;
                } else if(note.type == BuildingNote::Constructed && BuildingProperties::isUsual(note.bld))
                    ++otherCompleted;
            }
            // Captured also fires on first occupation. Require a real ownership change.
            if(branchEnd && note.type == BuildingNote::Lost)
            {
                const auto* obj = world_.getNO(note.pos);
                if(obj && obj->getGOT() == GO_Type::NobMilitary
                   && static_cast<const nobMilitary*>(obj)->getPlayer() != note.player)
                    ++conquered[1 - note.player];
            }
        });
        removals =
          world_.getNotifications().subscribe<BuildingRemovalNote>([&](const BuildingRemovalNote& note) noexcept {
              if(!branchEnd || note.building.getType() != NodalObjectType::Building)
                  return;
              const std::string_view cause(note.cause);
              if(cause != "territory_capture" && cause != "attacker_razed")
                  return;
              const int points = beowulf::FrontPolicy::importance(note.building.getBuildingType());
              ++lost[note.building.getPlayer()];
              removed[static_cast<unsigned>(note.building.getBuildingType())] +=
                note.building.getPlayer() == learner->getPlayerId() ? -1 : 1;
              destruction += note.building.getPlayer() == learner->getPlayerId() ? -points : points;
              const auto trigger = note.territoryTrigger ? note.territoryTrigger->getPos() : note.building.getPos();
              if(trigger == goal && note.building.getPlayer() != learner->getPlayerId())
                  direct += points;
          });
        learner->setFrontTrials([&](unsigned gf, MapPoint pos, const std::vector<int>& x, unsigned mask) {
            const bool measureConstruction = longTrials && x.size() == beowulf::FrontPolicy::JointFeatures{}.size();
            const unsigned horizon = measureConstruction ? 40000 : (longTrials ? 20000 : 4000);
            if(branchEnd || maxGF - gf < horizon)
                return 0;
            std::vector<int> decisions;
            if(mask)
            {
                for(unsigned i = 0; i < beowulf::FrontPolicy::JointCount; ++i)
                    if(mask & (1u << i))
                        decisions.push_back(int(i) + 1);
            } else
                decisions = {1, -1};
            for(int decision : decisions)
            {
                const auto pid = fork();
                if(pid < 0)
                    throw std::runtime_error("Could not fork front trial");
                if(pid == 0)
                {
                    constructionTrial = measureConstruction;
                    branchEnd = gf + horizon;
                    goal = pos;
                    lastIndex = world_.getPlayer(0).getStatistic(StatisticTime::T15Minutes).currentIndex;
                    row << gf << ' ' << pos.x << ' ' << pos.y << ' ' << decision;
                    if(mask)
                        row << ' ' << mask;
                    for(unsigned i = 0; i < (longTrials ? x.size() : beowulf::FrontPolicy::legacySize); ++i)
                        row << ' ' << x[i];
                    return decision;
                }
                int status = 0;
                pid_t child;
                do
                    child = waitpid(pid, &status, 0);
                while(child < 0 && errno == EINTR);
                if(child != pid || !WIFEXITED(status) || WEXITSTATUS(status))
                    throw std::runtime_error("Incomplete front trial");
            }
            return 0;
        });
    }
#else
    if(longTrials || !trials.empty())
        throw std::invalid_argument("Front trial generation requires Linux");
#endif

    if(traceRegularSupply_ && !em_.getCurrentGF())
        recordMiningStocks(0);
    while(em_.getCurrentGF() < (branchEnd ? branchEnd : maxGF) && !game_.isGameFinished())
    {
        // In the actual game, the network frame intervall is based on ping (highest_ping < NFW-length < 20*gf_length).
        bool isnfw = em_.getCurrentGF() % 20 == 0;

        if(isnfw)
        {
            if(replay_.isRecording())
                checksum = AsyncChecksum::create(game_);
            for(unsigned playerId = 0; playerId < world_.getNumPlayers(); ++playerId)
            {
                world_.getPlayer(playerId);
                AIPlayer* player = players_[playerId].get();
                PlayerGameCommands cmds;
                cmds.gcs = player->fetchGameCommands();

                if(replay_.isRecording() && !cmds.gcs.empty())
                {
                    cmds.checksum = checksum;
                    replay_.addGameCommand(em_.getCurrentGF(), playerId, cmds);
                }

                for(const gc::GameCommandPtr& gc : cmds.gcs)
                    gc->execute(world_, player->getPlayerId());
            }
        }

        for(unsigned i = 0; i < players_.size(); ++i)
        {
            const auto t0 = std::chrono::steady_clock::now();
            players_[i]->runGF(em_.getCurrentGF(), isnfw);
            aiTiming_[i].add(std::chrono::steady_clock::now() - t0);
        }

        const auto tGame = std::chrono::steady_clock::now();
        game_.runGF();
#ifdef __linux__
        // Sum completed production buckets before the circular statistics buffer wraps.
        if(branchEnd && longTrials)
        {
            const auto idx = world_.getPlayer(0).getStatistic(StatisticTime::T15Minutes).currentIndex;
            if(idx != lastIndex)
            {
                lastIndex = idx;
                if(constructionTrial)
                {
                    const auto& goods =
                      world_.getPlayer(learner->getPlayerId()).getStatistic(StatisticTime::T15Minutes).merchandiseData;
                    boardsProduced += goods[1][idx];
                    stonesProduced += goods[2][idx];
                }
                for(unsigned i = 0; i < 2; ++i)
                    for(unsigned j = 0; j < NUM_STAT_MERCHANDISE_TYPES; ++j)
                        production[i] +=
                          world_.getPlayer(i).getStatistic(StatisticTime::T15Minutes).merchandiseData[j][idx];
            }
        }
#endif
        gameTiming_.add(std::chrono::steady_clock::now() - tGame);

        updateStats(em_.getCurrentGF());
        const unsigned gf = em_.getCurrentGF();
        if(subMilitaryDefense_ && gf <= militaryDefenseLastGf_ && gf % 500 == 0)
            recordMilitaryDefenseSample(gf);
        if(subRecruitment_ && gf % 1000 == 0)
            recordRecruitmentStocks(gf);
        if(subBreweryOrders_ && gf % 1000 == 0)
            recordBrewingStocks(gf);
        if(traceTimber_ && gf % 1000 == 0)
            recordTimber(gf);
        if(traceRegularSupply_ && gf % 5000 == 0)
            recordMiningStocks(gf);

        if(replay_.isRecording())
            replay_.updateLastGF(em_.getCurrentGF());

        if(!branchEnd && std::chrono::steady_clock::now() > nextReport)
        {
            nextReport += kProgressReportInterval;
            printState();
        }
    }
#ifdef __linux__
    if(branchEnd)
    {
        const auto seat = learner->getPlayerId();
        const auto difference = [&](StatisticType type) {
            return int(world_.getPlayer(seat).getStatisticCurrentValue(type))
                   - int(world_.getPlayer(1 - seat).getStatisticCurrentValue(type));
        };
        const int land = difference(StatisticType::Country);
        const int win = game_.isGameFinished() ? (land > 0) - (land < 0) : 0;
        bnw::ofstream out(trials, std::ios::app);
        out << row.str() << ' ' << em_.getCurrentGF() << ' ' << win << ' ' << land << ' '
            << difference(StatisticType::Military) << ' ' << difference(StatisticType::Buildings) << ' ' << destruction
            << ' ' << direct;
        if(longTrials)
        {
            for(unsigned id : {unsigned(seat), 1u - seat})
                out << ' ' << production[id] << ' '
                    << world_.getPlayer(id).getStatisticCurrentValue(StatisticType::Vanquished) << ' ' << conquered[id]
                    << ' ' << lost[id];
            for(int count : removed)
                out << ' ' << count;
            if(constructionTrial)
            {
                const auto& stock = world_.getPlayer(seat).getInventory();
                out << ' ' << sites << ' ' << completed << ' ' << otherCompleted << ' ' << recruits << ' '
                    << stock[GoodType::Boards] << ' ' << stock[GoodType::Stones] << ' ' << boardsProduced << ' '
                    << stonesProduced;
            }
        }
        out << std::endl;
        out.close();
        _exit(out ? 0 : 1);
    }
    if(learner)
        learner->setFrontTrials({});
#endif
    printState();
}

void HeadlessGame::updateStats(unsigned gf)
{
    // The tracker must see every statistic step (they are reset afterwards), so update it more
    // often than the recording interval if that one is large. It is always updated as printState()
    // shows the metrics, too.
    constexpr unsigned maxUpdateIntervalGf = 500;
    const bool record = statsInterval_ > 0 && gf % statsInterval_ == 0;
    if(!record && gf % maxUpdateIntervalGf != 0)
        return;
    if(!metricsTracker_)
        metricsTracker_.emplace(world_.getNumPlayers());
    metricsTracker_->update(world_);
    if(!record)
        return;
    statsGf_.push_back(gf);
    auto& step = statsSeries_.emplace_back();
    auto& milStep = militarySeries_.emplace_back();
    if(subToolWork_)
        uncoveredToolJobs_.emplace_back();
    for(unsigned playerId = 0; playerId < world_.getNumPlayers(); ++playerId)
    {
        step.push_back(metricsTracker_->get(world_, playerId));
        if(subToolWork_)
        {
            const auto needs = world_.getPlayer(playerId).getToolProductionNeeds();
            const auto& jobs = needs.uncoveredJobs;
            uncoveredToolJobs_.back().push_back(std::accumulate(jobs.begin(), jobs.end(), 0u));
        }
        const auto& player = world_.getPlayer(playerId);
        const auto& buildings = player.getBuildingRegister();
        if(subArmoryMaterialOrders_)
        {
            std::ostringstream out;
            out << "{\"event\":\"material_stocks\",\"gf\":" << gf << ",\"player\":" << playerId
                << ",\"total_iron\":" << player.getInventory()[GoodType::Iron]
                << ",\"total_coal\":" << player.getInventory()[GoodType::Coal] << ",\"warehouses\":[";
            bool first = true;
            for(const auto* warehouse : buildings.getStorehouses())
            {
                const MapPoint pos = warehouse->getPos();
                out << (first ? "" : ",") << "[" << pos.x << "," << pos.y << ","
                    << warehouse->getNumRealWares(GoodType::Iron) << "," << warehouse->getNumRealWares(GoodType::Coal)
                    << "]";
                first = false;
            }
            out << "]}";
            armoryDiagnostics_.push_back(out.str());
        }
        unsigned troops = 0, stored = 0;
        for(const nobMilitary* bld : buildings.getMilitaryBuildings())
            troops += bld->getNumTroops();
        for(const nobBaseWarehouse* wh : buildings.getStorehouses())
            stored += wh->getNumSoldiers();
        milStep.push_back(std::array<unsigned, 4>{static_cast<unsigned>(buildings.getMilitaryBuildings().size()),
                                                  troops, stored, lostMilitaryBuildings_[playerId]});
    }
}

void HeadlessGame::close()
{
    bnw::cout << '\n';

    if(replay_.isRecording())
    {
        replay_.stopRecording();
        bnw::cout << "Replay written to " << canonical(replayPath_) << '\n';
    }

    replay_.close();
}

void HeadlessGame::recordReplay(const bfs::path& path, unsigned random_init)
{
    // Remove old replay
    bfs::remove(path);

    replayPath_ = path;

    MapInfo mapInfo;
    mapInfo.filepath = map_;
    mapInfo.mapData.compressFromFile(mapInfo.filepath, &mapInfo.mapChecksum);
    mapInfo.type = MapType::OldMap;

    if(!luaPath_.empty() && bfs::exists(luaPath_))
    {
        mapInfo.luaFilepath = luaPath_;
        mapInfo.luaData.compressFromFile(luaPath_, &mapInfo.luaChecksum);
    }

    for(auto& player : world_.getPlayers())
        replay_.addPlayer(player);
    replay_.ggs = game_.ggs_;
    if(!replay_.startRecording(path, mapInfo, random_init))
        throw std::runtime_error("Replayfile could not be opened!");
}

void HeadlessGame::printAsciiMap() const
{
    AsciiMap map(world_);
    for(unsigned playerId = 0; playerId < world_.getNumPlayers(); ++playerId)
        map.drawPlayer(playerId);
    map.write(bnw::cout);
}

namespace {
const char* aiTypeName(AI::Type type)
{
    switch(type)
    {
        case AI::Type::Default: return "aijh";
        case AI::Type::Beowulf: return "beowulf";
        case AI::Type::Dummy: return "dummy";
    }
    return "unknown";
}

const char* statisticName(StatisticType type)
{
    switch(type)
    {
        case StatisticType::Country: return "country";
        case StatisticType::Buildings: return "buildings";
        case StatisticType::Inhabitants: return "inhabitants";
        case StatisticType::Merchandise: return "merchandise";
        case StatisticType::Military: return "military";
        case StatisticType::Gold: return "gold";
        case StatisticType::Productivity: return "productivity";
        case StatisticType::Vanquished: return "vanquished";
        case StatisticType::Tournament: return "tournament";
    }
    return "unknown";
}

std::string jsonEscape(const std::string& str)
{
    std::string result;
    for(const char c : str)
    {
        if(c == '"' || c == '\\')
            result += '\\';
        if(static_cast<unsigned char>(c) >= 0x20)
            result += c;
    }
    return result;
}

template<typename Container>
std::string jsonArray(const Container& values)
{
    std::ostringstream ss;
    ss << '[';
    bool first = true;
    for(const auto& v : values)
    {
        ss << (first ? "" : ", ") << v;
        first = false;
    }
    ss << ']';
    return ss.str();
}

/// Per-player economy details, all arrays indexed by the respective enum value.
std::string playerDetailsJson(const GamePlayer& player)
{
    const BuildingRegister& reg = player.getBuildingRegister();
    const BuildingCount counts = reg.getBuildingNums();
    std::vector<unsigned> buildings, sites, unoccupied;
    unsigned numUnoccupied = 0;
    for(const auto bt : helpers::enumRange<BuildingType>())
    {
        buildings.push_back(counts.buildings[bt]);
        sites.push_back(counts.buildingSites[bt]);
        unsigned numUnoccupiedOfType = 0;
        if(BuildingProperties::isUsual(bt))
        {
            for(const nobUsual* bld : reg.getBuildings(bt))
            {
                if(!bld->hasWorker())
                    ++numUnoccupiedOfType;
            }
        }
        unoccupied.push_back(numUnoccupiedOfType);
        numUnoccupied += numUnoccupiedOfType;
    }
    const Inventory& inv = player.getInventory();
    std::vector<unsigned> goods, jobs;
    for(const auto good : helpers::enumRange<GoodType>())
        goods.push_back(inv[good]);
    for(const auto job : helpers::enumRange<Job>())
        jobs.push_back(inv[job]);

    std::ostringstream ss;
    ss << "\"buildings\": " << jsonArray(buildings) << ", \"building_sites\": " << jsonArray(sites)
       << ", \"unoccupied_buildings\": " << jsonArray(unoccupied) << ", \"num_unoccupied_buildings\": " << numUnoccupied
       << ", \"goods\": " << jsonArray(goods) << ", \"jobs\": " << jsonArray(jobs);
    return ss.str();
}
} // namespace

void HeadlessGame::writeResultJson(const bfs::path& path, unsigned maxGF) const
{
    // Same rule as Game::checkObjective (no teams in ai-battle): the alive player with the most land.
    std::optional<unsigned> leader;
    unsigned maxCountry = 0;
    for(unsigned i = 0; i < world_.getNumPlayers(); ++i)
    {
        const GamePlayer& player = world_.getPlayer(i);
        const unsigned country = player.getStatisticCurrentValue(StatisticType::Country);
        if(!player.isDefeated() && country > maxCountry)
        {
            maxCountry = country;
            leader = i;
        }
    }
    const bool finished = game_.isGameFinished();

    bnw::ofstream out(path);
    if(!out)
        throw std::runtime_error("Could not open result file " + path.string());

    const auto optToJson = [](const std::optional<unsigned>& v) {
        return v ? std::to_string(*v) : std::string("null");
    };
    out << "{\n";
    out << "  \"gf\": " << em_.getCurrentGF() << ",\n";
    out << "  \"max_gf\": " << maxGF << ",\n";
    out << "  \"map\": \"" << jsonEscape(map_.filename().string()) << "\",\n";
    out << "  \"finished\": " << (finished ? "true" : "false") << ",\n";
    out << "  \"winner\": " << optToJson(finished ? leader : std::nullopt) << ",\n";
    out << "  \"leader\": " << optToJson(leader) << ",\n";
    out << "  \"players\": [\n";
    for(unsigned i = 0; i < world_.getNumPlayers(); ++i)
    {
        const GamePlayer& player = world_.getPlayer(i);
        out << "    {\"id\": " << i << ", \"name\": \"" << jsonEscape(player.name) << "\", \"ai\": \""
            << aiTypeName(player.aiInfo.type) << "\", \"defeated\": " << (player.isDefeated() ? "true" : "false")
            << ", \"stats\": {";
        bool first = true;
        for(const auto stat : helpers::enumRange<StatisticType>())
        {
            out << (first ? "" : ", ") << '"' << statisticName(stat) << "\": " << player.getStatisticCurrentValue(stat);
            first = false;
        }
        // Owned land without water/impassable terrain (the Country statistic counts every owned node).
        out << "}, \"usable_land\": " << beowulf::GameObserver::countUsableLand(world_, i) << ", "
            << playerDetailsJson(player);
        if(const auto* beowulfAI = dynamic_cast<const beowulf::Beowulf*>(players_[i].get()))
        {
            if(traceTimber_)
                out << ", \"unstaffed_orders\":" << beowulfAI->unstaffedOrders()
                    << ", \"dry_orders\":" << beowulfAI->dryOrders();
            if(traceRegularSupply_)
                out << ", \"deposit_orders\":" << beowulfAI->depositOrders()
                    << ", \"claimed_sites\":" << beowulfAI->claimedSites()
                    << ", \"targeted_mines\":" << beowulfAI->targetedMines();
            if(traceRegularSupply_)
            {
                out << R"(, "expansion_decisions":[)";
                bool first = true;
                for(const auto& d : beowulfAI->expansionDecisions())
                {
                    out << (first ? "[" : ",[") << d.gf << "," << d.mine.x << "," << d.mine.y << "," << int(d.accepted);
                    for(int x : d.features)
                        out << "," << x;
                    if(beowulfAI->usesLocalWeights())
                        for(int x : d.local)
                            out << "," << x;
                    out << "]";
                    first = false;
                }
                out << "]";
            }
            if(const auto* f = beowulfAI->getFrontStats())
            {
                using F = beowulf::FrontPolicy;
                out << ", \"front_policy\": {\"attack\":" << f->decisions[F::Attack]
                    << ",\"reinforce\":" << f->decisions[F::Reinforce] << ",\"catapult\":" << f->decisions[F::Catapult]
                    << ",\"wait\":" << f->decisions[F::Wait] << ",\"catapult_sites\":" << f->sites
                    << ",\"catapults_completed\":" << f->completed << ",\"reduced\":" << f->reduced
                    << ",\"deferred\":" << f->deferred << ",\"evaluated\":" << f->evaluated
                    << ",\"declined\":" << f->declined << ",\"valuable\":" << f->valuable
                    << ",\"multi_target\":" << f->multi << ",\"switched\":" << f->switched
                    << ",\"windows\":" << f->windows << ",\"stalled\":" << f->stalled << ",\"dry\":" << f->dry
                    << ",\"no_contact\":" << f->noContact << ",\"no_choice\":" << f->noChoice
                    << ",\"eligible\":" << f->eligible << ",\"resource_sites\":" << f->redirected
                    << ",\"planned_mines\":" << f->minesStarted << ",\"ready_mines\":" << f->minesReady
                    << ",\"overlap_mines\":" << f->overlapping << ",\"scarce_checks\":" << f->scarceChecks
                    << ",\"rank_filtered\":" << f->limited << ",\"retired\":" << f->retired << ",\"aimed\":" << f->aimed
                    << "}";
            }
            if(const auto* g = beowulfAI->getGarrisonStats())
                out << ", \"garrison\": {\"samples\":" << g->samples << ",\"near\":" << g->near
                    << ",\"single\":" << g->single << ",\"spare\":" << g->spare << ",\"visible\":" << g->visible
                    << ",\"attacked\":" << g->attacked << ",\"understaffed\":" << g->understaffed
                    << ",\"unavailable\":" << g->unavailable << ",\"contact\":" << g->contact
                    << ",\"stalled\":" << g->stalled << ",\"stalled_with_reserves\":" << g->stalledWithReserves
                    << ",\"stalled_with_inland_surplus\":" << g->stalledWithInlandSurplus << ",\"ready\":" << g->ready
                    << ",\"restricted\":" << g->restricted << "}";
            if(const auto selections = beowulfAI->getProtectedMineSelections())
                out << ", \"protected_mine_selections\": " << selections;
        }
        out << "}" << (i + 1 < world_.getNumPlayers() ? "," : "") << "\n";
    }
    out << "  ]";
    if(!statsGf_.empty())
    {
        // "series": {"gf": [T], "metric_names": [M], "players": [P][T][M]}
        std::vector<std::string> names;
        for(const char* name : beowulf::getEconomyMetricNames())
            names.push_back('"' + std::string(name) + '"');
        out << ",\n  \"series\": {\n    \"gf\": " << jsonArray(statsGf_)
            << ",\n    \"metric_names\": " << jsonArray(names) << ",\n    \"players\": [\n";
        for(unsigned i = 0; i < world_.getNumPlayers(); ++i)
        {
            std::vector<std::string> steps;
            for(const auto& step : statsSeries_)
                steps.push_back(jsonArray(step.at(i)));
            out << "      " << jsonArray(steps) << (i + 1 < world_.getNumPlayers() ? "," : "") << "\n";
        }
        out << "    ]\n  }";
        // "military_series": {"names": [4], "players": [P][T][4]}, same GFs as "series"
        out << ",\n  \"military_series\": {\n    \"names\": [\"military_buildings\", \"troops_in_military_buildings\", "
               "\"soldiers_in_storehouses\", \"military_buildings_lost\"],\n    \"players\": [\n";
        for(unsigned i = 0; i < world_.getNumPlayers(); ++i)
        {
            std::vector<std::string> steps;
            for(const auto& step : militarySeries_)
                steps.push_back(jsonArray(step.at(i)));
            out << "      " << jsonArray(steps) << (i + 1 < world_.getNumPlayers() ? "," : "") << "\n";
        }
        out << "    ]\n  }";
    }
    if(subArmoryNotes_)
    {
        out << ",\n  \"armory_events\": [";
        bool first = true;
        for(const auto& event : armoryEvents_)
        {
            out << (first ? "\n" : ",\n") << "    {\"gf\":" << event.gf << ",\"player\":" << event.player
                << ",\"event\":\"" << event.event << "\"";
            if(event.pos.isValid())
                out << ",\"x\":" << event.pos.x << ",\"y\":" << event.pos.y;
            if(event.ware != GoodType::Nothing)
            {
                const char* ware =
                  event.ware == GoodType::Iron ? "iron" : event.ware == GoodType::Coal ? "coal" : "other";
                out << ",\"ware\":\"" << ware << "\",\"inputs_ready\":" << (event.inputsReady ? "true" : "false");
            }
            out << "}";
            first = false;
        }
        out << "\n  ]";
    }
    if(subArmoryJobs_)
    {
        out << ",\n  \"armory_diagnostics\": [";
        for(unsigned i = 0; i < armoryDiagnostics_.size(); ++i)
            out << (i == 0 ? "\n" : ",\n") << "    " << armoryDiagnostics_[i];
        out << "\n  ]";
    }
    if(subToolWork_)
    {
        out << ",\n  \"tool_events\":" << jsonArray(toolWorkEvents_) << ",\n  \"uncovered_tool_jobs\":[";
        for(unsigned i = 0; i < uncoveredToolJobs_.size(); ++i)
            out << (i ? "," : "") << jsonArray(uncoveredToolJobs_[i]);
        out << "]";
    }
    if(traceTimber_)
        out << ",\n  \"timber\":" << jsonArray(timber_);
    if(traceRegularSupply_)
        out << ",\n  \"supply_producer_events\":" << jsonArray(supplyProducerEvents_)
            << ",\n  \"mining_order_events\":" << jsonArray(miningOrderEvents_)
            << ",\n  \"initial_mining_stocks\":" << (initialMiningStocks_.empty() ? "null" : initialMiningStocks_)
            << ",\n  \"mining_stocks\":" << jsonArray(miningStocks_);
    if(subBreweryOrders_)
        out << ",\n  \"brewing_events\":" << jsonArray(brewingEvents_)
            << ",\n  \"brewing_stocks\":" << jsonArray(brewingStocks_)
            << ",\n  \"beer_transport_events\":" << jsonArray(beerTransportEvents_);
    if(subBuildingRemoval_)
        out << ",\n  \"building_removal_events\":" << jsonArray(buildingRemovalEvents_);
    if(subMilitaryDefense_)
        out << ",\n  \"military_defense_events\":" << jsonArray(militaryDefenseEvents_)
            << ",\n  \"military_defense_samples\":" << jsonArray(militaryDefenseSamples_);
    if(subRecruitment_)
        out << ",\n  \"recruitment_events\":" << jsonArray(recruitmentEvents_)
            << ",\n  \"recruitment_stocks\":" << jsonArray(recruitmentStocks_);
    out << "\n}\n";
}

void HeadlessGame::saveGame(const bfs::path& path) const
{
    // Remove old savegame
    bfs::remove(path);

    Savegame save;
    for(auto& player : world_.getPlayers())
        save.addPlayer(player);
    save.ggs = game_.ggs_;
    save.ggs.exploration = Exploration::Disabled; // no FOW
    save.start_gf = em_.getCurrentGF();
    save.sgd.makeSnapshot(game_);
    save.save(path, "AI Battle");

    bnw::cout << "Savegame written to " << canonical(path) << '\n';
}

std::string toString(const std::chrono::milliseconds& time)
{
    char buffer[90];
    const auto hours = std::chrono::duration_cast<std::chrono::hours>(time);
    const auto minutes = std::chrono::duration_cast<std::chrono::minutes>(time % std::chrono::hours(1));
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(time % std::chrono::minutes(1));
    snprintf(buffer, std::size(buffer), "%03ld:%02ld:%02ld", static_cast<long int>(hours.count()),
             static_cast<long int>(minutes.count()), static_cast<long int>(seconds.count()));
    return std::string(buffer);
}

std::string humanReadableNumber(unsigned num)
{
    std::stringstream ss;
    ss.imbue(std::locale(""));
    ss << std::fixed << num;
    return ss.str();
}

void HeadlessGame::printState()
{
    static bool first_run = true;
    if(first_run)
        first_run = false;
    else
        printConsole("\x1b[%dA",
                     8 + world_.getNumPlayers() + 4 + beowulf::NumEconomyMetrics + 1); // Move cursor back up

    const auto now = std::chrono::steady_clock::now();
    const double elapsedSecs = std::chrono::duration<double>(now - lastReportTime_).count();
    const unsigned gfPerSec =
      elapsedSecs > 0.0 ? static_cast<unsigned>((em_.getCurrentGF() - lastReportGf_) / elapsedSecs) : 0;

    printConsole("┌───────────────┬───────────────────────┬───────────────────────┬────────────────┐\n");
    printConsole(
      "│ GF %10s │ Game Clock  %s │ Wall Clock  %s │ %7s GF/sec │\n", humanReadableNumber(em_.getCurrentGF()).c_str(),
      toString(SPEED_GF_LENGTHS[GameSpeed::Normal] * em_.getCurrentGF()).c_str(),                    // elapsed time
      toString(std::chrono::duration_cast<std::chrono::milliseconds>(now - gameStartTime_)).c_str(), // wall clock
      humanReadableNumber(gfPerSec).c_str());                                                        // GF per second
    printConsole("└───────────────┴───────────────────────┴───────────────────────┴────────────────┘\n");
    printConsole("\n");
    printConsole("┌────────────────────────┬─────────────────┬─────────────┬───────────┬───────────┐\n");
    printConsole("│ Player                 │ Country         │ Buildings   │ Military  │ Gold      │\n");
    printConsole("├────────────────────────┼─────────────────┼─────────────┼───────────┼───────────┤\n");
    for(const auto& player : world_.getPlayers())
    {
        printConsole("│ %s%-22s%s │ %15s │ %11s │ %9s │ %9s │\n", player.isDefeated() ? "\x1b[9m" : "",
                     player.name.c_str(), player.isDefeated() ? "\x1b[29m" : "",
                     humanReadableNumber(player.getStatisticCurrentValue(StatisticType::Country)).c_str(),
                     humanReadableNumber(player.getStatisticCurrentValue(StatisticType::Buildings)).c_str(),
                     humanReadableNumber(player.getStatisticCurrentValue(StatisticType::Military)).c_str(),
                     humanReadableNumber(player.getStatisticCurrentValue(StatisticType::Gold)).c_str());
    }
    printConsole("└────────────────────────┴─────────────────┴─────────────┴───────────┴───────────┘\n");

    printEconomyMetrics();

    lastReportGf_ = em_.getCurrentGF();
    lastReportTime_ = now;
}

void HeadlessGame::printEconomyMetrics()
{
    // Same metrics as used for AWR training / benchmarks (beowulf::EconomyMetric), one row per
    // metric and one column per player.
    if(!metricsTracker_)
        metricsTracker_.emplace(world_.getNumPlayers());
    metricsTracker_->update(world_);

    constexpr int metricWidth = 21;
    constexpr int playerWidth = 11;
    const auto line = [&](const char* left, const char* mid, const char* right) {
        std::string s = left;
        for(int i = 0; i < metricWidth + 2; ++i)
            s += "─";
        for(unsigned p = 0; p < world_.getNumPlayers(); ++p)
        {
            s += mid;
            for(int i = 0; i < playerWidth + 2; ++i)
                s += "─";
        }
        s += right;
        s += '\n';
        printConsole("%s", s.c_str());
    };

    std::vector<std::vector<float>> values;
    for(unsigned playerId = 0; playerId < world_.getNumPlayers(); ++playerId)
        values.push_back(metricsTracker_->get(world_, playerId));

    printConsole("\n");
    line("┌", "┬", "┐");
    printConsole("│ %-*s │", metricWidth, "Economy metric");
    for(const auto& player : world_.getPlayers())
        printConsole(" %*.*s │", playerWidth, playerWidth, player.name.c_str());
    printConsole("\n");
    line("├", "┼", "┤");
    const auto& names = beowulf::getEconomyMetricNames();
    for(unsigned m = 0; m < beowulf::NumEconomyMetrics; ++m)
    {
        printConsole("│ %-*s │", metricWidth, names[m]);
        for(const auto& playerValues : values)
            printConsole(" %*s │", playerWidth,
                         humanReadableNumber(static_cast<unsigned>(std::lround(playerValues.at(m)))).c_str());
        printConsole("\n");
    }
    line("└", "┴", "┘");
}

std::vector<PlayerInfo> generatePlayerInfo(const std::vector<AI::Info>& ais)
{
    std::vector<PlayerInfo> ret;
    for(const AI::Info& ai : ais)
    {
        PlayerInfo pi;
        // PlayerState::AI (not Occupied) so aiInfo actually round-trips through
        // BasePlayerInfo::Serialize/replay recording (it's only (de)serialized for
        // ps == PlayerState::AI) -- replay-data-extraction's per-player "ai" metadata (used e.g.
        // to find AIJH reference players for AWR normalization) depends on this.
        pi.ps = PlayerState::AI;
        pi.aiInfo = ai;
        switch(ai.type)
        {
            case AI::Type::Default: pi.name = "AIJH " + std::to_string(ret.size()); break;
            case AI::Type::Beowulf: pi.name = "Beowulf " + std::to_string(ret.size()); break;
            case AI::Type::Dummy:
            default: pi.name = "Dummy " + std::to_string(ret.size()); break;
        }
        pi.nation = Nation::Romans;
        pi.team = Team::None;
        pi.color = PLAYER_COLORS[ret.size() % PLAYER_COLORS.size()];
        ret.push_back(pi);
    }
    return ret;
}

#ifdef WIN32
HANDLE setupStdOut()
{
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    SetConsoleMode(h, ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    SetConsoleOutputCP(65001);
    return h;
}
#endif

void printConsole(const char* fmt, ...)
{
    char buffer[512];
    va_list args;
    va_start(args, fmt);
    const int len = vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    if(len > 0 && (size_t)len < sizeof(buffer))
    {
#ifdef WIN32
        static auto h = setupStdOut();
        WriteConsoleA(h, buffer, len, 0, 0);
#else
        bnw::cout << buffer;
#endif
    }
}
