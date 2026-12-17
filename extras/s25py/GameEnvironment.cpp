// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameEnvironment.h"

#include "PpoPlayer.h"
#include "ai/beowulf/Beowulf.h"
#include "ai/beowulf/GameObserver.h"

#include "EconomyMetrics.h"
#include "EventManager.h"
#include "GamePlayer.h"
#include "GlobalGameSettings.h"
#include "PlayerInfo.h"
#include "Replay.h"
#include "RttrConfig.h"
#include "Savegame.h"
#include "ai/random.h"
#include "buildings/nobUsual.h"
#include "factories/AIFactory.h"
#include "helpers/EnumRange.h"
#include "network/PlayerGameCommands.h"
#include "notifications/RecruitmentNote.h"
#include "notifications/SupplyProducerNote.h"
#include "random/Random.h"
#include "world/GameWorld.h"
#include "world/MapLoader.h"
#include "gameTypes/MapInfo.h"
#include "gameData/GameConsts.h"
#include <string_view>

#include <boost/filesystem.hpp>

#include <stdexcept>

namespace bfs = boost::filesystem;

namespace s25py {

std::vector<PlayerInfo> generatePlayerInfo(const std::vector<AI::Info>& ais, unsigned ppoPlayerId);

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
    Observation toS25Observation(const PpoPlayer& ppoPlayer)
    {
        Observation result;
        switch(ppoPlayer.getPendingDecisionType())
        {
            case PendingDecisionType::None: return result;
            case PendingDecisionType::BuildOrder:
                result.type = ObservationType::BuildOrder;
                result.global = ppoPlayer.getPendingObservation().global;
                result.actionMask = ppoPlayer.getPendingActionMask();
                return result;
            case PendingDecisionType::BuildLocation:
            {
                const beowulf::Observation& obs = ppoPlayer.getPendingObservation();
                result.type = ObservationType::BuildLocation;
                result.global = obs.global;
                result.candidates = obs.candidates;
                result.numCandidates = obs.numCandidates;
                result.candidateFeatureDim = obs.candidateFeatureDim;
                result.buildingType = ppoPlayer.getPendingBuildingType();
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

    /// Tracks the chapter-2/3 economy metrics (phi) for convenience; update() must be called
    /// every statistic step and is invoked by advance() each run.
    beowulf::EconomyMetricsTracker metricsTracker;

    GameEnvironmentImpl(const GameSettings& settings, const GlobalGameSettings& ggs,
                        const std::vector<PlayerInfo>& playerInfos)
        : settings(settings), ggs(ggs), game(ggs, std::make_unique<EventManager>(0), playerInfos), world(game.world_),
          em(*static_cast<EventManager*>(game.em_.get())), metricsTracker(static_cast<unsigned>(playerInfos.size()))
    {
        RANDOM.init(settings.randomSeed);
        AI::getRandomGenerator().seed(settings.randomSeed);

        MapLoader loader(world);
        auto mapPath = RTTRCONFIG.expandPath(settings.mapPath);
        if(!loader.load(mapPath))
            throw std::runtime_error("Could not load " + settings.mapPath + " from " + mapPath.string());

        players.clear();
        for(unsigned playerId = 0; playerId < world.getNumPlayers(); ++playerId)
        {
            if(playerId == settings.ppoPlayerId)
            {
                auto ppo = std::make_unique<PpoPlayer>(static_cast<unsigned char>(playerId), world, AI::Level::Easy,
                                                       settings.decisionIntervalGf);
                ppoPlayer = ppo.get();
                players.push_back(std::move(ppo));
            } else
                players.push_back(
                  AIFactory::create(world.getPlayer(playerId).aiInfo, playerId, world, AIFactory::Profile::Training));
        }

        world.initAfterLoad();
        game.start(false /*startFromSave*/);

        if(settings.saveReplay)
        {
            bfs::path replayPath = "auto_replay.s25r";

            // Remove old replay
            bfs::remove(replayPath);

            MapInfo mapInfo;
            mapInfo.filepath = mapPath;
            mapInfo.mapData.compressFromFile(mapInfo.filepath, &mapInfo.mapChecksum);
            mapInfo.type = MapType::OldMap;

            for(unsigned playerId = 0; playerId < world.getNumPlayers(); ++playerId)
                replay.addPlayer(world.getPlayer(playerId));
            replay.ggs = ggs;
            if(!replay.startRecording(replayPath, mapInfo, settings.randomSeed))
                throw std::runtime_error("Could not start recording replay");
        }
    }

    ~GameEnvironmentImpl()
    {
        if(replay.isRecording())
            replay.stopRecording();
        replay.close();
    }

    /// Winner of a finished game, same rule as beowulf-battle: the undefeated player with the most
    /// land (Conquer3_4 ends the game without defeating the other players).
    bool isPpoPlayerLeading() const
    {
        const GamePlayer& ppo = world.getPlayer(ppoPlayer->getPlayerId());
        if(ppo.isDefeated())
            return false;
        const unsigned ppoCountry = ppo.getStatisticCurrentValue(StatisticType::Country);
        for(unsigned i = 0; i < world.getNumPlayers(); ++i)
        {
            const GamePlayer& player = world.getPlayer(i);
            if(i != ppoPlayer->getPlayerId() && !player.isDefeated()
               && player.getStatisticCurrentValue(StatisticType::Country) >= ppoCountry)
                return false;
        }
        return true;
    }

    /// Fetch+execute all players' queued commands, like a network frame in the real game.
    void executeGameCommands()
    {
        AsyncChecksum checksum;
        if(replay.isRecording())
            checksum = AsyncChecksum::create(game);

        for(auto& player : players)
        {
            PlayerGameCommands cmds;
            cmds.gcs = player->fetchGameCommands();
            if(replay.isRecording() && !cmds.gcs.empty())
            {
                cmds.checksum = checksum;
                replay.addGameCommand(em.getCurrentGF(), player->getPlayerId(), cmds);
            }
            for(const gc::GameCommandPtr& gc : cmds.gcs)
                gc->execute(world, player->getPlayerId());
        }
    }

    /// Advance GFs until PpoPlayer's next decision point or the episode ends. Commands (including
    /// the ones PpoPlayer queued for the decision just resolved) are executed on the next network
    /// frame, same as in beowulf-battle (see AGENTS.md's AIInterface note).
    StepResult advance()
    {
        StepResult result;
        result.reward = 0.f;
        result.terminated = false;
        result.truncated = false;

        // A BuildOrder decision may have resolved straight into a BuildLocation follow-up
        // (applyAction(), no GF advance in between) -- only run the game loop if nothing is
        // pending yet.
        if(ppoPlayer->getPendingDecisionType() == PendingDecisionType::None)
        {
            for(;;)
            {
                if(game.isGameFinished())
                {
                    result.terminated = true;
                    break;
                }
                if(settings.maxGameFrames != 0 && em.getCurrentGF() >= settings.maxGameFrames)
                {
                    result.truncated = true;
                    break;
                }

                // Same network-frame cadence as beowulf-battle's HeadlessGame: commands are only
                // executed on NWFs, and AIJH only starts new constructions when told it's an NWF.
                const bool isNwf = em.getCurrentGF() % NetworkFrameLengthGf == 0;
                if(isNwf)
                    executeGameCommands();
                for(auto& player : players)
                    player->runGF(em.getCurrentGF(), isNwf);
                game.runGF();

                if(ppoPlayer->getPendingDecisionType() != PendingDecisionType::None)
                    break;
            }
        }

        if(replay.isRecording())
            replay.updateLastGF(em.getCurrentGF());

        // Collect raw economy metrics (caller/Python may compute shaping from these).
        metricsTracker.update(world);
        result.metrics = metricsTracker.get(world, ppoPlayer->getPlayerId());

        // Terminal-only reward: +1 for win, -1 for loss, 0 otherwise. Python is expected to
        // compute any denser shaping from result.metrics if desired.
        result.won = result.terminated && isPpoPlayerLeading();
        if(result.terminated)
            result.reward += result.won ? WinBonus : LossBonus;

        result.gf = em.getCurrentGF();

        if(result.terminated || result.truncated)
        {
            for(unsigned id = 0; id < world.getNumPlayers(); ++id)
            {
                if(id != ppoPlayer->getPlayerId())
                {
                    result.opponentMetrics = metricsTracker.get(world, id);
                    break;
                }
            }
        }

        const PpoPlayer::BuildingSiteStats& siteStats = ppoPlayer->getBuildingSiteStats();
        result.buildingSitesQueued = siteStats.queued;
        result.buildingSitesAdded = siteStats.added;
        result.buildingSitesFailed = siteStats.failed;
        result.buildingSitesUnconnectable = siteStats.unconnectable;

        result.observation = toS25Observation(*ppoPlayer);

        // When the episode ended, there's no pending decision to return. Python still needs a
        // bootstrapping global feature vector to compute values at episode end, so provide it here.
        if(ppoPlayer->getPendingDecisionType() == PendingDecisionType::None)
        {
            result.observation.global = ppoPlayer->observeGlobal(em.getCurrentGF()).global;
        }

        return result;
    }
};

GameEnvironment::GameEnvironment()
{
    RTTRCONFIG.init();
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
    auto playerInfos = generatePlayerInfo(aiInfos, settings.ppoPlayerId);

    impl_ = std::make_unique<GameEnvironmentImpl>(settings, ggs, playerInfos);
    // No previous decision to reward yet (no potential to diff against); reset()'s StepResult
    // conveys the first observation and, in the unlikely case the episode ends immediately, a
    // real terminated/truncated flag, but never a meaningful reward.
    StepResult result = impl_->advance();
    result.reward = 0.f;
    return result;
}

StepResult GameEnvironment::step(const Action& action)
{
    if(!impl_)
        throw std::runtime_error("step() called before reset()");

    const PendingDecisionType pendingType = impl_->ppoPlayer->getPendingDecisionType();
    if(pendingType == PendingDecisionType::None)
        throw std::runtime_error("step() called with no pending decision (the episode may have ended; call reset())");
    const bool expectBuildOrder = action.type == ActionType::BuildOrder;
    const bool pendingIsBuildOrder = pendingType == PendingDecisionType::BuildOrder;
    if(expectBuildOrder != pendingIsBuildOrder)
        throw std::runtime_error("Action::type does not match the currently pending decision type");

    impl_->ppoPlayer->applyAction(action.choice);
    return impl_->advance();
}

EpisodeRecord GameEnvironment::runEpisode(const GameSettings& settings, const std::string& buildOrderModel,
                                          const std::string& buildLocationModel, bool sampling)
{
    if(settings.ppoPlayerId >= settings.aiTypes.size())
        throw std::runtime_error("GameSettings.ppoPlayerId is out of range");
    impl_.reset(); // the step() API's game, if any

    std::vector<AI::Info> aiInfos;
    for(const auto& aiType : settings.aiTypes)
        aiInfos.emplace_back(aiType, settings.aiLevel);
    aiInfos[settings.ppoPlayerId].type = AI::Type::Beowulf;
    GlobalGameSettings ggs;
    ggs.objective = settings.objective;
    auto playerInfos = generatePlayerInfo(aiInfos, settings.ppoPlayerId);

    Game game(ggs, std::make_unique<EventManager>(0), playerInfos);
    GameWorld& world = game.world_;
    EventManager& em = *static_cast<EventManager*>(game.em_.get());
    RANDOM.init(settings.randomSeed);
    AI::getRandomGenerator().seed(settings.randomSeed);
    MapLoader loader(world);
    const auto mapPath = RTTRCONFIG.expandPath(settings.mapPath);
    if(!loader.load(mapPath))
        throw std::runtime_error("Could not load " + settings.mapPath + " from " + mapPath.string());

    const unsigned char me = static_cast<unsigned char>(settings.ppoPlayerId);
    std::vector<std::unique_ptr<AIPlayer>> players;
    beowulf::Beowulf* beowulfAI = nullptr;
    for(unsigned playerId = 0; playerId < world.getNumPlayers(); ++playerId)
    {
        if(playerId == me)
        {
            auto ai = std::make_unique<beowulf::Beowulf>(me, world, settings.aiLevel);
            beowulfAI = ai.get();
            players.push_back(std::move(ai));
        } else
            players.push_back(
              AIFactory::create(world.getPlayer(playerId).aiInfo, playerId, world, AIFactory::Profile::Training));
    }
    beowulfAI->setUnifiedConstruction(settings.unifiedConstruction);
    if(!beowulfAI->loadBuildOrderModel(buildOrderModel))
        throw std::runtime_error("Could not load the build order model " + buildOrderModel);
    if(!beowulfAI->loadBuildLocationModel(buildLocationModel))
        throw std::runtime_error("Could not load the build location model " + buildLocationModel);
    beowulfAI->setBuildOrderDecisionInterval(settings.decisionIntervalGf);
    beowulfAI->setSupplyGuardEnabled(settings.supplyGuard);
    // Split training uses a supply model only when given.
    if(settings.supplyModel.empty())
        beowulfAI->unloadSupplyModel();
    else if(!beowulfAI->loadSupplyModel(settings.supplyModel))
        throw std::runtime_error("Could not load the supply model " + settings.supplyModel);
    beowulfAI->setExpansionGuardEnabled(settings.expansionGuard);
    if(!settings.attackModel.empty() && !beowulfAI->loadAttackModel(settings.attackModel))
        throw std::runtime_error("Could not load the attack model " + settings.attackModel);
    beowulfAI->setRecordAttackDecisions(settings.recordAttacks);
    beowulfAI->setSiteBudget(settings.maxOpenSites, false);
    // The value input is a BuildOrder observation in the BuildOrder model's layout.
    const beowulf::FeatureVersion valueFeatureVersion = beowulfAI->getBuildOrder().getFeatureVersion();
    const auto observeValueGlobal = [&](unsigned gf) {
        beowulf::GameObserver observer(world, me, gf, valueFeatureVersion);
        observer.setBuildHistory(&beowulfAI->getBuildHistory());
        return observer.observeBuildOrder().global;
    };

    EpisodeRecord record;
    const auto food = world.getNotifications().subscribe<SupplyProducerNote>([&](const SupplyProducerNote& note) {
        const auto type = note.building.getBuildingType();
        if((type == BuildingType::CoalMine || type == BuildingType::IronMine) && note.building.getPlayer() == me
           && std::string_view(note.event) == "delivered"
           && (note.ware == GoodType::Fish || note.ware == GoodType::Bread || note.ware == GoodType::Meat))
            record.mineFoodFrames.push_back(em.getCurrentGF());
    });
    const auto recruits = world.getNotifications().subscribe<RecruitmentNote>([&](const RecruitmentNote& note) {
        if(note.player == me)
            record.recruitFrames.insert(record.recruitFrames.end(), note.count, em.getCurrentGF());
    });
    const auto promotions = world.getNotifications().subscribe<PromotionNote>([&](const PromotionNote& note) {
        if(note.player == me)
            record.promotionFrames.push_back(em.getCurrentGF());
    });
    beowulf::EconomyMetricsTracker metricsTracker(static_cast<unsigned>(playerInfos.size()));
    if(sampling || settings.recordDecisions)
    {
        const auto recordDecision = [&](beowulf::DecisionRecord&& decision) {
            RecordedStep step;
            switch(decision.kind)
            {
                case beowulf::DecisionRecord::Kind::BuildOrder: step.kind = 0; break;
                case beowulf::DecisionRecord::Kind::BuildLocation: step.kind = 1; break;
                case beowulf::DecisionRecord::Kind::Supply: step.kind = 2; break;
                case beowulf::DecisionRecord::Kind::Attack: step.kind = 3; break;
            }
            step.gf = decision.gf;
            step.global = std::move(decision.observation.global);
            step.candidates = std::move(decision.observation.candidates);
            step.numCandidates = decision.observation.numCandidates;
            step.candidateFeatureDim = decision.observation.candidateFeatureDim;
            step.actionMask = std::move(decision.actionMask);
            step.action = decision.action;
            step.teacher = decision.teacher;
            step.teacherAction = decision.teacherAction;
            step.logProb = decision.logProb;
            step.buildingType = step.kind == 1 ? static_cast<int>(decision.buildingType) : -1;
            // The value input of every step is the BuildOrder global of the current state.
            step.valueGlobal = step.kind != 1 ? step.global : observeValueGlobal(decision.gf);
            metricsTracker.update(world);
            step.metrics = metricsTracker.get(world, me);
            for(unsigned id = 0; id < world.getNumPlayers(); ++id)
            {
                if(id != me)
                {
                    step.opponentMetrics = metricsTracker.get(world, id);
                    break;
                }
            }
            record.steps.push_back(std::move(step));
        };
        beowulfAI->setTrainingMode(sampling, recordDecision, settings.policyTemperature);
        if(settings.attackSampling)
            beowulfAI->setAttackSampling(true);
    }

    world.initAfterLoad();
    game.start(false /*startFromSave*/);
    for(;;)
    {
        if(game.isGameFinished())
        {
            record.terminated = true;
            break;
        }
        if(settings.maxGameFrames != 0 && em.getCurrentGF() >= settings.maxGameFrames)
        {
            record.truncated = true;
            break;
        }
        // The tracker sums the statistic steps finished since its last update and only sees the last few,
        // so it must be updated regularly also when no decisions are recorded (runtime evaluation). Extra
        // updates don't change the totals.
        if(em.getCurrentGF() % 500 == 0)
            metricsTracker.update(world);
        // Same network-frame cadence as beowulf-battle's HeadlessGame.
        const bool isNwf = em.getCurrentGF() % NetworkFrameLengthGf == 0;
        if(isNwf)
        {
            for(auto& player : players)
            {
                for(const gc::GameCommandPtr& gc : player->fetchGameCommands())
                    gc->execute(world, player->getPlayerId());
            }
        }
        for(auto& player : players)
            player->runGF(em.getCurrentGF(), isNwf);
        game.runGF();
    }

    record.gf = em.getCurrentGF();
    metricsTracker.update(world);
    record.finalMetrics = metricsTracker.get(world, me);
    record.usableLand = beowulf::GameObserver::countUsableLand(world, me);
    record.finalGlobal = observeValueGlobal(record.gf);
    for(unsigned id = 0; id < world.getNumPlayers(); ++id)
    {
        if(id != me)
        {
            record.opponentMetrics = metricsTracker.get(world, id);
            record.opponentUsableLand = beowulf::GameObserver::countUsableLand(world, id);
            break;
        }
    }
    const GamePlayer& player = world.getPlayer(me);
    record.lost = player.isDefeated();
    if(record.terminated && !record.lost)
    {
        // Same rule as StepResult::won: undefeated and strictly the most land.
        const unsigned myCountry = player.getStatisticCurrentValue(StatisticType::Country);
        record.won = true;
        for(unsigned i = 0; i < world.getNumPlayers(); ++i)
        {
            const GamePlayer& other = world.getPlayer(i);
            if(i != me && !other.isDefeated() && other.getStatisticCurrentValue(StatisticType::Country) >= myCountry)
                record.won = false;
        }
    }
    const auto& bo = beowulfAI->getBuildOrder();
    for(const auto type : helpers::enumRange<BuildingType>())
    {
        record.buildingSitesOrdered += bo.spent()[type];
        record.buildingSitesRefunded += bo.refunded()[type];
    }
    return record;
}

std::vector<PlayerInfo> generatePlayerInfo(const std::vector<AI::Info>& ais, unsigned ppoPlayerId)
{
    std::vector<PlayerInfo> ret;
    for(const AI::Info& ai : ais)
    {
        PlayerInfo pi;
        // PlayerState::AI (not Occupied) is required for BasePlayerInfo::Serialize to round-trip
        // aiInfo on replay deserialization -- see the identical fix in beowulf-battle's
        // generatePlayerInfo() (extras/beowulf/AGENTS.md, Chapter 2 "Gotcha").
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
