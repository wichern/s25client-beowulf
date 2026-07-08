// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ReplaySimulator.h"

#include "AsciiMap.h"
#include "GameCommands.h"
#include "RTTR_Version.h"
#include "RttrConfig.h"
#include "files.h"
#include "s25util/System.h"
#include "GameCommandViewer.h"
#include "ai/beowulf/GameStateCollector.h"
#include "PointOutput.h"
#include "notifications/BuildingNote.h"
#include "notifications/ExpeditionNote.h"
#include "notifications/NodeNote.h"
#include "notifications/PlayerNodeNote.h"
#include "notifications/ResourceNote.h"
#include "notifications/RoadNote.h"
#include "notifications/ShipNote.h"
#include "notifications/ToolNote.h"

#include <boost/nowide/args.hpp>
#include <boost/nowide/filesystem.hpp>
#include <boost/nowide/iostream.hpp>
#include <boost/program_options.hpp>

#include <limits>
#include <string>
#include <utility>
#include <vector>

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
            std::vector<MapPoint> buildLocationPoints;
            beowulf::GameStateCollector collector(*game_, playerId, curGF);
            beowulf::Observation obs = collector.GetBuildLocationObservation(viewer.GetBuildingType(), &buildLocationPoints);
            // bnw::cout << "GF=" << curGF << " player=" << static_cast<unsigned>(playerId)
            //           << " gc_type=" << static_cast<unsigned>(viewer.GetType())
            //           << " building=" << static_cast<unsigned>(viewer.GetBuildingType())
            //           << " num_candidates=" << obs.numCandidates
            //           << " candidate_feature_dim=" << obs.candidateFeatureDim
            //           << " global_features=" << obs.global.size()
            //           << " candidate_features=" << obs.candidates.size() << '\n';
            
            // check if the command position is in the candidate list
            const auto cmdPt = viewer.GetPoint();
            bool found = false;
            for (const auto& pt : buildLocationPoints)
            {
                if (pt == cmdPt)
                {
                    found = true;
                    break;
                }
            }

            if (!found)
            {
                // @todo: we just ignore those aijh decisions for training data collection
                bnw::cout << "WARNING: Command position " << cmdPt << " not found in candidate build locations!\n";
                // AsciiMap asciiMap(game_->world_, cmdPt, 5);
                // asciiMap.drawPlayer(playerId);
                // asciiMap.write();
            }
        } 
        // else if (viewer.GetType() == gc::GCType::DestroyBuilding)
        // {
        //     bnw::cout << "GF=" << curGF << " DESTROY BUILDING player=" << static_cast<unsigned>(playerId)
        //               << " gc_type=" << static_cast<unsigned>(viewer.GetType())
        //               << " position=" << viewer.GetPoint() << '\n';
        // } else if (viewer.GetType() == gc::GCType::DestroyFlag)
        // {
        //     bnw::cout << "GF=" << curGF << " DESTROY FLAG player=" << static_cast<unsigned>(playerId)
        //               << " gc_type=" << static_cast<unsigned>(viewer.GetType())
        //               << " position=" << viewer.GetPoint() << '\n';
        // }
    }

    void OnBuildingNote(const BuildingNote& note, unsigned curGF) override
    {
        RTTR_UNUSED(note);
        RTTR_UNUSED(curGF);
    }

    void OnExpeditionNote(const ExpeditionNote& note, unsigned curGF) override
    {
        RTTR_UNUSED(note);
        RTTR_UNUSED(curGF);
    }

    void OnPlayerNodeNote(const PlayerNodeNote& note, unsigned curGF) override
    {
        RTTR_UNUSED(note);
        RTTR_UNUSED(curGF);
    }

    void OnResourceNote(const ResourceNote& note, unsigned curGF) override
    {
        RTTR_UNUSED(note);
        RTTR_UNUSED(curGF);
    }

    void OnRoadNote(const RoadNote& note, unsigned curGF) override
    {
        RTTR_UNUSED(note);
        RTTR_UNUSED(curGF);
#if 0
        bnw::cout << "GF=" << curGF << " ROAD NOTE player=" << static_cast<unsigned>(note.player)
                  << " type=" << static_cast<unsigned>(note.type)
                  << " position=" << note.pos << '\n';
#endif
    }

    void OnShipNote(const ShipNote& note, unsigned curGF) override
    {
        RTTR_UNUSED(note);
        RTTR_UNUSED(curGF);
    }

    void OnToolNote(const ToolNote& note, unsigned curGF) override
    {
        RTTR_UNUSED(note);
        RTTR_UNUSED(curGF);
    }

private:
    struct BuildTraceState
    {
        MapPoint lastPoint = MapPoint::Invalid();
        BuildingType lastSetBldType = BuildingType::Headquarters;
        unsigned lastSetBldGF = 0;
        bool waitingForRoadFail = false;
        bool roadFailureAfterSet = false;
    };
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
