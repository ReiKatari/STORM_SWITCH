// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "video_core/renderer_vulkan/vk_adaptive_vrs.h"

#include "common/memory_detect.h"
#include "common/settings.h"
#include "common/thermal_governor.h"
#include "core/perf_bottleneck.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/vulkan_common/vulkan_device.h"

namespace Vulkan {

VkExtent2D AdaptiveVrsController::ComputeShadingRate(const Device& device,
                                                     const VrsDrawContext& ctx) const noexcept {
    constexpr VkExtent2D kFull{1U, 1U};
    constexpr VkExtent2D kHalfX{2U, 1U};
    constexpr VkExtent2D kQuarter{2U, 2U};

    const auto mode = Settings::values.adaptive_vrs_mode.GetValue();
    if (mode == Settings::AdaptiveVrsMode::Off || !device.SupportsPipelineFragmentShadingRate()) {
        return kFull;
    }
    // Strict 1x1 sharpness guard for HUD/UI/text, depth-only passes, and small render targets.
    if (ctx.num_color_targets == 0 || ctx.fb_width < 640U || ctx.fb_height < 360U) {
        return kFull;
    }
    if (!ctx.depth_test_enabled && !ctx.depth_write_enabled && ctx.blend_enabled &&
        !ctx.is_postfx_target) {
        return kFull;
    }

    const auto thermal = Common::ThermalGovernor::Instance().Level();
    const bool gpu_bound = Core::PerfBottleneck::Instance().IsGpuBound();
    const bool is_high_res = Settings::values.resolution_info.up_factor >= 2.0f;
    const u64 host_ram = Common::GetMemInfo().TotalPhysicalMemory;
    const bool is_low_ram = host_ram > 0 && host_ram < (8ULL * 1024ULL * 1024ULL * 1024ULL);

    switch (mode) {
    case Settings::AdaptiveVrsMode::Performance:
        if (ctx.is_postfx_target || thermal >= Common::ThermalLevel::Moderate || gpu_bound) {
            return kQuarter;
        }
        return kHalfX;
    case Settings::AdaptiveVrsMode::Quality:
        if (ctx.is_postfx_target && (gpu_bound || is_high_res)) {
            return kHalfX;
        }
        return (gpu_bound && is_high_res) ? kHalfX : kFull;
    case Settings::AdaptiveVrsMode::Auto:
    default:
        // Keep desktop NVIDIA/AMD/Intel GPUs at native 1x1 sharpness under Auto unless
        // severe thermal throttling hits; automatic coarsening is for Mali/low-RAM devices.
        if (!device.IsMali() && !is_low_ram && thermal < Common::ThermalLevel::Severe) {
            return kFull;
        }
        if (ctx.is_postfx_target && (gpu_bound || device.IsMali() ||
                                     thermal >= Common::ThermalLevel::Light)) {
            return kQuarter;
        }
        if (thermal >= Common::ThermalLevel::Moderate ||
            (device.IsMali() && gpu_bound)) {
            return kQuarter;
        }
        if (gpu_bound || thermal >= Common::ThermalLevel::Light) {
            return kHalfX;
        }
        return kFull;
    }
}

void AdaptiveVrsController::Apply(Scheduler& scheduler, const Device& device,
                                  const VrsDrawContext& ctx) {
    if (!device.SupportsPipelineFragmentShadingRate()) {
        return;
    }
    const u64 cur_tick = scheduler.CurrentTick();
    if (cur_tick != last_tick) {
        has_last = false;
        last_tick = cur_tick;
    }
    const VkExtent2D rate = ComputeShadingRate(device, ctx);
    if (!has_last && rate.width == 1U && rate.height == 1U) {
        has_last = true;
        last_rate = rate;
        return;
    }
    if (has_last && last_rate.width == rate.width && last_rate.height == rate.height) {
        return;
    }
    has_last = true;
    last_rate = rate;
    static constexpr VkFragmentShadingRateCombinerOpKHR kCombiners[2]{
        VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR,
        VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR,
    };
    scheduler.Record([rate](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetFragmentShadingRateKHR(rate, kCombiners);
    });
}

} // namespace Vulkan
