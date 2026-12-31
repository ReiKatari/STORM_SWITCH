// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <cstring>
#include <span>
#include <vector>

#include "common/alignment.h"
#include "common/compat_registry.h"
#include "video_core/nx2.h"
#include "video_core/buffer_cache/buffer_cache_base.h"
#include "video_core/renderer_vulkan/vk_buffer_cache.h"

#include "video_core/renderer_vulkan/maxwell_to_vk.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_staging_buffer_pool.h"
#include "video_core/renderer_vulkan/vk_update_descriptor.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_memory_allocator.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"
#include "video_core/texture_cache/util.h"

namespace Vulkan {
namespace {
bool HasDisabledBufferUsageTracking() noexcept {
    return Common::Compat::HasQuirk(Settings::GetCurrentProgramID(),
                                    Common::Compat::Quirk::DisableBufferUsageTracking);
}

VkBufferCopy MakeBufferCopy(const VideoCommon::BufferCopy& copy) {
    return VkBufferCopy{
        .srcOffset = copy.src_offset,
        .dstOffset = copy.dst_offset,
        .size = copy.size,
    };
}

VkIndexType IndexTypeFromNumElements(const Device& device, u32 num_elements) {
    if (num_elements <= 0xff && device.IsExtIndexTypeUint8Supported()) {
        return VK_INDEX_TYPE_UINT8_EXT;
    }
    if (num_elements <= 0xffff) {
        return VK_INDEX_TYPE_UINT16;
    }
    return VK_INDEX_TYPE_UINT32;
}

size_t BytesPerIndex(VkIndexType index_type) {
    switch (index_type) {
    case VK_INDEX_TYPE_UINT8_EXT:
        return 1;
    case VK_INDEX_TYPE_UINT16:
        return 2;
    case VK_INDEX_TYPE_UINT32:
        return 4;
    default:
        ASSERT_MSG(false, "Invalid index type={}", index_type);
        return 1;
    }
}

vk::Buffer CreateBuffer(const Device& device, const MemoryAllocator& memory_allocator, u64 size) {
    VkBufferUsageFlags flags =
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
        VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT |
        VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
        VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
        VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    if (device.IsExtTransformFeedbackSupported()) {
        flags |= VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT;
    }
    if (device.IsExtConditionalRendering()) {
        flags |= VK_BUFFER_USAGE_CONDITIONAL_RENDERING_BIT_EXT;
    }
    if (device.IsBufferDeviceAddressSupported()) {
        flags |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    }
    const VkBufferCreateInfo buffer_ci = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .size = size,
        .usage = flags,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
    };
    return memory_allocator.CreateBuffer(buffer_ci, MemoryUsage::DeviceLocal);
}
} // Anonymous namespace

Buffer::Buffer(BufferCacheRuntime& runtime, VideoCommon::NullBufferParams null_params)
    : VideoCommon::BufferBase(null_params), scheduler{&runtime.scheduler}, tracker{4096} {
    device = &runtime.device;
    buffer = runtime.CreateNullBuffer();
    is_null = true;
    if (device->IsBufferDeviceAddressSupported()) {
        device_address = device->GetLogical().GetBufferDeviceAddress(*buffer);
    }
}

Buffer::Buffer(BufferCacheRuntime& runtime, DAddr cpu_addr_, u64 size_bytes_)
    : VideoCommon::BufferBase(cpu_addr_, size_bytes_), device{&runtime.device},
      scheduler{&runtime.scheduler},
      buffer{CreateBuffer(*device, runtime.memory_allocator, SizeBytes())}, tracker{SizeBytes()},
      track_usage{!Settings::values.disable_buffer_reorder && !Settings::IsCurrentProgramSwitch2() &&
                  !HasDisabledBufferUsageTracking()} {
    if (runtime.device.HasDebuggingToolAttached()) {
        buffer.SetObjectNameEXT(fmt::format("Buffer {:#x}", CpuAddr()).c_str());
    }
    if (device->IsBufferDeviceAddressSupported()) {
        device_address = device->GetLogical().GetBufferDeviceAddress(*buffer);
    }
}

Buffer::~Buffer() {
    if (*buffer != VK_NULL_HANDLE) {
        BumpDescriptorResourceEpoch();
    }
}

void Buffer::MarkUsage(u64 offset, u64 size) noexcept {
    const u64 stamp_tick = scheduler->CurrentTick();
    if (last_usage_tick == stamp_tick &&
        (!track_usage || (last_marked_offset == offset && last_marked_size == size))) {
        return;
    }
    if (track_usage) {
        tracker.Track(offset, size);
        last_marked_offset = offset;
        last_marked_size = size;
    }
    last_usage_tick = stamp_tick;
}

VkBufferView Buffer::View(u32 offset, u32 size, VideoCore::Surface::PixelFormat format) {
    if (!device) {
        // Null buffer supported, return a null descriptor
        return VK_NULL_HANDLE;
    } else if (is_null) {
        // Null buffer not supported, adjust offset and size
        offset = 0;
        size = 0;
    }
    const auto it{std::ranges::find_if(views, [offset, size, format](const BufferView& view) {
        return offset == view.offset && size == view.size && format == view.format;
    })};
    if (it != views.end()) {
        return *it->handle;
    }
    views.push_back({
        .offset = offset,
        .size = size,
        .format = format,
        .handle = device->GetLogical().CreateBufferView({
            .sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .buffer = *buffer,
            .format = MaxwellToVK::SurfaceFormat(*device, FormatType::Buffer, false, format).format,
            .offset = offset,
            .range = (size == 0) ? VK_WHOLE_SIZE : static_cast<VkDeviceSize>(size),
        }),
    });
    return *views.back().handle;
}

