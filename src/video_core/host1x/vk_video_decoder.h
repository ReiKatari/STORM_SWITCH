// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <vulkan/vulkan_core.h>

#include "common/common_types.h"
#include "video_core/host1x/nvdec_common.h"

struct AVBufferRef;

namespace VideoCore {

/// Shares the active live Vulkan device context with FFmpeg's AV_HWDEVICE_TYPE_VULKAN
/// decoder so VK_KHR_video_decode_h264/h265/vp9 can decode without creating a duplicate VkDevice
/// or destroying STORM SWITCH's live device on shutdown.
class VulkanVideoBridge {
public:
    struct DeviceInfo {
        VkInstance instance{VK_NULL_HANDLE};
        VkPhysicalDevice physical_device{VK_NULL_HANDLE};
        VkDevice device{VK_NULL_HANDLE};
        PFN_vkGetInstanceProcAddr get_instance_proc_addr{nullptr};
        u32 graphics_family{0};
        u32 transfer_family{0};
        u32 compute_family{0};
        u32 video_decode_family{0};
        bool has_video_decode_queue{false};
        bool support_h264{false};
        bool support_h265{false};
        bool support_vp9{false};
    };

    static void RegisterDevice(const DeviceInfo& info) noexcept;
    static void UnregisterDevice() noexcept;

    [[nodiscard]] static bool HasActiveDevice() noexcept;
    [[nodiscard]] static bool SupportsCodec(Tegra::Host1x::NvdecCommon::VideoCodec codec) noexcept;
    [[nodiscard]] static AVBufferRef* CreateSharedAvVulkanDeviceCtx() noexcept;
};

} // namespace VideoCore
