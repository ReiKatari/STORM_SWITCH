// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <type_traits>
#include <ankerl/unordered_dense.h>
#include <vector>

#include "common/cityhash.h"
#include "common/common_types.h"
#include "common/settings.h"
#include "common/thread_worker.h"
#include "shader_recompiler/environment.h"
#include "shader_recompiler/frontend/ir/basic_block.h"
#include "shader_recompiler/frontend/ir/value.h"
#include "shader_recompiler/frontend/maxwell/control_flow.h"
#include "shader_recompiler/host_translate_info.h"
#include "shader_recompiler/object_pool.h"
#include "shader_recompiler/profile.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/host1x/gpu_device_memory_manager.h"
#include "video_core/renderer_vulkan/fixed_pipeline_state.h"
#include "video_core/renderer_vulkan/vk_buffer_cache.h"
#include "video_core/renderer_vulkan/vk_compute_pipeline.h"
#include "video_core/renderer_vulkan/vk_graphics_pipeline.h"
#include "video_core/renderer_vulkan/vk_idle_shader_warmup.h"
#include "video_core/renderer_vulkan/vk_texture_cache.h"
#include "video_core/shader_cache.h"

namespace Core {
class System;
}

namespace Shader::IR {
struct Program;
}

namespace VideoCore {
class ShaderNotify;
}

namespace Vulkan {

using Maxwell = Tegra::Engines::Maxwell3D::Regs;

struct ComputePipelineCacheKey {
    u64 unique_hash;
    u32 shared_memory_size;
    std::array<u32, 3> workgroup_size;

    size_t Hash() const noexcept;

    bool operator==(const ComputePipelineCacheKey& rhs) const noexcept;

    bool operator!=(const ComputePipelineCacheKey& rhs) const noexcept {
        return !operator==(rhs);
    }
};
static_assert(std::has_unique_object_representations_v<ComputePipelineCacheKey>);
static_assert(std::is_trivially_copyable_v<ComputePipelineCacheKey>);
static_assert(std::is_trivially_constructible_v<ComputePipelineCacheKey>);

} // namespace Vulkan

namespace std {

template <>
struct hash<Vulkan::ComputePipelineCacheKey> {
    size_t operator()(const Vulkan::ComputePipelineCacheKey& k) const noexcept {
        return k.Hash();
    }
};

} // namespace std

namespace Vulkan {

class ComputePipeline;
class DescriptorPool;
class Device;
class PipelineStatistics;
class RenderPassCache;
class Scheduler;

using VideoCommon::ShaderInfo;

struct ShaderPools {
    void ReleaseContents() {
        flow_block.ReleaseContents();
        block.ReleaseContents();
        inst.ReleaseContents();
    }

    Shader::ObjectPool<Shader::IR::Inst> inst{8192};
    Shader::ObjectPool<Shader::IR::Block> block{32};
    Shader::ObjectPool<Shader::Maxwell::Flow::Block> flow_block{32};
};

class PipelineCache : public VideoCommon::ShaderCache {
public:
    explicit PipelineCache(Tegra::MaxwellDeviceMemoryManager& device_memory_, const Device& device,
                           Scheduler& scheduler, DescriptorPool& descriptor_pool,
                           GuestDescriptorQueue& guest_descriptor_queue,
                           DescriptorBufferRing& descriptor_buffer_ring,
                           RenderPassCache& render_pass_cache, BufferCache& buffer_cache,
                           TextureCache& texture_cache, VideoCore::ShaderNotify& shader_notify_);
    ~PipelineCache();

    [[nodiscard]] GraphicsPipeline* CurrentGraphicsPipeline(bool is_indexed = false,
                                                            bool skip_unbuilt = false);

    [[nodiscard]] ComputePipeline* CurrentComputePipeline(u64& native_key);

    [[nodiscard]] bool SkipUnbuiltDispatch(ComputePipeline& pipeline,
                                           bool outputs_hold_gpu_data) noexcept;

    [[nodiscard]] bool WaitComputePipelineBuilt(ComputePipeline& pipeline) const noexcept;

    void LoadDiskResources(u64 title_id, std::stop_token stop_loading,
                           const VideoCore::DiskResourceLoadCallback& callback);

    void HandleLiveResolutionChange();

    void NotifyFrameTimeMs(double frame_time_ms);

    void TrimMemory();