class QuadIndexBuffer {
public:
    QuadIndexBuffer(const Device& device_, MemoryAllocator& memory_allocator_,
                    Scheduler& scheduler_, StagingBufferPool& staging_pool_)
        : device{device_}, memory_allocator{memory_allocator_}, scheduler{scheduler_},
          staging_pool{staging_pool_} {}

    virtual ~QuadIndexBuffer() = default;

    void UpdateBuffer(u32 num_indices_) {
        if (num_indices_ <= num_indices) {
            return;
        }

        while (!retired_buffers.empty() && scheduler.IsFree(retired_buffers.front().first)) {
            retired_buffers.erase(retired_buffers.begin());
        }
        if (buffer) {
            retired_buffers.emplace_back(scheduler.CurrentTick(), std::move(buffer));
        }

        num_indices = (std::max)(num_indices_, num_indices + num_indices / 2);
        index_type = IndexTypeFromNumElements(device, num_indices);

        const u32 num_quads = GetQuadsNum(num_indices);
        const u32 num_triangle_indices = num_quads * 6;
        const u32 num_first_offset_copies = GetFirstOffsetCopies();
        const size_t bytes_per_index = BytesPerIndex(index_type);
        const size_t size_bytes = num_triangle_indices * bytes_per_index * num_first_offset_copies;
        const VkBufferCreateInfo buffer_ci = {
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .size = size_bytes,
            .usage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .queueFamilyIndexCount = 0,
            .pQueueFamilyIndices = nullptr,
        };
        buffer = memory_allocator.CreateBuffer(buffer_ci, MemoryUsage::DeviceLocal);
        if (device.HasDebuggingToolAttached()) {
            buffer.SetObjectNameEXT("Quad LUT");
        }

        const bool host_visible = buffer.IsHostVisible();
        const StagingBufferRef staging = [&] {
            if (host_visible) {
                return StagingBufferRef{};
            }
            auto ref = staging_pool.Request(size_bytes, MemoryUsage::Upload);
            if (ref.mapped_span.empty() || ref.buffer == VK_NULL_HANDLE) {
                scheduler.Finish();
                ref = staging_pool.Request(size_bytes, MemoryUsage::Upload);
            }
            return ref;
        }();

        u8* staging_data = host_visible ? buffer.Mapped().data() : staging.mapped_span.data();
        if (staging_data == nullptr || (!host_visible && staging.buffer == VK_NULL_HANDLE)) {
            LOG_WARNING(Render_Vulkan,
                        "Failed to allocate QuadIndexBuffer staging memory ({} bytes)",
                        size_bytes);
            buffer.reset();
            num_indices = 0;
            return;
        }
        const size_t quad_size = bytes_per_index * 6;

        for (u32 first = 0; first < num_first_offset_copies; ++first) {
            for (u32 quad = 0; quad < num_quads; ++quad) {
                MakeAndUpdateIndices(staging_data, quad_size, quad, first);
                staging_data += quad_size;
            }
        }

        if (!host_visible) {
            scheduler.RequestOutsideRenderPassOperationContext();
            scheduler.Record([src_buffer = staging.buffer, src_offset = staging.offset,
                              dst_buffer = *buffer, size_bytes](vk::CommandBuffer cmdbuf) {
                const VkBufferCopy copy{
                    .srcOffset = src_offset,
                    .dstOffset = 0,
                    .size = size_bytes,
                };
                const VkBufferMemoryBarrier write_barrier{
                    .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
                    .pNext = nullptr,
                    .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                    .dstAccessMask = VK_ACCESS_INDEX_READ_BIT,
                    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .buffer = dst_buffer,
                    .offset = 0,
                    .size = size_bytes,
                };
                cmdbuf.CopyBuffer(src_buffer, dst_buffer, copy);
                cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT,
                                       VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, 0, write_barrier);
            });
        } else {
            buffer.Flush();
        }
    }

    void BindBuffer(u32 first) {
        if (!buffer) {
            return;
        }
        scheduler.InvalidateIndexBuffer();
        const VkIndexType index_type_ = index_type;
        const size_t sub_first_offset =
            static_cast<size_t>(first % GetFirstOffsetCopies()) * GetQuadsNum(num_indices);
        const size_t offset =
            (sub_first_offset + GetQuadStartOffset(first)) * 6ULL * BytesPerIndex(index_type);
        scheduler.Record([buffer_ = *buffer, index_type_, offset](vk::CommandBuffer cmdbuf) {
            cmdbuf.BindIndexBuffer(buffer_, offset, index_type_);
        });
    }

protected:
    virtual u32 GetQuadsNum(u32 num_indices) const = 0;

    virtual u32 GetFirstOffsetCopies() const = 0;

    virtual u32 GetQuadStartOffset(u32 first) const = 0;

    virtual void MakeAndUpdateIndices(u8* staging_data, size_t quad_size, u32 quad, u32 first) = 0;

    const Device& device;
    MemoryAllocator& memory_allocator;
    Scheduler& scheduler;
    StagingBufferPool& staging_pool;

    vk::Buffer buffer{};
    MemoryCommit memory_commit{};
    VkIndexType index_type{};
    u32 num_indices = 0;
    std::vector<std::pair<u64, vk::Buffer>> retired_buffers;
};

class QuadArrayIndexBuffer : public QuadIndexBuffer {
public:
    QuadArrayIndexBuffer(const Device& device_, MemoryAllocator& memory_allocator_,
                         Scheduler& scheduler_, StagingBufferPool& staging_pool_)
        : QuadIndexBuffer(device_, memory_allocator_, scheduler_, staging_pool_) {}

    ~QuadArrayIndexBuffer() = default;

private:
    u32 GetQuadsNum(u32 num_indices_) const override {
        return num_indices_ / 4;
    }

