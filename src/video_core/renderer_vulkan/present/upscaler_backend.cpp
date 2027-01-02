// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "video_core/renderer_vulkan/present/upscaler_backend.h"

#include "common/settings.h"
#include "video_core/vulkan_common/vulkan_device.h"

namespace Vulkan {

bool UpscalerBackend::IsDlssRuntimeAvailable() noexcept {
    // External NGX SDK dispatch is not linked; return false honestly so UI/logs never mislead.
    return false;
}

bool UpscalerBackend::IsXeSSRuntimeAvailable() noexcept {
    // External XeSS SDK dispatch is not linked; return false honestly so UI/logs never mislead.
    return false;
}

ActiveUpscalerKind UpscalerBackend::SelectBackend(const Device& device) noexcept {
    (void)device;
    const auto pref = Settings::values.upscaler_backend.GetValue();
    if (pref == Settings::UpscalerBackend::Dlss) {
        return ActiveUpscalerKind::Dlss; // Temporal Sharp FSR 3.1 tuning preset
    }
    if (pref == Settings::UpscalerBackend::XeSS) {
        return ActiveUpscalerKind::XeSS; // Temporal Balanced FSR 3.1 tuning preset
    }
    return ActiveUpscalerKind::Fsr31DepthMv;
}

UpscalerTemporalTuning UpscalerBackend::GetTemporalTuning(
    const Device& device, Settings::Fsr2QualityMode quality_mode, bool enhanced_fsr31) noexcept {
    const ActiveUpscalerKind kind = SelectBackend(device);
    UpscalerTemporalTuning tuning{};
    tuning.active_kind = kind;
    tuning.temporal_alpha = enhanced_fsr31 ? 0.50f : 0.35f;
    tuning.variance_gamma = enhanced_fsr31 ? 1.05f : 1.25f;
    tuning.sharpness_boost = 0.0f;
    tuning.depth_edge_threshold = 0.020f;
    tuning.hud_depth_guard = 1.0f;

    if (kind == ActiveUpscalerKind::Dlss) {
        tuning.temporal_alpha = 0.62f;
        tuning.variance_gamma = 1.00f;
        tuning.sharpness_boost = 0.08f;
        tuning.depth_edge_threshold = 0.015f;
    } else if (kind == ActiveUpscalerKind::XeSS) {
        tuning.temporal_alpha = 0.56f;
        tuning.variance_gamma = 1.02f;
        tuning.sharpness_boost = 0.05f;
        tuning.depth_edge_threshold = 0.018f;
    }
    if (quality_mode == Settings::Fsr2QualityMode::Performance ||
        quality_mode == Settings::Fsr2QualityMode::UltraPerformance) {
        tuning.depth_edge_threshold *= 0.80f;
        tuning.sharpness_boost += 0.06f;
    }
    return tuning;
}

const char* UpscalerBackend::KindName(ActiveUpscalerKind kind) noexcept {
    switch (kind) {
    case ActiveUpscalerKind::Dlss:
        return "FSR 3.1 (Sharp Temporal Preset)";
    case ActiveUpscalerKind::XeSS:
        return "FSR 3.1 (Balanced Temporal Preset)";
    case ActiveUpscalerKind::Fsr31DepthMv:
    default:
        return "FSR 3.1 (Depth MV)";
    }
}

} // namespace Vulkan
