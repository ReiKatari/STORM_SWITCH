// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <type_traits>
#include <vector>

#include <ankerl/unordered_dense.h>

#include "common/thread_worker.h"
#include "shader_recompiler/shader_info.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/renderer_vulkan/fixed_pipeline_state.h"
#include "video_core/renderer_vulkan/pipeline_helper.h"
#include "video_core/renderer_vulkan/vk_buffer_cache.h"
#include "video_core/renderer_vulkan/vk_descriptor_buffer.h"
#include "video_core/renderer_vulkan/vk_descriptor_pool.h"
#include "video_core/renderer_vulkan/vk_gpl_manager.h"
#include "video_core/renderer_vulkan/vk_texture_cache.h"
#include "video_core/renderer_vulkan/vk_update_descriptor.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace VideoCore {
class ShaderNotify;
}

namespace Vulkan {

struct GraphicsPipelineCacheKey {
    std::array<u64, 6> unique_hashes;
    FixedPipelineState state;

    size_t Hash() const noexcept;

    bool operator==(const GraphicsPipelineCacheKey& rhs) const noexcept;

    bool operator!=(const GraphicsPipelineCacheKey& rhs) const noexcept {
        return !operator==(rhs);
    }

    size_t Size() const noexcept {
        return sizeof(unique_hashes) + state.Size();
    }
};
static_assert(std::has_unique_object_representations_v<GraphicsPipelineCacheKey>);
static_assert(std::is_trivially_copyable_v<GraphicsPipelineCacheKey>);
static_assert(std::is_trivially_constructible_v<GraphicsPipelineCacheKey>);

} // namespace Vulkan

namespace std {
template <>
struct hash<Vulkan::GraphicsPipelineCacheKey> {
    size_t operator()(const Vulkan::GraphicsPipelineCacheKey& k) const noexcept {
        return k.Hash();
    }
};
} // namespace std

namespace Vulkan {

class Device;
class PipelineStatistics;
class RenderPassCache;
class RescalingPushConstant;
class RenderAreaPushConstant;
class Scheduler;

struct GplVertexInputKey {
    std::array<VkVertexInputBindingDescription, 32> bindings{};
    std::array<VkVertexInputBindingDivisorDescriptionEXT, 32> divisors{};
    std::array<VkVertexInputAttributeDescription, 32> attributes{};
    u32 topology{};
    u32 primitive_restart_enable{};
    u32 flags{};
    u32 binding_count{};
    u32 divisor_count{};
    u32 attribute_count{};

    size_t Hash() const noexcept;
    bool operator==(const GplVertexInputKey& rhs) const noexcept;
};
static_assert(std::has_unique_object_representations_v<GplVertexInputKey>);

struct GplFragmentOutputKey {
    u64 render_pass{};
    std::array<VkPipelineColorBlendAttachmentState, Maxwell::NumRenderTargets> attachments{};
    std::array<u32, 12> dynamic_states{};
    u32 dynamic_state_count{};
    u32 pipeline_flags{};
    u32 rasterization_samples{};
    u32 sample_shading_enable{};
    u32 min_sample_shading_bits{};
    u32 alpha_to_coverage_enable{};
    u32 alpha_to_one_enable{};
    u32 logic_op_enable{};
    u32 logic_op{};
    u32 attachment_count{};

    size_t Hash() const noexcept;
    bool operator==(const GplFragmentOutputKey& rhs) const noexcept;
};
static_assert(std::has_unique_object_representations_v<GplFragmentOutputKey>);

} // namespace Vulkan

namespace std {
template <>
struct hash<Vulkan::GplVertexInputKey> {
    size_t operator()(const Vulkan::GplVertexInputKey& k) const noexcept {
        return k.Hash();
    }
};
template <>
struct hash<Vulkan::GplFragmentOutputKey> {
    size_t operator()(const Vulkan::GplFragmentOutputKey& k) const noexcept {
        return k.Hash();
    }
};
} // namespace std

namespace Vulkan {

class GplLibraryCache {
public:
    VkPipeline GetOrCreateVertexInput(const Device& device, VkPipelineCache cache,
                                      const GplVertexInputKey& key,
                                      const VkGraphicsPipelineCreateInfo& ci);

