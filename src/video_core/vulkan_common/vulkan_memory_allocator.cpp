// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <bit>
#include <limits>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

#include "common/alignment.h"
#include "common/assert.h"
#include "common/common_types.h"
#include "common/literals.h"
#include "common/logging.h"
#include <ranges>
#include "video_core/vulkan_common/unbacked_fallback.h"
#include "video_core/vulkan_common/vma.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_memory_allocator.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"
#include "video_core/gpu_logging/gpu_logging.h"
#include "common/settings.h"

namespace Vulkan {
    namespace {

// Helpers translating MemoryUsage to flags/usage

        [[maybe_unused]] VkMemoryPropertyFlags MemoryUsagePropertyFlags(MemoryUsage usage) {
            switch (usage) {
                case MemoryUsage::DeviceLocal:
                    return VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
                case MemoryUsage::Upload:
                    return VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                           VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
                case MemoryUsage::Download:
                    return VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                           VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                           VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
                case MemoryUsage::Stream:
                    return VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                           VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            }
            ASSERT_MSG(false, "Invalid memory usage={}", usage);
            return VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        }

        [[nodiscard]] VkMemoryPropertyFlags MemoryUsagePreferredVmaFlags(MemoryUsage usage) {
            if (usage == MemoryUsage::Download) {
                return VK_MEMORY_PROPERTY_HOST_CACHED_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            }
            return usage != MemoryUsage::DeviceLocal ? VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
                                                     : VkMemoryPropertyFlagBits{};
        }

        [[nodiscard]] VmaAllocationCreateFlags MemoryUsageVmaFlags(MemoryUsage usage) {
            switch (usage) {
                case MemoryUsage::Upload:
                case MemoryUsage::Stream:
                    return VMA_ALLOCATION_CREATE_MAPPED_BIT |
                           VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
                case MemoryUsage::Download:
                    return VMA_ALLOCATION_CREATE_MAPPED_BIT |
                           VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT;
                case MemoryUsage::DeviceLocal:
                    return {};
            }
            return {};
        }

        [[nodiscard]] VmaMemoryUsage MemoryUsageVma(MemoryUsage usage) {
            switch (usage) {
                case MemoryUsage::DeviceLocal:
                case MemoryUsage::Stream:
                    return VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
                case MemoryUsage::Upload:
                case MemoryUsage::Download:
                    return VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
            }
            return VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        }


// This avoids calling vkGetBufferMemoryRequirements* directly.
        template<typename T>
        static VkBuffer GetVkHandleFromBuffer(const T &buf) {
            if constexpr (requires { static_cast<VkBuffer>(buf); }) {
                return static_cast<VkBuffer>(buf);
            } else if constexpr (requires {{ buf.GetHandle() } -> std::convertible_to<VkBuffer>; }) {
                return buf.GetHandle();
            } else if constexpr (requires {{ buf.Handle() } -> std::convertible_to<VkBuffer>; }) {
                return buf.Handle();
            } else if constexpr (requires {{ buf.vk_handle() } -> std::convertible_to<VkBuffer>; }) {
                return buf.vk_handle();
            } else {
                static_assert(sizeof(T) == 0, "Cannot extract VkBuffer handle from vk::Buffer");
                return VK_NULL_HANDLE;
            }
        }

    } // namespace

//MemoryCommit is now VMA-backed
    MemoryCommit::MemoryCommit(VmaAllocator alloc, VmaAllocation a,
                               const VmaAllocationInfo &info) noexcept
            : allocator{alloc}, allocation{a}, memory{info.deviceMemory},
              offset{info.offset}, size{info.size}, mapped_ptr{info.pMappedData} {
        // Log GPU memory allocation
        if (GPU::Logging::IsMemoryTrackingActive()) [[unlikely]] {
            GPU::Logging::GPULogger::GetInstance().LogMemoryAllocation(
                reinterpret_cast<uintptr_t>(memory),
                static_cast<u64>(size),
                0  // Memory property flags (not easily available from VMA)
            );
        }
    }

    MemoryCommit::~MemoryCommit() { Release(); }

