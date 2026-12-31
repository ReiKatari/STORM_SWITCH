// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstring>
#include <iostream>
#include <mutex>
#include <span>
#include <thread>
#include <unordered_set>

#include <boost/container/small_vector.hpp>
#include <boost/container/static_vector.hpp>
#include <fmt/format.h>

#include "video_core/renderer_vulkan/pipeline_helper.h"

#include "common/bit_field.h"
#include "common/cityhash.h"
#include "common/scope_exit.h"
#include "video_core/renderer_vulkan/maxwell_to_vk.h"
#include "video_core/renderer_vulkan/pipeline_statistics.h"
#include "video_core/renderer_vulkan/vk_buffer_cache.h"
#include "video_core/renderer_vulkan/vk_graphics_pipeline.h"
#include "video_core/renderer_vulkan/vk_wave_fp16_policy.h"
#include "video_core/renderer_vulkan/vk_render_pass_cache.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_texture_cache.h"
#include "video_core/renderer_vulkan/vk_update_descriptor.h"
#include "video_core/nx2.h"
#include "video_core/nx2_profile.h"
#include "video_core/oot_network.h"
#include "video_core/shader_notify.h"
#include "video_core/texture_cache/texture_cache.h"
#include "video_core/textures/workers.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/gpu_logging/gpu_logging.h"
#include "common/settings.h"

#if defined(_MSC_VER) && defined(NDEBUG)
#define LAMBDA_FORCEINLINE [[msvc::forceinline]]
#else
#define LAMBDA_FORCEINLINE
#endif