    u32 GetFirstOffsetCopies() const override {
        return 4;
    }

    u32 GetQuadStartOffset(u32 first) const override {
        return first / 4;
    }

    template <typename T>
    static std::array<T, 6> MakeIndices(u32 quad, u32 first) {
        std::array<T, 6> indices{0, 1, 2, 0, 2, 3};
        for (T& index : indices) {
            index = static_cast<T>(first + index + quad * 4);
        }
        return indices;
    }

    void MakeAndUpdateIndices(u8* staging_data, size_t quad_size, u32 quad, u32 first) override {
        switch (index_type) {
        case VK_INDEX_TYPE_UINT8_EXT:
            std::memcpy(staging_data, MakeIndices<u8>(quad, first).data(), quad_size);
            break;
        case VK_INDEX_TYPE_UINT16:
            std::memcpy(staging_data, MakeIndices<u16>(quad, first).data(), quad_size);
            break;
        case VK_INDEX_TYPE_UINT32:
            std::memcpy(staging_data, MakeIndices<u32>(quad, first).data(), quad_size);
            break;
        default:
            ASSERT(false);
            break;
        }
    }
};

class QuadStripIndexBuffer : public QuadIndexBuffer {
public:
    QuadStripIndexBuffer(const Device& device_, MemoryAllocator& memory_allocator_,
                         Scheduler& scheduler_, StagingBufferPool& staging_pool_)
        : QuadIndexBuffer(device_, memory_allocator_, scheduler_, staging_pool_) {}

    ~QuadStripIndexBuffer() = default;

private:
    u32 GetQuadsNum(u32 num_indices_) const override {
        return num_indices_ >= 4 ? (num_indices_ - 2) / 2 : 0;
    }

    u32 GetFirstOffsetCopies() const override {
        return 2;
    }

    u32 GetQuadStartOffset(u32 first) const override {
        return first / 2;
    }

    template <typename T>
    static std::array<T, 6> MakeIndices(u32 quad, u32 first) {
        std::array<T, 6> indices{0, 3, 1, 0, 2, 3};
        for (T& index : indices) {
            index = static_cast<T>(first + index + quad * 2);
        }
        return indices;
    }

    void MakeAndUpdateIndices(u8* staging_data, size_t quad_size, u32 quad, u32 first) override {
        switch (index_type) {
        case VK_INDEX_TYPE_UINT8_EXT:
            std::memcpy(staging_data, MakeIndices<u8>(quad, first).data(), quad_size);
            break;
        case VK_INDEX_TYPE_UINT16:
            std::memcpy(staging_data, MakeIndices<u16>(quad, first).data(), quad_size);
            break;
        case VK_INDEX_TYPE_UINT32:
            std::memcpy(staging_data, MakeIndices<u32>(quad, first).data(), quad_size);
            break;
        default:
            ASSERT(false);
            break;
        }
    }
};

BufferCacheRuntime::BufferCacheRuntime(const Device& device_, MemoryAllocator& memory_allocator_,
                                       Scheduler& scheduler_, StagingBufferPool& staging_pool_,
                                       GuestDescriptorQueue& guest_descriptor_queue_,
                                       ComputePassDescriptorQueue& compute_pass_descriptor_queue,
                                       DescriptorPool& descriptor_pool)
    : device{device_}, memory_allocator{memory_allocator_}, scheduler{scheduler_},
      staging_pool{staging_pool_}, guest_descriptor_queue{guest_descriptor_queue_},
      quad_index_pass(device, scheduler, descriptor_pool, staging_pool,
                      compute_pass_descriptor_queue) {
    // F-01: Vulkan pipelines bind all SSBOs as non-dynamic VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
    // (never STORAGE_BUFFER_DYNAMIC), so use the real maxDescriptorSetStorageBuffers limit
    // instead of the tiny dynamic limit (often 4-8 on Qualcomm/Mali).
    const u32 set_storage_limit = device.GetMaxDescriptorSetStorageBuffers();
    if (set_storage_limit > 0) {
        max_storage_buffers = set_storage_limit;
    }
    if (device.SupportsUint8Indices()) {
        uint8_pass = std::make_unique<Uint8Pass>(device, scheduler, descriptor_pool, staging_pool,
                                                 compute_pass_descriptor_queue);
    }
    VideoCommon::g_prefer_cpu_index_expansion.store(device.IsTileBasedGpu(),
                                                    std::memory_order_release);
    VideoCommon::g_host_supports_uint8_index.store(device.IsExtIndexTypeUint8Supported(),
                                                   std::memory_order_release);
    quad_array_index_buffer = std::make_shared<QuadArrayIndexBuffer>(device_, memory_allocator_,
                                                                     scheduler_, staging_pool_);
    quad_strip_index_buffer = std::make_shared<QuadStripIndexBuffer>(device_, memory_allocator_,
                                                                     scheduler_, staging_pool_);
    scheduler.RegisterOnEndRenderPass([this] { FlushDeferredInlineCopies(); });
}

bool BufferCacheRuntime::TryDeferInlineCopy(DAddr device_addr, size_t size, VkBuffer dst_buffer,
                                            u64 dst_offset, VkBuffer src_buffer, u64 src_offset,
                                            std::span<const u8> inlined_data) {
    if (!scheduler.IsRenderPassActive() || size == 0 || size > 4096 ||
        deferred_inline_count >= MAX_DEFERRED_INLINE_COPIES ||
        deferred_arena_used + size > DEFERRED_INLINE_ARENA_SIZE) {
        return false;
    }
    auto& entry = deferred_inline_entries[deferred_inline_count++];
    entry.device_addr = device_addr;
    entry.size = static_cast<u32>(size);
    entry.arena_offset = static_cast<u32>(deferred_arena_used);
    entry.dst_buffer = dst_buffer;
    entry.dst_offset = dst_offset;
    entry.src_buffer = src_buffer;
    entry.src_offset = src_offset;
    std::memcpy(deferred_inline_arena.data() + deferred_arena_used, inlined_data.data(), size);
    deferred_arena_used += size;
    deferred_min_addr = (std::min)(deferred_min_addr, device_addr);
    deferred_max_addr = (std::max)(deferred_max_addr, device_addr + size);
    return true;
}

