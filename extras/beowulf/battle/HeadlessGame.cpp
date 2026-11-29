// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "HeadlessGame.h"
#include "AsciiMap.h"
#include "EventManager.h"
#include "GamePlayer.h"
#include "GlobalGameSettings.h"
#include "PlayerInfo.h"
#include "Savegame.h"
#include "buildings/nobUsual.h"
#include "factories/AIFactory.h"
#include "helpers/EnumRange.h"
#include "network/PlayerGameCommands.h"
#include "world/GameWorld.h"
#include "world/MapLoader.h"
#include "gameTypes/MapInfo.h"
#include "gameTypes/StatisticTypes.h"
#include "gameData/BuildingProperties.h"
#include "gameData/GameConsts.h"
#include "s25util/colors.h"
#include <boost/nowide/fstream.hpp>
#include <boost/nowide/iostream.hpp>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <optional>
#include <sstream>
#ifdef WIN32
#    include "Windows.h"
#endif

std::vector<PlayerInfo> GeneratePlayerInfo(const std::vector<AI::Info>& ais);
std::string ToString(const std::chrono::milliseconds& time);
std::string HumanReadableNumber(unsigned num);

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
    : map_(map), game_(ggs, std::make_unique<EventManager>(0), GeneratePlayerInfo(ais)), world_(game_.world_),
      em_(*static_cast<EventManager*>(game_.em_.get()))
{
    MapLoader loader(world_);
    if(!loader.Load(map))
        throw std::runtime_error("Could not load " + map.string());
    MapLoader::SetupResources(world_);

    if(!luaPath.empty())
    {
        if(!loader.LoadLuaScript(game_, localState_, luaPath))
            throw std::runtime_error("Failed to load Lua script: " + luaPath.string());
        world_.GetLua().setSuppressStdout(true);
        luaPath_ = luaPath;
        bnw::cout << "Lua script loaded: " << luaPath << '\n';
    }

    players_.clear();
    for(unsigned playerId = 0; playerId < world_.GetNumPlayers(); ++playerId)
        players_.push_back(AIFactory::Create(world_.GetPlayer(playerId).aiInfo, playerId, world_));

    world_.InitAfterLoad();
}

HeadlessGame::~HeadlessGame()
{
    Close();
}

void HeadlessGame::Run(unsigned maxGF)
{
    AsyncChecksum checksum;
    gameStartTime_ = std::chrono::steady_clock::now();
    lastReportTime_ = gameStartTime_;
    auto nextReport = gameStartTime_ + kProgressReportInterval;

    game_.Start(false);

    while(em_.GetCurrentGF() < maxGF && !game_.IsGameFinished())
    {
        // In the actual game, the network frame intervall is based on ping (highest_ping < NFW-length < 20*gf_length).
        bool isnfw = em_.GetCurrentGF() % 20 == 0;

        if(isnfw)
        {
            if(replay_.IsRecording())
                checksum = AsyncChecksum::create(game_);
            for(unsigned playerId = 0; playerId < world_.GetNumPlayers(); ++playerId)
            {
                world_.GetPlayer(playerId);
                AIPlayer* player = players_[playerId].get();
                PlayerGameCommands cmds;
                cmds.gcs = player->FetchGameCommands();

                if(replay_.IsRecording() && !cmds.gcs.empty())
                {
                    cmds.checksum = checksum;
                    replay_.AddGameCommand(em_.GetCurrentGF(), playerId, cmds);
                }

                for(const gc::GameCommandPtr& gc : cmds.gcs)
                    gc->Execute(world_, player->GetPlayerId());
            }
        }

        for(auto& player : players_)
            player->RunGF(em_.GetCurrentGF(), isnfw);

        game_.RunGF();

        UpdateStats(em_.GetCurrentGF());

        if(replay_.IsRecording())
            replay_.UpdateLastGF(em_.GetCurrentGF());

        if(std::chrono::steady_clock::now() > nextReport)
        {
            nextReport += kProgressReportInterval;
            PrintState();
        }
    }
    PrintState();
}

