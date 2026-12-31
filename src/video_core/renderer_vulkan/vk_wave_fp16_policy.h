// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "shader_recompiler/profile.h"
#include "shader_recompiler/shader_info.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {

class Device;

/// Configures VK_EXT_subgroup_size_control and Wave64 occupancy hints per shader stage.
/// Warp-sensitive guest shaders pin to warp size 32 when supported (eliminating Wave64 ballot
/// emulation overhead on RX 7000/9000); warp-agnostic shaders allow varying Wave32/Wave64.
void ConfigureShaderStageSubgroupPolicy(
    const Device& device, const Shader::Info& info, VkShaderStageFlagBits stage,
    VkPipelineShaderStageCreateInfo& stage_ci,
    VkPipelineShaderStageRequiredSubgroupSizeCreateInfoEXT& subgroup_ci) noexcept;

/// Enables VK_KHR_16bit_storage capabilities in Shader::Profile when hardware supports them
/// without altering Rule 15 mobile shaderFloat16 safety guards.
void Apply16BitStorageAndFp16Policy(const Device& device, Shader::Profile& profile) noexcept;

} // namespace Vulkan
