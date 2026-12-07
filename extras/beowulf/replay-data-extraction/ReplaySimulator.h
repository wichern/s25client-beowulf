// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Game.h"
#include "Replay.h"
#include "notifications/Subscription.h"
#include "gameTypes/MapInfo.h"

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

    void run();

    /// Stop at the first async checksum mismatch instead of throwing (a replay of another game version
    /// desyncs at some point; everything before is the recorded game). Then desyncGF() is set and
    /// lastVerifiedGF() is the last GF whose checksum matched: data from that GF on may be wrong.
    void setStopAtDesync(bool stop) { stopAtDesync_ = stop; }
    std::optional<unsigned> desyncGF() const { return desyncGF_; }
    unsigned lastVerifiedGF() const { return lastVerifiedGF_; }

protected:
    /// Called once per GF, before that GF's replay commands are executed.
    virtual void onGFStart(unsigned curGF);
    virtual void onGameCommand(const gc::GameCommandPtr& cmd, unsigned curGF, uint8_t playerId);
    /// Called right after a game command was executed (its notifications have been delivered by then).
    virtual void onGameCommandExecuted(const gc::GameCommandPtr& cmd, unsigned curGF, uint8_t playerId);
    virtual void onBuildingNote(const BuildingNote& note, unsigned curGF);
    virtual void onExpeditionNote(const ExpeditionNote& note, unsigned curGF);
    virtual void onNodeNote(const NodeNote& note, unsigned curGF);
    virtual void onPlayerNodeNote(const PlayerNodeNote& note, unsigned curGF);
    virtual void onResourceNote(const ResourceNote& note, unsigned curGF);
    virtual void onRoadNote(const RoadNote& note, unsigned curGF);
    virtual void onShipNote(const ShipNote& note, unsigned curGF);
    virtual void onToolNote(const ToolNote& note, unsigned curGF);

    std::unique_ptr<Game> game_;

private:
    unsigned getCurrentGF() const;
    void registerNotificationHooks();

    void loadGameFromReplay();
    bool executeReplayCommandsForCurrentGF(std::optional<unsigned>& nextReplayGF);
    void handleReplayCommand(const Replay::GameCommand& cmd, const AsyncChecksum& expectedChecksum, unsigned curGF);

    /// Print a live-updating progress display (game frame, percent done, wall clock, GF/sec) similar to ai-battle.
    void printProgress();

    bool stopAtDesync_ = false;
    std::optional<unsigned> desyncGF_;
    unsigned lastVerifiedGF_ = 0;
    boost::filesystem::path replayPath_;
    Replay replay_;
    MapInfo mapInfo_;

    std::vector<Subscription> notificationSubscriptions_;

    std::chrono::steady_clock::time_point startTime_;
    std::chrono::steady_clock::time_point lastReportTime_;
    unsigned lastReportGf_ = 0;
};