void HeadlessGame::UpdateStats(unsigned gf)
{
    // The tracker must see every statistic step (they are reset afterwards), so update it more
    // often than the recording interval if that one is large. It is always updated as PrintState()
    // shows the metrics, too.
    constexpr unsigned maxUpdateIntervalGf = 500;
    const bool record = statsInterval_ > 0 && gf % statsInterval_ == 0;
    if(!record && gf % maxUpdateIntervalGf != 0)
        return;
    if(!metricsTracker_)
        metricsTracker_.emplace(world_.GetNumPlayers());
    metricsTracker_->Update(world_);
    if(!record)
        return;
    statsGf_.push_back(gf);
    auto& step = statsSeries_.emplace_back();
    for(unsigned playerId = 0; playerId < world_.GetNumPlayers(); ++playerId)
        step.push_back(metricsTracker_->Get(world_, playerId));
}

void HeadlessGame::Close()
{
    bnw::cout << '\n';

    if(replay_.IsRecording())
    {
        replay_.StopRecording();
        bnw::cout << "Replay written to " << canonical(replayPath_) << '\n';
    }

    replay_.Close();
}

void HeadlessGame::RecordReplay(const bfs::path& path, unsigned random_init)
{
    // Remove old replay
    bfs::remove(path);

    replayPath_ = path;

    MapInfo mapInfo;
    mapInfo.filepath = map_;
    mapInfo.mapData.CompressFromFile(mapInfo.filepath, &mapInfo.mapChecksum);
    mapInfo.type = MapType::OldMap;

    if(!luaPath_.empty() && bfs::exists(luaPath_))
    {
        mapInfo.luaFilepath = luaPath_;
        mapInfo.luaData.CompressFromFile(luaPath_, &mapInfo.luaChecksum);
    }

    for(auto& player : world_.getPlayers())
        replay_.AddPlayer(player);
    replay_.ggs = game_.ggs_;
    if(!replay_.StartRecording(path, mapInfo, random_init))
        throw std::runtime_error("Replayfile could not be opened!");
}

void HeadlessGame::PrintAsciiMap() const
{
    AsciiMap map(world_);
    for(unsigned playerId = 0; playerId < world_.GetNumPlayers(); ++playerId)
        map.drawPlayer(playerId);
    map.write(bnw::cout);
}

namespace {
const char* AITypeName(AI::Type type)
{
    switch(type)
    {
        case AI::Type::Default: return "aijh";
        case AI::Type::Beowulf: return "beowulf";
        case AI::Type::Dummy: return "dummy";
    }
    return "unknown";
}

const char* StatisticName(StatisticType type)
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

std::string JsonEscape(const std::string& str)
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
std::string JsonArray(const Container& values)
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
std::string PlayerDetailsJson(const GamePlayer& player)
{
    const BuildingRegister& reg = player.GetBuildingRegister();
    const BuildingCount counts = reg.GetBuildingNums();
    std::vector<unsigned> buildings, sites, unoccupied;
    unsigned numUnoccupied = 0;
    for(const auto bt : helpers::enumRange<BuildingType>())
    {
        buildings.push_back(counts.buildings[bt]);
        sites.push_back(counts.buildingSites[bt]);
        unsigned numUnoccupiedOfType = 0;
        if(BuildingProperties::IsUsual(bt))
        {
            for(const nobUsual* bld : reg.GetBuildings(bt))
            {
                if(!bld->HasWorker())
                    ++numUnoccupiedOfType;
            }
        }
        unoccupied.push_back(numUnoccupiedOfType);
        numUnoccupied += numUnoccupiedOfType;
    }
    const Inventory& inv = player.GetInventory();
    std::vector<unsigned> goods, jobs;
    for(const auto good : helpers::enumRange<GoodType>())
        goods.push_back(inv[good]);
    for(const auto job : helpers::enumRange<Job>())
        jobs.push_back(inv[job]);

    std::ostringstream ss;
    ss << "\"buildings\": " << JsonArray(buildings) << ", \"building_sites\": " << JsonArray(sites)
       << ", \"unoccupied_buildings\": " << JsonArray(unoccupied) << ", \"num_unoccupied_buildings\": " << numUnoccupied
       << ", \"goods\": " << JsonArray(goods) << ", \"jobs\": " << JsonArray(jobs);
    return ss.str();
}
} // namespace

