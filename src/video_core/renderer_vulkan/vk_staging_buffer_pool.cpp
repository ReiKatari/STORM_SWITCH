// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2022 yuzu Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <utility>
#include <vector>

#include <fmt/ranges.h>

#include "common/alignment.h"
#include "common/assert.h"
#include "common/bit_util.h"
#include "common/common_types.h"
#include "common/literals.h"
#include "common/logging.h"
#include "common/memory_detect.h"
#include "common/settings.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_staging_buffer_pool.h"
#include "video_core/renderer_vulkan/vk_update_descriptor.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {
namespace {

using namespace Common::Literals;

// Maximum potential alignment of a Vulkan buffer
constexpr VkDeviceSize MAX_ALIGNMENT = 256;

// Stream buffer size in bytes
// *NIX drivers are more sensitive to increased buffers for streaming.
// Windows ones however, can intake bigger buffers and generally do not OOM.
// - GTX 960 on Windows will not OOM with 256mib
// - GT 1030 on ^NIX will OOM with 256mib
#if defined(__ANDROID__)
constexpr VkDeviceSize DEFAULT_STREAM_BUFFER_SIZE = 32_MiB;
#else
constexpr VkDeviceSize DEFAULT_STREAM_BUFFER_SIZE = 64_MiB;
#endif
constexpr VkDeviceSize SCENE_UPLOAD_WATERMARK_BYTES = 256_MiB;
constexpr VkDeviceSize LOW_RAM_SCENE_UPLOAD_WATERMARK_BYTES = 32_MiB;

[[nodiscard]] bool IsLowRamStagingHost(const Device& device) noexcept {
    if (device.IsLowRamAndroid()) {
        return true;
    }
    const u64 host_ram = Common::GetMemInfo().TotalPhysicalMemory;
    return host_ram > 0 && host_ram <= (4608ULL * 1024ULL * 1024ULL);
}

[[nodiscard]] VkDeviceSize EffectiveSceneUploadWatermark(const Device& device) noexcept {
    return IsLowRamStagingHost(device) ? LOW_RAM_SCENE_UPLOAD_WATERMARK_BYTES
                                       : SCENE_UPLOAD_WATERMARK_BYTES;
}

bool ShouldLimitSceneUploadMemory(const Device& device) {
    switch (Settings::values.limit_scene_upload_memory.GetValue()) {
    case Settings::SceneUploadMemoryLimit::Off:
        return false;
    case Settings::SceneUploadMemoryLimit::On:
        return true;
    case Settings::SceneUploadMemoryLimit::Auto:
    default:
        // Enable upload memory limiting for ALL Switch 1 & Switch 2 games on <= 4.5 GiB RAM.
        if (IsLowRamStagingHost(device)) {
            return true;
        }
        if (Settings::GetCurrentProgramID() == 0x0400486024DEC000ULL) {
            return true;
        }
        if (!Settings::IsCurrentProgramSwitch2()) {
            return false;
        }
        const u64 host_ram = Common::GetMemInfo().TotalPhysicalMemory;
        const u64 vram = device.GetDeviceLocalMemory();
        return (host_ram > 0 && host_ram < 12_GiB) || (vram > 0 && vram <= 8_GiB);
    }
}

size_t GetStreamBufferSize(const Device& device) {
    const u64 device_vram = device.GetDeviceLocalMemory();
    const u64 host_ram = Common::GetMemInfo().TotalPhysicalMemory;
    const bool is_low_ram = IsLowRamStagingHost(device);
    VkDeviceSize target_size = DEFAULT_STREAM_BUFFER_SIZE;
    if (is_low_ram) {
        target_size = 8_MiB;
    } else {
#if defined(__ANDROID__)
        if (device_vram >= 12_GiB) {
            target_size = 64_MiB;
        } else {
            target_size = 32_MiB;
        }
#else
        if (device_vram >= 12_GiB && (host_ram == 0 || host_ram >= 16_GiB)) {
            target_size = 128_MiB;
        } else if (device_vram > 0 && device_vram <= 4_GiB) {
            target_size = 32_MiB;
        } else {
            target_size = 64_MiB;
        }
#endif
    }
    if (!device.HasDebuggingToolAttached()) {
        return target_size;
    }

    VkDeviceSize size{0};
    bool has_device_local_host_visible_heap{};
    ForEachDeviceLocalHostVisibleHeap(device, [&size, &has_device_local_host_visible_heap](
                                                  size_t index, VkMemoryHeap& heap) {
        has_device_local_host_visible_heap = true;
        size = (std::max)(size, heap.size);
    });
    if (has_device_local_host_visible_heap) {
        // If rebar is not supported, cut the max heap size to 40%. This will allow 2 captures to be
        // loaded at the same time in RenderDoc. If rebar is supported, this shouldn't be an issue
        // as the heap will be much larger.
        if (size <= target_size) {
            size = size * 40 / 100;
        }
    } else {
        size = target_size;
    }
    return (std::min)(Common::AlignUp(size, MAX_ALIGNMENT), target_size);
}
} // Anonymous namespace

