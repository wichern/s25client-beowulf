// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/BuildOrderModel.h"
#include "ai/beowulf/Observation.h"

#include <boost/filesystem/operations.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/test/unit_test.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace {

void writeU32(boost::nowide::ofstream& os, uint32_t v)
{
    // Little-endian, matching the exporter and BuildOrderModel::Load.
    const std::array<char, 4> bytes = {static_cast<char>(v & 0xFF), static_cast<char>((v >> 8) & 0xFF),
                                       static_cast<char>((v >> 16) & 0xFF), static_cast<char>((v >> 24) & 0xFF)};
    os.write(bytes.data(), bytes.size());
}

void writeFloats(boost::nowide::ofstream& os, const std::vector<float>& v)
{
    os.write(reinterpret_cast<const char*>(v.data()), static_cast<std::streamsize>(v.size() * sizeof(float)));
}

// Writes a tiny 2-layer model with global_dim=2, num_building_types=3:
//   layer0: in=2 out=2, W=[[1,0],[0,1]] b=[0,0], ReLU
//   layer1: in=2 out=3, W=[[1,0],[0,1],[1,1]] b=[0,0,0]
// so scores([g0,g1]) = [g0, g1, g0+g1]
boost::filesystem::path writeTinyModel()
{
    const boost::filesystem::path file =
      boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("bwbo-%%%%-%%%%.bin");
    boost::nowide::ofstream os(file.string(), std::ios::binary);
    os.write("BWBO", 4);
    writeU32(os, 1); // version
    writeU32(os, 2); // global_dim
    writeU32(os, 3); // num_building_types
    writeU32(os, 2); // num_layers
    writeU32(os, 2);
    writeU32(os, 2); // layer0 in,out
    writeU32(os, 2);
    writeU32(os, 3); // layer1 in,out
    writeFloats(os, {1.f, 0.f, 0.f, 1.f}); // layer0 W [out,in]
    writeFloats(os, {0.f, 0.f});           // layer0 b
    writeFloats(os, {1.f, 0.f, 0.f, 1.f, 1.f, 1.f}); // layer1 W [out=3,in=2]
    writeFloats(os, {0.f, 0.f, 0.f});                 // layer1 b
    return file;
}

// Single-layer model with global_dim=2 and one output per BuildingType plus the noOp output:
// score(type 5) = g0, score(type 7) = g0 / 2, score(noOp) = g1, all others 0.
boost::filesystem::path writeNoOpModel()
{
    const unsigned numOut = beowulf::BuildOrderNoOpIndex + 1;
    const boost::filesystem::path file =
      boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("bwbo-%%%%-%%%%.bin");
    boost::nowide::ofstream os(file.string(), std::ios::binary);
    os.write("BWBO", 4);
    writeU32(os, 1);      // version
    writeU32(os, 2);      // global_dim
    writeU32(os, numOut); // num_building_types (incl. noOp)
    writeU32(os, 1);      // num_layers
    writeU32(os, 2);
    writeU32(os, numOut); // layer0 in,out
    std::vector<float> w(numOut * 2, -1.f);
    w[5 * 2 + 0] = 1.f;
    w[5 * 2 + 1] = 0.f;
    w[7 * 2 + 0] = 0.5f;
    w[7 * 2 + 1] = 0.f;
    w[beowulf::BuildOrderNoOpIndex * 2 + 0] = 0.f;
    w[beowulf::BuildOrderNoOpIndex * 2 + 1] = 1.f;
    writeFloats(os, w);
    writeFloats(os, std::vector<float>(numOut, 0.f));
    return file;
}

} // namespace

BOOST_AUTO_TEST_SUITE(BeowulfBuildOrderModel)