void HeadlessGame::WriteResultJson(const bfs::path& path, unsigned maxGF) const
{
    // Same rule as Game::CheckObjective (no teams in ai-battle): the alive player with the most land.
    std::optional<unsigned> leader;
    unsigned maxCountry = 0;
    for(unsigned i = 0; i < world_.GetNumPlayers(); ++i)
    {
        const GamePlayer& player = world_.GetPlayer(i);
        const unsigned country = player.GetStatisticCurrentValue(StatisticType::Country);
        if(!player.IsDefeated() && country > maxCountry)
        {
            maxCountry = country;
            leader = i;
        }
    }
    const bool finished = game_.IsGameFinished();

    bnw::ofstream out(path);
    if(!out)
        throw std::runtime_error("Could not open result file " + path.string());

    const auto optToJson = [](const std::optional<unsigned>& v) {
        return v ? std::to_string(*v) : std::string("null");
    };
    out << "{\n";
    out << "  \"gf\": " << em_.GetCurrentGF() << ",\n";
    out << "  \"max_gf\": " << maxGF << ",\n";
    out << "  \"map\": \"" << JsonEscape(map_.filename().string()) << "\",\n";
    out << "  \"finished\": " << (finished ? "true" : "false") << ",\n";
    out << "  \"winner\": " << optToJson(finished ? leader : std::nullopt) << ",\n";
    out << "  \"leader\": " << optToJson(leader) << ",\n";
    out << "  \"players\": [\n";
    for(unsigned i = 0; i < world_.GetNumPlayers(); ++i)
    {
        const GamePlayer& player = world_.GetPlayer(i);
        const auto aiName = resultAINames_.find(i);
        out << "    {\"id\": " << i << ", \"name\": \"" << JsonEscape(player.name) << "\", \"ai\": \""
            << (aiName != resultAINames_.end() ? JsonEscape(aiName->second) : AITypeName(player.aiInfo.type))
            << "\", \"defeated\": " << (player.IsDefeated() ? "true" : "false")
            << ", \"stats\": {";
        bool first = true;
        for(const auto stat : helpers::enumRange<StatisticType>())
        {
            out << (first ? "" : ", ") << '"' << StatisticName(stat) << "\": " << player.GetStatisticCurrentValue(stat);
            first = false;
        }
        out << "}, " << PlayerDetailsJson(player) << "}" << (i + 1 < world_.GetNumPlayers() ? "," : "") << "\n";
    }
    out << "  ]";
    if(!statsGf_.empty())
    {
        // "series": {"gf": [T], "metric_names": [M], "players": [P][T][M]}
        std::vector<std::string> names;
        for(const char* name : beowulf::GetEconomyMetricNames())
            names.push_back('"' + std::string(name) + '"');
        out << ",\n  \"series\": {\n    \"gf\": " << JsonArray(statsGf_)
            << ",\n    \"metric_names\": " << JsonArray(names) << ",\n    \"players\": [\n";
        for(unsigned i = 0; i < world_.GetNumPlayers(); ++i)
        {
            std::vector<std::string> steps;
            for(const auto& step : statsSeries_)
                steps.push_back(JsonArray(step.at(i)));
            out << "      " << JsonArray(steps) << (i + 1 < world_.GetNumPlayers() ? "," : "") << "\n";
        }
        out << "    ]\n  }";
    }
    out << "\n}\n";
}

void HeadlessGame::SaveGame(const bfs::path& path) const
{
    // Remove old savegame
    bfs::remove(path);

    Savegame save;
    for(auto& player : world_.getPlayers())
        save.AddPlayer(player);
    save.ggs = game_.ggs_;
    save.ggs.exploration = Exploration::Disabled; // no FOW
    save.start_gf = em_.GetCurrentGF();
    save.sgd.MakeSnapshot(game_);
    save.Save(path, "AI Battle");

    bnw::cout << "Savegame written to " << canonical(path) << '\n';
}

std::string ToString(const std::chrono::milliseconds& time)
{
    char buffer[90];
    const auto hours = std::chrono::duration_cast<std::chrono::hours>(time);
    const auto minutes = std::chrono::duration_cast<std::chrono::minutes>(time % std::chrono::hours(1));
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(time % std::chrono::minutes(1));
    snprintf(buffer, std::size(buffer), "%03ld:%02ld:%02ld", static_cast<long int>(hours.count()),
             static_cast<long int>(minutes.count()), static_cast<long int>(seconds.count()));
    return std::string(buffer);
}

std::string HumanReadableNumber(unsigned num)
{
    std::stringstream ss;
    ss.imbue(std::locale(""));
    ss << std::fixed << num;
    return ss.str();
}