StagingBufferPool::StagingBufferPool(const Device& device_, MemoryAllocator& memory_allocator_,
                                     Scheduler& scheduler_)
    : device{device_}, memory_allocator{memory_allocator_}, scheduler{scheduler_},
      stream_buffer_size{GetStreamBufferSize(device)},
      stream_rings{StreamRing<NUM_SYNCS>{stream_buffer_size, MAX_ALIGNMENT},
                   StreamRing<NUM_SYNCS>{stream_buffer_size, MAX_ALIGNMENT}} {
    VkBufferCreateInfo stream_ci = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .size = stream_buffer_size,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
                 VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                 VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
    };
    if (device.IsExtTransformFeedbackSupported()) {
        stream_ci.usage |= VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT;
    }
    if (device.IsBufferDeviceAddressSupported()) {
        stream_ci.usage |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    }
    const u64 host_ram_bytes = Common::GetMemInfo().TotalPhysicalMemory;
    double_buffered_stream = !IsLowRamStagingHost(device) && (host_ram_bytes == 0 || host_ram_bytes >= 8_GiB);
    const size_t ring_count = double_buffered_stream ? 2U : 1U;
    for (size_t i = 0; i < ring_count; ++i) {
        stream_buffers[i] = memory_allocator.CreateBuffer(stream_ci, MemoryUsage::Stream);
        stream_buffer_generations[i] = NextDescriptorResourceGeneration();
        if (device.HasDebuggingToolAttached()) {
            stream_buffers[i].SetObjectNameEXT(i == 0 ? "Stream Buffer" : "Stream Buffer B");
        }
        if (device.IsBufferDeviceAddressSupported()) {
            stream_buffer_addresses[i] = device.GetLogical().GetBufferDeviceAddress(*stream_buffers[i]);
        }
        stream_pointers[i] = stream_buffers[i].Mapped();
        ASSERT_MSG(!stream_pointers[i].empty(), "Stream buffer must be host visible!");
    }
    if (!double_buffered_stream) {
        stream_buffer_generations[1] = stream_buffer_generations[0];
    }
}

StagingBufferPool::~StagingBufferPool() = default;

StagingBufferRef StagingBufferPool::Request(size_t size, MemoryUsage usage, bool deferred) {
    if (size == 0) {
        return StagingBufferRef{};
    }
    if (!deferred && usage == MemoryUsage::Upload && size <= stream_rings[0].MaxRequestSize()) {
        return GetStreamBuffer(size);
    }
    return GetStagingBuffer(size, usage, deferred);
}

std::optional<StagingBufferRef> StagingBufferPool::TryRequestFastUpload(size_t size) {
    if (size == 0) {
        return std::nullopt;
    }
    if (size <= stream_rings[0].MaxRequestSize()) {
        if (const auto ref = TryGetStreamBuffer(size)) {
            return ref;
        }
    }
    return TryGetReservedBuffer(size, MemoryUsage::Upload, false);
}

void StagingBufferPool::FreeDeferred(StagingBufferRef& ref) {
    auto& entries = GetCache(ref.usage)[ref.log2_level].entries;
    const auto is_this_one = [&ref](const StagingBuffer& entry) {
        return entry.index == ref.index;
    };
    auto it = std::find_if(entries.begin(), entries.end(), is_this_one);
    ASSERT(it != entries.end());
    ASSERT(it->deferred);
    it->tick = scheduler.CurrentTick();
    it->deferred = false;
}

