// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GlobalGameSettings.h"
#include "HeadlessGame.h"
#include "QuickStartGame.h"
#include "RTTR_Version.h"
#include "RttrConfig.h"
#include "addons/Addon.h"
#include "addons/AddonBool.h"
#include "addons/AddonList.h"
#include "addons/const_addons.h"
#include "ai/AIInterface.h"
#include "ai/aijh/AIConstruction.h"
#include "ai/aijh/AIPlayerJH.h"
#include "ai/beowulf/Beowulf.h"
#include "ai/beowulf/ModelBuildOrder.h"
#include "ai/beowulf/ModelPlacement.h"
#include "ai/random.h"
#include "gameData/BuildingConsts.h"
#include "gameData/BuildingProperties.h"
#include "helpers/EnumRange.h"
#include "buildings/nobBaseWarehouse.h"
#include "buildings/nobMilitary.h"
#include "world/GameWorld.h"
#include "files.h"
#include "random/Random.h"
#include "s25util/StringConversion.h"
#include "s25util/strAlgos.h"
#include "s25util/System.h"

#include <boost/filesystem.hpp>
#include <boost/nowide/args.hpp>
#include <boost/nowide/filesystem.hpp>
#include <boost/nowide/iostream.hpp>
#include <boost/program_options.hpp>
#include <boost/property_tree/ini_parser.hpp>
#include <iomanip>
#if BOOST_VERSION >= 109000
#    include <optional>
using std::optional;
#else
#    include <boost/optional.hpp>
using boost::optional;
#endif

namespace bnw = boost::nowide;
namespace bfs = boost::filesystem;
namespace po = boost::program_options;

/// The buildings AIJH's planner also places around military buildings (the first numResGatherBlds entries
/// of AIPlayerJH::PlanNewBuildings' list).
static bool IsAIJHResourceGatherer(BuildingType type)
{
    switch(type)
    {
        case BuildingType::HarborBuilding:
        case BuildingType::Shipyard:
        case BuildingType::Sawmill:
        case BuildingType::Forester:
        case BuildingType::Farm:
        case BuildingType::Fishery:
        case BuildingType::Woodcutter:
        case BuildingType::Quarry:
        case BuildingType::GoldMine:
        case BuildingType::IronMine:
        case BuildingType::CoalMine:
        case BuildingType::GraniteMine:
        case BuildingType::Hunter:
        case BuildingType::Charburner: return true;
        default: return false;
    }
}

static void loadAddonsFromIni(GlobalGameSettings& ggs, const bfs::path& iniPath)
{
    if(!bfs::exists(iniPath))
        throw std::runtime_error("Settings file not found: " + iniPath.string());

    boost::property_tree::ptree tree;
    boost::property_tree::read_ini(iniPath.string(), tree);

    const auto addons = tree.get_child_optional("addons");
    if(!addons)
    {
        bnw::cout << "Note: no [addons] section in " << iniPath << ", using defaults.\n";
        return;
    }

    unsigned loaded = 0;
    for(const auto& entry : *addons)
    {
        try
        {
            const auto id = static_cast<AddonId>(s25util::fromStringClassic<unsigned>(entry.first));
            const auto v = entry.second.get_value<unsigned>();
            ggs.setSelection(id, v);
            ++loaded;
        } catch(const std::exception&)
        {
            // Unknown or invalid entry - skip silently
        }
    }
    bnw::cout << "Loaded " << loaded << " addon settings from " << iniPath << '\n';
}