void HeadlessGame::PrintState()
{
    static bool first_run = true;
    if(first_run)
        first_run = false;
    else
        printConsole("\x1b[%dA",
                     8 + world_.GetNumPlayers() + 4 + beowulf::NumEconomyMetrics + 1); // Move cursor back up

    const auto now = std::chrono::steady_clock::now();
    const double elapsedSecs = std::chrono::duration<double>(now - lastReportTime_).count();
    const unsigned gfPerSec =
      elapsedSecs > 0.0 ? static_cast<unsigned>((em_.GetCurrentGF() - lastReportGf_) / elapsedSecs) : 0;

    printConsole("┌───────────────┬───────────────────────┬───────────────────────┬────────────────┐\n");
    printConsole(
      "│ GF %10s │ Game Clock  %s │ Wall Clock  %s │ %7s GF/sec │\n", HumanReadableNumber(em_.GetCurrentGF()).c_str(),
      ToString(SPEED_GF_LENGTHS[GameSpeed::Normal] * em_.GetCurrentGF()).c_str(),                    // elapsed time
      ToString(std::chrono::duration_cast<std::chrono::milliseconds>(now - gameStartTime_)).c_str(), // wall clock
      HumanReadableNumber(gfPerSec).c_str());                                                        // GF per second
    printConsole("└───────────────┴───────────────────────┴───────────────────────┴────────────────┘\n");
    printConsole("\n");
    printConsole("┌────────────────────────┬─────────────────┬─────────────┬───────────┬───────────┐\n");
    printConsole("│ Player                 │ Country         │ Buildings   │ Military  │ Gold      │\n");
    printConsole("├────────────────────────┼─────────────────┼─────────────┼───────────┼───────────┤\n");
    for(const auto& player : world_.getPlayers())
    {
        printConsole("│ %s%-22s%s │ %15s │ %11s │ %9s │ %9s │\n", player.IsDefeated() ? "\x1b[9m" : "",
                     player.name.c_str(), player.IsDefeated() ? "\x1b[29m" : "",
                     HumanReadableNumber(player.GetStatisticCurrentValue(StatisticType::Country)).c_str(),
                     HumanReadableNumber(player.GetStatisticCurrentValue(StatisticType::Buildings)).c_str(),
                     HumanReadableNumber(player.GetStatisticCurrentValue(StatisticType::Military)).c_str(),
                     HumanReadableNumber(player.GetStatisticCurrentValue(StatisticType::Gold)).c_str());
    }
    printConsole("└────────────────────────┴─────────────────┴─────────────┴───────────┴───────────┘\n");

    PrintEconomyMetrics();

    lastReportGf_ = em_.GetCurrentGF();
    lastReportTime_ = now;
}

void HeadlessGame::PrintEconomyMetrics()
{
    // Same metrics as used for AWR training / benchmarks (beowulf::EconomyMetric), one row per
    // metric and one column per player.
    if(!metricsTracker_)
        metricsTracker_.emplace(world_.GetNumPlayers());
    metricsTracker_->Update(world_);

    constexpr int metricWidth = 21;
    constexpr int playerWidth = 11;
    const auto line = [&](const char* left, const char* mid, const char* right) {
        std::string s = left;
        for(int i = 0; i < metricWidth + 2; ++i)
            s += "─";
        for(unsigned p = 0; p < world_.GetNumPlayers(); ++p)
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
    for(unsigned playerId = 0; playerId < world_.GetNumPlayers(); ++playerId)
        values.push_back(metricsTracker_->Get(world_, playerId));

    printConsole("\n");
    line("┌", "┬", "┐");
    printConsole("│ %-*s │", metricWidth, "Economy metric");
    for(const auto& player : world_.getPlayers())
        printConsole(" %*.*s │", playerWidth, playerWidth, player.name.c_str());
    printConsole("\n");
    line("├", "┼", "┤");
    const auto& names = beowulf::GetEconomyMetricNames();
    for(unsigned m = 0; m < beowulf::NumEconomyMetrics; ++m)
    {
        printConsole("│ %-*s │", metricWidth, names[m]);
        for(const auto& playerValues : values)
            printConsole(" %*s │", playerWidth,
                         HumanReadableNumber(static_cast<unsigned>(std::lround(playerValues.at(m)))).c_str());
        printConsole("\n");
    }
    line("└", "┴", "┘");
}

std::vector<PlayerInfo> GeneratePlayerInfo(const std::vector<AI::Info>& ais)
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
