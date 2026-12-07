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
    ReplaySimulatorBuildLocationObserver(const bfs::path& replayPath, DatasetWriter& datasetWriter,
                                         beowulf::FeatureVersion featureVersion)
        : ReplaySimulator(replayPath), datasetWriter_(datasetWriter), featureVersion_(featureVersion)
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
            if(pending.obs && !pending.labelled && !pending.attempted)
                datasetWriter_.addBuildOrderNoOpSample(*pending.obs, pending.gf, playerId);
            pending = PendingBuildOrderSample();

            const GamePlayer& player = world.getPlayer(playerId);
            if(!player.isUsed() || player.isDefeated())
                continue;
            beowulf::GameObserver observer(world, playerId, curGF, featureVersion_);
            observer.setBuildHistory(&buildHistory(playerId));
            pending.obs = observer.observeBuildOrder();
            pending.gf = curGF;
        }

        recordMetricsStep(curGF);
    }

    // A SetBuildingSite command only becomes a sample once it succeeded: AIJH often orders military
    // buildings right next to another military building, which the game rejects. Counting those as
    // decisions taught the BuildOrder model to "build" far more barracks than AIJH actually gets, and
    // gave the BuildLocation model invalid spots as labels. So the observations are taken before the
    // command executes (the state the player decided in) and the samples are written afterwards, only
    // if the BuildingSiteAdded notification for that spot arrived.
    void onGameCommand(const gc::GameCommandPtr& cmd, unsigned curGF, uint8_t playerId) override
    {
        gc::GameCommandViewer viewer(cmd);
        pendingCommand_.reset();
        if(viewer.getType() != gc::GCType::SetBuildingsite)
            return;

        PendingCommand pc;
        pc.type = viewer.getBuildingType();
        pc.point = viewer.getPoint();
        pc.player = playerId;
        pc.gf = curGF;

        PendingBuildOrderSample* pending =
          playerId < pendingBuildOrder_.size() ? &pendingBuildOrder_[playerId] : nullptr;
        if(pending && pending->obs)
        {
            // Further sites of the same interval reuse the interval-start observation: a command-time
            // observation would already contain the sites placed moments before (AIJH places them in
            // bursts), teaching the model "open sites > 0 => build more".
            pc.buildOrderObs = *pending->obs;
            pc.buildOrderGf = pending->gf;
            pc.inInterval = true;
        } else
        {
            beowulf::GameObserver observer(game_->world_, playerId, curGF, featureVersion_);
            observer.setBuildHistory(&buildHistory(playerId));
            pc.buildOrderObs = observer.observeBuildOrder();
            pc.buildOrderGf = curGF;
        }

        // Same candidate search as Beowulf (around all warehouses and border military buildings),
        // independent of the chosen point.
        beowulf::GameObserver observer(game_->world_, playerId, curGF, featureVersion_);
        std::vector<MapPoint> buildLocationPoints;
        pc.locationObs = observer.observeBuildLocations(pc.type, &buildLocationPoints);
        const auto it = std::find(buildLocationPoints.begin(), buildLocationPoints.end(), pc.point);
        if(it != buildLocationPoints.end())
            pc.locationIdx = static_cast<unsigned>(std::distance(buildLocationPoints.begin(), it));
        pendingCommand_ = std::move(pc);
    }

    void onGameCommandExecuted(const gc::GameCommandPtr& /*cmd*/, unsigned /*curGF*/, uint8_t /*playerId*/) override
    {
        if(!pendingCommand_)
            return;
        PendingCommand& pc = *pendingCommand_;
        PendingBuildOrderSample* pending =
          pc.player < pendingBuildOrder_.size() ? &pendingBuildOrder_[pc.player] : nullptr;
        if(!pc.succeeded)
        {
            ++numFailedBuildOrders_;
            // AIJH wanted to build in this interval: don't label it "build nothing" either.
            if(pending && pc.inInterval)
                pending->attempted = true;
            pendingCommand_.reset();
            return;
        }
        ++numSucceededBuildOrders_;
        datasetWriter_.addBuildOrderSample(pc.type, pc.buildOrderObs, pc.buildOrderGf, pc.player);
        if(pending && pc.inInterval)
            pending->labelled = true;
        if(pc.locationIdx)
            datasetWriter_.addBuildLocationSample(pc.type, pc.locationObs, *pc.locationIdx, pc.gf, pc.player);
        else
            datasetWriter_.addDroppedBuildLocationSample(pc.type);
        pendingCommand_.reset();
    }

    unsigned getNumSucceededBuildOrders() const { return numSucceededBuildOrders_; }
    unsigned getNumFailedBuildOrders() const { return numFailedBuildOrders_; }

    void onBuildingNote(const BuildingNote& note, unsigned curGF) override
    {
        if(note.type == BuildingNote::BuildingSiteAdded)
            buildHistory(note.player).onSiteAdded(note.bld, curGF);
        if(pendingCommand_ && note.type == BuildingNote::BuildingSiteAdded && note.player == pendingCommand_->player
           && note.pos == pendingCommand_->point)
            pendingCommand_->succeeded = true;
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
            players.push_back({player.name, player.isHuman() ? "human" : aiTypeName(player.aiInfo.type)});
        }
        return players;
    }

