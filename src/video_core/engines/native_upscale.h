// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include "common/common_types.h"
#include "video_core/textures/texture.h"

namespace Tegra::Engines {

struct NativeUpscaleRegions {
    std::array<u32, 4> source;      // x0, y0, x1, y1
    std::array<u32, 4> destination; // x0, y0, x1, y1
};

inline bool IsNativeUpscaleFormat(Texture::TextureFormat format) {
    switch (format) {
    case Texture::TextureFormat::A2B10G10R10:
    case Texture::TextureFormat::A8B8G8R8:
    case Texture::TextureFormat::X8B8G8R8:
    case Texture::TextureFormat::B10G11R11:
    case Texture::TextureFormat::R16G16B16A16:
        return true;
    default:
        return false;
    }
}

inline std::optional<NativeUpscaleRegions> DecodeNativeUpscaleRegions(
    std::span<const u32> words, const std::array<u32, 4>& dispatch,
    const std::array<u32, 2>& source_size, const std::array<u32, 2>& destination_size) {
    if (words.size() < 12 || !std::equal(dispatch.begin(), dispatch.end(), words.begin())) {
        return std::nullopt;
    }
    const auto rectangle = [](const u32* data, const std::array<u32, 2>& size)
        -> std::optional<std::array<u32, 4>> {
        if (data[0] > data[2] || data[1] > data[3] || data[2] >= size[0] || data[3] >= size[1]) {
            return std::nullopt;
        }
        return std::array<u32, 4>{data[0], data[1], data[2] + 1, data[3] + 1};
    };
    const auto source = rectangle(words.data() + 4, source_size);
    const auto destination = rectangle(words.data() + 8, destination_size);
    if (!source || !destination ||
        (*destination)[2] - (*destination)[0] < (*source)[2] - (*source)[0] ||
        (*destination)[3] - (*destination)[1] < (*source)[3] - (*source)[1]) {
        return std::nullopt;
    }
    return NativeUpscaleRegions{*source, *destination};
}

inline std::optional<NativeUpscaleRegions> DecodeNativeUpscaleRegions(
    std::span<const u32> words, const std::array<u32, 3>& dispatch,
    const std::array<u32, 2>& source_size, const std::array<u32, 2>& destination_size) {
    if (words.size() < 12) {
        return std::nullopt;
    }
    return DecodeNativeUpscaleRegions(
        words, std::array<u32, 4>{dispatch[0], dispatch[1], dispatch[2], words[3]},
        source_size, destination_size);
}

template <typename Image, typename ReadImage, typename IsUpscalePair>
inline std::optional<u32> FindNativeUpscaleOutput(const std::optional<Image>& input,
                                                  std::span<const u32> stores, ReadImage&& image,
                                                  IsUpscalePair&& upscale_pair) {
    if (!input) {
        return std::nullopt;
    }
    for (const u32 store : stores) {
        if (upscale_pair(input, image(store), false)) {
            return store;
        }
    }
    return std::nullopt;
}

} // namespace Tegra::Engines
