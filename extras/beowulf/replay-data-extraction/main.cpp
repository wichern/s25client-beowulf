// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DatasetWriter.h"
#include "ReplaySimulator.h"

#include "AsciiMap.h"
#include "EconomyMetrics.h"
#include "GameCommandViewer.h"
#include "GameCommands.h"
#include "PointOutput.h"
#include "RTTR_Version.h"
#include "RttrConfig.h"
#include "ai/beowulf/BuildOrderModel.h"
#include "ai/beowulf/GameObserver.h"
#include "buildings/nobHQ.h"
#include "files.h"
#include "notifications/BuildingNote.h"
#include "notifications/ExpeditionNote.h"
#include "notifications/NodeNote.h"
#include "notifications/PlayerNodeNote.h"
#include "notifications/ResourceNote.h"
#include "notifications/RoadNote.h"
#include "notifications/ShipNote.h"
#include "notifications/ToolNote.h"
#include "gameTypes/AIInfo.h"
#include "s25util/System.h"

#include <boost/filesystem/operations.hpp>
#include <boost/nowide/args.hpp>
#include <boost/nowide/filesystem.hpp>
#include <boost/nowide/iostream.hpp>
#include <boost/program_options.hpp>

#include <algorithm>
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bnw = boost::nowide;
namespace bfs = boost::filesystem;
namespace po = boost::program_options;

namespace {
const char* aiTypeName(AI::Type type)
{
    switch(type)
    {
        case AI::Type::Default: return "aijh";
        case AI::Type::Beowulf: return "beowulf";
        case AI::Type::Dummy: return "dummy";
    }
    return "unknown";
}
} // namespace

class ReplaySimulatorBuildLocationObserver : public ReplaySimulator
{
public:
    ReplaySimulatorBuildLocationObserver(const bfs::path& replayPath, DatasetWriter& datasetWriter)
        : ReplaySimulator(replayPath), datasetWriter_(datasetWriter)
    {}

    // Build-order samples mirror Beowulf's decision loop: every BuildOrderDecisionIntervalGf GFs, each
    // player observes the state and decides what to build -- or to build nothing. The observation
    // taken at the start of an interval is labelled with the first building site the player placed
    // within that interval, or with noOp if it placed none. Further sites placed in the same
    // interval become extra samples with the same (interval-start) observation, so no build
    // decision is lost.
    void onGFStart(unsigned curGF) override
    {
        if(curGF % beowulf::BuildOrderDecisionIntervalGf != 0)
            return;

        const auto& world = game_->world_;
        pendingBuildOrder_.resize(world.getNumPlayers());
        for(unsigned playerId = 0; playerId < world.getNumPlayers(); ++playerId)
        {
            PendingBuildOrderSample& pending = pendingBuildOrder_[playerId];
            if(pending.obs && !pending.labelled)
                datasetWriter_.addBuildOrderNoOpSample(*pending.obs, pending.gf, playerId);
            pending = PendingBuildOrderSample();

            const GamePlayer& player = world.getPlayer(playerId);
            if(!player.isUsed() || player.isDefeated())
                continue;
            beowulf::GameObserver observer(world, playerId, curGF);
            pending.obs = observer.observeBuildOrder();
            pending.gf = curGF;
        }

        recordMetricsStep(curGF);
    }

    void onGameCommand(const gc::GameCommandPtr& cmd, unsigned curGF, uint8_t playerId) override
    {
        gc::GameCommandViewer viewer(cmd);

        if(viewer.getType() == gc::GCType::SetBuildingsite)
        {
            // Build-order sample: what building type did the player choose to build next, given the
            // current game/economy state?
            PendingBuildOrderSample* pending =
              playerId < pendingBuildOrder_.size() ? &pendingBuildOrder_[playerId] : nullptr;
            if(pending && pending->obs)
            {
                // Further sites of the same interval reuse the interval-start observation: a
                // command-time observation would already contain the sites placed moments before
                // (AIJH places them in bursts), teaching the model "open sites > 0 => build more".
                datasetWriter_.addBuildOrderSample(viewer.getBuildingType(), *pending->obs, pending->gf, playerId);
                pending->labelled = true;
            } else
            {
                beowulf::GameObserver observer(game_->world_, playerId, curGF);
                datasetWriter_.addBuildOrderSample(viewer.getBuildingType(), observer.observeBuildOrder(), curGF, playerId);
            }

            // Same candidate search as Beowulf (around all warehouses and border military buildings),
            // independent of the chosen point.
            beowulf::GameObserver observer(game_->world_, playerId, curGF);
            std::vector<MapPoint> buildLocationPoints;
            beowulf::Observation obs = observer.observeBuildLocations(viewer.getBuildingType(), &buildLocationPoints);

            // It may happen, that the command position is not in the candidate list, e.g. if the player has
            // set an invalid position (too far away from all search centers, not connectable, candidate cap).
            const MapPoint cmdPt = viewer.getPoint();
            const auto it = std::find(buildLocationPoints.begin(), buildLocationPoints.end(), cmdPt);
            if(it == buildLocationPoints.end())
                datasetWriter_.addDroppedBuildLocationSample(viewer.getBuildingType());
            else
            {
                const auto idx = static_cast<unsigned>(std::distance(buildLocationPoints.begin(), it));
                datasetWriter_.addBuildLocationSample(viewer.getBuildingType(), obs, idx, curGF, playerId);
            }
        }
    }

    void onBuildingNote(const BuildingNote& note, unsigned curGF) override
    {
        RTTR_UNUSED(note);
        RTTR_UNUSED(curGF);
    }

