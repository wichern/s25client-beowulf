// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AIFactory.h"
#include "ai/DummyAI.h"
#include "ai/aijh/AIPlayerJH.h"
#include "ai/beowulf/Beowulf.h"
#include "gameTypes/AIInfo.h"

std::unique_ptr<AIPlayer> AIFactory::create(const AI::Info& aiInfo, unsigned playerId, const GameWorldBase& world,
                                            Profile profile)
{
    switch(aiInfo.type)
    {
        case AI::Type::Dummy: return std::make_unique<DummyAI>(playerId, world, aiInfo.level); break;
        case AI::Type::Beowulf:
        {
            auto ai = std::make_unique<beowulf::Beowulf>(playerId, world, aiInfo.level);
            if(profile == Profile::Game)
                ai->applyBundledCampaign();
            return ai;
        }
        case AI::Type::Default:
        default: return std::make_unique<AIJH::AIPlayerJH>(playerId, world, aiInfo.level); break;
    }
}