    VkPipeline GetOrCreateFragmentOutput(const Device& device, VkPipelineCache cache,
                                         const GplFragmentOutputKey& key,
                                         const VkGraphicsPipelineCreateInfo& ci);

    void RetireSuperseded(u64 retire_tick, vk::Pipeline old_fast,
                          std::shared_ptr<vk::Pipeline> old_pre_rast,
                          std::shared_ptr<vk::Pipeline> old_frag);

    void ReclaimRetired(const Scheduler& scheduler);

    [[nodiscard]] GplStageLibraryCache& StageCache() noexcept {
        return stage_cache;
    }

private:
    struct RetiredGplEntry {
        u64 retire_tick{};
        // Sub-libraries must outlive fast_pipeline (members destroy in reverse order).
        std::shared_ptr<vk::Pipeline> pre_rast;
        std::shared_ptr<vk::Pipeline> frag;
        vk::Pipeline fast_pipeline;
    };

    std::mutex vi_mutex;
    ankerl::unordered_dense::map<GplVertexInputKey, vk::Pipeline> vi_cache;
    std::mutex fo_mutex;
    ankerl::unordered_dense::map<GplFragmentOutputKey, vk::Pipeline> fo_cache;
    std::mutex retired_mutex;
    std::vector<RetiredGplEntry> retired_pipelines;
    GplStageLibraryCache stage_cache;
};

class GraphicsPipeline {
    static constexpr size_t NUM_STAGES = Tegra::Engines::Maxwell3D::Regs::MaxShaderStage;

public:
    explicit GraphicsPipeline(
        Scheduler& scheduler, BufferCache& buffer_cache, TextureCache& texture_cache,
        vk::PipelineCache& pipeline_cache, VideoCore::ShaderNotify* shader_notify,
        const Device& device, DescriptorPool& descriptor_pool,
        GuestDescriptorQueue& guest_descriptor_queue,
        DescriptorBufferRing& descriptor_buffer_ring, Common::ThreadWorker* worker_thread,
        PipelineStatistics* pipeline_statistics, RenderPassCache& render_pass_cache,
        const GraphicsPipelineCacheKey& key, std::array<vk::ShaderModule, NUM_STAGES> stages,
        const std::array<const Shader::Info*, NUM_STAGES>& infos,
        GplLibraryCache* gpl_cache = nullptr, const CompileGate* compile_gate = nullptr);

    ~GraphicsPipeline();

    [[nodiscard]] const GraphicsPipelineCacheKey& Key() const noexcept {
        return key;
    }

    bool HasDynamicVertexInput() const noexcept { return key.state.dynamic_vertex_input; }
    [[nodiscard]] bool VertexLoadsGeneric(size_t index) const noexcept {
        return stage_infos[0].loads.Generic(index);
    }
    [[nodiscard]] bool LoadsIndexedAttributes() const noexcept {
        return stage_infos[0].loads_indexed_attributes;
    }
    bool SupportsAlphaToCoverage() const noexcept {
        return fragment_has_color0_output;
    }

    bool SupportsAlphaToOne() const noexcept {
        return fragment_has_color0_output;
    }

    bool UsesExtendedDynamicState() const noexcept {
        return key.state.extended_dynamic_state != 0;
    }

    /// True when a stage stores to memory (storage buffers, images or global memory), so a draw
    /// has effects beyond its render targets.
    [[nodiscard]] bool WritesMemory() const noexcept {
        const auto written = [](const auto& descriptors) {
            for (const auto& descriptor : descriptors) {
                if (descriptor.is_written) {
                    return true;
                }
            }
            return false;
        };
        for (const auto& info : stage_infos) {
            if (info.stores_global_memory || info.uses_global_increment ||
                written(info.storage_buffers_descriptors) ||
                written(info.image_buffer_descriptors) || written(info.image_descriptors)) {
                return true;
            }
        }
        return false;
    }

    /// Switch 2 task/mesh pipeline: drawn with vkCmdDrawMeshTasksEXT.
    [[nodiscard]] bool IsMeshPipeline() const noexcept {
        return stage_infos[0].is_task || stage_infos[0].is_mesh;
    }

