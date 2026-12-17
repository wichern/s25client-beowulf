// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "EconomyMetrics.h"
#include "Game.h"
#include "ILocalGameState.h"
#include "Replay.h"
#include "ai/AIPlayer.h"
#include "notifications/Subscription.h"
#include "gameTypes/AIInfo.h"
#include "gameTypes/GoodTypes.h"
#include "gameTypes/MapCoordinates.h"
#include <boost/filesystem.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <vector>

class GameWorld;
class GlobalGameSettings;
class EventManager;

/// Run an ai-only game without user-interface.
class HeadlessGame
{
public:
    HeadlessGame(const GlobalGameSettings& ggs, const boost::filesystem::path& map, const std::vector<AI::Info>& ais,
                 const boost::filesystem::path& luaPath = {});
    ~HeadlessGame();

    void run(unsigned maxGF = std::numeric_limits<unsigned>::max(), const boost::filesystem::path& trials = {},
             bool longTrials = false);
    void close();

    void recordReplay(const boost::filesystem::path& path, unsigned random_init);
    void saveGame(const boost::filesystem::path& path) const;

    /// Print the current game state as an ASCII map to stdout.
    void printAsciiMap() const;

    /// Write a machine-readable summary of the current game state (GF, whether the objective was
    /// reached, winner, per-player statistics) as JSON, e.g. for benchmark scripts.
    void writeResultJson(const boost::filesystem::path& path, unsigned maxGF) const;

    /// Record the beowulf::EconomyMetric time series of all players every 'intervalGf' GF (0 = off).
    /// It is written into the result JSON as "series".
    void setStatsInterval(unsigned intervalGf) { statsInterval_ = intervalGf; }

    /// Include armory lifecycle events in the JSON result.
    void traceArmories();
    void traceArmoryCauses();
    void traceSupplyProducers();
    void traceTimber() { traceTimber_ = true; }
    void traceBuildingRemoval();
    void traceMilitaryDefense(unsigned lastGf);
    void traceRecruitment();
    void traceBrewing();
    void setIronDemandAllocation(unsigned player, bool enabled);
    void setMineFoodPriorityFromGf(unsigned player, unsigned gf);
    void setPrioritizeMineGuards(unsigned player, bool enabled);
    void setDemandToolProduction(unsigned player, bool enabled, bool reserve);
    void traceTools();

    /// Access to the AI players, e.g. to configure them before run().
    AIPlayer& getAIPlayer(unsigned playerId) { return *players_.at(playerId); }

private:
    void printState();
    /// Print the beowulf::EconomyMetric values of all players as a table (part of printState()).
    void printEconomyMetrics();
    void updateStats(unsigned gf);

    struct LocalState : ILocalGameState
    {
        unsigned getPlayerId() const override { return 0; }
        bool isHost() const override { return true; }
        std::string formatGFTime(unsigned) const override { return ""; }
        void systemChat(const std::string&) override {}
    };

    LocalState localState_;
    boost::filesystem::path map_;
    Game game_;
    GameWorld& world_;
    EventManager& em_;
    std::vector<std::unique_ptr<AIPlayer>> players_;

public:
    /// Wall time spent per game frame (AI players' runGF and the game logic), see printTiming.
    struct FrameTiming
    {
        double totalMs = 0, maxMs = 0;
        unsigned frames = 0, over1ms = 0, over5ms = 0, over20ms = 0;
        void add(std::chrono::steady_clock::duration d)
        {
            const double ms = std::chrono::duration<double, std::milli>(d).count();
            totalMs += ms;
            maxMs = std::max(maxMs, ms);
            ++frames;
            over1ms += ms > 1;
            over5ms += ms > 5;
            over20ms += ms > 20;
        }
    };
    const FrameTiming& getAITiming(unsigned playerId) const { return aiTiming_.at(playerId); }
    const FrameTiming& getGameTiming() const { return gameTiming_; }

private:
    std::array<FrameTiming, MAX_PLAYERS> aiTiming_{};
    FrameTiming gameTiming_;

    Replay replay_;
    boost::filesystem::path replayPath_;
    boost::filesystem::path luaPath_;

    unsigned statsInterval_ = 0;
    std::optional<beowulf::EconomyMetricsTracker> metricsTracker_;
    std::vector<unsigned> statsGf_;
    /// [step][player][metric]
    std::vector<std::vector<std::vector<float>>> statsSeries_;
    /// Military diagnostics recorded with the metrics: [step][player][MilitarySeriesNames]
    std::vector<std::vector<std::array<unsigned, 4>>> militarySeries_;
    /// Military buildings each player lost (captured or destroyed by the enemy) so far.
    std::array<unsigned, MAX_PLAYERS> lostMilitaryBuildings_{};
    struct ArmoryEvent
    {
        unsigned gf;
        unsigned player;
        MapPoint pos;
        const char* event;
        GoodType ware;
        bool inputsReady;
    };
    void recordArmoryEvent(unsigned player, MapPoint pos, const char* event, GoodType ware = GoodType::Nothing,
                           bool inputsReady = false);
    std::vector<ArmoryEvent> armoryEvents_;
    std::vector<std::string> armoryDiagnostics_;
    Subscription subArmoryJobs_;
    Subscription subArmorySites_;
    Subscription subArmoryMaterialOrders_;
    Subscription subMaterialAllocation_;
    Subscription subMaterialMovement_;
    Subscription subArmoryNotes_;
    std::vector<std::string> supplyProducerEvents_;
    Subscription subSupplyProducer_;
    void recordMiningStocks(unsigned gf);
    std::string initialMiningStocks_;
    std::vector<std::string> miningStocks_;
    std::vector<std::string> miningOrderEvents_;
    Subscription subMiningOrders_;
    void recordTimber(unsigned gf);
    bool traceTimber_ = false;
    std::vector<std::string> timber_;
    bool traceRegularSupply_ = false;
    void subscribeSupplyProducers();
    void recordBrewingStocks(unsigned gf);
    std::vector<std::string> brewingEvents_;
    std::vector<std::string> brewingStocks_;
    std::vector<std::string> beerTransportEvents_;
    Subscription subBreweryOrders_;
    Subscription subBeerTransport_;
    std::vector<std::string> buildingRemovalEvents_;
    Subscription subBuildingRemoval_;
    unsigned militaryDefenseLastGf_ = 0;
    std::vector<std::string> militaryDefenseEvents_;
    std::vector<std::string> militaryDefenseSamples_;
    Subscription subMilitaryDefense_;
    void recordMilitaryDefenseSample(unsigned gf);
    void recordRecruitmentStocks(unsigned gf);
    std::vector<std::string> recruitmentEvents_;
    std::vector<std::string> recruitmentStocks_;
    Subscription subRecruitment_;
    Subscription subToolWork_;
    std::vector<std::string> toolWorkEvents_;
    std::vector<std::vector<unsigned>> uncoveredToolJobs_;
    Subscription subBuildingNotes_;

    unsigned lastReportGf_ = 0;
    std::chrono::steady_clock::time_point gameStartTime_;
    std::chrono::steady_clock::time_point lastReportTime_;
};
