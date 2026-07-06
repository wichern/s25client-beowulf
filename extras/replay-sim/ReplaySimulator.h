// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Game.h"
#include "Replay.h"
#include "gameTypes/MapInfo.h"

#include <boost/filesystem/path.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

class EventManager;
class GameWorld;

class ReplaySimulator
{
public:
    explicit ReplaySimulator(const boost::filesystem::path& replay);
    ~ReplaySimulator() = default;

    void Run();

protected:
    virtual void OnGameCommand(const gc::GameCommandPtr& cmd, unsigned curGF, uint8_t playerId);
    std::unique_ptr<Game> game_;

private:
    void LoadGameFromReplay();
    void ExecuteReplayCommandsForCurrentGF();
    void HandleReplayCommand(const Replay::GameCommand& cmd, const AsyncChecksum& expectedChecksum, unsigned curGF);

    boost::filesystem::path replayPath_;
    Replay replay_;
    MapInfo mapInfo_;

    std::optional<unsigned> nextReplayGF_;
    bool reachedReplayEnd_ = false;
    unsigned commandsExecuted_ = 0;
};
