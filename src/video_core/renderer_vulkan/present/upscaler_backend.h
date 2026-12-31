// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "common/common_types.h"
#include "common/settings_enums.h"

namespace Vulkan {

class Device;

enum class ActiveUpscalerKind : u32 {
    Fsr31DepthMv = 0,
    Dlss = 1,
    XeSS = 2,
};

struct UpscalerTemporalTuning {
    ActiveUpscalerKind active_kind{ActiveUpscalerKind::Fsr31DepthMv};
    f32 temporal_alpha{0.50f};
    f32 variance_gamma{1.05f};
    f32 sharpness_boost{0.0f};
    f32 depth_edge_threshold{0.02f};
    f32 hud_depth_guard{1.0f};
};

/// Probes optional DLSS/XeSS runtime libraries from trusted locations (exe directory / System32)
/// and resolves temporal tuning parameters with seamless fallback to FSR 3.1 + Depth Motion Vectors.
class UpscalerBackend {
public:
    [[nodiscard]] static bool IsDlssRuntimeAvailable() noexcept;
    [[nodiscard]] static bool IsXeSSRuntimeAvailable() noexcept;
    [[nodiscard]] static ActiveUpscalerKind SelectBackend(const Device& device) noexcept;
    [[nodiscard]] static UpscalerTemporalTuning GetTemporalTuning(
        const Device& device, Settings::Fsr2QualityMode quality_mode,
        bool enhanced_fsr31) noexcept;
    [[nodiscard]] static const char* KindName(ActiveUpscalerKind kind) noexcept;
};

} // namespace Vulkan
