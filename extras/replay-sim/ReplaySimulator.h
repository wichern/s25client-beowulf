// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Game.h"
#include "Replay.h"
#include "gameTypes/MapInfo.h"
#include "notifications/Subscription.h"

#include <boost/filesystem/path.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

class EventManager;
class GameWorld;
struct BuildingNote;
struct ExpeditionNote;
struct NodeNote;
struct PlayerNodeNote;
struct ResourceNote;
struct RoadNote;
struct ShipNote;
struct ToolNote;

class ReplaySimulator
{
public:
    explicit ReplaySimulator(const boost::filesystem::path& replay);
    ~ReplaySimulator() = default;

    void Run();

protected:
    /// Called once per GF, before that GF's replay commands are executed.
    virtual void OnGFStart(unsigned curGF);
    virtual void OnGameCommand(const gc::GameCommandPtr& cmd, unsigned curGF, uint8_t playerId);
    virtual void OnBuildingNote(const BuildingNote& note, unsigned curGF);
    virtual void OnExpeditionNote(const ExpeditionNote& note, unsigned curGF);
    virtual void OnNodeNote(const NodeNote& note, unsigned curGF);
    virtual void OnPlayerNodeNote(const PlayerNodeNote& note, unsigned curGF);
    virtual void OnResourceNote(const ResourceNote& note, unsigned curGF);
    virtual void OnRoadNote(const RoadNote& note, unsigned curGF);
    virtual void OnShipNote(const ShipNote& note, unsigned curGF);
    virtual void OnToolNote(const ToolNote& note, unsigned curGF);

    std::unique_ptr<Game> game_;

private:
    unsigned GetCurrentGF() const;
    void RegisterNotificationHooks();

    void LoadGameFromReplay();
    bool ExecuteReplayCommandsForCurrentGF(std::optional<unsigned>& nextReplayGF);
    void HandleReplayCommand(const Replay::GameCommand& cmd, const AsyncChecksum& expectedChecksum, unsigned curGF);

    /// Print a live-updating progress display (game frame, percent done, wall clock, GF/sec) similar to ai-battle.
    void PrintProgress();

    boost::filesystem::path replayPath_;
    Replay replay_;
    MapInfo mapInfo_;

    std::vector<Subscription> notificationSubscriptions_;

    std::chrono::steady_clock::time_point startTime_;
    std::chrono::steady_clock::time_point lastReportTime_;
    unsigned lastReportGf_ = 0;
};
