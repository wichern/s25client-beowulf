// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameEnvironment.h"

#include "PpoPlayer.h"

#include "EconomyMetrics.h"
#include "EventManager.h"
#include "GlobalGameSettings.h"
#include "PlayerInfo.h"
#include "Replay.h"
#include "RttrConfig.h"
#include "Savegame.h"
#include "factories/AIFactory.h"
#include "network/PlayerGameCommands.h"
#include "random/Random.h"
#include "world/GameWorld.h"
#include "world/MapLoader.h"
#include "gameTypes/MapInfo.h"
#include "gameData/GameConsts.h"

#include <boost/filesystem.hpp>

#include <stdexcept>

namespace bfs = boost::filesystem;

namespace s25py {

std::vector<PlayerInfo> GeneratePlayerInfo(const std::vector<AI::Info>& ais, unsigned ppoPlayerId);

namespace {
    /// Per-decision-interval discount for the potential-based reward shaping
    /// `gamma * Phi(s') - Phi(s)` (see extras/beowulf/AGENTS.md's Chapter 3). Close to 1 since
    /// BuildOrderDecisionIntervalGf is short relative to a game.
    constexpr float RewardDiscount = 0.999f;
    /// Terminal bonus added to the last step's reward when the episode ends (win/loss signal on
    /// top of the dense potential-based shaping).
    constexpr float WinBonus = 10.f;
    constexpr float LossBonus = -10.f;

    /// Convert PpoPlayer's cached beowulf::Observation (+ its decision-type bookkeeping) into the
    /// pybind11-facing s25py::Observation.
    Observation ToS25Observation(const PpoPlayer& ppoPlayer)
    {
        Observation result;
        switch(ppoPlayer.GetPendingDecisionType())
        {
            case PendingDecisionType::None: return result;
            case PendingDecisionType::BuildOrder:
                result.type = ObservationType::BuildOrder;
                result.global = ppoPlayer.GetPendingObservation().global;
                return result;
            case PendingDecisionType::BuildLocation:
            {
                const beowulf::Observation& obs = ppoPlayer.GetPendingObservation();
                result.type = ObservationType::BuildLocation;
                result.global = obs.global;
                result.candidates = obs.candidates;
                result.numCandidates = obs.numCandidates;
                result.candidateFeatureDim = obs.candidateFeatureDim;
                result.buildingType = ppoPlayer.GetPendingBuildingType();
                return result;
            }
        }
        return result;
    }
} // namespace

struct GameEnvironmentImpl
{
    const GameSettings settings;
    const GlobalGameSettings ggs;
    Game game;
    GameWorld& world;
    EventManager& em;
    std::vector<std::unique_ptr<AIPlayer>> players;
    PpoPlayer* ppoPlayer = nullptr;
    Replay replay;

    /// Tracks the chapter-2/3 economy metrics (Phi) for the potential-based reward.
    beowulf::EconomyMetricsTracker metricsTracker;
    float lastPotential = 0.f;
    bool havePotential = false;

    GameEnvironmentImpl(const GameSettings& settings, const GlobalGameSettings& ggs,
                        const std::vector<PlayerInfo>& playerInfos)
        : settings(settings), ggs(ggs), game(ggs, std::make_unique<EventManager>(0), playerInfos), world(game.world_),
          em(*static_cast<EventManager*>(game.em_.get())), metricsTracker(static_cast<unsigned>(playerInfos.size()))
    {
        RANDOM.Init(settings.randomSeed);

        MapLoader loader(world);
        auto mapPath = RTTRCONFIG.ExpandPath(settings.mapPath);
        if(!loader.Load(mapPath))
            throw std::runtime_error("Could not load " + settings.mapPath + " from " + mapPath.string());

        players.clear();
        for(unsigned playerId = 0; playerId < world.GetNumPlayers(); ++playerId)
        {
            if(playerId == settings.ppoPlayerId)
            {
                auto ppo = std::make_unique<PpoPlayer>(static_cast<unsigned char>(playerId), world, AI::Level::Easy);
                ppoPlayer = ppo.get();
                players.push_back(std::move(ppo));
            } else
                players.push_back(AIFactory::Create(world.GetPlayer(playerId).aiInfo, playerId, world));
        }

        world.InitAfterLoad();
        game.Start(false /*startFromSave*/);

        if(settings.saveReplay)
        {
            bfs::path replayPath = "auto_replay.s25r";

            // Remove old replay
            bfs::remove(replayPath);

            MapInfo mapInfo;
            mapInfo.filepath = mapPath;
            mapInfo.mapData.CompressFromFile(mapInfo.filepath, &mapInfo.mapChecksum);
            mapInfo.type = MapType::OldMap;

            for(unsigned playerId = 0; playerId < world.GetNumPlayers(); ++playerId)
                replay.AddPlayer(world.GetPlayer(playerId));
            replay.ggs = ggs;
            if(!replay.StartRecording(replayPath, mapInfo, settings.randomSeed))
                throw std::runtime_error("Could not start recording replay");
        }
    }

    ~GameEnvironmentImpl()
    {
        if(replay.IsRecording())
            replay.StopRecording();
        replay.Close();
    }