bool BufferCacheRuntime::HasDeferredInlineFullCoverage(DAddr device_addr,
                                                         u64 size) const noexcept {
    if (deferred_inline_count == 0 || size == 0) {
        return false;
    }
    const DAddr end = device_addr + size;
    if (end <= deferred_min_addr || device_addr >= deferred_max_addr) {
        return false;
    }
    boost::container::small_vector<std::pair<DAddr, DAddr>, 8> intervals;
    for (size_t i = 0; i < deferred_inline_count; ++i) {
        const auto& entry = deferred_inline_entries[i];
        const DAddr entry_end = entry.device_addr + entry.size;
        if (entry.device_addr <= device_addr && end <= entry_end) {
            return true;
        }
        if (entry.device_addr < end && device_addr < entry_end) {
            intervals.emplace_back((std::max)(device_addr, entry.device_addr),
                                   (std::min)(end, entry_end));
        }
    }
    if (intervals.empty()) {
        return false;
    }
    std::sort(intervals.begin(), intervals.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    DAddr covered = device_addr;
    for (const auto& [s, e] : intervals) {
        if (s > covered) {
            return false;
        }
        if (e > covered) {
            covered = e;
            if (covered >= end) {
                return true;
            }
        }
    }
    return covered >= end;
}

void BufferCacheRuntime::InvalidateBoundBufferCache() noexcept {
    scheduler.InvalidateIndexBuffer();
    scheduler.InvalidateVertexBuffers();
}

bool BufferCacheRuntime::HasDeferredInlineOverlap(DAddr device_addr, u64 size) const noexcept {
    if (deferred_inline_count == 0 || size == 0) {
        return false;
    }
    const DAddr end = device_addr + size;
    if (end <= deferred_min_addr || device_addr >= deferred_max_addr) {
        return false;
    }
    for (size_t i = 0; i < deferred_inline_count; ++i) {
        const auto& entry = deferred_inline_entries[i];
        if (entry.device_addr < end && device_addr < entry.device_addr + entry.size) {
            return true;
        }
    }
    return false;
}

void BufferCacheRuntime::PatchDeferredInlineBytes(DAddr device_addr,
                                                  std::span<u8> dst) const noexcept {
    const DAddr end = device_addr + dst.size();
    if (deferred_inline_count == 0 || end <= deferred_min_addr || device_addr >= deferred_max_addr) {
        return;
    }
    for (size_t i = 0; i < deferred_inline_count; ++i) {
        const auto& entry = deferred_inline_entries[i];
        const DAddr entry_end = entry.device_addr + entry.size;
        if (entry.device_addr >= end || device_addr >= entry_end) {
            continue;
        }
        const DAddr ov_start = (std::max)(device_addr, entry.device_addr);
        const DAddr ov_end = (std::min)(end, entry_end);
        const size_t len = static_cast<size_t>(ov_end - ov_start);
        std::memcpy(dst.data() + (ov_start - device_addr),
                    deferred_inline_arena.data() + entry.arena_offset + (ov_start - entry.device_addr),
                    len);
    }
}

void BufferCacheRuntime::FlushDeferredInlineCopies() {
    if (deferred_inline_count == 0) {
        return;
    }
    struct PendingCopy {
        VkBuffer dst_buffer;
        VkBuffer src_buffer;
        VkBufferCopy copy;
    };
    boost::container::small_vector<PendingCopy, 8> pending;
    pending.reserve(deferred_inline_count);
    for (size_t i = 0; i < deferred_inline_count; ++i) {
        const auto& entry = deferred_inline_entries[i];
        if (entry.dst_buffer == VK_NULL_HANDLE || entry.src_buffer == VK_NULL_HANDLE ||
            entry.size == 0) {
            continue;
        }
        pending.push_back(PendingCopy{
            .dst_buffer = entry.dst_buffer,
            .src_buffer = entry.src_buffer,
            .copy = VkBufferCopy{
                .srcOffset = entry.src_offset,
                .dstOffset = entry.dst_offset,
                .size = entry.size,
            },
        });
    }
    deferred_inline_count = 0;
    deferred_arena_used = 0;
    deferred_min_addr = (std::numeric_limits<DAddr>::max)();
    deferred_max_addr = 0;
    if (pending.empty()) {
        return;
    }
    static constexpr VkMemoryBarrier READ_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
    };
    static constexpr VkMemoryBarrier WRITE_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
    };
    static constexpr VkMemoryBarrier WAW_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT,
    };
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([pending = std::move(pending)](vk::CommandBuffer cmdbuf) {
        cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER,
                               VK_PIPELINE_STAGE_TRANSFER_BIT, 0, READ_BARRIER);
        size_t batch_start = 0;
        for (size_t i = 0; i < pending.size(); ++i) {
            const auto& cur = pending[i];
            const u64 cur_begin = cur.copy.dstOffset;
            const u64 cur_end = cur_begin + cur.copy.size;
            bool need_waw = false;
            for (size_t j = batch_start; j < i; ++j) {
                const auto& prev = pending[j];
                if (prev.dst_buffer == cur.dst_buffer) {
                    const u64 prev_begin = prev.copy.dstOffset;
                    const u64 prev_end = prev_begin + prev.copy.size;
                    if (prev_begin < cur_end && cur_begin < prev_end) {
                        need_waw = true;
                        break;
                    }
                }
                if (cur.src_buffer == prev.dst_buffer && prev.copy.dstOffset < cur.copy.srcOffset + cur.copy.size &&
                    cur.copy.srcOffset < prev.copy.dstOffset + prev.copy.size) {
                    need_waw = true;
                    break;
                }
            }
            if (need_waw) {
                cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT,
                                       VK_PIPELINE_STAGE_TRANSFER_BIT, 0, WAW_BARRIER);
                batch_start = i;
            }
            cmdbuf.CopyBuffer(cur.src_buffer, cur.dst_buffer, cur.copy);
        }
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT,
                               vk::PIPELINE_STAGE_GRAPHICS_COMPUTE, 0, WRITE_BARRIER);
    });
}

