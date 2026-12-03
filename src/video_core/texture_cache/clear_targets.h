// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "common/common_types.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/surface.h"

namespace VideoCommon {

inline constexpr u32 ClearDepthSlot = Tegra::Engines::Maxwell3D::Regs::NumRenderTargets;
inline constexpr u32 ClearAnySlot = ~0U;

[[nodiscard]] inline bool ClearWritesFirstLayer(const Tegra::Engines::Maxwell3D::Regs& regs,
                                                u32 layer_count) {
    return regs.clear_surface.layer == 0 && layer_count != 0;
}

[[nodiscard]] inline bool ClearWritesTarget(const Tegra::Engines::Maxwell3D::Regs& regs,
                                            VideoCore::Surface::PixelFormat format,
                                            GPUVAddr gpu_addr, u32 slot) {
    using Tegra::Engines::Maxwell3D;
    const auto& surface = regs.clear_surface;
    const bool depth_slot = slot == ClearDepthSlot || slot == ClearAnySlot;
    const bool is_depth_target = depth_slot && regs.zeta_enable && regs.zeta.Address() == gpu_addr;
    const u32 stencil_mask = regs.stencil_front_mask;
    const bool full_stencil = surface.S && (stencil_mask & 0xFF) == 0xFF;
    switch (VideoCore::Surface::GetFormatType(format)) {
    case VideoCore::Surface::SurfaceType::ColorTexture: {
        const u32 index = surface.RT;
        const bool has_alpha = VideoCore::Surface::HasAlpha(format);
        return surface.R && surface.G && surface.B && (!has_alpha || surface.A) &&
               (slot == ClearAnySlot || slot == index) &&
               index < Maxwell3D::Regs::NumRenderTargets && index < regs.rt_control.count &&
               regs.rt_control.Map(index) == index && regs.rt[index].Address() == gpu_addr;
    }
    case VideoCore::Surface::SurfaceType::Depth:
        return is_depth_target && surface.Z;
    case VideoCore::Surface::SurfaceType::Stencil:
        return is_depth_target && full_stencil;
    case VideoCore::Surface::SurfaceType::DepthStencil:
        return is_depth_target && surface.Z && full_stencil;
    default:
        return false;
    }
}

} // namespace VideoCommon
