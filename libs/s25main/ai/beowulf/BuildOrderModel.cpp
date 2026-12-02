// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/BuildOrderModel.h"

#include "libendian/EndianIStreamAdapter.h"

#include <boost/nowide/fstream.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numeric>

namespace beowulf {

namespace {
    constexpr std::array<char, 4> ModelMagic = {'B', 'W', 'B', 'O'};
    constexpr uint32_t MinModelVersion = 1;
    constexpr uint32_t ModelVersion = 2;
} // namespace

bool BuildOrderModel::load(const boost::filesystem::path& file)
{
    loaded_ = false;
    layers_.clear();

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
    uint32_t gDim = 0, numBt = 0, numLayers = 0;
    fs >> gDim >> numBt >> numLayers;
    if(!fs || version < MinModelVersion || version > ModelVersion || !isSupportedFeatureVersion(featureVersion)
       || numLayers == 0)
        return false;
    featureVersion_ = static_cast<FeatureVersion>(featureVersion);

    globalDim_ = gDim;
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

    // Validate the architecture matches the expected input/output layout.
    if(layers_.front().inDim != globalDim_ || layers_.back().outDim != numBuildingTypes_)
        return false;
    for(size_t i = 1; i < layers_.size(); ++i)
    {
        if(layers_[i].inDim != layers_[i - 1].outDim)
            return false;
    }

    loaded_ = true;
    return true;
}

std::vector<float> BuildOrderModel::score(const Observation& obs) const
{
    if(!loaded_ || obs.global.size() != globalDim_)
        return {};

    std::vector<float> cur = obs.global;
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

    return cur;
}

std::vector<BuildingType> BuildOrderModel::rankBuildingTypes(const Observation& obs) const
{
    return rankBuildingTypes(score(obs));
}

std::vector<BuildingType> BuildOrderModel::rankBuildingTypes(const std::vector<float>& scores) const
{
    if(scores.empty())
        return {};

    std::vector<unsigned> indices(scores.size());
    std::iota(indices.begin(), indices.end(), 0u);
    std::sort(indices.begin(), indices.end(), [&scores](unsigned a, unsigned b) { return scores[a] > scores[b]; });

    std::vector<BuildingType> result;
    result.reserve(indices.size());
    for(unsigned idx : indices)
    {
        if(idx < BuildOrderNoOpIndex)
            result.push_back(static_cast<BuildingType>(idx));
    }
    return result;
}

float BuildOrderModel::buildProbability(const std::vector<float>& scores) const
{
    if(scores.empty())
        return 0.f;
    if(!hasNoOp() || scores.size() <= BuildOrderNoOpIndex)
        return 1.f;
    const float maxScore = *std::max_element(scores.begin(), scores.end());
    double sum = 0.;
    for(const float s : scores)
        sum += std::exp(static_cast<double>(s - maxScore));
    const double pNoOp = std::exp(static_cast<double>(scores[BuildOrderNoOpIndex] - maxScore)) / sum;
    return static_cast<float>(1. - pNoOp);
}

} // namespace beowulf