StagingBufferRef BufferCacheRuntime::UploadStagingBuffer(size_t size) {
    return staging_pool.Request(size, MemoryUsage::Upload);
}

StagingBufferRef BufferCacheRuntime::DownloadStagingBuffer(size_t size, bool deferred) {
    return staging_pool.Request(size, MemoryUsage::Download, deferred);
}

VkFormat BufferCacheRuntime::TexelBufferFormat(VideoCore::Surface::PixelFormat format) const {
    if (format == VideoCore::Surface::PixelFormat::Invalid) {
        return VK_FORMAT_R8_UINT;
    }
    return MaxwellToVK::SurfaceFormat(device, FormatType::Buffer, false, format).format;
}

void BufferCacheRuntime::FreeDeferredStagingBuffer(StagingBufferRef& ref) {
    staging_pool.FreeDeferred(ref);
}

u64 BufferCacheRuntime::GetDeviceLocalMemory() const {
    return device.GetDeviceLocalMemory();
}

u64 BufferCacheRuntime::GetDeviceMemoryUsage() const {
    return device.GetDeviceMemoryUsage();
}

bool BufferCacheRuntime::CanReportMemoryUsage() const {
    return device.CanReportMemoryUsage();
}

u32 BufferCacheRuntime::GetUniformBufferAlignment() const {
    return static_cast<u32>(device.GetUniformBufferAlignment());
}

u32 BufferCacheRuntime::GetStorageBufferAlignment() const {
    return static_cast<u32>(device.GetStorageBufferAlignment());
}

void BufferCacheRuntime::TickFrame(Common::SlotVector<Buffer>& slot_buffers) noexcept {
    for (auto it = slot_buffers.begin(); it != slot_buffers.end(); it++) {
        const u64 usage_tick = it->LastUsageTick();
        if (usage_tick != 0 && scheduler.IsFree(usage_tick)) {
            it->ResetUsageTracking();
        }
    }
    if (aligned_texel_bounces.size() > 16) {
        std::erase_if(aligned_texel_bounces, [this](const AlignedTexelBounce& entry) {
            return aligned_texel_bounces.size() > 16 && scheduler.IsFree(entry.tick);
        });
    }
}

VkBufferView BufferCacheRuntime::TexelBufferView(Buffer& buffer, u32 offset, u32 size,
                                                 VideoCore::Surface::PixelFormat format) {
    const VkBuffer src_handle = buffer.Handle();
    if (src_handle == VK_NULL_HANDLE || size == 0 || !VideoCore::Nx2IsActive()) {
        return buffer.View(offset, size, format);
    }
    const u32 align = (std::max)(1u, static_cast<u32>(device.GetTexelBufferAlignment()));
    if ((offset % align) == 0) {
        return buffer.View(offset, size, format);
    }
    AlignedTexelBounce* target = nullptr;
    for (auto& entry : aligned_texel_bounces) {
        if (scheduler.IsFree(entry.tick)) {
            target = &entry;
            if (entry.capacity >= size) {
                break;
            }
        }
    }
    if (!target) {
        aligned_texel_bounces.emplace_back();
        target = &aligned_texel_bounces.back();
    }
    if (!target->buffer || target->capacity < size) {
        target->view.reset();
        target->format.reset();
        target->view_size = 0;
        target->capacity = Common::AlignUp<u64>((std::max<u64>)(size, 4096), 4096);
        target->buffer = CreateBuffer(device, memory_allocator, target->capacity);
    }
    if (!target->view || target->view_size != size || target->format != format) {
        target->view = device.GetLogical().CreateBufferView({
            .sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .buffer = *target->buffer,
            .format = MaxwellToVK::SurfaceFormat(device, FormatType::Buffer, false, format).format,
            .offset = 0,
            .range = static_cast<VkDeviceSize>(size),
        });
        target->format = format;
        target->view_size = size;
    }
    static constexpr VkMemoryBarrier READ_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
    };
    static constexpr VkMemoryBarrier WRITE_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_MEMORY_READ_BIT,
    };
    const VkBuffer dst_handle = *target->buffer;
    const VkBufferCopy copy{
        .srcOffset = offset,
        .dstOffset = 0,
        .size = size,
    };
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([src_handle, dst_handle, copy](vk::CommandBuffer cmdbuf) {
        cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER,
                               VK_PIPELINE_STAGE_TRANSFER_BIT, 0, READ_BARRIER);
        cmdbuf.CopyBuffer(src_handle, dst_handle, copy);
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT,
                               vk::PIPELINE_STAGE_GRAPHICS_COMPUTE, 0, WRITE_BARRIER);
    });
    target->tick = scheduler.CurrentTick();
    return *target->view;
}

u64 BufferCacheRuntime::CurrentTick() {
    return scheduler.GetMasterSemaphore().CurrentTick();
}

u64 BufferCacheRuntime::KnownGpuTick() {
    return scheduler.GetMasterSemaphore().KnownGpuTick();
}

