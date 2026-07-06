// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ReplaySimulator.h"

#include "EventManager.h"
#include "GameCommandViewer.h"
#include "GamePlayer.h"
#include "ILocalGameState.h"
#include "PlayerInfo.h"
#include "random/Random.h"
#include "Savegame.h"
#include "variant.h"
#include "s25util/tmpFile.h"
#include "world/GameWorld.h"
#include "world/MapLoader.h"

#include <boost/nowide/iostream.hpp>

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

    try
    {
        nextReplayGF_ = replay_.ReadGF();
        if(!nextReplayGF_)
            reachedReplayEnd_ = true;
    } catch(const std::exception& e)
    {
        throw std::runtime_error("Replay is corrupt: " + replayPath_.string() + " (" + e.what() + ")");
    }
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
    auto& em = *static_cast<EventManager*>(game_->em_.get());
    while(!reachedReplayEnd_)
    {
        ExecuteReplayCommandsForCurrentGF();
        game_->RunGF();
    }

    bnw::cout << "Replay simulation finished: GF=" << em.GetCurrentGF()
              << ", commands_executed=" << commandsExecuted_ << '\n';
}

void ReplaySimulator::ExecuteReplayCommandsForCurrentGF()
{
    const auto& em = *static_cast<EventManager*>(game_->em_.get());
    const unsigned curGF = em.GetCurrentGF();
    AsyncChecksum checksum;
    try
    {
        if(nextReplayGF_ && *nextReplayGF_ == curGF)
            checksum = AsyncChecksum::create(*game_);

        while(nextReplayGF_ && *nextReplayGF_ == curGF)
        {
            const auto command = replay_.ReadCommand();
            visit(composeVisitor([](const Replay::ChatCommand&) {},
                                 [this, &checksum, curGF](const Replay::GameCommand& cmd) {
                                     HandleReplayCommand(cmd, checksum, curGF);
                                 }),
                  command);

            nextReplayGF_ = replay_.ReadGF();
            if(!nextReplayGF_)
                reachedReplayEnd_ = true;
        }
    } catch(const std::exception& e)
    {
        throw std::runtime_error("Replay is corrupt: " + replayPath_.string() + " at GF " + std::to_string(curGF)
                                 + " (" + e.what() + ")");
    }
}

void ReplaySimulator::HandleReplayCommand(const Replay::GameCommand& cmd, const AsyncChecksum& expectedChecksum,
                                          const unsigned curGF)
{
    GameWorld& world = game_->world_;
    for(const gc::GameCommandPtr& gc : cmd.cmds.gcs)
    {
        OnGameCommand(gc, curGF, cmd.player);
        gc->Execute(world, cmd.player);
    }

    ++commandsExecuted_;

    const AsyncChecksum& replayChecksum = cmd.cmds.checksum;
    if(replayChecksum.randChecksum != 0 && replayChecksum != expectedChecksum)
        throw std::runtime_error("Replay async checksum mismatch at GF " + std::to_string(curGF));
}

void ReplaySimulator::OnGameCommand(const gc::GameCommandPtr& cmd, unsigned curGF, uint8_t playerId)
{
    gc::GameCommandViewer viewer(cmd);

    switch (viewer.GetType())
    {
    case gc::GCType::SetBuildingsite:
        bnw::cout << "GF=" << curGF << " player=" << static_cast<unsigned>(playerId)
                  << " gc_type=" << static_cast<unsigned>(viewer.GetType())
                  << " building=" << static_cast<unsigned>(viewer.GetBuildingType()) << '\n';
        break;
    default:
        break;
    }
}