void StagingBufferPool::TickFrame() {
    current_delete_level = (current_delete_level + 1) % NUM_LEVELS;
    if (double_buffered_stream) {
        active_stream_index ^= 1U;
    }

    ReleaseCache(MemoryUsage::DeviceLocal);
    ReleaseCache(MemoryUsage::Upload);
    ReleaseCache(MemoryUsage::Download);

    // Reclaim large completed host staging buffers on Switch 2 bursts or when
    // limit_scene_upload_memory is active. On <= 4.5 GiB RAM reclaim completed buffers >= 256 KiB.
    const bool is_low_ram = IsLowRamStagingHost(device);
    const bool limit_uploads = ShouldLimitSceneUploadMemory(device);
    const VkDeviceSize watermark_bytes = EffectiveSceneUploadWatermark(device);
    if (Settings::IsCurrentProgramSwitch2() || limit_uploads) {
#ifdef __ANDROID__
        const size_t reclaim_start_level = is_low_ram ? 18 : (limit_uploads ? 22 : 23);
#else
        const size_t reclaim_start_level = is_low_ram ? 18 : (limit_uploads ? 22 : 25);
#endif
        for (size_t i = reclaim_start_level; i < NUM_LEVELS; ++i) {
            ReleaseLevel(upload_cache, i, true, !limit_uploads && !is_low_ram);
        }
        for (size_t i = 16; i < NUM_LEVELS; ++i) {
            ReleaseLevel(download_cache, i, true, !is_low_ram && i < reclaim_start_level);
        }
    }
    if (limit_uploads) {
        u64 total_upload_bytes = 0;
        for (size_t i = 0; i < NUM_LEVELS; ++i) {
            total_upload_bytes += static_cast<u64>(upload_cache[i].entries.size()) * (1ULL << i);
        }
        for (size_t i = NUM_LEVELS; i > 0 && total_upload_bytes > watermark_bytes; --i) {
            const size_t level = i - 1;
            const size_t before_count = upload_cache[level].entries.size();
            ReleaseLevel(upload_cache, level, true, false);
            const size_t after_count = upload_cache[level].entries.size();
            if (before_count > after_count) {
                const u64 freed = static_cast<u64>(before_count - after_count) * (1ULL << level);
                total_upload_bytes =
                    total_upload_bytes > freed ? (total_upload_bytes - freed) : 0ULL;
            }
        }
    }

    // Trim idle buffers periodically across all levels to prevent unbounded growth
    if (current_delete_level == 0) {
        TrimUnusedBuffers();
    }
}

std::optional<StagingBufferRef> StagingBufferPool::TryGetStreamBuffer(size_t size) {
    u64 gpu_tick = scheduler.GetMasterSemaphore().KnownGpuTick();
    auto& active_ring = stream_rings[active_stream_index];
    std::optional<size_t> offset = active_ring.Allocate(
        size, scheduler.CurrentTick(), [gpu_tick](u64 tick) { return gpu_tick >= tick; });
    if (!offset) {
        scheduler.GetMasterSemaphore().Refresh();
        gpu_tick = scheduler.GetMasterSemaphore().KnownGpuTick();
        offset = active_ring.Allocate(
            size, scheduler.CurrentTick(), [gpu_tick](u64 tick) { return gpu_tick >= tick; });
    }
    if (!offset) {
        return std::nullopt;
    }
    const size_t idx = active_stream_index;
    return StagingBufferRef{
        .buffer = *stream_buffers[idx],
        .device_address = stream_buffer_addresses[idx],
        .offset = static_cast<VkDeviceSize>(*offset),
        .mapped_span = stream_pointers[idx].subspan(*offset, size),
        .usage{},
        .log2_level{},
        .index{},
        .descriptor_generation = stream_buffer_generations[idx],
    };
}

StagingBufferRef StagingBufferPool::GetStreamBuffer(size_t size) {
    if (const auto ref = TryGetStreamBuffer(size)) {
        return *ref;
    }
    // Avoid waiting for the previous usages to be free
    return GetStagingBuffer(size, MemoryUsage::Upload);
}

StagingBufferRef StagingBufferPool::GetStagingBuffer(size_t size, MemoryUsage usage,
                                                     bool deferred) {
    if (const std::optional<StagingBufferRef> ref = TryGetReservedBuffer(size, usage, deferred)) {
        return *ref;
    }
    return CreateStagingBuffer(size, usage, deferred);
}