bool BufferCacheRuntime::IsFree(u64 tick) const noexcept {
    return scheduler.GetMasterSemaphore().IsFree(tick);
}

void BufferCacheRuntime::Wait(u64 buffer_tick) {
    scheduler.Wait(buffer_tick);
}

void BufferCacheRuntime::WaitSubmittedTick(u64 tick) {
    scheduler.GetMasterSemaphore().Wait(tick);
}

void BufferCacheRuntime::Finish() {
    scheduler.Finish();
}

bool BufferCacheRuntime::CanReorderUpload(Buffer& buffer,
                                          std::span<const VideoCommon::BufferCopy> copies) {
    if (Settings::values.disable_buffer_reorder || Settings::IsCurrentProgramSwitch2() ||
        HasDisabledBufferUsageTracking()) {
        return false;
    }
    return std::ranges::all_of(copies, [&](const VideoCommon::BufferCopy& copy) {
        return !buffer.IsRegionUsed(copy.dst_offset, copy.size);
    });
}

void BufferCacheRuntime::CopyBuffer(VkBuffer dst_buffer, VkBuffer src_buffer,
                                    std::span<const VideoCommon::BufferCopy> copies, bool barrier,
                                    bool can_reorder_upload) {
    if (deferred_inline_count != 0) {
        FlushDeferredInlineCopies();
    }
    if (dst_buffer == VK_NULL_HANDLE || src_buffer == VK_NULL_HANDLE || copies.empty()) {
        return;
    }
    static constexpr VkMemoryBarrier READ_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
    };
    static constexpr VkMemoryBarrier WRITE_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
    };

    // Measuring a popular game, this number never exceeds the specified size once data is warmed up
    boost::container::small_vector<VkBufferCopy, 8> vk_copies(copies.size());
    std::ranges::transform(copies, vk_copies.begin(), MakeBufferCopy);
    if (staging_pool.IsStreamBuffer(src_buffer) && can_reorder_upload) {
        scheduler.RecordWithUploadBuffer([src_buffer, dst_buffer, vk_copies](
                                             vk::CommandBuffer, vk::CommandBuffer upload_cmdbuf) {
            upload_cmdbuf.CopyBuffer(src_buffer, dst_buffer, VideoCommon::FixSmallVectorADL(vk_copies));
        });
        return;
    }

    const bool need_src_barrier = !staging_pool.IsStreamBuffer(src_buffer);
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([src_buffer, dst_buffer, vk_copies, barrier,
                      need_src_barrier](vk::CommandBuffer cmdbuf) {
        if (barrier && vk_copies.size() <= 4) {
            boost::container::small_vector<VkBufferMemoryBarrier, 8> pre_barriers;
            pre_barriers.reserve(vk_copies.size() * (need_src_barrier ? 2 : 1));
            for (const VkBufferCopy& copy : vk_copies) {
                if (need_src_barrier) {
                    pre_barriers.push_back(VkBufferMemoryBarrier{
                        .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
                        .pNext = nullptr,
                        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
                        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .buffer = src_buffer,
                        .offset = copy.srcOffset,
                        .size = copy.size,
                    });
                }
                pre_barriers.push_back(VkBufferMemoryBarrier{
                    .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
                    .pNext = nullptr,
                    .srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                    .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .buffer = dst_buffer,
                    .offset = copy.dstOffset,
                    .size = copy.size,
                });
            }
            if (!pre_barriers.empty()) {
                cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER,
                                       VK_PIPELINE_STAGE_TRANSFER_BIT, 0, {},
                                       VideoCommon::FixSmallVectorADL(pre_barriers), {});
            }
        } else if (barrier) {
            cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER,
                                   VK_PIPELINE_STAGE_TRANSFER_BIT, 0, READ_BARRIER);
        }
        cmdbuf.CopyBuffer(src_buffer, dst_buffer, VideoCommon::FixSmallVectorADL(vk_copies));
        if (barrier && vk_copies.size() <= 4) {
            boost::container::small_vector<VkBufferMemoryBarrier, 4> post_barriers;
            post_barriers.reserve(vk_copies.size());
            for (const VkBufferCopy& copy : vk_copies) {
                post_barriers.push_back(VkBufferMemoryBarrier{
                    .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
                    .pNext = nullptr,
                    .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                    .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .buffer = dst_buffer,
                    .offset = copy.dstOffset,
                    .size = copy.size,
                });
            }
            cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT,
                                   vk::PIPELINE_STAGE_GRAPHICS_COMPUTE, 0, {},
                                   VideoCommon::FixSmallVectorADL(post_barriers), {});
        } else if (barrier) {
            cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT,
                                   vk::PIPELINE_STAGE_GRAPHICS_COMPUTE, 0, WRITE_BARRIER);
        }
    });
}

void BufferCacheRuntime::PreCopyBarrier() {
    static constexpr VkMemoryBarrier READ_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
    };
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([](vk::CommandBuffer cmdbuf) {
        cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER, VK_PIPELINE_STAGE_TRANSFER_BIT,
                               0, READ_BARRIER);
    });
}

void BufferCacheRuntime::PostCopyBarrier() {
    static constexpr VkMemoryBarrier WRITE_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
    };
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([](vk::CommandBuffer cmdbuf) {
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT, vk::PIPELINE_STAGE_GRAPHICS_COMPUTE,
                               0, WRITE_BARRIER);
    });
}

void BufferCacheRuntime::ClearBuffer(VkBuffer dest_buffer, u32 offset, size_t size, u32 value) {
    if (dest_buffer == VK_NULL_HANDLE) {
        return;
    }
    static constexpr VkMemoryBarrier READ_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
    };
    static constexpr VkMemoryBarrier WRITE_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
    };

    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([dest_buffer, offset, size, value](vk::CommandBuffer cmdbuf) {
        cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER, VK_PIPELINE_STAGE_TRANSFER_BIT,
                               0, READ_BARRIER);
        cmdbuf.FillBuffer(dest_buffer, offset, size, value);
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT, vk::PIPELINE_STAGE_GRAPHICS_COMPUTE,
                               0, WRITE_BARRIER);
    });
}

