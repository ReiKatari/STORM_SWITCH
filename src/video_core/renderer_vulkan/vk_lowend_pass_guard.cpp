// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "video_core/renderer_vulkan/vk_lowend_pass_guard.h"

#include "common/settings.h"
#include "common/thermal_governor.h"

namespace Vulkan {

bool LowEndPassGuard::IsActive(bool is_mali, bool is_low_ram) noexcept {
    switch (Settings::values.lowend_halfres_shadow_postfx.GetValue()) {
    case Settings::LowEndPassGuardMode::On:
        return true;
    case Settings::LowEndPassGuardMode::Off:
        return false;
    case Settings::LowEndPassGuardMode::Auto:
    default:
        return is_mali || is_low_ram ||
               Common::ThermalGovernor::Instance().Level() >= Common::ThermalLevel::Severe;
    }
}

bool LowEndPassGuard::IsShadowCascadeTarget(const VideoCommon::ImageInfo& info) noexcept {
    if (info.type != VideoCommon::ImageType::e2D) {
        return false;
    }
    const auto surface_type = VideoCore::Surface::GetFormatType(info.format);
    if (surface_type != VideoCore::Surface::SurfaceType::Depth &&
        surface_type != VideoCore::Surface::SurfaceType::DepthStencil) {
        return false;
    }
    const u32 w = info.size.width;
    const u32 h = info.size.height;
    return w == h && w >= 1024U && (w & (w - 1U)) == 0U;
}

bool LowEndPassGuard::IsPostFxFloatTarget(const VideoCommon::ImageInfo& info) noexcept {
    if (info.type != VideoCommon::ImageType::e2D || info.size.width < 128U ||
        info.size.height < 128U) {
        return false;
    }
    if (info.size.width >= 1280U && info.size.height >= 720U) {
        return false;
    }
    using VideoCore::Surface::PixelFormat;
    switch (info.format) {
    case PixelFormat::B10G11R11_FLOAT:
    case PixelFormat::R16G16B16A16_FLOAT:
    case PixelFormat::R16G16_FLOAT:
    case PixelFormat::R16_FLOAT:
        return true;
    default:
        return false;
    }
}

bool LowEndPassGuard::ShouldSuppressUpscale(const VideoCommon::ImageInfo& info, bool is_mali,
                                            bool is_low_ram) noexcept {
    if (!IsActive(is_mali, is_low_ram)) {
        return false;
    }
    return IsShadowCascadeTarget(info) || IsPostFxFloatTarget(info);
}

float LowEndPassGuard::GetPassViewportScale(bool is_shadow_map, bool is_postfx_target,
                                            bool is_mali, bool is_low_ram) noexcept {
    if (!IsActive(is_mali, is_low_ram)) {
        return 1.0f;
    }
    if (is_shadow_map || is_postfx_target) {
        return 0.5f;
    }
    return 1.0f;
}

} // namespace Vulkan