std::optional<StagingBufferRef> StagingBufferPool::TryGetReservedBuffer(size_t size,
                                                                        MemoryUsage usage,
                                                                        bool deferred) {
    const auto log2_level = Common::Log2Ceil(size);
    if (log2_level >= NUM_LEVELS) {
        return std::nullopt;
    }
    StagingBuffers& cache_level = GetCache(usage)[log2_level];

    const auto is_free = [this](const StagingBuffer& entry) {
        return !entry.deferred && scheduler.IsFree(entry.tick);
    };
    auto& entries = cache_level.entries;
    const auto hint_it = entries.begin() + cache_level.iterate_index;
    auto it = std::find_if(entries.begin() + cache_level.iterate_index, entries.end(), is_free);
    if (it == entries.end()) {
        it = std::find_if(entries.begin(), hint_it, is_free);
        if (it == hint_it) {
            return std::nullopt;
        }
    }
    cache_level.iterate_index = std::distance(entries.begin(), it) + 1;
    it->tick = deferred ? (std::numeric_limits<u64>::max)() : scheduler.CurrentTick();
    ASSERT(!it->deferred);
    it->deferred = deferred;
    return it->Ref();
}

StagingBufferRef StagingBufferPool::CreateStagingBuffer(size_t size, MemoryUsage usage, bool deferred) {
    auto const log2_size_64 = Common::Log2Ceil<u64>(static_cast<u64>((std::max<size_t>)(size, 1)));
    if (log2_size_64 >= NUM_LEVELS) {
        LOG_ERROR(Render_Vulkan, "Requested staging buffer size exceeds max levels: {}", size);
        return StagingBufferRef{};
    }
    auto const log2_size = static_cast<u32>(log2_size_64);
    if (usage == MemoryUsage::Upload && ShouldLimitSceneUploadMemory(device)) {
        const VkDeviceSize watermark_bytes = EffectiveSceneUploadWatermark(device);
        u64 total_upload_bytes = 0;
        for (size_t i = 0; i < NUM_LEVELS; ++i) {
            total_upload_bytes += static_cast<u64>(upload_cache[i].entries.size()) * (1ULL << i);
        }
        const u64 needed = 1ULL << log2_size;
        if (total_upload_bytes + needed > watermark_bytes) {
            for (size_t i = NUM_LEVELS;
                 i > 0 && total_upload_bytes + needed > watermark_bytes; --i) {
                const size_t level = i - 1;
                const size_t before_count = upload_cache[level].entries.size();
                ReleaseLevel(upload_cache, level, true, false);
                const size_t after_count = upload_cache[level].entries.size();
                if (before_count > after_count) {
                    const u64 freed =
                        static_cast<u64>(before_count - after_count) * (1ULL << level);
                    total_upload_bytes =
                        total_upload_bytes > freed ? (total_upload_bytes - freed) : 0ULL;
                }
            }
        }
    }
    VkBufferCreateInfo buffer_ci = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .size = 1ULL << log2_size,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                 VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                 VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                 VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
    };
    if (device.IsExtTransformFeedbackSupported()) {
        buffer_ci.usage |= VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT;
    }
    if (device.IsBufferDeviceAddressSupported()) {
        buffer_ci.usage |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    }
    vk::Buffer buffer;
    auto try_create = [&]() -> bool {
        try {
            buffer = memory_allocator.CreateBuffer(buffer_ci, usage);
            return static_cast<bool>(buffer);
        } catch (const vk::Exception&) {
            buffer.reset();
            return false;
        }
    };
    if (!try_create()) {
        LOG_WARNING(Render_Vulkan,
                    "Staging buffer allocation failed for size {}; purging unused buffers and retrying",
                    size);
        PurgeAllUnusedBuffers();
        if (const auto reserved = TryGetReservedBuffer(size, usage, deferred)) {
            return *reserved;
        }
        if (!try_create() && !scheduler.IsLost()) {
            // F-03: Flush and drain in-flight GPU ticks so stream ring and completed staging
            // buffers can be reclaimed without recursing back into GetStreamBuffer -> GetStagingBuffer.
            LOG_WARNING(Render_Vulkan,
                        "Staging buffer retry failed for size {}; finishing GPU queue to reclaim staging memory",
                        size);
            scheduler.Finish();
            PurgeAllUnusedBuffers();
            if (!deferred && usage == MemoryUsage::Upload && size <= stream_rings[0].MaxRequestSize()) {
                if (const auto stream_ref = TryGetStreamBuffer(size)) {
                    return *stream_ref;
                }
            }
            if (const auto reserved = TryGetReservedBuffer(size, usage, deferred)) {
                return *reserved;
            }
            if (!try_create()) {
                LOG_ERROR(Render_Vulkan,
                          "Staging buffer allocation failed after GPU drain for size {} bytes",
                          size);
                return StagingBufferRef{};
            }
        }
    }
    if (!buffer) {
        return StagingBufferRef{};
    }
    if (device.HasDebuggingToolAttached()) {
        ++buffer_index;
        buffer.SetObjectNameEXT(fmt::format("Staging Buffer {}", buffer_index).c_str());
    }
    const std::span<u8> mapped_span = buffer.Mapped();
    const VkDeviceAddress buffer_address =
        device.IsBufferDeviceAddressSupported()
            ? device.GetLogical().GetBufferDeviceAddress(*buffer)
            : VkDeviceAddress{};
    StagingBuffer& entry = GetCache(usage)[log2_size].entries.emplace_back(StagingBuffer{
        .buffer = std::move(buffer),
        .device_address = buffer_address,
        .mapped_span = mapped_span,
        .usage = usage,
        .log2_level = log2_size,
        .index = unique_ids++,
        .descriptor_generation = NextDescriptorResourceGeneration(),
        .tick = deferred ? (std::numeric_limits<u64>::max)() : scheduler.CurrentTick(),
        .deferred = deferred,
    });
    return entry.Ref();
}

