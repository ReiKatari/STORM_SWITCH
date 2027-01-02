// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <condition_variable>
#include <memory>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <string_view>
#include <utility>

#if defined(__GLIBC__) || defined(__ANDROID__)
#include <malloc.h>
#endif

#include <fmt/format.h>

#include "video_core/renderer_vulkan/renderer_vulkan.h"

#include "common/assert.h"
#include "common/compat_registry.h"
#include "shader_recompiler/exception.h"
#include "common/logging.h"
#include "common/scope_exit.h"
#include "common/settings.h"
#include "video_core/buffer_cache/buffer_cache.h"
#include "video_core/nx2.h"
#include "video_core/nx2_profile.h"
#include "video_core/gpu_logging/gpu_logging.h"
#include "video_core/control/channel_state.h"
#include "video_core/native_query_trace.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/engines/kepler_compute.h"
#include "video_core/host1x/gpu_device_memory_manager.h"
#include "video_core/renderer_vulkan/blit_image.h"
#include "video_core/renderer_vulkan/fixed_pipeline_state.h"
#include "video_core/renderer_vulkan/framebuffer_clear_layers.h"
#include "video_core/renderer_vulkan/maxwell_to_vk.h"
#include "shader_recompiler/backend/spirv/emit_spirv.h"
#include "video_core/renderer_vulkan/vk_buffer_cache.h"
#include "video_core/renderer_vulkan/vk_compute_pipeline.h"
#include "video_core/renderer_vulkan/vk_descriptor_pool.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h"
#include "video_core/renderer_vulkan/vk_query_cache.h"
#include "video_core/renderer_vulkan/vk_rasterizer.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_staging_buffer_pool.h"
#include "video_core/renderer_vulkan/vk_state_tracker.h"
#include "video_core/renderer_vulkan/vk_texture_cache.h"
#include "video_core/renderer_vulkan/vk_update_descriptor.h"
#include "video_core/shader_cache.h"
#include "video_core/texture_cache/texture_cache_base.h"
#include "video_core/textures/texture.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {

using Maxwell = Tegra::Engines::Maxwell3D::Regs;
using VideoCommon::ImageViewId;
using VideoCommon::ImageViewType;


namespace {
struct DrawParams {
    u32 base_instance;
    u32 num_instances;
    u32 base_vertex;
    u32 num_vertices;
    u32 first_index;
    bool is_indexed;
};

u32 UnscaledFramebufferHeight(const Framebuffer* fb, bool is_rescaling) {
    if (fb == nullptr) {
        return 0;
    }
    const u32 scaled_height = fb->RenderArea().height;
    if (!is_rescaling || scaled_height == 0) {
        return scaled_height;
    }
    const u32 up_scale = Settings::values.resolution_info.up_scale;
    const u32 down_shift = Settings::values.resolution_info.down_shift;
    return up_scale > 0 ? ((scaled_height << down_shift) / up_scale) : scaled_height;
}

VkViewport GetViewportState(const Device& device, const Maxwell& regs, size_t index, float scale,
                            u32 fallback_height = 0) {
    const auto& src = regs.viewport_transform[index];
    const auto conv = [scale](float value) {
        float new_value = value * scale;
        if (scale < 1.0f) {
            const bool sign = std::signbit(value);
            new_value = std::round(std::abs(new_value));
            new_value = sign ? -new_value : new_value;
        }
        return new_value;
    };
    float x = conv(src.translate_x - src.scale_x);
    float width = conv(src.scale_x * 2.0f);
    float y = conv(src.translate_y - src.scale_y);
    float height = conv(src.scale_y * 2.0f);

    const bool lower_left = regs.window_origin.mode != Maxwell::WindowOrigin::Mode::UpperLeft;
    const bool y_negate = !device.IsNvViewportSwizzleSupported() &&
                          src.swizzle.y == Maxwell::ViewportSwizzle::NegativeY;

    if (lower_left) {
        // Flip across the active surface/render-target height so sub-viewports mirror scissor Y
        const s32 raw_clip_height = static_cast<s32>(regs.surface_clip.height);
        const s32 unscaled_clip_height =
            (raw_clip_height <= 0 && fallback_height > 0) ? static_cast<s32>(fallback_height)
                                                          : raw_clip_height;
        const float clip_height = conv(static_cast<f32>(unscaled_clip_height));
        y = clip_height > 0.0f ? (clip_height - y) : (y + height);
        height = -height;
    }

    if (y_negate) {
        // Flip by viewport height
        y += height;
        height = -height;
    }


    const float reduce_z = regs.depth_mode == Maxwell::DepthMode::MinusOneToOne ? 1.0f : 0.0f;
    VkViewport viewport{
        .x = x,
        .y = y,
        .width = width != 0.0f ? width : 1.0f,
        .height = height != 0.0f ? height : 1.0f,
        .minDepth = src.translate_z - src.scale_z * reduce_z,
        .maxDepth = src.translate_z + src.scale_z,
    };
    if (!device.IsExtDepthRangeUnrestrictedSupported()) {
        viewport.minDepth = std::clamp(viewport.minDepth, 0.0f, 1.0f);
        viewport.maxDepth = std::clamp(viewport.maxDepth, 0.0f, 1.0f);
    }
    return viewport;
}

VkRect2D GetScissorState(const Maxwell& regs, size_t index, u32 up_scale = 1, u32 down_shift = 0, u32 fallback_height = 0) {
    const auto& src = regs.scissor_test[index];
    VkRect2D scissor{};
    const auto scale_up = [&](s32 value) -> s32 {
        if (value == 0) {
            return 0U;
        }
        const s32 upset = value * static_cast<s32>(up_scale);
        s32 acumm = 0;
        if ((up_scale >> down_shift) == 0 && down_shift > 0) {
            const s32 denom = 1 << down_shift;
            acumm = (upset < 0 ? -upset : upset) & (denom - 1);
            if (acumm != 0) {
                acumm = 1;
            }
        }
        const s32 converted_value = upset >> down_shift;
        return value < 0 ? std::min<s32>(converted_value - acumm, -1)
                         : std::max<s32>(converted_value + acumm, 1);
    };

    const bool lower_left = regs.window_origin.mode != Maxwell::WindowOrigin::Mode::UpperLeft;
    const s32 raw_clip_height = static_cast<s32>(regs.surface_clip.height);
    const s32 clip_height =
        raw_clip_height > 0
            ? raw_clip_height
            : (fallback_height > 0 ? static_cast<s32>(fallback_height)
                                   : static_cast<s32>(src.max_y.Value()));

    // Flip coordinates if lower left
    s32 min_y = lower_left ? (clip_height - src.max_y) : src.min_y.Value();
    s32 max_y = lower_left ? (clip_height - src.min_y) : src.max_y.Value();

    // Bound to render area
    min_y = (std::max)(min_y, 0);
    max_y = (std::max)(max_y, 0);

    if (src.enable) {
        scissor.offset.x = scale_up(src.min_x);
        scissor.offset.y = scale_up(min_y);
        scissor.extent.width = scale_up(src.max_x - src.min_x);
        scissor.extent.height = scale_up(max_y - min_y);
    } else {
        scissor.offset.x = 0;
        scissor.offset.y = 0;
        scissor.extent.width = (std::numeric_limits<s32>::max)();
        scissor.extent.height = (std::numeric_limits<s32>::max)();
    }
    return scissor;
}

DrawParams MakeDrawParams(const Tegra::Engines::Maxwell3D::DrawManager::State& draw_state, u32 num_instances, bool is_indexed) {
    DrawParams params{
        .base_instance = draw_state.base_instance,
        .num_instances = num_instances,
        .base_vertex = is_indexed ? draw_state.base_index : draw_state.vertex_buffer.first,
        .num_vertices = is_indexed ? draw_state.index_buffer.count : draw_state.vertex_buffer.count,
        .first_index = is_indexed ? draw_state.index_buffer.first : 0,
        .is_indexed = is_indexed,
    };
    // 6 triangle vertices per quad, base vertex is part of the index
    // See BindQuadIndexBuffer for more details
    if (draw_state.topology == Maxwell::PrimitiveTopology::Quads) {
        params.num_vertices = (params.num_vertices / 4) * 6;
        params.base_vertex = 0;
        params.is_indexed = true;
    } else if (draw_state.topology == Maxwell::PrimitiveTopology::QuadStrip) {
        params.num_vertices = (params.num_vertices - 2) / 2 * 6;
        params.base_vertex = 0;
        params.is_indexed = true;
    }
    return params;
}

bool SupportsPrimitiveRestart(VkPrimitiveTopology topology) {
    switch (topology) {
    case VK_PRIMITIVE_TOPOLOGY_POINT_LIST:
    case VK_PRIMITIVE_TOPOLOGY_LINE_LIST:
    case VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST:
    case VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY:
    case VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST_WITH_ADJACENCY:
    case VK_PRIMITIVE_TOPOLOGY_PATCH_LIST:
        return false;
    default:
        return true;
    }
}

bool IsPrimitiveRestartSupported(const Device& device, VkPrimitiveTopology topology) {
    return ((topology != VK_PRIMITIVE_TOPOLOGY_PATCH_LIST &&
             device.IsTopologyListPrimitiveRestartSupported()) ||
            SupportsPrimitiveRestart(topology) ||
            (topology == VK_PRIMITIVE_TOPOLOGY_PATCH_LIST &&
             device.IsPatchListPrimitiveRestartSupported()));
}
} // Anonymous namespace

RasterizerVulkan::RasterizerVulkan(Core::Frontend::EmuWindow& emu_window_, Tegra::GPU& gpu_,
                                   Tegra::MaxwellDeviceMemoryManager& device_memory_,
                                   const Device& device_, MemoryAllocator& memory_allocator_,
                                   StateTracker& state_tracker_, Scheduler& scheduler_)
    : gpu{gpu_}, device_memory{device_memory_}, device{device_},
      memory_allocator{memory_allocator_}, state_tracker{state_tracker_}, scheduler{scheduler_},
      staging_pool(device, memory_allocator, scheduler), descriptor_pool(device, scheduler),
      guest_descriptor_queue(device, UpdateDescriptorQueue::GuestFramePayloadSize(device),
                             device.IsExtDescriptorBufferSupported()),
      compute_pass_descriptor_queue(device, UpdateDescriptorQueue::ComputeFramePayloadSize(device)),
      descriptor_buffer_ring(device, memory_allocator),
      blit_image(device, scheduler, state_tracker, descriptor_pool), render_pass_cache(device),
      texture_cache_runtime{
          device,     scheduler,         memory_allocator, staging_pool,
          blit_image, render_pass_cache, descriptor_pool,  compute_pass_descriptor_queue},
      texture_cache(texture_cache_runtime, device_memory),
      buffer_cache_runtime(device, memory_allocator, scheduler, staging_pool,
                           guest_descriptor_queue, compute_pass_descriptor_queue, descriptor_pool),
      buffer_cache(device_memory, buffer_cache_runtime),
      query_cache_runtime(this, device_memory, buffer_cache, device, memory_allocator, scheduler,
                          staging_pool, compute_pass_descriptor_queue, descriptor_pool, texture_cache),
      query_cache(gpu, *this, device_memory, query_cache_runtime),
      pipeline_cache(device_memory, device, scheduler, descriptor_pool, guest_descriptor_queue,
                     descriptor_buffer_ring, render_pass_cache, buffer_cache, texture_cache,
                     gpu.ShaderNotify()),
      accelerate_dma(buffer_cache, texture_cache, scheduler),
      fence_manager(*this, gpu, texture_cache, buffer_cache, query_cache, device, scheduler),
      wfi_event(device.GetLogical().CreateEvent()) {
    scheduler.SetQueryCache(query_cache);
    scheduler.SetRenderPassCache(&render_pass_cache);
    scheduler.RegisterBeforeRecord([this] { indirect_batcher.Flush(scheduler, staging_pool, device); });
    active_res_up_scale = Settings::values.resolution_info.up_scale;
    active_res_down_shift = Settings::values.resolution_info.down_shift;
    RefreshOotNetworkBypass();
#if STORM_ENABLE_GPU_CALL_LOGGING
    RefreshGpuCallLoggingFlag();
#endif
}

RasterizerVulkan::~RasterizerVulkan() {
    scheduler.RegisterBeforeRecord({});
    indirect_batcher.Flush(scheduler, staging_pool, device);
    scheduler.WaitWorker();
    scheduler.Finish();
}

template <typename Func>
void RasterizerVulkan::PrepareDraw(bool is_indexed, Func&& draw_func) {
    VideoCommon::Nx2Profile::Scope draw_scope{VideoCommon::Nx2Profile::Zone::Draw};

    SCOPE_EXIT {
        gpu.TickWork();
    };
    // Issue #132: Avoid FlushWork() and blocking pipeline waits on skippable frame-skip draws.
    const bool targets_repeat = frameskip_active && FrameskipTargetsRepeat();
    if (frame_draws_skipped && targets_repeat && maxwell3d->regs.transform_feedback_enabled == 0) {
        GraphicsPipeline* skip_check{};
        {
            VideoCommon::Nx2Profile::Scope pscope{VideoCommon::Nx2Profile::Zone::PipelineLookup};
            skip_check = pipeline_cache.CurrentGraphicsPipeline(is_indexed, true);
        }
        if (!skip_check || !skip_check->WritesMemory()) {
            ++frameskip_dropped_draws;
            return;
        }
    }
    FlushWork();
    if (gpu_memory->HasPendingInvalidations()) [[unlikely]] {
        gpu_memory->FlushCaching();
    }

    GraphicsPipeline* pipeline{};
    {
        VideoCommon::Nx2Profile::Scope pscope{VideoCommon::Nx2Profile::Zone::PipelineLookup};
        pipeline = pipeline_cache.CurrentGraphicsPipeline(is_indexed);
    }
    if (!pipeline) {
        return;
    }
    // A skipped frame still runs draws whose shaders store to memory or that capture transform
    // feedback: the game reads what they write (Mario Tennis Fever panicked in its menu).
    if (frame_draws_skipped && targets_repeat && !pipeline->WritesMemory() &&
        maxwell3d->regs.transform_feedback_enabled == 0) {
        ++frameskip_dropped_draws;
        return;
    }
    const bool oot_enabled_now = VideoCommon::OotNetwork::BypassEnabled();
    if (oot_enabled_now != oot_network_bypass_active.load(std::memory_order_relaxed)) [[unlikely]] {
        RefreshOotNetworkBypass();
    }
    if (oot_network_bypass_active.load(std::memory_order_relaxed) &&
        pipeline->IsOotTonemapShader()) [[unlikely]] {
        TrackOotTonemappedImage(*pipeline);
    }
    // Task/mesh pipelines: the draw's vertex count is the number of task workgroups.
    mesh_draw = pipeline->IsMeshPipeline();
    if (mesh_draw && !device.IsExtMeshShaderSupported()) {
        static std::atomic<bool> logged_no_mesh{false};
        if (!logged_no_mesh.exchange(true, std::memory_order_relaxed)) {
            LOG_WARNING(Render_Vulkan, "Task/mesh draw skipped: device lacks VK_EXT_mesh_shader");
        }
        return;
    }
    std::scoped_lock lock{buffer_cache.mutex, texture_cache.mutex};
    // update engine as channel may be different.
    pipeline->SetEngine(maxwell3d, gpu_memory);
    attribute_handle_pipeline = nullptr;
    attribute_handle_runs.clear();
    if (split_attribute_handles && pipeline->UsesAttributeHandle()) {
        CollectAttributeHandleRuns(is_indexed);
        if (!attribute_handle_runs.empty()) {
            attribute_handle_pipeline = pipeline;
            pipeline->SetAttributeHandle(attribute_handle_runs.front().handle);
        }
    }
    {
        VideoCommon::Nx2Profile::Scope cscope{VideoCommon::Nx2Profile::Zone::Configure};
        if (!pipeline->Configure(is_indexed)) {
            return;
        }
    }

    {
        VideoCommon::Nx2Profile::Scope dscope{VideoCommon::Nx2Profile::Zone::DynamicState};
        UpdateDynamicStates(pipeline);
    }

    query_cache.NotifySegment(true);
    HandleTransformFeedback();
    query_cache.CounterEnable(VideoCommon::QueryType::ZPassPixelCount64, maxwell3d->regs.zpass_pixel_count_enable);
    {
        VideoCommon::Nx2Profile::Scope rscope{VideoCommon::Nx2Profile::Zone::DrawRecord};
        draw_func(pipeline);
    }
    static const bool native_draw_capture = Settings::GetDebugOverride("EDEN_NATIVE_DRAW_CAPTURE") != nullptr;
    static u32 native_capture_count{};
    if (native_draw_capture && maxwell3d->GetNativeMacroEngine().native_turing &&
        native_capture_count < 16) [[unlikely]] {
        const u32 capture = native_capture_count++;
        const auto prefix = fmt::format("native-draw-{}", capture);
        const auto dump = [&](const std::string& name, GPUVAddr address, size_t size) {
            if (!size || !gpu_memory->IsFullyMappedRange(address, size)) return;
            std::vector<u8> bytes(size);
            gpu_memory->ReadBlockUnsafe(address, bytes.data(), bytes.size());
            std::ofstream file(prefix + name + ".bin", std::ios::binary);
            file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            LOG_INFO(HW_GPU, "Native draw capture {}{}: address={:#x}, bytes={}, nonzero={}",
                     capture, name, address, size,
                     std::count_if(bytes.begin(), bytes.end(), [](u8 byte) { return byte != 0; }));
        };
        const auto& regs = maxwell3d->regs;
        const auto& rt = regs.rt[0];
        const size_t size = static_cast<size_t>(rt.array_pitch) * 4;
        if (size && size <= 16 * 1024 * 1024) {
            if (const auto address = gpu_memory->GpuToCpuAddress(rt.Address(), size)) {
                LOG_INFO(HW_GPU, "Native draw {} render target physical address={:#x}", capture, *address);
                texture_cache.DownloadMemory(*address, size);
                dump("-rt0", rt.Address(), size);
            }
        }
        std::ofstream registers(prefix + "-registers.bin", std::ios::binary);
        registers.write(reinterpret_cast<const char*>(&regs), sizeof(regs));
        for (size_t stream = 0; stream < 4; ++stream) {
            if (regs.vertex_streams[stream].IsEnabled())
                dump(fmt::format("-vertex-{}", stream), regs.vertex_streams[stream].Address(), 128);
        }
        for (size_t stage : {0U, 4U}) {
            for (size_t bank : {2U, 3U}) {
                const auto& cb = maxwell3d->state.shader_stages[stage].const_buffers[bank];
                if (cb.enabled) dump(fmt::format("-cbuf-{}-{}", stage, bank), cb.address, std::min<size_t>(cb.size, 128));
            }
        }
    }
}