void BufferCacheRuntime::BindIndexBuffer(PrimitiveTopology topology, IndexFormat index_format,
                                         u32 base_vertex, u32 num_indices, VkBuffer buffer,
                                         u32 offset, [[maybe_unused]] u32 size) {
    VkIndexType vk_index_type = MaxwellToVK::IndexFormat(index_format);
    VkDeviceSize vk_offset = offset;
    VkBuffer vk_buffer = buffer;
    if (topology == PrimitiveTopology::Quads || topology == PrimitiveTopology::QuadStrip) {
        vk_index_type = VK_INDEX_TYPE_UINT32;
        std::tie(vk_buffer, vk_offset) =
            quad_index_pass.Assemble(index_format, num_indices, base_vertex, buffer, offset,
                                     topology == PrimitiveTopology::QuadStrip);
    } else if (vk_index_type == VK_INDEX_TYPE_UINT8_EXT && !device.IsExtIndexTypeUint8Supported()) {
        vk_index_type = VK_INDEX_TYPE_UINT16;
        if (uint8_pass) {
            std::tie(vk_buffer, vk_offset) = uint8_pass->Assemble(num_indices, buffer, offset);
        } else {
            ReserveNullBuffer();
            vk_buffer = *null_buffer;
            vk_offset = 0;
        }
    }
    if (vk_buffer == VK_NULL_HANDLE) {
        // Vulkan doesn't support null index buffers. Replace it with our own null buffer.
        ReserveNullBuffer();
        vk_buffer = *null_buffer;
    }
    if (!scheduler.UpdateIndexBuffer(vk_buffer, vk_offset, vk_index_type)) {
        return;
    }
    scheduler.Record([vk_buffer, vk_offset, vk_index_type](vk::CommandBuffer cmdbuf) {
        cmdbuf.BindIndexBuffer(vk_buffer, vk_offset, vk_index_type);
    });
}

void BufferCacheRuntime::BindQuadIndexBuffer(PrimitiveTopology topology, u32 first, u32 count) {
    scheduler.InvalidateIndexBuffer();
    if (count == 0) {
        ReserveNullBuffer();
        const VkBuffer null_buf = *null_buffer;
        scheduler.Record([null_buf](vk::CommandBuffer cmdbuf) {
            cmdbuf.BindIndexBuffer(null_buf, 0, VK_INDEX_TYPE_UINT32);
        });
        return;
    }

    if (topology == PrimitiveTopology::Quads) {
        quad_array_index_buffer->UpdateBuffer(first + count);
        quad_array_index_buffer->BindBuffer(first);
    } else if (topology == PrimitiveTopology::QuadStrip) {
        quad_strip_index_buffer->UpdateBuffer(first + count);
        quad_strip_index_buffer->BindBuffer(first);
    }
}

void BufferCacheRuntime::BindVertexBuffer(u32 index, VkBuffer buffer, u32 offset, u32 size, u32 stride) {
    if (index >= device.GetMaxVertexInputBindings()) {
        return;
    }
    if (buffer == VK_NULL_HANDLE && !device.HasNullDescriptor()) {
        ReserveNullBuffer();
        buffer = *null_buffer;
        offset = 0;
    }
    const VkDeviceSize vk_offset = buffer != VK_NULL_HANDLE ? offset : 0;
    const VkDeviceSize vk_size = (buffer != VK_NULL_HANDLE && size != 0) ? size : VK_WHOLE_SIZE;
    const VkDeviceSize vk_stride = stride;
    if (!scheduler.UpdateVertexBuffer(index, buffer, vk_offset, vk_size, vk_stride)) {
        return;
    }
    if (device.IsExtExtendedDynamicStateSupported()) {
        scheduler.Record([index, buffer, vk_offset, vk_size, vk_stride](vk::CommandBuffer cmdbuf) {
            cmdbuf.BindVertexBuffers2EXT(index, 1, &buffer, &vk_offset, &vk_size, &vk_stride);
        });
    } else {
        scheduler.Record([index, buffer, vk_offset](vk::CommandBuffer cmdbuf) {
            cmdbuf.BindVertexBuffer(index, buffer, vk_offset);
        });
    }
}

void BufferCacheRuntime::BindVertexBuffers(VideoCommon::HostBindings<Buffer>& bindings) {
    boost::container::static_vector<VkBuffer, VideoCommon::NUM_VERTEX_BUFFERS> buffer_handles(bindings.buffers.size());
    for (u32 i = 0; i < bindings.buffers.size(); ++i) {
        auto handle = bindings.buffers[i]->Handle();
        if (handle == VK_NULL_HANDLE) {
            bindings.offsets[i] = 0;
            bindings.sizes[i] = VK_WHOLE_SIZE;
            if (!device.HasNullDescriptor()) {
                ReserveNullBuffer();
                handle = *null_buffer;
            }
        } else if (bindings.sizes[i] == 0) {
            bindings.sizes[i] = VK_WHOLE_SIZE;
        }
        buffer_handles[i] = handle;
    }
    const u32 device_max = device.GetMaxVertexInputBindings();
    const u32 min_binding = (std::min)(bindings.min_index, device_max);
    const u32 max_binding = (std::min)(bindings.max_index, device_max);
    const u32 binding_count = max_binding - min_binding;
    if (binding_count == 0) {
        return;
    }
    if (!scheduler.UpdateVertexBuffers(min_binding, binding_count, buffer_handles.data(),
                                       bindings.offsets.data(), bindings.sizes.data(),
                                       bindings.strides.data())) {
        return;
    }
    if (device.IsExtExtendedDynamicStateSupported()) {
        scheduler.Record([bindings_ = std::move(bindings), buffer_handles_ = std::move(buffer_handles), binding_count](vk::CommandBuffer cmdbuf) {
            cmdbuf.BindVertexBuffers2EXT(bindings_.min_index, binding_count, buffer_handles_.data(), bindings_.offsets.data(), bindings_.sizes.data(), bindings_.strides.data());
        });
    } else {
        scheduler.Record([bindings_ = std::move(bindings), buffer_handles_ = std::move(buffer_handles), binding_count](vk::CommandBuffer cmdbuf) {
            cmdbuf.BindVertexBuffers(bindings_.min_index, binding_count, buffer_handles_.data(), bindings_.offsets.data());
        });
    }
}

