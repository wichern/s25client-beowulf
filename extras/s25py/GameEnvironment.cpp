// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameEnvironment.h"

#include "PpoPlayer.h"

#include "EconomyMetrics.h"
#include "EventManager.h"
#include "GamePlayer.h"
#include "GlobalGameSettings.h"
#include "PlayerInfo.h"
#include "Replay.h"
#include "RttrConfig.h"
#include "Savegame.h"
#include "ai/random.h"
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
    /// Terminal bonus added to the last step's reward when the episode ends (win/loss signal).
    /// The C++ bridge only supplies a terminal +1/-1 signal now; denser shaping is computed in
    /// Python from the raw economy metrics available in StepResult.metrics.
    constexpr float WinBonus = 1.f;
    constexpr float LossBonus = -1.f;
    /// Matches beowulf-battle's HeadlessGame (real games: ping-based, < 20 GF).
    constexpr unsigned NetworkFrameLengthGf = 20;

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
                result.actionMask = ppoPlayer.GetPendingActionMask();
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

    /// Tracks the chapter-2/3 economy metrics (Phi) for convenience; Update() must be called
    /// every statistic step and is invoked by Advance() each run.
    beowulf::EconomyMetricsTracker metricsTracker;

    GameEnvironmentImpl(const GameSettings& settings, const GlobalGameSettings& ggs,
                        const std::vector<PlayerInfo>& playerInfos)
        : settings(settings), ggs(ggs), game(ggs, std::make_unique<EventManager>(0), playerInfos), world(game.world_),
          em(*static_cast<EventManager*>(game.em_.get())), metricsTracker(static_cast<unsigned>(playerInfos.size()))
    {
        RANDOM.Init(settings.randomSeed);
        AI::getRandomGenerator().seed(settings.randomSeed);

        MapLoader loader(world);
        auto mapPath = RTTRCONFIG.ExpandPath(settings.mapPath);
        if(!loader.Load(mapPath))
            throw std::runtime_error("Could not load " + settings.mapPath + " from " + mapPath.string());

        players.clear();
        for(unsigned playerId = 0; playerId < world.GetNumPlayers(); ++playerId)
        {
            if(playerId == settings.ppoPlayerId)
            {
                auto ppo = std::make_unique<PpoPlayer>(static_cast<unsigned char>(playerId), world, AI::Level::Easy,
                                                       settings.decisionIntervalGf);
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

    /// Winner of a finished game, same rule as beowulf-battle: the undefeated player with the most
    /// land (Conquer3_4 ends the game without defeating the other players).
    bool IsPpoPlayerLeading() const
    {
        const GamePlayer& ppo = world.GetPlayer(ppoPlayer->GetPlayerId());
        if(ppo.IsDefeated())
            return false;
        const unsigned ppoCountry = ppo.GetStatisticCurrentValue(StatisticType::Country);
        for(unsigned i = 0; i < world.GetNumPlayers(); ++i)
        {
            const GamePlayer& player = world.GetPlayer(i);
            if(i != ppoPlayer->GetPlayerId() && !player.IsDefeated()
               && player.GetStatisticCurrentValue(StatisticType::Country) >= ppoCountry)
                return false;
        }
        return true;
    }

    /// Fetch+execute all players' queued commands, like a network frame in the real game.
    void ExecuteGameCommands()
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
    }

    /// Advance GFs until PpoPlayer's next decision point or the episode ends. Commands (including
    /// the ones PpoPlayer queued for the decision just resolved) are executed on the next network
    /// frame, same as in beowulf-battle (see AGENTS.md's AIInterface note).
    StepResult Advance()
    {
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

                // Same network-frame cadence as beowulf-battle's HeadlessGame: commands are only
                // executed on NWFs, and AIJH only starts new constructions when told it's an NWF.
                const bool isNwf = em.GetCurrentGF() % NetworkFrameLengthGf == 0;
                if(isNwf)
                    ExecuteGameCommands();
                for(auto& player : players)
                    player->RunGF(em.GetCurrentGF(), isNwf);
                game.RunGF();

                if(ppoPlayer->GetPendingDecisionType() != PendingDecisionType::None)
                    break;
            }
        }

        if(replay.IsRecording())
            replay.UpdateLastGF(em.GetCurrentGF());

        // Collect raw economy metrics (caller/Python may compute shaping from these).
        metricsTracker.Update(world);
        result.metrics = metricsTracker.Get(world, ppoPlayer->GetPlayerId());

        // Terminal-only reward: +1 for win, -1 for loss, 0 otherwise. Python is expected to
        // compute any denser shaping from result.metrics if desired.
        result.won = result.terminated && IsPpoPlayerLeading();
        if(result.terminated)
            result.reward += result.won ? WinBonus : LossBonus;

        result.gf = em.GetCurrentGF();

        if(result.terminated || result.truncated)
        {
            for(unsigned id = 0; id < world.GetNumPlayers(); ++id)
            {
                if(id != ppoPlayer->GetPlayerId())
                {
                    result.opponentMetrics = metricsTracker.Get(world, id);
                    break;
                }
            }
        }

        const PpoPlayer::BuildingSiteStats& siteStats = ppoPlayer->GetBuildingSiteStats();
        result.buildingSitesQueued = siteStats.queued;
        result.buildingSitesAdded = siteStats.added;
        result.buildingSitesFailed = siteStats.failed;
        result.buildingSitesUnconnectable = siteStats.unconnectable;

        result.observation = ToS25Observation(*ppoPlayer);

        // When the episode ended, there's no pending decision to return. Python still needs a
        // bootstrapping global feature vector to compute values at episode end, so provide it here.
        if(ppoPlayer->GetPendingDecisionType() == PendingDecisionType::None)
        {
            result.observation.global = ppoPlayer->ObserveGlobal(em.GetCurrentGF()).global;
        }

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
        aiInfos.emplace_back(aiType, settings.aiLevel);

    GlobalGameSettings ggs;
    ggs.objective = settings.objective;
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