void RasterizerVulkan::CollectAttributeHandleRuns(bool is_indexed) {
    using VertexAttribute = Maxwell::VertexAttribute;
    const auto& regs = maxwell3d->regs;
    const auto& draw_state = maxwell3d->draw_manager.draw_state;
    const u32 total = is_indexed ? draw_state.index_buffer.count : draw_state.vertex_buffer.count;
    if (total == 0) {
        return;
    }
    // The handle is an integer attribute; sprite batches repeat it on every vertex of a quad.
    const VertexAttribute* source{};
    for (const auto& attr : regs.vertex_attrib_format) {
        if (attr.constant || attr.size == VertexAttribute::Size::Invalid) {
            continue;
        }
        if (attr.type == VertexAttribute::Type::UInt || attr.type == VertexAttribute::Type::SInt) {
            source = &attr;
            break;
        }
    }
    const auto& stream = regs.vertex_streams[source ? source->buffer.Value() : 0];
    if (!source || !stream.IsEnabled()) {
        attribute_handle_runs.push_back({0, total, 0});
        return;
    }
    // Only plain triangle lists are split; anything else keeps the handle of its first vertex.
    const u32 primitive_size =
        draw_state.topology == Maxwell::PrimitiveTopology::Triangles ? 3 : total;
    const GPUVAddr base_address = stream.Address() + source->offset;
    const auto read_handle = [&](u32 position) {
        u32 vertex;
        if (is_indexed) {
            const auto& index_buffer = draw_state.index_buffer;
            const GPUVAddr address =
                index_buffer.IndexStart() + size_t{position} * index_buffer.FormatSizeInBytes();
            u32 index{};
            gpu_memory->ReadBlockUnsafe(address, &index, index_buffer.FormatSizeInBytes());
            vertex = static_cast<u32>(draw_state.base_index + index);
        } else {
            vertex = draw_state.vertex_buffer.first + position;
        }
        return gpu_memory->Read<u32>(base_address + static_cast<GPUVAddr>(vertex) * stream.stride);
    };
    for (u32 position = 0; position + primitive_size <= total; position += primitive_size) {
        const u32 handle = read_handle(position);
        if (!attribute_handle_runs.empty() && attribute_handle_runs.back().handle == handle) {
            attribute_handle_runs.back().count += primitive_size;
        } else {
            attribute_handle_runs.push_back({position, primitive_size, handle});
        }
    }
    if (attribute_handle_runs.empty()) {
        attribute_handle_runs.push_back({0, total, read_handle(0)});
    } else {
        const u32 covered = attribute_handle_runs.back().first + attribute_handle_runs.back().count;
        if (covered < total) {
            attribute_handle_runs.back().count += total - covered;
        }
    }
}

namespace {
// Generations of draws whose geometry shader claims its primitive (Shader::Info::uses_gs_scratch).
// 0 is never handed out: it marks a slot nobody has claimed.
u32 NextGsGeneration() {
    static u32 generation = 0;
    if (++generation == 0) {
        ++generation;
    }
    return generation;
}

void PushGsGeneration(vk::CommandBuffer cmdbuf, VkPipelineLayout layout, u32 generation) {
    cmdbuf.PushConstants(layout, VK_SHADER_STAGE_ALL_GRAPHICS,
                         Shader::Backend::SPIRV::GS_GENERATION_LAYOUT_OFFSET, sizeof(generation),
                         &generation);
}
} // Anonymous namespace

void RasterizerVulkan::Draw(bool is_indexed, u32 instance_count) {
    split_attribute_handles = true;
    SCOPE_EXIT {
        split_attribute_handles = false;
    };
    PrepareDraw(is_indexed, [this, is_indexed, instance_count](GraphicsPipeline* const current_pipeline) {
        const auto& draw_state = maxwell3d->draw_manager.draw_state;
        const u32 num_instances{instance_count};
        const DrawParams draw_params{MakeDrawParams(draw_state, num_instances, is_indexed)};
        const u64 desc_epoch = scheduler.CurrentTick();
        const u64 rp_tick = std::bit_cast<u64>(texture_cache.GetFramebuffer());
        if (mesh_draw) {
            if (!device.IsExtMeshShaderSupported()) return;
            const u32 groups_y = (std::max<u32>)(1u, maxwell3d->ampere_ext_state.mesh_dispatch.group_count_y);
            const u32 groups_z = (std::max<u32>)(1u, maxwell3d->ampere_ext_state.mesh_dispatch.group_count_z);
            const VkDrawMeshTasksIndirectCommandEXT mesh_cmd{draw_params.num_vertices, groups_y, groups_z};
            if (!indirect_batcher.TryEnqueueMesh(current_pipeline, desc_epoch, rp_tick, mesh_cmd, scheduler, staging_pool, device)) {
                scheduler.Record([current_pipeline, mesh_cmd](vk::CommandBuffer cmdbuf) {
                    if (current_pipeline && current_pipeline->IsBound()) cmdbuf.DrawMeshTasksEXT(mesh_cmd.groupCountX, mesh_cmd.groupCountY, mesh_cmd.groupCountZ);
                });
            }
            return;
        }
        const VkPipelineLayout gs_layout{current_pipeline && current_pipeline->UsesGsScratch() ? current_pipeline->Layout() : VK_NULL_HANDLE};
        const bool can_batch = gs_layout == VK_NULL_HANDLE && !(attribute_handle_pipeline && attribute_handle_runs.size() > 1);
        const auto record_draw = [this, current_pipeline, gs_layout, can_batch, desc_epoch, rp_tick](const DrawParams& params) {
            if (gs_layout != VK_NULL_HANDLE) {
                for (u32 instance = 0; instance < params.num_instances; ++instance) {
                    scheduler.Record([current_pipeline, params, instance, gs_layout, generation = NextGsGeneration()](vk::CommandBuffer cmdbuf) {
                        if (!current_pipeline || !current_pipeline->IsBound()) return;
                        PushGsGeneration(cmdbuf, gs_layout, generation);
                        if (params.is_indexed) cmdbuf.DrawIndexed(params.num_vertices, 1, params.first_index, params.base_vertex, params.base_instance + instance);
                        else cmdbuf.Draw(params.num_vertices, 1, params.base_vertex, params.base_instance + instance);
                    });
                }
                return;
            }
            if (can_batch) {
                const bool queued = params.is_indexed
                    ? indirect_batcher.TryEnqueueIndexed(current_pipeline, desc_epoch, rp_tick, VkDrawIndexedIndirectCommand{params.num_vertices, params.num_instances, params.first_index, static_cast<s32>(params.base_vertex), params.base_instance}, scheduler, staging_pool, device)
                    : indirect_batcher.TryEnqueueNonIndexed(current_pipeline, desc_epoch, rp_tick, VkDrawIndirectCommand{params.num_vertices, params.num_instances, params.base_vertex, params.base_instance}, scheduler, staging_pool, device);
                if (queued) return;
            }
            scheduler.Record([current_pipeline, params](vk::CommandBuffer cmdbuf) {
                if (!current_pipeline || !current_pipeline->IsBound()) return;
                if (params.is_indexed) cmdbuf.DrawIndexed(params.num_vertices, params.num_instances, params.first_index, params.base_vertex, params.base_instance);
                else cmdbuf.Draw(params.num_vertices, params.num_instances, params.base_vertex, params.base_instance);
            });
        };
        if (attribute_handle_pipeline && attribute_handle_runs.size() > 1) {
            // The first run is already configured, each further one binds its own texture.
            for (size_t i = 0; i < attribute_handle_runs.size(); ++i) {
                const AttributeHandleRun& run = attribute_handle_runs[i];
                if (i != 0) {
                    attribute_handle_pipeline->SetAttributeHandle(run.handle);
                    if (!attribute_handle_pipeline->Configure(is_indexed)) {
                        continue;
                    }
                }
                DrawParams run_params = draw_params;
                run_params.num_vertices = run.count;
                if (is_indexed) {
                    run_params.first_index += run.first;
                } else {
                    run_params.base_vertex += run.first;
                }
                record_draw(run_params);
            }
        } else {
            record_draw(draw_params);
        }

#if STORM_ENABLE_GPU_CALL_LOGGING
        // Log draw call (compiled only in Debug / STORM_ENABLE_GPU_CALL_LOGGING builds)
        if (log_vulkan_calls_active) [[unlikely]] {
            const std::string params = is_indexed ?
                fmt::format("vertices={}, instances={}, firstIndex={}, baseVertex={}, baseInstance={}",
                    draw_params.num_vertices, draw_params.num_instances,
                    draw_params.first_index, draw_params.base_vertex, draw_params.base_instance) :
                fmt::format("vertices={}, instances={}, firstVertex={}, firstInstance={}",
                    draw_params.num_vertices, draw_params.num_instances,
                    draw_params.base_vertex, draw_params.base_instance);
            GPU::Logging::GPULogger::GetInstance().LogVulkanCall(
                is_indexed ? "vkCmdDrawIndexed" : "vkCmdDraw", params, VK_SUCCESS);
        }
#endif
    });
}

void RasterizerVulkan::DrawIndirect() {
    const auto& params = maxwell3d->draw_manager.indirect_state;
    buffer_cache.SetDrawIndirect(&params);
    PrepareDraw(params.is_indexed, [this, &params](GraphicsPipeline* const current_pipeline) {
        if (!current_pipeline || !current_pipeline->IsBound()) {
            return;
        }
        if (mesh_draw) {
            if (!device.IsExtMeshShaderSupported()) {
                return;
            }
            const auto indirect_buffer = buffer_cache.GetDrawIndirectBuffer();
            const auto& buffer = indirect_buffer.first;
            const auto& offset = indirect_buffer.second;
            if (!buffer || buffer->Handle() == VK_NULL_HANDLE) {
                return;
            }
            const u32 stride = static_cast<u32>(params.stride ? params.stride : 12U);
            if (params.include_count) {
                const auto count = buffer_cache.GetDrawIndirectCount();
                if (!count.first || count.first->Handle() == VK_NULL_HANDLE) {
                    return;
                }
                scheduler.Record([this, current_pipeline, buffer_obj = buffer->Handle(), offset,
                                  count_obj = count.first->Handle(), count_off = count.second,
                                  max_draws = static_cast<u32>(params.max_draw_counts), stride](
                                     vk::CommandBuffer cmdbuf) {
                    if (current_pipeline && current_pipeline->IsBound()) {
                        device.CmdDrawMeshTasksIndirectCountEXT(*cmdbuf, buffer_obj, offset,
                                                                count_obj, count_off, max_draws, stride);
                    }
                });
                return;
            }
            scheduler.Record([this, current_pipeline, buffer_obj = buffer->Handle(), offset,
                              max_draws = static_cast<u32>(params.max_draw_counts), stride](
                                 vk::CommandBuffer cmdbuf) {
                if (current_pipeline && current_pipeline->IsBound()) {
                    device.CmdDrawMeshTasksIndirectEXT(*cmdbuf, buffer_obj, offset, max_draws, stride);
                }
            });
            return;
        }
        const auto indirect_buffer = buffer_cache.GetDrawIndirectBuffer();
        const auto& buffer = indirect_buffer.first;
        const auto& offset = indirect_buffer.second;
        if (!buffer || buffer->Handle() == VK_NULL_HANDLE) {
            return;
        }
        if (params.is_byte_count) {
            scheduler.Record([current_pipeline, buffer_obj = buffer->Handle(), offset,
                              stride = params.stride](vk::CommandBuffer cmdbuf) {
                if (!current_pipeline || !current_pipeline->IsBound()) {
                    return;
                }
                cmdbuf.DrawIndirectByteCountEXT(1, 0, buffer_obj, offset, 0,
                                                static_cast<u32>(stride));
            });
            return;
        }
        if (params.include_count) {
            const auto count = buffer_cache.GetDrawIndirectCount();
            const auto& draw_buffer = count.first;
            const auto& offset_base = count.second;
            if (!draw_buffer || draw_buffer->Handle() == VK_NULL_HANDLE) {
                return;
            }
            scheduler.Record([current_pipeline, draw_buffer_obj = draw_buffer->Handle(),
                              buffer_obj = buffer->Handle(), offset_base, offset,
                              params](vk::CommandBuffer cmdbuf) {
                if (!current_pipeline || !current_pipeline->IsBound()) {
                    return;
                }
                if (params.is_indexed) {
                    cmdbuf.DrawIndexedIndirectCount(
                        buffer_obj, offset, draw_buffer_obj, offset_base,
                        static_cast<u32>(params.max_draw_counts), static_cast<u32>(params.stride));
                } else {
                    cmdbuf.DrawIndirectCount(buffer_obj, offset, draw_buffer_obj, offset_base,
                                             static_cast<u32>(params.max_draw_counts),
                                             static_cast<u32>(params.stride));
                }
            });
            return;
        }
        scheduler.Record([current_pipeline, buffer_obj = buffer->Handle(), offset, params](vk::CommandBuffer cmdbuf) {
            if (!current_pipeline || !current_pipeline->IsBound()) {
                return;
            }
            if (params.is_indexed) {
                cmdbuf.DrawIndexedIndirect(buffer_obj, offset,
                                           static_cast<u32>(params.max_draw_counts),
                                           static_cast<u32>(params.stride));
            } else {
                cmdbuf.DrawIndirect(buffer_obj, offset, static_cast<u32>(params.max_draw_counts),
                                    static_cast<u32>(params.stride));
            }
        });

#if STORM_ENABLE_GPU_CALL_LOGGING
        // Log indirect draw call (compiled only in Debug / STORM_ENABLE_GPU_CALL_LOGGING builds)
        if (log_vulkan_calls_active) [[unlikely]] {
            const std::string log_params = fmt::format("drawCount={}, stride={}",
                params.max_draw_counts, params.stride);
            GPU::Logging::GPULogger::GetInstance().LogVulkanCall(
                params.is_indexed ? "vkCmdDrawIndexedIndirect" : "vkCmdDrawIndirect",
                log_params, VK_SUCCESS);
        }
#endif
    });
    buffer_cache.SetDrawIndirect(nullptr);
}

VideoCommon::OotNetwork::BypassState* RasterizerVulkan::OotNetworkBypass() {
    return &oot_network_bypass;
}

void RasterizerVulkan::RefreshOotNetworkBypass() noexcept {
    const bool enabled = VideoCommon::OotNetwork::BypassEnabled();
    oot_network_bypass_active.store(enabled, std::memory_order_relaxed);
    if (!enabled) {
        oot_network_bypass.output_replaced.store(false, std::memory_order_relaxed);
    }
}

#if STORM_ENABLE_GPU_CALL_LOGGING
void RasterizerVulkan::RefreshGpuCallLoggingFlag() noexcept {
    GPU::Logging::RefreshRuntimeFlags();
    log_vulkan_calls_active = GPU::Logging::IsVulkanCallLoggingActive();
}
#endif