namespace Vulkan {
namespace {
using boost::container::small_vector;
using boost::container::static_vector;
using Shader::ImageBufferDescriptor;
using Shader::Backend::SPIRV::RENDERAREA_LAYOUT_OFFSET;
using Shader::Backend::SPIRV::RESCALING_LAYOUT_DOWN_FACTOR_OFFSET;
using Shader::Backend::SPIRV::RESCALING_LAYOUT_WORDS_OFFSET;
using Tegra::Texture::TexturePair;
using VideoCore::Surface::PixelFormat;
using VideoCore::Surface::PixelFormatFromDepthFormat;
using VideoCore::Surface::PixelFormatFromRenderTargetFormat;

constexpr size_t NUM_STAGES = Maxwell::MaxShaderStage;
std::atomic<u32> configure_warn_count{0};
std::mutex timed_out_pipelines_mutex;
std::unordered_set<const void*> timed_out_pipelines;

// Wave 1: AdaptiveLtoScheduler in vk_gpl_manager.cpp replaces fixed 48U Switch 2 LTO cap.

void ClearTimedOutPipeline(const void* ptr) noexcept {
    std::scoped_lock lock{timed_out_pipelines_mutex};
    timed_out_pipelines.erase(ptr);
}

bool IsPipelineTimedOut(const void* ptr) noexcept {
    std::scoped_lock lock{timed_out_pipelines_mutex};
    return timed_out_pipelines.contains(ptr);
}

void MarkPipelineTimedOut(const void* ptr) noexcept {
    std::scoped_lock lock{timed_out_pipelines_mutex};
    timed_out_pipelines.insert(ptr);
}

bool ShouldWarnConfigure() {
    const u32 count = configure_warn_count.load(std::memory_order_relaxed);
    return count < 16 && configure_warn_count.fetch_add(1, std::memory_order_relaxed) < 16;
}

// The stage of a program: task and mesh programs sit in the vertex and tessellation slots.
VkShaderStageFlagBits StageFlag(const Shader::Info& info, VkShaderStageFlagBits slot_stage) {
    if (info.is_task) {
        return VK_SHADER_STAGE_TASK_BIT_EXT;
    }
    if (info.is_mesh) {
        return VK_SHADER_STAGE_MESH_BIT_EXT;
    }
    return slot_stage;
}

DescriptorLayoutBuilder MakeBuilder(const Device& device, std::span<const Shader::Info> infos) {
    DescriptorLayoutBuilder builder{device};
    for (size_t index = 0; index < infos.size(); ++index) {
        static constexpr std::array stages{
            VK_SHADER_STAGE_VERTEX_BIT,
            VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
            VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
            VK_SHADER_STAGE_GEOMETRY_BIT,
            VK_SHADER_STAGE_FRAGMENT_BIT,
        };
        builder.Add(infos[index], StageFlag(infos[index], stages.at(index)));
    }
    return builder;
}

template <class StencilFace>
VkStencilOpState GetStencilFaceState(const StencilFace& face) {
    return {
        .failOp = MaxwellToVK::StencilOp(face.ActionStencilFail()),
        .passOp = MaxwellToVK::StencilOp(face.ActionDepthPass()),
        .depthFailOp = MaxwellToVK::StencilOp(face.ActionDepthFail()),
        .compareOp = MaxwellToVK::ComparisonOp(face.TestFunc()),
        .compareMask = 0,
        .writeMask = 0,
        .reference = 0,
    };
}

bool SupportsPrimitiveRestart(VkPrimitiveTopology topology) {
    static constexpr std::array unsupported_topologies{
        VK_PRIMITIVE_TOPOLOGY_POINT_LIST,
        VK_PRIMITIVE_TOPOLOGY_LINE_LIST,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_PATCH_LIST,
        // VK_PRIMITIVE_TOPOLOGY_QUAD_LIST_EXT,
    };
    return std::ranges::find(unsupported_topologies, topology) == unsupported_topologies.end();
}

bool IsLine(VkPrimitiveTopology topology) {
    static constexpr std::array line_topologies{
        VK_PRIMITIVE_TOPOLOGY_LINE_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_STRIP,
        // VK_PRIMITIVE_TOPOLOGY_LINE_LOOP_EXT,
    };
    return std::ranges::find(line_topologies, topology) != line_topologies.end();
}

VkViewportSwizzleNV UnpackViewportSwizzle(u16 swizzle) {
    union Swizzle {
        u32 raw;
        BitField<0, 3, Maxwell::ViewportSwizzle> x;
        BitField<4, 3, Maxwell::ViewportSwizzle> y;
        BitField<8, 3, Maxwell::ViewportSwizzle> z;
        BitField<12, 3, Maxwell::ViewportSwizzle> w;
    };
    const Swizzle unpacked{swizzle};
    return VkViewportSwizzleNV{
        .x = MaxwellToVK::ViewportSwizzle(unpacked.x),
        .y = MaxwellToVK::ViewportSwizzle(unpacked.y),
        .z = MaxwellToVK::ViewportSwizzle(unpacked.z),
        .w = MaxwellToVK::ViewportSwizzle(unpacked.w),
    };
}

PixelFormat DecodeFormat(u8 encoded_format) {
    const auto format{static_cast<Tegra::RenderTargetFormat>(encoded_format)};
    if (format == Tegra::RenderTargetFormat::NONE) {
        return PixelFormat::Invalid;
    }
    return PixelFormatFromRenderTargetFormat(format);
}

RenderPassKey MakeRenderPassKey(const FixedPipelineState& state, const Device& device) {
    RenderPassKey key{};
    std::ranges::transform(state.color_formats, key.color_formats.begin(), DecodeFormat);
    if (state.depth_enabled != 0) {
        const auto depth_format{static_cast<Tegra::DepthFormat>(state.depth_format.Value())};
        key.depth_format = PixelFormatFromDepthFormat(depth_format);
    } else {
        key.depth_format = PixelFormat::Invalid;
    }
    key.samples = device.ClampSampleCount(MaxwellToVK::MsaaMode(state.msaa_mode));
    const bool has_color = std::ranges::any_of(key.color_formats, [](PixelFormat format) {
        return format != PixelFormat::Invalid;
    });
    key.resolve_color =
        key.samples != VK_SAMPLE_COUNT_1_BIT && has_color && device.IsTiler();
    return key;
}

size_t NumAttachments(const FixedPipelineState& state) {
    size_t num{};
    for (size_t index = 0; index < Maxwell::NumRenderTargets; ++index) {
        const auto format{static_cast<Tegra::RenderTargetFormat>(state.color_formats[index])};
        if (format != Tegra::RenderTargetFormat::NONE) {
            num = index + 1;
        }
    }
    return num;
}

template <typename Spec>
bool Passes(const std::array<vk::ShaderModule, NUM_STAGES>& modules,
            const std::array<Shader::Info, NUM_STAGES>& stage_infos) {
    for (size_t stage = 0; stage < NUM_STAGES; ++stage) {
        if (!Spec::enabled_stages[stage] && modules[stage]) {
            return false;
        }
        const auto& info{stage_infos[stage]};
        if constexpr (!Spec::has_storage_buffers) {
            if (!info.storage_buffers_descriptors.empty()) {
                return false;
            }
        }
        if constexpr (!Spec::has_texture_buffers) {
            if (!info.texture_buffer_descriptors.empty()) {
                return false;
            }
        }
        if constexpr (!Spec::has_image_buffers) {
            if (!info.image_buffer_descriptors.empty()) {
                return false;
            }
        }
        if constexpr (!Spec::has_images) {
            if (!info.image_descriptors.empty()) {
                return false;
            }
        }
    }
    return true;
}

using ConfigureFuncPtr = bool (*)(GraphicsPipeline*, bool);

template <typename Spec, typename... Specs>
ConfigureFuncPtr FindSpec(const std::array<vk::ShaderModule, NUM_STAGES>& modules,
                          const std::array<Shader::Info, NUM_STAGES>& stage_infos) {
    if constexpr (sizeof...(Specs) > 0) {
        if (!Passes<Spec>(modules, stage_infos)) {
            return FindSpec<Specs...>(modules, stage_infos);
        }
    }
    return GraphicsPipeline::MakeConfigureSpecFunc<Spec>();
}

struct SimpleVertexFragmentSpec {
    static constexpr std::array<bool, 5> enabled_stages{true, false, false, false, true};
    static constexpr bool has_storage_buffers = false;
    static constexpr bool has_texture_buffers = false;
    static constexpr bool has_image_buffers = false;
    static constexpr bool has_images = false;
};

struct SimpleVertexSpec {
    static constexpr std::array<bool, 5> enabled_stages{true, false, false, false, false};
    static constexpr bool has_storage_buffers = false;
    static constexpr bool has_texture_buffers = false;
    static constexpr bool has_image_buffers = false;
    static constexpr bool has_images = false;
};

struct SimpleStorageSpec {
    static constexpr std::array<bool, 5> enabled_stages{true, false, false, false, true};
    static constexpr bool has_storage_buffers = true;
    static constexpr bool has_texture_buffers = false;
    static constexpr bool has_image_buffers = false;
    static constexpr bool has_images = false;
};

struct SimpleImageSpec {
    static constexpr std::array<bool, 5> enabled_stages{true, false, false, false, true};
    static constexpr bool has_storage_buffers = false;
    static constexpr bool has_texture_buffers = false;
    static constexpr bool has_image_buffers = false;
    static constexpr bool has_images = true;
};

struct DefaultSpec {
    static constexpr std::array<bool, 5> enabled_stages{true, true, true, true, true};
    static constexpr bool has_storage_buffers = true;
    static constexpr bool has_texture_buffers = true;
    static constexpr bool has_image_buffers = true;
    static constexpr bool has_images = true;
};

ConfigureFuncPtr ConfigureFunc(const std::array<vk::ShaderModule, NUM_STAGES>& modules,
                               const std::array<Shader::Info, NUM_STAGES>& infos) {
    return FindSpec<SimpleVertexSpec, SimpleVertexFragmentSpec, SimpleStorageSpec, SimpleImageSpec,
                    DefaultSpec>(modules, infos);
}
} // Anonymous namespace

size_t GplVertexInputKey::Hash() const noexcept {
    return static_cast<size_t>(
        Common::CityHash64(reinterpret_cast<const char*>(this), sizeof(*this)));
}

bool GplVertexInputKey::operator==(const GplVertexInputKey& rhs) const noexcept {
    return std::memcmp(this, &rhs, sizeof(*this)) == 0;
}

size_t GplFragmentOutputKey::Hash() const noexcept {
    return static_cast<size_t>(
        Common::CityHash64(reinterpret_cast<const char*>(this), sizeof(*this)));
}

bool GplFragmentOutputKey::operator==(const GplFragmentOutputKey& rhs) const noexcept {
    return std::memcmp(this, &rhs, sizeof(*this)) == 0;
}

VkPipeline GplLibraryCache::GetOrCreateVertexInput(const Device& device, VkPipelineCache cache, const GplVertexInputKey& key, const VkGraphicsPipelineCreateInfo& ci) {
    { std::scoped_lock lock{vi_mutex}; if (const auto it = vi_cache.find(key); it != vi_cache.end()) { return *it->second; } }
    vk::Pipeline created = device.GetLogical().CreateGraphicsPipeline(ci, cache);
    if (!created) { return VK_NULL_HANDLE; }
    std::scoped_lock lock{vi_mutex};
    if (vi_cache.size() >= 2048 && !vi_cache.contains(key)) { auto v = vi_cache.begin(); RetireSuperseded(0, std::move(v->second), nullptr, nullptr); vi_cache.erase(v); }
    return *vi_cache.try_emplace(key, std::move(created)).first->second;
}

VkPipeline GplLibraryCache::GetOrCreateFragmentOutput(const Device& device, VkPipelineCache cache, const GplFragmentOutputKey& key, const VkGraphicsPipelineCreateInfo& ci) {
    { std::scoped_lock lock{fo_mutex}; if (const auto it = fo_cache.find(key); it != fo_cache.end()) { return *it->second; } }
    vk::Pipeline created = device.GetLogical().CreateGraphicsPipeline(ci, cache);
    if (!created) { return VK_NULL_HANDLE; }
    std::scoped_lock lock{fo_mutex};
    if (fo_cache.size() >= 2048 && !fo_cache.contains(key)) { auto v = fo_cache.begin(); RetireSuperseded(0, std::move(v->second), nullptr, nullptr); fo_cache.erase(v); }
    return *fo_cache.try_emplace(key, std::move(created)).first->second;
}

void GplLibraryCache::RetireSuperseded(u64 retire_tick, vk::Pipeline old_fast,
                                       std::shared_ptr<vk::Pipeline> old_pre_rast,
                                       std::shared_ptr<vk::Pipeline> old_frag) {
    if (!old_fast && !old_pre_rast && !old_frag) {
        return;
    }
    std::scoped_lock lock{retired_mutex};
    retired_pipelines.push_back(RetiredGplEntry{
        .retire_tick = retire_tick,
        .pre_rast = std::move(old_pre_rast),
        .frag = std::move(old_frag),
        .fast_pipeline = std::move(old_fast),
    });
}

void GplLibraryCache::ReclaimRetired(const Scheduler& scheduler) {
    stage_cache.ReclaimRetired(scheduler.GetMasterSemaphore().KnownGpuTick());
    std::vector<RetiredGplEntry> to_destroy;
    {
        std::scoped_lock lock{retired_mutex};
        if (retired_pipelines.empty()) {
            return;
        }
        size_t write_idx = 0;
        for (size_t i = 0; i < retired_pipelines.size(); ++i) {
            if (retired_pipelines[i].retire_tick == 0) {
                retired_pipelines[i].retire_tick = scheduler.CurrentTick() + 4ULL;
            }
            if (scheduler.IsFree(retired_pipelines[i].retire_tick)) {
                to_destroy.push_back(std::move(retired_pipelines[i]));
            } else {
                if (write_idx != i) {
                    retired_pipelines[write_idx] = std::move(retired_pipelines[i]);
                }
                ++write_idx;
            }
        }
        retired_pipelines.resize(write_idx);
    }
    // Destroy retired VkPipeline objects outside retired_mutex once GPU has finished using them.
    to_destroy.clear();
}

// TODO(crueter): This is the worst-formatted code I have EVER seen
GraphicsPipeline::GraphicsPipeline(
    Scheduler& scheduler_, BufferCache& buffer_cache_, TextureCache& texture_cache_,
    vk::PipelineCache& pipeline_cache_, VideoCore::ShaderNotify* shader_notify_,
    const Device& device_, DescriptorPool& descriptor_pool,
    GuestDescriptorQueue& guest_descriptor_queue_, DescriptorBufferRing& descriptor_buffer_ring_,
    Common::ThreadWorker* worker_thread,
    PipelineStatistics* pipeline_statistics, RenderPassCache& render_pass_cache,
    const GraphicsPipelineCacheKey& key_, std::array<vk::ShaderModule, NUM_STAGES> stages,
    const std::array<const Shader::Info*, NUM_STAGES>& infos,
    GplLibraryCache* gpl_cache_, const CompileGate* compile_gate_)
    : key{key_}, device{device_}, texture_cache{texture_cache_}, buffer_cache{buffer_cache_},
      pipeline_cache(pipeline_cache_), scheduler{scheduler_},
      guest_descriptor_queue{guest_descriptor_queue_},
      descriptor_buffer_ring{descriptor_buffer_ring_}, spv_modules{std::move(stages)},
      gpl_cache{gpl_cache_}, compile_gate{compile_gate_}, shader_notify{shader_notify_} {
    ClearTimedOutPipeline(this);
    for (size_t stage = 0; stage < NUM_STAGES; ++stage) {
        const Shader::Info* const info{infos[stage]};
        if (!info) {
            continue;
        }
        stage_infos[stage] = *info;
        enabled_uniform_buffer_masks[stage] = info->constant_buffer_mask;
        std::ranges::copy(info->constant_buffer_used_sizes, uniform_buffer_sizes[stage].begin());
        num_image_elements += Shader::NumDescriptors(info->texture_buffer_descriptors);
        num_image_elements += Shader::NumDescriptors(info->image_buffer_descriptors);
        num_textures += Shader::NumDescriptors(info->texture_descriptors);
        num_image_elements += Shader::NumDescriptors(info->texture_descriptors);
        num_image_elements += Shader::NumDescriptors(info->image_descriptors);
        has_side_effects |= info->stores_global_memory ||
                            std::ranges::any_of(info->storage_buffers_descriptors,
                                                [](const auto& d) { return d.is_written; }) ||
                            std::ranges::any_of(info->image_buffer_descriptors,
                                                [](const auto& d) { return d.is_written; }) ||
                            std::ranges::any_of(info->image_descriptors,
                                                [](const auto& d) { return d.is_written; });
        for (const auto& desc : info->texture_descriptors) {
            uses_attribute_handle |= desc.cbuf_index == Shader::ATTRIBUTE_HANDLE_CBUF_INDEX;
        }
        uses_gs_scratch |= info->uses_gs_scratch;
        num_descriptor_entries += NumDescriptorEntries(*info);
    }
    fragment_has_color0_output = stage_infos[NUM_STAGES - 1].stores_frag_color[0];
    is_oot_tonemap_shader = VideoCommon::OotNetwork::IsProfileActive() &&
                            VideoCommon::OotNetwork::HasTonemapShader(key.unique_hashes);

    DescriptorLayoutBuilder builder{MakeBuilder(device, stage_infos)};
    uses_push_descriptor = builder.CanUsePushDescriptor();
    uses_descriptor_buffer = builder.CanUseDescriptorBuffer() && descriptor_buffer_ring.IsValid();
    descriptor_set_layout =
        builder.CreateDescriptorSetLayout(uses_push_descriptor, uses_descriptor_buffer);
    if (uses_descriptor_buffer) {
        descriptor_buffer_layout = builder.MakeDescriptorBufferLayout(*descriptor_set_layout);
        if (!descriptor_buffer_ring.CanAllocate(descriptor_buffer_layout.size)) {
            LOG_WARNING(Render_Vulkan,
                        "Graphics pipeline {:016X} needs {} descriptor bytes per draw, falling back "
                        "to sets",
                        key.Hash(), descriptor_buffer_layout.size);
            uses_descriptor_buffer = false;
            descriptor_buffer_layout = {};
            descriptor_set_layout = builder.CreateDescriptorSetLayout(uses_push_descriptor);
        } else if (num_descriptor_entries > 0) {
            static_assert(std::is_trivially_copyable_v<DescriptorUpdateEntry>);
            last_descriptor_payload =
                std::make_unique_for_overwrite<DescriptorUpdateEntry[]>(num_descriptor_entries);
        }
    }

    const VkDescriptorSetLayout set_layout{*descriptor_set_layout};
    pipeline_layout = builder.CreatePipelineLayout(set_layout);
    if (!uses_descriptor_buffer) {
        descriptor_update_template =
            builder.CreateTemplate(set_layout, *pipeline_layout, uses_push_descriptor);
        if (!uses_push_descriptor) {
            descriptor_allocator =
                descriptor_pool.Allocator(device, scheduler, set_layout, stage_infos);
        }
    }

    // Determine specialized ConfigureImpl before launching compilation, because MakePipeline
    // immediately releases VkShaderModule handles once pipeline creation succeeds.
    configure_func = ConfigureFunc(spv_modules, stage_infos);

    VideoCore::ShaderNotify* const active_notify = worker_thread ? shader_notify : nullptr;
    auto func{[this, active_notify, &render_pass_cache, pipeline_statistics, worker_thread] {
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
            ClearTimedOutPipeline(this);
            build_condvar.notify_all();
            if (active_notify) {
                active_notify->MarkShaderComplete();
            }
        };
        auto compile_impl = [&] {
            if (cancel_build.load(std::memory_order_acquire)) {
                for (auto& mod : spv_modules) {
                    mod.reset();
                }
                return;
            }
            try {
                const VkRenderPass render_pass{
                    render_pass_cache.Get(MakeRenderPassKey(key.state, device))};
                if (Settings::values.renderer_debug.GetValue()) {
                    Validate();
                }
                MakePipeline(render_pass, worker_thread);
                const VkPipeline built_handle = active_pipeline.load(std::memory_order_acquire);
                if (pipeline_statistics && built_handle != VK_NULL_HANDLE) {
                    pipeline_statistics->Collect(device, built_handle);
                }
            } catch (const vk::Exception& exception) {
                LOG_CRITICAL(Render_Vulkan, "Graphics pipeline build failed: {}", exception.what());
            } catch (const std::exception& exception) {
                LOG_CRITICAL(Render_Vulkan, "Graphics pipeline build exception: {}",
                             exception.what());
            } catch (...) {
                LOG_CRITICAL(Render_Vulkan, "Graphics pipeline build unknown exception");
            }
            for (auto& mod : spv_modules) {
                mod.reset();
            }
        };
        if (compile_gate && worker_thread) {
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
    if (active_notify) {
        active_notify->MarkShaderBuilding();
    }
    if (worker_thread) {
        active_tasks.fetch_add(1U, std::memory_order_acq_rel);
        try {
            worker_thread->QueueWork(std::move(func), Common::ThreadWorker::Priority::High);
        } catch (...) {
            {
                std::scoped_lock lock{build_mutex};
                is_built.store(true, std::memory_order_release);
                active_tasks.fetch_sub(1U, std::memory_order_acq_rel);
                build_condvar.notify_all();
            }
            ClearTimedOutPipeline(this);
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

GraphicsPipeline::~GraphicsPipeline() {
    cancel_build.store(true, std::memory_order_release);
    if (compile_gate) {
        compile_gate->NotifyAll();
    }
    std::unique_lock lock{build_mutex};
    build_condvar.wait(lock, [this] {
        return active_tasks.load(std::memory_order_acquire) == 0;
    });
}

void GraphicsPipeline::AddTransition(GraphicsPipeline* transition) {
    if (!transition || transitions.size() >= 16) {
        return;
    }
    if (std::find(transitions.begin(), transitions.end(), transition) != transitions.end()) {
        return;
    }
    transition_keys.push_back(transition->key);
    transitions.push_back(transition);
}

template <typename Spec>
bool GraphicsPipeline::ConfigureImpl(bool is_indexed) {
    boost::container::small_vector<VideoCommon::ImageViewInOut, 160> views;
    boost::container::small_vector<VideoCommon::SamplerId, 96> samplers;
    views.reserve(num_image_elements);
    samplers.reserve(num_textures);

    {
        VideoCommon::Nx2Profile::Scope zscope{VideoCommon::Nx2Profile::Zone::SyncDescriptors};
        texture_cache.SynchronizeDescriptors(false);
    }

    buffer_cache.SetUniformBuffersState(enabled_uniform_buffer_masks, &uniform_buffer_sizes);

    const auto& regs{maxwell3d->regs};
    const bool via_header_index{regs.sampler_binding == Maxwell::SamplerBinding::ViaHeaderBinding};
    const auto config_stage{[&](size_t stage) LAMBDA_FORCEINLINE {
        const Shader::Info& info{stage_infos[stage]};
        buffer_cache.UnbindGraphicsStorageBuffers(stage);
        if constexpr (Spec::has_storage_buffers) {
            size_t ssbo_index{};
            for (const auto& desc : info.storage_buffers_descriptors) {
                if (desc.count != 1) {
                    if (ShouldWarnConfigure()) {
                        LOG_WARNING(Render_Vulkan,
                                    "GraphicsPipeline::ConfigureImpl: unexpected SSBO desc.count={} on stage {}",
                                    desc.count, stage);
                    }
                    if (desc.count == 0) {
                        continue;
                    }
                }
                buffer_cache.BindGraphicsStorageBuffer(stage, ssbo_index, desc.cbuf_index,
                                                       desc.cbuf_offset, desc.is_written,
                                                       desc.indirect_offset);
                ++ssbo_index;
            }
        }
        const auto& cbufs{maxwell3d->state.shader_stages[stage].const_buffers};
        const auto read_handle{[&](const auto& desc, u32 index) {
            if (desc.cbuf_index == Shader::ATTRIBUTE_HANDLE_CBUF_INDEX) {
                return TexturePair(attribute_handle, via_header_index);
            }
            if (desc.cbuf_index >= cbufs.size() || !cbufs[desc.cbuf_index].enabled) {
                if (ShouldWarnConfigure()) {
                    LOG_WARNING(Render_Vulkan,
                                "GraphicsPipeline::ConfigureImpl: disabled or invalid cbuf {} on stage {}",
                                desc.cbuf_index, stage);
                }
                return TexturePair(0, via_header_index);
            }
            const u32 index_offset{index << desc.size_shift};
            u32 offset{desc.cbuf_offset + index_offset};
            if constexpr (std::is_same_v<decltype(desc), const Shader::TextureDescriptor&> ||
                          std::is_same_v<decltype(desc), const Shader::TextureBufferDescriptor&>) {
                if (desc.has_index_cbuf) {
                    if (desc.index_cbuf_index < cbufs.size() &&
                        cbufs[desc.index_cbuf_index].enabled) {
                        offset += gpu_memory->Read<u32>(cbufs[desc.index_cbuf_index].address +
                                                        desc.index_cbuf_offset)
                                  << desc.index_shift;
                    } else if (ShouldWarnConfigure()) {
                        LOG_WARNING(Render_Vulkan,
                                    "GraphicsPipeline::ConfigureImpl: disabled or invalid index_cbuf {} on stage {}",
                                    desc.index_cbuf_index, stage);
                    }
                }
            }
            const GPUVAddr addr{cbufs[desc.cbuf_index].address + offset};
            if constexpr (std::is_same_v<decltype(desc), const Shader::TextureDescriptor&> ||
                          std::is_same_v<decltype(desc), const Shader::TextureBufferDescriptor&>) {
                if (desc.has_secondary) {
                    if (desc.secondary_cbuf_index < cbufs.size() &&
                        cbufs[desc.secondary_cbuf_index].enabled) {
                        const u32 second_offset{desc.secondary_cbuf_offset};
                        const GPUVAddr separate_addr{cbufs[desc.secondary_cbuf_index].address +
                                                     second_offset};
                        const u32 lhs_raw{
                            (gpu_memory->Read<u32>(addr) << desc.shift_left) & desc.mask};
                        const u32 rhs_raw{(gpu_memory->Read<u32>(separate_addr)
                                           << desc.secondary_shift_left) &
                                          desc.secondary_mask};
                        const u32 raw{lhs_raw | rhs_raw};
                        return TexturePair(raw, via_header_index);
                    }
                    if (ShouldWarnConfigure()) {
                        LOG_WARNING(Render_Vulkan,
                                    "GraphicsPipeline::ConfigureImpl: disabled or invalid secondary_cbuf {} on stage {}",
                                    desc.secondary_cbuf_index, stage);
                    }
                    const u32 lhs_raw{
                        (gpu_memory->Read<u32>(addr) << desc.shift_left) & desc.mask};
                    return TexturePair(lhs_raw, via_header_index);
                }
            }
            u32 raw{gpu_memory->Read<u32>(addr)};
            if constexpr (std::is_same_v<decltype(desc), const Shader::TextureDescriptor&> ||
                          std::is_same_v<decltype(desc), const Shader::TextureBufferDescriptor&>) {
                raw = (raw << desc.shift_left) & desc.mask;
            }
            return TexturePair(raw, via_header_index);
        }};
        const auto add_image{[&](const auto& desc, bool blacklist) LAMBDA_FORCEINLINE {
            for (u32 index = 0; index < desc.count; ++index) {
                const auto handle{read_handle(desc, index)};
                views.push_back({
                    .index = handle.first,
                    .blacklist = blacklist,
                    .id = {}
                });
            }
        }};
        if constexpr (Spec::has_texture_buffers) {
            for (const auto& desc : info.texture_buffer_descriptors) {
                add_image(desc, false);
            }
        }
        if constexpr (Spec::has_image_buffers) {
            for (const auto& desc : info.image_buffer_descriptors) {
                add_image(desc, false);
            }
        }
        for (const auto& desc : info.texture_descriptors) {
            for (u32 index = 0; index < desc.count; ++index) {
                const auto handle{read_handle(desc, index)};
                views.push_back({handle.first});

                VideoCommon::SamplerId sampler{texture_cache.GetSamplerId(handle.second, false)};
                samplers.push_back(sampler);
            }
        }
        if constexpr (Spec::has_images) {
            for (const auto& desc : info.image_descriptors) {
                add_image(desc, desc.is_written);
            }
        }

        return true;
    }};
    {
        VideoCommon::Nx2Profile::Scope zscope{VideoCommon::Nx2Profile::Zone::ReadHandles};
        if constexpr (Spec::enabled_stages[0]) {
            config_stage(0);
        }
        if constexpr (Spec::enabled_stages[1]) {
            config_stage(1);
        }
        if constexpr (Spec::enabled_stages[2]) {
            config_stage(2);
        }
        if constexpr (Spec::enabled_stages[3]) {
            config_stage(3);
        }
        if constexpr (Spec::enabled_stages[4]) {
            config_stage(4);
        }
    }
    if (views.size() != num_image_elements) {
        if (ShouldWarnConfigure()) {
            LOG_WARNING(Render_Vulkan,
                        "GraphicsPipeline::ConfigureImpl: views size mismatch ({} != {})",
                        views.size(), num_image_elements);
        }
        views.resize(num_image_elements);
    }
    if (samplers.size() != num_textures) {
        if (ShouldWarnConfigure()) {
            LOG_WARNING(Render_Vulkan,
                        "GraphicsPipeline::ConfigureImpl: samplers size mismatch ({} != {})",
                        samplers.size(), num_textures);
        }
        samplers.resize(num_textures);
    }
    {
        VideoCommon::Nx2Profile::Scope zscope{VideoCommon::Nx2Profile::Zone::FillImageViews};
        texture_cache.FillImageViews(std::span(views.data(), views.size()), false, Spec::has_images);
    }

    VideoCommon::ImageViewInOut* texture_buffer_it{views.data()};
    const auto bind_stage_info{[&](size_t stage) LAMBDA_FORCEINLINE {
        size_t index{};
        const auto add_buffer{[&](const auto& desc) {
            constexpr bool is_image = std::is_same_v<decltype(desc), const ImageBufferDescriptor&>;
            for (u32 i = 0; i < desc.count; ++i) {
                bool is_written{false};
                if constexpr (is_image) {
                    is_written = desc.is_written;
                }
                ImageView& image_view{texture_cache.GetImageView(texture_buffer_it->id)};
                PixelFormat format{image_view.format};
                if constexpr (is_image) {
                    if (const auto explicit_format{PixelFormatFromImageFormat(desc.format)}) {
                        format = *explicit_format;
                    }
                }
                buffer_cache.BindGraphicsTextureBuffer(stage, index, image_view.GpuAddr(),
                                                       image_view.BufferSize(), format,
                                                       is_written, is_image);
                ++index;
                ++texture_buffer_it;
            }
        }};
        buffer_cache.UnbindGraphicsTextureBuffers(stage);

        const Shader::Info& info{stage_infos[stage]};
        if constexpr (Spec::has_texture_buffers) {
            for (const auto& desc : info.texture_buffer_descriptors) {
                add_buffer(desc);
            }
        }
        if constexpr (Spec::has_image_buffers) {
            for (const auto& desc : info.image_buffer_descriptors) {
                add_buffer(desc);
            }
        }
        texture_buffer_it += Shader::NumDescriptors(info.texture_descriptors);
        if constexpr (Spec::has_images) {
            texture_buffer_it += Shader::NumDescriptors(info.image_descriptors);
        }
    }};
    if constexpr (Spec::enabled_stages[0]) {
        bind_stage_info(0);
    }
    if constexpr (Spec::enabled_stages[1]) {
        bind_stage_info(1);
    }
    if constexpr (Spec::enabled_stages[2]) {
        bind_stage_info(2);
    }
    if constexpr (Spec::enabled_stages[3]) {
        bind_stage_info(3);
    }
    if constexpr (Spec::enabled_stages[4]) {
        bind_stage_info(4);
    }

    if (regs.transform_feedback_enabled != 0) {
        scheduler.RequestOutsideRenderPassOperationContext();
    }

    const u64 geometry_tick = scheduler.CurrentTick();
    {
        VideoCommon::Nx2Profile::Scope zscope{VideoCommon::Nx2Profile::Zone::UpdateBuffers};
        buffer_cache.UpdateGraphicsBuffers(is_indexed);
        buffer_cache.BindHostGeometryBuffers(is_indexed);
    }

    {
        VideoCommon::Nx2Profile::Scope zscope{VideoCommon::Nx2Profile::Zone::DescriptorAcquire};
        guest_descriptor_queue.Acquire(scheduler, num_descriptor_entries, uses_descriptor_buffer);
    }

    RescalingPushConstant rescaling;
    RenderAreaPushConstant render_area;
    const VideoCommon::SamplerId* samplers_it{samplers.data()};
    const VideoCommon::ImageViewInOut* views_it{views.data()};
    const auto prepare_stage{[&](size_t stage) LAMBDA_FORCEINLINE {
        {
            VideoCommon::Nx2Profile::Scope zscope{VideoCommon::Nx2Profile::Zone::BindStageBuffers};
            buffer_cache.BindHostStageBuffers(stage);
        }
        {
            VideoCommon::Nx2Profile::Scope zscope{VideoCommon::Nx2Profile::Zone::PushDescriptors};
            PushImageDescriptors(texture_cache, guest_descriptor_queue, stage_infos[stage], rescaling,
                                 samplers_it, views_it);
        }
        const auto& info{stage_infos[stage]};
        if (info.uses_render_area) {
            render_area.uses_render_area = true;
            const u32 clip_width = regs.surface_clip.width;
            const u32 clip_height = regs.surface_clip.height;
            const bool clip_set = clip_width != 0 && clip_height != 0;
            render_area.words = {static_cast<float>(clip_set ? clip_width : u32{regs.rt[0].width}),
                                 static_cast<float>(clip_set ? clip_height : u32{regs.rt[0].height})};
        }
    }};
    if constexpr (Spec::enabled_stages[0]) {
        prepare_stage(0);
    }
    if constexpr (Spec::enabled_stages[1]) {
        prepare_stage(1);
    }
    if constexpr (Spec::enabled_stages[2]) {
        prepare_stage(2);
    }
    if constexpr (Spec::enabled_stages[3]) {
        prepare_stage(3);
    }
    if constexpr (Spec::enabled_stages[4]) {
        prepare_stage(4);
    }
    if (buffer_cache.any_buffer_uploaded) {
        buffer_cache.runtime.PostCopyBarrier();
        buffer_cache.any_buffer_uploaded = false;
    }
    {
        VideoCommon::Nx2Profile::Scope zscope{VideoCommon::Nx2Profile::Zone::RenderTargets};
        texture_cache.UpdateRenderTargets(false);
        texture_cache.CheckFeedbackLoop(std::span<const VideoCommon::ImageViewInOut>{views.data(),
                                                                                     views.size()});
    }
    if (IsBuilt() && active_pipeline.load(std::memory_order_acquire) == VK_NULL_HANDLE) {
        return false;
    }
    if (scheduler.CurrentTick() != geometry_tick) {
        buffer_cache.BindHostGeometryBuffers(is_indexed);
        if (buffer_cache.any_buffer_uploaded) {
            buffer_cache.runtime.PostCopyBarrier();
            buffer_cache.any_buffer_uploaded = false;
        }
    }
    {
        VideoCommon::Nx2Profile::Scope zscope{VideoCommon::Nx2Profile::Zone::ConfigureDraw};
        return ConfigureDraw(rescaling, render_area);
    }
}

bool GraphicsPipeline::WaitBuiltOnEmulationThreadSlow(std::chrono::milliseconds timeout) noexcept {
    if (is_built.load(std::memory_order_acquire)) {
        ClearTimedOutPipeline(this);
        return active_pipeline.load(std::memory_order_acquire) != VK_NULL_HANDLE;
    }
    if (scheduler.IsLost()) {
        return false;
    }
    const CompileGate::WaitScope wait_scope{compile_gate};
    // Dispatch already-recorded commands to the Vulkan scheduler worker so prior draws keep
    // encoding and submitting in parallel while the GPU emulation thread waits.
    scheduler.DispatchWork();

    if (IsPipelineTimedOut(this)) {
        std::unique_lock lock{build_mutex};
        const bool built = build_condvar.wait_for(lock, std::chrono::milliseconds{1}, [this] {
            return is_built.load(std::memory_order_acquire);
        });
        if (!built) {
            return false;
        }
        lock.unlock();
        ClearTimedOutPipeline(this);
        return active_pipeline.load(std::memory_order_acquire) != VK_NULL_HANDLE;
    }

    const auto effective_timeout =
        Settings::values.use_asynchronous_shaders.GetValue()
            ? (std::min)(timeout, std::chrono::milliseconds{2000})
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
                MarkPipelineTimedOut(this);
                static std::atomic<u64> timeout_warn_count{0};
                const u64 n = timeout_warn_count.fetch_add(1, std::memory_order_relaxed) + 1;
                if (n <= 8 || (n & (n - 1)) == 0) {
                    LOG_WARNING(Render_Vulkan,
                                "Graphics pipeline {:016X} build timed out after {} ms on GPU thread "
                                "(skipping draw without blocking Vulkan scheduler; count={})",
                                key.Hash(), effective_timeout.count(), n);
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
    ClearTimedOutPipeline(this);
    return active_pipeline.load(std::memory_order_acquire) != VK_NULL_HANDLE;
}

bool GraphicsPipeline::ConfigureDraw(const RescalingPushConstant& rescaling,
                                     const RenderAreaPushConstant& render_area) {
    if (!WaitBuiltOnEmulationThread()) {
        return false;
    }

    const void* const descriptor_data{guest_descriptor_queue.UpdateData()};

    VkDeviceSize descriptor_buffer_offset{};
    u32 descriptor_buffer_chunk{};
    const u64 current_resource_signature = guest_descriptor_queue.ResourceSignature();
    if (descriptor_set_layout && uses_descriptor_buffer) {
        const auto* const entries = static_cast<const DescriptorUpdateEntry*>(descriptor_data);
        const size_t payload_bytes =
            static_cast<size_t>(num_descriptor_entries) * sizeof(DescriptorUpdateEntry);
        const bool can_check_reuse =
            has_last_descriptor_payload &&
            last_descriptor_resource_signature == current_resource_signature &&
            last_descriptor_buffer_generation == descriptor_buffer_ring.CurrentGeneration();
        u64 current_payload_hash{};
        bool payload_hashed{false};
        const auto compute_payload_hash = [&]() noexcept -> u64 {
            if (!payload_hashed) {
                current_payload_hash =
                    payload_bytes > 0
                        ? Common::CityHash64(reinterpret_cast<const char*>(entries), payload_bytes)
                        : 0ULL;
                payload_hashed = true;
            }
            return current_payload_hash;
        };
        const bool reuse_allocation =
            can_check_reuse && compute_payload_hash() == last_descriptor_payload_hash &&
            (payload_bytes == 0 ||
             std::memcmp(last_descriptor_payload.get(), entries, payload_bytes) == 0);
        if (reuse_allocation) {
            descriptor_buffer_offset = last_descriptor_buffer_offset;
            descriptor_buffer_chunk = last_descriptor_buffer_chunk;
            descriptor_buffer_ring.TouchFrame(scheduler);
        } else {
            DescriptorBufferRing::Allocation alloc{
                descriptor_buffer_ring.Allocate(scheduler, descriptor_buffer_layout.size)};
            if (!alloc.host && !scheduler.IsLost()) {
                scheduler.Finish();
                alloc = descriptor_buffer_ring.Allocate(scheduler, descriptor_buffer_layout.size);
            }
            if (!alloc.host) {
                static std::atomic<u64> desc_alloc_warn_count{0};
                const u64 n = desc_alloc_warn_count.fetch_add(1, std::memory_order_relaxed) + 1;
                if (n == 1 || (n & (n - 1)) == 0) {
                    LOG_WARNING(Render_Vulkan,
                                "Graphics pipeline {:016X} failed to reserve {} descriptor bytes "
                                "(chunk_capacity={}); skipping draw (count={})",
                                key.Hash(), descriptor_buffer_layout.size,
                                descriptor_buffer_ring.ChunkCapacity(), n);
                }
                return false;
            }
            WriteDescriptorBuffer(device, descriptor_buffer_layout, entries, alloc.host);
            descriptor_buffer_ring.Flush(alloc, descriptor_buffer_layout.size);
            descriptor_buffer_offset = alloc.offset;
            descriptor_buffer_chunk = alloc.chunk;
            last_descriptor_buffer_offset = alloc.offset;
            last_descriptor_buffer_chunk = alloc.chunk;
            last_descriptor_buffer_generation = alloc.generation;
            last_descriptor_resource_signature = current_resource_signature;
            last_descriptor_payload_hash = compute_payload_hash();
            if (payload_bytes > 0 && last_descriptor_payload) {
                std::memcpy(last_descriptor_payload.get(), entries, payload_bytes);
            }
            has_last_descriptor_payload = true;
        }
    }

    const auto* current_fb = texture_cache.GetFramebuffer();
    if (!current_fb || current_fb->Handle() == VK_NULL_HANDLE ||
        current_fb->RenderPass() == VK_NULL_HANDLE) {
        return false;
    }

    scheduler.RequestRenderpass(current_fb);
    const bool is_rescaling{current_fb->IsRescaled()};
    const auto rescaling_data = rescaling.Data();
    const bool push_rescaling{(Settings::values.resolution_info.active ||
                               Settings::values.rescale_hack.GetValue()) &&
                              scheduler.UpdateRescalingWords(rescaling_data)};
    const bool update_rescaling{scheduler.UpdateRescaling(is_rescaling)};
    const bool bind_pipeline{scheduler.UpdateGraphicsPipeline(this)};
    const bool bind_descriptor_buffer{
        descriptor_set_layout && uses_descriptor_buffer &&
        scheduler.UpdateDescriptorBufferChunk(descriptor_buffer_chunk)};
    const VkDescriptorBufferBindingInfoEXT descriptor_binding_info =
        bind_descriptor_buffer ? descriptor_buffer_ring.BindingInfo(descriptor_buffer_chunk)
                               : VkDescriptorBufferBindingInfoEXT{};

#if STORM_ENABLE_GPU_CALL_LOGGING
    // Log graphics pipeline binding
    if (bind_pipeline && GPU::Logging::IsVulkanCallLoggingActive()) [[unlikely]] {
        const std::string pipeline_info = fmt::format("hash={:#016x}", key.Hash());
        GPU::Logging::GPULogger::GetInstance().LogPipelineBind(false, pipeline_info);
    }
#endif

    const u64 draw_descriptor_epoch = DescriptorResourceEpoch();
    const u64 draw_tick = scheduler.CurrentTick();
    constexpr bool update_descriptors = true;
    scheduler.Record([this, descriptor_data, bind_pipeline, descriptor_buffer_offset,
                      descriptor_binding_info, bind_descriptor_buffer, rescaling_data, is_rescaling,
                      push_rescaling, update_rescaling, current_resource_signature,
                      draw_descriptor_epoch, draw_tick, uses_render_area = render_area.uses_render_area,
                      render_area_data = render_area.words](vk::CommandBuffer cmdbuf) {
        if (bind_descriptor_buffer) {
            cmdbuf.BindDescriptorBuffersEXT(descriptor_binding_info);
        }
        if (bind_pipeline) {
            const VkPipeline current_vk_pipeline = active_pipeline.load(std::memory_order_acquire);
            if (current_vk_pipeline == VK_NULL_HANDLE) {
                return;
            }
            cmdbuf.BindPipeline(VK_PIPELINE_BIND_POINT_GRAPHICS, current_vk_pipeline);
        }
        if (push_rescaling) {
            cmdbuf.PushConstants(*pipeline_layout, VK_SHADER_STAGE_ALL_GRAPHICS,
                                 RESCALING_LAYOUT_WORDS_OFFSET, sizeof(rescaling_data),
                                 rescaling_data.data());
        }
        if (update_rescaling) {
            const f32 config_down_factor{Settings::values.resolution_info.down_factor};
            const f32 scale_down_factor{is_rescaling ? config_down_factor : 1.0f};
            cmdbuf.PushConstants(*pipeline_layout, VK_SHADER_STAGE_ALL_GRAPHICS,
                                 RESCALING_LAYOUT_DOWN_FACTOR_OFFSET, sizeof(scale_down_factor),
                                 &scale_down_factor);
        }
        if (uses_render_area) {
            cmdbuf.PushConstants(*pipeline_layout, VK_SHADER_STAGE_ALL_GRAPHICS,
                                 RENDERAREA_LAYOUT_OFFSET, sizeof(render_area_data),
                                 &render_area_data);
        }
        if (!descriptor_set_layout) {
            return;
        }
        if (uses_descriptor_buffer) {
            const u32 buffer_index{};
            cmdbuf.SetDescriptorBufferOffsetsEXT(VK_PIPELINE_BIND_POINT_GRAPHICS, *pipeline_layout,
                                                 0, buffer_index, descriptor_buffer_offset);
        } else if (uses_push_descriptor) {
            if (update_descriptors) {
                cmdbuf.PushDescriptorSetWithTemplateKHR(*descriptor_update_template,
                                                        *pipeline_layout, 0, descriptor_data);
            }
        } else if (update_descriptors) {
            if (num_descriptor_entries <= DESCRIPTOR_SET_CACHE_MAX_ENTRIES) {
                if (!descriptor_set_cache) {
                    descriptor_set_cache = std::make_unique<DescriptorSetReuseCache>();
                }
                const u64 worker_tick = draw_tick;
                auto& cache = *descriptor_set_cache;
                if (cache.tick != worker_tick || cache.epoch != draw_descriptor_epoch) {
                    cache.tick = worker_tick;
                    cache.epoch = draw_descriptor_epoch;
                    cache.count = 0;
                    cache.cursor = 0;
                }
                const auto* const entries =
                    static_cast<const DescriptorUpdateEntry*>(descriptor_data);
                const size_t payload_bytes =
                    static_cast<size_t>(num_descriptor_entries) * sizeof(DescriptorUpdateEntry);
                const u64 payload_hash =
                    payload_bytes > 0
                        ? Common::CityHash64(reinterpret_cast<const char*>(entries), payload_bytes)
                        : 0ULL;
                for (size_t i = 0; i < cache.count; ++i) {
                    const auto& entry = cache.entries[i];
                    if (entry.payload_hash == payload_hash &&
                        entry.resource_signature == current_resource_signature &&
                        (payload_bytes == 0 ||
                         (entry.payload &&
                          std::memcmp(entry.payload.get(), entries, payload_bytes) == 0))) {
                        cmdbuf.BindDescriptorSets(VK_PIPELINE_BIND_POINT_GRAPHICS, *pipeline_layout,
                                                  0, entry.set, nullptr);
                        return;
                    }
                }
                const VkDescriptorSet descriptor_set{descriptor_allocator.Commit()};
                const vk::Device& dev{device.GetLogical()};
                dev.UpdateDescriptorSet(descriptor_set, *descriptor_update_template,
                                        descriptor_data);
                auto& slot = cache.entries[cache.cursor];
                slot.payload_hash = payload_hash;
                slot.resource_signature = current_resource_signature;
                slot.set = descriptor_set;
                if (payload_bytes > 0) {
                    if (!slot.payload) {
                        slot.payload = std::make_unique_for_overwrite<DescriptorUpdateEntry[]>(
                            num_descriptor_entries);
                    }
                    std::memcpy(slot.payload.get(), entries, payload_bytes);
                }
                cache.cursor = (cache.cursor + 1) % DESCRIPTOR_SET_CACHE_SIZE;
                if (cache.count < DESCRIPTOR_SET_CACHE_SIZE) {
                    ++cache.count;
                }
                cmdbuf.BindDescriptorSets(VK_PIPELINE_BIND_POINT_GRAPHICS, *pipeline_layout, 0,
                                          descriptor_set, nullptr);
                return;
            }
            const VkDescriptorSet descriptor_set{descriptor_allocator.Commit()};
            const vk::Device& dev{device.GetLogical()};
            dev.UpdateDescriptorSet(descriptor_set, *descriptor_update_template, descriptor_data);
            cmdbuf.BindDescriptorSets(VK_PIPELINE_BIND_POINT_GRAPHICS, *pipeline_layout, 0,
                                      descriptor_set, nullptr);
        }
    });
    return true;
}

void GraphicsPipeline::MakePipeline(VkRenderPass render_pass, Common::ThreadWorker* worker_thread) {
    FixedPipelineState::DynamicState dynamic{};
    if (!key.state.extended_dynamic_state) {
        dynamic = key.state.dynamic_state;
    } else {
        dynamic.raw1 = key.state.dynamic_state.raw1;
    }
    static_vector<VkVertexInputBindingDescription, 32> vertex_bindings;
    static_vector<VkVertexInputBindingDivisorDescriptionEXT, 32> vertex_binding_divisors;
    static_vector<VkVertexInputAttributeDescription, 32> vertex_attributes;
    if (!key.state.dynamic_vertex_input) {
        const bool panvk_foliage_guard =
            Settings::values.enable_panvk_foliage_fix.GetValue() || device.IsPanvk();
        const size_t num_vertex_arrays = (std::min)(
            Maxwell::NumVertexArrays, static_cast<size_t>(device.GetMaxVertexInputBindings()));
        u32 used_bindings_mask = 0;
        std::array<u32, Maxwell::NumVertexArrays> min_binding_strided_bytes{};
        for (size_t index = 0; index < key.state.attributes.size(); ++index) {
            const auto& attribute = key.state.attributes[index];
            if (!attribute.enabled || !stage_infos[0].loads.Generic(index)) {
                continue;
            }
            const u32 binding = attribute.buffer;
            if (binding >= num_vertex_arrays) {
                continue;
            }
            used_bindings_mask |= (1U << binding);
            if (panvk_foliage_guard) {
                const u32 attr_bytes = attribute.SizeInBytes();
                min_binding_strided_bytes[binding] =
                    (std::max)(min_binding_strided_bytes[binding],
                               static_cast<u32>(attribute.offset) + attr_bytes);
            }
            vertex_attributes.push_back({
                .location = static_cast<u32>(index),
                .binding = binding,
                .format = MaxwellToVK::VertexFormat(device, attribute.Type(), attribute.Size()),
                .offset = attribute.offset,
            });
        }
        for (size_t index = 0; index < num_vertex_arrays; ++index) {
            if (panvk_foliage_guard && (used_bindings_mask & (1U << index)) == 0) {
                continue;
            }
            const bool instanced = key.state.binding_divisors[index] != 0;
            const auto rate =
                instanced ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX;
            u32 stride = key.state.vertex_strides[index];
            if (panvk_foliage_guard && stride > 0 && stride < min_binding_strided_bytes[index]) {
                stride = (min_binding_strided_bytes[index] + 3U) & ~3U;
            }
            vertex_bindings.push_back({
                .binding = static_cast<u32>(index),
                .stride = stride,
                .inputRate = rate,
            });
            if (instanced) {
                vertex_binding_divisors.push_back({
                    .binding = static_cast<u32>(index),
                    .divisor = key.state.binding_divisors[index],
                });
            }
        }
    }
    ASSERT(vertex_attributes.size() <= device.GetMaxVertexInputAttributes());

    VkPipelineVertexInputStateCreateInfo vertex_input_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .vertexBindingDescriptionCount = static_cast<u32>(vertex_bindings.size()),
        .pVertexBindingDescriptions = vertex_bindings.data(),
        .vertexAttributeDescriptionCount = static_cast<u32>(vertex_attributes.size()),
        .pVertexAttributeDescriptions = vertex_attributes.data(),
    };
    const VkPipelineVertexInputDivisorStateCreateInfoEXT input_divisor_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT,
        .pNext = nullptr,
        .vertexBindingDivisorCount = static_cast<u32>(vertex_binding_divisors.size()),
        .pVertexBindingDivisors = vertex_binding_divisors.data(),
    };
    if (!vertex_binding_divisors.empty()) {
        vertex_input_ci.pNext = &input_divisor_ci;
    }
    const bool has_tess_stages = spv_modules[1] || spv_modules[2];
    auto input_assembly_topology = MaxwellToVK::PrimitiveTopology(device, key.state.topology);
    if (input_assembly_topology == VK_PRIMITIVE_TOPOLOGY_PATCH_LIST) {
        if (!has_tess_stages) {
            LOG_WARNING(Render_Vulkan, "Patch topology used without tessellation, using points");
            input_assembly_topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
        }
    } else {
        if (has_tess_stages) {
            // The Vulkan spec requires patch list IA topology be used with tessellation
            // shader stages. Forcing it fixes a crash on some drivers
            static std::atomic<u32> patch_warn_count{0};
            if (patch_warn_count.fetch_add(1, std::memory_order_relaxed) < 4) {
                LOG_DEBUG(Render_Vulkan,
                          "Patch topology not used with tessellation, using patch list");
            }
            input_assembly_topology = VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
        }
    }
    const VkPipelineInputAssemblyStateCreateInfo input_assembly_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .topology = input_assembly_topology,
        .primitiveRestartEnable =
        // MoltenVK/Metal always has primitive restart enabled and cannot disable it
        device.IsMoltenVK() ? VK_TRUE :
        (dynamic.primitive_restart_enable != 0 &&
                ((input_assembly_topology != VK_PRIMITIVE_TOPOLOGY_PATCH_LIST &&
                  device.IsTopologyListPrimitiveRestartSupported()) ||
                 SupportsPrimitiveRestart(input_assembly_topology) ||
                 (input_assembly_topology == VK_PRIMITIVE_TOPOLOGY_PATCH_LIST &&
                  device.IsPatchListPrimitiveRestartSupported()))
            ? VK_TRUE
            : VK_FALSE),
    };
    const VkPipelineTessellationStateCreateInfo tessellation_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .patchControlPoints = key.state.patch_control_points_minus_one.Value() + 1,
    };
    std::array<VkViewportSwizzleNV, Maxwell::NumViewports> swizzles;
    std::ranges::transform(key.state.viewport_swizzles, swizzles.begin(), UnpackViewportSwizzle);
    VkPipelineViewportSwizzleStateCreateInfoNV swizzle_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_SWIZZLE_STATE_CREATE_INFO_NV,
        .pNext = nullptr,
        .flags = 0,
        .viewportCount = Maxwell::NumViewports,
        .pViewportSwizzles = swizzles.data(),
    };
    VkPipelineViewportDepthClipControlCreateInfoEXT ndc_info{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT,
        .pNext = nullptr,
        .negativeOneToOne = key.state.ndc_minus_one_to_one.Value() != 0 ? VK_TRUE : VK_FALSE,
    };
    const u32 num_viewports = std::min<u32>(device.GetMaxViewports(), Maxwell::NumViewports);
    VkPipelineViewportStateCreateInfo viewport_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .viewportCount = num_viewports,
        .pViewports = nullptr,
        .scissorCount = num_viewports,
        .pScissors = nullptr,
    };
    if (device.IsNvViewportSwizzleSupported()) {
        swizzle_ci.pNext = std::exchange(viewport_ci.pNext, &swizzle_ci);
    }
    if (device.IsExtDepthClipControlSupported()) {
        ndc_info.pNext = std::exchange(viewport_ci.pNext, &ndc_info);
    }
    VkPipelineRasterizationStateCreateInfo rasterization_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .depthClampEnable = static_cast<VkBool32>(
            (dynamic.depth_clamp_disabled == 0 ||
             (!device.IsExtDepthClipEnableSupported() && dynamic.depth_clip_disabled != 0))
                ? VK_TRUE
                : VK_FALSE),
        .rasterizerDiscardEnable =
        static_cast<VkBool32>(dynamic.rasterize_enable == 0 ? VK_TRUE : VK_FALSE),
        .polygonMode =
        MaxwellToVK::PolygonMode(FixedPipelineState::UnpackPolygonMode(key.state.polygon_mode)),
        .cullMode = static_cast<VkCullModeFlags>(
            dynamic.cull_enable ? MaxwellToVK::CullFace(dynamic.CullFace()) : VK_CULL_MODE_NONE),
        .frontFace = MaxwellToVK::FrontFace(dynamic.FrontFace()),
        .depthBiasEnable = (dynamic.depth_bias_enable != 0 ? VK_TRUE : VK_FALSE),
        .depthBiasConstantFactor = 0.0f,
        .depthBiasClamp = 0.0f,
        .depthBiasSlopeFactor = 0.0f,
        .lineWidth = 1.0f,
        // TODO(alekpop): Transfer from regs
    };
    const bool smooth_lines_supported =
        device.IsExtLineRasterizationSupported() && device.SupportsSmoothLines();
    const bool stippled_lines_supported =
        device.IsExtLineRasterizationSupported() && device.SupportsStippledRectangularLines();
    VkPipelineRasterizationLineStateCreateInfoEXT line_state{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_LINE_STATE_CREATE_INFO_EXT,
        .pNext = nullptr,
        .lineRasterizationMode = key.state.smooth_lines != 0 && smooth_lines_supported
                                     ? VK_LINE_RASTERIZATION_MODE_RECTANGULAR_SMOOTH_EXT
                                     : VK_LINE_RASTERIZATION_MODE_RECTANGULAR_EXT,
        .stippledLineEnable =
            (dynamic.line_stipple_enable && stippled_lines_supported) ? VK_TRUE : VK_FALSE,
        .lineStippleFactor = key.state.line_stipple_factor,
        .lineStipplePattern = static_cast<uint16_t>(key.state.line_stipple_pattern),
    };
    VkPipelineRasterizationConservativeStateCreateInfoEXT conservative_raster{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_CONSERVATIVE_STATE_CREATE_INFO_EXT,
        .pNext = nullptr,
        .flags = 0,
        .conservativeRasterizationMode =
            (key.state.conservative_raster_enable != 0 && device.SupportsConservativeRasterOverestimate())
                ? VK_CONSERVATIVE_RASTERIZATION_MODE_OVERESTIMATE_EXT
                : VK_CONSERVATIVE_RASTERIZATION_MODE_DISABLED_EXT,
        .extraPrimitiveOverestimationSize =
            (std::min)(0.0f, device.GetMaxExtraPrimitiveOverestimationSize()),
    };
    const bool supports_provoking_first_mode = device.SupportsProvokingVertexFirstMode();
    const bool supports_provoking_last_mode = device.SupportsProvokingVertexLastMode();
    const bool requested_provoking_last_mode = key.state.provoking_vertex_last != 0;
    const VkProvokingVertexModeEXT provoking_vertex_mode =
        requested_provoking_last_mode
            ? (supports_provoking_last_mode ? VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT
                                            : VK_PROVOKING_VERTEX_MODE_FIRST_VERTEX_EXT)
            : (supports_provoking_first_mode ? VK_PROVOKING_VERTEX_MODE_FIRST_VERTEX_EXT
                                             : VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT);
    VkPipelineRasterizationProvokingVertexStateCreateInfoEXT provoking_vertex{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT,
        .pNext = nullptr,
        .provokingVertexMode = provoking_vertex_mode,
    };

