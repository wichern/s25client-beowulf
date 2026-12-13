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
#include "ai/beowulf/Beowulf.h"
#include "ai/beowulf/ModelBuildOrder.h"
#include "ai/random.h"
#include "files.h"
#include "helpers/EnumRange.h"
#include "random/Random.h"
#include "gameData/BuildingConsts.h"
#include "s25util/StringConversion.h"
#include "s25util/System.h"
#include "s25util/strAlgos.h"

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
        ("ai", po::value<std::vector<std::string>>()->required(),"AI player(s) to add (aijh | beowulf | dummy)")
        ("objective", po::value<std::string>()->default_value("domination"),"domination(default) | conquer")
        ("wares", po::value<std::string>()->default_value("normal"),"Starting wares: vlow | low | normal (default) | alot")
        ("settings", po::value(&settings_path),"INI file with an [addons] section to configure addon settings (optional)")
        ("replay", po::value(&replay_path),"Filename to write replay to (optional)")
        ("save", po::value(&savegame_path),"Filename to write savegame to (optional)")
        ("result-json", po::value(&result_json_path),"Filename to write a JSON game result (winner, per-player statistics) to (optional)")
        ("trace-brewing", po::bool_switch(),"Trace brewery lifecycle, ingredient supplies and beer delivery")
        ("trace-recruitment", po::bool_switch(),"Trace recruits and military equipment in warehouses")
        ("trace-armories", po::bool_switch(),"Include armory lifecycle events in --result-json")
        ("trace-military-defense", po::value<unsigned>()->default_value(0), "Trace military defense through this game frame (0 = off)")
        ("trace-building-removal", po::bool_switch(),"Trace mine and iron smelter removals and their military or demolition triggers")
        ("beowulf-early-well", po::bool_switch(),"Give the first well an early construction permit")
        ("beowulf-mine-food", po::bool_switch(),"Prioritize hungry coal and iron mines and supplement food production")
        ("beowulf-mine-replacement", po::bool_switch(),"Replace lost mines and smelters up to their earlier operating count")
        ("beowulf-early-brewery", po::bool_switch(),"Give the first brewery an early construction permit when a farm is planned")
        ("beowulf-protected-mine-sites", po::bool_switch(),"Prefer nearby protected coal and iron mine sites")
        ("beowulf-prioritize-mine-guards", po::bool_switch(),"Assign available soldiers to frontier mine guards first")
        ("trace-supply-producers", po::bool_switch(),"Include coal mines, iron mines and smelters in the diagnostic JSON")
        ("trace-armory-causes", po::bool_switch(),"Include armory job decisions and iron logistics in --result-json")
        ("lua", po::value(&lua_path),"Lua script to execute during the game (optional)")
        ("random_init", po::value(&random_init),"Seed value for the random number generator (optional)")
        ("random_ai_init", po::value(&random_ai_init),"Seed value for the AI random number generator (optional)")
        ("maxGF", po::value<unsigned>()->default_value(std::numeric_limits<unsigned>::max()),"Maximum number of game frames to run (optional)")
        ("ascii-map", po::bool_switch()->default_value(false), "Print the final game state as an ASCII map (optional)")
        ("stats-interval", po::value<unsigned>()->default_value(0),"Record the economy metrics of all players every N GF into the result JSON (0 = off)")
        ("beowulf-temperature", po::value<float>()->default_value(0.f),"Beowulf: sample the building type from softmax(scores / T) (0 = best, default)")
        ("beowulf-decision-interval", po::value<unsigned>()->default_value(0),"Beowulf: GFs between BuildOrder decisions (0 = default the bundled models were trained with)")
        ("beowulf-buildorder", po::value<std::string>()->default_value("model"),"Beowulf: what to build: model (default) | aijh (AIJH's rules; ablation)")
        ("beowulf-buildlocation", po::value<std::string>()->default_value("model"),"Beowulf: where to build: model (default) | aijh (AIJH's spot; ablation)")
        ("beowulf-token-cooldown", po::value<unsigned>()->default_value(beowulf::ModelBuildOrder::DefaultExpiredTokenCooldownGf),"Beowulf: GFs a building type is masked after one of its build tokens expired unused (0 = off)")
        ("beowulf-feasibility-check", po::value<std::string>()->default_value("off"),"Beowulf: check with AIJH's position search that a type is placeable before granting its token: on | off (default)")
        ("beowulf-nocandidate-fallback", po::value<std::string>()->default_value("off"),"Beowulf: use AIJH's spot when the location model has no candidate: on | off (default)")
        ("beowulf-buildlocation-scope", po::value<std::string>()->default_value("all"),"Beowulf: buildings the location model places, the others use AIJH's spot: all (default) | military | economy (diagnostics)")
        ("beowulf-expansion-guard", po::value<std::string>()->default_value("off"),"Beowulf: rule-based ExpansionGuard (cheap military building first): on | off (default)")
        ("beowulf-reserve-armory-site", po::bool_switch(),"Set aside an early site for the first armory")
        ("beowulf-armory-road-check", po::bool_switch(),"Check a route to the storage network before placing an armory")
        ("beowulf-armory-site-check", po::bool_switch(),"Beowulf: check for a feasible armory site before granting a build token")
        ("beowulf-tool-reserve", po::bool_switch(),"Beowulf: make tools on demand and maintain one spare axe, saw, pickaxe and crucible")
        ("beowulf-tool-demand", po::bool_switch(),"Beowulf: make tools for uncovered jobs and explicit orders")
        ("trace-tools", po::bool_switch(),"Include tool production starts and uncovered jobs in --result-json")
        ("beowulf-iron-demand", po::bool_switch(),"Beowulf: allocate iron using local and incoming stock rather than rotating priority")
        ("beowulf-unified-construction", po::bool_switch(),"Beowulf: use one policy for waiting and all construction orders")
        ("beowulf-supply-guard", po::value<std::string>()->default_value("off"),"Beowulf: rule-based SupplyGuard (minimum food/iron/weapons/beer/coin chain): on | off (default)")
        ("beowulf-warehouse-attack-check", po::value<std::string>()->default_value("on"),"Beowulf: attack an occupied HQ/harbor/storehouse only with more soldier strength than its defenders: on (default) | off")
        ("beowulf-max-open-sites", po::value<unsigned>()->default_value(0),"Beowulf: no new building site while this many own sites are open (0 = off, default)")
        ("beowulf-open-sites-exempt-military", po::value<std::string>()->default_value("off"),"Beowulf: --beowulf-max-open-sites doesn't limit military sites: on | off (default)")
        ("beowulf-boards-per-extra-site", po::value<unsigned>()->default_value(0),"Beowulf: every this many boards in storage raise --beowulf-max-open-sites by one (0 = off, default)")
        ("beowulf-military-site-rule", po::value<std::string>()->default_value("off"),"Beowulf: no new military site while military sites >= military buildings + 3 (AIJH's rule): on | off (default)")
        ("beowulf-usable-land-gain", po::value<std::string>()->default_value("off"),"Beowulf: location feature military_land_gain counts only usable land, no water: on | off (default; current models are trained with water counted)")
        ("beowulf-early-military-mask", po::value<std::string>()->default_value("on"),"Beowulf: no watchtower/fortress before the first military building (with a supply model or the ExpansionGuard): on (default) | off")
        ("beowulf-buildorder-model", po::value<std::string>(),"Beowulf: build order model (.bin) instead of the bundled one (optional)")
        ("beowulf-buildlocation-model", po::value<std::string>(),"Beowulf: build location model (.bin) instead of the bundled one (optional)")
        ("beowulf-attack-model", po::value<std::string>(),"Beowulf: learned attack decision model (.bin); default: AIJH's attack rule")
        ("beowulf-supply-model", po::value<std::string>(),"Beowulf: learned supply decision model (.bin) instead of the bundled one, or off (no supply decisions, as before it was bundled)")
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
            bnw::cout << rttr::version::getTitle() << " v" << rttr::version::getVersion() << "-"
                      << rttr::version::getRevision() << std::endl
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

        RTTRCONFIG.init();
        RANDOM.init(random_init);
        AI::getRandomGenerator().seed(random_ai_init);

        const bfs::path mapPath = RTTRCONFIG.expandPath(options["map"].as<std::string>());
        const std::vector<AI::Info> ais = parseAIOptions(options["ai"].as<std::vector<std::string>>());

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
            loadAddonsFromIni(ggs, RTTRCONFIG.expandPath(*settings_path));

            bnw::cout << "settings: " << RTTRCONFIG.expandPath(*settings_path) << std::endl;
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

        HeadlessGame game(ggs, mapPath, ais, lua_path ? RTTRCONFIG.expandPath(*lua_path) : bfs::path{});
        if(replay_path)
            game.recordReplay(RTTRCONFIG.expandPath(*replay_path), random_init);

        const auto buildOrder = options["beowulf-buildorder"].as<std::string>();
        const auto buildLocation = options["beowulf-buildlocation"].as<std::string>();
        const auto expansionGuard = options["beowulf-expansion-guard"].as<std::string>();
        if(options["beowulf-unified-construction"].as<bool>()
           && options["beowulf-buildorder"].as<std::string>() == "aijh")
        {
            bnw::cerr << "Unified construction requires --beowulf-buildorder model" << std::endl;
            return 1;
        }
        const auto supplyGuard = options["beowulf-supply-guard"].as<std::string>();
        const auto earlyMilitaryMask = options["beowulf-early-military-mask"].as<std::string>();
        const auto warehouseAttackCheck = options["beowulf-warehouse-attack-check"].as<std::string>();
        const auto usableLandGain = options["beowulf-usable-land-gain"].as<std::string>();
        const auto militarySiteRule = options["beowulf-military-site-rule"].as<std::string>();
        if((buildOrder != "model" && buildOrder != "aijh") || (buildLocation != "model" && buildLocation != "aijh")
           || (expansionGuard != "on" && expansionGuard != "off") || (supplyGuard != "on" && supplyGuard != "off")
           || (earlyMilitaryMask != "on" && earlyMilitaryMask != "off")
           || (warehouseAttackCheck != "on" && warehouseAttackCheck != "off")
           || (usableLandGain != "on" && usableLandGain != "off")
           || (militarySiteRule != "on" && militarySiteRule != "off"))
        {
            bnw::cerr << "Invalid --beowulf-buildorder, --beowulf-buildlocation, --beowulf-expansion-guard, "
                         "--beowulf-supply-guard, --beowulf-early-military-mask, --beowulf-warehouse-attack-check, "
                         "--beowulf-usable-land-gain or --beowulf-military-site-rule value"
                      << std::endl;
            return 1;
        }
        for(unsigned playerId = 0; playerId < ais.size(); ++playerId)
        {
            if(auto* beowulfAI = dynamic_cast<beowulf::Beowulf*>(&game.getAIPlayer(playerId)))
            {
                beowulfAI->setExplorationTemperature(options["beowulf-temperature"].as<float>());
                beowulfAI->setBuildOrderDecisionInterval(options["beowulf-decision-interval"].as<unsigned>());
                beowulfAI->setExpiredTokenCooldown(options["beowulf-token-cooldown"].as<unsigned>());
                beowulfAI->setFeasibilityCheck(options["beowulf-feasibility-check"].as<std::string>() == "on");
                beowulfAI->setArmorySiteCheck(options["beowulf-armory-site-check"].as<bool>());
                beowulfAI->setArmoryPlacementExperiments(options["beowulf-reserve-armory-site"].as<bool>(),
                                                         options["beowulf-armory-road-check"].as<bool>());
                game.setIronDemandAllocation(playerId, options["beowulf-iron-demand"].as<bool>());
                beowulfAI->setPreferProtectedMineSites(options["beowulf-protected-mine-sites"].as<bool>());
                beowulfAI->setEarlyBrewing(options["beowulf-early-well"].as<bool>(),
                                           options["beowulf-early-brewery"].as<bool>());
                const bool mineFood = options["beowulf-mine-food"].as<bool>();
                game.setMineFoodPriorityFromGf(playerId, mineFood ? beowulf::Beowulf::MineSupplyStartGf : 0);
                beowulfAI->setMineSupplyExperiments(mineFood, options["beowulf-mine-replacement"].as<bool>());
                game.setPrioritizeMineGuards(playerId, options["beowulf-prioritize-mine-guards"].as<bool>());
                const bool toolReserve = options["beowulf-tool-reserve"].as<bool>();
                game.setDemandToolProduction(playerId, toolReserve || options["beowulf-tool-demand"].as<bool>(),
                                             toolReserve);
                beowulfAI->setNoCandidateFallback(options["beowulf-nocandidate-fallback"].as<std::string>() == "on");
                beowulfAI->setUseBuildOrderModel(buildOrder == "model");
                beowulfAI->setUseBuildLocationModel(buildLocation == "model");
                const auto scope = options["beowulf-buildlocation-scope"].as<std::string>();
                if(scope != "all" && scope != "military" && scope != "economy")
                {
                    bnw::cerr << "Invalid --beowulf-buildlocation-scope value" << std::endl;
                    return 1;
                }
                beowulfAI->setBuildLocationScope(scope == "military" ?
                                                   beowulf::Beowulf::PlacementScope::Military :
                                                   scope == "economy" ? beowulf::Beowulf::PlacementScope::Economy :
                                                                        beowulf::Beowulf::PlacementScope::All);
                beowulfAI->setExpansionGuardEnabled(expansionGuard == "on");
                beowulfAI->setSupplyGuardEnabled(supplyGuard == "on");
                beowulfAI->setEarlyMilitaryMask(earlyMilitaryMask == "on");
                beowulfAI->setWarehouseAttackCheck(warehouseAttackCheck == "on");
                beowulfAI->setUsableLandGain(usableLandGain == "on");
                beowulfAI->setSiteBudget(options["beowulf-max-open-sites"].as<unsigned>(), militarySiteRule == "on",
                                         options["beowulf-open-sites-exempt-military"].as<std::string>() == "on",
                                         options["beowulf-boards-per-extra-site"].as<unsigned>());
                if(options.count("beowulf-buildorder-model")
                   && !beowulfAI->loadBuildOrderModel(
                     RTTRCONFIG.expandPath(options["beowulf-buildorder-model"].as<std::string>())))
                {
                    bnw::cerr << "Could not load the build order model" << std::endl;
                    return 1;
                }
                if(!beowulfAI->setUnifiedConstruction(options["beowulf-unified-construction"].as<bool>()))
                {
                    bnw::cerr << "Unified construction requires a BuildOrder model with a wait action" << std::endl;
                    return 1;
                }
                if(options.count("beowulf-buildlocation-model")
                   && !beowulfAI->loadBuildLocationModel(
                     RTTRCONFIG.expandPath(options["beowulf-buildlocation-model"].as<std::string>())))
                {
                    bnw::cerr << "Could not load the build location model" << std::endl;
                    return 1;
                }
                if(options.count("beowulf-supply-model") && options["beowulf-supply-model"].as<std::string>() == "off")
                    beowulfAI->unloadSupplyModel();
                else if(options.count("beowulf-supply-model")
                        && !beowulfAI->loadSupplyModel(
                          RTTRCONFIG.expandPath(options["beowulf-supply-model"].as<std::string>())))
                {
                    bnw::cerr << "Could not load the supply model" << std::endl;
                    return 1;
                }
                if(options.count("beowulf-attack-model")
                   && !beowulfAI->loadAttackModel(
                     RTTRCONFIG.expandPath(options["beowulf-attack-model"].as<std::string>())))
                {
                    bnw::cerr << "Could not load the attack model" << std::endl;
                    return 1;
                }
            }
        }
        game.setStatsInterval(options["stats-interval"].as<unsigned>());
        game.traceMilitaryDefense(options["trace-military-defense"].as<unsigned>());
        if(options["trace-brewing"].as<bool>())
            game.traceBrewing();
        if(options["trace-recruitment"].as<bool>())
            game.traceRecruitment();
        if(options["trace-building-removal"].as<bool>())
            game.traceBuildingRemoval();
        if(options["trace-supply-producers"].as<bool>())
            game.traceSupplyProducers();
        if(options["trace-tools"].as<bool>())
            game.traceTools();
        if(options["trace-armory-causes"].as<bool>())
            game.traceArmoryCauses();
        else if(options["trace-armories"].as<bool>())
            game.traceArmories();

        const unsigned maxGF = options["maxGF"].as<unsigned>();
        game.run(maxGF);
        const auto printTiming = [](const std::string& label, const HeadlessGame::FrameTiming& t) {
            bnw::cout << "  TIMING " << label << ": total " << static_cast<unsigned>(t.totalMs) << " ms, mean "
                      << (t.frames ? t.totalMs / t.frames : 0.) << " ms/GF, max " << t.maxMs
                      << " ms, GFs > 1/5/20 ms: " << t.over1ms << "/" << t.over5ms << "/" << t.over20ms << std::endl;
        };
        for(unsigned playerId = 0; playerId < ais.size(); ++playerId)
            printTiming("player " + std::to_string(playerId) + " ("
                          + options["ai"].as<std::vector<std::string>>().at(playerId) + ")",
                        game.getAITiming(playerId));
        printTiming("game logic", game.getGameTiming());
        for(unsigned playerId = 0; playerId < ais.size(); ++playerId)
        {
            const auto* beowulfAI = dynamic_cast<const beowulf::Beowulf*>(&game.getAIPlayer(playerId));
            if(!beowulfAI)
                continue;
            if(beowulfAI->usesBuildOrderModel())
            {
                const auto& bo = beowulfAI->getBuildOrder();
                bnw::cout << "Beowulf player " << playerId << " build tokens (granted/spent):";
                for(const auto type : helpers::enumRange<BuildingType>())
                {
                    if(bo.granted()[type])
                        bnw::cout << " " << BUILDING_NAMES[type] << " " << bo.granted()[type] << "/" << bo.spent()[type]
                                  << (bo.refunded()[type] ? " (refunded " + std::to_string(bo.refunded()[type]) + ")" :
                                                            "")
                                  << ",";
                }
                bnw::cout << std::endl;
            }
            if(beowulfAI->usesBuildLocationModel())
            {
                const auto& pl = beowulfAI->getPlacement();
                bnw::cout << "Beowulf player " << playerId << " placements: " << pl.numSelected() << " by the model, "
                          << pl.numFallbacks() << " without a model spot (not built)" << std::endl;
                // Per type: tokens granted / spent and what happened to AIJH's feasible spots.
                const auto& bo = beowulfAI->getBuildOrder();
                for(const auto type : helpers::enumRange<BuildingType>())
                {
                    const auto& c = pl.perType()[type];
                    if(bo.granted()[type] || c.selected + c.noCandidates + c.notScored + c.allPending)
                        bnw::cout << "  TYPESTAT " << BUILDING_NAMES[type] << " granted " << bo.granted()[type]
                                  << " spent " << bo.spent()[type] << " expired " << bo.expired()[type]
                                  << " infeasible " << bo.infeasible()[type] << " aijh_spots "
                                  << (c.selected + c.noCandidates + c.notScored + c.allPending) << " model_spot "
                                  << c.selected << " no_candidate " << c.noCandidates << std::endl;
                }
            }
        }
        if(result_json_path)
            game.writeResultJson(RTTRCONFIG.expandPath(*result_json_path), maxGF);
        if(options["ascii-map"].as<bool>())
            game.printAsciiMap();
        game.close();
        if(savegame_path)
            game.saveGame(RTTRCONFIG.expandPath(*savegame_path));
    } catch(const std::exception& e)
    {
        bnw::cerr << e.what() << std::endl;
        return 1;
    }

    return 0;
}