void RasterizerVulkan::TrackOotTonemappedImage(const GraphicsPipeline& pipeline) {
    if (!oot_network_bypass_active.load(std::memory_order_relaxed) ||
        !pipeline.IsOotTonemapShader()) {
        return;
    }
    const auto& target = maxwell3d->regs.rt[0];
    if (target.Address() == 0) {
        return;
    }
    std::scoped_lock lock{oot_network_bypass.mutex};
    if (oot_network_bypass.tonemapped.Address() != target.Address()) {
        LOG_INFO(Render_Vulkan, "Ocarina of Time: tonemapped image at {:#x} {}x{}", target.Address(),
                 target.width, target.height);
    }
    oot_network_bypass.tonemapped = target;
}

void RasterizerVulkan::DrawTexture() {
    if (frameskip_active && FrameskipTargetsRepeat() && frame_draws_skipped) {
        ++frameskip_dropped_draws;
        return;
    }

    SCOPE_EXIT {
        gpu.TickWork();
    };
    FlushWork();

    std::scoped_lock l{texture_cache.mutex};
    texture_cache.SynchronizeDescriptors(false);
    texture_cache.UpdateRenderTargets(false);

    UpdateDynamicStates();

    const auto& draw_texture_state = maxwell3d->draw_manager.draw_texture_state;
    const auto& sampler = texture_cache.GetSampler(draw_texture_state.src_sampler, false);
    const auto& texture = texture_cache.GetImageView(draw_texture_state.src_texture);
    const auto* framebuffer = texture_cache.GetFramebuffer();

    VkImageView src_view = texture.Handle(Shader::TextureType::Color2D);
    if (!src_view) {
        src_view = texture.RenderTarget();
    }
    if (!framebuffer || !sampler || sampler->Handle() == VK_NULL_HANDLE ||
        !texture.ImageHandle() || !src_view) {
        return;
    }

    const bool src_rescaling = texture.IsRescaled();
    const bool dst_rescaling = framebuffer->IsRescaled();

    const auto ScaleSrc = [&](auto dim_f) -> s32 {
        auto dim = static_cast<s32>(dim_f);
        return src_rescaling ? Settings::values.resolution_info.ScaleUp(dim) : dim;
    };

    const auto ScaleDst = [&](auto dim_f) -> s32 {
        auto dim = static_cast<s32>(dim_f);
        return dst_rescaling ? Settings::values.resolution_info.ScaleUp(dim) : dim;
    };

    if (draw_texture_state.dst_x0 == draw_texture_state.dst_x1 ||
        draw_texture_state.dst_y0 == draw_texture_state.dst_y1 ||
        draw_texture_state.src_x0 == draw_texture_state.src_x1 ||
        draw_texture_state.src_y0 == draw_texture_state.src_y1) {
        return;
    }

    query_cache.NotifySegment(true);
    query_cache.CounterEnable(VideoCommon::QueryType::ZPassPixelCount64, maxwell3d->regs.zpass_pixel_count_enable);

    Region2D dst_region = {Offset2D{.x = ScaleDst(draw_texture_state.dst_x0),
                                    .y = ScaleDst(draw_texture_state.dst_y0)},
                           Offset2D{.x = ScaleDst(draw_texture_state.dst_x1),
                                    .y = ScaleDst(draw_texture_state.dst_y1)}};
    Region2D src_region = {Offset2D{.x = ScaleSrc(draw_texture_state.src_x0),
                                    .y = ScaleSrc(draw_texture_state.src_y0)},
                           Offset2D{.x = ScaleSrc(draw_texture_state.src_x1),
                                    .y = ScaleSrc(draw_texture_state.src_y1)}};
    Extent3D src_size = {static_cast<u32>(ScaleSrc(texture.size.width)),
                         static_cast<u32>(ScaleSrc(texture.size.height)), texture.size.depth};
    // DrawTexture rectangles go through the fragment pipeline, scissor included.
    std::optional<VkRect2D> scissor;
    if (maxwell3d->regs.scissor_test[0].enable) {
        u32 up_scale = 1;
        u32 down_shift = 0;
        if (dst_rescaling) {
            up_scale = Settings::values.resolution_info.up_scale;
            down_shift = Settings::values.resolution_info.down_shift;
        }
        scissor = GetScissorState(maxwell3d->regs, 0, up_scale, down_shift,
                                  UnscaledFramebufferHeight(framebuffer, dst_rescaling));
    }

    // Drawing a texture 1:1 onto itself without blending changes nothing on hardware, but samples
    // the active render target (undefined in Vulkan, corrupts tiled GPUs).
    const auto& fb_images = framebuffer->Images();
    const bool src_is_target =
        std::find(fb_images.begin(), fb_images.begin() + framebuffer->NumImages(),
                  texture.ImageHandle()) != fb_images.begin() + framebuffer->NumImages();
    if (src_is_target && src_rescaling == dst_rescaling &&
        src_region.start.x == dst_region.start.x && src_region.start.y == dst_region.start.y &&
        src_region.end.x == dst_region.end.x && src_region.end.y == dst_region.end.y &&
        maxwell3d->regs.blend.enable[0] == 0) {
        return;
    }

    blit_image.BlitColor(framebuffer, src_view, texture.ImageHandle(), sampler->Handle(),
                         dst_region, src_region, src_size, scissor,
                         SubresourceRangeFromView(texture));
}

void RasterizerVulkan::Clear(u32 layer_count) {
    VideoCommon::Nx2Profile::Scope clear_scope{VideoCommon::Nx2Profile::Zone::Clear};
    if (frameskip_active && FrameskipTargetsRepeat() && frame_clears_skipped) {
        return;
    }
    if (!maxwell3d->ShouldExecute()) {
        return;
    }
    FlushWork();
    if (gpu_memory->HasPendingInvalidations()) [[unlikely]] {
        gpu_memory->FlushCaching();
    }

    auto& regs = maxwell3d->regs;

    const bool use_color = regs.clear_surface.R || regs.clear_surface.G || regs.clear_surface.B ||
                           regs.clear_surface.A;
    const bool use_depth = regs.clear_surface.Z;
    const bool use_stencil = regs.clear_surface.S;
    if (!use_color && !use_depth && !use_stencil) {
        return;
    }

    std::scoped_lock lock{texture_cache.mutex};
    texture_cache.UpdateRenderTargets(true, layer_count);
    const Framebuffer* const framebuffer = texture_cache.GetFramebuffer();
    if (!framebuffer) {
        return;
    }
    const VkExtent2D render_area = framebuffer->RenderArea();

    u32 up_scale = 1;
    u32 down_shift = 0;
    if (framebuffer->IsRescaled()) {
        up_scale = Settings::values.resolution_info.up_scale;
        down_shift = Settings::values.resolution_info.down_shift;
    }

    VkRect2D default_scissor{};
    default_scissor.offset.x = 0;
    default_scissor.offset.y = 0;
    default_scissor.extent.width = (std::numeric_limits<s32>::max)();
    default_scissor.extent.height = (std::numeric_limits<s32>::max)();

    const bool is_switch2 = Settings::IsCurrentProgramSwitch2();
    const u32 effective_layer_count = is_switch2 ? layer_count : (std::max)(1u, layer_count);
    const u32 fb_layers = (std::max)(1u, framebuffer->Layers());
    const auto clear_layers =
        GetFramebufferClearLayers(regs.clear_surface.layer, effective_layer_count, fb_layers);
    if (is_switch2 && clear_layers.count == 0) {
        return;
    }
    const u32 requested_layer = regs.clear_surface.layer;
    const u32 clear_base_layer =
        clear_layers.count != 0 ? requested_layer
                                : (requested_layer < fb_layers ? requested_layer : 0u);
    const u32 clear_layer_count =
        clear_layers.count != 0
            ? clear_layers.count
            : (std::min)(effective_layer_count, fb_layers - clear_base_layer);
    VkClearRect clear_rect{
        .rect = regs.clear_control.use_scissor
                    ? GetScissorState(regs, 0, up_scale, down_shift,
                                      UnscaledFramebufferHeight(framebuffer, framebuffer->IsRescaled()))
                    : default_scissor,
        .baseArrayLayer = clear_base_layer,
        .layerCount = clear_layer_count,
    };
    const auto clamp_rect_to_render_area = [render_area](VkRect2D& rect) -> bool {
        const auto clamp_axis = [](s32& offset, u32& extent, u32 limit) {
            auto clamp_offset = [&offset, limit]() {
                if (limit == 0) {
                    offset = 0;
                    return;
                }
                offset = std::clamp(offset, 0, static_cast<s32>(limit));
            };

            if (extent == 0) {
                clamp_offset();
                return;
            }
            if (offset < 0) {
                const u32 shrink = (std::min)(extent, static_cast<u32>(-offset));
                extent -= shrink;
                offset = 0;
            }
            if (limit == 0) {
                extent = 0;
                offset = 0;
                return;
            }
            if (offset >= s32(limit)) {
                offset = s32(limit);
                extent = 0;
                return;
            }
            const u64 end_coord = u64(offset) + extent;
            if (end_coord > limit) {
                extent = limit - u32(offset);
            }
        };

        clamp_axis(rect.offset.x, rect.extent.width, render_area.width);
        clamp_axis(rect.offset.y, rect.extent.height, render_area.height);
        return rect.extent.width != 0 && rect.extent.height != 0;
    };
    if (!clamp_rect_to_render_area(clear_rect.rect)) {
        return;
    }

    constexpr bool ENABLE_DEFERRED_CLEAR = true;
    const bool is_adreno_proprietary = device.IsQualcomm() && !device.IsTurnip();
    const bool color_full_channels = regs.clear_surface.R && regs.clear_surface.G &&
                                     regs.clear_surface.B && regs.clear_surface.A;
    const bool stencil_partial = use_stencil && framebuffer->HasAspectStencilBit() &&
                                 regs.stencil_front_mask != 0xFF && regs.stencil_front_mask != 0;
    const bool ds_used = use_depth || use_stencil;
    const bool ds_deferrable =
        !ds_used || ((!framebuffer->HasAspectDepthBit() || use_depth) &&
                     (!framebuffer->HasAspectStencilBit() || use_stencil) && !stencil_partial);
    const bool layer_covers_clear =
        is_switch2 ? clear_layers.covers_all_layers : (regs.clear_surface.layer == 0);
    const bool scissor_covers_render_area =
        !regs.clear_control.use_scissor ||
        (clear_rect.rect.offset.x == 0 && clear_rect.rect.offset.y == 0 &&
         clear_rect.rect.extent.width == render_area.width &&
         clear_rect.rect.extent.height == render_area.height);
    const bool can_defer_clear = ENABLE_DEFERRED_CLEAR && !is_adreno_proprietary &&
                                 regs.render_enable.mode == Maxwell::RenderEnable::Mode::True &&
                                 scissor_covers_render_area &&
                                 layer_covers_clear &&
                                 !scheduler.IsRenderPassActive() &&
                                 (!use_color || color_full_channels) && ds_deferrable;
    if (!can_defer_clear) {
        scheduler.RequestRenderpass(framebuffer);
        query_cache.NotifySegment(true);
        query_cache.CounterEnable(VideoCommon::QueryType::ZPassPixelCount64, maxwell3d->regs.zpass_pixel_count_enable);
    }

    const u32 color_attachment = regs.clear_surface.RT;
    if (use_color && framebuffer->HasAspectColorBit(color_attachment)) {
        const auto format = VideoCore::Surface::PixelFormatFromRenderTargetFormat(regs.rt[color_attachment].format);
        bool is_integer = IsPixelFormatInteger(format);
        bool is_signed = IsPixelFormatSignedInteger(format);
        size_t int_size = PixelComponentSizeBitsInteger(format);
        VkClearValue clear_value{};
        if (!is_integer) {
            std::memcpy(clear_value.color.float32, regs.clear_color.data(), regs.clear_color.size() * sizeof(f32));
        } else if (!is_signed) {
            for (size_t i = 0; i < 4; i++)
                clear_value.color.uint32[i] = u32(f32(u64(int_size) << 1U) * regs.clear_color[i]);
        } else {
            for (size_t i = 0; i < 4; i++)
                clear_value.color.int32[i] = s32(f32(s64(int_size - 1) << 1) * (regs.clear_color[i] - 0.5f));
        }

        if (color_full_channels) {
            if (can_defer_clear) {
                scheduler.DeferColorClear(framebuffer, color_attachment, clear_value);
            } else if (is_adreno_proprietary) {
                u8 color_mask = 0xF;
                Region2D dst_region = {
                    Offset2D{.x = clear_rect.rect.offset.x, .y = clear_rect.rect.offset.y},
                    Offset2D{.x = clear_rect.rect.offset.x + s32(clear_rect.rect.extent.width),
                             .y = clear_rect.rect.offset.y + s32(clear_rect.rect.extent.height)}};
                UpdateViewportsState(regs);
                blit_image.ClearColor(framebuffer, color_mask, regs.clear_color, dst_region);
            } else {
                scheduler.Record([color_attachment, clear_value, clear_rect](vk::CommandBuffer cmdbuf) {
                    const VkClearAttachment attachment{
                        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                        .colorAttachment = color_attachment,
                        .clearValue = clear_value,
                    };
                    cmdbuf.ClearAttachments(attachment, clear_rect);
                });
            }
        } else {
            u8 color_mask = u8(regs.clear_surface.R | regs.clear_surface.G << 1 | regs.clear_surface.B << 2 | regs.clear_surface.A << 3);
            Region2D dst_region = {
                Offset2D{.x = clear_rect.rect.offset.x, .y = clear_rect.rect.offset.y},
                Offset2D{.x = clear_rect.rect.offset.x + s32(clear_rect.rect.extent.width),
                         .y = clear_rect.rect.offset.y + s32(clear_rect.rect.extent.height)}};
            UpdateViewportsState(regs);
            blit_image.ClearColor(framebuffer, color_mask, regs.clear_color, dst_region);
        }
    }

    if (!use_depth && !use_stencil) {
        return;
    }
    VkImageAspectFlags aspect_flags = 0;
    if (use_depth && framebuffer->HasAspectDepthBit()) {
        aspect_flags |= VK_IMAGE_ASPECT_DEPTH_BIT;
    }
    if (use_stencil && framebuffer->HasAspectStencilBit()) {
        aspect_flags |= VK_IMAGE_ASPECT_STENCIL_BIT;
    }
    if (aspect_flags == 0) {
        return;
    }

    if (use_stencil && framebuffer->HasAspectStencilBit() && regs.stencil_front_mask != 0xFF &&
        regs.stencil_front_mask != 0) {
        Region2D dst_region = {
            Offset2D{.x = clear_rect.rect.offset.x, .y = clear_rect.rect.offset.y},
            Offset2D{.x = clear_rect.rect.offset.x + s32(clear_rect.rect.extent.width),
                     .y = clear_rect.rect.offset.y + s32(clear_rect.rect.extent.height)}};
        UpdateViewportsState(regs);
        blit_image.ClearDepthStencil(framebuffer, use_depth, regs.clear_depth,
                                     u8(regs.stencil_front_mask), regs.clear_stencil,
                                     regs.stencil_front_func_mask, dst_region);
    } else if (can_defer_clear) {
        VkClearValue ds_value{};
        ds_value.depthStencil.depth = regs.clear_depth;
        ds_value.depthStencil.stencil = regs.clear_stencil;
        scheduler.DeferDepthStencilClear(framebuffer, ds_value);
    } else if (is_adreno_proprietary) {
        Region2D dst_region = {
            Offset2D{.x = clear_rect.rect.offset.x, .y = clear_rect.rect.offset.y},
            Offset2D{.x = clear_rect.rect.offset.x + s32(clear_rect.rect.extent.width),
                     .y = clear_rect.rect.offset.y + s32(clear_rect.rect.extent.height)}};
        UpdateViewportsState(regs);
        blit_image.ClearDepthStencil(framebuffer, use_depth, regs.clear_depth,
                                     u8(regs.stencil_front_mask), regs.clear_stencil,
                                     regs.stencil_front_func_mask, dst_region);
    } else {
        scheduler.Record([clear_depth = regs.clear_depth, clear_stencil = regs.clear_stencil,
                          clear_rect, aspect_flags](vk::CommandBuffer cmdbuf) {
            VkClearAttachment attachment;
            attachment.aspectMask = aspect_flags;
            attachment.colorAttachment = 0;
            attachment.clearValue.depthStencil.depth = clear_depth;
            attachment.clearValue.depthStencil.stencil = clear_stencil;
            cmdbuf.ClearAttachments(attachment, clear_rect);
        });
    }
}

