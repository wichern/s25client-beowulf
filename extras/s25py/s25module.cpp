// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "s25module.h"
#include "RTTR_Version.h"
#include "s25util/System.h"

#include "EconomyMetrics.h"
#include "GameEnvironment.h"
#include "helpers/MaxEnumValue.h"
#include "types.h"

#include "ai/beowulf/BuildOrderModel.h"
#include "gameTypes/BuildingType.h"
#include "gameTypes/GameSettingTypes.h"

#include <pybind11/numpy.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
namespace py = pybind11;

std::string version()
{
    return rttr::version::getTitle() + " v" + rttr::version::getVersion() + "-" + rttr::version::getRevision() + "\n"
           + "Compiled with " + System::getCompilerName() + " for " + System::getOSName();
}

using namespace s25py;

PYBIND11_MODULE(s25py, m)
{
    m.def("version", &version, "Get the version of the S25Py module");

    m.attr("NO_OP") = NoOpChoice;
    m.attr("BUILD_ORDER_NOOP_INDEX") = beowulf::BuildOrderNoOpIndex;
    m.attr("NUM_BUILDING_TYPES") = helpers::NumEnumValues_v<BuildingType>;

    // Expose economy metric names for Python clients to interpret StepResult.metrics.
    {
        const auto& arr = beowulf::getEconomyMetricNames();
        py::list names;
        for(size_t i = 0; i < arr.size(); ++i)
            names.append(std::string(arr[i]));
        m.attr("ECONOMY_METRIC_NAMES") = names;
    }

    py::enum_<ActionType>(m, "ActionType")
      .value("BuildOrder", ActionType::BuildOrder)
      .value("BuildLocation", ActionType::BuildLocation)
      .export_values();

    py::enum_<ObservationType>(m, "ObservationType")
      .value("None_", ObservationType::None)
      .value("BuildOrder", ObservationType::BuildOrder)
      .value("BuildLocation", ObservationType::BuildLocation)
      .export_values();

    py::enum_<AI::Type>(m, "AIType")
      .value("Dummy", AI::Type::Dummy)
      .value("Default", AI::Type::Default)
      .value("Beowulf", AI::Type::Beowulf)
      .export_values();

    py::enum_<AI::Level>(m, "AILevel")
      .value("Easy", AI::Level::Easy)
      .value("Medium", AI::Level::Medium)
      .value("Hard", AI::Level::Hard)
      .export_values();

    py::enum_<GameObjective>(m, "GameObjective")
      .value("None_", GameObjective::None)
      .value("Conquer3_4", GameObjective::Conquer3_4)
      .value("TotalDomination", GameObjective::TotalDomination)
      .value("EconomyMode", GameObjective::EconomyMode)
      .value("Tournament1", GameObjective::Tournament1)
      .value("Tournament2", GameObjective::Tournament2)
      .value("Tournament3", GameObjective::Tournament3)
      .value("Tournament4", GameObjective::Tournament4)
      .value("Tournament5", GameObjective::Tournament5)
      .export_values();

    // Mirrors gameTypes/BuildingType.h -- Action::choice (BuildOrder) and Observation::buildingType
    // (BuildLocation) use these ordinal values.
    py::enum_<BuildingType>(m, "BuildingType")
      .value("Headquarters", BuildingType::Headquarters)
      .value("Barracks", BuildingType::Barracks)
      .value("Guardhouse", BuildingType::Guardhouse)
      .value("Skinner", BuildingType::Skinner)
      .value("Watchtower", BuildingType::Watchtower)
      .value("Vineyard", BuildingType::Vineyard)
      .value("Winery", BuildingType::Winery)
      .value("Temple", BuildingType::Temple)
      .value("Tannery", BuildingType::Tannery)
      .value("Fortress", BuildingType::Fortress)
      .value("GraniteMine", BuildingType::GraniteMine)
      .value("CoalMine", BuildingType::CoalMine)
      .value("IronMine", BuildingType::IronMine)
      .value("GoldMine", BuildingType::GoldMine)
      .value("LookoutTower", BuildingType::LookoutTower)
      .value("LeatherWorks", BuildingType::LeatherWorks)
      .value("Catapult", BuildingType::Catapult)
      .value("Woodcutter", BuildingType::Woodcutter)
      .value("Fishery", BuildingType::Fishery)
      .value("Quarry", BuildingType::Quarry)
      .value("Forester", BuildingType::Forester)
      .value("Slaughterhouse", BuildingType::Slaughterhouse)
      .value("Hunter", BuildingType::Hunter)
      .value("Brewery", BuildingType::Brewery)
      .value("Armory", BuildingType::Armory)
      .value("Metalworks", BuildingType::Metalworks)
      .value("Ironsmelter", BuildingType::Ironsmelter)
      .value("Charburner", BuildingType::Charburner)
      .value("PigFarm", BuildingType::PigFarm)
      .value("Storehouse", BuildingType::Storehouse)
      .value("Mill", BuildingType::Mill)
      .value("Bakery", BuildingType::Bakery)
      .value("Sawmill", BuildingType::Sawmill)
      .value("Mint", BuildingType::Mint)
      .value("Well", BuildingType::Well)
      .value("Shipyard", BuildingType::Shipyard)
      .value("Farm", BuildingType::Farm)
      .value("DonkeyBreeder", BuildingType::DonkeyBreeder)
      .value("HarborBuilding", BuildingType::HarborBuilding)
      .export_values();

    py::class_<Action>(m, "Action")
      .def(py::init<>())
      .def(py::init([](ActionType type, int choice) {
               Action a;
               a.type = type;
               a.choice = choice;
               return a;
           }),
           py::arg("type"), py::arg("choice") = NoOpChoice)
      .def_readwrite("type", &Action::type)
      .def_readwrite("choice", &Action::choice);

    // numpy friendly observation structure
    py::class_<Observation>(m, "Observation")
      .def(py::init<>())
      .def_readwrite("type", &Observation::type)
      .def_property_readonly("global_",
                             [](Observation& obs) { return py::array_t<float>(obs.global.size(), obs.global.data()); })
      .def_property_readonly(
        "candidates", [](Observation& obs) { return py::array_t<float>(obs.candidates.size(), obs.candidates.data()); })
      .def_readwrite("numCandidates", &Observation::numCandidates)
      .def_readwrite("candidateFeatureDim", &Observation::candidateFeatureDim)
      .def_readwrite("buildingType", &Observation::buildingType)
      .def_property_readonly("action_mask", [](Observation& obs) {
          return py::array_t<float>(obs.actionMask.size(), obs.actionMask.data());
      });

    py::class_<StepResult>(m, "StepResult")
      .def(py::init<>())
      .def_readwrite("observation", &StepResult::observation)
      .def_readwrite("reward", &StepResult::reward)
      .def_readwrite("terminated", &StepResult::terminated)
      .def_readwrite("truncated", &StepResult::truncated)
      .def_property_readonly("metrics",
                             [](StepResult& r) { return py::array_t<float>(r.metrics.size(), r.metrics.data()); })
      .def_property_readonly(
        "opponent_metrics",
        [](StepResult& r) { return py::array_t<float>(r.opponentMetrics.size(), r.opponentMetrics.data()); })
      .def_readwrite("gf", &StepResult::gf)
      .def_readwrite("won", &StepResult::won)
      .def_readwrite("buildingSitesQueued", &StepResult::buildingSitesQueued)
      .def_readwrite("buildingSitesAdded", &StepResult::buildingSitesAdded)
      .def_readwrite("buildingSitesFailed", &StepResult::buildingSitesFailed)
      .def_readwrite("buildingSitesUnconnectable", &StepResult::buildingSitesUnconnectable);

    py::class_<RecordedStep>(m, "RecordedStep")
      .def(py::init<>())
      .def_readonly("kind", &RecordedStep::kind)
      .def_readonly("gf", &RecordedStep::gf)
      .def_readonly("global_", &RecordedStep::global)
      .def_readonly("candidates", &RecordedStep::candidates)
      .def_readonly("numCandidates", &RecordedStep::numCandidates)
      .def_readonly("candidateFeatureDim", &RecordedStep::candidateFeatureDim)
      .def_readonly("action_mask", &RecordedStep::actionMask)
      .def_readonly("action", &RecordedStep::action)
      .def_readonly("buildingType", &RecordedStep::buildingType)
      .def_readonly("value_global", &RecordedStep::valueGlobal)
      .def_readonly("metrics", &RecordedStep::metrics)
      .def_readonly("opponent_metrics", &RecordedStep::opponentMetrics)
      .def_readonly("teacher", &RecordedStep::teacher)
      .def_readonly("teacher_action", &RecordedStep::teacherAction)
      .def_readonly("log_prob", &RecordedStep::logProb);

    py::class_<EpisodeRecord>(m, "EpisodeRecord")
      .def(py::init<>())
      .def_readonly("steps", &EpisodeRecord::steps)
      .def_readonly("terminated", &EpisodeRecord::terminated)
      .def_readonly("truncated", &EpisodeRecord::truncated)
      .def_readonly("won", &EpisodeRecord::won)
      .def_readonly("lost", &EpisodeRecord::lost)
      .def_readonly("gf", &EpisodeRecord::gf)
      .def_readonly("mine_food_frames", &EpisodeRecord::mineFoodFrames)
      .def_readonly("recruit_frames", &EpisodeRecord::recruitFrames)
      .def_readonly("promotion_frames", &EpisodeRecord::promotionFrames)
      .def_readonly("final_metrics", &EpisodeRecord::finalMetrics)
      .def_readonly("final_global", &EpisodeRecord::finalGlobal)
      .def_readonly("opponent_metrics", &EpisodeRecord::opponentMetrics)
      .def_readonly("usable_land", &EpisodeRecord::usableLand)
      .def_readonly("opponent_usable_land", &EpisodeRecord::opponentUsableLand)
      .def_readonly("buildingSitesOrdered", &EpisodeRecord::buildingSitesOrdered)
      .def_readonly("buildingSitesRefunded", &EpisodeRecord::buildingSitesRefunded);

    py::class_<GameEnvironment>(m, "GameEnvironment")
      .def(py::init<>())
      .def("reset", &GameEnvironment::reset)
      .def("step", &GameEnvironment::step)
      .def("run_episode", &GameEnvironment::runEpisode, py::arg("settings"), py::arg("buildorder_model"),
           py::arg("buildlocation_model"), py::arg("sampling") = true);

    py::class_<GameSettings>(m, "GameSettings")
      .def(py::init<>())
      .def_readwrite("mapPath", &GameSettings::mapPath)
      .def_readwrite("aiTypes", &GameSettings::aiTypes)
      .def_readwrite("aiLevel", &GameSettings::aiLevel)
      .def_readwrite("ppoPlayerId", &GameSettings::ppoPlayerId)
      .def_readwrite("maxGameFrames", &GameSettings::maxGameFrames)
      .def_readwrite("decisionIntervalGf", &GameSettings::decisionIntervalGf)
      .def_readwrite("objective", &GameSettings::objective)
      .def_readwrite("randomSeed", &GameSettings::randomSeed)
      .def_readwrite("supplyGuard", &GameSettings::supplyGuard)
      .def_readwrite("expansionGuard", &GameSettings::expansionGuard)
      .def_readwrite("supplyModel", &GameSettings::supplyModel)
      .def_readwrite("attackModel", &GameSettings::attackModel)
      .def_readwrite("recordAttacks", &GameSettings::recordAttacks)
      .def_readwrite("attackSampling", &GameSettings::attackSampling)
      .def_readwrite("maxOpenSites", &GameSettings::maxOpenSites)
      .def_readwrite("recordDecisions", &GameSettings::recordDecisions)
      .def_readwrite("unifiedConstruction", &GameSettings::unifiedConstruction)
      .def_readwrite("policyTemperature", &GameSettings::policyTemperature)
      .def_readwrite("saveReplay", &GameSettings::saveReplay);
}
