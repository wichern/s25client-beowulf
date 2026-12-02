// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/BuildLocationModel.h"

#include "libendian/EndianIStreamAdapter.h"

#include <boost/nowide/fstream.hpp>

#include <algorithm>
#include <array>
#include <cstdint>

namespace beowulf {

namespace {
    constexpr std::array<char, 4> ModelMagic = {'B', 'W', 'L', 'F'};
    constexpr uint32_t MinModelVersion = 1;
    constexpr uint32_t ModelVersion = 2;
} // namespace

bool BuildLocationModel::load(const boost::filesystem::path& file)
{
    loaded_ = false;
    layers_.clear();
    embed_.clear();

    // Little-endian stream: integers are converted by libendian, float blobs are read raw
    // (all supported platforms are little-endian, matching the exporter's "<f4" layout).
    libendian::EndianIStreamAdapter<false, boost::nowide::ifstream> fs(file.string(), std::ios::binary);
    if(!fs)
        return false;

    std::array<char, 4> magic{};
    if(!fs.readRaw(magic.data(), magic.size()) || magic != ModelMagic)
        return false;

    uint32_t version = 0, featureVersion = static_cast<uint32_t>(FeatureVersion::V5);
    fs >> version;
    // Version 2 adds the observation layout (FeatureVersion) right after the version.
    if(version == 2)
        fs >> featureVersion;
    uint32_t flags = 0, gDim = 0, cDim = 0, eDim = 0, numBt = 0, numLayers = 0;
    fs >> flags >> gDim >> cDim >> eDim >> numBt >> numLayers;
    if(!fs || version < MinModelVersion || version > ModelVersion || !isSupportedFeatureVersion(featureVersion)
       || numLayers == 0)
        return false;
    featureVersion_ = static_cast<FeatureVersion>(featureVersion);

    useEmbed_ = (flags & 0x1u) != 0;
    globalDim_ = gDim;
    candidateDim_ = cDim;
    embedDim_ = eDim;
    numBuildingTypes_ = numBt;

    layers_.resize(numLayers);
    for(Layer& layer : layers_)
    {
        uint32_t inDim = 0, outDim = 0;
        fs >> inDim >> outDim;
        layer.inDim = inDim;
        layer.outDim = outDim;
    }
    if(!fs)
        return false;

    for(Layer& layer : layers_)
    {
        if(layer.inDim == 0 || layer.outDim == 0)
            return false;
        layer.weights.resize(static_cast<size_t>(layer.outDim) * layer.inDim);
        layer.bias.resize(layer.outDim);
        if(!fs.readRaw(layer.weights.data(), layer.weights.size()))
            return false;
        if(!fs.readRaw(layer.bias.data(), layer.bias.size()))
            return false;
    }

    if(useEmbed_)
    {
        embed_.resize(static_cast<size_t>(numBuildingTypes_) * embedDim_);
        if(!fs.readRaw(embed_.data(), embed_.size()))
            return false;
    }

    // Validate the architecture matches the expected input/output layout.
    const unsigned expectedIn = globalDim_ + candidateDim_ + (useEmbed_ ? embedDim_ : 0);
    if(layers_.front().inDim != expectedIn || layers_.back().outDim != 1)
        return false;
    for(size_t i = 1; i < layers_.size(); ++i)
    {
        if(layers_[i].inDim != layers_[i - 1].outDim)
            return false;
    }

    loaded_ = true;
    return true;
}

float BuildLocationModel::scoreCandidate(const Observation& obs, unsigned candidateIdx, BuildingType type) const
{
    std::vector<float> cur;
    cur.reserve(globalDim_ + candidateDim_ + (useEmbed_ ? embedDim_ : 0));
    cur.insert(cur.end(), obs.global.begin(), obs.global.end());

    const size_t base = static_cast<size_t>(candidateIdx) * obs.candidateFeatureDim;
    cur.insert(cur.end(), obs.candidates.begin() + base, obs.candidates.begin() + base + candidateDim_);

    if(useEmbed_)
    {
        const size_t eBase = static_cast<size_t>(static_cast<unsigned>(type)) * embedDim_;
        cur.insert(cur.end(), embed_.begin() + eBase, embed_.begin() + eBase + embedDim_);
    }

    std::vector<float> next;
    for(size_t li = 0; li < layers_.size(); ++li)
    {
        const Layer& layer = layers_[li];
        next.assign(layer.outDim, 0.f);
        for(unsigned o = 0; o < layer.outDim; ++o)
        {
            const float* w = &layer.weights[static_cast<size_t>(o) * layer.inDim];
            float acc = layer.bias[o];
            for(unsigned i = 0; i < layer.inDim; ++i)
                acc += w[i] * cur[i];
            next[o] = acc;
        }
        const bool isLast = (li + 1 == layers_.size());
        if(!isLast)
        {
            for(float& v : next)
                v = std::max(0.f, v); // ReLU between hidden layers
        }
        cur.swap(next);
    }

    return cur.empty() ? 0.f : cur.front();
}

std::vector<float> BuildLocationModel::score(const Observation& obs, BuildingType type) const
{
    if(!loaded_ || obs.numCandidates == 0)
        return {};
    if(obs.global.size() != globalDim_ || obs.candidateFeatureDim != candidateDim_)
        return {};
    if(obs.candidates.size() < static_cast<size_t>(obs.numCandidates) * obs.candidateFeatureDim)
        return {};
    if(useEmbed_ && static_cast<unsigned>(type) >= numBuildingTypes_)
        return {};

    std::vector<float> scores(obs.numCandidates);
    for(unsigned c = 0; c < obs.numCandidates; ++c)
        scores[c] = scoreCandidate(obs, c, type);
    return scores;
}

int BuildLocationModel::selectCandidate(const Observation& obs, BuildingType type) const
{
    const std::vector<float> scores = score(obs, type);
    if(scores.empty())
        return -1;
    return static_cast<int>(std::max_element(scores.begin(), scores.end()) - scores.begin());
}

MapPoint BuildLocationModel::selectBuildLocation(const Observation& obs, BuildingType type,
                                                 const std::vector<MapPoint>& candidatePoints) const
{
    const int idx = selectCandidate(obs, type);
    if(idx < 0 || static_cast<size_t>(idx) >= candidatePoints.size())
        return MapPoint::invalid();
    return candidatePoints[static_cast<size_t>(idx)];
}

} // namespace beowulf