void RasterizerVulkan::DispatchCompute() {
    VideoCommon::Nx2Profile::Scope compute_scope{VideoCommon::Nx2Profile::Zone::Compute};
    FlushWork();
    if (gpu_memory->HasPendingInvalidations()) [[unlikely]] {
        gpu_memory->FlushCaching();
    }

    u64 native_key{};
    ComputePipeline* const pipeline{pipeline_cache.CurrentComputePipeline(native_key)};
    if (!pipeline) {
        if (kepler_compute->IsNativeMode()) throw Shader::RuntimeError("Native compute pipeline unavailable");
        return;
    }
    if (!kepler_compute->IsNativeMode() && !pipeline_cache.WaitComputePipelineBuilt(*pipeline)) {
        return;
    }
    std::scoped_lock lock{texture_cache.mutex, buffer_cache.mutex};
    // Command list pages the dispatch writes are copied for the split's front right after it.
    const bool nx2_active = VideoCore::Nx2IsActive();
    if (nx2_active) {
        buffer_cache.Nx2CollectListCopies(true);
    }
    SCOPE_EXIT {
        if (nx2_active) {
            buffer_cache.Nx2CollectListCopies(false);
        }
    };
    switch (pipeline->Configure(*kepler_compute, *gpu_memory, scheduler, buffer_cache,
                                texture_cache, pipeline_cache)) {
    case ComputePipeline::ConfigureResult::Ready:
        break;
    case ComputePipeline::ConfigureResult::Failed:
        if (kepler_compute->IsNativeMode()) throw Shader::RuntimeError("Native compute resources unavailable");
        return;
    case ComputePipeline::ConfigureResult::Skipped:
        return;
    }

    const auto& qmd{kepler_compute->launch_description};
    const auto publish_collision_map = [&] {
        if (native_key != 0x6e0ae200ee9aa220ULL ||
            (qmd.const_buffer_enable_mask & 1) == 0) {
            return;
        }
        const auto& constants = qmd.const_buffer_config[0];
        if (constants.size < 0x3c) {
            return;
        }
        // WaterSurfaceCollisionHeightMap exposes its output handle in CB0.
        const u32 handle = gpu_memory->Read<u32>(constants.Address() + 0x38);
        const u32 index = Tegra::Texture::TexturePair(handle, qmd.linked_tsc != 0).first;
        texture_cache.PublishComputeCollisionImage(index);
    };
    auto indirect_address = kepler_compute->GetIndirectComputeAddress();
    if (indirect_address) {
        // DispatchIndirect with memory synchronization for Zelda TotK grass and shadows
        static constexpr auto sync_info = VideoCommon::ObtainBufferSynchronize::FullSynchronize;
        const auto post_op = VideoCommon::ObtainBufferOperation::DiscardWrite;
        const auto [buffer, offset] =
            buffer_cache.ObtainBuffer(*indirect_address, 12, sync_info, post_op);
        if (!buffer) {
            return;
        }
        scheduler.RequestOutsideRenderPassOperationContext();
        static constexpr VkMemoryBarrier INDIRECT_READ_BARRIER{
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT,
        };
        scheduler.Record([](vk::CommandBuffer cmdbuf) {
            cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER,
                                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
                                   0, INDIRECT_READ_BARRIER);
        });
        scheduler.Record([pipeline, indirect_buffer = buffer->Handle(),
                          indirect_offset = offset](vk::CommandBuffer cmdbuf) {
            if (!pipeline->IsBound()) {
                return;
            }
            cmdbuf.DispatchIndirect(indirect_buffer, indirect_offset);
        });
        if (nx2_active) {
            SubmitNx2ListCopies();
        }
        publish_collision_map();
        static constexpr VkMemoryBarrier POST_COMPUTE_BARRIER{
            VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT,
            VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT |
                VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_INDEX_READ_BIT |
                VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT |
                VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
        scheduler.Record([](vk::CommandBuffer cmdbuf) {
            cmdbuf.PipelineBarrier(
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT |
                    VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT,
                0, POST_COMPUTE_BARRIER);
        });
        return;
    }
    const std::array<u32, 3> dim{qmd.grid_dim_x, qmd.grid_dim_y, qmd.grid_dim_z};
    const std::array<u32, 3> max_dim{device.GetMaxComputeWorkGroupCount()};
    if (dim[0] > max_dim[0] || dim[1] > max_dim[1] || dim[2] > max_dim[2]) {
        return;
    }
    scheduler.RequestOutsideRenderPassOperationContext();
    static constexpr VkMemoryBarrier READ_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT,
    };
    scheduler.Record([](vk::CommandBuffer cmdbuf) { cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                               0, READ_BARRIER); });
    scheduler.Record([pipeline, dim](vk::CommandBuffer cmdbuf) {
        if (!pipeline->IsBound()) {
            return;
        }
        cmdbuf.Dispatch(dim[0], dim[1], dim[2]);
    });
    if (nx2_active) {
        SubmitNx2ListCopies();
    }
    publish_collision_map();
    static constexpr VkMemoryBarrier DIRECT_POST_COMPUTE_BARRIER{
        VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT,
        VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
            VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT |
            VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_INDEX_READ_BIT |
            VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT |
            VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
    scheduler.Record([](vk::CommandBuffer cmdbuf) {
        cmdbuf.PipelineBarrier(
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT |
                VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT,
            0, DIRECT_POST_COMPUTE_BARRIER);
    });

#if STORM_ENABLE_GPU_CALL_LOGGING
    // Log compute dispatch (compiled only in Debug / STORM_ENABLE_GPU_CALL_LOGGING builds)
    if (log_vulkan_calls_active) [[unlikely]] {
        const std::string params = fmt::format("groupCountX={}, groupCountY={}, groupCountZ={}",
            dim[0], dim[1], dim[2]);
        GPU::Logging::GPULogger::GetInstance().LogVulkanCall(
            "vkCmdDispatch", params, VK_SUCCESS);
    }
#endif
}

void RasterizerVulkan::ResetCounter(VideoCommon::QueryType type) {
    switch (type) {
    case VideoCommon::QueryType::ZPassPixelCount64:
    case VideoCommon::QueryType::StreamingByteCount:
    case VideoCommon::QueryType::StreamingPrimitivesSucceeded:
    case VideoCommon::QueryType::VtgPrimitivesOut:
        query_cache.CounterReset(type);
        return;
    default:
        LOG_DEBUG(Render_Vulkan, "Unimplemented counter reset={}", type);
        return;
    }
}

void RasterizerVulkan::Query(GPUVAddr gpu_addr, VideoCommon::QueryType type,
                             VideoCommon::QueryPropertiesFlags flags, u32 payload, u32 subreport) {
    query_cache.CounterReport(gpu_addr, type, flags, payload, subreport);
}

void RasterizerVulkan::BindGraphicsUniformBuffer(size_t stage, u32 index, GPUVAddr gpu_addr,
                                                 u32 size) {
    buffer_cache.BindGraphicsUniformBuffer(stage, index, gpu_addr, size);
}

void Vulkan::RasterizerVulkan::DisableGraphicsUniformBuffer(size_t stage, u32 index) {
    buffer_cache.DisableGraphicsUniformBuffer(stage, index);
}

void RasterizerVulkan::FlushAll() {}

void RasterizerVulkan::SubmitNx2ListCopies() {
    if (!VideoCore::Nx2IsActive() || !Tegra::g_nx2_has_command_list_pages.load(std::memory_order_relaxed)) {
        return;
    }
    if (buffer_cache.Nx2CopyListPages(scheduler.CurrentTick())) {
        scheduler.Flush();
    }
}

VideoCore::RasterizerInterface::GpuWrittenList RasterizerVulkan::ReadGpuWrittenCommandList(
    DAddr addr, std::span<u8> out) {
    // No cache lock: the front only reads the copies, under their own lock.
    switch (buffer_cache.Nx2ReadListCopy(addr, out)) {
    case BufferCache::Nx2ListRead::Copied:
        return GpuWrittenList::Copied;
    case BufferCache::Nx2ListRead::Synced:
        return GpuWrittenList::Synced;
    default:
        return GpuWrittenList::Unknown;
    }
}

void RasterizerVulkan::NoteGpuWrittenCommandListSynced(DAddr page) {
    buffer_cache.Nx2NoteListSynced(page);
}

void RasterizerVulkan::FlushAndSnapshotForSaveState(
    std::vector<std::pair<DAddr, std::size_t>>& out_surface_ranges) {
    WaitIdleForLoadState();
    {
        std::scoped_lock lock{buffer_cache.mutex};
        buffer_cache.DownloadAllGpuModified();
    }
    {
        std::scoped_lock lock{texture_cache.mutex};
        texture_cache.SnapshotGpuSurfaces(out_surface_ranges);
    }
    scheduler.Finish();
}

void RasterizerVulkan::WaitIdleForLoadState() {
    draw_counter = 0;
    scheduler.Finish();
    std::mutex wait_mutex;
    std::condition_variable wait_cv;
    bool wait_done = false;
    fence_manager.SyncOperation([&]() {
        std::scoped_lock lk(wait_mutex);
        wait_done = true;
        wait_cv.notify_all();
    });
    fence_manager.SignalReference();
    scheduler.Finish();
    std::unique_lock lk(wait_mutex);
    wait_cv.wait(lk, [&]() { return wait_done; });
}

void RasterizerVulkan::InvalidateForLoadState(
    std::span<const std::pair<DAddr, std::size_t>> sequences) {
    draw_counter = 0;
    scheduler.Finish();
    {
        std::scoped_lock lock{texture_cache.mutex};
        texture_cache.InvalidateForLoadState(sequences);
        texture_cache.DiscardGpuModifiedImages();
    }
    {
        std::scoped_lock lock{buffer_cache.mutex};
        buffer_cache.InvalidateForLoadState(sequences);
    }
    for (const auto& [addr, size] : sequences) {
        if (addr == 0 || size == 0) {
            continue;
        }
        query_cache.InvalidateRegion(addr, size);
        pipeline_cache.InvalidateRegion(addr, size);
    }
    state_tracker.InvalidateCommandBufferState();
}

void RasterizerVulkan::FlushRegion(DAddr addr, u64 size, VideoCommon::CacheType which) {
    if (addr == 0 || size == 0) {
        return;
    }
    if (True(which & VideoCommon::CacheType::TextureCache)) {
        std::scoped_lock lock{texture_cache.mutex};
        texture_cache.DownloadMemory(addr, size);
    }
    if ((True(which & VideoCommon::CacheType::BufferCache))) {
        std::scoped_lock lock{buffer_cache.mutex};
        buffer_cache.DownloadMemory(addr, size);
    }
    if ((True(which & VideoCommon::CacheType::QueryCache))) {
        query_cache.FlushRegion(addr, size);
    }
}

bool RasterizerVulkan::MustFlushRegion(DAddr addr, u64 size, VideoCommon::CacheType which) {
    if (True(which & VideoCommon::CacheType::QueryCache) && query_cache.IsRegionGpuModified(addr, size)) {
        return true;
    }
    const bool force_flush_region = Common::Compat::HasQuirk(current_title_id, Common::Compat::Quirk::ForceFlushRegion);
    if (VideoCore::Nx2IsActive() && !force_flush_region && !Tegra::Nx2MayBeGpuWritten(addr, size)) {
        return false;
    }
    if ((True(which & VideoCommon::CacheType::BufferCache))) {
        std::scoped_lock lock{buffer_cache.mutex};
        if (buffer_cache.IsRegionGpuModified(addr, size)) {
            return true;
        }
    }
    if (!Settings::IsGPULevelNormal() && !Settings::IsGPULevelHigh() &&
        !Settings::IsGPULevelExtreme() && !Settings::values.use_reactive_flushing.GetValue() &&
        !force_flush_region) {
        return false;
    }
    if (True(which & VideoCommon::CacheType::TextureCache)) {
        std::scoped_lock lock{texture_cache.mutex};
        return texture_cache.IsRegionGpuModified(addr, size);
    }
    return false;
}

VideoCore::RasterizerDownloadArea RasterizerVulkan::GetFlushArea(DAddr addr, u64 size) {
    {
        std::scoped_lock lock{texture_cache.mutex};
        auto area = texture_cache.GetFlushArea(addr, size);
        if (area) {
            return *area;
        }
    }
    VideoCore::RasterizerDownloadArea new_area{
        .start_address = Common::AlignDown(addr, Core::DEVICE_PAGESIZE),
        .end_address = Common::AlignUp(addr + size, Core::DEVICE_PAGESIZE),
        .preemtive = true,
    };
    return new_area;
}

void RasterizerVulkan::InvalidateRegion(DAddr addr, u64 size, VideoCommon::CacheType which) {
    if (addr == 0 || size == 0) {
        return;
    }
    if (True(which & VideoCommon::CacheType::TextureCache)) {
        std::scoped_lock lock{texture_cache.mutex};
        texture_cache.WriteMemory(addr, size);
    }
    if ((True(which & VideoCommon::CacheType::BufferCache))) {
        std::scoped_lock lock{buffer_cache.mutex};
        buffer_cache.WriteMemory(addr, size);
    }
    if ((True(which & VideoCommon::CacheType::QueryCache))) {
        query_cache.InvalidateRegion(addr, size);
    }
    if ((True(which & VideoCommon::CacheType::ShaderCache))) {
        pipeline_cache.InvalidateRegion(addr, size);
    }
}

void RasterizerVulkan::InnerInvalidation(std::span<const std::pair<DAddr, std::size_t>> sequences) {
    {
        std::scoped_lock lock{texture_cache.mutex};
        for (const auto& [addr, size] : sequences) {
            texture_cache.WriteMemory(addr, size);
        }
    }
    {
        std::scoped_lock lock{buffer_cache.mutex};
        for (const auto& [addr, size] : sequences) {
            buffer_cache.WriteMemory(addr, size);
        }
    }
    {
        for (const auto& [addr, size] : sequences) {
            query_cache.InvalidateRegion(addr, size);
            pipeline_cache.InvalidateRegion(addr, size);
        }
    }
}

bool RasterizerVulkan::OnCPUWrite(DAddr addr, u64 size) {
    DEBUG_ASSERT(addr != 0 || size != 0);
    {
        std::scoped_lock lock{buffer_cache.mutex};
        if (buffer_cache.OnCPUWrite(addr, size)) {
            return true;
        }
    }
    {
        std::scoped_lock lock{texture_cache.mutex};
        texture_cache.WriteMemory(addr, size);
    }
    pipeline_cache.InvalidateRegion(addr, size);
    return false;
}

void RasterizerVulkan::OnCacheInvalidation(DAddr addr, u64 size) {
    if (addr == 0 || size == 0) {
        return;
    }

    {
        std::scoped_lock lock{texture_cache.mutex};
        texture_cache.WriteMemory(addr, size);
    }
    {
        std::scoped_lock lock{buffer_cache.mutex};
        buffer_cache.WriteMemory(addr, size);
    }
    pipeline_cache.InvalidateRegion(addr, size);
}

bool RasterizerVulkan::TryCacheInvalidation(DAddr addr, u64 size) {
    if (addr == 0 || size == 0) return true;
    {
        std::scoped_lock lock{buffer_cache.mutex, texture_cache.mutex};
        const DAddr page_begin = Common::AlignDown(addr, Core::DEVICE_PAGESIZE);
        const DAddr page_end = Common::AlignUp(addr + size, Core::DEVICE_PAGESIZE);
        if (buffer_cache.IsRegionGpuModified(page_begin, page_end - page_begin)) return false;
        if (texture_cache.IsRegionGpuModified(addr, size)) return false;
        texture_cache.WriteMemory(addr, size);
        buffer_cache.WriteMemory(addr, size);
    }
    pipeline_cache.InvalidateRegion(addr, size);
    return true;
}

void RasterizerVulkan::InvalidateGPUCache() {
    gpu.InvalidateGPUCache();
}

void RasterizerVulkan::UnmapMemory(DAddr addr, u64 size) {
    {
        std::scoped_lock lock{texture_cache.mutex};
        texture_cache.UnmapMemory(addr, size);
    }
    {
        std::scoped_lock lock{buffer_cache.mutex};
        buffer_cache.WriteMemory(addr, size);
    }
    pipeline_cache.OnCacheInvalidation(addr, size);
}

void RasterizerVulkan::ModifyGPUMemory(size_t as_id, GPUVAddr addr, u64 size) {
    {
        std::scoped_lock lock{texture_cache.mutex};
        texture_cache.UnmapGPUMemory(as_id, addr, size);
    }
}

void RasterizerVulkan::SignalFence(std::function<void()>&& func) {
    fence_manager.SignalFence(std::move(func));
}

void RasterizerVulkan::SyncOperation(std::function<void()>&& func) {
    fence_manager.SyncOperation(std::move(func));
}

void RasterizerVulkan::SignalSyncPoint(u32 value) {
    fence_manager.SignalSyncPoint(value);
}

void RasterizerVulkan::SignalReference() {
    fence_manager.SignalReference();
}

void RasterizerVulkan::ReleaseFences(bool force) {
    fence_manager.WaitPendingFences(force);
}

