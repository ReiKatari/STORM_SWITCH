// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <limits>
#include <optional>

#include "video_core/buffer_cache/buffer_cache_base.h"
#include "video_core/buffer_cache/memory_tracker_base.h"
#include "video_core/buffer_cache/usage_tracker.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/renderer_vulkan/vk_compute_pass.h"
#include "video_core/renderer_vulkan/vk_staging_buffer_pool.h"
#include "video_core/renderer_vulkan/vk_update_descriptor.h"
#include "video_core/surface.h"
#include "video_core/vulkan_common/vulkan_memory_allocator.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {

class Device;
class DescriptorPool;
class Scheduler;
struct HostVertexBinding;

class BufferCacheRuntime;

class Buffer : public VideoCommon::BufferBase {
public:
    explicit Buffer(BufferCacheRuntime&, VideoCommon::NullBufferParams null_params);
    explicit Buffer(BufferCacheRuntime& runtime, VAddr cpu_addr_, u64 size_bytes_);
    ~Buffer();

    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;

    Buffer(Buffer&&) = default;
    Buffer& operator=(Buffer&&) = default;

    [[nodiscard]] VkBufferView View(u32 offset, u32 size, VideoCore::Surface::PixelFormat format);

    [[nodiscard]] VkBuffer Handle() const noexcept {
        return *buffer;
    }

    [[nodiscard]] VkDeviceAddress DeviceAddress() const noexcept {
        return device_address;
    }

    [[nodiscard]] u64 DescriptorGeneration() const noexcept {
        return descriptor_generation;
    }

    [[nodiscard]] bool IsRegionUsed(u64 offset, u64 size) const noexcept {
        return tracker.IsUsed(offset, size);
    }

    void MarkUsage(u64 offset, u64 size) noexcept;

    void ResetUsageTracking() noexcept {
        tracker.Reset();
        last_usage_tick = 0;
        last_marked_offset = 0;
        last_marked_size = 0;
    }

    [[nodiscard]] u64 LastUsageTick() const noexcept {
        return last_usage_tick;
    }

    operator VkBuffer() const noexcept {
        return *buffer;
    }

private:
    struct BufferView {
        u32 offset;
        u32 size;
        VideoCore::Surface::PixelFormat format;
        vk::BufferView handle;
    };

    const Device* device{};
    Scheduler* scheduler{};
    vk::Buffer buffer;
    std::vector<BufferView> views;
    VideoCommon::UsageTracker tracker;
    VkDeviceAddress device_address{};
    u64 descriptor_generation{NextDescriptorResourceGeneration()};
    u64 last_usage_tick{};
    u64 last_marked_offset{};
    u64 last_marked_size{};
    bool is_null{};
    bool track_usage{true};
};

class QuadArrayIndexBuffer;
class QuadStripIndexBuffer;

class BufferCacheRuntime {
    friend Buffer;

    using PrimitiveTopology = Tegra::Engines::Maxwell3D::Regs::PrimitiveTopology;
    using IndexFormat = Tegra::Engines::Maxwell3D::Regs::IndexFormat;

public:
    explicit BufferCacheRuntime(const Device& device_, MemoryAllocator& memory_manager_,
                                Scheduler& scheduler_, StagingBufferPool& staging_pool_,
                                GuestDescriptorQueue& guest_descriptor_queue,
                                ComputePassDescriptorQueue& compute_pass_descriptor_queue,
                                DescriptorPool& descriptor_pool);

    void TickFrame(Common::SlotVector<Buffer>& slot_buffers) noexcept;

    u64 CurrentTick();

    u64 KnownGpuTick();
    [[nodiscard]] bool IsFree(u64 tick) const noexcept;

    void Wait(u64 buffer_tick);

    /// Waits for a submitted tick without flushing: safe on threads other than the GPU thread.
    void WaitSubmittedTick(u64 tick);

    void Finish();

    u64 GetDeviceLocalMemory() const;

    u64 GetDeviceMemoryUsage() const;

    bool CanReportMemoryUsage() const;

    u32 GetUniformBufferAlignment() const;

    u32 GetStorageBufferAlignment() const;

    [[nodiscard]] StagingBufferRef UploadStagingBuffer(size_t size);

