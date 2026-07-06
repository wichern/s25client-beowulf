// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "s25module.h"
#include "RTTR_Version.h"
#include "s25util/System.h"

#include "types.h"
#include "GameEnvironment.h"

#include <pybind11/pybind11.h>
#include <pybind11/numpy.h>
#include <pybind11/stl.h>
namespace py = pybind11;

std::string version()
{
    return rttr::version::GetTitle() + " v" + rttr::version::GetVersion() + "-" + rttr::version::GetRevision() + "\n"
           + "Compiled with " + System::getCompilerName() + " for " + System::getOSName();
}

using namespace s25py;

PYBIND11_MODULE(s25py, m)
{
    m.def("version", &version, "Get the version of the S25Py module");

    py::enum_<ActionType>(m, "ActionType")
        .value("SetBuildingSite", ActionType::SetBuildingSite)
        .export_values();

    py::enum_<ObservationType>(m, "ObservationType")
        .value("Strategic", ObservationType::Strategic)
        .value("BuildOrder", ObservationType::BuildOrder)
        .value("BuildLocation", ObservationType::BuildLocation)
        .value("Combat", ObservationType::Combat)
        .export_values();

    py::enum_<AI::Type>(m, "AIType")
        .value("Dummy", AI::Type::Dummy)
        .value("Default", AI::Type::Default)
        .value("Beowulf", AI::Type::Beowulf)
        .export_values();
    
    py::class_<Action>(m, "Action")
        .def(py::init<>())
        .def_readwrite("type", &Action::type)
        .def_readwrite("arg0", &Action::arg0)
        .def_readwrite("arg1", &Action::arg1)
        .def_readwrite("arg2", &Action::arg2);

    py::class_<StepResult>(m, "StepResult")
        .def(py::init<>())
        .def_readwrite("reward", &StepResult::reward)
        .def_readwrite("terminated", &StepResult::terminated)
        .def_readwrite("truncated", &StepResult::truncated);

    // numpy friendly observation structure
    py::class_<Observation>(m, "Observation")
        .def(py::init<>())
        .def_property_readonly("data", [](Observation& obs) { return py::array_t<float>(obs.data.size(), obs.data.data()); })
        .def_property_readonly("shape", [](Observation& obs) { return py::array_t<unsigned>(obs.shape.size(), obs.shape.data()); })
        .def_readwrite("validCount", &Observation::validCount);

    py::class_<GameEnvironment>(m, "GameEnvironment")
        .def(py::init<>())
        .def("reset", &GameEnvironment::reset)
        .def("step", &GameEnvironment::step)
        .def("getObservation", &GameEnvironment::getObservation);

    py::class_<GameSettings>(m, "GameSettings")
        .def(py::init<>())
        .def_readwrite("mapPath", &GameSettings::mapPath)
        .def_readwrite("aiTypes", &GameSettings::aiTypes)
        .def_readwrite("maxGameFrames", &GameSettings::maxGameFrames)
        .def_readwrite("objective", &GameSettings::objective)
        .def_readwrite("randomSeed", &GameSettings::randomSeed)
        .def_readwrite("saveReplay", &GameSettings::saveReplay);
}