void RasterizerVulkan::FlushAndInvalidateRegion(DAddr addr, u64 size,
                                                VideoCommon::CacheType which) {
    const bool force_flush_region = Common::Compat::HasQuirk(
        current_title_id, Common::Compat::Quirk::ForceFlushRegion);
    if (Settings::IsGPULevelNormal() || Settings::IsGPULevelHigh() ||
        Settings::IsGPULevelExtreme() || Settings::values.use_reactive_flushing.GetValue() ||
        force_flush_region) {
        FlushRegion(addr, size, which);
    }
    InvalidateRegion(addr, size, which);
}

void RasterizerVulkan::WaitForIdle() {
    query_cache.NotifyWFI();

    // Everything but wait pixel operations. This intentionally includes FRAGMENT_SHADER_BIT because
    // fragment shaders can still write storage buffers.
    VkPipelineStageFlags flags =
        VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_INPUT_BIT |
        VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_TESSELLATION_CONTROL_SHADER_BIT |
        VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT |
        VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
    if (device.IsExtTransformFeedbackSupported()) {
        flags |= VK_PIPELINE_STAGE_TRANSFORM_FEEDBACK_BIT_EXT;
    }

    scheduler.RequestOutsideRenderPassOperationContext();
    const auto driver_id = device.GetDriverID();
    const bool use_safe_mobile_wfi =
        device.IsMali() ||
        driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY ||
        driver_id == VK_DRIVER_ID_ARM_PROPRIETARY ||
        driver_id == VK_DRIVER_ID_MESA_TURNIP;
    scheduler.Record([event = *wfi_event, flags, use_safe_mobile_wfi](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetEvent(event, flags);
        if (use_safe_mobile_wfi) {
            // Avoid Adreno/Turnip/Mali self-event full-stage queue hang on level/map transitions.
            cmdbuf.WaitEvents(event, flags, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, {}, {}, {});
        } else {
            static constexpr VkMemoryBarrier wfi_barrier{
                .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
            };
            cmdbuf.WaitEvents(event, flags, flags, wfi_barrier, {}, {});
        }
    });
    fence_manager.SignalOrdering();
}

void RasterizerVulkan::FragmentBarrier() {
    // We already put barriers when a render pass finishes
    scheduler.RequestOutsideRenderPassOperationContext();
}

void RasterizerVulkan::TiledCacheBarrier() {
    // TODO: Implementing tiled barriers requires rewriting a good chunk of the Vulkan backend
}

void RasterizerVulkan::FlushCommands() {
    if (draw_counter == 0) {
        return;
    }
    draw_counter = 0;
    scheduler.Flush();
}

bool RasterizerVulkan::ApplyPendingResolutionChange() {
    if (!Settings::ConsumeResolutionUpdate()) {
        return false;
    }
    Settings::ResolutionScalingInfo target_info{};
    Settings::TranslateResolutionInfo(Settings::values.resolution_setup.GetValue(), target_info);
    if (active_res_up_scale != 0 &&
        target_info.up_scale == active_res_up_scale &&
        target_info.down_shift == active_res_down_shift) {
        return false;
    }
    // Drain all prior command buffers and deferred clears BEFORE mutating global resolution_info,
    // rescaling TextureCache images, and tearing down compiled pipelines.
    scheduler.Finish();
    Settings::UpdateRescalingInfo();
    active_res_up_scale = Settings::values.resolution_info.up_scale;
    active_res_down_shift = Settings::values.resolution_info.down_shift;
    {
        std::scoped_lock lock{texture_cache.mutex};
        texture_cache.HandleLiveResolutionChange();
    }
    pipeline_cache.HandleLiveResolutionChange();
    return true;
}