int main(int argc, char** argv)
{
    bnw::nowide_filesystem();
    bnw::args _(argc, argv);

    optional<std::string> replay_path;
    optional<std::string> savegame_path;
    optional<std::string> lua_path;
    optional<std::string> settings_path;
    optional<std::string> result_json_path;
    unsigned random_init = static_cast<unsigned>(std::chrono::high_resolution_clock::now().time_since_epoch().count());
    unsigned random_ai_init = random_init;

    po::options_description desc("Allowed options");
    // clang-format off
    desc.add_options()
        ("help,h", "Show help")
        ("map,m", po::value<std::string>()->required(),"Map to load")
        ("ai", po::value<std::vector<std::string>>()->required(),"AI player(s) to add (aijh | beowulf | dummy | aijh+blmodel | aijh+bomodel | aijh+bomodel+blmodel)")
        ("objective", po::value<std::string>()->default_value("domination"),"domination(default) | conquer")
        ("wares", po::value<std::string>()->default_value("normal"),"Starting wares: vlow | low | normal (default) | alot")
        ("settings", po::value(&settings_path),"INI file with an [addons] section to configure addon settings (optional)")
        ("replay", po::value(&replay_path),"Filename to write replay to (optional)")
        ("save", po::value(&savegame_path),"Filename to write savegame to (optional)")
        ("result-json", po::value(&result_json_path),"Filename to write a JSON game result (winner, per-player statistics) to (optional)")
        ("lua", po::value(&lua_path),"Lua script to execute during the game (optional)")
        ("random_init", po::value(&random_init),"Seed value for the random number generator (optional)")
        ("random_ai_init", po::value(&random_ai_init),"Seed value for the AI random number generator (optional)")
        ("maxGF", po::value<unsigned>()->default_value(std::numeric_limits<unsigned>::max()),"Maximum number of game frames to run (optional)")
        ("ascii-map", po::bool_switch()->default_value(false), "Print the final game state as an ASCII map (optional)")
        ("stats-interval", po::value<unsigned>()->default_value(0),"Record the economy metrics of all players every N GF into the result JSON (0 = off)")
        ("beowulf-temperature", po::value<float>()->default_value(0.f),"Beowulf: sample the building type from softmax(scores / T) (0 = best, default)")
        ("beowulf-decision-interval", po::value<unsigned>()->default_value(0),"Beowulf: GFs between BuildOrder decisions (0 = default the bundled models were trained with)")
        ("beowulf-buildlocation", po::value<std::string>()->default_value("model"),"Beowulf: build location selection: model (default) | rule")
        ("beowulf-economy", po::value<std::string>()->default_value("on"),"Beowulf: rule-based economy settings (tools, military, ...): on (default) | off")
        ("beowulf-expansion-guard", po::value<std::string>()->default_value("on"),"Beowulf: rule-based ExpansionGuard (cheap military building first): on (default) | off")
        ("beowulf-supply-guard", po::value<std::string>()->default_value("on"),"Beowulf: rule-based SupplyGuard (minimum food/iron/weapons/beer/coin chain): on (default) | off")
        ("beowulf-buildorder-model", po::value<std::string>(),"Beowulf: build order model (.bin) instead of the bundled one (optional)")
        ("beowulf-buildlocation-model", po::value<std::string>(),"Beowulf: build location model (.bin) instead of the bundled one (optional)")
        ("aijh-buildorder-model", po::value<std::string>(),"--ai aijh+bomodel (the Beowulf BuildOrder model decides what, AIJH where): build order model (.bin) instead of the bundled one (optional)")
        ("aijh-buildlocation-model", po::value<std::string>(),"--ai aijh+blmodel (AIJH decides what/when, the Beowulf BuildLocation model where): build location model (.bin) instead of the bundled one (optional)")
        ("version", "Show version information and exit")
        ;
    // clang-format on

    const auto printHelp = [&](std::ostream& os) {
        os << desc
           << "\nNote: path arguments support the <RTTR_USERDATA> placeholder "
              "(game data folder: SAVES, REPLAYS, MAPS, PRESETS)."
           << std::endl;
    };

    if(argc == 1)
    {
        printHelp(bnw::cerr);
        return 1;
    }

    po::variables_map options;
    try
    {
        po::store(po::command_line_parser(argc, argv).options(desc).run(), options);

        if(options.count("help"))
        {
            printHelp(bnw::cout);
            return 0;
        }
        if(options.count("version"))
        {
            bnw::cout << rttr::version::GetTitle() << " v" << rttr::version::GetVersion() << "-"
                      << rttr::version::GetRevision() << std::endl
                      << "Compiled with " << System::getCompilerName() << " for " << System::getOSName() << std::endl;
            return 0;
        }

        po::notify(options);
    } catch(const std::exception& e)
    {
        bnw::cerr << "Error: " << e.what() << std::endl;
        printHelp(bnw::cerr);
        return 1;
    }

    try
    {
        // We print arguments and seed in order to be able to reproduce crashes.
        for(int i = 0; i < argc; ++i)
            bnw::cout << argv[i] << " ";
        bnw::cout << std::endl;
        bnw::cout << "random_init: " << random_init << std::endl;
        bnw::cout << "random_ai_init: " << random_ai_init << std::endl;
        bnw::cout << std::endl;

        RTTRCONFIG.Init();
        RANDOM.Init(random_init);
        AI::getRandomGenerator().seed(random_ai_init);

        const bfs::path mapPath = RTTRCONFIG.ExpandPath(options["map"].as<std::string>());
        // Experiment variants (battle only): "aijh+blmodel" = AIJH whose build locations come from the
        // Beowulf BuildLocation model (AIJH still decides what and when, see beowulf::ModelPlacement).
        // "aijh+bomodel" = AIJH whose building types come from the Beowulf BuildOrder model (AIJH still
        // decides where, see beowulf::ModelBuildOrder). "aijh+bomodel+blmodel" = both models in AIJH (only
        // the non-ML parts -- roads, site connection, economy, attacks -- differ from Beowulf).
        std::vector<std::string> aiNames = options["ai"].as<std::vector<std::string>>();
        std::vector<bool> aijhUsesModelPlacement(aiNames.size(), false);
        std::vector<bool> aijhUsesModelBuildOrder(aiNames.size(), false);
        for(unsigned i = 0; i < aiNames.size(); ++i)
        {
            const std::string lower = s25util::toLower(aiNames[i]);
            if(lower == "aijh+blmodel" || lower == "aijh+bomodel" || lower == "aijh+bomodel+blmodel")
            {
                aijhUsesModelPlacement[i] = lower.find("blmodel") != std::string::npos;
                aijhUsesModelBuildOrder[i] = lower.find("bomodel") != std::string::npos;
                aiNames[i] = "aijh";
            }
        }
        const std::vector<AI::Info> ais = ParseAIOptions(aiNames);

        GlobalGameSettings ggs;
        const auto objective = options["objective"].as<std::string>();
        if(objective == "domination")
            ggs.objective = GameObjective::TotalDomination;
        else if(objective == "conquer")
            ggs.objective = GameObjective::Conquer3_4;
        else
        {
            bnw::cerr << "unknown objective: " << objective << std::endl;
            return 1;
        }

        const auto wares = options["wares"].as<std::string>();
        if(wares == "vlow")
            ggs.startWares = StartWares::VLow;
        else if(wares == "low")
            ggs.startWares = StartWares::Low;
        else if(wares == "normal")
            ggs.startWares = StartWares::Normal;
        else if(wares == "alot")
            ggs.startWares = StartWares::ALot;
        else
        {
            bnw::cerr << "Unknown wares value: " << wares << std::endl;
            return 1;
        }

        if(settings_path)
        {
            loadAddonsFromIni(ggs, RTTRCONFIG.ExpandPath(*settings_path));

            bnw::cout << "settings: " << RTTRCONFIG.ExpandPath(*settings_path) << std::endl;
            bnw::cout << "addon selections (non-default only):" << std::endl;
            for(unsigned i = 0; i < ggs.getNumAddons(); ++i)
            {
                unsigned status = 0;
                const Addon* addon = ggs.getAddon(i, status);
                if(addon && status != addon->getDefaultStatus())
                {
                    bnw::cout << "  [0x" << std::hex << std::setw(8) << std::setfill('0')
                              << static_cast<unsigned>(addon->getId()) << std::dec << "] " << addon->getName() << " = ";
                    if(const auto* listAddon = dynamic_cast<const AddonList*>(addon))
                        bnw::cout << listAddon->getOptionName(status);
                    else if(dynamic_cast<const AddonBool*>(addon))
                        bnw::cout << (status ? "True" : "False");
                    else
                        bnw::cout << status;
                    bnw::cout << std::endl;
                }
            }
        }

        HeadlessGame game(ggs, mapPath, ais, lua_path ? RTTRCONFIG.ExpandPath(*lua_path) : bfs::path{});
        if(replay_path)
            game.RecordReplay(RTTRCONFIG.ExpandPath(*replay_path), random_init);

        const auto buildLocation = options["beowulf-buildlocation"].as<std::string>();
        const auto economy = options["beowulf-economy"].as<std::string>();
        const auto expansionGuard = options["beowulf-expansion-guard"].as<std::string>();
        const auto supplyGuard = options["beowulf-supply-guard"].as<std::string>();
        if((buildLocation != "model" && buildLocation != "rule") || (economy != "on" && economy != "off")
           || (expansionGuard != "on" && expansionGuard != "off") || (supplyGuard != "on" && supplyGuard != "off"))
        {
            bnw::cerr << "Invalid --beowulf-buildlocation, --beowulf-economy, --beowulf-expansion-guard or "
                         "--beowulf-supply-guard value"
                      << std::endl;
            return 1;
        }
        for(unsigned playerId = 0; playerId < ais.size(); ++playerId)
        {
            if(auto* beowulfAI = dynamic_cast<beowulf::Beowulf*>(&game.GetAIPlayer(playerId)))
            {
                beowulfAI->SetExplorationTemperature(options["beowulf-temperature"].as<float>());
                beowulfAI->SetBuildOrderDecisionInterval(options["beowulf-decision-interval"].as<unsigned>());
                beowulfAI->SetUseBuildLocationModel(buildLocation == "model");
                beowulfAI->SetEconomyManagementEnabled(economy == "on");
                beowulfAI->SetExpansionGuardEnabled(expansionGuard == "on");
                beowulfAI->SetSupplyGuardEnabled(supplyGuard == "on");
                if(options.count("beowulf-buildorder-model")
                   && !beowulfAI->LoadBuildOrderModel(
                     RTTRCONFIG.ExpandPath(options["beowulf-buildorder-model"].as<std::string>())))
                {
                    bnw::cerr << "Could not load the build order model" << std::endl;
                    return 1;
                }
                if(options.count("beowulf-buildlocation-model")
                   && !beowulfAI->LoadBuildLocationModel(
                     RTTRCONFIG.ExpandPath(options["beowulf-buildlocation-model"].as<std::string>())))
                {
                    bnw::cerr << "Could not load the build location model" << std::endl;
                    return 1;
                }
            }
        }
        // Hybrid experiment "what = AIJH, where = model": AIJH's spot is replaced by the BuildLocation
        // model's best candidate for the same type (see beowulf::ModelPlacement).
        std::vector<std::pair<unsigned, std::unique_ptr<beowulf::ModelPlacement>>> aijhPlacements;
        {
            const bfs::path modelPath =
              options.count("aijh-buildlocation-model") ?
                RTTRCONFIG.ExpandPath(options["aijh-buildlocation-model"].as<std::string>()) :
                beowulf::Beowulf::GetDefaultBuildLocationModelPath();
            for(unsigned playerId = 0; playerId < ais.size(); ++playerId)
            {
                auto* aijh = dynamic_cast<AIJH::AIPlayerJH*>(&game.GetAIPlayer(playerId));
                if(!aijh || !aijhUsesModelPlacement[playerId])
                    continue;
                game.SetResultAIName(playerId, aijhUsesModelBuildOrder[playerId] ? "aijh+bomodel+blmodel" : "aijh+blmodel");
                auto placement = std::make_unique<beowulf::ModelPlacement>();
                if(!placement->Load(modelPath))
                {
                    bnw::cerr << "Could not load the build location model " << modelPath << std::endl;
                    return 1;
                }
                // AIFactory always constructs the AIs with the game's concrete GameWorld.
                const auto& world = static_cast<const GameWorld&>(aijh->GetWorld());
                beowulf::ModelPlacement* placementPtr = placement.get();
                const auto aiPlayerId = static_cast<unsigned char>(playerId);
                aijh->SetPositionOverride([placementPtr, &world, aiPlayerId](BuildingType type, const MapPoint&) {
                    return placementPtr->Select(world, aiPlayerId, type);
                });
                aijhPlacements.emplace_back(playerId, std::move(placement));
            }
        }
        // Hybrid experiment "what = model, where = AIJH": the BuildOrder model's decisions become build
        // tokens; AIJH only wants (and only picks military types of) what it holds a token for, and
        // places them with its own position search.
        std::vector<std::pair<unsigned, std::unique_ptr<beowulf::ModelBuildOrder>>> aijhBuildOrders;
        {
            const bfs::path modelPath =
              options.count("aijh-buildorder-model") ?
                RTTRCONFIG.ExpandPath(options["aijh-buildorder-model"].as<std::string>()) :
                beowulf::Beowulf::GetDefaultBuildOrderModelPath();
            for(unsigned playerId = 0; playerId < ais.size(); ++playerId)
            {
                auto* aijh = dynamic_cast<AIJH::AIPlayerJH*>(&game.GetAIPlayer(playerId));
                if(!aijh || !aijhUsesModelBuildOrder[playerId])
                    continue;
                game.SetResultAIName(playerId, aijhUsesModelPlacement[playerId] ? "aijh+bomodel+blmodel" : "aijh+bomodel");
                auto buildOrder = std::make_unique<beowulf::ModelBuildOrder>();
                if(!buildOrder->Load(modelPath))
                {
                    bnw::cerr << "Could not load the build order model " << modelPath << std::endl;
                    return 1;
                }
                beowulf::ModelBuildOrder* bo = buildOrder.get();
                aijh->GetConstruction().SetBuildOrderOverride(
                  {[bo](BuildingType type) { return bo->HasToken(type); }, [bo]() { return bo->MilitaryToken(); },
                   [bo](BuildingType type) { bo->Spend(type); }});
                const auto& world = static_cast<const GameWorld&>(aijh->GetWorld());
                const auto aiPlayerId = static_cast<unsigned char>(playerId);
                aijh->SetGFCallback([bo, aijh, &world, aiPlayerId](unsigned gf) {
                    for(const BuildingType type : bo->Update(world, aiPlayerId, gf))
                    {
                        // Queue jobs like AIJH's own planner would: military sites at a random military
                        // building (or a storehouse), resource gatherers and storehouses also around military
                        // buildings (a storehouse is never placed within 15 of another one), everything
                        // else around the warehouses.
                        const AIInterface& aii = aijh->GetInterface();
                        if(BuildingProperties::IsMilitary(type))
                        {
                            if(!aii.GetMilitaryBuildings().empty())
                                aijh->AddMilitaryBuildJob(AI::randomElement(aii.GetMilitaryBuildings())->GetPos());
                            else if(!aii.GetStorehouses().empty())
                                aijh->AddMilitaryBuildJob(aii.GetStorehouses().front()->GetPos());
                            continue;
                        }
                        if(type != BuildingType::Storehouse)
                            aijh->AddBuildJobAroundEveryWarehouse(type);
                        if(IsAIJHResourceGatherer(type) || type == BuildingType::Storehouse)
                            aijh->AddBuildJobAroundEveryMilBld(type);
                    }
                });
                aijhBuildOrders.emplace_back(playerId, std::move(buildOrder));
            }
        }

        game.SetStatsInterval(options["stats-interval"].as<unsigned>());

        const unsigned maxGF = options["maxGF"].as<unsigned>();
        game.Run(maxGF);
        for(const auto& [playerId, placement] : aijhPlacements)
        {
            bnw::cout << "AIJH player " << playerId << " model placement: " << placement->NumSelected()
                      << " spots chosen by the model, " << placement->NumFallbacks() << " without a model spot (not built)" << std::endl;
            for(const auto type : helpers::enumRange<BuildingType>())
            {
                const auto& c = placement->PerType()[type];
                if(c.selected + c.noCandidates + c.notScored + c.allPending)
                    bnw::cout << "  " << BUILDING_NAMES[type] << ": model " << c.selected << ", no candidate "
                              << c.noCandidates << ", not scored " << c.notScored << ", all pending "
                              << c.allPending << std::endl;
            }
        }
        for(const auto& [playerId, buildOrder] : aijhBuildOrders)
        {
            bnw::cout << "AIJH player " << playerId << " model build order (tokens granted / spent):";
            for(const auto type : helpers::enumRange<BuildingType>())
            {
                if(buildOrder->Granted()[type])
                    bnw::cout << " " << BUILDING_NAMES[type] << " " << buildOrder->Granted()[type] << "/"
                              << buildOrder->Spent()[type] << ",";
            }
            bnw::cout << std::endl;
        }
        if(result_json_path)
            game.WriteResultJson(RTTRCONFIG.ExpandPath(*result_json_path), maxGF);
        if(options["ascii-map"].as<bool>())
            game.PrintAsciiMap();
        game.Close();
        if(savegame_path)
            game.SaveGame(RTTRCONFIG.ExpandPath(*savegame_path));
    } catch(const std::exception& e)
    {
        bnw::cerr << e.what() << std::endl;
        return 1;
    }

    return 0;
}
