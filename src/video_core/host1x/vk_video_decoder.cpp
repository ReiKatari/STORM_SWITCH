// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "video_core/host1x/vk_video_decoder.h"

#include <mutex>

#include "common/logging.h"
#include "common/settings.h"

extern "C" {
#include <libavutil/hwcontext.h>
#if __has_include(<libavutil/hwcontext_vulkan.h>)
#include <libavutil/hwcontext_vulkan.h>
#define STORM_HAS_AV_HWCONTEXT_VULKAN 1
#else
#define STORM_HAS_AV_HWCONTEXT_VULKAN 0
#endif
}

namespace VideoCore {
namespace {

std::mutex g_bridge_mutex;
VulkanVideoBridge::DeviceInfo g_device_info{};
std::mutex g_vk_queue_lock_mutex;

#if STORM_HAS_AV_HWCONTEXT_VULKAN
void BridgeLockQueue(AVHWDeviceContext*, uint32_t, uint32_t) {
    g_vk_queue_lock_mutex.lock();
}

void BridgeUnlockQueue(AVHWDeviceContext*, uint32_t, uint32_t) {
    g_vk_queue_lock_mutex.unlock();
}

void BridgeNoOpFree(AVHWDeviceContext*) {
    // Non-owning bridge: STORM SWITCH owns VkInstance and VkDevice lifetime.
}
#endif

} // namespace

void VulkanVideoBridge::RegisterDevice(const DeviceInfo& info) noexcept {
    std::scoped_lock lock{g_bridge_mutex};
    g_device_info = info;
    if (info.has_video_decode_queue && (info.support_h264 || info.support_h265 || info.support_vp9)) {
        LOG_INFO(HW_GPU,
                 "Vulkan Video bridge ready (decode_family={}, h264={}, h265={}, vp9={})",
                 info.video_decode_family, info.support_h264, info.support_h265, info.support_vp9);
    }
}

void VulkanVideoBridge::UnregisterDevice() noexcept {
    std::scoped_lock lock{g_bridge_mutex};
    g_device_info = {};
}

bool VulkanVideoBridge::HasActiveDevice() noexcept {
    std::scoped_lock lock{g_bridge_mutex};
    return g_device_info.device != VK_NULL_HANDLE &&
           g_device_info.physical_device != VK_NULL_HANDLE &&
           g_device_info.instance != VK_NULL_HANDLE;
}

bool VulkanVideoBridge::SupportsCodec(Tegra::Host1x::NvdecCommon::VideoCodec codec) noexcept {
    if (!Settings::values.use_vulkan_video_decode.GetValue()) {
        return false;
    }
    std::scoped_lock lock{g_bridge_mutex};
    if (g_device_info.device == VK_NULL_HANDLE || !g_device_info.has_video_decode_queue) {
        return false;
    }
    using Tegra::Host1x::NvdecCommon::VideoCodec;
    switch (codec) {
    case VideoCodec::H264:
        return g_device_info.support_h264;
    case VideoCodec::H265:
        return g_device_info.support_h265;
    case VideoCodec::VP9:
        return g_device_info.support_vp9;
    default:
        return false;
    }
}

AVBufferRef* VulkanVideoBridge::CreateSharedAvVulkanDeviceCtx() noexcept {
#if STORM_HAS_AV_HWCONTEXT_VULKAN
    DeviceInfo info{};
    {
        std::scoped_lock lock{g_bridge_mutex};
        info = g_device_info;
    }
    if (info.device == VK_NULL_HANDLE || info.physical_device == VK_NULL_HANDLE ||
        info.instance == VK_NULL_HANDLE || info.get_instance_proc_addr == nullptr ||
        !info.has_video_decode_queue) {
        return nullptr;
    }
    AVBufferRef* ref = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_VULKAN);
    if (!ref) {
        return nullptr;
    }
    auto* hw_ctx = reinterpret_cast<AVHWDeviceContext*>(ref->data);
    hw_ctx->free = &BridgeNoOpFree;
    auto* vk_ctx = static_cast<AVVulkanDeviceContext*>(hw_ctx->hwctx);
    vk_ctx->get_proc_addr = info.get_instance_proc_addr;
    vk_ctx->inst = info.instance;
    vk_ctx->phys_dev = info.physical_device;
    vk_ctx->act_dev = info.device;
    vk_ctx->lock_queue = &BridgeLockQueue;
    vk_ctx->unlock_queue = &BridgeUnlockQueue;
    const auto add_qf = [&](int family_idx, VkQueueFlagBits flags,
                            VkVideoCodecOperationFlagBitsKHR video_caps) {
        if (family_idx < 0 || vk_ctx->nb_qf >= 64) {
            return;
        }
        for (int i = 0; i < vk_ctx->nb_qf; ++i) {
            if (vk_ctx->qf[i].idx == family_idx) {
                vk_ctx->qf[i].flags = static_cast<VkQueueFlagBits>(vk_ctx->qf[i].flags | flags);
                vk_ctx->qf[i].video_caps =
                    static_cast<VkVideoCodecOperationFlagBitsKHR>(vk_ctx->qf[i].video_caps | video_caps);
                return;
            }
        }
        vk_ctx->qf[vk_ctx->nb_qf++] = AVVulkanDeviceQueueFamily{
            .idx = family_idx,
            .num = 1,
            .flags = flags,
            .video_caps = video_caps,
        };
    };
    add_qf(static_cast<int>(info.graphics_family), VK_QUEUE_GRAPHICS_BIT,
           VK_VIDEO_CODEC_OPERATION_NONE_KHR);
    add_qf(static_cast<int>(info.transfer_family), VK_QUEUE_TRANSFER_BIT,
           VK_VIDEO_CODEC_OPERATION_NONE_KHR);
    add_qf(static_cast<int>(info.compute_family), VK_QUEUE_COMPUTE_BIT,
           VK_VIDEO_CODEC_OPERATION_NONE_KHR);
    VkVideoCodecOperationFlagBitsKHR decode_caps = VK_VIDEO_CODEC_OPERATION_NONE_KHR;
#ifdef VK_KHR_video_decode_h264
    if (info.support_h264) {
        decode_caps = static_cast<VkVideoCodecOperationFlagBitsKHR>(
            decode_caps | VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR);
    }
#endif
#ifdef VK_KHR_video_decode_h265
    if (info.support_h265) {
        decode_caps = static_cast<VkVideoCodecOperationFlagBitsKHR>(
            decode_caps | VK_VIDEO_CODEC_OPERATION_DECODE_H265_BIT_KHR);
    }
#endif
#ifdef VK_KHR_video_decode_vp9
    if (info.support_vp9) {
        decode_caps = static_cast<VkVideoCodecOperationFlagBitsKHR>(
            decode_caps | VK_VIDEO_CODEC_OPERATION_DECODE_VP9_BIT_KHR);
    }
#endif
#ifdef VK_QUEUE_VIDEO_DECODE_BIT_KHR
    add_qf(static_cast<int>(info.video_decode_family),
           VK_QUEUE_VIDEO_DECODE_BIT_KHR, decode_caps);
#else
    (void)decode_caps;
#endif
    if (const int err = av_hwdevice_ctx_init(ref); err < 0) {
        char errbuf[AV_ERROR_MAX_STRING_SIZE]{};
        av_make_error_string(errbuf, sizeof(errbuf) - 1, err);
        LOG_DEBUG(HW_GPU, "Shared AVVulkanDeviceContext init failed ({}), falling back", errbuf);
        av_buffer_unref(&ref);
        return nullptr;
    }
    return ref;
#else
    return nullptr;
#endif
}

} // namespace VideoCore
