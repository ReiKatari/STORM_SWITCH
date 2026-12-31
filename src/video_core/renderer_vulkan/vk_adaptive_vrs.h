// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "common/common_types.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {

class Device;
class Scheduler;

struct VrsDrawContext {
    u32 fb_width{};
    u32 fb_height{};
    u32 num_color_targets{};
    bool depth_test_enabled{};
    bool depth_write_enabled{};
    bool blend_enabled{};
    bool is_postfx_target{};
};

/// Adaptive Variable Rate Shading (VK_KHR_fragment_shading_rate) controller.
/// Enforces strict 1x1 sharpness on UI/HUD/text, depth-only, and small targets (<640x360),
/// stepping to 2x1 / 2x2 only under GPU pressure, thermal throttling, or PostFX passes.
class AdaptiveVrsController {
public:
    void Reset() noexcept {
        has_last = false;
        last_rate = {1U, 1U};
        last_tick = 0;
    }

    [[nodiscard]] VkExtent2D ComputeShadingRate(const Device& device,
                                                const VrsDrawContext& ctx) const noexcept;

    void Apply(Scheduler& scheduler, const Device& device, const VrsDrawContext& ctx);

private:
    bool has_last{false};
    VkExtent2D last_rate{1U, 1U};
    u64 last_tick{0};
};

} // namespace Vulkan
