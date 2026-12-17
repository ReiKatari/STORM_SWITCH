// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <unordered_map>

#include "common/common_types.h"

namespace Tegra::Engines {

/// S2-GPU-02 / S2-GPU-45 / S2-GPU-51:
/// Structured Ampere (0xC797 / 0xC697) extended 3D state layered cleanly alongside
/// Maxwell3D::Regs without altering Switch 1 register offsets or NUM_REGS (0xE00).
struct AmpereExtended3DState {
    // Variable Rate Shading (VK_KHR_fragment_shading_rate)
    struct VrsState {
        bool enabled{false};
        u32 coarse_width{1};
        u32 coarse_height{1};
        u32 combiner_primitive{0};  // 0=Keep, 1=Replace, 2=Min, 3=Max, 4=Mul
        u32 combiner_attachment{0};
        GPUVAddr shading_rate_image_addr{0};
        u32 tile_width{16};
        u32 tile_height{16};
    } vrs{};

    // Conservative Rasterization (Ampere 0xC797 modes & dilation)
    struct ConservativeRasterState {
        bool enabled{false};
        bool underestimate{false};
        u32 dilation_steps{0};
        u32 subpixel_bias{0};
    } conservative_raster{};

    // 3D Task/Mesh Dispatch Dimensions (for DrawMeshTasksEXT(x, y, z))
    struct MeshDispatch3D {
        u32 group_count_x{1};
        u32 group_count_y{1};
        u32 group_count_z{1};
    } mesh_dispatch{};

    // Extended method shadow storage for Ampere registers >= 0xE00 (non-macro) or Ampere-only regs
    std::unordered_map<u32, u32> ext_regs{};

    void Reset() {
        vrs = {};
        conservative_raster = {};
        mesh_dispatch = {};
        ext_regs.clear();
    }

    void WriteExtRegister(u32 method, u32 argument) {
        ext_regs[method] = argument;
        // Decode Ampere 0xC797 VRS & Conservative Raster well-known state methods cleanly
        switch (method) {
        case 0x0518: // SetShadingRateControl
            vrs.enabled = (argument & 1U) != 0;
            vrs.combiner_primitive = (argument >> 4) & 0x7U;
            vrs.combiner_attachment = (argument >> 8) & 0x7U;
            break;
        case 0x0519: // SetShadingRateSize (coarse fragment width/height encoding)
            vrs.coarse_width = 1U << ((argument & 0x3U) > 2U ? 2U : (argument & 0x3U));
            vrs.coarse_height = 1U << (((argument >> 2) & 0x3U) > 2U ? 2U : ((argument >> 2) & 0x3U));
            break;
        case 0x0452: // 0x1148 / 4: conservative_raster_enable / mode
            conservative_raster.enabled = (argument & 1U) != 0;
            conservative_raster.underestimate = ((argument >> 1) & 1U) != 0;
            conservative_raster.dilation_steps = (argument >> 2) & 0x3U;
            break;
        default:
            break;
        }
    }

    [[nodiscard]] u32 ReadExtRegister(u32 method) const {
        if (const auto it = ext_regs.find(method); it != ext_regs.end()) {
            return it->second;
        }
        return 0;
    }
};

} // namespace Tegra::Engines