BOOST_AUTO_TEST_CASE(LoadAndForward)
{
    const boost::filesystem::path file = writeTinyModel();

    beowulf::BuildOrderModel model;
    BOOST_TEST_REQUIRE(model.Load(file));
    BOOST_TEST(model.isLoaded());
    BOOST_TEST(model.getGlobalDim() == 2u);
    BOOST_TEST(model.getNumBuildingTypes() == 3u);

    beowulf::Observation obs;
    obs.global = {2.f, 5.f};
    obs.numCandidates = 0;
    obs.candidateFeatureDim = 0;

    const std::vector<float> scores = model.score(obs);
    BOOST_TEST_REQUIRE(scores.size() == 3u);
    BOOST_TEST(scores[0] == 2.f);
    BOOST_TEST(scores[1] == 5.f);
    BOOST_TEST(scores[2] == 7.f);

    const std::vector<BuildingType> ranked = model.rankBuildingTypes(obs);
    BOOST_TEST_REQUIRE(ranked.size() == 3u);
    BOOST_TEST((ranked[0] == static_cast<BuildingType>(2))); // highest score (7)
    BOOST_TEST((ranked[1] == static_cast<BuildingType>(1))); // second (5)
    BOOST_TEST((ranked[2] == static_cast<BuildingType>(0))); // lowest (2)

    boost::filesystem::remove(file);
}

BOOST_AUTO_TEST_CASE(RejectsMismatchedObservation)
{
    const boost::filesystem::path file = writeTinyModel();
    beowulf::BuildOrderModel model;
    BOOST_TEST_REQUIRE(model.Load(file));

    beowulf::Observation obs;
    obs.global = {1.f}; // wrong global dim

    BOOST_TEST(model.score(obs).empty());
    BOOST_TEST(model.rankBuildingTypes(obs).empty());

    boost::filesystem::remove(file);
}

BOOST_AUTO_TEST_CASE(NoOpDeterminesBuildProbability)
{
    const boost::filesystem::path file = writeNoOpModel();
    beowulf::BuildOrderModel model;
    BOOST_TEST_REQUIRE(model.Load(file));
    BOOST_TEST(model.hasNoOp());

    beowulf::Observation obs;
    // noOp (10) dominates all types -> almost never build
    obs.global = {2.f, 10.f};
    std::vector<float> scores = model.score(obs);
    BOOST_TEST_REQUIRE(scores.size() == beowulf::BuildOrderNoOpIndex + 1);
    BOOST_TEST(model.buildProbability(scores) < 0.01f);

    // noOp (3) beats every single type except 5 (4), but not their sum: p(build) = 1 - p(noOp)
    obs.global = {4.f, 3.f};
    scores = model.score(obs);
    double sum = 0.;
    for(const float s : scores)
        sum += std::exp(s);
    BOOST_TEST(model.buildProbability(scores) == static_cast<float>(1. - std::exp(3.) / sum),
               boost::test_tools::tolerance(1e-5f));

    // Ranking contains all building types (never noOp), best first
    const std::vector<BuildingType> ranked = model.rankBuildingTypes(scores);
    BOOST_TEST_REQUIRE(ranked.size() == beowulf::BuildOrderNoOpIndex);
    BOOST_TEST((ranked[0] == static_cast<BuildingType>(5)));
    BOOST_TEST((ranked[1] == static_cast<BuildingType>(7)));

    boost::filesystem::remove(file);
}

BOOST_AUTO_TEST_CASE(BuildProbabilityWithoutNoOp)
{
    const boost::filesystem::path file = writeTinyModel();
    beowulf::BuildOrderModel model;
    BOOST_TEST_REQUIRE(model.Load(file));
    BOOST_TEST(!model.hasNoOp());
    BOOST_TEST(model.buildProbability({1.f, 2.f, 3.f}) == 1.f);
    BOOST_TEST(model.buildProbability({}) == 0.f);
    boost::filesystem::remove(file);
}

BOOST_AUTO_TEST_CASE(FailsOnMissingFile)
{
    beowulf::BuildOrderModel model;
    BOOST_TEST(!model.Load(boost::filesystem::temp_directory_path() / "does-not-exist-bwbo.bin"));
    BOOST_TEST(!model.isLoaded());
}

BOOST_AUTO_TEST_SUITE_END()
