// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <variant>
#include <vector>
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {

inline std::atomic<u64> g_descriptor_resource_epoch{1};
inline std::atomic<u64> g_descriptor_resource_generation{1};

inline void BumpDescriptorResourceEpoch() noexcept {
    g_descriptor_resource_epoch.fetch_add(1, std::memory_order_relaxed);
}

[[nodiscard]] inline u64 DescriptorResourceEpoch() noexcept {
    return g_descriptor_resource_epoch.load(std::memory_order_relaxed);
}

/// Allocates a unique monotonic generation ID for a Vulkan descriptor resource (Image, ImageView,
/// Sampler, Buffer, or StagingBuffer) so descriptor reuse tracks only the resources actually bound
/// by a draw rather than invalidating every pipeline globally.
[[nodiscard]] inline u64 NextDescriptorResourceGeneration() noexcept {
    return g_descriptor_resource_generation.fetch_add(1, std::memory_order_relaxed);
}

class Device;
class Scheduler;

struct DescriptorAddress {
    VkDeviceAddress address;
    VkDeviceSize range;
    VkFormat format;
};

union DescriptorUpdateEntry {
    DescriptorUpdateEntry() noexcept {
        std::memset(this, 0, sizeof(*this));
    }
    DescriptorUpdateEntry(VkDescriptorImageInfo image_) noexcept : DescriptorUpdateEntry() {
        image = image_;
    }
    DescriptorUpdateEntry(VkDescriptorBufferInfo buffer_) noexcept : DescriptorUpdateEntry() {
        buffer = buffer_;
    }
    DescriptorUpdateEntry(VkBufferView texel_buffer_) noexcept : DescriptorUpdateEntry() {
        texel_buffer = texel_buffer_;
    }
    DescriptorUpdateEntry(DescriptorAddress address_) noexcept : DescriptorUpdateEntry() {
        address = address_;
    }
    std::monostate empty;
    VkDescriptorImageInfo image;
    VkDescriptorBufferInfo buffer;
    VkBufferView texel_buffer;
    DescriptorAddress address;
};

class UpdateDescriptorQueue final {
    // This should be plenty for the vast majority of cases. Most desktop platforms only
    // provide up to 3 swapchain images.
    static constexpr size_t FRAMES_IN_FLIGHT = 8;

public:
#ifdef __ANDROID__
    static constexpr size_t GUEST_FRAME_PAYLOAD_SIZE = 0x40000;
    static constexpr size_t MAX_CHUNKS_PER_FRAME = 8;
#else
    static constexpr size_t GUEST_FRAME_PAYLOAD_SIZE = 0x80000;
    static constexpr size_t MAX_CHUNKS_PER_FRAME = 16;
#endif
    static constexpr size_t COMPUTE_FRAME_PAYLOAD_SIZE = 0x20000;
    static constexpr size_t LOW_RAM_GUEST_FRAME_PAYLOAD_SIZE = 0x10000;
    static constexpr size_t LOW_RAM_COMPUTE_FRAME_PAYLOAD_SIZE = 0x2000;

    [[nodiscard]] static size_t GuestFramePayloadSize(const Device& device) noexcept;
    [[nodiscard]] static size_t ComputeFramePayloadSize(const Device& device) noexcept;

    explicit UpdateDescriptorQueue(const Device& device_, size_t frame_payload_size_,
                                   bool supports_descriptor_buffer_ = false);
    ~UpdateDescriptorQueue();

    [[nodiscard]] bool UsesDescriptorBuffer() const noexcept {
        return use_descriptor_buffer;
    }

    void TickFrame();
    void Acquire(Scheduler& scheduler, size_t required_entries = 0,
                 bool use_descriptor_buffer_ = false);

    const DescriptorUpdateEntry* UpdateData() const noexcept {
        return upload_start;
    }

    [[nodiscard]] u64 ResourceSignature() const noexcept {
        return resource_signature;
    }

    void AddSampledImage(VkImageView image_view, VkSampler sampler, u64 image_gen = 0,
                         u64 sampler_gen = 0) {
        MixResourceGeneration(image_gen);
        MixResourceGeneration(sampler_gen);
        *(payload_cursor++) = VkDescriptorImageInfo{
            .sampler = sampler,
            .imageView = image_view,
            .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
        };
    }

    void AddImage(VkImageView image_view, u64 image_gen = 0) {
        MixResourceGeneration(image_gen);
        *(payload_cursor++) = VkDescriptorImageInfo{
            .sampler = VK_NULL_HANDLE,
            .imageView = image_view,
            .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
        };
    }

    void AddBuffer(VkBuffer buffer, VkDeviceSize offset, VkDeviceSize size) {
        MixResourceGeneration(0);
        *(payload_cursor++) = VkDescriptorBufferInfo{
            .buffer = buffer,
            .offset = offset,
            .range = (size == 0) ? VK_WHOLE_SIZE : size,
        };
    }

    void AddBuffer(VkBuffer buffer, VkDeviceAddress base_address, VkDeviceSize offset,
                   VkDeviceSize size, u64 buffer_gen = 0) {
        MixResourceGeneration(buffer_gen);
        if (!use_descriptor_buffer) {
            *(payload_cursor++) = VkDescriptorBufferInfo{
                .buffer = buffer,
                .offset = offset,
                .range = (size == 0) ? VK_WHOLE_SIZE : size,
            };
            return;
        }
        *(payload_cursor++) = DescriptorAddress{
            .address = base_address == 0 ? 0 : base_address + offset,
            .range = (base_address == 0 || size == 0) ? VK_WHOLE_SIZE : size,
            .format = VK_FORMAT_UNDEFINED,
        };
    }

    void AddTexelBuffer(VkBufferView texel_buffer, u64 buffer_gen = 0) {
        MixResourceGeneration(buffer_gen);
        *(payload_cursor++) = texel_buffer;
    }

    void AddTexelBuffer(VkBufferView texel_buffer, VkDeviceAddress base_address,
                        VkDeviceSize offset, VkDeviceSize size, VkFormat format,
                        u64 buffer_gen = 0) {
        if (!use_descriptor_buffer) {
            AddTexelBuffer(texel_buffer, buffer_gen);
            return;
        }
        MixResourceGeneration(buffer_gen);
        *(payload_cursor++) = DescriptorAddress{
            .address = base_address == 0 ? 0 : base_address + offset,
            .range = base_address == 0 ? VK_WHOLE_SIZE : size,
            .format = format,
        };
    }

private:
    static constexpr u64 RESOURCE_SIGNATURE_SEED = 0x9E3779B97F4A7C15ULL;

    void MixResourceGeneration(u64 gen) noexcept {
        u64 z = gen + 0x9E3779B97F4A7C15ULL;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        z ^= z >> 31;
        resource_signature ^=
            z + 0x9E3779B97F4A7C15ULL + (resource_signature << 6) + (resource_signature >> 2);
    }

    struct FrameSlot {
        std::vector<std::unique_ptr<DescriptorUpdateEntry[]>> chunks;
        size_t chunk_index{0};
        u32 quiet_frames{0};
    };

    const Device& device;
    const size_t frame_payload_size;
    const bool supports_descriptor_buffer;
    bool use_descriptor_buffer{false};
    size_t frame_index{0};
    u64 resource_signature{RESOURCE_SIGNATURE_SEED};
    DescriptorUpdateEntry* payload_cursor = nullptr;
    DescriptorUpdateEntry* payload_start = nullptr;
    const DescriptorUpdateEntry* upload_start = nullptr;
    std::array<FrameSlot, FRAMES_IN_FLIGHT> frame_slots{};
};

// TODO: should these be separate classes instead?
using GuestDescriptorQueue = UpdateDescriptorQueue;
using ComputePassDescriptorQueue = UpdateDescriptorQueue;

} // namespace Vulkan