    void ResetNativeWaitBudget() noexcept {
#ifdef __ANDROID__
        native_wait_budget_us = has_graphics_pipeline_library ? 5000 : 6000;
#else
        native_wait_budget_us = has_graphics_pipeline_library ? 24000 : 20000;
#endif
        native_wait_used_us = 0;
        frame_mandatory_wait_budget_us = 2'000'000;
        has_presented_native_frame = true;
    }

private:
    [[nodiscard]] bool WaitGraphicsPipelineBuilt(GraphicsPipeline* pipeline) const noexcept;
    [[nodiscard]] GraphicsPipeline* CurrentGraphicsPipelineSlowPath(bool is_indexed = false,
                                                                    bool skip_unbuilt = false);

    [[nodiscard]] GraphicsPipeline* BuiltPipeline(GraphicsPipeline* pipeline, u32 draw_size,
                                                  bool skip_unbuilt = false) const noexcept;

    std::unique_ptr<GraphicsPipeline> CreateGraphicsPipeline(bool* shader_failed = nullptr);

    std::unique_ptr<GraphicsPipeline> CreateGraphicsPipeline(
        ShaderPools& pools, const GraphicsPipelineCacheKey& key,
        std::span<Shader::Environment* const> envs, PipelineStatistics* statistics,
        bool build_in_parallel, bool* shader_failed = nullptr, bool is_file_env = false);

    std::unique_ptr<ComputePipeline> CreateComputePipeline(const ComputePipelineCacheKey& key,
                                                           const ShaderInfo* shader);

    std::unique_ptr<ComputePipeline> CreateComputePipeline(ShaderPools& pools,
                                                           const ComputePipelineCacheKey& key,
                                                           Shader::Environment& env,
                                                           PipelineStatistics* statistics,
                                                           bool build_in_parallel,
                                                           bool is_file_env = false);

    bool SerializeVulkanPipelineCache(const std::filesystem::path& filename,
                                      const vk::PipelineCache& pipeline_cache, u32 cache_version);

    vk::PipelineCache LoadVulkanPipelineCache(const std::filesystem::path& filename,
                                              u32 expected_cache_version,
                                              bool* loaded_from_disk = nullptr);

    void QueueVulkanPipelineCacheFlush();

    const Device& device;
    Scheduler& scheduler;
    DescriptorPool& descriptor_pool;
    GuestDescriptorQueue& guest_descriptor_queue;
    DescriptorBufferRing& descriptor_buffer_ring;
    RenderPassCache& render_pass_cache;
    BufferCache& buffer_cache;
    TextureCache& texture_cache;
    VideoCore::ShaderNotify& shader_notify;
    bool use_asynchronous_shaders{};
    bool use_vulkan_pipeline_cache{};
    bool has_graphics_pipeline_library{};

    GraphicsPipelineCacheKey graphics_key{};
    GraphicsPipeline* current_pipeline{};

    mutable std::mutex cache_mutex;
    mutable std::mutex compute_cache_mutex;
    mutable std::mutex spirv_cache_mutex;
    struct CompiledGraphicsSpirvKey {
        std::array<u64, Maxwell::MaxShaderProgram> unique_hashes{};
        std::array<u64, 2> attribute_types{};
        u32 topology{};
        u32 point_size{};
        u32 alpha_test_ref{};
        u32 flags{};
        u32 res_flags{};
        u32 nx2_abi_compat{};
        u32 driver_id{};
        u32 driver_version{};

