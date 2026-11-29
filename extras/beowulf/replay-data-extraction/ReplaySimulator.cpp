// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ReplaySimulator.h"

#include "EventManager.h"
#include "GamePlayer.h"
#include "ILocalGameState.h"
#include "PlayerInfo.h"
#include "Savegame.h"
#include "notifications/BuildingNote.h"
#include "notifications/ExpeditionNote.h"
#include "notifications/NodeNote.h"
#include "notifications/PlayerNodeNote.h"
#include "notifications/ResourceNote.h"
#include "notifications/RoadNote.h"
#include "notifications/ShipNote.h"
#include "notifications/ToolNote.h"
#include "random/Random.h"
#include "variant.h"
#include "world/GameWorld.h"
#include "world/MapLoader.h"
#include "gameData/GameConsts.h"
#include "s25util/tmpFile.h"
#include <boost/nowide/iostream.hpp>

#include <cstdarg>
#include <cstdio>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef WIN32
#    include "Windows.h"
#endif

namespace bnw = boost::nowide;

namespace {
struct ReplayGameState : ILocalGameState
{
public:
    unsigned GetPlayerId() const override { return 0; }
    bool IsHost() const override { return true; }
    std::string FormatGFTime(unsigned) const override { return {}; }
    void SystemChat(const std::string&) override {}
};

#ifdef WIN32
HANDLE setupStdOut()
{
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    SetConsoleMode(h, ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    SetConsoleOutputCP(65001);
    return h;
}
#endif

#if defined(__MINGW32__) && !defined(__clang__)
void printConsole(const char* fmt, ...) __attribute__((format(gnu_printf, 1, 2)));
#elif defined __GNUC__
void printConsole(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
#else
void printConsole(const char* fmt, ...);
#endif

void printConsole(const char* fmt, ...)
{
    char buffer[512];
    va_list args;
    va_start(args, fmt);
    const int len = vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    if(len > 0 && static_cast<size_t>(len) < sizeof(buffer))
    {
#ifdef WIN32
        static auto h = setupStdOut();
        WriteConsoleA(h, buffer, len, 0, 0);
#else
        bnw::cout << buffer;
#endif
    }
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

/// How often the live progress display is refreshed. Kept short so that even fast replays (which
/// can process thousands of GF per second) still show a few intermediate frames instead of
/// jumping straight from 0% to ~100% between the first and only redraw.
constexpr auto kProgressReportInterval = std::chrono::milliseconds(100);
} // namespace

ReplaySimulator::ReplaySimulator(const boost::filesystem::path& replay) : replayPath_(replay)
{
    if(!replay_.LoadHeader(replayPath_))
        throw std::runtime_error("Replay is corrupt: " + replayPath_.string() + " (Could not read replay header)");

    if(!replay_.LoadGameData(mapInfo_))
        throw std::runtime_error("Replay is corrupt: " + replayPath_.string() + " (Could not read replay game data)");

    std::vector<PlayerInfo> players;
    players.reserve(replay_.GetNumPlayers());
    for(unsigned i = 0; i < replay_.GetNumPlayers(); ++i)
        players.emplace_back(replay_.GetPlayer(i));

    game_ = std::make_unique<Game>(replay_.ggs, /*startGF*/ 0, players);
    RANDOM.Init(replay_.getSeed());

    LoadGameFromReplay();
    game_->world_.InitAfterLoad();
    game_->Start(mapInfo_.savegame != nullptr);
    RegisterNotificationHooks();
}

void ReplaySimulator::LoadGameFromReplay()
{
    if(mapInfo_.savegame)
    {
        ReplayGameState gameState;
        mapInfo_.savegame->sgd.ReadSnapshot(*game_, gameState);
        return;
    }

    TmpFile mapFile;
    mapFile.close();
    if(!mapInfo_.mapData.DecompressToFile(mapFile.filePath))
        throw std::runtime_error("Failed to unpack map data from replay");

    GameWorld& world = game_->world_;
    MapLoader loader(world);
    if(!loader.Load(mapFile.filePath))
        throw std::runtime_error("Failed to load unpacked map from replay");

    // Mirrors GameClient.cpp's StartGame(): replays from before minor version 3 were recorded without the
    // "remove invalid fish" fix, so they must be replayed the same (unfixed) way to stay in sync; replays at
    // or after version 3 were already recorded with the fix applied and must have it reapplied identically.
    const bool fixFish = replay_.GetMinorVersion() >= 3;
    MapLoader::SetupResources(world, fixFish);
    for(unsigned i = 0; i < world.GetNumPlayers(); ++i)
        world.GetPlayer(i).MakeStartPacts();
}

void ReplaySimulator::Run()
{
    std::optional<unsigned> nextReplayGF;
    try
    {
        nextReplayGF = replay_.ReadGF();
    } catch(const std::exception& e)
    {
        throw std::runtime_error("Replay is corrupt: " + replayPath_.string() + " (" + e.what() + ")");
    }

    startTime_ = std::chrono::steady_clock::now();
    lastReportTime_ = startTime_;
    auto nextReport = startTime_ + kProgressReportInterval;
    PrintProgress();

    while(ExecuteReplayCommandsForCurrentGF(nextReplayGF))
    {
        game_->RunGF();

        if(std::chrono::steady_clock::now() > nextReport)
        {
            nextReport += kProgressReportInterval;
            PrintProgress();
        }
    }
    PrintProgress();
    bnw::cout << '\n';
}

bool ReplaySimulator::ExecuteReplayCommandsForCurrentGF(std::optional<unsigned>& nextReplayGF)
{
    if(!nextReplayGF)
        return false;

    const unsigned curGF = GetCurrentGF();
    OnGFStart(curGF);
    AsyncChecksum checksum;
    try
    {
        if(*nextReplayGF == curGF)
            checksum = AsyncChecksum::create(*game_);

        while(nextReplayGF && *nextReplayGF == curGF)
        {
            const auto command = replay_.ReadCommand();
            visit(composeVisitor([](const Replay::ChatCommand&) {},
                                 [this, &checksum, curGF](const Replay::GameCommand& cmd) {
                                     HandleReplayCommand(cmd, checksum, curGF);
                                 }),
                  command);

            nextReplayGF = replay_.ReadGF();
        }
    } catch(const std::exception& e)
    {
        throw std::runtime_error("Replay is corrupt: " + replayPath_.string() + " at GF " + std::to_string(curGF) + " ("
                                 + e.what() + ")");
    }

    return true;
}

void ReplaySimulator::HandleReplayCommand(const Replay::GameCommand& cmd, const AsyncChecksum& expectedChecksum,
                                          const unsigned curGF)
{
    for(const gc::GameCommandPtr& gc : cmd.cmds.gcs)
    {
        OnGameCommand(gc, curGF, cmd.player);
        gc->Execute(game_->world_, cmd.player);
    }

    const AsyncChecksum& replayChecksum = cmd.cmds.checksum;
    if(replayChecksum.randChecksum != 0 && replayChecksum != expectedChecksum)
        throw std::runtime_error("Replay async checksum mismatch at GF " + std::to_string(curGF));
}

unsigned ReplaySimulator::GetCurrentGF() const
{
    return game_->em_->GetCurrentGF();
}

void ReplaySimulator::RegisterNotificationHooks()
{
    auto& notifications = game_->world_.GetNotifications();

    notificationSubscriptions_.push_back(notifications.subscribe<BuildingNote>(
      [this](const BuildingNote& note) { OnBuildingNote(note, GetCurrentGF()); }));
    notificationSubscriptions_.push_back(notifications.subscribe<ExpeditionNote>(
      [this](const ExpeditionNote& note) { OnExpeditionNote(note, GetCurrentGF()); }));
    notificationSubscriptions_.push_back(
      notifications.subscribe<NodeNote>([this](const NodeNote& note) { OnNodeNote(note, GetCurrentGF()); }));
    notificationSubscriptions_.push_back(notifications.subscribe<PlayerNodeNote>(
      [this](const PlayerNodeNote& note) { OnPlayerNodeNote(note, GetCurrentGF()); }));
    notificationSubscriptions_.push_back(notifications.subscribe<ResourceNote>(
      [this](const ResourceNote& note) { OnResourceNote(note, GetCurrentGF()); }));
    notificationSubscriptions_.push_back(
      notifications.subscribe<RoadNote>([this](const RoadNote& note) { OnRoadNote(note, GetCurrentGF()); }));
    notificationSubscriptions_.push_back(
      notifications.subscribe<ShipNote>([this](const ShipNote& note) { OnShipNote(note, GetCurrentGF()); }));
    notificationSubscriptions_.push_back(
      notifications.subscribe<ToolNote>([this](const ToolNote& note) { OnToolNote(note, GetCurrentGF()); }));
}

void ReplaySimulator::OnGFStart(unsigned) {}

void ReplaySimulator::OnGameCommand(const gc::GameCommandPtr&, unsigned, uint8_t) {}

void ReplaySimulator::OnBuildingNote(const BuildingNote&, unsigned) {}

void ReplaySimulator::OnExpeditionNote(const ExpeditionNote&, unsigned) {}

void ReplaySimulator::OnNodeNote(const NodeNote&, unsigned) {}

void ReplaySimulator::OnPlayerNodeNote(const PlayerNodeNote&, unsigned) {}

void ReplaySimulator::OnResourceNote(const ResourceNote&, unsigned) {}

void ReplaySimulator::OnRoadNote(const RoadNote&, unsigned) {}

void ReplaySimulator::OnShipNote(const ShipNote&, unsigned) {}

void ReplaySimulator::OnToolNote(const ToolNote&, unsigned) {}

void ReplaySimulator::PrintProgress()
{
    static bool firstRun = true;
    if(firstRun)
        firstRun = false;
    else
        printConsole("\x1b[%dA", 3); // Move cursor back up

    const unsigned curGF = GetCurrentGF();
    const unsigned totalGF = replay_.GetLastGF();
    const double percent = totalGF > 0 ? 100.0 * curGF / totalGF : 0.0;

    const auto now = std::chrono::steady_clock::now();
    const double elapsedSecs = std::chrono::duration<double>(now - lastReportTime_).count();
    const unsigned gfPerSec = elapsedSecs > 0.0 ? static_cast<unsigned>((curGF - lastReportGf_) / elapsedSecs) : 0;

    printConsole("┌───────────────┬────────────┬───────────────────────┬───────────────────────┬────────────────┐\n");
    printConsole(
      "│ GF %10s │ %9.1f%% │ Game Clock  %s │ Wall Clock  %s │ %7s GF/sec │\n", HumanReadableNumber(curGF).c_str(),
      percent,
      ToString(SPEED_GF_LENGTHS[GameSpeed::Normal] * curGF).c_str(),                             // elapsed game time
      ToString(std::chrono::duration_cast<std::chrono::milliseconds>(now - startTime_)).c_str(), // wall clock
      HumanReadableNumber(gfPerSec).c_str());                                                    // GF per second
    printConsole("└───────────────┴────────────┴───────────────────────┴───────────────────────┴────────────────┘\n");

    lastReportGf_ = curGF;
    lastReportTime_ = now;
}
