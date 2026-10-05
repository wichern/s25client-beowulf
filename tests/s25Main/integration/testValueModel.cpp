// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/ValueModel.h"

#include <boost/filesystem/operations.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/test/unit_test.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace {

void writeU32(boost::nowide::ofstream& os, uint32_t v)
{
    const std::array<char, 4> bytes = {static_cast<char>(v & 0xFF), static_cast<char>((v >> 8) & 0xFF),
                                       static_cast<char>((v >> 16) & 0xFF), static_cast<char>((v >> 24) & 0xFF)};
    os.write(bytes.data(), bytes.size());
}

void writeFloats(boost::nowide::ofstream& os, const std::vector<float>& v)
{
    os.write(reinterpret_cast<const char*>(v.data()), static_cast<std::streamsize>(v.size() * sizeof(float)));
}

// Writes a tiny 2-layer value model with global_dim=2, context_dim=ValueModel::GetContextDim():
// layer0: in=G+C out=2, W row0 picks g0 and the chosen context slot (so cur0 = g0 + context_flag), row1 picks g1
// layer1: in=2 out=1, W = [1,0], so output = cur0
// Thus output = g0 + (context_flag ? 1 : 0)
boost::filesystem::path writeTinyModel()
{
    const unsigned ctx = beowulf::ValueModel::GetContextDim();
    const boost::filesystem::path file =
      boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("bwvl-%%%%-%%%%.bin");
    boost::nowide::ofstream os(file.string(), std::ios::binary);
    os.write("BWVL", 4);
    writeU32(os, 1);   // version
    writeU32(os, 2);   // global_dim
    writeU32(os, ctx); // context_dim
    writeU32(os, 2);   // num_layers

    // layer dims
    writeU32(os, 2 + ctx);
    writeU32(os, 2); // layer0 in,out
    writeU32(os, 2);
    writeU32(os, 1); // layer1 in,out

    // layer0 weights [out=2, in=2+ctx]
    std::vector<float> w0(2 * (2 + ctx), 0.f);
    // row0: pick g0 (input 0) and a test context slot -> will add 1 when that context active
    const unsigned testTypeOrdinal = std::min<unsigned>(3u, ctx > 1 ? ctx - 2u : 0u);
    const unsigned testCtxIndex = 1 + testTypeOrdinal; // within [1..ctx-1]
    w0[0 * (2 + ctx) + 0] = 1.f;                       // g0
    w0[0 * (2 + ctx) + 1 + testCtxIndex - 1] = 1.f;    // careful index into inputs: inputs are [g0,g1,ctx0,ctx1,...]
    // However above indexing is wrong: inputs are g0,g1,ctx0..ctxN-1 -> ctx0 corresponds to input index 2
    // We'll correct below by building directly.
    // rebuild w0 properly
    std::fill(w0.begin(), w0.end(), 0.f);
    w0[0 * (2 + ctx) + 0] = 1.f;                     // g0 at input 0
    const unsigned ctxInputIndex = 2 + testCtxIndex; // input offset: g0,g1 then ctx[0..]
    if(ctxInputIndex < 2 + ctx)
        w0[0 * (2 + ctx) + ctxInputIndex] = 1.f;
    // row1: pick g1
    w0[1 * (2 + ctx) + 1] = 1.f;
    writeFloats(os, w0);
    // layer0 bias
    writeFloats(os, std::vector<float>{0.f, 0.f});

    // layer1 weights [out=1, in=2]
    writeFloats(os, std::vector<float>{1.f, 0.f});
    writeFloats(os, std::vector<float>{0.f});

    return file;
}

} // namespace

BOOST_AUTO_TEST_SUITE(BeowulfValueModel)

BOOST_AUTO_TEST_CASE(LoadAndForward)
{
    const boost::filesystem::path file = writeTinyModel();

    beowulf::ValueModel model;
    BOOST_TEST_REQUIRE(model.Load(file));
    BOOST_TEST(model.IsLoaded());
    BOOST_TEST(model.GetGlobalDim() == 2u);

    std::vector<float> global = {2.f, 5.f};

    // no committed building: should output g0 (2)
    float v0 = model.Evaluate(global, -1);
    BOOST_TEST(v0 == 2.f);

    // committed building: choose ordinal used by the tiny model (same logic as writeTinyModel)
    const unsigned ctx = beowulf::ValueModel::GetContextDim();
    const unsigned testTypeOrdinal = std::min<unsigned>(3u, ctx > 1 ? ctx - 2u : 0u);
    float v1 = model.Evaluate(global, static_cast<int>(testTypeOrdinal));
    BOOST_TEST(v1 == 3.f); // g0 + 1 from the context one-hot

    boost::filesystem::remove(file);
}

BOOST_AUTO_TEST_CASE(RejectsMismatchedGlobalDim)
{
    const boost::filesystem::path file = writeTinyModel();
    beowulf::ValueModel model;
    BOOST_TEST_REQUIRE(model.Load(file));

    std::vector<float> badGlobal = {1.f};
    BOOST_TEST(model.Evaluate(badGlobal, -1) == 0.f);

    boost::filesystem::remove(file);
}

BOOST_AUTO_TEST_CASE(RejectsWrongContextDim)
{
    // write a file with context_dim = GetContextDim() + 1
    const unsigned badCtx = beowulf::ValueModel::GetContextDim() + 1;
    const boost::filesystem::path file =
      boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("bwvl-%%%%-%%%%.bin");
    boost::nowide::ofstream os(file.string(), std::ios::binary);
    os.write("BWVL", 4);
    writeU32(os, 1);
    writeU32(os, 2); // global
    writeU32(os, badCtx);
    writeU32(os, 1); // one layer
    writeU32(os, 2 + badCtx);
    writeU32(os, 1); // out != 1 will also be rejected but here we keep 1
    // write minimal weights/bias
    writeFloats(os, std::vector<float>((2 + badCtx) * 1, 0.f));
    writeFloats(os, std::vector<float>(1, 0.f));

    beowulf::ValueModel model;
    BOOST_TEST(!model.Load(file));
    boost::filesystem::remove(file);
}

BOOST_AUTO_TEST_CASE(RejectsNonScalarOutput)
{
    // last layer out_dim != 1
    const unsigned ctx = beowulf::ValueModel::GetContextDim();
    const boost::filesystem::path file =
      boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("bwvl-%%%%-%%%%.bin");
    boost::nowide::ofstream os(file.string(), std::ios::binary);
    os.write("BWVL", 4);
    writeU32(os, 1);
    writeU32(os, 2); // global
    writeU32(os, ctx);
    writeU32(os, 1); // one layer
    writeU32(os, 2 + ctx);
    writeU32(os, 2); // out != 1
    writeFloats(os, std::vector<float>((2 + ctx) * 2, 0.f));
    writeFloats(os, std::vector<float>(2, 0.f));

    beowulf::ValueModel model;
    BOOST_TEST(!model.Load(file));
    boost::filesystem::remove(file);
}

BOOST_AUTO_TEST_CASE(FailsOnMissingFile)
{
    beowulf::ValueModel model;
    BOOST_TEST(!model.Load(boost::filesystem::temp_directory_path() / "does-not-exist-bwvl.bin"));
    BOOST_TEST(!model.IsLoaded());
}

BOOST_AUTO_TEST_SUITE_END()
