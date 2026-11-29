// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/BuildLocationModel.h"
#include "ai/beowulf/Observation.h"

#include <boost/filesystem/operations.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/test/unit_test.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace {

void writeU32(boost::nowide::ofstream& os, uint32_t v)
{
    // Little-endian, matching the exporter and BuildLocationModel::Load.
    const std::array<char, 4> bytes = {static_cast<char>(v & 0xFF), static_cast<char>((v >> 8) & 0xFF),
                                       static_cast<char>((v >> 16) & 0xFF), static_cast<char>((v >> 24) & 0xFF)};
    os.write(bytes.data(), bytes.size());
}

void writeFloats(boost::nowide::ofstream& os, const std::vector<float>& v)
{
    os.write(reinterpret_cast<const char*>(v.data()), static_cast<std::streamsize>(v.size() * sizeof(float)));
}

// Writes a tiny 2-layer model:
//   layer0: in=2 out=2, W=[[1,0],[0,1]] b=[0,-10], ReLU
//   layer1: in=2 out=1, W=[[1,1]]      b=[0]
// so score([g,c]) = g + max(0, c - 10)   (with g > 0 in the test)
boost::filesystem::path writeTinyModel()
{
    const boost::filesystem::path file =
      boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("bwlf-%%%%-%%%%.bin");
    boost::nowide::ofstream os(file.string(), std::ios::binary);
    os.write("BWLF", 4);
    writeU32(os, 1); // version
    writeU32(os, 0); // flags (no embedding)
    writeU32(os, 1); // global_dim
    writeU32(os, 1); // candidate_dim
    writeU32(os, 0); // embed_dim
    writeU32(os, 0); // num_building_types
    writeU32(os, 2); // num_layers
    writeU32(os, 2);
    writeU32(os, 2); // layer0 in,out
    writeU32(os, 2);
    writeU32(os, 1);                          // layer1 in,out
    writeFloats(os, {1.f, 0.f, 0.f, 1.f});    // layer0 W [out,in]
    writeFloats(os, {0.f, -10.f});            // layer0 b
    writeFloats(os, {1.f, 1.f});              // layer1 W
    writeFloats(os, {0.f});                   // layer1 b
    return file;
}

} // namespace

BOOST_AUTO_TEST_SUITE(BeowulfBuildLocationModel)

BOOST_AUTO_TEST_CASE(LoadAndForward)
{
    const boost::filesystem::path file = writeTinyModel();

    beowulf::BuildLocationModel model;
    BOOST_TEST_REQUIRE(model.load(file));
    BOOST_TEST(model.isLoaded());
    BOOST_TEST(model.getGlobalDim() == 1u);
    BOOST_TEST(model.getCandidateDim() == 1u);
    BOOST_TEST(!model.usesBuildingEmbedding());

    beowulf::Observation obs;
    obs.global = {1.f};
    obs.candidates = {5.f, 20.f}; // two candidates, 1 feature each
    obs.numCandidates = 2;
    obs.candidateFeatureDim = 1;

    const std::vector<float> scores = model.score(obs, BuildingType::Woodcutter);
    BOOST_TEST_REQUIRE(scores.size() == 2u);
    BOOST_TEST(scores[0] == 1.f);  // 1 + max(0, 5 - 10)  = 1
    BOOST_TEST(scores[1] == 11.f); // 1 + max(0, 20 - 10) = 11

    BOOST_TEST(model.selectCandidate(obs, BuildingType::Woodcutter) == 1);

    const std::vector<MapPoint> pts = {MapPoint(3, 4), MapPoint(7, 8)};
    BOOST_TEST((model.selectBuildLocation(obs, BuildingType::Woodcutter, pts) == MapPoint(7, 8)));

    boost::filesystem::remove(file);
}

BOOST_AUTO_TEST_CASE(RejectsMismatchedObservation)
{
    const boost::filesystem::path file = writeTinyModel();
    beowulf::BuildLocationModel model;
    BOOST_TEST_REQUIRE(model.load(file));

    beowulf::Observation obs;
    obs.global = {1.f, 2.f}; // wrong global dim
    obs.candidates = {5.f};
    obs.numCandidates = 1;
    obs.candidateFeatureDim = 1;

    BOOST_TEST(model.score(obs, BuildingType::Woodcutter).empty());
    BOOST_TEST(model.selectCandidate(obs, BuildingType::Woodcutter) == -1);

    boost::filesystem::remove(file);
}

BOOST_AUTO_TEST_CASE(FailsOnMissingFile)
{
    beowulf::BuildLocationModel model;
    BOOST_TEST(!model.load(boost::filesystem::temp_directory_path() / "does-not-exist-bwlf.bin"));
    BOOST_TEST(!model.isLoaded());
}

BOOST_AUTO_TEST_SUITE_END()
