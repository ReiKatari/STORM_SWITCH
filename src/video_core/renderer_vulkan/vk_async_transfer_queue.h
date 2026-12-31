// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <mutex>

#include "common/common_types.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {

class Device;

/// Double-buffered asynchronous DMA transfer queue synchronized with the graphics queue
/// via a dedicated timeline semaphore when hardware exposes a distinct transfer queue family.
class AsyncTransferQueue {
public:
    explicit AsyncTransferQueue(const Device& device);
    ~AsyncTransferQueue();

    AsyncTransferQueue(const AsyncTransferQueue&) = delete;
    AsyncTransferQueue& operator=(const AsyncTransferQueue&) = delete;

    [[nodiscard]] bool IsActive() const noexcept { return active; }

    bool EnqueueBufferCopy(VkBuffer src, VkBuffer dst, const VkBufferCopy& region);
    u64 FlushTransfers();
    bool ConsumePendingWait(VkSemaphore& out_semaphore, u64& out_value) noexcept;
    void WaitIdle();

private:
    struct Slot {
        vk::CommandPool pool;
        vk::CommandBuffers alloc;
        vk::CommandBuffer cmdbuf;
        u64 signal_tick{0};
        bool recording{false};
        bool has_commands{false};
    };

    const Device& device;
    vk::Semaphore timeline;
    std::array<Slot, 2> slots{};
    size_t active_slot{0};
    std::atomic<u64> next_tick{1};
    std::atomic<u64> last_submitted_tick{0};
    std::atomic<u64> last_consumed_tick{0};
    std::mutex mutex;
    bool active{false};
};

} // namespace Vulkan
