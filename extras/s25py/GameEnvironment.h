// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Game.h"
#include "ai/AIPlayer.h"

#include "types.h"

#include <string>
#include <vector>

class GameWorld;
class GlobalGameSettings;
class EventManager;

namespace s25py {

struct GameSettings
{
    std::string mapPath;
    std::vector<AI::Type> aiTypes;
    /// Level of all AIFactory-created players. Hard matches beowulf-battle/ai-battle (and thus the
    /// training replays and benchmarks).
    AI::Level aiLevel = AI::Level::Hard;
    /// Index into aiTypes designating which player slot is controlled externally via
    /// Action/Observation (a PpoPlayer) instead of AIFactory; aiTypes[ppoPlayerId] is ignored.
    unsigned ppoPlayerId = 0;
    unsigned maxGameFrames = 0; // 0 means no limit
    /// GFs between two BuildOrder decisions of the PPO player (0 = beowulf::BuildOrderDecisionIntervalGf).
    unsigned decisionIntervalGf = 0;
    GameObjective objective = GameObjective::TotalDomination;
    unsigned randomSeed = 0;
    bool saveReplay = true;
    /// runEpisode only: enable Beowulf's rule-based guards; in training mode their forced builds are
    /// recorded as teacher steps (RecordedStep::teacher).
    bool supplyGuard = false;
    bool expansionGuard = false;
    /// runEpisode only: learned supply decision model (.bin); empty = none.
    std::string supplyModel;
    /// runEpisode only: learned attack decision model (.bin); empty = AIJH's attack rule.
    std::string attackModel;
    /// runEpisode only: record the attack decisions with AIJH's rule labels also without an attack model
    /// (the rule then attacks through beowulf::ModelAttack's target search).
    bool recordAttacks = false;
    /// runEpisode, recordDecisions only: sample the attack decision (softmax(scores / T)) even when the
    /// episode is not sampled (attack-only reinforcement learning).
    bool attackSampling = false;
    /// runEpisode only: Beowulf's site budget (beowulf::Beowulf::setSiteBudget; 0 = off).
    unsigned maxOpenSites = 0;
    /// runEpisode only: also record decisions during runtime decoding (Supply or unified BuildOrder).
    bool recordDecisions = false;
    /// runEpisode only: sample one action (wait or a building type) for all construction.
    bool unifiedConstruction = false;
    /// runEpisode, sampling only: 0 = legacy softmax sampling, T > 0 = factorized sampling close to the
    /// runtime decoding (build probability as at runtime, type/location/supply from softmax(scores / T)).
    float policyTemperature = 0.f;
};

struct GameEnvironmentImpl;

/// Gym-like, event-driven bridge: reset()/step() advance the game until the PPO-agent player's
/// next BuildOrder/BuildLocation decision point and pause there, returning the corresponding
/// Observation instead of running a fixed number of world frames. See
/// extras/beowulf/AGENTS.md's Chapter 3 "Infra decision" / PpoPlayer for the decision-point model.
class GameEnvironment
{
public:
    GameEnvironment();
    ~GameEnvironment();

    /// Start a new episode. The returned StepResult's observation is for the first pending
    /// decision (reward is always 0, terminated/truncated always false).
    StepResult reset(const GameSettings& settings);
    /// Resolve the currently pending decision with 'action' (see PpoPlayer::applyAction), then
    /// advance the game until the next decision point (or the episode ends).
    StepResult step(const Action& action);

    /// Play a whole episode in which the player settings.ppoPlayerId is a Beowulf with the given
    /// models (.bin). With `sampling`, Beowulf samples its decisions from the models' distributions and
    /// every decision is recorded (training); without, it plays like in the game (evaluation).
    /// The other players are created as configured in settings.aiTypes.
    EpisodeRecord runEpisode(const GameSettings& settings, const std::string& buildOrderModel,
                             const std::string& buildLocationModel, bool sampling);

private:
    std::unique_ptr<GameEnvironmentImpl> impl_;
};

} // namespace s25py
