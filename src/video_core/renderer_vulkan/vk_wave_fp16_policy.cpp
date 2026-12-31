// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "video_core/renderer_vulkan/vk_wave_fp16_policy.h"

#include "common/settings.h"
#include "video_core/vulkan_common/vulkan_device.h"

namespace Vulkan {

void ConfigureShaderStageSubgroupPolicy(
    const Device& device, const Shader::Info& info, VkShaderStageFlagBits stage,
    VkPipelineShaderStageCreateInfo& stage_ci,
    VkPipelineShaderStageRequiredSubgroupSizeCreateInfoEXT& subgroup_ci) noexcept {
    if (!Settings::values.enable_wave64_fp16_storage.GetValue() ||
        !device.IsExtSubgroupSizeControlSupported()) {
        return;
    }
    const bool uses_warp_ops = info.uses_subgroup_vote || info.uses_subgroup_invocation_id ||
                               info.uses_subgroup_shuffles || info.uses_subgroup_mask ||
                               info.uses_quad_shuffles || info.uses_fswzadd;
    if (uses_warp_ops && device.IsGuestWarpSizeSupported(stage)) {
        subgroup_ci = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO_EXT,
            .pNext = const_cast<void*>(stage_ci.pNext),
            .requiredSubgroupSize = 32U,
        };
        stage_ci.pNext = &subgroup_ci;
        return;
    }
    if (!uses_warp_ops && (device.GetSubgroupSupportedStages() & stage) != 0 &&
        device.GetMaxSubgroupSize() > 32U) {
        stage_ci.flags |= VK_PIPELINE_SHADER_STAGE_CREATE_ALLOW_VARYING_SUBGROUP_SIZE_BIT;
    }
}

void Apply16BitStorageAndFp16Policy(const Device& device, Shader::Profile& profile) noexcept {
    if (!Settings::values.enable_wave64_fp16_storage.GetValue()) {
        return;
    }
    if (device.IsStorageBuffer16BitAccessSupported()) {
        profile.support_storage_buffer_16bit = true;
    }
    if (device.IsUniformAndStorageBuffer16BitAccessSupported()) {
        profile.support_uniform_and_storage_buffer_16bit = true;
    }
    if (device.IsWorkgroupMemoryExplicitLayout16BitAccessSupported()) {
        profile.support_workgroup_layout_16bit_access = true;
    }
    if (device.IsShaderInt16Supported()) {
        profile.support_int16 = true;
    }
}

} // namespace Vulkan
