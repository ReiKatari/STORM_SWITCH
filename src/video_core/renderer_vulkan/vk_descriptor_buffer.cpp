// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <atomic>

#include "common/alignment.h"
#include "common/assert.h"
#include "common/logging.h"
#include "video_core/renderer_vulkan/vk_descriptor_buffer.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/vulkan_common/vulkan_device.h"

namespace Vulkan {

DescriptorBufferRing::DescriptorBufferRing(const Device& device_,
                                           MemoryAllocator& memory_allocator_)
    : device{device_}, memory_allocator{memory_allocator_} {
    if (!device.IsExtDescriptorBufferSupported() || !device.IsBufferDeviceAddressSupported()) {
        return;
    }
    const VkPhysicalDeviceDescriptorBufferPropertiesEXT& props{device.DescriptorBufferProperties()};
    alignment = std::max<VkDeviceSize>(props.descriptorBufferOffsetAlignment, 1);

    const VkDeviceSize max_bound{(std::min)({props.maxSamplerDescriptorBufferRange,
                                             props.maxResourceDescriptorBufferRange,
                                             props.samplerDescriptorBufferAddressSpaceSize,
                                             props.resourceDescriptorBufferAddressSpaceSize,
                                             props.descriptorBufferAddressSpaceSize})};
    const VkDeviceSize frame_size{device.IsTiler() ? TILER_FRAME_SIZE : DESKTOP_FRAME_SIZE};
    chunk_size = Common::AlignDown((std::min)(frame_size, max_bound), alignment);
    if (chunk_size <= alignment) {
        LOG_DEBUG(Render_Vulkan, "Descriptor buffer binding limit of {} is unusable, disabling",
                  max_bound);
        chunk_size = 0;
        return;
    }
    chunk_capacity = chunk_size - alignment;
    chunks_per_frame = static_cast<size_t>(frame_size / chunk_size);
    total_base_chunks = chunks_per_frame * FRAMES_IN_FLIGHT;

    // Pre-reserve base + maximum overflow capacity so vector storage never reallocates while
    // the Vulkan scheduler worker thread reads BindingInfo().
    needs_store_barrier = device.GetDriverID() == VK_DRIVER_ID_MESA_TURNIP;
    const size_t reserved_chunks = total_base_chunks + MAX_OVERFLOW_CHUNKS;
    chunks.reserve(reserved_chunks);
    chunk_addresses.reserve(reserved_chunks);
    chunk_hosts.reserve(reserved_chunks);
    chunk_base_offsets.reserve(reserved_chunks);
    for (size_t index = 0; index < total_base_chunks; ++index) {
        if (!TryAppendChunk()) {
            chunks.clear();
            chunk_addresses.clear();
            chunk_hosts.clear();
            chunk_base_offsets.clear();
            total_base_chunks = 0;
            return;
        }
    }
}

DescriptorBufferRing::~DescriptorBufferRing() = default;

bool DescriptorBufferRing::TryAppendChunk() {
    if (chunk_size == 0 || chunks.size() >= chunks.capacity()) {
        return false;
    }
    const VkBufferCreateInfo buffer_ci{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .size = chunk_size,
        .usage = VK_BUFFER_USAGE_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT |
                 VK_BUFFER_USAGE_SAMPLER_DESCRIPTOR_BUFFER_BIT_EXT |
                 VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
    };
    try {
        vk::Buffer buffer{memory_allocator.CreateBuffer(buffer_ci, MemoryUsage::Upload)};
        if (!buffer.IsHostVisible()) {
            LOG_DEBUG(Render_Vulkan, "Descriptor buffer is not host visible, disabling");
            return false;
        }
        if (device.HasDebuggingToolAttached()) {
            buffer.SetObjectNameEXT("Descriptor buffer");
        }
        const VkDeviceAddress raw_address{device.GetLogical().GetBufferDeviceAddress(*buffer)};
        const VkDeviceAddress address{Common::AlignUp(raw_address, alignment)};
        const VkDeviceSize base_offset{address - raw_address};
        chunk_addresses.push_back(address);
        chunk_hosts.push_back(buffer.Mapped().data() + base_offset);
        chunk_base_offsets.push_back(base_offset);
        chunks.push_back(std::move(buffer));
        return true;
    } catch (const vk::Exception& e) {
        LOG_WARNING(Render_Vulkan, "Failed to grow descriptor buffer ring by {} bytes: {}",
                    chunk_size, e.what());
        return false;
    }
}

void DescriptorBufferRing::TickFrame() {
    if (++frame_index >= FRAMES_IN_FLIGHT) {
        frame_index = 0;
    }
    chunk_cursor = 0;
    cursor = 0;
    using_overflow = false;
    ++generation;
    frame_reused = true;
}

void DescriptorBufferRing::TouchFrame(Scheduler& scheduler) {
    if (using_overflow) {
        overflow_ticks[active_overflow_index] = scheduler.CurrentTick();
    } else {
        frame_ticks[frame_index] = scheduler.CurrentTick();
    }
}

DescriptorBufferRing::Allocation DescriptorBufferRing::Allocate(Scheduler& scheduler,
                                                                VkDeviceSize size) {
    if (chunks.empty() || scheduler.IsLost()) {
        return Allocation{};
    }
    if (!CanAllocate(size)) {
        if (!warned_oversized_alloc) {
            warned_oversized_alloc = true;
            LOG_WARNING(Render_Vulkan,
                        "Descriptor layout of {} bytes exceeds descriptor buffer chunk capacity {} "
                        "(pipeline should have fallen back to descriptor sets)",
                        size, chunk_capacity);
        }
        return Allocation{};
    }
    const VkDeviceSize needed{Common::AlignUp(size, alignment)};
    if (frame_reused) {
        frame_reused = false;
        using_overflow = false;
        scheduler.Wait(frame_ticks[frame_index]);
    }
    if (cursor + needed > chunk_capacity) {
        if (!using_overflow && chunk_cursor + 1 < chunks_per_frame) {
            ++chunk_cursor;
            cursor = 0;
        } else {
            // Tier 1: Advance to the oldest ring slot immediately if the GPU already finished it.
            const size_t next_frame = (frame_index + 1) % FRAMES_IN_FLIGHT;
            const u64 next_tick = frame_ticks[next_frame];
            bool switched = false;
            if (next_tick == 0 || scheduler.IsFree(next_tick)) {
                frame_index = next_frame;
                chunk_cursor = 0;
                using_overflow = false;
                cursor = 0;
                ++generation;
                switched = true;
            }
            // Tier 2: Reuse an already-free overflow chunk if available.
            if (!switched) {
                for (size_t i = 0; i < overflow_count; ++i) {
                    if (using_overflow && i == active_overflow_index) {
                        continue;
                    }
                    if (overflow_ticks[i] == 0 || scheduler.IsFree(overflow_ticks[i])) {
                        active_overflow_index = i;
                        using_overflow = true;
                        cursor = 0;
                        ++generation;
                        switched = true;
                        break;
                    }
                }
            }
            // Tier 3: Dynamically grow the descriptor buffer ring (bounded by MAX_OVERFLOW_CHUNKS).
            if (!switched && overflow_count < MAX_OVERFLOW_CHUNKS && TryAppendChunk()) {
                active_overflow_index = overflow_count++;
                using_overflow = true;
                cursor = 0;
                ++generation;
                switched = true;
                if (!warned_overflow_growth) {
                    warned_overflow_growth = true;
                    LOG_WARNING(Render_Vulkan,
                                "Descriptor buffer frame exhausted; dynamically grew ring "
                                "(overflow_chunks={}/{}, chunk_size={} bytes)",
                                overflow_count, MAX_OVERFLOW_CHUNKS, chunk_size);
                }
            }
            // Tier 4: Wait on the oldest in-flight frame slot instead of draining the whole GPU,
            // falling back to Finish() only if every slot was consumed in the current tick.
            if (!switched) {
                if (!warned_ring_wait) {
                    warned_ring_wait = true;
                    LOG_WARNING(Render_Vulkan,
                                "Descriptor buffer ring saturated ({} base + {} overflow chunks); "
                                "waiting for oldest frame slot to reclaim memory",
                                total_base_chunks, overflow_count);
                }
                if (next_tick < scheduler.CurrentTick()) {
                    scheduler.Wait(next_tick);
                    frame_index = next_frame;
                } else {
                    scheduler.Finish();
                }
                chunk_cursor = 0;
                using_overflow = false;
                cursor = 0;
                ++generation;
            }
        }
    }
    const size_t chunk = using_overflow ? (total_base_chunks + active_overflow_index)
                                        : (frame_index * chunks_per_frame + chunk_cursor);
    const VkDeviceSize offset{cursor};
    cursor += needed;
    TouchFrame(scheduler);
    return Allocation{
        .host = chunk_hosts[chunk] + offset,
        .offset = offset,
        .chunk = static_cast<u32>(chunk),
        .generation = generation,
    };
}

void DescriptorBufferRing::Flush(const Allocation& alloc, VkDeviceSize size) const noexcept {
    if (alloc.chunk >= chunks.size() || size == 0) {
        return;
    }
    const vk::Buffer& buffer = chunks[alloc.chunk];
    if (!buffer.IsHostCoherent()) {
        buffer.FlushRange(chunk_base_offsets[alloc.chunk] + alloc.offset,
                          Common::AlignUp(size, alignment));
    }
    if (needs_store_barrier) {
#if defined(__aarch64__)
        // Drain ARM64 write-combining stores to outer-shareable memory before Adreno/Turnip fetches
        // descriptors from a reused descriptor buffer offset.
        asm volatile("dsb oshst" ::: "memory");
#else
        std::atomic_thread_fence(std::memory_order_release);
#endif
    }
}

VkDescriptorBufferBindingInfoEXT DescriptorBufferRing::BindingInfo(u32 chunk) const noexcept {
    return VkDescriptorBufferBindingInfoEXT{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_BUFFER_BINDING_INFO_EXT,
        .pNext = nullptr,
        .address = chunk_addresses[chunk],
        .usage = VK_BUFFER_USAGE_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT |
                 VK_BUFFER_USAGE_SAMPLER_DESCRIPTOR_BUFFER_BIT_EXT,
    };
}

} // namespace Vulkan
