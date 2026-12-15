// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <vector>

#include "common/alignment.h"
#include "common/common_types.h"
#include "video_core/vulkan_common/vulkan_memory_allocator.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {

class Device;
class Scheduler;

class DescriptorBufferRing final {
    static constexpr size_t FRAMES_IN_FLIGHT = 8;
    static constexpr size_t MAX_OVERFLOW_CHUNKS = 8;
    static constexpr VkDeviceSize TILER_FRAME_SIZE = 6 * 1024 * 1024;
    static constexpr VkDeviceSize DESKTOP_FRAME_SIZE = 8 * 1024 * 1024;

public:
    explicit DescriptorBufferRing(const Device& device_, MemoryAllocator& memory_allocator_);
    ~DescriptorBufferRing();

    struct Allocation {
        u8* host{};
        VkDeviceSize offset{};
        u32 chunk{};
        u64 generation{};
    };

    [[nodiscard]] u64 CurrentGeneration() const noexcept {
        return generation;
    }

    [[nodiscard]] VkDeviceSize ChunkCapacity() const noexcept {
        return chunk_capacity;
    }

    void TouchFrame(Scheduler& scheduler);

    [[nodiscard]] bool CanAllocate(VkDeviceSize size) const noexcept {
        return !chunks.empty() && Common::AlignUp(size, alignment) <= chunk_capacity;
    }

    void TickFrame();

    [[nodiscard]] Allocation Allocate(Scheduler& scheduler, VkDeviceSize size);

    /// Ensures descriptor bytes written by the CPU into `alloc` are visible to the GPU (flushes
    /// non-coherent ranges via VMA and emits a store barrier for ARM64/Turnip write-combining).
    void Flush(const Allocation& alloc, VkDeviceSize size) const noexcept;

    [[nodiscard]] VkDescriptorBufferBindingInfoEXT BindingInfo(u32 chunk) const noexcept;

    [[nodiscard]] bool IsValid() const noexcept {
        return !chunks.empty();
    }

private:
    [[nodiscard]] bool TryAppendChunk();

    const Device& device;
    MemoryAllocator& memory_allocator;
    std::vector<vk::Buffer> chunks;
    std::vector<VkDeviceAddress> chunk_addresses;
    std::vector<u8*> chunk_hosts;
    std::vector<VkDeviceSize> chunk_base_offsets;
    bool needs_store_barrier{};
    VkDeviceSize alignment{1};
    VkDeviceSize chunk_size{};
    VkDeviceSize chunk_capacity{};
    size_t chunks_per_frame{};
    size_t total_base_chunks{};
    size_t frame_index{};
    size_t chunk_cursor{};
    VkDeviceSize cursor{};
    u64 generation{1};
    std::array<u64, FRAMES_IN_FLIGHT> frame_ticks{};
    std::array<u64, MAX_OVERFLOW_CHUNKS> overflow_ticks{};
    size_t overflow_count{};
    size_t active_overflow_index{};
    bool using_overflow{};
    bool frame_reused{};
    bool warned_overflow_growth{};
    bool warned_ring_wait{};
    bool warned_oversized_alloc{};
};

} // namespace Vulkan