void BufferCacheRuntime::BindTransformFeedbackBuffer(u32 index, VkBuffer buffer, u32 offset,
                                                     u32 size) {
    if (!device.IsExtTransformFeedbackSupported()) {
        // Already logged in the rasterizer
        return;
    }
    if (buffer == VK_NULL_HANDLE) {
        // Vulkan doesn't support null transform feedback buffers.
        // Replace it with our own null buffer.
        ReserveNullBuffer();
        buffer = *null_buffer;
        offset = 0;
        size = 0;
    }
    const VkDeviceSize vk_size = (size == 0) ? VK_WHOLE_SIZE : static_cast<VkDeviceSize>(size);
    scheduler.NotifyTransformFeedbackUsage();
    scheduler.Record([index, buffer, offset, vk_size](vk::CommandBuffer cmdbuf) {
        const VkDeviceSize vk_offset = offset;
        cmdbuf.BindTransformFeedbackBuffersEXT(index, 1, &buffer, &vk_offset, &vk_size);
    });
}

void BufferCacheRuntime::BindTransformFeedbackBuffers(VideoCommon::HostBindings<Buffer>& bindings) {
    if (!device.IsExtTransformFeedbackSupported()) {
        // Already logged in the rasterizer
        return;
    }
    scheduler.NotifyTransformFeedbackUsage();
    boost::container::static_vector<VkBuffer, VideoCommon::NUM_VERTEX_BUFFERS> buffer_handles(bindings.buffers.size());
    for (u32 i = 0; i < bindings.buffers.size(); ++i) {
        auto handle = bindings.buffers[i]->Handle();
        if (handle == VK_NULL_HANDLE) {
            ReserveNullBuffer();
            handle = *null_buffer;
            bindings.offsets[i] = 0;
            bindings.sizes[i] = VK_WHOLE_SIZE;
        } else if (bindings.sizes[i] == 0) {
            bindings.sizes[i] = VK_WHOLE_SIZE;
        }
        buffer_handles[i] = handle;
    }
    scheduler.Record([bindings_ = std::move(bindings), buffer_handles_ = std::move(buffer_handles)](vk::CommandBuffer cmdbuf) {
        cmdbuf.BindTransformFeedbackBuffersEXT(0, u32(buffer_handles_.size()), buffer_handles_.data(), bindings_.offsets.data(), bindings_.sizes.data());
    });
}

void BufferCacheRuntime::ReserveNullBuffer() {
    if (!null_buffer) {
        null_buffer = CreateNullBuffer();
    }
}

void BufferCacheRuntime::BindGsScratchStorageBuffer() {
    static constexpr VkDeviceSize size = Shader::GS_SCRATCH_NUM_SLOTS * sizeof(u32);
    if (!gs_scratch_buffer) {
        VkBufferCreateInfo create_info{
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .size = size,
            .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                     (device.IsBufferDeviceAddressSupported()
                          ? VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT
                          : VkBufferUsageFlags{0}),
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .queueFamilyIndexCount = 0,
            .pQueueFamilyIndices = nullptr,
        };
        gs_scratch_buffer = memory_allocator.CreateBuffer(create_info, MemoryUsage::DeviceLocal);
        gs_scratch_generation = NextDescriptorResourceGeneration();
        if (device.IsExtDescriptorBufferSupported() && device.IsBufferDeviceAddressSupported()) {
            gs_scratch_address = device.GetLogical().GetBufferDeviceAddress(*gs_scratch_buffer);
        }
        scheduler.RequestOutsideRenderPassOperationContext();
        scheduler.Record([buffer = *gs_scratch_buffer](vk::CommandBuffer cmdbuf) {
            cmdbuf.FillBuffer(buffer, 0, VK_WHOLE_SIZE, 0);
            static constexpr VkMemoryBarrier BARRIER{
                .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
            };
            cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT,
                                   VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, BARRIER);
        });
    }
    guest_descriptor_queue.AddBuffer(*gs_scratch_buffer, gs_scratch_address, 0, size,
                                     gs_scratch_generation);
}

vk::Buffer BufferCacheRuntime::CreateNullBuffer() {
    VkBufferCreateInfo create_info{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .size = 65536,
        .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                 VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                 VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
    };
    if (device.IsExtTransformFeedbackSupported()) {
        create_info.usage |= VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT;
    }
    if (device.IsBufferDeviceAddressSupported()) {
        create_info.usage |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    }
    vk::Buffer ret = memory_allocator.CreateBuffer(create_info, MemoryUsage::DeviceLocal);
    if (device.HasDebuggingToolAttached()) {
        ret.SetObjectNameEXT("Null buffer");
    }

    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([buffer = *ret](vk::CommandBuffer cmdbuf) {
        cmdbuf.FillBuffer(buffer, 0, VK_WHOLE_SIZE, 0);
    });

    return ret;
}

} // namespace Vulkan
