// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/ModelSupply.h"
#include "GamePlayer.h"
#include "ai/AIInterface.h"
#include "ai/beowulf/GameObserver.h"
#include "ai/beowulf/SupplyGuard.h"
#include "ai/random.h"
#include "world/GameWorld.h"
#include "gameTypes/BuildingCount.h"
#include "gameData/BuildingProperties.h"
#include <algorithm>
#include <limits>

namespace beowulf {

const std::array<BuildingType, ModelSupply::NumSupplyTypes>& ModelSupply::supplyTypes()
{
    static const std::array<BuildingType, NumSupplyTypes> types{
      BuildingType::Farm,   BuildingType::Well,        BuildingType::Brewery, BuildingType::Mill,
      BuildingType::Bakery, BuildingType::Ironsmelter, BuildingType::Armory,  BuildingType::GoldMine,
      BuildingType::Mint,   BuildingType::CoalMine,    BuildingType::IronMine};
    return types;
}

bool ModelSupply::isSupplyType(BuildingType type)
{
    const auto& types = supplyTypes();
    return std::find(types.begin(), types.end(), type) != types.end();
}

int ModelSupply::ruleLabel(const AIInterface& aii, unsigned gf, const std::vector<float>& mask) const
{
    // Same as SupplyGuard::getForcedBuilding, with this decision's mask and retry timers.
    if(aii.getMilitaryBuildings().empty())
        return static_cast<int>(BuildOrderNoOpIndex);
    const BuildingCount counts = aii.gwb.getPlayer(aii.getPlayerId()).getBuildingRegister().getBuildingNums();
    for(const BuildingType type : SupplyGuard::getMissing(counts, gf))
    {
        if(everGranted_[type] && gf < lastGrantGf_[type] + SupplyGuard::RetryIntervalGf)
            continue;
        if(mask[static_cast<unsigned>(type)] > 0.5f)
            return static_cast<int>(type);
    }
    return static_cast<int>(BuildOrderNoOpIndex);
}

void ModelSupply::noteGranted(BuildingType type, unsigned gf)
{
    lastGrantGf_[type] = gf;
    everGranted_[type] = true;
}

helpers::OptionalEnum<BuildingType> ModelSupply::update(const GameWorld& world, const AIInterface& aii, unsigned gf,
                                                        FeatureVersion fallbackVersion,
                                                        const std::function<bool(BuildingType)>& isAllowed)
{
    if(gf % DecisionIntervalGf != 0 || (!model_.isLoaded() && !listener_))
        return std::nullopt;

    std::vector<float> mask(BuildOrderNoOpIndex + 1, 0.f);
    mask[BuildOrderNoOpIndex] = 1.f;
    if(!aii.getMilitaryBuildings().empty())
    {
        for(unsigned i = 0; i < BuildOrderNoOpIndex; ++i)
        {
            const auto type = static_cast<BuildingType>(i);
            if(isSupplyType(type) && BuildingProperties::isValid(type) && aii.canBuildBuildingtype(type)
               && isAllowed(type))
                mask[i] = 1.f;
        }
    }

    GameObserver observer(world, aii.getPlayerId(), gf,
                          model_.isLoaded() ? model_.getFeatureVersion() : fallbackVersion);
    observer.setBuildHistory(buildHistory_);
    Observation obs = observer.observeBuildOrder();
    if(!model_.isLoaded() || model_.getGlobalDim() == obs.global.size() + NumSupplyTypes)
    {
        for(const BuildingType type : supplyTypes())
        {
            obs.global.push_back(everGranted_[type] ? std::min(1.f, static_cast<float>(gf - lastGrantGf_[type])
                                                                      / SupplyGuard::RetryIntervalGf) :
                                                      1.f);
        }
    }

    int action = -1;
    if(model_.isLoaded())
    {
        const std::vector<float> scores = model_.score(obs);
        if(scores.size() == mask.size())
        {
            if(sampling_)
                action = sampleMaskedSoftmax(scores, mask, AI::getRandomGenerator());
            else
            {
                float best = -std::numeric_limits<float>::infinity();
                for(unsigned i = 0; i < scores.size(); ++i)
                {
                    if(mask[i] > 0.5f && scores[i] > best)
                    {
                        best = scores[i];
                        action = static_cast<int>(i);
                    }
                }
            }
        }
    }

    if(listener_)
    {
        DecisionRecord record;
        record.kind = DecisionRecord::Kind::Supply;
        record.gf = gf;
        record.observation = std::move(obs);
        record.actionMask = mask;
        record.action = action;
        record.teacherAction = ruleLabel(aii, gf, mask);
        listener_(std::move(record));
    }

    if(action < 0 || static_cast<unsigned>(action) == BuildOrderNoOpIndex)
        return std::nullopt;
    const auto type = static_cast<BuildingType>(action);
    ++granted_[type];
    return type;
}

} // namespace beowulf
