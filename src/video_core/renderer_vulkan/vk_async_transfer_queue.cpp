// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "video_core/renderer_vulkan/vk_async_transfer_queue.h"

#include "common/logging.h"
#include "common/settings.h"
#include "video_core/vulkan_common/vulkan_device.h"

namespace Vulkan {

AsyncTransferQueue::AsyncTransferQueue(const Device& device_) : device{device_} {
    if (!device.HasDedicatedTransferQueue() || !device.HasTimelineSemaphore() ||
        !Settings::values.use_async_transfer_queue.GetValue()) {
        return;
    }
    // Guard against VK_SHARING_MODE_EXCLUSIVE cross-family ownership UB on desktop NVIDIA/AMD:
    // staging and cached GPU buffers are created exclusive to the graphics queue family.
    if (device.GetTransferFamily() != device.GetGraphicsFamily()) {
        LOG_INFO(Render_Vulkan,
                 "Async DMA transfer queue disabled for cross-family exclusive buffers "
                 "(transfer={}, graphics={})",
                 device.GetTransferFamily(), device.GetGraphicsFamily());
        return;
    }
    try {
        static constexpr VkSemaphoreTypeCreateInfo sem_type_ci{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
            .pNext = nullptr,
            .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
            .initialValue = 0,
        };
        static constexpr VkSemaphoreCreateInfo sem_ci{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
            .pNext = &sem_type_ci,
            .flags = 0,
        };
        timeline = device.GetLogical().CreateSemaphore(sem_ci);
        for (auto& slot : slots) {
            slot.pool = device.GetLogical().CreateCommandPool({
                .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                .pNext = nullptr,
                .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT |
                         VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                .queueFamilyIndex = device.GetTransferFamily(),
            });
            slot.alloc = slot.pool.Allocate(1);
            slot.cmdbuf = vk::CommandBuffer(slot.alloc[0], device.GetDispatchLoader());
        }
        active = true;
        LOG_INFO(Render_Vulkan,
                 "Async DMA transfer queue enabled (family={})", device.GetTransferFamily());
    } catch (const vk::Exception& ex) {
        LOG_WARNING(Render_Vulkan, "Async DMA transfer queue unavailable: {}", ex.what());
        active = false;
    }
}

AsyncTransferQueue::~AsyncTransferQueue() {
    WaitIdle();
}

bool AsyncTransferQueue::EnqueueBufferCopy(VkBuffer src, VkBuffer dst,
                                           const VkBufferCopy& region) {
    if (!active || src == VK_NULL_HANDLE || dst == VK_NULL_HANDLE || region.size == 0) {
        return false;
    }
    std::scoped_lock lock{mutex};
    Slot& slot = slots[active_slot];
    if (!slot.recording) {
        if (slot.signal_tick > 0 && timeline) {
            (void)timeline.Wait(slot.signal_tick);
        }
        slot.cmdbuf.Begin({
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .pNext = nullptr,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
            .pInheritanceInfo = nullptr,
        });
        slot.recording = true;
        slot.has_commands = false;
    }
    slot.cmdbuf.CopyBuffer(src, dst, region);
    slot.has_commands = true;
    return true;
}

u64 AsyncTransferQueue::FlushTransfers() {
    if (!active) {
        return 0;
    }
    std::scoped_lock lock{mutex};
    Slot& slot = slots[active_slot];
    if (!slot.recording || !slot.has_commands) {
        return last_submitted_tick.load(std::memory_order_acquire);
    }
    slot.cmdbuf.End();
    slot.recording = false;
    slot.has_commands = false;
    const u64 signal_val = next_tick.fetch_add(1ULL, std::memory_order_acq_rel);
    VkResult res = VK_ERROR_UNKNOWN;
    if (device.HasSynchronization2()) {
        const VkCommandBufferSubmitInfo cmd_info{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
            .pNext = nullptr,
            .commandBuffer = *slot.cmdbuf,
            .deviceMask = 0,
        };
        const VkSemaphoreSubmitInfo sig_info{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .pNext = nullptr,
            .semaphore = *timeline,
            .value = signal_val,
            .stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            .deviceIndex = 0,
        };
        const VkSubmitInfo2 submit_ci{
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
            .pNext = nullptr,
            .flags = 0,
            .waitSemaphoreInfoCount = 0,
            .pWaitSemaphoreInfos = nullptr,
            .commandBufferInfoCount = 1,
            .pCommandBufferInfos = &cmd_info,
            .signalSemaphoreInfoCount = 1,
            .pSignalSemaphoreInfos = &sig_info,
        };
        res = device.GetTransferQueue().Submit2(submit_ci);
    } else {
        const VkSemaphore sig_sem = *timeline;
        const VkCommandBuffer cmd_handle = *slot.cmdbuf;
        const VkTimelineSemaphoreSubmitInfo timeline_si{
            .sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
            .pNext = nullptr,
            .waitSemaphoreValueCount = 0,
            .pWaitSemaphoreValues = nullptr,
            .signalSemaphoreValueCount = 1,
            .pSignalSemaphoreValues = &signal_val,
        };
        const VkSubmitInfo submit_info{
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .pNext = &timeline_si,
            .waitSemaphoreCount = 0,
            .pWaitSemaphores = nullptr,
            .pWaitDstStageMask = nullptr,
            .commandBufferCount = 1,
            .pCommandBuffers = &cmd_handle,
            .signalSemaphoreCount = 1,
            .pSignalSemaphores = &sig_sem,
        };
        res = device.GetTransferQueue().Submit(submit_info);
    }
    if (res != VK_SUCCESS) {
        LOG_WARNING(Render_Vulkan, "Async transfer submit failed: {}", static_cast<int>(res));
        return last_submitted_tick.load(std::memory_order_acquire);
    }
    slot.signal_tick = signal_val;
    last_submitted_tick.store(signal_val, std::memory_order_release);
    active_slot ^= 1U;
    return signal_val;
}

bool AsyncTransferQueue::ConsumePendingWait(VkSemaphore& out_semaphore, u64& out_value) noexcept {
    if (!active || !timeline) {
        return false;
    }
    const u64 submitted = last_submitted_tick.load(std::memory_order_acquire);
    const u64 consumed = last_consumed_tick.load(std::memory_order_acquire);
    if (submitted <= consumed) {
        return false;
    }
    last_consumed_tick.store(submitted, std::memory_order_release);
    out_semaphore = *timeline;
    out_value = submitted;
    return true;
}

void AsyncTransferQueue::WaitIdle() {
    if (!active) {
        return;
    }
    std::scoped_lock lock{mutex};
    const u64 target = last_submitted_tick.load(std::memory_order_acquire);
    if (target > 0 && timeline) {
        (void)timeline.Wait(target);
    }
}

} // namespace Vulkan