    bool IsBound() const noexcept {
        return active_pipeline.load(std::memory_order_acquire) != VK_NULL_HANDLE;
    }
    GraphicsPipeline& operator=(GraphicsPipeline&&) noexcept = delete;
    GraphicsPipeline(GraphicsPipeline&&) noexcept = delete;

    GraphicsPipeline& operator=(const GraphicsPipeline&) = delete;
    GraphicsPipeline(const GraphicsPipeline&) = delete;

    void AddTransition(GraphicsPipeline* transition);

    bool Configure(bool is_indexed) {
        return configure_func(this, is_indexed);
    }

    /// True when a shader samples a texture whose handle arrives as a vertex attribute.
    [[nodiscard]] bool UsesAttributeHandle() const noexcept {
        return uses_attribute_handle;
    }

    /// True when this pipeline matches an Ocarina of Time tonemapping shader (profile-gated).
    [[nodiscard]] bool IsOotTonemapShader() const noexcept {
        return is_oot_tonemap_shader;
    }

    /// Handle bound to those textures by the next Configure.
    void SetAttributeHandle(u32 handle) noexcept {
        attribute_handle = handle;
    }

    [[nodiscard]] GraphicsPipeline* Next(const GraphicsPipelineCacheKey& current_key) noexcept {
        if (key == current_key) {
            return this;
        }
        const auto it{std::find(transition_keys.begin(), transition_keys.end(), current_key)};
        return it != transition_keys.end() ? transitions[std::distance(transition_keys.begin(), it)]
                                           : nullptr;
    }

    static constexpr std::chrono::milliseconds DEFAULT_BUILD_WAIT_TIMEOUT{5000};