void RasterizerVulkan::TickFrame() {
    const auto tick_now = std::chrono::steady_clock::now();
    if (has_tick_frame_time) {
        const double dt_ms =
            std::chrono::duration<double, std::milli>(tick_now - last_tick_frame_time).count();
        pipeline_cache.NotifyFrameTimeMs(dt_ms);
    }
    last_tick_frame_time = tick_now;
    has_tick_frame_time = true;
    ApplyPendingResolutionChange();
    RefreshOotNetworkBypass();
#if STORM_ENABLE_GPU_CALL_LOGGING
    RefreshGpuCallLoggingFlag();
#endif
    pipeline_cache.ResetNativeWaitBudget();
    ++frameskip_frame_counter;
    u32 frameskip_interval = (std::min<u32>)(Settings::PerTitleEnv("EDEN_NX2_FRAMESKIP"), 4U);
    if (frameskip_interval == 0) {
        frameskip_interval =
            static_cast<u32>(std::clamp(Settings::values.frame_skip.GetValue(), 0, 3)) + 1U;
    }
    if (frameskip_interval != std::exchange(frameskip_logged_interval, frameskip_interval)) {
        LOG_WARNING(Render_Vulkan, "Frameskip: drawing one frame in {}",
                    (std::max<u32>)(frameskip_interval, 1U));
    }
    static const auto frameskip_parts = [] {
        const char* value = std::getenv("EDEN_NX2_FRAMESKIP_PARTS");
        const std::string_view parts = value != nullptr ? value : "draws,clears,present";
        const std::array<bool, 3> skipped{parts.find("draws") != std::string_view::npos,
                                          parts.find("clears") != std::string_view::npos,
                                          parts.find("present") != std::string_view::npos};
        if (value != nullptr) {
            LOG_WARNING(Render_Vulkan, "Frameskip parts: draws {} clears {} present {}", skipped[0],
                        skipped[1], skipped[2]);
        }
        return skipped;
    }();
    const u32 frameskip_auto_fps = Settings::PerTitleEnv("EDEN_NX2_FRAMESKIP_AUTO");
    const auto frame_time = tick_now - std::exchange(frameskip_last_tick, tick_now);
    bool dropped = false;
    if (frameskip_interval > 1) {
        dropped = (frameskip_frame_counter % frameskip_interval) != 0;
    } else if (frameskip_auto_fps != 0) {
        const std::chrono::nanoseconds late{1'200'000'000LL / frameskip_auto_fps};
        dropped = !frameskip_previous_dropped && !frameskip_timed_from_dropped &&
                  frame_time > late;
    }
    frameskip_timed_from_dropped = frameskip_previous_dropped;
    frameskip_previous_dropped = dropped;
    frameskip_active = frameskip_interval > 1 || frameskip_auto_fps != 0;
    if (frameskip_active && (frameskip_frame_counter % 600 == 0)) {
        std::erase_if(frameskip_targets, [this](const auto& target) {
            return target.second.frame + 600 < frameskip_frame_counter;
        });
    }
    frameskip_dropped_frames += dropped ? 1 : 0;
    frame_draws_skipped = dropped && frameskip_parts[0];
    frame_clears_skipped = dropped && frameskip_parts[1];
    frame_present_skipped = dropped && frameskip_parts[2];
    if (frameskip_active && (frameskip_frame_counter % 600 == 0)) {
        LOG_INFO(Render_Vulkan, "Frameskip: {} frames and {} draws dropped over the last 600",
                 std::exchange(frameskip_dropped_frames, 0),
                 std::exchange(frameskip_dropped_draws, 0));
    }
    draw_counter = 0;
    guest_descriptor_queue.TickFrame();
    compute_pass_descriptor_queue.TickFrame();
    descriptor_buffer_ring.TickFrame();
    fence_manager.TickFrame();
    staging_pool.TickFrame();
    {
        std::scoped_lock lock{texture_cache.mutex};
        texture_cache.TickFrame();
    }
    {
        std::scoped_lock lock{buffer_cache.mutex};
        buffer_cache.TickFrame();
    }
}

void RasterizerVulkan::SignalShutdownAsync() {
    texture_cache.SignalShutdownAsync();
}

void RasterizerVulkan::CancelPendingAsyncWork() {
    texture_cache.CancelPendingAsyncWork();
}

void RasterizerVulkan::FlushMemoryCaches() {
    const bool can_report = device.CanReportMemoryUsage();
    const u64 before_bytes = can_report ? device.GetDeviceMemoryUsage() : 0ULL;
    // Pause-safe drain: finish in-flight GPU ticks if the device is alive so deferred deletions,
    // SPIR-V/GPL caches, and staging buffers can be reclaimed safely.
    if (!scheduler.IsLost()) {
        scheduler.Finish();
    }
    pipeline_cache.TrimMemory();
    {
        std::scoped_lock lock{texture_cache.mutex};
        texture_cache.ForceFlushMemory();
    }
    {
        std::scoped_lock lock{buffer_cache.mutex};
        buffer_cache.ForceFlushMemory();
    }
    staging_pool.PurgeAllUnusedBuffers();
#if defined(__GLIBC__)
    malloc_trim(0);
#elif defined(__ANDROID__)
#if defined(M_PURGE_ALL)
    if (mallopt(M_PURGE_ALL, 0) == 0) {
        (void)mallopt(M_PURGE, 0);
    }
#elif defined(M_PURGE)
    (void)mallopt(M_PURGE, 0);
#else
    (void)mallopt(-101, 0);
#endif
#endif
    if (can_report) {
        const u64 after_bytes = device.GetDeviceMemoryUsage();
        const u64 freed_bytes = before_bytes > after_bytes ? (before_bytes - after_bytes) : 0ULL;
        LOG_INFO(Render_Vulkan,
                 "FlushMemoryCaches: freed {} MiB VRAM ({} MiB -> {} MiB)",
                 freed_bytes >> 20, before_bytes >> 20, after_bytes >> 20);
    } else {
        LOG_INFO(Render_Vulkan,
                 "FlushMemoryCaches: trimmed pipeline, texture, buffer caches and staging buffers");
    }
}

bool RasterizerVulkan::FrameskipTargetsRepeat() {
    const auto& regs = maxwell3d->regs;
    const auto key = [](u64 address, u32 width, u32 height, u32 format) {
        return address ^ (u64{width} << 40) ^ (u64{height} << 52) ^ (u64{format} << 32);
    };
    bool repeat = true;
    const auto note = [&](u64 target) {
        const auto [it, inserted] = frameskip_targets.try_emplace(
            target, FrameskipTarget{frameskip_frame_counter, false});
        if (!inserted && it->second.frame != frameskip_frame_counter) {
            it->second.drawn_frame_before = it->second.frame + 1 == frameskip_frame_counter;
            it->second.frame = frameskip_frame_counter;
        }
        repeat = repeat && it->second.drawn_frame_before;
    };
    bool any = false;
    for (u32 index = 0; index < regs.rt_control.count && index < Maxwell::NumRenderTargets;
         ++index) {
        const auto& rt = regs.rt[regs.rt_control.Map(index)];
        if (rt.Address() == 0 || rt.format == Tegra::RenderTargetFormat::NONE) {
            continue;
        }
        any = true;
        note(key(rt.Address(), rt.width, rt.height, static_cast<u32>(rt.format)));
    }
    if (regs.zeta_enable && regs.zeta.Address() != 0) {
        any = true;
        note(key(regs.zeta.Address(), regs.zeta_size.width, regs.zeta_size.height,
                 0x8000'0000U | static_cast<u32>(regs.zeta.format)));
    }
    return any && repeat;
}

bool RasterizerVulkan::AccelerateConditionalRendering() {
    gpu_memory->FlushCaching();
    const bool accelerated = query_cache.AccelerateHostConditionalRendering();
    static const bool fe_cull_diag = Settings::GetDebugOverride("EDEN_FE_CULL_DIAG") != nullptr;
    if (fe_cull_diag) [[unlikely]] {
        static u32 diag_hits = 0;
        if (diag_hits < 32) {
            ++diag_hits;
            const auto& regs = maxwell3d->regs;
            LOG_WARNING(HW_GPU,
                        "FE_CULL_DIAG[vk] #{}: accel={} ext_cond={} mode={} override={} addr={:#x}",
                        diag_hits, accelerated, device.IsExtConditionalRendering(),
                        static_cast<u32>(regs.render_enable.mode),
                        static_cast<u32>(regs.render_enable_override),
                        regs.render_enable.Address());
        }
    }
    return accelerated;
}

bool RasterizerVulkan::HasDrawTransformFeedback() {
    return device.IsTransformFeedbackDrawSupported();
}

bool RasterizerVulkan::AccelerateSurfaceCopy(const Tegra::Engines::Fermi2D::Surface& src,
                                             const Tegra::Engines::Fermi2D::Surface& dst,
                                             const Tegra::Engines::Fermi2D::Config& copy_config) {
    std::scoped_lock lock{texture_cache.mutex};
    return texture_cache.BlitImage(dst, src, copy_config);
}

bool RasterizerVulkan::AccelerateTemporalUpscale(
    const Tegra::Engines::Fermi2D::Surface& src, const Tegra::Engines::Fermi2D::Surface& dst,
    const Tegra::Engines::Fermi2D::Surface& motion_vectors, std::array<f32, 2> jitter,
    std::array<f32, 2> motion_scale, bool use_history) {
    std::scoped_lock lock{texture_cache.mutex};
    return texture_cache.TemporalUpscale(dst, src, motion_vectors, jitter, motion_scale,
                                         use_history);
}

Tegra::Engines::AccelerateDMAInterface& RasterizerVulkan::AccessAccelerateDMA() {
    return accelerate_dma;
}

void RasterizerVulkan::AccelerateInlineToMemory(GPUVAddr address, size_t copy_size,
                                                std::span<const u8> memory) {
    auto cpu_addr = gpu_memory->GpuToCpuAddress(address);
    if (gpu_memory->UsesNativeTiling()) {
        u32 first_word{};
        if (memory.size() >= sizeof(first_word)) std::memcpy(&first_word, memory.data(), sizeof(first_word));
        VideoCommon::TraceNativeQuery(11, gpu_memory->GetID(), address, cpu_addr.value_or(0),
            0, first_word, static_cast<u32>(copy_size));
    }
    if (!cpu_addr) [[unlikely]] {
        gpu_memory->WriteBlock(address, memory.data(), copy_size);
        return;
    }
    if (MustFlushRegion(*cpu_addr, copy_size, VideoCommon::CacheType::TextureCache)) {
        FlushRegion(*cpu_addr, copy_size, VideoCommon::CacheType::TextureCache);
    }
    gpu_memory->WriteBlockUnsafe(address, memory.data(), copy_size);
    {
        std::unique_lock<std::recursive_mutex> lock{buffer_cache.mutex};
        // Guest memory has the words now: a command list copy of the page no longer does.
        buffer_cache.Nx2NoteListHostWrite(*cpu_addr, copy_size);
        if (!buffer_cache.InlineMemory(*cpu_addr, copy_size, memory)) {
            buffer_cache.WriteMemory(*cpu_addr, copy_size);
        }
    }
    {
        std::scoped_lock lock_texture{texture_cache.mutex};
        texture_cache.WriteMemory(*cpu_addr, copy_size);
    }
    pipeline_cache.InvalidateRegion(*cpu_addr, copy_size);
    query_cache.InvalidateRegion(*cpu_addr, copy_size);
}

std::optional<FramebufferTextureInfo> RasterizerVulkan::AccelerateDisplay(
    const Tegra::FramebufferConfig& config, DAddr framebuffer_addr, u32 pixel_stride) {
    if (!framebuffer_addr) {
        return {};
    }
    std::scoped_lock lock{texture_cache.mutex};
    const auto [image_view, scaled] =
        texture_cache.TryFindFramebufferImageView(config, framebuffer_addr);
    static const bool native_frame_capture = Settings::GetDebugOverride("EDEN_NATIVE_FRAME_CAPTURE") != nullptr;
    static u32 display_trace_count{};
    if (native_frame_capture && display_trace_count++ < 64) [[unlikely]] {
        LOG_INFO(HW_GPU, "Native display source: address={:#x}, offset={:#x}, dimensions={}x{}, stride={}, accelerated={}, mask={:#x}",
                 framebuffer_addr, config.offset, config.width, config.height, pixel_stride,
                 image_view != nullptr, config.layer_stack_mask);
    }
    if (!image_view) {
        return {};
    }

    query_cache.NotifySegment(false);

    const auto& resolution = Settings::values.resolution_info;

    FramebufferTextureInfo info{};
    info.image = image_view->ImageHandle();
    info.image_view = image_view->Handle(Shader::TextureType::Color2D);
    const bool need_scene_depth =
        Settings::values.depth_3d_mode.GetValue() != Settings::Depth3DMode::Off ||
        Settings::values.use_depth_motion_vectors.GetValue();
    if (need_scene_depth) {
        if (auto* depth_view = texture_cache.TryFindSceneDepthImageView()) {
            info.depth_image = depth_view->ImageHandle();
            info.depth_image_view = depth_view->Depth2DView();
        }
    }
    info.width = image_view->size.width;
    info.height = image_view->size.height;
    info.scaled_width = scaled ? resolution.ScaleUp(info.width) : info.width;
    info.scaled_height = scaled ? resolution.ScaleUp(info.height) : info.height;
    return info;
}

void RasterizerVulkan::LoadDiskResources(u64 title_id, std::stop_token stop_loading,
                                         const VideoCore::DiskResourceLoadCallback& callback) {
    current_title_id = title_id;
    RefreshOotNetworkBypass();
#if STORM_ENABLE_GPU_CALL_LOGGING
    RefreshGpuCallLoggingFlag();
#endif
    pipeline_cache.LoadDiskResources(title_id, stop_loading, callback);
}

void RasterizerVulkan::FlushWork() {
    VideoCommon::Nx2Profile::Scope flush_scope{VideoCommon::Nx2Profile::Zone::FlushWork};
#ifdef __ANDROID__
    const bool is_s2 = Settings::IsCurrentProgramSwitch2();
    const u32 draws_to_dispatch = is_s2 ? 2048U : 1024U;
    const u32 check_mask = is_s2 ? 15U : 7U;
#else
    static constexpr u32 draws_to_dispatch = 4096U;
    static constexpr u32 check_mask = 63U;
#endif // __ANDROID__

    if ((++draw_counter & check_mask) != check_mask) {
        return;
    }
    if (draw_counter < draws_to_dispatch) {
        scheduler.DispatchWork();
        return;
    }
    scheduler.Flush();
    draw_counter = 0;
}

AccelerateDMA::AccelerateDMA(BufferCache& buffer_cache_, TextureCache& texture_cache_,
                             Scheduler& scheduler_)
    : buffer_cache{buffer_cache_}, texture_cache{texture_cache_}, scheduler{scheduler_} {}

bool AccelerateDMA::BufferClear(GPUVAddr src_address, u64 amount, u32 value) {
    std::scoped_lock lock{buffer_cache.mutex};
    const bool ok = buffer_cache.DMAClear(src_address, amount, value);
    if (ok && VideoCore::Nx2IsActive()) {
        Tegra::Nx2SparseMarkWritten(src_address, amount);
    }
    return ok;
}

bool AccelerateDMA::BufferCopy(GPUVAddr src_address, GPUVAddr dest_address, u64 amount) {
    std::scoped_lock lock{buffer_cache.mutex};
    const bool nx2_active = VideoCore::Nx2IsActive();
    if (nx2_active) {
        buffer_cache.Nx2CollectListCopies(true);
    }
    SCOPE_EXIT {
        if (nx2_active) {
            buffer_cache.Nx2CollectListCopies(false);
        }
    };
    const bool copied = buffer_cache.DMACopy(src_address, dest_address, amount);
    if (copied && nx2_active) {
        Tegra::Nx2SparseMarkWritten(dest_address, amount);
    }
    if (copied && nx2_active && Tegra::g_nx2_has_command_list_pages.load(std::memory_order_relaxed) &&
        buffer_cache.Nx2CopyListPages(scheduler.CurrentTick())) {
        scheduler.Flush();
    }
    return copied;
}

template <bool IS_IMAGE_UPLOAD>
bool AccelerateDMA::DmaBufferImageCopy(const Tegra::DMA::ImageCopy& copy_info,
                                       const Tegra::DMA::BufferOperand& buffer_operand,
                                       const Tegra::DMA::ImageOperand& image_operand) {
    std::scoped_lock lock{buffer_cache.mutex, texture_cache.mutex};
    const auto image_id = texture_cache.DmaImageId(image_operand, IS_IMAGE_UPLOAD);
    if (image_id == VideoCommon::NULL_IMAGE_ID ||
        !texture_cache.CanDmaBufferImageCopy(copy_info, buffer_operand, image_operand, image_id)) {
        return false;
    }
    const u64 buffer_size =
        static_cast<u64>(buffer_operand.pitch) * static_cast<u64>(buffer_operand.height);
    if (buffer_size > std::numeric_limits<u32>::max()) {
        return false;
    }
    static constexpr auto sync_info = VideoCommon::ObtainBufferSynchronize::FullSynchronize;
    const auto post_op = IS_IMAGE_UPLOAD ? VideoCommon::ObtainBufferOperation::DoNothing
                                         : VideoCommon::ObtainBufferOperation::MarkAsWritten;
    const auto [buffer, offset] =
        buffer_cache.ObtainBuffer(buffer_operand.address, static_cast<u32>(buffer_size), sync_info, post_op);
    if (!texture_cache.CanDmaBufferImageCopy(copy_info, buffer_operand, image_operand, image_id,
                                             offset)) {
        return false;
    }

    const auto [image, copy] = texture_cache.DmaBufferImageCopy(
        copy_info, buffer_operand, image_operand, image_id, IS_IMAGE_UPLOAD);
    const std::span copy_span{&copy, 1};

    if constexpr (IS_IMAGE_UPLOAD) {
        static const char* const dump_dir = Settings::GetDebugOverride("EDEN_NX2_VDEC_DUMP");
        if (dump_dir != nullptr) [[unlikely]] {
            const auto& sz = image->info.size;
            if ((sz.width == 960 && sz.height == 540) || (sz.width == 480 && sz.height == 270)) {
                static u32 dma_cnt = 0;
                ++dma_cnt;
                if (dma_cnt <= 6 || dma_cnt == 40 || dma_cnt == 41) {
                    LOG_INFO(HW_GPU,
                             "nx2:vdec DMA BufferToImage #{} img={}x{} fmt={} src={:#x} dst={:#x} "
                             "pitch={} len={}x{} buf_off={:#x} buf_sz={:#x}",
                             dma_cnt, sz.width, sz.height, static_cast<u32>(image->info.format),
                             buffer_operand.address, image_operand.address, buffer_operand.pitch,
                             copy_info.length_x, copy_info.length_y, offset, buffer_size);
                }
            }
        }
        if (VideoCore::Nx2IsActive()) {
            Tegra::Nx2SparseMarkWritten(image->gpu_addr, image->guest_size_bytes);
        }
        texture_cache.PrepareImage(image_id, true, false);
        image->UploadMemory(buffer->Handle(), offset, copy_span);
    } else {
        texture_cache.DownloadImageIntoBuffer(image, buffer->Handle(), offset, copy_span,
                                              buffer_operand.address, buffer_size);
    }
    return true;
}

bool AccelerateDMA::ImageToBuffer(const Tegra::DMA::ImageCopy& copy_info,
                                  const Tegra::DMA::ImageOperand& image_operand,
                                  const Tegra::DMA::BufferOperand& buffer_operand) {
    return DmaBufferImageCopy<false>(copy_info, buffer_operand, image_operand);
}

bool AccelerateDMA::BufferToImage(const Tegra::DMA::ImageCopy& copy_info,
                                  const Tegra::DMA::BufferOperand& buffer_operand,
                                  const Tegra::DMA::ImageOperand& image_operand) {
    return DmaBufferImageCopy<true>(copy_info, buffer_operand, image_operand);
}

void RasterizerVulkan::UpdateDynamicStates(GraphicsPipeline* pipeline) {
    auto& regs = maxwell3d->regs;
    auto& flags = maxwell3d->dirty.flags;
    const auto topology = HasTessellationStages(pipeline, regs)
                              ? Maxwell::PrimitiveTopology::Patches
                              : maxwell3d->draw_manager.draw_state.topology;
    const bool topology_changed = state_tracker.ChangePrimitiveTopology(topology);
    if (topology_changed) {
        flags[Dirty::DepthBiasEnable] = true;
        flags[Dirty::PrimitiveRestartEnable] = true;
    }

    const auto* current_fb = texture_cache.GetFramebuffer();
    const bool is_rescaling =
        (current_fb != nullptr) ? current_fb->IsRescaled() : texture_cache.IsRescaling();
    const u32 current_fb_height = UnscaledFramebufferHeight(current_fb, is_rescaling);
    const u32 current_fb_width = current_fb != nullptr ? current_fb->RenderArea().width : 0;
    if (current_fb_height != last_dynamic_fb_height ||
        current_fb_width != last_dynamic_fb_width ||
        is_rescaling != last_dynamic_fb_rescaled) {
        last_dynamic_fb_height = current_fb_height;
        last_dynamic_fb_width = current_fb_width;
        last_dynamic_fb_rescaled = is_rescaling;
        flags[Dirty::Viewports] = true;
        flags[Dirty::Scissors] = true;
    }

    if (flags[Dirty::Viewports]) {
        flags[Dirty::Scissors] = true;
    }
    UpdateViewportsState(regs);
    UpdateScissorsState(regs);
    UpdateDepthBias(regs);
    UpdateBlendConstants(regs);
    UpdateDepthBounds(regs);
    UpdateStencilFaces(regs);
    UpdateLineWidth(regs);

    if (device.IsExtExtendedDynamicStateSupported()) {
        UpdateCullMode(regs);
        UpdateDepthCompareOp(regs);
        UpdateFrontFace(regs);
        UpdateStencilOp(regs);
        if (state_tracker.TouchStateEnable()) {
            UpdateDepthBoundsTestEnable(regs);
            UpdateDepthTestEnable(regs);
            UpdateDepthWriteEnable(regs);
            UpdateStencilTestEnable(regs);
        }
        if (topology_changed) {
            scheduler.Record([topology_vk = MaxwellToVK::PrimitiveTopology(device, topology)](
                                 vk::CommandBuffer cmdbuf) {
                cmdbuf.SetPrimitiveTopologyEXT(topology_vk);
            });
        }
    }

    if (device.IsExtExtendedDynamicState2Supported()) {
        UpdatePrimitiveRestartEnable(regs);
        UpdateRasterizerDiscardEnable(regs);
        UpdateDepthBiasEnable(regs);
    }

    if (device.IsExtExtendedDynamicState2ExtrasSupported()) {
        UpdateLogicOp(regs);
    }

    if (device.IsExtExtendedDynamicState3EnablesSupported()) {
        UpdateLogicOpEnable(regs);
        UpdateDepthClampEnable(regs);
        UpdateLineRasterizationMode(regs);
        UpdateLineStippleEnable(regs);
        UpdateConservativeRasterizationMode(regs);
        UpdateAlphaToCoverageEnable(regs, pipeline);
        UpdateAlphaToOneEnable(regs, pipeline);
    }

    if (device.IsExtExtendedDynamicState3BlendingSupported()) {
        UpdateBlending(regs);
    } else if (device.IsExtColorWriteEnableSupported()) {
        UpdateColorWriteEnable(regs, pipeline);
    }

    if (device.IsExtVertexInputDynamicStateSupported()) {
        auto* gp = pipeline ? pipeline : pipeline_cache.CurrentGraphicsPipeline();
        if (gp && gp->HasDynamicVertexInput() && !gp->IsMeshPipeline()) UpdateVertexInput(regs, gp);
    }
    adaptive_vrs.Apply(scheduler, device, VrsDrawContext{current_fb_width, current_fb_height, current_fb ? current_fb->NumColorBuffers() : 0U, regs.depth_test_enable != 0, regs.depth_write_enabled != 0, regs.blend.enable[0] != 0, HasFloatRenderTarget(regs)});
}

void RasterizerVulkan::HandleTransformFeedback() {
    static std::once_flag warn_unsupported;

    const auto& regs = maxwell3d->regs;
    if (!device.IsExtTransformFeedbackSupported()) {
        if (regs.transform_feedback_enabled != 0) {
            std::call_once(warn_unsupported, [&] {
                LOG_WARNING(Render_Vulkan, "Transform feedback requested by guest but VK_EXT_transform_feedback is unavailable; queries disabled");
            });
        } else {
            std::call_once(warn_unsupported, [&] {
                LOG_INFO(Render_Vulkan, "VK_EXT_transform_feedback not available on device");
            });
        }
        return;
    }
    query_cache.CounterEnable(VideoCommon::QueryType::StreamingByteCount,
                              regs.transform_feedback_enabled);
    if (regs.transform_feedback_enabled != 0) {
        // Log extension usage for transform feedback
        if (GPU::Logging::IsActive()) {
            GPU::Logging::GPULogger::GetInstance().LogExtensionUsage(
                "VK_EXT_transform_feedback", "HandleTransformFeedback");
        }
        if (regs.IsShaderConfigEnabled(Maxwell::ShaderType::TessellationInit) ||
            regs.IsShaderConfigEnabled(Maxwell::ShaderType::Tessellation)) {
            LOG_WARNING(Render_Vulkan, "Transform feedback with tessellation is not fully supported");
        }
    }
}

void RasterizerVulkan::UpdateViewportsState(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchViewports()) {
        return;
    }

    maxwell3d->dirty.flags[Dirty::Scissors] = true;

    const auto* current_fb = texture_cache.GetFramebuffer();
    const bool is_rescaling = (current_fb != nullptr) ? current_fb->IsRescaled() : texture_cache.IsRescaling();
    const u32 fb_height = UnscaledFramebufferHeight(current_fb, is_rescaling);
    const float scale = is_rescaling ? Settings::values.resolution_info.up_factor : 1.0f;

    if (!regs.viewport_scale_offset_enabled) {
        const u32 raw_clip_h = static_cast<u32>(regs.surface_clip.height);
        const u32 eff_clip_h = (raw_clip_h == 0 && fb_height > 0) ? fb_height : raw_clip_h;
        float x = static_cast<float>(regs.surface_clip.x) * scale;
        float y = static_cast<float>(regs.surface_clip.y) * scale;
        float width = (std::max)(1.0f, static_cast<float>(regs.surface_clip.width) * scale);
        float height = (std::max)(1.0f, static_cast<float>(eff_clip_h > 0 ? eff_clip_h : raw_clip_h) * scale);
        if (regs.window_origin.mode != Maxwell::WindowOrigin::Mode::UpperLeft) {
            y = eff_clip_h > 0 ? (static_cast<float>(eff_clip_h) * scale - y) : (y + height);
            height = -height;
        }
        VkViewport viewport{
            .x = x,
            .y = y,
            .width = width,
            .height = height,
            .minDepth = 0.0f,
            .maxDepth = 1.0f,
        };
        scheduler.Record([this, viewport](vk::CommandBuffer cmdbuf) {
            // Issue #113: Pipelines are created with static viewportCount = num_viewports
            // (not VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT); always bind the full array so
            // VUID-vkCmdDraw-None-07831 is never violated on strict drivers (e.g. Mali-G77).
            const u32 num_viewports =
                std::min<u32>(device.GetMaxViewports(), Maxwell::NumViewports);
            if (num_viewports == 1U) {
                cmdbuf.SetViewport(0, vk::Span<VkViewport>(&viewport, 1));
                return;
            }
            std::array<VkViewport, Maxwell::NumViewports> viewport_list{};
            viewport_list.fill(viewport);
            const vk::Span<VkViewport> viewports(viewport_list.data(), num_viewports);
            cmdbuf.SetViewport(0, viewports);
        });
        return;
    }
    const u32 max_vp = std::min<u32>(device.GetMaxViewports(), Maxwell::NumViewports);
    std::array<VkViewport, Maxwell::NumViewports> viewport_list;
    for (size_t i = 0; i < max_vp; ++i) {
        viewport_list[i] = GetViewportState(device, regs, i, scale, fb_height);
    }
    scheduler.Record([viewport_list, max_vp](vk::CommandBuffer cmdbuf) {
        // Issue #113: Match pipeline viewportCount exactly (no WITH_COUNT dynamic state).
        const vk::Span<VkViewport> viewports(viewport_list.data(), max_vp);
        cmdbuf.SetViewport(0, viewports);
    });
}

void RasterizerVulkan::UpdateScissorsState(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchScissors()) {
        return;
    }
    const auto* current_fb = texture_cache.GetFramebuffer();
    const bool is_rescaling = (current_fb != nullptr) ? current_fb->IsRescaled() : texture_cache.IsRescaling();
    const u32 fb_height = UnscaledFramebufferHeight(current_fb, is_rescaling);

    if (!regs.viewport_scale_offset_enabled) {
        const auto& resolution = Settings::values.resolution_info;
        const u32 up_scale = is_rescaling ? resolution.up_scale : 1U;
        const u32 down_shift = is_rescaling ? resolution.down_shift : 0U;
        const auto scale_up = [up_scale, down_shift](u32 value) -> u32 {
            if (value == 0) {
                return 0U;
            }
            const u32 upset = value * up_scale;
            u32 acumm{};
            if ((up_scale >> down_shift) == 0 && down_shift > 0) {
                acumm = (upset & ((1U << down_shift) - 1U)) != 0U ? 1U : 0U;
            }
            const u32 converted_value = upset >> down_shift;
            return std::max<u32>(converted_value + acumm, 1U);
        };
        const u32 raw_clip_h = static_cast<u32>(regs.surface_clip.height);
        const u32 eff_clip_h = (raw_clip_h == 0 && fb_height > 0) ? fb_height : raw_clip_h;
        u32 x = scale_up(regs.surface_clip.x);
        u32 y = scale_up(regs.surface_clip.y);
        u32 width = (std::max)(1u, scale_up(static_cast<u32>(regs.surface_clip.width)));
        u32 height = (std::max)(1u, scale_up(eff_clip_h > 0 ? eff_clip_h : raw_clip_h));
        if (regs.window_origin.mode != Maxwell::WindowOrigin::Mode::UpperLeft) {
            const s32 scaled_clip_h = static_cast<s32>(scale_up(eff_clip_h));
            y = eff_clip_h > 0 ? static_cast<u32>((std::max)(0, scaled_clip_h - static_cast<s32>(y + height)))
                               : 0U;
        }
        VkRect2D scissor{};
        scissor.offset.x = static_cast<int32_t>(x);
        scissor.offset.y = static_cast<int32_t>(y);
        scissor.extent.width  = width;
        scissor.extent.height = height;
        scheduler.Record([this, scissor](vk::CommandBuffer cmdbuf) {
            // Issue #113: Pipelines are created with static scissorCount = num_viewports
            // (not VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT); always bind the full array so
            // VUID-vkCmdDraw-None-07832 is never violated on strict drivers (e.g. Mali-G77).
            const u32 num_scissors =
                std::min<u32>(device.GetMaxViewports(), Maxwell::NumViewports);
            if (num_scissors == 1U) {
                cmdbuf.SetScissor(0, vk::Span<VkRect2D>(&scissor, 1));
                return;
            }
            std::array<VkRect2D, Maxwell::NumViewports> scissor_list{};
            scissor_list.fill(scissor);
            const vk::Span<VkRect2D> scissors(scissor_list.data(), num_scissors);
            cmdbuf.SetScissor(0, scissors);
        });
        return;
    }
    u32 up_scale = 1;
    u32 down_shift = 0;
    if (is_rescaling) {
        up_scale = Settings::values.resolution_info.up_scale;
        down_shift = Settings::values.resolution_info.down_shift;
    }
    const u32 max_sc = std::min<u32>(device.GetMaxViewports(), Maxwell::NumViewports);
    std::array<VkRect2D, Maxwell::NumViewports> scissor_list;
    for (size_t i = 0; i < max_sc; ++i) {
        scissor_list[i] = GetScissorState(regs, i, up_scale, down_shift, fb_height);
    }
    scheduler.Record([scissor_list, max_sc](vk::CommandBuffer cmdbuf) {
        // Issue #113: Match pipeline scissorCount exactly (no WITH_COUNT dynamic state).
        const vk::Span<VkRect2D> scissors(scissor_list.data(), max_sc);
        cmdbuf.SetScissor(0, scissors);
    });
}

void RasterizerVulkan::UpdateDepthBias(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchDepthBias()) {
        return;
    }
    float units = regs.depth_bias / 2.0f;
    const bool is_d24_format = regs.zeta.format == Tegra::DepthFormat::Z24_UNORM_S8_UINT ||
                               regs.zeta.format == Tegra::DepthFormat::X8Z24_UNORM ||
                               regs.zeta.format == Tegra::DepthFormat::S8Z24_UNORM ||
                               regs.zeta.format == Tegra::DepthFormat::V8Z24_UNORM;
    const bool is_d24 = is_d24_format || NeedsD24DepthFormat(current_title_id);

    const bool force_unorm = ([&] {
        if (!is_d24 || device.SupportsD24DepthBuffer()) {
            return false;
        }
        if (device.IsExtDepthBiasControlSupported()) {
            return true;
        }
        units /= 256.0f;
        return false;
    })();

    float factor = regs.slope_scale_depth_bias;
    const auto* const current_fb = texture_cache.GetFramebuffer();
    if (VideoCore::Nx2IsActive() && current_fb != nullptr && current_fb->IsRescaled() &&
        Settings::values.resolution_info.up_factor > 1.0f) {
        factor *= Settings::values.resolution_info.up_factor;
    }
    const bool exact = device.HasExactDepthBiasControl();
    scheduler.Record([constant = units, clamp = regs.depth_bias_clamp,
                      factor, force_unorm, exact](vk::CommandBuffer cmdbuf) {
        if (force_unorm) {
            VkDepthBiasRepresentationInfoEXT representation_info{
                .sType = VK_STRUCTURE_TYPE_DEPTH_BIAS_REPRESENTATION_INFO_EXT,
                .pNext = nullptr,
                .depthBiasRepresentation = VK_DEPTH_BIAS_REPRESENTATION_LEAST_REPRESENTABLE_VALUE_FORCE_UNORM_EXT,
                .depthBiasExact = exact ? VK_TRUE : VK_FALSE,
            };
            cmdbuf.SetDepthBias(constant, clamp, factor, &representation_info);
            return;
        }
        cmdbuf.SetDepthBias(constant, clamp, factor);
    });
}