    void onExpeditionNote(const ExpeditionNote& note, unsigned curGF) override
    {
        RTTR_UNUSED(note);
        RTTR_UNUSED(curGF);
    }

    void onPlayerNodeNote(const PlayerNodeNote& note, unsigned curGF) override
    {
        RTTR_UNUSED(note);
        RTTR_UNUSED(curGF);
    }

    void onResourceNote(const ResourceNote& note, unsigned curGF) override
    {
        RTTR_UNUSED(note);
        RTTR_UNUSED(curGF);
    }

    void onRoadNote(const RoadNote& note, unsigned curGF) override
    {
        RTTR_UNUSED(note);
        RTTR_UNUSED(curGF);
    }

    void onShipNote(const ShipNote& note, unsigned curGF) override
    {
        RTTR_UNUSED(note);
        RTTR_UNUSED(curGF);
    }

    void onToolNote(const ToolNote& note, unsigned curGF) override
    {
        RTTR_UNUSED(note);
        RTTR_UNUSED(curGF);
    }

    const GlobalGameSettings& getGameSettings() const { return game_->ggs_; }

    /// Players of the replay as needed for DatasetWriter::setPlayers, valid after run().
    std::vector<DatasetWriter::PlayerDesc> getPlayerDescs() const
    {
        const auto& world = game_->world_;
        std::vector<DatasetWriter::PlayerDesc> players;
        players.reserve(world.getNumPlayers());
        for(unsigned i = 0; i < world.getNumPlayers(); ++i)
        {
            const GamePlayer& player = world.getPlayer(i);
            players.push_back({player.name, aiTypeName(player.aiInfo.type)});
        }
        return players;
    }

private:
    struct PendingBuildOrderSample
    {
        std::optional<beowulf::Observation> obs;
        unsigned gf = 0;
        bool labelled = false;
    };

    std::vector<PendingBuildOrderSample> pendingBuildOrder_;

    /// Records one metrics time-series step (see beowulf::EconomyMetric) for all players.
    void recordMetricsStep(unsigned curGF)
    {
        const auto& world = game_->world_;
        if(!metricsTracker_)
            metricsTracker_.emplace(world.getNumPlayers());
        metricsTracker_->update(world);

        std::vector<float> metrics;
        metrics.reserve(world.getNumPlayers() * beowulf::NumEconomyMetrics);
        for(unsigned playerId = 0; playerId < world.getNumPlayers(); ++playerId)
        {
            const std::vector<float> playerMetrics = metricsTracker_->get(world, playerId);
            metrics.insert(metrics.end(), playerMetrics.begin(), playerMetrics.end());
        }
        datasetWriter_.addMetricsStep(curGF, std::move(metrics));
    }

    std::optional<beowulf::EconomyMetricsTracker> metricsTracker_;

    struct BuildTraceState
    {
        MapPoint lastPoint = MapPoint::invalid();
        BuildingType lastSetBldType = BuildingType::Headquarters;
        unsigned lastSetBldGF = 0;
        bool waitingForRoadFail = false;
        bool roadFailureAfterSet = false;
    };

    DatasetWriter& datasetWriter_;
};

int main(int argc, char** argv)
{
    bnw::nowide_filesystem();
    bnw::args _(argc, argv);

    std::string replayPath;
    std::string outDirArg;

    po::options_description desc("Allowed options");
    // clang-format off
    desc.add_options()
        ("help,h", "Show help")
        ("version", "Show version information and exit")
        ("replay", po::value<std::string>(&replayPath)->required(), "Replay to load")
        ("out-dir", po::value<std::string>(&outDirArg),
         "Directory to create build_location_dataset/ and build_order_dataset/ in "
         "(default: RTTR's prefix/working directory)")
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
            bnw::cout << rttr::version::getTitle() << " v" << rttr::version::getVersion() << "-"
                      << rttr::version::getRevision() << '\n'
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
        // Capture the invocation directory before RTTRCONFIG.init() chdir's to its prefix path, so a
        // relative --out-dir is resolved against the caller's cwd rather than RTTR's install prefix.
        bfs::path invocationCwd = bfs::current_path();

        RTTRCONFIG.init();

        DatasetWriter datasetWriter;
        ReplaySimulatorBuildLocationObserver simulator(RTTRCONFIG.expandPath(replayPath), datasetWriter);

        datasetWriter.begin();
        simulator.run();
        datasetWriter.setPlayers(simulator.getPlayerDescs());
        bnw::cout << "Build location samples: " << datasetWriter.getNumBuildLocationSamples()
                  << ", dropped (chosen point not among the candidates): "
                  << datasetWriter.getNumDroppedBuildLocationSamples() << '\n';

        // create basename from replay filename
        std::string basename = bfs::path(replayPath).stem().string();

        bfs::path baseOutDir =
          outDirArg.empty() ? RTTRCONFIG.expandPath(".") : bfs::absolute(outDirArg, invocationCwd).lexically_normal();

        // create output_directory if it does not exist
        bfs::path output_directory = baseOutDir / "build_location_dataset";
        if(!bfs::exists(output_directory))
            bfs::create_directories(output_directory);
        datasetWriter.finishBuildLocation(output_directory, basename, simulator.getGameSettings());

        bfs::path buildOrderOutputDirectory = baseOutDir / "build_order_dataset";
        if(!bfs::exists(buildOrderOutputDirectory))
            bfs::create_directories(buildOrderOutputDirectory);
        datasetWriter.finishBuildOrder(buildOrderOutputDirectory, basename, simulator.getGameSettings());
    } catch(const std::exception& e)
    {
        bnw::cerr << e.what() << '\n';
        return 1;
    }

    return 0;
}