    [[nodiscard]] size_t MaxStreamUploadSize() const noexcept {
        return staging_pool.MaxStreamRequestSize();
    }

    [[nodiscard]] StagingBufferRef DownloadStagingBuffer(size_t size, bool deferred = false);

    bool CanReorderUpload(Buffer& buffer, std::span<const VideoCommon::BufferCopy> copies);

    void FreeDeferredStagingBuffer(StagingBufferRef& ref);

    void PreCopyBarrier();

    void CopyBuffer(VkBuffer src_buffer, VkBuffer dst_buffer,
                    std::span<const VideoCommon::BufferCopy> copies, bool barrier,
                    bool can_reorder_upload = false);

    void PostCopyBarrier();

    void ClearBuffer(VkBuffer dest_buffer, u32 offset, size_t size, u32 value);

    void BindIndexBuffer(PrimitiveTopology topology, IndexFormat index_format, u32 num_indices,
                         u32 base_vertex, VkBuffer buffer, u32 offset, u32 size);

    void BindQuadIndexBuffer(PrimitiveTopology topology, u32 first, u32 count);

    void BindVertexBuffer(u32 index, VkBuffer buffer, u32 offset, u32 size, u32 stride);

    void BindVertexBuffers(VideoCommon::HostBindings<Buffer>& bindings);

    void BindTransformFeedbackBuffer(u32 index, VkBuffer buffer, u32 offset, u32 size);

    // Deferred inline UBO updates inside an open VkRenderPass (zero-alloc flat arena)
    struct DeferredInlineCopy {
        DAddr device_addr;
        u32 size;
        u32 arena_offset;
        VkBuffer dst_buffer;
        u64 dst_offset;
        VkBuffer src_buffer;
        u64 src_offset;
    };

    [[nodiscard]] bool HasDeferredInlineCopies() const noexcept {
        return deferred_inline_count != 0;
    }

    [[nodiscard]] bool TryDeferInlineCopy(DAddr device_addr, size_t size, VkBuffer dst_buffer,
                                          u64 dst_offset, VkBuffer src_buffer, u64 src_offset,
                                          std::span<const u8> inlined_data);

    [[nodiscard]] bool HasDeferredInlineOverlap(DAddr device_addr, u64 size) const noexcept;

    [[nodiscard]] bool HasDeferredInlineFullCoverage(DAddr device_addr, u64 size) const noexcept;

    void PatchDeferredInlineBytes(DAddr device_addr, std::span<u8> dst) const noexcept;

    void FlushDeferredInlineCopies();

    void InvalidateBoundBufferCache() noexcept;

    void BindTransformFeedbackBuffers(VideoCommon::HostBindings<Buffer>& bindings);

    std::span<u8> BindMappedUniformBuffer([[maybe_unused]] size_t stage,
                                          [[maybe_unused]] u32 binding_index,
                                          u32 size) {
        const StagingBufferRef ref = staging_pool.Request(size, MemoryUsage::Upload);
        guest_descriptor_queue.AddBuffer(ref.buffer, ref.device_address,
                                         static_cast<u32>(ref.offset), size,
                                         ref.descriptor_generation);
        return ref.mapped_span;
    }

    void BindUniformBuffer(const Buffer& buffer, u32 offset, u32 size) {
        BindBuffer(buffer, offset, size);
    }

    void BindStorageBuffer(const Buffer& buffer, u32 offset, u32 size,
                           [[maybe_unused]] bool is_written) {
        BindBuffer(buffer, offset, size);
    }

    /// Binds the table where geometry shader invocations claim their primitive
    /// (Shader::Info::uses_gs_scratch), creating it the first time.
    void BindGsScratchStorageBuffer();

    void BindTextureBuffer(Buffer& buffer, u32 offset, u32 size,
                           VideoCore::Surface::PixelFormat format) {
        const u64 buffer_gen = buffer.DescriptorGeneration();
        if (guest_descriptor_queue.UsesDescriptorBuffer()) {
            const VkDeviceAddress address = buffer.DeviceAddress();
            const VkFormat vk_format = address == 0 ? VK_FORMAT_UNDEFINED : TexelBufferFormat(format);
            guest_descriptor_queue.AddTexelBuffer(VK_NULL_HANDLE, address, offset, size, vk_format,
                                                  buffer_gen);
        } else {
            guest_descriptor_queue.AddTexelBuffer(TexelBufferView(buffer, offset, size, format),
                                                  buffer_gen);
        }
    }