StagingBufferPool::StagingBuffersCache& StagingBufferPool::GetCache(MemoryUsage usage) {
    switch (usage) {
    case MemoryUsage::DeviceLocal:
        return device_local_cache;
    case MemoryUsage::Upload:
        return upload_cache;
    case MemoryUsage::Download:
        return download_cache;
    default:
        ASSERT_MSG(false, "Invalid memory usage={}", usage);
        return upload_cache;
    }
}

void StagingBufferPool::ReleaseCache(MemoryUsage usage) {
    ReleaseLevel(GetCache(usage), current_delete_level);
}

void StagingBufferPool::TrimUnusedBuffers() {
    const bool is_low_ram = IsLowRamStagingHost(device);
    for (size_t i = 0; i < NUM_LEVELS; ++i) {
#ifdef __ANDROID__
        const bool keep_one_warm = is_low_ram ? (i < 18) : (i <= 20);
#else
        const bool keep_one_warm = is_low_ram ? (i < 18) : (i <= 22);
#endif
        ReleaseLevel(device_local_cache, i, true, keep_one_warm);
        ReleaseLevel(upload_cache, i, true, keep_one_warm);
        ReleaseLevel(download_cache, i, true, keep_one_warm);
    }
}

void StagingBufferPool::PurgeAllUnusedBuffers() {
    for (size_t i = 0; i < NUM_LEVELS; ++i) {
        ReleaseLevel(device_local_cache, i, true, false);
        ReleaseLevel(upload_cache, i, true, false);
        ReleaseLevel(download_cache, i, true, false);
    }
}

void StagingBufferPool::ReleaseLevel(StagingBuffersCache& cache, size_t log2, bool force_all,
                                     bool keep_one_warm) {
    if (log2 >= NUM_LEVELS) {
        return;
    }
    auto& staging = cache[log2];
    auto& entries = staging.entries;
    if (entries.empty()) {
        return;
    }

    const auto is_deletable = [this](const StagingBuffer& entry) {
        return !entry.deferred && scheduler.IsFree(entry.tick);
    };

    if (force_all) {
        if (keep_one_warm) {
            bool kept_one = false;
            entries.erase(std::remove_if(entries.begin(), entries.end(),
                                         [&](const StagingBuffer& entry) {
                                             if (!is_deletable(entry)) {
                                                 return false;
                                             }
                                             if (!kept_one) {
                                                 kept_one = true;
                                                 return false;
                                             }
                                             return true;
                                         }),
                          entries.end());
        } else {
            entries.erase(std::remove_if(entries.begin(), entries.end(), is_deletable),
                          entries.end());
        }
        staging.delete_index = 0;
        staging.iterate_index = 0;
    } else {
        constexpr size_t deletions_per_tick = 16;
        const size_t old_size = entries.size();
        const size_t begin_offset = staging.delete_index;
        const size_t end_offset = (std::min)(begin_offset + deletions_per_tick, old_size);
        const auto begin = entries.begin() + begin_offset;
        const auto end = entries.begin() + end_offset;
        entries.erase(std::remove_if(begin, end, is_deletable), end);

        const size_t new_size = entries.size();
        staging.delete_index = (begin_offset + deletions_per_tick >= new_size) ? 0 : begin_offset + deletions_per_tick;
        if (staging.iterate_index > new_size) {
            staging.iterate_index = 0;
        }
    }
}

} // namespace Vulkan