    /// Fetch+execute commands queued since the last call (same "commands execute with a frame of
    /// delay" semantics as the real (networked) game, see AGENTS.md's AIInterface note), then
    /// advance GFs until PpoPlayer's next decision point or the episode ends, and compute the
    /// reward for the decision that was just resolved (empty/zero on the very first call from
    /// reset(), since there is no previous potential yet).
    StepResult Advance()
    {
        AsyncChecksum checksum;
        if(replay.IsRecording())
            checksum = AsyncChecksum::create(game);

        for(auto& player : players)
        {
            PlayerGameCommands cmds;
            cmds.gcs = player->FetchGameCommands();
            if(replay.IsRecording() && !cmds.gcs.empty())
            {
                cmds.checksum = checksum;
                replay.AddGameCommand(em.GetCurrentGF(), player->GetPlayerId(), cmds);
            }
            for(const gc::GameCommandPtr& gc : cmds.gcs)
                gc->Execute(world, player->GetPlayerId());
        }

        StepResult result;
        result.reward = 0.f;
        result.terminated = false;
        result.truncated = false;

        // A BuildOrder decision may have resolved straight into a BuildLocation follow-up
        // (ApplyAction(), no GF advance in between) -- only run the game loop if nothing is
        // pending yet.
        if(ppoPlayer->GetPendingDecisionType() == PendingDecisionType::None)
        {
            for(;;)
            {
                if(game.IsGameFinished())
                {
                    result.terminated = true;
                    break;
                }
                if(settings.maxGameFrames != 0 && em.GetCurrentGF() >= settings.maxGameFrames)
                {
                    result.truncated = true;
                    break;
                }

                for(auto& player : players)
                    player->RunGF(em.GetCurrentGF(), false);
                game.RunGF();

                if(ppoPlayer->GetPendingDecisionType() != PendingDecisionType::None)
                    break;
            }
        }

        if(replay.IsRecording())
            replay.UpdateLastGF(em.GetCurrentGF());

        // Potential-based reward shaping (gamma * Phi(s') - Phi(s)), reusing chapter 2's Phi.
        metricsTracker.Update(world);
        const float potential = beowulf::ComputeWeightedPotential(metricsTracker.Get(world, ppoPlayer->GetPlayerId()));
        if(havePotential)
            result.reward += RewardDiscount * potential - lastPotential;
        lastPotential = potential;
        havePotential = true;

        if(result.terminated)
            result.reward += world.GetPlayer(ppoPlayer->GetPlayerId()).IsDefeated() ? LossBonus : WinBonus;

        result.observation = ToS25Observation(*ppoPlayer);
        return result;
    }
};

GameEnvironment::GameEnvironment()
{
    RTTRCONFIG.Init();
}

GameEnvironment::~GameEnvironment() {}

StepResult GameEnvironment::reset(const GameSettings& settings)
{
    if(settings.aiTypes.empty())
        throw std::runtime_error("GameSettings.aiTypes must not be empty");
    if(settings.ppoPlayerId >= settings.aiTypes.size())
        throw std::runtime_error("GameSettings.ppoPlayerId is out of range");

    std::vector<AI::Info> aiInfos;
    for(const auto& aiType : settings.aiTypes)
    {
        AI::Level level = AI::Level::Easy; // Default level
        aiInfos.emplace_back(aiType, level);
    }

    auto ggs = GlobalGameSettings();
    auto playerInfos = GeneratePlayerInfo(aiInfos, settings.ppoPlayerId);

    impl_ = std::make_unique<GameEnvironmentImpl>(settings, ggs, playerInfos);
    // No previous decision to reward yet (no potential to diff against); reset()'s StepResult
    // conveys the first observation and, in the unlikely case the episode ends immediately, a
    // real terminated/truncated flag, but never a meaningful reward.
    StepResult result = impl_->Advance();
    result.reward = 0.f;
    return result;
}

StepResult GameEnvironment::step(const Action& action)
{
    if(!impl_)
        throw std::runtime_error("step() called before reset()");

    const PendingDecisionType pendingType = impl_->ppoPlayer->GetPendingDecisionType();
    if(pendingType == PendingDecisionType::None)
        throw std::runtime_error("step() called with no pending decision (the episode may have ended; call reset())");
    const bool expectBuildOrder = action.type == ActionType::BuildOrder;
    const bool pendingIsBuildOrder = pendingType == PendingDecisionType::BuildOrder;
    if(expectBuildOrder != pendingIsBuildOrder)
        throw std::runtime_error("Action::type does not match the currently pending decision type");

    impl_->ppoPlayer->ApplyAction(action.choice);
    return impl_->Advance();
}

std::vector<PlayerInfo> GeneratePlayerInfo(const std::vector<AI::Info>& ais, unsigned ppoPlayerId)
{
    std::vector<PlayerInfo> ret;
    for(const AI::Info& ai : ais)
    {
        PlayerInfo pi;
        // PlayerState::AI (not Occupied) is required for BasePlayerInfo::Serialize to round-trip
        // aiInfo on replay deserialization -- see the identical fix in beowulf-battle's
        // GeneratePlayerInfo() (extras/beowulf/AGENTS.md, Chapter 2 "Gotcha").
        pi.ps = PlayerState::AI;
        pi.aiInfo = ai;
        if(ret.size() == ppoPlayerId)
            pi.name = "PPO agent " + std::to_string(ret.size());
        else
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