    MemoryCommit::MemoryCommit(MemoryCommit &&rhs) noexcept
            : allocator{std::exchange(rhs.allocator, nullptr)},
              allocation{std::exchange(rhs.allocation, nullptr)},
              memory{std::exchange(rhs.memory, VK_NULL_HANDLE)},
              offset{std::exchange(rhs.offset, 0)},
              size{std::exchange(rhs.size, 0)},
              mapped_ptr{std::exchange(rhs.mapped_ptr, nullptr)} {}

    MemoryCommit &MemoryCommit::operator=(MemoryCommit &&rhs) noexcept {
        if (this != &rhs) {
            Release();
            allocator = std::exchange(rhs.allocator, nullptr);
            allocation = std::exchange(rhs.allocation, nullptr);
            memory = std::exchange(rhs.memory, VK_NULL_HANDLE);
            offset = std::exchange(rhs.offset, 0);
            size = std::exchange(rhs.size, 0);
            mapped_ptr = std::exchange(rhs.mapped_ptr, nullptr);
        }
        return *this;
    }

    std::span<u8> MemoryCommit::Map()
    {
        if (!allocation) return {};
        if (!mapped_ptr) {
            if (vmaMapMemory(allocator, allocation, &mapped_ptr) != VK_SUCCESS) return {};
        }
        const size_t n = static_cast<size_t>(std::min<VkDeviceSize>(size,
                                                                    (std::numeric_limits<size_t>::max)()));
        return std::span<u8>{static_cast<u8 *>(mapped_ptr), n};
    }

    std::span<const u8> MemoryCommit::Map() const
    {
        if (!allocation) return {};
        if (!mapped_ptr) {
            void *p = nullptr;
            if (vmaMapMemory(allocator, allocation, &p) != VK_SUCCESS) return {};
            const_cast<MemoryCommit *>(this)->mapped_ptr = p;
        }
        const size_t n = static_cast<size_t>(std::min<VkDeviceSize>(size,
                                                                    (std::numeric_limits<size_t>::max)()));
        return std::span<const u8>{static_cast<const u8 *>(mapped_ptr), n};
    }

    void MemoryCommit::Unmap()
    {
        if (allocation && mapped_ptr) {
            vmaUnmapMemory(allocator, allocation);
            mapped_ptr = nullptr;
        }
    }

    void MemoryCommit::Release() {
        if (allocation && allocator) {
            // Log GPU memory deallocation
            if (GPU::Logging::IsMemoryTrackingActive() &&
                memory != VK_NULL_HANDLE) [[unlikely]] {
                GPU::Logging::GPULogger::GetInstance().LogMemoryDeallocation(
                    reinterpret_cast<uintptr_t>(memory)
                );
            }

            if (mapped_ptr) {
                vmaUnmapMemory(allocator, allocation);
                mapped_ptr = nullptr;
            }
            vmaFreeMemory(allocator, allocation);
        }
        allocation = nullptr;
        allocator = nullptr;
        memory = VK_NULL_HANDLE;
        offset = 0;
        size = 0;
    }

    MemoryAllocator::MemoryAllocator(const Device &device_)
            : device{device_}, allocator{device.GetAllocator()},
              properties{device_.GetPhysical().GetMemoryProperties().memoryProperties},
              buffer_image_granularity{
                      device_.GetPhysical().GetProperties().limits.bufferImageGranularity} {

        // Preserve the previous "RenderDoc small heap" trimming behavior that we had in original vma minus the heap bug
        if (device.HasDebuggingToolAttached())
        {
            using namespace Common::Literals;
            ForEachDeviceLocalHostVisibleHeap(device, [this](size_t heap_idx, VkMemoryHeap &heap) {
                if (heap.size <= 256_MiB) {
                    for (u32 t = 0; t < properties.memoryTypeCount; ++t) {
                        if (properties.memoryTypes[t].heapIndex == heap_idx) {
                            valid_memory_types &= ~(1u << t);
                        }
                    }
                }
            });
        }
    }

    MemoryAllocator::~MemoryAllocator() = default;