void RasterizerVulkan::UpdateBlendConstants(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchBlendConstants()) {
        return;
    }
    const std::array blend_color = {regs.blend_color.r, regs.blend_color.g, regs.blend_color.b,
                                    regs.blend_color.a};
    scheduler.Record(
        [blend_color](vk::CommandBuffer cmdbuf) { cmdbuf.SetBlendConstants(blend_color.data()); });
}

void RasterizerVulkan::UpdateDepthBounds(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchDepthBounds()) {
        return;
    }
    scheduler.Record([min = regs.depth_bounds[0], max = regs.depth_bounds[1]](
                         vk::CommandBuffer cmdbuf) { cmdbuf.SetDepthBounds(min, max); });
}

void RasterizerVulkan::UpdateStencilFaces(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchStencilProperties()) {
        return;
    }
    const bool side_changed = state_tracker.TouchStencilSide(regs.stencil_two_side_enable != 0);
    const auto update_param = [&](bool needed, auto check_front, auto check_back, u32 front_val,
                                  u32 back_val, auto record_fn) {
        if (!needed && !side_changed) {
            return;
        }
        const u32 effective_back = regs.stencil_two_side_enable ? back_val : front_val;
        const bool front_changed = check_front(front_val);
        const bool back_changed = check_back(effective_back);
        if (!front_changed && !back_changed) {
            return;
        }
        scheduler.Record([front_val, back_val, two_sided = regs.stencil_two_side_enable,
                          record_fn](vk::CommandBuffer cmdbuf) {
            const bool set_back = two_sided && front_val != back_val;
            record_fn(cmdbuf, set_back ? VK_STENCIL_FACE_FRONT_BIT : VK_STENCIL_FACE_FRONT_AND_BACK,
                      front_val);
            if (set_back) {
                record_fn(cmdbuf, VK_STENCIL_FACE_BACK_BIT, back_val);
            }
        });
    };
    update_param(
        state_tracker.TouchStencilReference(),
        [this](u32 v) { return state_tracker.CheckStencilReferenceFront(v); },
        [this](u32 v) { return state_tracker.CheckStencilReferenceBack(v); },
        regs.stencil_front_ref, regs.stencil_back_ref,
        [](vk::CommandBuffer& cmdbuf, VkStencilFaceFlags face, u32 v) {
            cmdbuf.SetStencilReference(face, v);
        });
    update_param(
        state_tracker.TouchStencilWriteMask(),
        [this](u32 v) { return state_tracker.CheckStencilWriteMaskFront(v); },
        [this](u32 v) { return state_tracker.CheckStencilWriteMaskBack(v); },
        regs.stencil_front_mask, regs.stencil_back_mask,
        [](vk::CommandBuffer& cmdbuf, VkStencilFaceFlags face, u32 v) {
            cmdbuf.SetStencilWriteMask(face, v);
        });
    update_param(
        state_tracker.TouchStencilCompare(),
        [this](u32 v) { return state_tracker.CheckStencilCompareMaskFront(v); },
        [this](u32 v) { return state_tracker.CheckStencilCompareMaskBack(v); },
        regs.stencil_front_func_mask, regs.stencil_back_func_mask,
        [](vk::CommandBuffer& cmdbuf, VkStencilFaceFlags face, u32 v) {
            cmdbuf.SetStencilCompareMask(face, v);
        });
    state_tracker.ClearStencilReset();
}

void RasterizerVulkan::UpdateLineWidth(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchLineWidth()) {
        return;
    }
    const float width =
        regs.line_anti_alias_enable ? regs.line_width_smooth : regs.line_width_aliased;
    scheduler.Record([width](vk::CommandBuffer cmdbuf) { cmdbuf.SetLineWidth(width); });
}

void RasterizerVulkan::UpdateCullMode(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchCullMode()) {
        return;
    }
    scheduler.Record([enabled = regs.gl_cull_test_enabled,
                      cull_face = regs.gl_cull_face](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetCullModeEXT(enabled ? MaxwellToVK::CullFace(cull_face) : VK_CULL_MODE_NONE);
    });
}

void RasterizerVulkan::UpdateDepthBoundsTestEnable(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchDepthBoundsTestEnable()) {
        return;
    }
    bool enabled = regs.depth_bounds_enable;
    if (enabled && !device.IsDepthBoundsSupported()) {
        LOG_WARNING(Render_Vulkan, "Depth bounds is enabled but not supported");
        enabled = false;
    }
    scheduler.Record([enable = enabled](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetDepthBoundsTestEnableEXT(enable);
    });
}

void RasterizerVulkan::UpdateDepthTestEnable(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchDepthTestEnable()) {
        return;
    }
    scheduler.Record([enable = regs.depth_test_enable](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetDepthTestEnableEXT(enable);
    });
}

void RasterizerVulkan::UpdateDepthWriteEnable(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchDepthWriteEnable()) {
        return;
    }
    scheduler.Record([enable = regs.depth_write_enabled](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetDepthWriteEnableEXT(enable);
    });
}

void RasterizerVulkan::UpdatePrimitiveRestartEnable(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchPrimitiveRestartEnable()) {
        return;
    }

    bool enable = regs.primitive_restart.enabled != 0;
    if (device.IsMoltenVK()) {
        enable = true;
    } else if (enable) {
        const auto topology = MaxwellToVK::PrimitiveTopology(device, maxwell3d->draw_manager.draw_state.topology);
        enable = IsPrimitiveRestartSupported(device, topology);
    }

    scheduler.Record([enable](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetPrimitiveRestartEnableEXT(enable);
    });
}

void RasterizerVulkan::UpdateRasterizerDiscardEnable(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchRasterizerDiscardEnable()) {
        return;
    }
    scheduler.Record([disable = regs.rasterize_enable](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetRasterizerDiscardEnableEXT(disable == 0);
    });
}

void RasterizerVulkan::UpdateConservativeRasterizationMode(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchConservativeRasterizationMode()) {
        return;
    }

    if (!device.SupportsDynamicState3ConservativeRasterizationMode()) {
        return;
    }

    scheduler.Record([enable = regs.conservative_raster_enable](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetConservativeRasterizationModeEXT(
            enable ? VK_CONSERVATIVE_RASTERIZATION_MODE_OVERESTIMATE_EXT
                   : VK_CONSERVATIVE_RASTERIZATION_MODE_DISABLED_EXT);
    });
}

void RasterizerVulkan::UpdateLineStippleEnable(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchLineStippleEnable()) {
        return;
    }

    if (!device.SupportsDynamicState3LineStippleEnable()) {
        return;
    }

    scheduler.Record([enable = regs.line_stipple_enable](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetLineStippleEnableEXT(enable);
    });
}

void RasterizerVulkan::UpdateLineRasterizationMode(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!device.IsExtLineRasterizationSupported()) {
        return;
    }
    if (!state_tracker.TouchLineRasterizationMode()) {
        return;
    }

    if (!device.SupportsDynamicState3LineRasterizationMode()) {
        static std::once_flag warn_missing_rect;
        std::call_once(warn_missing_rect, [] {
            LOG_WARNING(Render_Vulkan,
                        "Driver lacks rectangular line rasterization support; skipping dynamic "
                        "line state updates");
        });
        return;
    }

    const bool wants_smooth = regs.line_anti_alias_enable != 0;
    VkLineRasterizationModeEXT mode = VK_LINE_RASTERIZATION_MODE_RECTANGULAR_EXT;
    if (wants_smooth) {
        if (device.SupportsSmoothLines()) {
            mode = VK_LINE_RASTERIZATION_MODE_RECTANGULAR_SMOOTH_EXT;
        } else {
            static std::once_flag warn_missing_smooth;
            std::call_once(warn_missing_smooth, [] {
                LOG_WARNING(Render_Vulkan,
                            "Line anti-aliasing requested but smoothLines feature unavailable; "
                            "using rectangular rasterization");
            });
        }
    }
    scheduler.Record([mode](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetLineRasterizationModeEXT(mode);
    });
}

void RasterizerVulkan::UpdateDepthBiasEnable(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchDepthBiasEnable()) {
        return;
    }
    constexpr size_t POINT = 0;
    constexpr size_t LINE = 1;
    constexpr size_t POLYGON = 2;
    static constexpr std::array POLYGON_OFFSET_ENABLE_LUT = {
        POINT,   // Points
        LINE,    // Lines
        LINE,    // LineLoop
        LINE,    // LineStrip
        POLYGON, // Triangles
        POLYGON, // TriangleStrip
        POLYGON, // TriangleFan
        POLYGON, // Quads
        POLYGON, // QuadStrip
        POLYGON, // Polygon
        LINE,    // LinesAdjacency
        LINE,    // LineStripAdjacency
        POLYGON, // TrianglesAdjacency
        POLYGON, // TriangleStripAdjacency
        POLYGON, // Patches
    };
    const std::array enabled_lut{
        regs.polygon_offset_point_enable,
        regs.polygon_offset_line_enable,
        regs.polygon_offset_fill_enable,
    };
    const u32 topology_index = u32(maxwell3d->draw_manager.draw_state.topology);
    const u32 enable = enabled_lut[POLYGON_OFFSET_ENABLE_LUT[topology_index]];
    scheduler.Record([enable](vk::CommandBuffer cmdbuf) { cmdbuf.SetDepthBiasEnableEXT(enable != 0); });
}

void RasterizerVulkan::UpdateLogicOpEnable(Tegra::Engines::Maxwell3D::Regs& regs) {
    const bool dirty = state_tracker.TouchLogicOpEnable();
    if (!device.SupportsDynamicState3LogicOpEnable()) {
        return;
    }
    const bool is_amd = device.GetDriverID() == VkDriverIdKHR::VK_DRIVER_ID_AMD_OPEN_SOURCE ||
                        device.GetDriverID() == VkDriverIdKHR::VK_DRIVER_ID_AMD_PROPRIETARY;
    const bool logic_op_enable = regs.logic_op.enable != 0 && !(is_amd && HasFloatRenderTarget(regs));
    const u8 packed = logic_op_enable ? 1 : 0;
    if (!dirty && last_logic_op_enable == packed) {
        return;
    }
    last_logic_op_enable = packed;
    scheduler.Record([logic_op_enable](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetLogicOpEnableEXT(logic_op_enable);
    });
}

void RasterizerVulkan::UpdateDepthClampEnable(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchDepthClampEnable()) {
        return;
    }
    if (!device.SupportsDynamicState3DepthClampEnable()) {
        return;
    }
    const bool is_enabled =
        MaxwellDepthClampClip(regs, device.IsExtDepthClipEnableSupported()).clamp;
    scheduler.Record(
        [is_enabled](vk::CommandBuffer cmdbuf) { cmdbuf.SetDepthClampEnableEXT(is_enabled); });
}

void RasterizerVulkan::UpdateAlphaToCoverageEnable(Tegra::Engines::Maxwell3D::Regs& regs,
                                                     GraphicsPipeline* pipeline) {
    const bool dirty = state_tracker.TouchAlphaToCoverageEnable();
    if (!device.SupportsDynamicState3AlphaToCoverageEnable()) {
        return;
    }
    GraphicsPipeline* const resolved = pipeline ? pipeline : pipeline_cache.CurrentGraphicsPipeline();
    const bool enable = resolved != nullptr && resolved->SupportsAlphaToCoverage() &&
                        regs.anti_alias_alpha_control.alpha_to_coverage != 0;
    if (!state_tracker.ChangeAlphaToCoverageEnable(enable) && !dirty) {
        return;
    }
    scheduler.Record([enable](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetAlphaToCoverageEnableEXT(enable ? VK_TRUE : VK_FALSE);
    });
}

void RasterizerVulkan::UpdateAlphaToOneEnable(Tegra::Engines::Maxwell3D::Regs& regs,
                                              GraphicsPipeline* pipeline) {
    if (!state_tracker.TouchAlphaToOneEnable()) {
        return;
    }
    if (!device.SupportsDynamicState3AlphaToOneEnable()) {
        static std::once_flag warn_alpha_to_one;
        std::call_once(warn_alpha_to_one, [] {
            LOG_WARNING(Render_Vulkan,
                        "Alpha-to-one is not supported on this device; forcing it disabled");
        });
        return;
    }
    GraphicsPipeline* const resolved = pipeline ? pipeline : pipeline_cache.CurrentGraphicsPipeline();
    const bool enable = resolved != nullptr && resolved->SupportsAlphaToOne() &&
                        regs.anti_alias_alpha_control.alpha_to_one != 0;
    scheduler.Record([enable](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetAlphaToOneEnableEXT(enable ? VK_TRUE : VK_FALSE);
    });
}

