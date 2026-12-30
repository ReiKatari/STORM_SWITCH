// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <span>

#include "common/common_types.h"
#include "video_core/surface.h"
#include "video_core/texture_cache/image_info.h"
#include "video_core/texture_cache/types.h"

namespace VideoCommon {

/// Enables/disables global hardware ETC2/EAC transcoding for BC1-BC5 textures on non-BCn GPUs.
void SetHardwareEtc2BcnTranscodeEnabled(bool enabled) noexcept;

[[nodiscard]] bool IsHardwareEtc2BcnTranscodeEnabled() noexcept;

/// True for BC1/BC2/BC3/BC4/BC5 pixel formats that have a direct 4x4 hardware ETC2/EAC target.
[[nodiscard]] bool CanTranscodeBcnToEtc2(VideoCore::Surface::PixelFormat format) noexcept;

/// True when the given texture should be transcoded from BC1-BC5 to hardware ETC2/EAC blocks.
[[nodiscard]] bool ShouldTranscodeBcnToEtc2(const ImageInfo& info) noexcept;

/// Transcodes a single contiguous mip/slice of BC1-BC5 4x4 blocks into ETC2/EAC 4x4 blocks
/// (identical 8 or 16 bytes/block footprint, 4x-8x smaller than RGBA8 uncompressed fallback).
/// Automatically uses parallel worker stripes for textures >= 256x256.
void TranscodeBcnToEtc2(std::span<const u8> input, std::span<u8> output, BufferImageCopy& copy,
                        VideoCore::Surface::PixelFormat pixel_format);

/// Transcodes all mip levels/layers described by `copies`, updating each copy's
/// `buffer_offset`, `buffer_size`, `buffer_row_length`, and `buffer_image_height` for 4x4 blocks.
void TranscodeBcnToEtc2Image(std::span<const u8> input, const ImageInfo& info,
                             std::span<u8> output, std::span<BufferImageCopy> copies);

} // namespace VideoCommon
