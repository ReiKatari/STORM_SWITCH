// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <mutex>
#include <unordered_set>
#include <vector>

#include <boost/container/small_vector.hpp>
#include <fmt/format.h>

#include "video_core/renderer_vulkan/pipeline_helper.h"
#include "video_core/renderer_vulkan/pipeline_statistics.h"
#include "video_core/renderer_vulkan/vk_buffer_cache.h"
#include "video_core/renderer_vulkan/vk_compute_pipeline.h"
#include "video_core/renderer_vulkan/vk_descriptor_pool.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_update_descriptor.h"
#include "video_core/shader_notify.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"
#include "video_core/gpu_logging/gpu_logging.h"
#include "common/logging.h"
#include "common/settings.h"

namespace Vulkan {

namespace {
std::mutex timed_out_compute_pipelines_mutex;
std::unordered_set<const void*> timed_out_compute_pipelines;

void ClearTimedOutComputePipeline(const void* ptr) noexcept {
    std::scoped_lock lock{timed_out_compute_pipelines_mutex};
    timed_out_compute_pipelines.erase(ptr);
}

bool IsComputePipelineTimedOut(const void* ptr) noexcept {
    std::scoped_lock lock{timed_out_compute_pipelines_mutex};
    return timed_out_compute_pipelines.contains(ptr);
}

void MarkComputePipelineTimedOut(const void* ptr) noexcept {
    std::scoped_lock lock{timed_out_compute_pipelines_mutex};
    timed_out_compute_pipelines.insert(ptr);
}
} // Anonymous namespace

using Shader::ImageBufferDescriptor;
using Shader::Backend::SPIRV::RESCALING_LAYOUT_WORDS_OFFSET;
using Tegra::Texture::TexturePair;

ComputePipeline::ComputePipeline(const Device& device_, Scheduler& scheduler, vk::PipelineCache& pipeline_cache_,
                                 DescriptorPool& descriptor_pool,
                                 GuestDescriptorQueue& guest_descriptor_queue_,
                                 DescriptorBufferRing& descriptor_buffer_ring_,
                                 Common::ThreadWorker* thread_worker,
                                 PipelineStatistics* pipeline_statistics,
                                 VideoCore::ShaderNotify* shader_notify, const Shader::Info& info_,
                                 vk::ShaderModule spv_module_, u64 shader_hash_,
                                 const CompileGate* compile_gate_)
    : device{device_},
      pipeline_cache(pipeline_cache_), guest_descriptor_queue{guest_descriptor_queue_},
      descriptor_buffer_ring{descriptor_buffer_ring_}, info{info_},
      shader_hash{shader_hash_}, spv_module(std::move(spv_module_)), compile_gate{compile_gate_} {
    ClearTimedOutComputePipeline(this);
    VideoCore::ShaderNotify* const active_notify = thread_worker ? shader_notify : nullptr;
    if (active_notify) {
        active_notify->MarkShaderBuilding();
    }
    std::copy_n(info.constant_buffer_used_sizes.begin(), uniform_buffer_sizes.size(),
                uniform_buffer_sizes.begin());
    num_descriptor_entries = NumDescriptorEntries(info);

    DescriptorLayoutBuilder builder{device};
    builder.Add(info, VK_SHADER_STAGE_COMPUTE_BIT);

    uses_push_descriptor = builder.CanUsePushDescriptor();
    uses_descriptor_buffer = builder.CanUseDescriptorBuffer() && descriptor_buffer_ring.IsValid();
    descriptor_set_layout =
        builder.CreateDescriptorSetLayout(uses_push_descriptor, uses_descriptor_buffer);
    if (uses_descriptor_buffer) {
        descriptor_buffer_layout = builder.MakeDescriptorBufferLayout(*descriptor_set_layout);
        if (!descriptor_buffer_ring.CanAllocate(descriptor_buffer_layout.size)) {
            LOG_WARNING(Render_Vulkan,
                        "Compute shader {:016X} needs {} descriptor bytes per dispatch "
                        "(chunk_capacity={}), falling back to descriptor sets",
                        shader_hash, descriptor_buffer_layout.size,
                        descriptor_buffer_ring.ChunkCapacity());
            uses_descriptor_buffer = false;
            descriptor_buffer_layout = {};
            descriptor_set_layout = builder.CreateDescriptorSetLayout(uses_push_descriptor);
        }
    }
    pipeline_layout = builder.CreatePipelineLayout(*descriptor_set_layout);
    if (!uses_descriptor_buffer) {
        descriptor_update_template =
            builder.CreateTemplate(*descriptor_set_layout, *pipeline_layout, uses_push_descriptor);
        if (!uses_push_descriptor) {
            descriptor_allocator =
                descriptor_pool.Allocator(device, scheduler, *descriptor_set_layout, info);
        }
    }

    auto func{[this, active_notify, pipeline_statistics] {
        bool completed_notified = false;
        auto finish_build = [&] {
            if (completed_notified) {
                return;
            }
            completed_notified = true;
            {
                std::scoped_lock lock{build_mutex};
                is_built.store(true, std::memory_order_release);
            }
            ClearTimedOutComputePipeline(this);
            build_condvar.notify_all();
            if (active_notify) {
                active_notify->MarkShaderComplete();
            }
        };
        auto compile_impl = [&] {
            if (cancel_build.load(std::memory_order_acquire)) {
                spv_module.reset();
                return;
            }
            const VkPipelineShaderStageRequiredSubgroupSizeCreateInfoEXT subgroup_size_ci{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO_EXT,
                .pNext = nullptr,
                .requiredSubgroupSize = GuestWarpSize,
            };
            const bool uses_warp_ops = info.uses_subgroup_vote || info.uses_subgroup_invocation_id ||
                                       info.uses_subgroup_shuffles || info.uses_subgroup_mask ||
                                       info.uses_quad_shuffles || info.uses_fswzadd;
            VkPipelineCreateFlags flags{};
            if (device.IsKhrPipelineExecutablePropertiesEnabled() && Settings::values.renderer_debug.GetValue()) {
                flags |= VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR;
            }
            if (uses_descriptor_buffer) {
                flags |= VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT;
            }
            if (Settings::values.skip_pipeline_optimization.GetValue() &&
                !Settings::IsCurrentProgramSwitch2()) {
                flags |= VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT;
            }
            static const bool dump_compute_hash = Settings::GetDebugOverride("STORM_DUMP_COMPUTE_HASH") != nullptr;
            if (dump_compute_hash) {
                LOG_INFO(Render_Vulkan, "Creating compute pipeline {:016X} (flags={:#x})",
                         shader_hash, flags);
            }
            const VkComputePipelineCreateInfo compute_ci{
                .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                .pNext = nullptr,
                .flags = flags,
                .stage{
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                    .pNext = (device.IsExtSubgroupSizeControlSupported() && uses_warp_ops)
                                 ? &subgroup_size_ci
                                 : nullptr,
                    .flags = 0,
                    .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                    .module = *spv_module,
                    .pName = "main",
                    .pSpecializationInfo = nullptr,
                },
                .layout = *pipeline_layout,
                .basePipelineHandle = 0,
                .basePipelineIndex = 0,
            };
            try {
                pipeline = device.GetLogical().CreateComputePipeline(compute_ci, *pipeline_cache);
                if (GPU::Logging::IsActive()) {
                    GPU::Logging::GPULogger::GetInstance().LogPipelineStateChange(
                        "ComputePipeline created");
                }
                if (pipeline_statistics && pipeline) {
                    pipeline_statistics->Collect(device, *pipeline);
                }
            } catch (const vk::Exception& exception) {
                LOG_CRITICAL(Render_Vulkan, "Compute pipeline {:016X} build failed: {}", shader_hash,
                             exception.what());
            } catch (const std::exception& exception) {
                LOG_CRITICAL(Render_Vulkan, "Compute pipeline {:016X} build exception: {}", shader_hash,
                             exception.what());
            } catch (...) {
                LOG_CRITICAL(Render_Vulkan, "Compute pipeline {:016X} build unknown exception",
                             shader_hash);
            }
            // Per Vulkan 1.0 spec sec. 9.1, VkShaderModule is not needed once pipeline creation finishes.
            spv_module.reset();
        };
        if (compile_gate) {
            compile_gate->RunGated(compile_impl, &cancel_build);
        } else {
            compile_impl();
        }
        finish_build();
        {
            std::scoped_lock lock{build_mutex};
            active_tasks.fetch_sub(1U, std::memory_order_acq_rel);
            build_condvar.notify_all();
        }
    }};
    if (thread_worker) {
        const auto priority = active_notify ? Common::ThreadWorker::Priority::High
                                            : Common::ThreadWorker::Priority::Low;
        active_tasks.fetch_add(1U, std::memory_order_acq_rel);
        try {
            thread_worker->QueueWork(std::move(func), priority);
        } catch (...) {
            {
                std::scoped_lock lock{build_mutex};
                is_built.store(true, std::memory_order_release);
                active_tasks.fetch_sub(1U, std::memory_order_acq_rel);
                build_condvar.notify_all();
            }
            ClearTimedOutComputePipeline(this);
            if (active_notify) {
                active_notify->MarkShaderComplete();
            }
            throw;
        }
    } else {
        active_tasks.fetch_add(1U, std::memory_order_acq_rel);
        func();
    }
}

ComputePipeline::~ComputePipeline() {
    cancel_build.store(true, std::memory_order_release);
    if (compile_gate) {
        compile_gate->NotifyAll();
    }
    std::unique_lock lock{build_mutex};
    build_condvar.wait(lock, [this] {
        return active_tasks.load(std::memory_order_acquire) == 0;
    });
}

bool ComputePipeline::WaitBuiltOnEmulationThreadSlow(Scheduler& scheduler,
                                                     std::chrono::milliseconds timeout) noexcept {
    if (is_built.load(std::memory_order_acquire)) {
        ClearTimedOutComputePipeline(this);
        return static_cast<bool>(pipeline);
    }
    if (scheduler.IsLost()) {
        return false;
    }
    const CompileGate::WaitScope wait_scope{compile_gate};
    // Dispatch already-recorded commands to the Vulkan scheduler worker so prior work keeps
    // encoding and submitting in parallel while the GPU emulation thread waits.
    scheduler.DispatchWork();

    if (IsComputePipelineTimedOut(this)) {
        std::unique_lock lock{build_mutex};
        const bool built = build_condvar.wait_for(lock, std::chrono::milliseconds{15}, [this] {
            return is_built.load(std::memory_order_acquire);
        });
        if (!built) {
            return false;
        }
        lock.unlock();
        ClearTimedOutComputePipeline(this);
        return static_cast<bool>(pipeline);
    }

#ifdef __ANDROID__
    constexpr auto MAX_ASYNC_WAIT = std::chrono::milliseconds{2000};
#else
    constexpr auto MAX_ASYNC_WAIT = std::chrono::milliseconds{4000};
#endif
    const auto effective_timeout =
        Settings::values.use_asynchronous_shaders.GetValue()
            ? (std::min)(timeout, MAX_ASYNC_WAIT)
            : timeout;
    static constexpr auto SLICE = std::chrono::milliseconds{25};
    const auto deadline = std::chrono::steady_clock::now() + effective_timeout;
    std::unique_lock lock{build_mutex};
    while (!is_built.load(std::memory_order_acquire)) {
        if (scheduler.IsLost()) {
            return false;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            lock.unlock();
            if (effective_timeout >= std::chrono::milliseconds{500}) {
                MarkComputePipelineTimedOut(this);
                static std::atomic<u64> timeout_warn_count{0};
                const u64 n = timeout_warn_count.fetch_add(1, std::memory_order_relaxed) + 1;
                if (n <= 8 || (n & (n - 1)) == 0) {
                    LOG_WARNING(Render_Vulkan,
                                "Compute pipeline {:016X} build timed out after {} ms on GPU thread "
                                "(skipping dispatch without blocking Vulkan scheduler; count={})",
                                shader_hash, effective_timeout.count(), n);
                }
            }
            return false;
        }
        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
        const auto step = (std::min)(SLICE, (std::max)(remaining, std::chrono::milliseconds{1}));
        build_condvar.wait_for(lock, step, [this] {
            return is_built.load(std::memory_order_acquire);
        });
    }
    lock.unlock();
    ClearTimedOutComputePipeline(this);
    return static_cast<bool>(pipeline);
}

ComputePipeline::ConfigureResult ComputePipeline::Configure(
    Tegra::Engines::KeplerCompute& kepler_compute, Tegra::MemoryManager& gpu_memory,
    Scheduler& scheduler, BufferCache& buffer_cache, TextureCache& texture_cache,
    PipelineCache& pipelines) {
    guest_descriptor_queue.Acquire(scheduler, num_descriptor_entries, uses_descriptor_buffer);

    buffer_cache.SetComputeUniformBufferState(info.constant_buffer_mask, &uniform_buffer_sizes);
    buffer_cache.UnbindComputeStorageBuffers();
    size_t ssbo_index{};
    for (const auto& desc : info.storage_buffers_descriptors) {
        ASSERT(desc.count == 1);
        buffer_cache.BindComputeStorageBuffer(ssbo_index, desc.cbuf_index, desc.cbuf_offset,
                                              desc.is_written, desc.indirect_offset);
        ++ssbo_index;
    }

    texture_cache.SynchronizeDescriptors(true);

    boost::container::small_vector<VideoCommon::ImageViewInOut, 64> views;
    boost::container::small_vector<VideoCommon::SamplerId, 64> samplers;

    const auto& qmd{kepler_compute.launch_description};
    const bool via_header_index{qmd.linked_tsc != 0};
    const auto read_handle{[&](const auto& desc, u32 index) {
        const auto safe_read_u32 = [&](GPUVAddr addr) -> u32 {
            if (addr == 0 || !gpu_memory.IsFullyMappedRange(addr, sizeof(u32))) {
                return 0U;
            }
            return gpu_memory.Read<u32>(addr);
        };
        if (((qmd.const_buffer_enable_mask >> desc.cbuf_index) & 1) == 0) {
            return TexturePair(0U, via_header_index);
        }
        const GPUVAddr base_cbuf{kepler_compute.ConstBufferAddress(desc.cbuf_index)};
        if (base_cbuf == 0) {
            return TexturePair(0U, via_header_index);
        }
        const u32 index_offset{index << desc.size_shift};
        u32 offset{desc.cbuf_offset + index_offset};
        if constexpr (std::is_same_v<decltype(desc), const Shader::TextureDescriptor&> ||
                      std::is_same_v<decltype(desc), const Shader::TextureBufferDescriptor&>) {
            if (desc.has_index_cbuf) {
                if (((qmd.const_buffer_enable_mask >> desc.index_cbuf_index) & 1) != 0) {
                    const GPUVAddr idx_cbuf{kepler_compute.ConstBufferAddress(desc.index_cbuf_index)};
                    if (idx_cbuf != 0) {
                        offset += safe_read_u32(idx_cbuf + desc.index_cbuf_offset) << desc.index_shift;
                    }
                }
            }
        }
        const GPUVAddr addr{base_cbuf + offset};
        if constexpr (std::is_same_v<decltype(desc), const Shader::TextureDescriptor&> ||
                      std::is_same_v<decltype(desc), const Shader::TextureBufferDescriptor&>) {
            if (desc.has_secondary) {
                const GPUVAddr sec_cbuf{
                    ((qmd.const_buffer_enable_mask >> desc.secondary_cbuf_index) & 1) != 0
                        ? kepler_compute.ConstBufferAddress(desc.secondary_cbuf_index)
                        : GPUVAddr{0}};
                const u32 secondary_offset{desc.secondary_cbuf_offset};
                const GPUVAddr separate_addr{sec_cbuf != 0 ? sec_cbuf + secondary_offset : GPUVAddr{0}};
                const u32 lhs_raw{(safe_read_u32(addr) << desc.shift_left) & desc.mask};
                const u32 rhs_raw{(safe_read_u32(separate_addr) << desc.secondary_shift_left) &
                                  desc.secondary_mask};
                return TexturePair(lhs_raw | rhs_raw, via_header_index);
            }
        }
        u32 raw{safe_read_u32(addr)};
        if constexpr (std::is_same_v<decltype(desc), const Shader::TextureDescriptor&> ||
                      std::is_same_v<decltype(desc), const Shader::TextureBufferDescriptor&>) {
            raw = (raw << desc.shift_left) & desc.mask;
        }
        return TexturePair(raw, via_header_index);
    }};
    const auto add_image{[&](const auto& desc, bool blacklist) {
        for (u32 index = 0; index < desc.count; ++index) {
            const auto handle{read_handle(desc, index)};
            views.push_back({
                .index = handle.first,
                .blacklist = blacklist,
                .id = {},
            });
        }
    }};
    for (const auto& desc : info.texture_buffer_descriptors) {
        add_image(desc, false);
    }
    for (const auto& desc : info.image_buffer_descriptors) {
        add_image(desc, false);
    }
    for (const auto& desc : info.texture_descriptors) {
        for (u32 index = 0; index < desc.count; ++index) {
            const auto handle{read_handle(desc, index)};
            views.push_back({handle.first});

            VideoCommon::SamplerId sampler = texture_cache.GetSamplerId(handle.second, true);
            samplers.push_back(sampler);
        }
    }
    for (const auto& desc : info.image_descriptors) {
        add_image(desc, desc.is_written);
    }
    texture_cache.FillImageViews(std::span(views.data(), views.size()), true);

    buffer_cache.UnbindComputeTextureBuffers();
    size_t index{};
    const auto add_buffer{[&](const auto& desc) {
        constexpr bool is_image = std::is_same_v<decltype(desc), const ImageBufferDescriptor&>;
        for (u32 i = 0; i < desc.count; ++i) {
            bool is_written{false};
            if constexpr (is_image) {
                is_written = desc.is_written;
            }
            ImageView& image_view = texture_cache.GetImageView(views[index].id);
            PixelFormat format{image_view.format};
            if constexpr (is_image) {
                if (const auto explicit_format{PixelFormatFromImageFormat(desc.format)}) {
                    format = *explicit_format;
                }
            }
            buffer_cache.BindComputeTextureBuffer(index, image_view.GpuAddr(),
                                                  image_view.BufferSize(), format,
                                                  is_written, is_image);
            ++index;
        }
    }};
    std::ranges::for_each(info.texture_buffer_descriptors, add_buffer);
    std::ranges::for_each(info.image_buffer_descriptors, add_buffer);

    if (kepler_compute.IsNativeMode() && !IsBuilt()) {
        bool outputs_hold_gpu_data = !info.stores_global_memory &&
                                     buffer_cache.ComputeWritesHoldGpuData();
        bool has_written_output = false;
        for (const auto& desc : info.storage_buffers_descriptors) {
            if (desc.is_written) {
                has_written_output = true;
                break;
            }
        }
        if (!has_written_output) {
            for (const auto& desc : info.image_buffer_descriptors) {
                if (desc.is_written) {
                    has_written_output = true;
                    break;
                }
            }
        }
        const size_t img_view_base =
            Shader::NumDescriptors(info.texture_buffer_descriptors) +
            Shader::NumDescriptors(info.image_buffer_descriptors) +
            Shader::NumDescriptors(info.texture_descriptors);
        size_t img_offset = 0;
        for (const auto& desc : info.image_descriptors) {
            if (desc.is_written) {
                has_written_output = true;
                for (u32 i = 0; i < desc.count; ++i) {
                    outputs_hold_gpu_data &=
                        texture_cache.StorageViewHoldsShaderWrites(views[img_view_base + img_offset + i].id);
                }
            }
            img_offset += desc.count;
        }
        outputs_hold_gpu_data &= has_written_output;
        if (pipelines.SkipUnbuiltDispatch(*this, outputs_hold_gpu_data)) {
            return ConfigureResult::Skipped;
        }
    }

    if (!pipelines.WaitComputePipelineBuilt(*this)) {
        return ConfigureResult::Skipped;
    }

    buffer_cache.UpdateComputeBuffers();
    buffer_cache.BindHostComputeBuffers();
    if (buffer_cache.any_buffer_uploaded) {
        buffer_cache.runtime.PostCopyBarrier();
        buffer_cache.any_buffer_uploaded = false;
    }

    RescalingPushConstant rescaling;
    const VideoCommon::SamplerId* samplers_it{samplers.data()};
    const VideoCommon::ImageViewInOut* views_it{views.data()};
    PushImageDescriptors(texture_cache, guest_descriptor_queue, info, rescaling, samplers_it,
                         views_it);

#if STORM_ENABLE_GPU_CALL_LOGGING
    // Log compute pipeline binding
    if (GPU::Logging::IsVulkanCallLoggingActive()) [[unlikely]] {
        GPU::Logging::GPULogger::GetInstance().LogPipelineBind(true, "compute pipeline");
    }
#endif

    const DescriptorUpdateEntry* const descriptor_data{guest_descriptor_queue.UpdateData()};
    VkDeviceSize descriptor_buffer_offset{};
    u32 descriptor_buffer_chunk{};
    if (uses_descriptor_buffer) {
        DescriptorBufferRing::Allocation alloc{
            descriptor_buffer_ring.Allocate(scheduler, descriptor_buffer_layout.size)};
        if (!alloc.host && !scheduler.IsLost()) {
            scheduler.Finish();
            alloc = descriptor_buffer_ring.Allocate(scheduler, descriptor_buffer_layout.size);
        }
        if (!alloc.host) {
            static std::atomic<u64> compute_desc_alloc_warn_count{0};
            const u64 n = compute_desc_alloc_warn_count.fetch_add(1, std::memory_order_relaxed) + 1;
            if (n == 1 || (n & (n - 1)) == 0) {
                LOG_WARNING(Render_Vulkan,
                            "Compute shader {:016X} failed to reserve {} descriptor bytes "
                            "(chunk_capacity={}); skipping dispatch (count={})",
                            shader_hash, descriptor_buffer_layout.size,
                            descriptor_buffer_ring.ChunkCapacity(), n);
            }
            return ConfigureResult::Failed;
        }
        WriteDescriptorBuffer(device, descriptor_buffer_layout, descriptor_data, alloc.host);
        descriptor_buffer_ring.Flush(alloc, descriptor_buffer_layout.size);
        descriptor_buffer_offset = alloc.offset;
        descriptor_buffer_chunk = alloc.chunk;
    }

    const bool bind_descriptor_buffer{
        uses_descriptor_buffer && scheduler.UpdateDescriptorBufferChunk(descriptor_buffer_chunk)};
    const VkDescriptorBufferBindingInfoEXT descriptor_binding_info =
        bind_descriptor_buffer ? descriptor_buffer_ring.BindingInfo(descriptor_buffer_chunk)
                               : VkDescriptorBufferBindingInfoEXT{};

    const bool is_rescaling = !info.texture_descriptors.empty() || !info.image_descriptors.empty();
    scheduler.Record([this, descriptor_data, is_rescaling, descriptor_buffer_offset,
                      descriptor_binding_info, bind_descriptor_buffer,
                      rescaling_data = rescaling.Data()](vk::CommandBuffer cmdbuf) {
        if (bind_descriptor_buffer) {
            cmdbuf.BindDescriptorBuffersEXT(descriptor_binding_info);
        }
        if (!pipeline) {
            return;
        }
        cmdbuf.BindPipeline(VK_PIPELINE_BIND_POINT_COMPUTE, *pipeline);
        if (!descriptor_set_layout) {
            return;
        }
        if (is_rescaling) {
            cmdbuf.PushConstants(*pipeline_layout, VK_SHADER_STAGE_COMPUTE_BIT,
                                 RESCALING_LAYOUT_WORDS_OFFSET, sizeof(rescaling_data),
                                 rescaling_data.data());
        }
        if (uses_descriptor_buffer) {
            const u32 buffer_index{};
            cmdbuf.SetDescriptorBufferOffsetsEXT(VK_PIPELINE_BIND_POINT_COMPUTE, *pipeline_layout,
                                                 0, buffer_index, descriptor_buffer_offset);
        } else if (uses_push_descriptor) {
            cmdbuf.PushDescriptorSetWithTemplateKHR(*descriptor_update_template, *pipeline_layout,
                                                    0, descriptor_data);
        } else {
            const VkDescriptorSet descriptor_set{descriptor_allocator.Commit()};
            const vk::Device& dev{device.GetLogical()};
            dev.UpdateDescriptorSet(descriptor_set, *descriptor_update_template, descriptor_data);
            cmdbuf.BindDescriptorSets(VK_PIPELINE_BIND_POINT_COMPUTE, *pipeline_layout, 0,
                                      descriptor_set, nullptr);
        }
    });
    return ConfigureResult::Ready;
}

} // namespace Vulkan