    [[nodiscard]] bool IsBuilt() const noexcept {
        return is_built.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool HasPipeline() const noexcept {
        return IsBuilt() && active_pipeline.load(std::memory_order_acquire) != VK_NULL_HANDLE;
    }

    [[nodiscard]] bool WaitBuilt(std::chrono::microseconds timeout) noexcept {
        if (IsBuilt()) {
            return true;
        }
        std::unique_lock lock{build_mutex};
        return build_condvar.wait_for(lock, timeout, [this] {
            return is_built.load(std::memory_order_acquire);
        });
    }

    /// Waits on the GPU emulation thread (never on the Vulkan scheduler thread) for the pipeline
    /// to finish building, bounded by `timeout` and aborted early if the Vulkan device is lost.
    /// Returns true only when compilation finished and produced a valid VkPipeline handle.
    [[nodiscard]] bool WaitBuiltOnEmulationThread(
        std::chrono::milliseconds timeout = DEFAULT_BUILD_WAIT_TIMEOUT) noexcept {
        if (IsBuilt()) {
            return active_pipeline.load(std::memory_order_acquire) != VK_NULL_HANDLE;
        }
        return WaitBuiltOnEmulationThreadSlow(timeout);
    }

    /// A stage writes memory (storage buffers, images, global memory)
    [[nodiscard]] bool HasSideEffects() const noexcept {
        return has_side_effects;
    }

    /// True when the geometry shader claims its primitive (Shader::Info::uses_gs_scratch): each
    /// draw, and each instance, needs a generation of its own.
    [[nodiscard]] bool UsesGsScratch() const noexcept {
        return uses_gs_scratch;
    }

    [[nodiscard]] VkPipelineLayout Layout() const noexcept {
        return *pipeline_layout;
    }

    [[nodiscard]] u32 NumColorAttachments() const noexcept {
        u32 num{};
        for (u32 index = 0; index < Maxwell::NumRenderTargets; ++index) {
            const auto format{
                static_cast<Tegra::RenderTargetFormat>(key.state.color_formats[index])};
            if (format != Tegra::RenderTargetFormat::NONE) {
                num = index + 1;
            }
        }
        return num;
    }

    template <typename Spec>
    static auto MakeConfigureSpecFunc() {
        return [](GraphicsPipeline* pl, bool is_indexed) { return pl->ConfigureImpl<Spec>(is_indexed); };
    }

    void SetEngine(Tegra::Engines::Maxwell3D* maxwell3d_, Tegra::MemoryManager* gpu_memory_) {
        maxwell3d = maxwell3d_;
        gpu_memory = gpu_memory_;
    }

private:
    template <typename Spec>
    bool ConfigureImpl(bool is_indexed);

    bool WaitBuiltOnEmulationThreadSlow(std::chrono::milliseconds timeout) noexcept;

    bool ConfigureDraw(const RescalingPushConstant& rescaling,
                       const RenderAreaPushConstant& render_are);

    void MakePipeline(VkRenderPass render_pass, Common::ThreadWorker* worker_thread);

    void Validate();

    const GraphicsPipelineCacheKey key;
    Tegra::Engines::Maxwell3D* maxwell3d;
    Tegra::MemoryManager* gpu_memory;
    const Device& device;
    TextureCache& texture_cache;
    BufferCache& buffer_cache;
    vk::PipelineCache& pipeline_cache;
    Scheduler& scheduler;
    GuestDescriptorQueue& guest_descriptor_queue;
    DescriptorBufferRing& descriptor_buffer_ring;

    bool (*configure_func)(GraphicsPipeline*, bool){};

    std::vector<GraphicsPipelineCacheKey> transition_keys;
    std::vector<GraphicsPipeline*> transitions;

    std::array<vk::ShaderModule, NUM_STAGES> spv_modules;

    std::array<Shader::Info, NUM_STAGES> stage_infos;
    std::array<u32, 5> enabled_uniform_buffer_masks{};
    VideoCommon::UniformBufferSizes uniform_buffer_sizes{};
    u32 num_descriptor_entries{};
    size_t num_image_elements{};
    u32 num_textures{};
    u32 attribute_handle{};
    bool uses_attribute_handle{};
    bool fragment_has_color0_output{};
    bool has_side_effects{};
    bool uses_gs_scratch{};
    bool is_oot_tonemap_shader{false};

    vk::DescriptorSetLayout descriptor_set_layout;
    DescriptorAllocator descriptor_allocator;
    vk::PipelineLayout pipeline_layout;
    vk::DescriptorUpdateTemplate descriptor_update_template;
    // Sub-libraries must outlive fast-linked `pipeline` and `lto_pipeline` (NVIDIA binds sub-libraries directly).
    std::shared_ptr<vk::Pipeline> gpl_pre_rast;
    std::shared_ptr<vk::Pipeline> gpl_frag;
    vk::Pipeline pipeline;
    vk::Pipeline lto_pipeline;
    std::atomic<VkPipeline> active_pipeline{VK_NULL_HANDLE};
    GplLibraryCache* gpl_cache{};
    const CompileGate* compile_gate{};
    VideoCore::ShaderNotify* shader_notify{};

    DescriptorBufferLayout descriptor_buffer_layout;
    std::unique_ptr<DescriptorUpdateEntry[]> last_descriptor_payload;
    VkDeviceSize last_descriptor_buffer_offset{};
    u32 last_descriptor_buffer_chunk{};
    u64 last_descriptor_buffer_generation{};
    u64 last_descriptor_resource_signature{};
    u64 last_descriptor_payload_hash{};
    bool has_last_descriptor_payload{false};

    static constexpr size_t DESCRIPTOR_SET_CACHE_SIZE = 16;
    static constexpr u32 DESCRIPTOR_SET_CACHE_MAX_ENTRIES = 64;
    struct DescriptorSetCacheEntry {
        u64 payload_hash{};
        u64 resource_signature{};
        VkDescriptorSet set{VK_NULL_HANDLE};
        std::unique_ptr<DescriptorUpdateEntry[]> payload;
    };
    struct DescriptorSetReuseCache {
        u64 tick{};
        u64 epoch{};
        size_t count{};
        size_t cursor{};
        std::array<DescriptorSetCacheEntry, DESCRIPTOR_SET_CACHE_SIZE> entries{};
    };
    std::unique_ptr<DescriptorSetReuseCache> descriptor_set_cache;

    std::condition_variable build_condvar;
    std::mutex build_mutex;
    std::atomic_bool is_built{false};
    std::atomic_bool cancel_build{false};
    std::atomic<u32> active_tasks{0};
    bool uses_push_descriptor{false};
    bool uses_descriptor_buffer{false};
};

} // namespace Vulkan
