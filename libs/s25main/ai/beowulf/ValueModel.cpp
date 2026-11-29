// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ai/beowulf/ValueModel.h"

#include "libendian/EndianIStreamAdapter.h"

#include <boost/nowide/fstream.hpp>

#include <algorithm>
#include <array>
#include <cstdint>

namespace beowulf {

namespace {
    constexpr std::array<char, 4> ModelMagic = {'B', 'W', 'V', 'L'}; // BWVL
    constexpr uint32_t ModelVersion = 1;
} // namespace

bool ValueModel::load(const boost::filesystem::path& file)
{
    loaded_ = false;
    layers_.clear();

    libendian::EndianIStreamAdapter<false, boost::nowide::ifstream> fs(file.string(), std::ios::binary);
    if(!fs)
        return false;

    std::array<char, 4> magic{};
    if(!fs.readRaw(magic.data(), magic.size()) || magic != ModelMagic)
        return false;

    uint32_t version = 0, gDim = 0, contextDim = 0, numLayers = 0;
    fs >> version >> gDim >> contextDim >> numLayers;
    if(!fs || version != ModelVersion || numLayers == 0)
        return false;

    // Validate context dim ties to enum size
    if(contextDim != getContextDim())
        return false;

    globalDim_ = gDim;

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

    // Validate chaining and expected input/output dims
    if(layers_.front().inDim != globalDim_ + getContextDim())
        return false;
    if(layers_.back().outDim != 1)
        return false;
    for(size_t i = 1; i < layers_.size(); ++i)
    {
        if(layers_[i].inDim != layers_[i - 1].outDim)
            return false;
    }

    loaded_ = true;
    return true;
}

float ValueModel::evaluate(const std::vector<float>& global, int committedBuildingTypeOrNegative) const
{
    if(!loaded_ || global.size() != globalDim_)
        return 0.f;

    // validate committed index
    if(committedBuildingTypeOrNegative >= 0)
    {
        const unsigned maxTypeOrdinal = getContextDim() - 1;
        if(static_cast<unsigned>(committedBuildingTypeOrNegative) >= maxTypeOrdinal)
            return 0.f;
    }

    // build input = concat(global, context_onehot)
    const unsigned ctxDim = getContextDim();
    std::vector<float> cur;
    cur.reserve(static_cast<size_t>(globalDim_) + ctxDim);
    cur.insert(cur.end(), global.begin(), global.end());
    // context one-hot: index 0 = no-commit, otherwise 1 + type
    for(unsigned i = 0; i < ctxDim; ++i)
    {
        float v = 0.f;
        if(committedBuildingTypeOrNegative < 0)
        {
            if(i == 0)
                v = 1.f;
        } else
        {
            unsigned idx = static_cast<unsigned>(committedBuildingTypeOrNegative) + 1u;
            if(i == idx)
                v = 1.f;
        }
        cur.push_back(v);
    }

    // forward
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
                v = std::max(0.f, v); // ReLU
        }
        cur.swap(next);
    }

    // final output is single scalar
    return cur.empty() ? 0.f : cur[0];
}

} // namespace beowulf