        bool operator==(const CompiledGraphicsSpirvKey&) const noexcept = default;
    };
    static_assert(std::has_unique_object_representations_v<CompiledGraphicsSpirvKey>);
    struct CompiledGraphicsSpirvKeyHash {
        size_t operator()(const CompiledGraphicsSpirvKey& k) const noexcept {
            return static_cast<size_t>(
                Common::CityHash64(reinterpret_cast<const char*>(&k), sizeof(k)));
        }
    };
    struct CompiledGraphicsSpirvEntry {
        std::array<std::vector<u32>, Maxwell::MaxShaderStage> spirv;
        std::array<Shader::Info, Maxwell::MaxShaderStage> infos;
        std::array<Shader::EnvSnapshot, Maxwell::MaxShaderProgram> env_snapshots;
        std::array<VideoCommon::NativeEnvExtra, Maxwell::MaxShaderProgram> native_extras;
        u32 active_stage_mask{};
    };
    ankerl::unordered_dense::map<CompiledGraphicsSpirvKey,
                                 std::shared_ptr<const CompiledGraphicsSpirvEntry>,
                                 CompiledGraphicsSpirvKeyHash>
        compiled_spirv_cache;
    std::deque<CompiledGraphicsSpirvKey> compiled_spirv_order;
    struct CompiledComputeSpirvEntry {
        std::vector<u32> spirv;
        Shader::Info info;
        Shader::EnvSnapshot env_snapshot;
        VideoCommon::NativeEnvExtra native_extra;
    };
    struct RuntimeComputePipelineKey {
        ComputePipelineCacheKey key{};
        u32 fix_bloom_effects{};
        u32 nx2_abi_compat{};
        u32 driver_id{};
        u32 driver_version{};

        bool operator==(const RuntimeComputePipelineKey&) const noexcept = default;
    };
    static_assert(std::has_unique_object_representations_v<RuntimeComputePipelineKey>);
    [[nodiscard]] RuntimeComputePipelineKey MakeRuntimeComputeKey(
        const ComputePipelineCacheKey& key, u32 fix_bloom_effects,
        u32 nx2_abi_compat) const noexcept;
    struct RuntimeComputePipelineKeyHash {
        size_t operator()(const RuntimeComputePipelineKey& k) const noexcept {
            return static_cast<size_t>(
                Common::CityHash64(reinterpret_cast<const char*>(&k), sizeof(k)));
        }
    };
    ankerl::unordered_dense::map<RuntimeComputePipelineKey,
                                 std::shared_ptr<const CompiledComputeSpirvEntry>,
                                 RuntimeComputePipelineKeyHash>
        compiled_compute_spirv_cache;
    std::deque<RuntimeComputePipelineKey> compiled_compute_spirv_order;
    mutable CompileGate compile_gate;
    GplLibraryCache gpl_library_cache;
    RuntimeComputePipelineKey last_compute_key{};
    ComputePipeline* last_compute_pipeline{};
    bool has_last_compute_pipeline{false};
    ankerl::unordered_dense::map<RuntimeComputePipelineKey, std::unique_ptr<ComputePipeline>,
                                 RuntimeComputePipelineKeyHash>
        compute_cache;
    ankerl::unordered_dense::map<GraphicsPipelineCacheKey, std::unique_ptr<GraphicsPipeline>> graphics_cache;
    ankerl::unordered_dense::set<GraphicsPipelineCacheKey> failed_graphics_keys;
    ankerl::unordered_dense::set<GraphicsPipelineCacheKey> serialized_graphics_keys;
    ankerl::unordered_dense::set<ComputePipelineCacheKey> serialized_compute_keys;

    ShaderPools main_pools;

    Shader::Profile profile;
    Shader::HostTranslateInfo host_info;

    std::filesystem::path pipeline_cache_filename;
    std::filesystem::path mesh_pipeline_cache_filename;

    std::filesystem::path vulkan_pipeline_cache_filename;
    mutable std::mutex vulkan_pipeline_cache_mutex;
    vk::PipelineCache vulkan_pipeline_cache;
    size_t pipelines_since_flush{};
    std::atomic<s64> last_flush_ns{0};
    std::atomic<size_t> last_cache_size{};
    std::atomic_bool flush_in_flight{};
    std::atomic_bool pipeline_cache_dirty{false};

    Common::ThreadWorker workers;
    IdleShaderWarmup idle_warmup;
    size_t base_worker_count{1};
    size_t max_worker_capacity{1};
    double ema_frame_time_ms{16.67};
    u64 prev_cpu_idle_ticks{0};
    u64 prev_cpu_total_ticks{0};
    std::chrono::steady_clock::time_point last_worker_adjust_time{};
    Common::ThreadWorker serialization_thread;
    DynamicFeatures dynamic_features;
    u32 last_res_up_scale{Settings::values.resolution_info.up_scale};
    u32 last_res_down_shift{Settings::values.resolution_info.down_shift};
    mutable s64 native_wait_budget_us{8000};
    mutable s64 native_wait_used_us{0};
    mutable s64 frame_mandatory_wait_budget_us{2'000'000};
    bool has_presented_native_frame{false};
};

} // namespace Vulkan
