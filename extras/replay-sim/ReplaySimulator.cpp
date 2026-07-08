// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ReplaySimulator.h"

#include "EventManager.h"
#include "GamePlayer.h"
#include "ILocalGameState.h"
#include "PlayerInfo.h"
#include "random/Random.h"
#include "Savegame.h"
#include "notifications/BuildingNote.h"
#include "notifications/ExpeditionNote.h"
#include "notifications/NodeNote.h"
#include "notifications/PlayerNodeNote.h"
#include "notifications/ResourceNote.h"
#include "notifications/RoadNote.h"
#include "notifications/ShipNote.h"
#include "notifications/ToolNote.h"
#include "variant.h"
#include "s25util/tmpFile.h"
#include "world/GameWorld.h"
#include "world/MapLoader.h"

#include <stdexcept>
#include <string>
#include <vector>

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
} // namespace

ReplaySimulator::ReplaySimulator(const boost::filesystem::path& replay)
    : replayPath_(replay)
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

    MapLoader::SetupResources(world, false);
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

    while(ExecuteReplayCommandsForCurrentGF(nextReplayGF))
    {
        game_->RunGF();
    }
}

bool ReplaySimulator::ExecuteReplayCommandsForCurrentGF(std::optional<unsigned>& nextReplayGF)
{
    if(!nextReplayGF)
        return false;

    const unsigned curGF = GetCurrentGF();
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
        throw std::runtime_error("Replay is corrupt: " + replayPath_.string() + " at GF " + std::to_string(curGF)
                                 + " (" + e.what() + ")");
    }

    return true;
}

void ReplaySimulator::HandleReplayCommand(
    const Replay::GameCommand& cmd, 
    const AsyncChecksum& expectedChecksum,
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

    notificationSubscriptions_.push_back(
        notifications.subscribe<BuildingNote>([this](const BuildingNote& note) { OnBuildingNote(note, GetCurrentGF()); }));
    notificationSubscriptions_.push_back(notifications.subscribe<ExpeditionNote>([this](const ExpeditionNote& note) {
            OnExpeditionNote(note, GetCurrentGF());
    }));
    notificationSubscriptions_.push_back(
        notifications.subscribe<NodeNote>([this](const NodeNote& note) { OnNodeNote(note, GetCurrentGF()); }));
    notificationSubscriptions_.push_back(notifications.subscribe<PlayerNodeNote>([this](const PlayerNodeNote& note) {
            OnPlayerNodeNote(note, GetCurrentGF());
    }));
    notificationSubscriptions_.push_back(
        notifications.subscribe<ResourceNote>([this](const ResourceNote& note) { OnResourceNote(note, GetCurrentGF()); }));
    notificationSubscriptions_.push_back(
        notifications.subscribe<RoadNote>([this](const RoadNote& note) { OnRoadNote(note, GetCurrentGF()); }));
    notificationSubscriptions_.push_back(
        notifications.subscribe<ShipNote>([this](const ShipNote& note) { OnShipNote(note, GetCurrentGF()); }));
    notificationSubscriptions_.push_back(
        notifications.subscribe<ToolNote>([this](const ToolNote& note) { OnToolNote(note, GetCurrentGF()); }));
}

void ReplaySimulator::OnGameCommand(const gc::GameCommandPtr&, unsigned, uint8_t)
{
}

void ReplaySimulator::OnBuildingNote(const BuildingNote&, unsigned)
{
}

void ReplaySimulator::OnExpeditionNote(const ExpeditionNote&, unsigned)
{
}

void ReplaySimulator::OnNodeNote(const NodeNote&, unsigned)
{
}

void ReplaySimulator::OnPlayerNodeNote(const PlayerNodeNote&, unsigned)
{
}

void ReplaySimulator::OnResourceNote(const ResourceNote&, unsigned)
{
}

void ReplaySimulator::OnRoadNote(const RoadNote&, unsigned)
{
}

void ReplaySimulator::OnShipNote(const ShipNote&, unsigned)
{
}

void ReplaySimulator::OnToolNote(const ToolNote&, unsigned)
{
}