void RasterizerVulkan::UpdateDepthCompareOp(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchDepthCompareOp()) {
        return;
    }
    scheduler.Record([func = regs.depth_test_func](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetDepthCompareOpEXT(MaxwellToVK::ComparisonOp(func));
    });
}

void RasterizerVulkan::UpdateFrontFace(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchFrontFace()) {
        return;
    }

    VkFrontFace front_face = MaxwellToVK::FrontFace(regs.gl_front_face);
    if (regs.window_origin.flip_y != 0) {
        front_face = front_face == VK_FRONT_FACE_CLOCKWISE ? VK_FRONT_FACE_COUNTER_CLOCKWISE
                                                           : VK_FRONT_FACE_CLOCKWISE;
    }
    scheduler.Record(
        [front_face](vk::CommandBuffer cmdbuf) { cmdbuf.SetFrontFaceEXT(front_face); });
}

void RasterizerVulkan::UpdateStencilOp(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchStencilOp()) {
        return;
    }
    const Maxwell::StencilOp::Op fail = regs.stencil_front_op.fail;
    const Maxwell::StencilOp::Op zfail = regs.stencil_front_op.zfail;
    const Maxwell::StencilOp::Op zpass = regs.stencil_front_op.zpass;
    const Maxwell::ComparisonOp compare = regs.stencil_front_op.func;
    if (regs.stencil_two_side_enable) {
        // Separate stencil op per face
        const Maxwell::StencilOp::Op back_fail = regs.stencil_back_op.fail;
        const Maxwell::StencilOp::Op back_zfail = regs.stencil_back_op.zfail;
        const Maxwell::StencilOp::Op back_zpass = regs.stencil_back_op.zpass;
        const Maxwell::ComparisonOp back_compare = regs.stencil_back_op.func;
        scheduler.Record([fail, zfail, zpass, compare, back_fail, back_zfail, back_zpass,
                          back_compare](vk::CommandBuffer cmdbuf) {
            cmdbuf.SetStencilOpEXT(VK_STENCIL_FACE_FRONT_BIT, MaxwellToVK::StencilOp(fail),
                                   MaxwellToVK::StencilOp(zpass), MaxwellToVK::StencilOp(zfail),
                                   MaxwellToVK::ComparisonOp(compare));
            cmdbuf.SetStencilOpEXT(VK_STENCIL_FACE_BACK_BIT, MaxwellToVK::StencilOp(back_fail),
                                   MaxwellToVK::StencilOp(back_zpass),
                                   MaxwellToVK::StencilOp(back_zfail),
                                   MaxwellToVK::ComparisonOp(back_compare));
        });
    } else {
        // Front face defines the stencil op of both faces
        scheduler.Record([fail, zfail, zpass, compare](vk::CommandBuffer cmdbuf) {
            cmdbuf.SetStencilOpEXT(VK_STENCIL_FACE_FRONT_AND_BACK, MaxwellToVK::StencilOp(fail),
                                   MaxwellToVK::StencilOp(zpass), MaxwellToVK::StencilOp(zfail),
                                   MaxwellToVK::ComparisonOp(compare));
        });
    }
}

void RasterizerVulkan::UpdateLogicOp(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchLogicOp()) {
        return;
    }
    const auto op_value = static_cast<u32>(regs.logic_op.op);
    auto op = op_value >= 0x1500 && op_value < 0x1510 ? static_cast<VkLogicOp>(op_value - 0x1500)
                                                      : VK_LOGIC_OP_NO_OP;
    scheduler.Record([op](vk::CommandBuffer cmdbuf) { cmdbuf.SetLogicOpEXT(op); });
}

void RasterizerVulkan::UpdateBlending(Tegra::Engines::Maxwell3D::Regs& regs) {
    const bool blending_dirty = state_tracker.TouchBlending();
    const bool rt_fmt_changed = state_tracker.ChangeRenderTargetFormats(regs);
    if (!blending_dirty && !rt_fmt_changed) {
        return;
    }

    if (blending_dirty && state_tracker.TouchColorMask()) {
        std::array<VkColorComponentFlags, Maxwell::NumRenderTargets> setup_masks{};
        for (size_t index = 0; index < Maxwell::NumRenderTargets; index++) {
            const auto& mask = regs.color_mask[regs.color_mask_common ? 0 : index];
            auto& current = setup_masks[index];
            if (mask.R) {
                current |= VK_COLOR_COMPONENT_R_BIT;
            }
            if (mask.G) {
                current |= VK_COLOR_COMPONENT_G_BIT;
            }
            if (mask.B) {
                current |= VK_COLOR_COMPONENT_B_BIT;
            }
            if (mask.A) {
                current |= VK_COLOR_COMPONENT_A_BIT;
            }
        }
        scheduler.Record([setup_masks](vk::CommandBuffer cmdbuf) {
            cmdbuf.SetColorWriteMaskEXT(0, setup_masks);
        });
    }

    if ((blending_dirty && state_tracker.TouchBlendEnable()) || rt_fmt_changed) {
        std::array<VkBool32, Maxwell::NumRenderTargets> setup_enables{};
        for (size_t index = 0; index < Maxwell::NumRenderTargets; index++) {
            bool is_integer = false;
            if (regs.rt[index].format != Tegra::RenderTargetFormat::NONE) {
                const auto format =
                    VideoCore::Surface::PixelFormatFromRenderTargetFormat(regs.rt[index].format);
                is_integer = IsPixelFormatInteger(format);
            }
            setup_enables[index] =
                (!is_integer && regs.blend.enable[index] != 0) ? VK_TRUE : VK_FALSE;
        }
        scheduler.Record([setup_enables](vk::CommandBuffer cmdbuf) {
            cmdbuf.SetColorBlendEnableEXT(0, setup_enables);
        });
    }

    if (state_tracker.TouchBlendEquations()) {
        std::array<VkColorBlendEquationEXT, Maxwell::NumRenderTargets> setup_blends{};

        const auto blend_setup = [&](auto& host_blend, const auto& guest_blend) {
            host_blend.srcColorBlendFactor = MaxwellToVK::BlendFactor(guest_blend.color_source);
            host_blend.dstColorBlendFactor = MaxwellToVK::BlendFactor(guest_blend.color_dest);
            host_blend.colorBlendOp = MaxwellToVK::BlendEquation(guest_blend.color_op);
            host_blend.srcAlphaBlendFactor = MaxwellToVK::BlendFactor(guest_blend.alpha_source);
            host_blend.dstAlphaBlendFactor = MaxwellToVK::BlendFactor(guest_blend.alpha_dest);
            host_blend.alphaBlendOp = MaxwellToVK::BlendEquation(guest_blend.alpha_op);
        };

        // Single blend equation for all targets
        if (!regs.blend_per_target_enabled) {
            // Temporary workaround for games that use iterated blending
            if (regs.iterated_blend.enable && Settings::values.use_squashed_iterated_blend) {
                setup_blends[0].srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
                setup_blends[0].dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
                setup_blends[0].colorBlendOp = VK_BLEND_OP_ADD;
                setup_blends[0].srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
                setup_blends[0].dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
                setup_blends[0].alphaBlendOp = VK_BLEND_OP_ADD;
            } else {
                blend_setup(setup_blends[0], regs.blend);
            }

            // Copy first blend state to all other targets
            for (size_t index = 1; index < Maxwell::NumRenderTargets; index++) {
                setup_blends[index] = setup_blends[0];
            }
        } else {
            // Per-target blending
            for (size_t index = 0; index < Maxwell::NumRenderTargets; index++) {
                blend_setup(setup_blends[index], regs.blend_per_target[index]);
            }
        }

        scheduler.Record([setup_blends](vk::CommandBuffer cmdbuf) {
            cmdbuf.SetColorBlendEquationEXT(0, setup_blends);
        });
    }
}

void RasterizerVulkan::UpdateColorWriteEnable(Tegra::Engines::Maxwell3D::Regs& regs,
                                              GraphicsPipeline* pipeline) {
    auto* gp = pipeline ? pipeline : pipeline_cache.CurrentGraphicsPipeline();
    u32 attachment_count{};
    if (gp) {
        attachment_count = gp->NumColorAttachments();
    } else {
        for (u32 index = 0; index < Maxwell::NumRenderTargets; ++index) {
            if (regs.rt[index].format != Tegra::RenderTargetFormat::NONE) {
                attachment_count = index + 1;
            }
        }
    }
    const bool mask_dirty = state_tracker.TouchColorMask();
    const bool count_changed = state_tracker.ChangeColorWriteCount(attachment_count);
    if (attachment_count == 0 || (!mask_dirty && !count_changed)) {
        return;
    }
    std::array<VkBool32, Maxwell::NumRenderTargets> setup_enables{};
    for (size_t index = 0; index < attachment_count; index++) {
        const auto& mask = regs.color_mask[regs.color_mask_common ? 0 : index];
        setup_enables[index] = (mask.R || mask.G || mask.B || mask.A) ? VK_TRUE : VK_FALSE;
    }
    scheduler.Record([setup_enables, attachment_count](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetColorWriteEnableEXT(vk::Span<VkBool32>(setup_enables.data(), attachment_count));
    });
}

void RasterizerVulkan::UpdateStencilTestEnable(Tegra::Engines::Maxwell3D::Regs& regs) {
    if (!state_tracker.TouchStencilTestEnable()) {
        return;
    }
    scheduler.Record([enable = regs.stencil_enable](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetStencilTestEnableEXT(enable);
    });
}

void RasterizerVulkan::UpdateVertexInput(Tegra::Engines::Maxwell3D::Regs& regs,
                                         const GraphicsPipeline* gp) {
    auto& dirty{maxwell3d->dirty.flags};
    const bool vertex_input_dirty = dirty[Dirty::VertexInput];
    const bool vertex_buffers_dirty = dirty[VideoCommon::Dirty::VertexBuffers];
    const u32 max_attributes =
        static_cast<u32>(std::min<size_t>(Maxwell::NumVertexAttributes,
                                          device.GetMaxVertexInputAttributes()));
    const u32 max_bindings =
        static_cast<u32>(std::min<size_t>(Maxwell::NumVertexArrays,
                                          device.GetMaxVertexInputBindings()));
    u32 gp_loads_mask = ~0U;
    if (gp != nullptr && !gp->LoadsIndexedAttributes()) {
        gp_loads_mask = 0;
        for (u32 index = 0; index < max_attributes; ++index) {
            if (gp->VertexLoadsGeneric(index)) {
                gp_loads_mask |= (1u << index);
            }
        }
    }
    bool record = vertex_input_dirty || vertex_buffers_dirty || (gp_loads_mask != input_loads_mask);
    if (!record) {
        for (size_t index = 0; index < Maxwell::NumVertexAttributes; ++index) {
            if (dirty[Dirty::VertexAttribute0 + index]) {
                record = true;
                break;
            }
        }
    }
    if (!record) {
        for (size_t index = 0; index < Maxwell::NumVertexArrays; ++index) {
            if (dirty[Dirty::VertexBinding0 + index]) {
                record = true;
                break;
            }
        }
    }
    if (!record) {
        for (u32 streams = input_stride_streams; streams != 0; streams &= streams - 1) {
            const u32 stream = static_cast<u32>(std::countr_zero(streams));
            if (regs.vertex_streams[stream].stride.Value() != input_strides[stream]) {
                record = true;
                break;
            }
        }
    }
    if (!record) {
        return;
    }
    dirty[Dirty::VertexInput] = false;

    const bool panvk_foliage_guard =
        Settings::values.enable_panvk_foliage_fix.GetValue() || device.IsPanvk();
    boost::container::static_vector<VkVertexInputBindingDescription2EXT, 32> bindings;
    boost::container::static_vector<VkVertexInputAttributeDescription2EXT, 32> attributes;
    std::array<u32, Maxwell::NumVertexArrays> min_binding_strided_bytes{};

    u32 used_bindings_mask = 0;
    for (u32 index = 0; index < max_attributes; ++index) {
        if (gp != nullptr && !gp->LoadsIndexedAttributes() && (gp_loads_mask & (1u << index)) == 0) {
            continue;
        }
        const Maxwell::VertexAttribute attribute{regs.vertex_attrib_format[index]};
        const u32 binding{attribute.buffer};
        if (attribute.constant || binding >= max_bindings) {
            continue;
        }
        const VkFormat fmt = MaxwellToVK::VertexFormat(device, attribute.type, attribute.size);
        if (fmt == VK_FORMAT_UNDEFINED) {
            continue;
        }
        used_bindings_mask |= (1u << binding);
        const u32 attr_offset = attribute.offset;
        if (panvk_foliage_guard) {
            const u32 attr_bytes = attribute.SizeInBytes();
            min_binding_strided_bytes[binding] =
                (std::max)(min_binding_strided_bytes[binding], attr_offset + attr_bytes);
        }
        attributes.push_back({
            .sType = VK_STRUCTURE_TYPE_VERTEX_INPUT_ATTRIBUTE_DESCRIPTION_2_EXT,
            .pNext = nullptr,
            .location = index,
            .binding = binding,
            .format = fmt,
            .offset = attr_offset,
        });
    }

    for (u32 binding = 0; binding < max_bindings; ++binding) {
        if ((used_bindings_mask & (1u << binding)) == 0) {
            continue;
        }
        const auto& input_binding{regs.vertex_streams[binding]};
        const bool is_instanced{regs.vertex_stream_instances.IsInstancingEnabled(binding)};
        const bool instanced_rate{is_instanced && input_binding.frequency != 0};
        u32 stride = input_binding.stride;
        if (panvk_foliage_guard && stride > 0 && stride < min_binding_strided_bytes[binding]) {
            stride = (min_binding_strided_bytes[binding] + 3U) & ~3U;
        }
        bindings.push_back({
            .sType = VK_STRUCTURE_TYPE_VERTEX_INPUT_BINDING_DESCRIPTION_2_EXT,
            .pNext = nullptr,
            .binding = binding,
            .stride = stride,
            .inputRate = instanced_rate ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX,
            .divisor = instanced_rate ? input_binding.frequency : 1u,
        });
    }

    for (size_t index = 0; index < Maxwell::NumVertexAttributes; ++index) {
        dirty[Dirty::VertexAttribute0 + index] = false;
    }
    for (size_t index = 0; index < Maxwell::NumVertexArrays; ++index) {
        dirty[Dirty::VertexBinding0 + index] = false;
    }

    input_loads_mask = gp_loads_mask;
    input_stride_streams = used_bindings_mask;
    for (u32 streams = used_bindings_mask; streams != 0; streams &= streams - 1) {
        const u32 stream = static_cast<u32>(std::countr_zero(streams));
        input_strides[stream] = regs.vertex_streams[stream].stride.Value();
    }
    scheduler.Record([bindings, attributes](vk::CommandBuffer cmdbuf) {
        cmdbuf.SetVertexInputEXT(bindings, attributes);
    });
}

void RasterizerVulkan::InitializeChannel(Tegra::Control::ChannelState& channel) {
    current_title_id = channel.program_id;
    RefreshOotNetworkBypass();
#if STORM_ENABLE_GPU_CALL_LOGGING
    RefreshGpuCallLoggingFlag();
#endif
    CreateChannel(channel);
    {
        std::scoped_lock lock{buffer_cache.mutex, texture_cache.mutex};
        texture_cache.CreateChannel(channel);
        buffer_cache.CreateChannel(channel);
    }
    pipeline_cache.CreateChannel(channel);
    query_cache.CreateChannel(channel);
    state_tracker.SetupTables(channel);
}

void RasterizerVulkan::BindChannel(Tegra::Control::ChannelState& channel) {
    if (channel.program_id != 0) {
        current_title_id = channel.program_id;
    }
    RefreshOotNetworkBypass();
#if STORM_ENABLE_GPU_CALL_LOGGING
    RefreshGpuCallLoggingFlag();
#endif
    const s32 channel_id = channel.bind_id;
    BindToChannel(channel_id);
    {
        std::scoped_lock lock{buffer_cache.mutex, texture_cache.mutex};
        texture_cache.BindToChannel(channel_id);
        buffer_cache.BindToChannel(channel_id);
    }
    pipeline_cache.BindToChannel(channel_id);
    query_cache.BindToChannel(channel_id);
    state_tracker.ChangeChannel(channel);
    state_tracker.InvalidateState();
}

void RasterizerVulkan::ReleaseChannel(s32 channel_id) {
    EraseChannel(channel_id);
    {
        std::scoped_lock lock{buffer_cache.mutex, texture_cache.mutex};
        texture_cache.EraseChannel(channel_id);
        buffer_cache.EraseChannel(channel_id);
    }
    pipeline_cache.EraseChannel(channel_id);
    query_cache.EraseChannel(channel_id);
}

} // namespace Vulkan