    /// Returns the device's non-dynamic descriptor-set storage buffer limit
    /// (all SSBOs in Vulkan pipelines use VK_DESCRIPTOR_TYPE_STORAGE_BUFFER).
    [[nodiscard]] u32 GetMaxStorageBuffers() const noexcept {
        return max_storage_buffers;
    }

private:
    void BindBuffer(const Buffer& buffer, u32 offset, u32 size) {
        const VkBuffer handle = buffer.Handle();
        if (handle == VK_NULL_HANDLE) {
            guest_descriptor_queue.AddBuffer(handle, 0, 0, VK_WHOLE_SIZE, 0);
        } else {
            guest_descriptor_queue.AddBuffer(handle, buffer.DeviceAddress(), offset,
                                             size == 0 ? VK_WHOLE_SIZE : size,
                                             buffer.DescriptorGeneration());
        }
    }

    VkFormat TexelBufferFormat(VideoCore::Surface::PixelFormat format) const;
    VkBufferView TexelBufferView(Buffer& buffer, u32 offset, u32 size,
                                 VideoCore::Surface::PixelFormat format);

    struct AlignedTexelBounce {
        u64 tick{};
        u64 capacity{};
        vk::Buffer buffer;
        std::optional<VideoCore::Surface::PixelFormat> format;
        u32 view_size{};
        vk::BufferView view;
    };
    std::vector<AlignedTexelBounce> aligned_texel_bounces;

    void ReserveNullBuffer();
    vk::Buffer CreateNullBuffer();

    const Device& device;
    MemoryAllocator& memory_allocator;
    Scheduler& scheduler;
    StagingBufferPool& staging_pool;
    GuestDescriptorQueue& guest_descriptor_queue;

    std::shared_ptr<QuadArrayIndexBuffer> quad_array_index_buffer;
    std::shared_ptr<QuadStripIndexBuffer> quad_strip_index_buffer;

    static constexpr size_t MAX_DEFERRED_INLINE_COPIES = 32;
    static constexpr size_t DEFERRED_INLINE_ARENA_SIZE = 16384;
    std::array<DeferredInlineCopy, MAX_DEFERRED_INLINE_COPIES> deferred_inline_entries{};
    std::array<u8, DEFERRED_INLINE_ARENA_SIZE> deferred_inline_arena{};
    size_t deferred_inline_count{0};
    size_t deferred_arena_used{0};
    DAddr deferred_min_addr{(std::numeric_limits<DAddr>::max)()};
    DAddr deferred_max_addr{0};

    vk::Buffer null_buffer;
    vk::Buffer gs_scratch_buffer;
    VkDeviceAddress gs_scratch_address{};
    u64 gs_scratch_generation{};

    std::unique_ptr<Uint8Pass> uint8_pass;
    std::unique_ptr<VertexRepackPass> vertex_repack_pass;
    QuadIndexedPass quad_index_pass;

    u32 max_storage_buffers = (std::numeric_limits<u32>::max)();
};

struct BufferCacheParams {
    using Runtime = Vulkan::BufferCacheRuntime;
    using Buffer = Vulkan::Buffer;
    using Async_Buffer = Vulkan::StagingBufferRef;
    using MemoryTracker = VideoCommon::MemoryTrackerBase<Tegra::MaxwellDeviceMemoryManager>;

    static constexpr bool IS_OPENGL = false;
    static constexpr bool HAS_PERSISTENT_UNIFORM_BUFFER_BINDINGS = false;
    static constexpr bool HAS_FULL_INDEX_AND_PRIMITIVE_SUPPORT = false;
    static constexpr bool NEEDS_BIND_UNIFORM_INDEX = false;
    static constexpr bool NEEDS_BIND_STORAGE_INDEX = false;
    static constexpr bool USE_MEMORY_MAPS = true;
    static constexpr bool SEPARATE_IMAGE_BUFFER_BINDINGS = false;
    static constexpr bool USE_MEMORY_MAPS_FOR_UPLOADS = true;
};

using BufferCache = VideoCommon::BufferCache<BufferCacheParams>;

} // namespace Vulkan