    vk::Image MemoryAllocator::CreateUnbackedImage(const VkImageCreateInfo &ci) const {
        const bool sparse_supported = ci.imageType == VK_IMAGE_TYPE_3D
                                          ? device.IsSparseResidencyImage3DSupported()
                                          : device.IsSparseResidencyImage2DSupported();
        if (ci.imageType == VK_IMAGE_TYPE_1D ||
            (ci.usage & (VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) != 0 ||
            ci.samples != VK_SAMPLE_COUNT_1_BIT ||
            !sparse_supported) {
            return vk::Image{};
        }
        VkImageCreateInfo sparse_ci = ci;
        // Large sparse virtual texture arrays (e.g. 8192x8192x68 in Mario Kart World) are not cubemaps;
        // keeping CUBE_COMPATIBLE_BIT can fail sparse residency creation or tile binding on some drivers.
        if (sparse_ci.arrayLayers > 6) {
            sparse_ci.flags &= ~VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
        }
        sparse_ci.flags |= VK_IMAGE_CREATE_SPARSE_BINDING_BIT | VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT;
        VkImage sparse{};
        if (device.GetDispatchLoader().vkCreateImage(*device.GetLogical(), &sparse_ci, nullptr,
                                                     &sparse) != VK_SUCCESS) {
            return vk::Image{};
        }
        return vk::Image(sparse, ci.usage, *device.GetLogical(), allocator, VK_NULL_HANDLE,
                         device.GetDispatchLoader());
    }

    vk::Image MemoryAllocator::CreateImage(const VkImageCreateInfo &ci) const
    {
        VkImageCreateInfo safe_image_ci = ci;
        safe_image_ci.extent.width = (std::max)(1u, safe_image_ci.extent.width);
        safe_image_ci.extent.height = (std::max)(1u, safe_image_ci.extent.height);
        safe_image_ci.extent.depth = (std::max)(1u, safe_image_ci.extent.depth);

        const u64 img_pixels = static_cast<u64>(safe_image_ci.extent.width) *
                               static_cast<u64>(safe_image_ci.extent.height);
        const u64 texels = img_pixels * static_cast<u64>(safe_image_ci.extent.depth) *
                           static_cast<u64>(safe_image_ci.arrayLayers);
        const bool is_giant_rt = img_pixels > 4096ULL * 4096ULL;
        const bool is_attachment_or_msaa =
            (safe_image_ci.usage & (VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) != 0 ||
            safe_image_ci.samples != VK_SAMPLE_COUNT_1_BIT;

        if (!is_attachment_or_msaa && texels > MaxBackedImageTexels &&
            safe_image_ci.imageType != VK_IMAGE_TYPE_1D) {
            u64 req_bytes = 0;
            VkImage probe{};
            const auto& dld = device.GetDispatchLoader();
            if (dld.vkCreateImage(*device.GetLogical(), &safe_image_ci, nullptr, &probe) == VK_SUCCESS) {
                VkMemoryRequirements req{};
                dld.vkGetImageMemoryRequirements(*device.GetLogical(), probe, &req);
                req_bytes = req.size;
                dld.vkDestroyImage(*device.GetLogical(), probe, nullptr);
            }
            if (IsTooLargeToBack(texels, req_bytes)) {
                const u64 budget = device.GetDeviceMemoryBudget();
                const u64 usage = budget != 0 ? device.GetDeviceMemoryUsage() : 0;
                const LargeImageAdmission admission{
                    .texels = texels,
                    .bytes = req_bytes,
                    .max_allocation_size = device.GetMaxMemoryAllocationSize(),
                    .free_bytes = budget > usage ? budget - usage : device.GetDeviceLocalHeapSize(),
                    .unified_memory = device.IsIntegrated(),
                    .sparse_residency = device.IsSparseResidencyImage2DSupported(),
                };
                if (AdmitLargeImage(admission) == LargeImagePlan::Reject) {
                    if (vk::Image sparse = CreateUnbackedImage(safe_image_ci)) {
                        static std::atomic<u32> rejected{};
                        if (rejected.fetch_add(1, std::memory_order_relaxed) < 32) {
                            LOG_WARNING(Render_Vulkan,
                                        "Image {}x{}x{} ({} levels, {} layers, format {}) {} MiB exceeds dense budget; using unbacked sparse image",
                                        safe_image_ci.extent.width, safe_image_ci.extent.height,
                                        safe_image_ci.extent.depth, safe_image_ci.mipLevels,
                                        safe_image_ci.arrayLayers, static_cast<u32>(safe_image_ci.format),
                                        req_bytes >> 20);
                        }
                        return sparse;
                    }
                }
            }
        }

        const VmaAllocationCreateFlags low_ram_strategy =
            device.IsLowRamAndroid() ? VMA_ALLOCATION_CREATE_STRATEGY_MIN_MEMORY_BIT : 0U;
        const VmaAllocationCreateInfo alloc_ci = {
                .flags = VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT | low_ram_strategy,
                .usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
                .requiredFlags = is_giant_rt ? static_cast<VkMemoryPropertyFlags>(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) : 0U,
                .preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                .memoryTypeBits = 0,
                .pool = VK_NULL_HANDLE,
                .pUserData = nullptr,
                .priority = 0.f,
        };

        VkImage handle{};
        VmaAllocation allocation{};
        VmaAllocationInfo alloc_info{};
        VkResult res_image = vmaCreateImage(allocator, &safe_image_ci, &alloc_ci, &handle, &allocation, &alloc_info);
        if (res_image != VK_SUCCESS) {
            auto alloc_ci_relax = alloc_ci;
            alloc_ci_relax.flags &= ~VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT;
            alloc_ci_relax.requiredFlags = 0;
            res_image = vmaCreateImage(allocator, &safe_image_ci, &alloc_ci_relax, &handle, &allocation, &alloc_info);
        }
        if (res_image != VK_SUCCESS) {
            pressure_events.fetch_add(1, std::memory_order_relaxed);
            auto alloc_ci_spill = alloc_ci;
            alloc_ci_spill.flags &= ~(VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT |
                                      VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT);
            alloc_ci_spill.usage = VMA_MEMORY_USAGE_AUTO;
            alloc_ci_spill.requiredFlags = 0;
            alloc_ci_spill.preferredFlags = 0;
            res_image = vmaCreateImage(allocator, &safe_image_ci, &alloc_ci_spill, &handle, &allocation, &alloc_info);
        }
#ifndef __ANDROID__
        if (res_image == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
            auto alloc_ci_host = alloc_ci;
            alloc_ci_host.flags &= ~(VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT |
                                     VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT);
            alloc_ci_host.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
            alloc_ci_host.requiredFlags = 0;
            alloc_ci_host.preferredFlags = 0;
            res_image = vmaCreateImage(allocator, &safe_image_ci, &alloc_ci_host, &handle, &allocation, &alloc_info);
        }
#else
        if (res_image == VK_ERROR_OUT_OF_DEVICE_MEMORY &&
            texels < (4ULL * 1024ULL * 1024ULL)) {
            auto alloc_ci_host = alloc_ci;
            alloc_ci_host.flags &= ~(VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT |
                                     VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT);
            alloc_ci_host.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
            alloc_ci_host.requiredFlags = 0;
            alloc_ci_host.preferredFlags = 0;
            res_image = vmaCreateImage(allocator, &safe_image_ci, &alloc_ci_host, &handle, &allocation, &alloc_info);
        }
#endif
        if (res_image != VK_SUCCESS && is_attachment_or_msaa) {
            auto alloc_ci_min = alloc_ci;
            alloc_ci_min.flags = VMA_ALLOCATION_CREATE_STRATEGY_MIN_MEMORY_BIT;
            alloc_ci_min.usage = VMA_MEMORY_USAGE_AUTO;
            alloc_ci_min.requiredFlags = 0;
            alloc_ci_min.preferredFlags = 0;
            res_image = vmaCreateImage(allocator, &safe_image_ci, &alloc_ci_min, &handle, &allocation, &alloc_info);
        }
        if (res_image != VK_SUCCESS && !is_attachment_or_msaa &&
            safe_image_ci.imageType != VK_IMAGE_TYPE_1D) {
            if (vk::Image sparse = CreateUnbackedImage(safe_image_ci)) {
                static std::atomic<u32> fallback_logged{};
                if (fallback_logged.fetch_add(1, std::memory_order_relaxed) < 32) {
                    LOG_WARNING(Render_Vulkan,
                                "Image {}x{}x{} ({} levels, {} layers, format {}) out of memory ({}); using unbacked sparse image",
                                safe_image_ci.extent.width, safe_image_ci.extent.height,
                                safe_image_ci.extent.depth, safe_image_ci.mipLevels,
                                safe_image_ci.arrayLayers, static_cast<u32>(safe_image_ci.format),
                                static_cast<s32>(res_image));
                }
                return sparse;
            }
        }
        if (res_image != VK_SUCCESS) {
            LOG_CRITICAL(Render_Vulkan,
                         "Image allocation failed: {}x{}x{} mips={} layers={} fmt={} usage={:#x} result={}",
                         safe_image_ci.extent.width, safe_image_ci.extent.height,
                         safe_image_ci.extent.depth, safe_image_ci.mipLevels,
                         safe_image_ci.arrayLayers, static_cast<u32>(safe_image_ci.format),
                         safe_image_ci.usage, static_cast<s32>(res_image));
        }
        vk::Check(res_image);

        // Log GPU memory allocation for images
        if (GPU::Logging::IsMemoryTrackingActive()) [[unlikely]] {
            GPU::Logging::GPULogger::GetInstance().LogMemoryAllocation(
                reinterpret_cast<uintptr_t>(alloc_info.deviceMemory),
                static_cast<u64>(alloc_info.size),
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT
            );
        }

        return vk::Image(handle, ci.usage, *device.GetLogical(), allocator, allocation,
                         device.GetDispatchLoader());
    }

    vk::Buffer MemoryAllocator::CreateBuffer(const VkBufferCreateInfo &ci, MemoryUsage usage) const {
        // MESA will do memcpy() if not marked as host cached, so just force mark it for most buffers
        auto const anv_flags = (usage == MemoryUsage::Stream
            && device.GetDriverID() == VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA)
            ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT : 0;
        const VmaAllocationCreateFlags low_ram_strategy =
            device.IsLowRamAndroid() ? VMA_ALLOCATION_CREATE_STRATEGY_MIN_MEMORY_BIT : 0U;
        const VmaAllocationCreateInfo alloc_ci = {
            .flags = VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT | MemoryUsageVmaFlags(usage) |
                     low_ram_strategy,
            .usage = MemoryUsageVma(usage),
            .requiredFlags = 0,
            .preferredFlags = MemoryUsagePreferredVmaFlags(usage) | anv_flags,
            .memoryTypeBits = usage == MemoryUsage::Stream ? 0u : valid_memory_types,
            .pool = VK_NULL_HANDLE,
            .pUserData = nullptr,
            .priority = 0.f,
        };

        VkBufferCreateInfo safe_ci = ci;
        if (safe_ci.size == 0) {
            safe_ci.size = 16;
        }

        VkBuffer handle{};
        VmaAllocationInfo alloc_info{};
        VmaAllocation allocation{};
        VkMemoryPropertyFlags property_flags{};

        VkResult res_buffer = vmaCreateBuffer(allocator, &safe_ci, &alloc_ci, &handle, &allocation, &alloc_info);
        if (res_buffer != VK_SUCCESS) {
            auto alloc_ci_relax = alloc_ci;
            alloc_ci_relax.flags &= ~VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT;
            res_buffer = vmaCreateBuffer(allocator, &safe_ci, &alloc_ci_relax, &handle, &allocation, &alloc_info);
            if (res_buffer != VK_SUCCESS && (alloc_ci_relax.preferredFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
                alloc_ci_relax.preferredFlags &= ~VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
                res_buffer = vmaCreateBuffer(allocator, &safe_ci, &alloc_ci_relax, &handle, &allocation, &alloc_info);
            }
        }
        if (res_buffer != VK_SUCCESS) {
            LOG_CRITICAL(Render_Vulkan, "Buffer allocation failed: bytes={}, usage={}, buffer_flags={:#x}, result={}",
                         safe_ci.size, static_cast<u32>(usage), safe_ci.usage, static_cast<s32>(res_buffer));
        }
        vk::Check(res_buffer);
        vmaGetAllocationMemoryProperties(allocator, allocation, &property_flags);

        // Log GPU memory allocation for buffers
        if (GPU::Logging::IsMemoryTrackingActive()) [[unlikely]] {
            GPU::Logging::GPULogger::GetInstance().LogMemoryAllocation(
                reinterpret_cast<uintptr_t>(alloc_info.deviceMemory),
                static_cast<u64>(alloc_info.size),
                property_flags
            );
        }

        u8 *data = reinterpret_cast<u8 *>(alloc_info.pMappedData);
        const std::span<u8> mapped_data = data ? std::span<u8>{data, safe_ci.size} : std::span<u8>{};
        const bool is_coherent = (property_flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;

        return vk::Buffer(handle, *device.GetLogical(), allocator, allocation, mapped_data,
                          is_coherent,
                          device.GetDispatchLoader());
    }

    MemoryCommit MemoryAllocator::Commit(const VkMemoryRequirements &reqs, MemoryUsage usage)
    {
        // vmaAllocateMemory() does not accept VMA_MEMORY_USAGE_AUTO* (returns VK_ERROR_FEATURE_NOT_PRESENT
        // in VMA 3.x because there is no VkBufferCreateInfo/VkImageCreateInfo). Use VMA_MEMORY_USAGE_UNKNOWN
        // with explicit property flags and the image's exact memoryTypeBits.
        const VmaAllocationCreateFlags low_ram_strategy =
            device.IsLowRamAndroid() ? VMA_ALLOCATION_CREATE_STRATEGY_MIN_MEMORY_BIT : 0U;
        VmaAllocationCreateInfo ci{};
        ci.flags = VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT | MemoryUsageVmaFlags(usage) |
                   low_ram_strategy;
        ci.usage = VMA_MEMORY_USAGE_UNKNOWN;
        const u32 masked_types = reqs.memoryTypeBits & valid_memory_types;
        ci.memoryTypeBits = masked_types != 0 ? masked_types : reqs.memoryTypeBits;
        ci.requiredFlags = 0;
        ci.preferredFlags = MemoryUsagePropertyFlags(usage) | MemoryUsagePreferredVmaFlags(usage);

        VmaAllocation a{};
        VmaAllocationInfo info{};

        VkResult res = vmaAllocateMemory(allocator, &reqs, &ci, &a, &info);

        if (res != VK_SUCCESS) {
            // Relax 1: drop budget constraint
            auto ci2 = ci;
            ci2.flags &= ~VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT;
            res = vmaAllocateMemory(allocator, &reqs, &ci2, &a, &info);

            // Relax 2: drop preferred flags and valid_memory_types mask
            if (res != VK_SUCCESS) {
                auto ci3 = ci2;
                ci3.preferredFlags = 0;
                ci3.memoryTypeBits = reqs.memoryTypeBits;
                res = vmaAllocateMemory(allocator, &reqs, &ci3, &a, &info);
            }
        }

        vk::Check(res);
        return MemoryCommit(allocator, a, info);
    }

    MemoryCommit MemoryAllocator::Commit(const vk::Buffer &buffer, MemoryUsage usage) {
        // Allocate memory appropriate for this buffer automatically
        const auto vma_usage = MemoryUsageVma(usage);

        const VmaAllocationCreateFlags low_ram_strategy =
            device.IsLowRamAndroid() ? VMA_ALLOCATION_CREATE_STRATEGY_MIN_MEMORY_BIT : 0U;
        VmaAllocationCreateInfo ci{};
        ci.flags = VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT | MemoryUsageVmaFlags(usage) |
                   low_ram_strategy;
        ci.usage = vma_usage;
        ci.requiredFlags = 0;
        ci.preferredFlags = MemoryUsagePreferredVmaFlags(usage);
        ci.pool = VK_NULL_HANDLE;
        ci.pUserData = nullptr;
        ci.priority = 0.0f;

        const VkBuffer raw = *buffer;

        VmaAllocation a{};
        VmaAllocationInfo info{};

        // Let VMA infer memory requirements from the buffer
        VkResult res = vmaAllocateMemoryForBuffer(allocator, raw, &ci, &a, &info);

        if (res != VK_SUCCESS) {
            auto ci2 = ci;
            ci2.flags &= ~VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT;
            res = vmaAllocateMemoryForBuffer(allocator, raw, &ci2, &a, &info);

            if (res != VK_SUCCESS && (ci.preferredFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
                auto ci3 = ci2;
                ci3.preferredFlags &= ~VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
                res = vmaAllocateMemoryForBuffer(allocator, raw, &ci3, &a, &info);
            }
        }

        vk::Check(res);
        vk::Check(vmaBindBufferMemory2(allocator, a, 0, raw, nullptr));
        return MemoryCommit(allocator, a, info);
    }

    u64 MemoryAllocator::GetDeviceMemorySlack() const {
        const u64 budget = device.GetDeviceMemoryBudget();
        const u64 usage = device.GetDeviceMemoryUsage();
        return budget > usage ? (budget - usage) : 0;
    }

} // namespace Vulkan