    if (IsLine(input_assembly_topology) && device.IsExtLineRasterizationSupported()) {
        line_state.pNext = std::exchange(rasterization_ci.pNext, &line_state);
    }
    if (device.IsExtConservativeRasterizationSupported()) {
        conservative_raster.pNext = std::exchange(rasterization_ci.pNext, &conservative_raster);
    }
    if (device.IsExtProvokingVertexSupported()) {
        provoking_vertex.pNext = std::exchange(rasterization_ci.pNext, &provoking_vertex);
    }
    VkPipelineRasterizationDepthClipStateCreateInfoEXT depth_clip{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_DEPTH_CLIP_STATE_CREATE_INFO_EXT,
        .pNext = nullptr,
        .flags = 0,
        .depthClipEnable =
            static_cast<VkBool32>(dynamic.depth_clip_disabled == 0 ? VK_TRUE : VK_FALSE),
    };
    if (device.IsExtDepthClipEnableSupported()) {
        depth_clip.pNext = std::exchange(rasterization_ci.pNext, &depth_clip);
    }

    const bool supports_alpha_output = fragment_has_color0_output;
    const bool alpha_to_one_supported = device.SupportsAlphaToOne();
    const VkSampleCountFlagBits raster_samples =
        device.ClampSampleCount(MaxwellToVK::MsaaMode(key.state.msaa_mode));
    const VkPipelineMultisampleStateCreateInfo multisample_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .rasterizationSamples = raster_samples,
        .sampleShadingEnable = (raster_samples != VK_SAMPLE_COUNT_1_BIT &&
                                Settings::values.sample_shading.GetValue() > 0)
                                   ? VK_TRUE
                                   : VK_FALSE,
        .minSampleShading = f32(Settings::values.sample_shading.GetValue()) / 100.0f,
        .pSampleMask = nullptr,
        .alphaToCoverageEnable =
            supports_alpha_output && key.state.alpha_to_coverage_enabled != 0 ? VK_TRUE : VK_FALSE,
        .alphaToOneEnable = supports_alpha_output && alpha_to_one_supported &&
                           key.state.alpha_to_one_enabled != 0 ? VK_TRUE : VK_FALSE,
    };
    const VkPipelineDepthStencilStateCreateInfo depth_stencil_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .depthTestEnable = dynamic.depth_test_enable,
        .depthWriteEnable = dynamic.depth_write_enable,
        .depthCompareOp = dynamic.depth_test_enable
                              ? MaxwellToVK::ComparisonOp(dynamic.DepthTestFunc())
                              : VK_COMPARE_OP_ALWAYS,
        .depthBoundsTestEnable = dynamic.depth_bounds_enable && device.IsDepthBoundsSupported(),
        .stencilTestEnable = dynamic.stencil_enable,
        .front = GetStencilFaceState(dynamic.front),
        .back = GetStencilFaceState(dynamic.back),
        .minDepthBounds = f32(key.state.depth_bounds_min),
        .maxDepthBounds = f32(key.state.depth_bounds_max),
    };
    if (dynamic.depth_bounds_enable && !device.IsDepthBoundsSupported()) {
        LOG_WARNING(Render_Vulkan, "Depth bounds is enabled but not supported");
    }
    static_vector<VkPipelineColorBlendAttachmentState, Maxwell::NumRenderTargets> cb_attachments;
    const size_t num_attachments{NumAttachments(key.state)};
    for (size_t index = 0; index < num_attachments; ++index) {
        static constexpr std::array mask_table{
            VK_COLOR_COMPONENT_R_BIT,
            VK_COLOR_COMPONENT_G_BIT,
            VK_COLOR_COMPONENT_B_BIT,
            VK_COLOR_COMPONENT_A_BIT,
        };
        const auto& blend{key.state.attachments[index]};
        const std::array mask{blend.Mask()};
        VkColorComponentFlags write_mask{};
        for (size_t i = 0; i < mask_table.size(); ++i) {
            write_mask |= mask[i] ? mask_table[i] : 0;
        }
        const PixelFormat rt_format{DecodeFormat(key.state.color_formats[index])};
        const bool blend_enabled{
            blend.enable != 0 &&
            !(rt_format != PixelFormat::Invalid &&
              VideoCore::Surface::IsPixelFormatInteger(rt_format))};
        cb_attachments.push_back({
            .blendEnable = blend_enabled,
            .srcColorBlendFactor = MaxwellToVK::BlendFactor(blend.SourceRGBFactor()),
            .dstColorBlendFactor = MaxwellToVK::BlendFactor(blend.DestRGBFactor()),
            .colorBlendOp = MaxwellToVK::BlendEquation(blend.EquationRGB()),
            .srcAlphaBlendFactor = MaxwellToVK::BlendFactor(blend.SourceAlphaFactor()),
            .dstAlphaBlendFactor = MaxwellToVK::BlendFactor(blend.DestAlphaFactor()),
            .alphaBlendOp = MaxwellToVK::BlendEquation(blend.EquationAlpha()),
            .colorWriteMask = write_mask,
        });
    }
    const VkPipelineColorBlendStateCreateInfo color_blend_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .logicOpEnable = dynamic.logic_op_enable != 0,
        .logicOp = static_cast<VkLogicOp>(dynamic.logic_op.Value()),
        .attachmentCount = static_cast<u32>(cb_attachments.size()),
        .pAttachments = cb_attachments.data(),
        .blendConstants = {}
    };
    static_vector<VkDynamicState, 36> dynamic_states{
        VK_DYNAMIC_STATE_VIEWPORT,           VK_DYNAMIC_STATE_SCISSOR,
        VK_DYNAMIC_STATE_DEPTH_BIAS,         VK_DYNAMIC_STATE_BLEND_CONSTANTS,
        VK_DYNAMIC_STATE_DEPTH_BOUNDS,       VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
        VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_STENCIL_REFERENCE,
        VK_DYNAMIC_STATE_LINE_WIDTH,
    };
    if (key.state.extended_dynamic_state) {
        static constexpr std::array extended{
            VK_DYNAMIC_STATE_CULL_MODE_EXT,
            VK_DYNAMIC_STATE_FRONT_FACE_EXT,
            VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE_EXT,
            VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE_EXT,
            VK_DYNAMIC_STATE_DEPTH_COMPARE_OP_EXT,
            VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE_EXT,
            VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE_EXT,
            VK_DYNAMIC_STATE_STENCIL_OP_EXT,
            VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY_EXT,
        };
        dynamic_states.insert(dynamic_states.end(), extended.begin(), extended.end());

        // VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE_EXT
        if (!key.state.dynamic_vertex_input) {
            dynamic_states.push_back(VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE_EXT);
        }
    }

    // VK_DYNAMIC_STATE_VERTEX_INPUT_EXT
    if (key.state.dynamic_vertex_input) {
        dynamic_states.push_back(VK_DYNAMIC_STATE_VERTEX_INPUT_EXT);
    }

    // EDS2 - Core (3 states)
    if (key.state.extended_dynamic_state_2) {
        static constexpr std::array extended2{
            VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE_EXT,
            VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE_EXT,
            VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE_EXT,
        };
        dynamic_states.insert(dynamic_states.end(), extended2.begin(), extended2.end());
    }

    // EDS2 - LogicOp (granular)
    if (key.state.extended_dynamic_state_2_logic_op) {
        dynamic_states.push_back(VK_DYNAMIC_STATE_LOGIC_OP_EXT);
    }

    // EDS3 - Blending (composite: 3 states)
    if (key.state.extended_dynamic_state_3_blend) {
        static constexpr std::array extended3{
            VK_DYNAMIC_STATE_COLOR_BLEND_ENABLE_EXT,
            VK_DYNAMIC_STATE_COLOR_BLEND_EQUATION_EXT,
            VK_DYNAMIC_STATE_COLOR_WRITE_MASK_EXT,
        };
        dynamic_states.insert(dynamic_states.end(), extended3.begin(), extended3.end());
    }

    // VK_EXT_color_write_enable fallback for fully on/off render targets when EDS3 blending is not available.
    if (!key.state.extended_dynamic_state_3_blend && key.state.color_write_enable_dynamic &&
        !cb_attachments.empty()) {
        dynamic_states.push_back(VK_DYNAMIC_STATE_COLOR_WRITE_ENABLE_EXT);
    }

    // EDS3 - Enables (composite: per-feature)
    if (key.state.extended_dynamic_state_3_enables) {
        if (device.SupportsDynamicState3DepthClampEnable()) {
            dynamic_states.push_back(VK_DYNAMIC_STATE_DEPTH_CLAMP_ENABLE_EXT);
        }
        if (device.SupportsDynamicState3LogicOpEnable()) {
            dynamic_states.push_back(VK_DYNAMIC_STATE_LOGIC_OP_ENABLE_EXT);
        }
        if (device.SupportsDynamicState3LineRasterizationMode()) {
            dynamic_states.push_back(VK_DYNAMIC_STATE_LINE_RASTERIZATION_MODE_EXT);
        }
        if (device.SupportsDynamicState3ConservativeRasterizationMode()) {
            dynamic_states.push_back(VK_DYNAMIC_STATE_CONSERVATIVE_RASTERIZATION_MODE_EXT);
        }
        if (device.SupportsDynamicState3LineStippleEnable()) {
            dynamic_states.push_back(VK_DYNAMIC_STATE_LINE_STIPPLE_ENABLE_EXT);
        }
        if (device.SupportsDynamicState3AlphaToCoverageEnable()) {
            dynamic_states.push_back(VK_DYNAMIC_STATE_ALPHA_TO_COVERAGE_ENABLE_EXT);
        }
        if (device.SupportsDynamicState3AlphaToOneEnable()) {
            dynamic_states.push_back(VK_DYNAMIC_STATE_ALPHA_TO_ONE_ENABLE_EXT);
        }
    }

    const bool is_mesh{IsMeshPipeline()};
    if (is_mesh) {
        // Mesh pipelines have no vertex input or input assembly.
        dynamic_states.erase(std::remove_if(dynamic_states.begin(), dynamic_states.end(),
                                            [](VkDynamicState state) {
                                                return state == VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY_EXT ||
                                                       state == VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE_EXT ||
                                                       state == VK_DYNAMIC_STATE_VERTEX_INPUT_EXT ||
                                                       state == VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE_EXT ||
                                                       state == VK_DYNAMIC_STATE_PATCH_CONTROL_POINTS_EXT;
                                            }),
                             dynamic_states.end());
    }
    if (device.SupportsPipelineFragmentShadingRate()) {
        dynamic_states.push_back(VK_DYNAMIC_STATE_FRAGMENT_SHADING_RATE_KHR);
    }
    const VkPipelineDynamicStateCreateInfo dynamic_state_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .dynamicStateCount = static_cast<u32>(dynamic_states.size()),
        .pDynamicStates = dynamic_states.data(),
    };
    static_vector<VkPipelineShaderStageRequiredSubgroupSizeCreateInfoEXT, 5> subgroup_cis;
    subgroup_cis.resize(Maxwell::MaxShaderStage);
    static_vector<VkPipelineShaderStageCreateInfo, 5> shader_stages;
    for (size_t stage = 0; stage < Maxwell::MaxShaderStage; ++stage) {
        if (!spv_modules[stage]) {
            continue;
        }
        const VkShaderStageFlagBits vk_stage = StageFlag(stage_infos[stage], MaxwellToVK::ShaderStage(Shader::StageFromIndex(stage)));
        auto& stage_ci = shader_stages.emplace_back(VkPipelineShaderStageCreateInfo{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .pNext = nullptr, .flags = 0,
            .stage = vk_stage, .module = *spv_modules[stage], .pName = "main", .pSpecializationInfo = nullptr});
        ConfigureShaderStageSubgroupPolicy(device, stage_infos[stage], vk_stage, stage_ci, subgroup_cis[stage]);
    }
    VkPipelineCreateFlags flags{};
    if (device.IsKhrPipelineExecutablePropertiesEnabled() && Settings::values.renderer_debug.GetValue()) {
        flags |= VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR;
    }
    if (uses_descriptor_buffer) {
        flags |= VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT;
    }
    if (device.UseInPassFeedbackLoopBarrier()) {
        flags |= VK_PIPELINE_CREATE_COLOR_ATTACHMENT_FEEDBACK_LOOP_BIT_EXT |
                 VK_PIPELINE_CREATE_DEPTH_STENCIL_ATTACHMENT_FEEDBACK_LOOP_BIT_EXT;
    }
    if (Settings::values.skip_pipeline_optimization.GetValue()) {
        flags |= VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT;
    }

    bool gpl_built = false;
    if (gpl_cache != nullptr && device.IsExtGraphicsPipelineLibrarySupported() && !is_mesh &&
        !shader_stages.empty() && worker_thread != nullptr) {
        try {
            static_vector<VkPipelineShaderStageCreateInfo, 5> pre_rast_stages;
            static_vector<VkPipelineShaderStageCreateInfo, 1> frag_stages;
            for (const auto& stage_ci : shader_stages) {
                if (stage_ci.stage == VK_SHADER_STAGE_FRAGMENT_BIT) {
                    frag_stages.push_back(stage_ci);
                } else {
                    pre_rast_stages.push_back(stage_ci);
                }
            }
            if (!pre_rast_stages.empty()) {
                static_vector<VkDynamicState, 8> vi_dynamic_states;
                static_vector<VkDynamicState, 20> pre_rast_dynamic_states;
                static_vector<VkDynamicState, 16> fs_dynamic_states;
                static_vector<VkDynamicState, 12> fo_dynamic_states;
                for (const VkDynamicState state : dynamic_states) {
                    switch (state) {
                    case VK_DYNAMIC_STATE_VERTEX_INPUT_EXT:
                    case VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE_EXT:
                    case VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY_EXT:
                    case VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE_EXT:
                        vi_dynamic_states.push_back(state);
                        break;
                    case VK_DYNAMIC_STATE_DEPTH_BOUNDS:
                    case VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK:
                    case VK_DYNAMIC_STATE_STENCIL_WRITE_MASK:
                    case VK_DYNAMIC_STATE_STENCIL_REFERENCE:
                    case VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE_EXT:
                    case VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE_EXT:
                    case VK_DYNAMIC_STATE_DEPTH_COMPARE_OP_EXT:
                    case VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE_EXT:
                    case VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE_EXT:
                    case VK_DYNAMIC_STATE_STENCIL_OP_EXT:
                    case VK_DYNAMIC_STATE_FRAGMENT_SHADING_RATE_KHR:
                        fs_dynamic_states.push_back(state);
                        break;
                    case VK_DYNAMIC_STATE_BLEND_CONSTANTS:
                    case VK_DYNAMIC_STATE_LOGIC_OP_EXT:
                    case VK_DYNAMIC_STATE_COLOR_BLEND_ENABLE_EXT:
                    case VK_DYNAMIC_STATE_COLOR_BLEND_EQUATION_EXT:
                    case VK_DYNAMIC_STATE_COLOR_WRITE_MASK_EXT:
                    case VK_DYNAMIC_STATE_COLOR_WRITE_ENABLE_EXT:
                    case VK_DYNAMIC_STATE_LOGIC_OP_ENABLE_EXT:
                    case VK_DYNAMIC_STATE_ALPHA_TO_COVERAGE_ENABLE_EXT:
                    case VK_DYNAMIC_STATE_ALPHA_TO_ONE_ENABLE_EXT:
                        fo_dynamic_states.push_back(state);
                        break;
                    default:
                        pre_rast_dynamic_states.push_back(state);
                        break;
                    }
                }

                const bool skip_opt = Settings::values.skip_pipeline_optimization.GetValue();
                const bool is_switch2 = Settings::IsCurrentProgramSwitch2();
                const int in_flight_count = shader_notify ? shader_notify->InFlightCount() : 0;
                const bool allow_bg_lto =
                    AdaptiveLtoScheduler::AllowDeferredLto(is_switch2, skip_opt) &&
                    AdaptiveLtoScheduler::CanSchedule(gpl_cache, worker_thread->PendingCount(),
                                                      is_switch2, device.IsLowRamAndroid(),
                                                      in_flight_count);
                const VkPipelineCreateFlags desc_buf_flag =
                    uses_descriptor_buffer ? VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT : 0;
                const VkPipelineCreateFlags capture_stats_flag =
                    (device.IsKhrPipelineExecutablePropertiesEnabled() &&
                     Settings::values.renderer_debug.GetValue())
                        ? VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR
                        : 0;
                const VkPipelineCreateFlags ds_feedback_flag =
                    device.UseInPassFeedbackLoopBarrier()
                        ? VK_PIPELINE_CREATE_DEPTH_STENCIL_ATTACHMENT_FEEDBACK_LOOP_BIT_EXT
                        : 0;
                const VkPipelineCreateFlags color_feedback_flag =
                    device.UseInPassFeedbackLoopBarrier()
                        ? VK_PIPELINE_CREATE_COLOR_ATTACHMENT_FEEDBACK_LOOP_BIT_EXT
                        : 0;
                const VkPipelineCreateFlags retain_lto_flag =
                    allow_bg_lto ? VK_PIPELINE_CREATE_RETAIN_LINK_TIME_OPTIMIZATION_INFO_BIT_EXT
                                 : 0;
                const VkPipelineCreateFlags disable_opt_flag =
                    skip_opt ? VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT : 0;

                // Part 1: Vertex Input Interface
                const VkPipelineDynamicStateCreateInfo vi_dyn_ci{
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                    .pNext = nullptr,
                    .flags = 0,
                    .dynamicStateCount = static_cast<u32>(vi_dynamic_states.size()),
                    .pDynamicStates = vi_dynamic_states.data(),
                };
                const VkGraphicsPipelineLibraryCreateInfoEXT gpl_vi_info{
                    .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
                    .pNext = nullptr,
                    .flags = VK_GRAPHICS_PIPELINE_LIBRARY_VERTEX_INPUT_INTERFACE_BIT_EXT,
                };
                const VkGraphicsPipelineCreateInfo vi_ci{
                    .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                    .pNext = &gpl_vi_info,
                    .flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR |
                             VK_PIPELINE_CREATE_RETAIN_LINK_TIME_OPTIMIZATION_INFO_BIT_EXT |
                             desc_buf_flag,
                    .stageCount = 0,
                    .pStages = nullptr,
                    .pVertexInputState = &vertex_input_ci,
                    .pInputAssemblyState = &input_assembly_ci,
                    .pTessellationState = nullptr,
                    .pViewportState = nullptr,
                    .pRasterizationState = nullptr,
                    .pMultisampleState = nullptr,
                    .pDepthStencilState = nullptr,
                    .pColorBlendState = nullptr,
                    .pDynamicState = vi_dynamic_states.empty() ? nullptr : &vi_dyn_ci,
                    .layout = VK_NULL_HANDLE,
                    .renderPass = VK_NULL_HANDLE,
                    .subpass = 0,
                    .basePipelineHandle = VK_NULL_HANDLE,
                    .basePipelineIndex = 0,
                };
                GplVertexInputKey vi_key{};
                vi_key.topology = static_cast<u32>(input_assembly_ci.topology);
                vi_key.primitive_restart_enable =
                    static_cast<u32>(input_assembly_ci.primitiveRestartEnable);
                vi_key.flags = (key.state.dynamic_vertex_input ? 1U : 0U) |
                               (key.state.extended_dynamic_state ? 2U : 0U) |
                               (key.state.extended_dynamic_state_2 ? 4U : 0U) |
                               (uses_descriptor_buffer ? 8U : 0U);
                vi_key.binding_count = static_cast<u32>(vertex_bindings.size());
                vi_key.divisor_count = static_cast<u32>(vertex_binding_divisors.size());
                vi_key.attribute_count = static_cast<u32>(vertex_attributes.size());
                if (!vertex_bindings.empty()) {
                    std::copy_n(vertex_bindings.data(), vertex_bindings.size(),
                                vi_key.bindings.data());
                }
                if (!vertex_binding_divisors.empty()) {
                    std::copy_n(vertex_binding_divisors.data(), vertex_binding_divisors.size(),
                                vi_key.divisors.data());
                }
                if (!vertex_attributes.empty()) {
                    std::copy_n(vertex_attributes.data(), vertex_attributes.size(),
                                vi_key.attributes.data());
                }
                const VkPipeline lib_vi =
                    gpl_cache->GetOrCreateVertexInput(device, *pipeline_cache, vi_key, vi_ci);

                // Part 2: Pre-Rasterization Shaders (cached in GplStageLibraryCache)
                const u64 layout_hash =
                    Common::CityHash64(reinterpret_cast<const char*>(key.unique_hashes.data()),
                                       sizeof(key.unique_hashes)) ^
                    (uses_descriptor_buffer ? 0x1ULL : 0ULL) ^
                    (uses_push_descriptor ? 0x2ULL : 0ULL);
                const u64 rp_u64 = std::bit_cast<u64>(render_pass);
                const VkPipelineCreateFlags pr_flags =
                    VK_PIPELINE_CREATE_LIBRARY_BIT_KHR | retain_lto_flag | desc_buf_flag |
                    capture_stats_flag | disable_opt_flag;
                VkPipelineRasterizationStateCreateInfo rast_key_ci = rasterization_ci;
                rast_key_ci.pNext = nullptr;
                const u64 pr_ext_bits =
                    (IsLine(input_assembly_topology) && device.IsExtLineRasterizationSupported()
                         ? (1ULL | (static_cast<u64>(line_state.lineRasterizationMode) << 4))
                         : 0ULL) ^
                    (device.IsExtConservativeRasterizationSupported()
                         ? (2ULL |
                            (static_cast<u64>(conservative_raster.conservativeRasterizationMode)
                             << 12))
                         : 0ULL) ^
                    (device.IsExtProvokingVertexSupported()
                         ? (4ULL | (static_cast<u64>(provoking_vertex.provokingVertexMode) << 20))
                         : 0ULL) ^
                    (device.IsExtDepthClipEnableSupported()
                         ? (8ULL | (static_cast<u64>(depth_clip.depthClipEnable) << 28))
                         : 0ULL);
                const u64 pr_state_hash =
                    Common::CityHash64(reinterpret_cast<const char*>(&rast_key_ci),
                                       sizeof(rast_key_ci)) ^
                    Common::CityHash64(reinterpret_cast<const char*>(pre_rast_dynamic_states.data()),
                                       pre_rast_dynamic_states.size() * sizeof(VkDynamicState)) ^
                    rp_u64 ^ pr_ext_bits ^
                    (static_cast<u64>(viewport_ci.viewportCount) << 36) ^
                    (static_cast<u64>(viewport_ci.scissorCount) << 44) ^
                    (has_tess_stages ? (static_cast<u64>(tessellation_ci.patchControlPoints) << 52)
                                     : 0ULL);
                const GplStageKey pr_key{
                    .shader_hash = Common::CityHash64(
                        reinterpret_cast<const char*>(key.unique_hashes.data()),
                        sizeof(u64) * 4U),
                    .layout_hash = layout_hash,
                    .state_hash = pr_state_hash,
                    .stage_flags = VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT,
                    .pipeline_flags = static_cast<u32>(pr_flags),
                };
                gpl_pre_rast = gpl_cache->StageCache().FindPreRasterization(pr_key);
                if (!gpl_pre_rast) {
                    const VkPipelineDynamicStateCreateInfo pr_dyn_ci{
                        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                        .pNext = nullptr, .flags = 0,
                        .dynamicStateCount = static_cast<u32>(pre_rast_dynamic_states.size()),
                        .pDynamicStates = pre_rast_dynamic_states.data(),
                    };
                    const VkGraphicsPipelineLibraryCreateInfoEXT gpl_pr_info{
                        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
                        .pNext = nullptr,
                        .flags = VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT,
                    };
                    vk::Pipeline created_pr = device.GetLogical().CreateGraphicsPipeline({
                        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                        .pNext = &gpl_pr_info, .flags = pr_flags,
                        .stageCount = static_cast<u32>(pre_rast_stages.size()),
                        .pStages = pre_rast_stages.data(),
                        .pVertexInputState = nullptr, .pInputAssemblyState = nullptr,
                        .pTessellationState = has_tess_stages ? &tessellation_ci : nullptr,
                        .pViewportState = &viewport_ci, .pRasterizationState = &rasterization_ci,
                        .pMultisampleState = nullptr, .pDepthStencilState = nullptr,
                        .pColorBlendState = nullptr,
                        .pDynamicState = pre_rast_dynamic_states.empty() ? nullptr : &pr_dyn_ci,
                        .layout = *pipeline_layout, .renderPass = render_pass, .subpass = 0,
                        .basePipelineHandle = VK_NULL_HANDLE, .basePipelineIndex = 0,
                    }, *pipeline_cache);
                    gpl_pre_rast = gpl_cache->StageCache().InsertPreRasterization(
                        pr_key, std::move(created_pr), scheduler.CurrentTick() + 4ULL);
                }

                // Part 3: Fragment Shader (cached in GplStageLibraryCache)
                const VkPipelineCreateFlags fs_flags =
                    VK_PIPELINE_CREATE_LIBRARY_BIT_KHR | retain_lto_flag | desc_buf_flag |
                    capture_stats_flag | ds_feedback_flag | disable_opt_flag;
                VkPipelineMultisampleStateCreateInfo ms_key_ci = multisample_ci;
                ms_key_ci.pNext = nullptr;
                VkPipelineDepthStencilStateCreateInfo ds_key_ci = depth_stencil_ci;
                ds_key_ci.pNext = nullptr;
                const u64 fs_state_hash =
                    Common::CityHash64(reinterpret_cast<const char*>(&ms_key_ci),
                                       sizeof(ms_key_ci)) ^
                    Common::CityHash64(reinterpret_cast<const char*>(&ds_key_ci),
                                       sizeof(ds_key_ci)) ^
                    Common::CityHash64(reinterpret_cast<const char*>(fs_dynamic_states.data()),
                                       fs_dynamic_states.size() * sizeof(VkDynamicState)) ^
                    rp_u64;
                const GplStageKey fs_key{
                    .shader_hash = key.unique_hashes[4],
                    .layout_hash = layout_hash,
                    .state_hash = fs_state_hash,
                    .stage_flags = VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT,
                    .pipeline_flags = static_cast<u32>(fs_flags),
                };
                gpl_frag = gpl_cache->StageCache().FindFragmentShader(fs_key);
                if (!gpl_frag) {
                    const VkPipelineDynamicStateCreateInfo fs_dyn_ci{
                        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                        .pNext = nullptr, .flags = 0,
                        .dynamicStateCount = static_cast<u32>(fs_dynamic_states.size()),
                        .pDynamicStates = fs_dynamic_states.data(),
                    };
                    const VkGraphicsPipelineLibraryCreateInfoEXT gpl_fs_info{
                        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
                        .pNext = nullptr,
                        .flags = VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT,
                    };
                    vk::Pipeline created_fs = device.GetLogical().CreateGraphicsPipeline({
                        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                        .pNext = &gpl_fs_info, .flags = fs_flags,
                        .stageCount = static_cast<u32>(frag_stages.size()),
                        .pStages = frag_stages.empty() ? nullptr : frag_stages.data(),
                        .pVertexInputState = nullptr, .pInputAssemblyState = nullptr,
                        .pTessellationState = nullptr, .pViewportState = nullptr,
                        .pRasterizationState = nullptr, .pMultisampleState = &multisample_ci,
                        .pDepthStencilState = &depth_stencil_ci, .pColorBlendState = nullptr,
                        .pDynamicState = fs_dynamic_states.empty() ? nullptr : &fs_dyn_ci,
                        .layout = *pipeline_layout, .renderPass = render_pass, .subpass = 0,
                        .basePipelineHandle = VK_NULL_HANDLE, .basePipelineIndex = 0,
                    }, *pipeline_cache);
                    gpl_frag = gpl_cache->StageCache().InsertFragmentShader(
                        fs_key, std::move(created_fs), scheduler.CurrentTick() + 4ULL);
                }

                // Part 4: Fragment Output Interface
                const VkPipelineDynamicStateCreateInfo fo_dyn_ci{
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                    .pNext = nullptr,
                    .flags = 0,
                    .dynamicStateCount = static_cast<u32>(fo_dynamic_states.size()),
                    .pDynamicStates = fo_dynamic_states.data(),
                };
                const VkGraphicsPipelineLibraryCreateInfoEXT gpl_fo_info{
                    .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
                    .pNext = nullptr,
                    .flags = VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_OUTPUT_INTERFACE_BIT_EXT,
                };
                const VkPipelineCreateFlags fo_flags =
                    VK_PIPELINE_CREATE_LIBRARY_BIT_KHR |
                    VK_PIPELINE_CREATE_RETAIN_LINK_TIME_OPTIMIZATION_INFO_BIT_EXT |
                    desc_buf_flag | color_feedback_flag | ds_feedback_flag;
                const VkGraphicsPipelineCreateInfo fo_ci{
                    .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                    .pNext = &gpl_fo_info,
                    .flags = fo_flags,
                    .stageCount = 0,
                    .pStages = nullptr,
                    .pVertexInputState = nullptr,
                    .pInputAssemblyState = nullptr,
                    .pTessellationState = nullptr,
                    .pViewportState = nullptr,
                    .pRasterizationState = nullptr,
                    .pMultisampleState = &multisample_ci,
                    .pDepthStencilState = nullptr,
                    .pColorBlendState = &color_blend_ci,
                    .pDynamicState = fo_dynamic_states.empty() ? nullptr : &fo_dyn_ci,
                    .layout = VK_NULL_HANDLE,
                    .renderPass = render_pass,
                    .subpass = 0,
                    .basePipelineHandle = VK_NULL_HANDLE,
                    .basePipelineIndex = 0,
                };
                GplFragmentOutputKey fo_key{};
                fo_key.render_pass = std::bit_cast<u64>(render_pass);
                fo_key.pipeline_flags = static_cast<u32>(fo_flags);
                fo_key.dynamic_state_count = static_cast<u32>(fo_dynamic_states.size());
                for (size_t i = 0; i < fo_dynamic_states.size(); ++i) {
                    fo_key.dynamic_states[i] = static_cast<u32>(fo_dynamic_states[i]);
                }
                fo_key.rasterization_samples = static_cast<u32>(multisample_ci.rasterizationSamples);
                fo_key.sample_shading_enable = static_cast<u32>(multisample_ci.sampleShadingEnable);
                fo_key.min_sample_shading_bits =
                    std::bit_cast<u32>(multisample_ci.minSampleShading);
                fo_key.alpha_to_coverage_enable =
                    static_cast<u32>(multisample_ci.alphaToCoverageEnable);
                fo_key.alpha_to_one_enable = static_cast<u32>(multisample_ci.alphaToOneEnable);
                fo_key.logic_op_enable = static_cast<u32>(color_blend_ci.logicOpEnable);
                fo_key.logic_op = static_cast<u32>(color_blend_ci.logicOp);
                fo_key.attachment_count = static_cast<u32>(cb_attachments.size());
                if (!cb_attachments.empty()) {
                    std::copy_n(cb_attachments.data(), cb_attachments.size(),
                                fo_key.attachments.data());
                }
                const VkPipeline lib_fo =
                    gpl_cache->GetOrCreateFragmentOutput(device, *pipeline_cache, fo_key, fo_ci);

                // Fast unoptimized link of the 4 GPL libraries
                if (lib_vi != VK_NULL_HANDLE && gpl_pre_rast && *gpl_pre_rast && gpl_frag &&
                    *gpl_frag && lib_fo != VK_NULL_HANDLE) {
                    std::array<VkPipeline, 4> libs{lib_vi, **gpl_pre_rast, **gpl_frag, lib_fo};
                    const VkPipelineLibraryCreateInfoKHR lib_link_ci{
                        .sType = VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR,
                        .pNext = nullptr,
                        .libraryCount = static_cast<u32>(libs.size()),
                        .pLibraries = libs.data(),
                    };
                    const VkPipelineCreateFlags base_link_flags =
                        desc_buf_flag | capture_stats_flag | color_feedback_flag | ds_feedback_flag;
                    pipeline = device.GetLogical().CreateGraphicsPipeline({
                        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                        .pNext = &lib_link_ci,
                        .flags = base_link_flags | disable_opt_flag,
                        .stageCount = 0,
                        .pStages = nullptr,
                        .pVertexInputState = nullptr,
                        .pInputAssemblyState = nullptr,
                        .pTessellationState = nullptr,
                        .pViewportState = nullptr,
                        .pRasterizationState = nullptr,
                        .pMultisampleState = nullptr,
                        .pDepthStencilState = nullptr,
                        .pColorBlendState = nullptr,
                        .pDynamicState = nullptr,
                        .layout = *pipeline_layout,
                        .renderPass = render_pass,
                        .subpass = 0,
                        .basePipelineHandle = VK_NULL_HANDLE,
                        .basePipelineIndex = 0,
                    }, *pipeline_cache);
                    if (pipeline) {
                        active_pipeline.store(*pipeline, std::memory_order_release);
                        gpl_built = true;
                        // Monolithic fallback is not needed once GPL fast-link succeeds;
                        // release VkShaderModule handles immediately per Vulkan 1.0 sec. 9.1.
                        for (auto& mod : spv_modules) {
                            mod.reset();
                        }
                        if (allow_bg_lto && !cancel_build.load(std::memory_order_acquire) &&
                            AdaptiveLtoScheduler::TryAcquireSessionSlot(
                                gpl_cache, worker_thread->PendingCount(), is_switch2,
                                device.IsLowRamAndroid(),
                                shader_notify ? shader_notify->InFlightCount() : 0)) {
                            active_tasks.fetch_add(1U, std::memory_order_acq_rel);
                            try {
                                worker_thread->QueueWork(
                                    [this, worker_thread, lib_vi, lib_fo, pre_rast_ref = gpl_pre_rast,
                                     frag_ref = gpl_frag, base_link_flags, render_pass] {
                                        SCOPE_EXIT {
                                            {
                                                std::scoped_lock lock{build_mutex};
                                                active_tasks.fetch_sub(1U, std::memory_order_acq_rel);
                                                build_condvar.notify_all();
                                            }
                                        };
                                        if (cancel_build.load(std::memory_order_acquire) ||
                                            !pre_rast_ref || !*pre_rast_ref || !frag_ref ||
                                            !*frag_ref) {
                                            return;
                                        }
                                        auto lto_impl = [&] {
                                            if (cancel_build.load(std::memory_order_acquire) ||
                                                worker_thread->PendingCount() > 1 ||
                                                (shader_notify &&
                                                 shader_notify->InFlightCount() > 4) ||
                                                Tegra::Texture::GetThreadWorkers().PendingCount() >
                                                    0) {
                                                return;
                                            }
                                            if (!AdaptiveLtoScheduler::TryAcquireActiveJob()) {
                                                return;
                                            }
                                            SCOPE_EXIT { AdaptiveLtoScheduler::ReleaseActiveJob(); };
                                            try {
                                                std::array<VkPipeline, 4> lto_libs{
                                                    lib_vi, **pre_rast_ref, **frag_ref, lib_fo};
                                                const VkPipelineLibraryCreateInfoKHR lto_lib_ci{
                                                    .sType =
                                                        VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR,
                                                    .pNext = nullptr,
                                                    .libraryCount = static_cast<u32>(lto_libs.size()),
                                                    .pLibraries = lto_libs.data(),
                                                };
                                                vk::Pipeline optimized =
                                                    device.GetLogical().CreateGraphicsPipeline({
                                                        .sType =
                                                            VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                                        .pNext = &lto_lib_ci,
                                                        .flags = base_link_flags |
                                                                 VK_PIPELINE_CREATE_LINK_TIME_OPTIMIZATION_BIT_EXT,
                                                        .stageCount = 0,
                                                        .pStages = nullptr,
                                                        .pVertexInputState = nullptr,
                                                        .pInputAssemblyState = nullptr,
                                                        .pTessellationState = nullptr,
                                                        .pViewportState = nullptr,
                                                        .pRasterizationState = nullptr,
                                                        .pMultisampleState = nullptr,
                                                        .pDepthStencilState = nullptr,
                                                        .pColorBlendState = nullptr,
                                                        .pDynamicState = nullptr,
                                                        .layout = *pipeline_layout,
                                                        .renderPass = render_pass,
                                                        .subpass = 0,
                                                        .basePipelineHandle = VK_NULL_HANDLE,
                                                        .basePipelineIndex = 0,
                                                    }, *pipeline_cache);
                                                if (optimized &&
                                                    !cancel_build.load(std::memory_order_acquire)) {
                                                    lto_pipeline = std::move(optimized);
                                                    active_pipeline.store(*lto_pipeline,
                                                                          std::memory_order_release);
                                                    // Retire superseded unoptimized fast-linked
                                                    // pipeline and stage libraries safely once GPU
                                                    // ticks referencing them complete.
                                                    if (gpl_cache != nullptr) {
                                                        gpl_cache->RetireSuperseded(
                                                            scheduler.CurrentTick() + 2ULL,
                                                            std::move(pipeline),
                                                            std::move(gpl_pre_rast),
                                                            std::move(gpl_frag));
                                                    }
                                                }
                                            } catch (const std::exception& e) {
                                                LOG_DEBUG(Render_Vulkan,
                                                          "GPL background LTO skipped: {}", e.what());
                                            }
                                        };
                                        if (compile_gate) {
                                            compile_gate->RunGated(lto_impl, &cancel_build, true);
                                        } else {
                                            lto_impl();
                                        }
                                    },
                                    Common::ThreadWorker::Priority::Background);
                            } catch (const std::exception& e) {
                                LOG_WARNING(Render_Vulkan,
                                            "GPL background LTO enqueue failed: {}", e.what());
                                {
                                    std::scoped_lock lock{build_mutex};
                                    active_tasks.fetch_sub(1U, std::memory_order_acq_rel);
                                    build_condvar.notify_all();
                                }
                            }
                        }
                    } else {
                        gpl_pre_rast = nullptr;
                        gpl_frag = nullptr;
                    }
                } else {
                    gpl_pre_rast = nullptr;
                    gpl_frag = nullptr;
                }
            }
        } catch (const std::exception& e) {
            LOG_WARNING(Render_Vulkan,
                        "GPL 4-part pipeline creation failed ({}), falling back to monolithic",
                        e.what());
            pipeline = nullptr;
            gpl_pre_rast = nullptr;
            gpl_frag = nullptr;
        } catch (...) {
            LOG_WARNING(Render_Vulkan,
                        "GPL 4-part pipeline creation failed (unknown), falling back to monolithic");
            pipeline = nullptr;
            gpl_pre_rast = nullptr;
            gpl_frag = nullptr;
        }
    }

    if (!gpl_built) {
        pipeline = device.GetLogical().CreateGraphicsPipeline({
            .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
            .pNext = nullptr,
            .flags = flags,
            .stageCount = static_cast<u32>(shader_stages.size()),
            .pStages = shader_stages.data(),
            .pVertexInputState = is_mesh ? nullptr : &vertex_input_ci,
            .pInputAssemblyState = is_mesh ? nullptr : &input_assembly_ci,
            .pTessellationState = is_mesh ? nullptr : &tessellation_ci,
            .pViewportState = &viewport_ci,
            .pRasterizationState = &rasterization_ci,
            .pMultisampleState = &multisample_ci,
            .pDepthStencilState = &depth_stencil_ci,
            .pColorBlendState = &color_blend_ci,
            .pDynamicState = &dynamic_state_ci,
            .layout = *pipeline_layout,
            .renderPass = render_pass,
            .subpass = 0,
            .basePipelineHandle = nullptr,
            .basePipelineIndex = 0,
        }, *pipeline_cache);
        if (pipeline) {
            active_pipeline.store(*pipeline, std::memory_order_release);
        }
        // Release VkShaderModule handles immediately after monolithic pipeline creation.
        for (auto& mod : spv_modules) {
            mod.reset();
        }
    }

    // Log graphics pipeline creation
    if (GPU::Logging::IsActive()) {
        const std::string pipeline_info = fmt::format(
            "GraphicsPipeline created: stages={}, attachments={}",
            shader_stages.size(),
            color_blend_ci.attachmentCount
        );
        GPU::Logging::GPULogger::GetInstance().LogPipelineStateChange(pipeline_info);
    }
}

void GraphicsPipeline::Validate() {
    size_t num_images{};
    for (const auto& info : stage_infos) {
        num_images += Shader::NumDescriptors(info.texture_buffer_descriptors);
        num_images += Shader::NumDescriptors(info.image_buffer_descriptors);
        num_images += Shader::NumDescriptors(info.texture_descriptors);
        num_images += Shader::NumDescriptors(info.image_descriptors);
    }
    ASSERT(num_images == num_image_elements);
}

} // namespace Vulkan