private:
    struct PendingBuildOrderSample
    {
        std::optional<beowulf::Observation> obs;
        unsigned gf = 0;
        bool labelled = false;
        /// A build order of this interval failed (then it's no "build nothing" sample either).
        bool attempted = false;
    };

    /// The SetBuildingSite command being executed, see onGameCommand.
    struct PendingCommand
    {
        BuildingType type = BuildingType::Headquarters;
        MapPoint point;
        uint8_t player = 0;
        unsigned gf = 0;
        beowulf::Observation buildOrderObs;
        unsigned buildOrderGf = 0;
        bool inInterval = false;
        beowulf::Observation locationObs;
        std::optional<unsigned> locationIdx;
        bool succeeded = false;
    };
    std::optional<PendingCommand> pendingCommand_;
    unsigned numSucceededBuildOrders_ = 0;
    unsigned numFailedBuildOrders_ = 0;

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
    beowulf::FeatureVersion featureVersion_;
    /// Per player, like beowulf::Beowulf's (V7 "time since last order").
    std::vector<beowulf::BuildHistory> buildHistories_;
    beowulf::BuildHistory& buildHistory(unsigned playerId)
    {
        if(playerId >= buildHistories_.size())
            buildHistories_.resize(playerId + 1);
        return buildHistories_[playerId];
    }
};

int main(int argc, char** argv)
{
    bnw::nowide_filesystem();
    bnw::args _(argc, argv);

    std::string replayPath;
    std::string outDirArg;
    unsigned featureVersion = static_cast<unsigned>(beowulf::FeatureVersion::V5);
    bool stopAtDesync = false;
    std::string playersArg;

    po::options_description desc("Allowed options");
    // clang-format off
    desc.add_options()
        ("help,h", "Show help")
        ("version", "Show version information and exit")
        ("replay", po::value<std::string>(&replayPath)->required(), "Replay to load")
        ("out-dir", po::value<std::string>(&outDirArg),
         "Directory to create build_location_dataset/ and build_order_dataset/ in "
         "(default: RTTR's prefix/working directory)")
        ("feature-version", po::value<unsigned>(&featureVersion)->default_value(featureVersion),
         "Observation layout (beowulf::FeatureVersion: 5 or 6)")
        ("stop-at-desync", po::bool_switch(&stopAtDesync),
         "Replays of another game version: keep the data up to the last verified checksum instead of failing")
        ("players", po::value<std::string>(&playersArg)->default_value("all"),
         "Whose decisions become samples: all (default) | human | ai")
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

        if(!beowulf::isSupportedFeatureVersion(featureVersion))
        {
            bnw::cerr << "Unsupported --feature-version " << featureVersion << '\n';
            return 1;
        }
        DatasetWriter datasetWriter;
        datasetWriter.setFeatureVersion(featureVersion);
        ReplaySimulatorBuildLocationObserver simulator(RTTRCONFIG.expandPath(replayPath), datasetWriter,
                                                       static_cast<beowulf::FeatureVersion>(featureVersion));

        if(playersArg != "all" && playersArg != "human" && playersArg != "ai")
        {
            bnw::cerr << "Invalid --players value\n";
            return 1;
        }
        datasetWriter.begin();
        simulator.setStopAtDesync(stopAtDesync);
        simulator.run();
        const auto playerDescs = simulator.getPlayerDescs();
        datasetWriter.setPlayers(playerDescs);
        if(const auto desync = simulator.desyncGF())
        {
            bnw::cout << "Desync at GF " << *desync << " (another game version): keeping the data before GF "
                      << simulator.lastVerifiedGF() << '\n';
            datasetWriter.truncate(simulator.lastVerifiedGF());
        }
        if(playersArg != "all")
        {
            std::vector<bool> keep;
            for(const auto& desc : playerDescs)
                keep.push_back((desc.ai == "human") == (playersArg == "human"));
            datasetWriter.keepPlayers(keep);
        }
        bnw::cout << "Build orders: " << simulator.getNumSucceededBuildOrders() << " succeeded, "
                  << simulator.getNumFailedBuildOrders() << " failed (rejected by the game; not used as samples)\n";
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
