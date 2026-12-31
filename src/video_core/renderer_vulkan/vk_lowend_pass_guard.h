// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "common/common_types.h"
#include "video_core/surface.h"
#include "video_core/texture_cache/image_info.h"

namespace Vulkan {

/// Low-End Shadow Cascade and Half-Res PostFX Guard.
/// Prevents shadow maps and floating-point bloom/SSAO/DOF buffers from burning 4x-36x
/// VRAM/fillrate on Mali-G57 MC2 / <=4.5GB / thermally throttled GPUs while keeping 1x
/// main scene rendering and UI/fonts crisp.
class LowEndPassGuard {
public:
    [[nodiscard]] static bool IsActive(bool is_mali, bool is_low_ram) noexcept;
    [[nodiscard]] static bool IsShadowCascadeTarget(const VideoCommon::ImageInfo& info) noexcept;
    [[nodiscard]] static bool IsPostFxFloatTarget(const VideoCommon::ImageInfo& info) noexcept;
    [[nodiscard]] static bool ShouldSuppressUpscale(const VideoCommon::ImageInfo& info,
                                                    bool is_mali, bool is_low_ram) noexcept;
    [[nodiscard]] static float GetPassViewportScale(bool is_shadow_map, bool is_postfx_target,
                                                    bool is_mali, bool is_low_ram) noexcept;
};

} // namespace Vulkan
