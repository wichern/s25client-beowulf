// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "EconomyMetrics.h"
#include "Game.h"
#include "ILocalGameState.h"
#include "Replay.h"
#include "ai/AIPlayer.h"
#include "gameTypes/AIInfo.h"
#include <boost/filesystem.hpp>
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

    void Run(unsigned maxGF = std::numeric_limits<unsigned>::max());
    void Close();

    void RecordReplay(const boost::filesystem::path& path, unsigned random_init);
    void SaveGame(const boost::filesystem::path& path) const;

    /// Print the current game state as an ASCII map to stdout.
    void PrintAsciiMap() const;

    /// Write a machine-readable summary of the current game state (GF, whether the objective was
    /// reached, winner, per-player statistics) as JSON, e.g. for benchmark scripts.
    void WriteResultJson(const boost::filesystem::path& path, unsigned maxGF) const;

    /// Record the beowulf::EconomyMetric time series of all players every 'intervalGf' GF (0 = off).
    /// It is written into the result JSON as "series".
    void SetStatsInterval(unsigned intervalGf) { statsInterval_ = intervalGf; }

    /// Access to the AI players, e.g. to configure them before Run().
    AIPlayer& GetAIPlayer(unsigned playerId) { return *players_.at(playerId); }

    /// Name written as the player's "ai" in the result JSON instead of the AI type's (e.g. for
    /// experiment variants like "aijh+blmodel" that are an AIJH with a modification).
    void SetResultAIName(unsigned playerId, std::string name) { resultAINames_[playerId] = std::move(name); }

private:
    void PrintState();
    /// Print the beowulf::EconomyMetric values of all players as a table (part of PrintState()).
    void PrintEconomyMetrics();
    void UpdateStats(unsigned gf);

    struct LocalState : ILocalGameState
    {
        unsigned GetPlayerId() const override { return 0; }
        bool IsHost() const override { return true; }
        std::string FormatGFTime(unsigned) const override { return ""; }
        void SystemChat(const std::string&) override {}
    };

    LocalState localState_;
    boost::filesystem::path map_;
    Game game_;
    GameWorld& world_;
    EventManager& em_;
    std::vector<std::unique_ptr<AIPlayer>> players_;

    Replay replay_;
    boost::filesystem::path replayPath_;
    boost::filesystem::path luaPath_;

    unsigned statsInterval_ = 0;
    std::map<unsigned, std::string> resultAINames_;
    std::optional<beowulf::EconomyMetricsTracker> metricsTracker_;
    std::vector<unsigned> statsGf_;
    /// [step][player][metric]
    std::vector<std::vector<std::vector<float>>> statsSeries_;

    unsigned lastReportGf_ = 0;
    std::chrono::steady_clock::time_point gameStartTime_;
    std::chrono::steady_clock::time_point lastReportTime_;
};
