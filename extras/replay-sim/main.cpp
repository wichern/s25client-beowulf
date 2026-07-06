// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ReplaySimulator.h"

#include "GameCommands.h"
#include "RTTR_Version.h"
#include "RttrConfig.h"
#include "files.h"
#include "s25util/System.h"
#include "GameCommandViewer.h"
#include "ai/beowulf/GameStateCollector.h"

#include <boost/nowide/args.hpp>
#include <boost/nowide/filesystem.hpp>
#include <boost/nowide/iostream.hpp>
#include <boost/program_options.hpp>

#include <limits>
#include <string>

namespace bnw = boost::nowide;
namespace bfs = boost::filesystem;
namespace po = boost::program_options;

class ReplaySimulatorBuildLocationObserver : public ReplaySimulator
{
public:
    ReplaySimulatorBuildLocationObserver(const bfs::path& replayPath)
        : ReplaySimulator(replayPath)
    {
    }

    void OnGameCommand(const gc::GameCommandPtr& cmd, unsigned curGF, uint8_t playerId) override
    {
        gc::GameCommandViewer viewer(cmd);
        if (viewer.GetType() == gc::GCType::SetBuildingsite)
        {
            beowulf::GameStateCollector collector(*game_, playerId, curGF);
            beowulf::Observation obs = collector.GetBuildLocationObservation(viewer.GetBuildingType());
            bnw::cout << "GF=" << curGF << " player=" << static_cast<unsigned>(playerId)
                      << " gc_type=" << static_cast<unsigned>(viewer.GetType())
                      << " building=" << static_cast<unsigned>(viewer.GetBuildingType())
                      << " num_candidates=" << obs.numCandidates
                      << " candidate_feature_dim=" << obs.candidateFeatureDim
                      << " global_features=" << obs.global.size()
                      << " candidate_features=" << obs.candidates.size() << '\n';
        }
    }
};

int main(int argc, char** argv)
{
    bnw::nowide_filesystem();
    bnw::args _(argc, argv);

    std::string replayPath;

    po::options_description desc("Allowed options");
    // clang-format off
    desc.add_options()
        ("help,h", "Show help")
        ("version", "Show version information and exit")
        ("replay", po::value<std::string>(&replayPath)->required(), "Replay to load")
        ;
    // clang-format on

    po::positional_options_description positional;
    positional.add("replay", 1);

    if(argc == 1)
    {
        bnw::cerr << desc << '\n';
        return 1;
    }

    po::variables_map options;
    try
    {
        po::store(po::command_line_parser(argc, argv).options(desc).positional(positional).run(), options);

        if(options.count("help"))
        {
            bnw::cout << desc << '\n';
            return 0;
        }
        if(options.count("version"))
        {
            bnw::cout << rttr::version::GetTitle() << " v" << rttr::version::GetVersion() << "-"
                      << rttr::version::GetRevision() << '\n'
                      << "Compiled with " << System::getCompilerName() << " for " << System::getOSName() << '\n';
            return 0;
        }

        po::notify(options);
    } catch(const std::exception& e)
    {
        bnw::cerr << "Error: " << e.what() << '\n';
        bnw::cerr << desc << '\n';
        return 1;
    }

    try
    {
        RTTRCONFIG.Init();

        ReplaySimulatorBuildLocationObserver simulator(RTTRCONFIG.ExpandPath(replayPath));
        simulator.Run();
    } catch(const std::exception& e)
    {
        bnw::cerr << e.what() << '\n';
        return 1;
    }

    return 0;
}
