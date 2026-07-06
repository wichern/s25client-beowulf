// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameEnvironment.h"

#include "EventManager.h"
#include "factories/AIFactory.h"
#include "gameData/GameConsts.h"
#include "gameTypes/MapInfo.h"
#include "GlobalGameSettings.h"
#include "network/PlayerGameCommands.h"
#include "PlayerInfo.h"
#include "random/Random.h"
#include "Replay.h"
#include "RttrConfig.h"
#include "Savegame.h"
#include "world/GameWorld.h"
#include "world/MapLoader.h"

#include <boost/filesystem.hpp>

#include <iostream>

namespace bfs = boost::filesystem;

namespace s25py {

std::vector<PlayerInfo> GeneratePlayerInfo(const std::vector<AI::Info>& ais);

struct GameEnvironmentImpl
{
    const GameSettings settings;
    const GlobalGameSettings ggs;
    Game game;
    GameWorld& world;
    EventManager& em;
    std::vector<std::unique_ptr<AIPlayer>> players;
    Replay replay;

    GameEnvironmentImpl(const GameSettings& settings, const GlobalGameSettings& ggs, const std::vector<PlayerInfo>& playerInfos)
        : settings(settings)
        , ggs(ggs)
        , game(ggs, std::make_unique<EventManager>(0), playerInfos)
        , world(game.world_)
        , em(*static_cast<EventManager*>(game.em_.get()))
    {
        RANDOM.Init(settings.randomSeed);

        MapLoader loader(world);
        auto mapPath = RTTRCONFIG.ExpandPath(settings.mapPath);
        if(!loader.Load(mapPath))
            throw std::runtime_error("Could not load " + settings.mapPath + " from " + mapPath.string());

        players.clear();
        for(unsigned playerId = 0; playerId < world.GetNumPlayers(); ++playerId)
            players.push_back(AIFactory::Create(world.GetPlayer(playerId).aiInfo, playerId, world));
        
        world.InitAfterLoad();
        game.Start(false /*startFromSave*/);

        if (settings.saveReplay) {
            bfs::path replayPath = "auto_replay.s25r";

            // Remove old replay
            bfs::remove(replayPath);

            MapInfo mapInfo;
            mapInfo.filepath = mapPath;
            mapInfo.mapData.CompressFromFile(mapInfo.filepath, &mapInfo.mapChecksum);
            mapInfo.type = MapType::OldMap;
            
            for (unsigned playerId = 0; playerId < world.GetNumPlayers(); ++playerId)
                replay.AddPlayer(world.GetPlayer(playerId));
            replay.ggs = ggs;
            if (!replay.StartRecording(replayPath, mapInfo, settings.randomSeed))
                throw std::runtime_error("Could not start recording replay");
        }
    }

    ~GameEnvironmentImpl()
    {
        if (replay.IsRecording())
            replay.StopRecording();
        replay.Close();
    }
};

GameEnvironment::GameEnvironment()
{
    RTTRCONFIG.Init();
}

GameEnvironment::~GameEnvironment()
{
}

void GameEnvironment::reset(const GameSettings& settings)
{    
    // check that there is exactly one AI of type Beowulf
    int beowulfCount = 0;
    for (const auto& aiType : settings.aiTypes) {
        if (aiType == AI::Type::Beowulf)
            beowulfCount++;
    }
    if (beowulfCount != 1) 
        throw std::runtime_error("There must be exactly one AI of type Beowulf.");

    std::vector<AI::Info> aiInfos;
    for (const auto& aiType : settings.aiTypes) {
        AI::Level level = AI::Level::Easy; // Default level
        aiInfos.emplace_back(aiType, level);
    }

    auto ggs = GlobalGameSettings();
    auto playerInfos = GeneratePlayerInfo(aiInfos);

    impl_ = std::make_unique<GameEnvironmentImpl>(settings, ggs, playerInfos);
}

StepResult GameEnvironment::step(const Action& action)
{
    // Executes the given action and advances to the next nwgf.

    AsyncChecksum checksum;
    if (impl_->replay.IsRecording())
        checksum = AsyncChecksum::create(impl_->game);

    static_cast<void>(action); // Suppress unused variable warning

    // Execute the game commands for each player
    for (auto& player : impl_->players) {
        PlayerGameCommands cmds;
        cmds.gcs = player->FetchGameCommands();
        if (impl_->replay.IsRecording() && !cmds.gcs.empty())
        {
            cmds.checksum = checksum;
            impl_->replay.AddGameCommand(impl_->em.GetCurrentGF(), player->GetPlayerId(), cmds);
        }

        for(const gc::GameCommandPtr& gc : cmds.gcs)
            gc->Execute(impl_->world, player->GetPlayerId());
    }

    static constexpr unsigned c_nwf = 20; // Number of world frames to advance per step
    for (unsigned i = 0; i < c_nwf && !impl_->game.IsGameFinished(); ++i) {
        for (auto& player : impl_->players)
            player->RunGF(impl_->em.GetCurrentGF(), false);

        impl_->game.RunGF();
    }

    if(impl_->replay.IsRecording())
        impl_->replay.UpdateLastGF(impl_->em.GetCurrentGF());

    // Calculate the reward and check if the game is terminated or truncated
    StepResult result;
    result.reward = 0.0f; // Placeholder reward
    result.terminated = impl_->game.IsGameFinished();
    result.truncated = false;  // Placeholder truncated flag
    return result;
}

Observation GameEnvironment::getObservation(ObservationType type) const
{
    // Return the current observation based on the specified type
    Observation obs;

    switch (type) {
        case ObservationType::Strategic:
            // Fill obs.data with the full observation data
            break;
        case ObservationType::BuildOrder:
            // Fill obs.data with partial observation data
            break;
        case ObservationType::BuildLocation:
            // Fill obs.data with partial observation data
            break;
        case ObservationType::Combat:
            // Fill obs.data with partial observation data
            break;
        default:
            throw std::runtime_error("Unknown observation type");
    }

    // Placeholder implementation
    obs.data = {}; // Fill with actual observation data
    obs.shape = {}; // Fill with actual observation shape
    obs.validCount = -1; // Set valid count if applicable
    return obs;
}

std::vector<PlayerInfo> GeneratePlayerInfo(const std::vector<AI::Info>& ais)
{
    std::vector<PlayerInfo> ret;
    for(const AI::Info& ai : ais)
    {
        PlayerInfo pi;
        pi.ps = PlayerState::Occupied;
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
        ret.push_back(pi);
    }
    return ret;
}

} // namespace s25py