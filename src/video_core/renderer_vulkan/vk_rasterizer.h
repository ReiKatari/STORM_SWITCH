// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <chrono>
#include <unordered_map>

#include <boost/container/static_vector.hpp>

#include "common/common_types.h"
#include "common/compat_registry.h"
#include "common/settings.h"
#include "video_core/control/channel_state_cache.h"
#include "video_core/engines/maxwell_dma.h"
#include "video_core/gpu_logging/gpu_logging.h"
#include "video_core/host1x/gpu_device_memory_manager.h"
#include "video_core/oot_network.h"
#include "video_core/rasterizer_interface.h"
#include "video_core/renderer_vulkan/blit_image.h"
#include "video_core/renderer_vulkan/vk_adaptive_vrs.h"
#include "video_core/renderer_vulkan/vk_buffer_cache.h"
#include "video_core/renderer_vulkan/vk_descriptor_buffer.h"
#include "video_core/renderer_vulkan/vk_descriptor_pool.h"
#include "video_core/renderer_vulkan/vk_fence_manager.h"
#include "video_core/renderer_vulkan/vk_indirect_draw_batcher.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h"
#include "video_core/renderer_vulkan/vk_query_cache.h"
#include "video_core/renderer_vulkan/vk_render_pass_cache.h"
#include "video_core/renderer_vulkan/vk_staging_buffer_pool.h"
#include "video_core/renderer_vulkan/vk_texture_cache.h"
#include "video_core/renderer_vulkan/vk_update_descriptor.h"
#include "video_core/vulkan_common/vulkan_memory_allocator.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Core {
class System;
}

namespace Core::Frontend {
class EmuWindow;
}

namespace Tegra {

namespace Engines {
class Maxwell3D;
}

} // namespace Tegra

namespace Vulkan {

struct FramebufferTextureInfo;

class StateTracker;

class AccelerateDMA : public Tegra::Engines::AccelerateDMAInterface {
public:
    explicit AccelerateDMA(BufferCache& buffer_cache, TextureCache& texture_cache,
                           Scheduler& scheduler);

    bool BufferCopy(GPUVAddr start_address, GPUVAddr end_address, u64 amount) override;

    bool BufferClear(GPUVAddr src_address, u64 amount, u32 value) override;

    bool ImageToBuffer(const Tegra::DMA::ImageCopy& copy_info, const Tegra::DMA::ImageOperand& src,
                       const Tegra::DMA::BufferOperand& dst) override;

    bool BufferToImage(const Tegra::DMA::ImageCopy& copy_info, const Tegra::DMA::BufferOperand& src,
                       const Tegra::DMA::ImageOperand& dst) override;

private:
    template <bool IS_IMAGE_UPLOAD>
    bool DmaBufferImageCopy(const Tegra::DMA::ImageCopy& copy_info,
                            const Tegra::DMA::BufferOperand& src,
                            const Tegra::DMA::ImageOperand& dst);

    BufferCache& buffer_cache;
    TextureCache& texture_cache;
    Scheduler& scheduler;
};

class RasterizerVulkan final : public VideoCore::RasterizerInterface,
                               protected VideoCommon::ChannelSetupCaches<VideoCommon::ChannelInfo> {
public:
    explicit RasterizerVulkan(Core::Frontend::EmuWindow& emu_window_, Tegra::GPU& gpu_,
                              Tegra::MaxwellDeviceMemoryManager& device_memory_,
                              const Device& device_, MemoryAllocator& memory_allocator_,
                              StateTracker& state_tracker_, Scheduler& scheduler_);
    ~RasterizerVulkan() override;

    void Draw(bool is_indexed, u32 instance_count) override;
    void DrawIndirect() override;
    void DrawTexture() override;
    void Clear(u32 layer_count) override;
    void DispatchCompute() override;
    void ResetCounter(VideoCommon::QueryType type) override;
    void Query(GPUVAddr gpu_addr, VideoCommon::QueryType type,
               VideoCommon::QueryPropertiesFlags flags, u32 payload, u32 subreport) override;
    void BindGraphicsUniformBuffer(size_t stage, u32 index, GPUVAddr gpu_addr, u32 size) override;
    void DisableGraphicsUniformBuffer(size_t stage, u32 index) override;
    void FlushAll() override;
    void FlushAndSnapshotForSaveState(
        std::vector<std::pair<DAddr, std::size_t>>& out_surface_ranges) override;
    void WaitIdleForLoadState() override;
    void InvalidateForLoadState(
        std::span<const std::pair<DAddr, std::size_t>> sequences) override;
    void FlushRegion(DAddr addr, u64 size,
                     VideoCommon::CacheType which = VideoCommon::CacheType::All) override;
    GpuWrittenList ReadGpuWrittenCommandList(DAddr addr, std::span<u8> out) override;
    void NoteGpuWrittenCommandListSynced(DAddr page) override;
    bool MustFlushRegion(DAddr addr, u64 size,
                         VideoCommon::CacheType which = VideoCommon::CacheType::All) override;
    VideoCore::RasterizerDownloadArea GetFlushArea(DAddr addr, u64 size) override;
    void InvalidateRegion(DAddr addr, u64 size,
                          VideoCommon::CacheType which = VideoCommon::CacheType::All) override;
    void InnerInvalidation(std::span<const std::pair<DAddr, std::size_t>> sequences) override;
    void OnCacheInvalidation(DAddr addr, u64 size) override;
    bool TryCacheInvalidation(DAddr addr, u64 size) override;
    bool OnCPUWrite(DAddr addr, u64 size) override;
    void InvalidateGPUCache() override;
    void UnmapMemory(DAddr addr, u64 size) override;
    void ModifyGPUMemory(size_t as_id, GPUVAddr addr, u64 size) override;
    void SignalFence(std::function<void()>&& func) override;
    void SyncOperation(std::function<void()>&& func) override;
    void SignalSyncPoint(u32 value) override;
    void SignalReference() override;
    void ReleaseFences(bool force = true) override;
    void FlushAndInvalidateRegion(
        DAddr addr, u64 size, VideoCommon::CacheType which = VideoCommon::CacheType::All) override;
    void WaitForIdle() override;
    void FragmentBarrier() override;
    void TiledCacheBarrier() override;
    void FlushCommands() override;
    void TickFrame() override;
    /// Issue #115: Drains deferred deletions, trims texture/buffer caches and staging buffers.
    /// Must only be called on the GPU/present thread.
    void FlushMemoryCaches();
    void SignalShutdownAsync() override;
    void CancelPendingAsyncWork() override;
    /// True while frame skipping drops the current frame's present.
    [[nodiscard]] bool FramePresentSkipped() const noexcept {
        return frame_present_skipped;
    }
    bool ApplyPendingResolutionChange();
    bool AccelerateConditionalRendering() override;
    VideoCommon::OotNetwork::BypassState* OotNetworkBypass() override;
    bool HasDrawTransformFeedback() override;
    bool AccelerateSurfaceCopy(const Tegra::Engines::Fermi2D::Surface& src,
                               const Tegra::Engines::Fermi2D::Surface& dst,
                               const Tegra::Engines::Fermi2D::Config& copy_config) override;
    bool AccelerateTemporalUpscale(const Tegra::Engines::Fermi2D::Surface& src,
                                   const Tegra::Engines::Fermi2D::Surface& dst,
                                   const Tegra::Engines::Fermi2D::Surface& motion_vectors,
                                   std::array<f32, 2> jitter,
                                   std::array<f32, 2> motion_scale,
                                   bool use_history = true) override;
    Tegra::Engines::AccelerateDMAInterface& AccessAccelerateDMA() override;
    void AccelerateInlineToMemory(GPUVAddr address, size_t copy_size,
                                  std::span<const u8> memory) override;
    void LoadDiskResources(u64 title_id, std::stop_token stop_loading,
                           const VideoCore::DiskResourceLoadCallback& callback) override;

    void InitializeChannel(Tegra::Control::ChannelState& channel) override;

    void BindChannel(Tegra::Control::ChannelState& channel) override;

    void ReleaseChannel(s32 channel_id) override;
    std::optional<FramebufferTextureInfo> AccelerateDisplay(const Tegra::FramebufferConfig& config,
                                                            VAddr framebuffer_addr,
                                                            u32 pixel_stride);


    [[nodiscard]] bool NeedsD24DepthFormat(u64 title_id = 0) const noexcept {
        if (title_id == 0) {
            title_id = current_title_id != 0 ? current_title_id : Settings::GetCurrentProgramID();
            if (title_id == 0) {
                title_id = Settings::values.current_program_id.GetValue();
            }
        }
        return Common::Compat::HasQuirk(title_id, Common::Compat::Quirk::ForceD24DepthFormat);
    }

private:
    static constexpr size_t MAX_TEXTURES = 192;
    static constexpr size_t MAX_IMAGES = 48;
    static constexpr size_t MAX_IMAGE_VIEWS = MAX_TEXTURES + MAX_IMAGES;

    static constexpr VkDeviceSize DEFAULT_BUFFER_SIZE = 4 * sizeof(float);

    template <typename Func>
    void PrepareDraw(bool is_indexed, Func&&);

    /// A stretch of a draw whose vertices all carry the same texture handle.
    struct AttributeHandleRun {
        u32 first;
        u32 count;
        u32 handle;
    };

    /// Splits the current draw wherever the texture handle carried in the vertex data changes.
    void CollectAttributeHandleRuns(bool is_indexed);

    std::vector<AttributeHandleRun> attribute_handle_runs;
    GraphicsPipeline* attribute_handle_pipeline{};
    bool split_attribute_handles{};

    void RefreshOotNetworkBypass() noexcept;
#if STORM_ENABLE_GPU_CALL_LOGGING
    void RefreshGpuCallLoggingFlag() noexcept;
#endif
    void TrackOotTonemappedImage(const GraphicsPipeline& pipeline);
    void FlushWork();

    /// Records the copies of the command list pages the work just recorded wrote and submits, so
    /// the GPU makes them now (BufferCache::Nx2CopyListPages).
    void SubmitNx2ListCopies();

    void UpdateDynamicStates(GraphicsPipeline* pipeline = nullptr);

    void HandleTransformFeedback();

    void UpdateViewportsState(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateScissorsState(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateDepthBias(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateBlendConstants(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateDepthBounds(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateStencilFaces(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateLineWidth(Tegra::Engines::Maxwell3D::Regs& regs);

    void UpdateCullMode(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateDepthBoundsTestEnable(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateDepthTestEnable(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateDepthWriteEnable(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateDepthCompareOp(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdatePrimitiveRestartEnable(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateRasterizerDiscardEnable(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateConservativeRasterizationMode(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateLineStippleEnable(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateLineStipple(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateLineRasterizationMode(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateDepthBiasEnable(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateLogicOpEnable(Tegra::Engines::Maxwell3D::Regs& regs);

    [[nodiscard]] static constexpr bool IsFloatRenderTargetFormat(
        Tegra::RenderTargetFormat format) noexcept {
        switch (format) {
        case Tegra::RenderTargetFormat::A16_FLOAT:
        case Tegra::RenderTargetFormat::A32_FLOAT:
        case Tegra::RenderTargetFormat::R16A16_FLOAT:
        case Tegra::RenderTargetFormat::R32A32_FLOAT:
        case Tegra::RenderTargetFormat::R32G32B32A32_FLOAT:
        case Tegra::RenderTargetFormat::R32G32B32X32_FLOAT:
        case Tegra::RenderTargetFormat::R16G16B16A16_FLOAT:
        case Tegra::RenderTargetFormat::R32G32_FLOAT:
        case Tegra::RenderTargetFormat::R16G16B16X16_FLOAT:
        case Tegra::RenderTargetFormat::R16G16_FLOAT:
        case Tegra::RenderTargetFormat::B10G11R11_FLOAT:
        case Tegra::RenderTargetFormat::R32_FLOAT:
        case Tegra::RenderTargetFormat::R16_FLOAT:
            return true;
        default:
            return false;
        }
    }

    [[nodiscard]] static constexpr bool HasFloatRenderTarget(
        const Tegra::Engines::Maxwell3D::Regs& regs) noexcept {
        const size_t rt_count = (std::min)(static_cast<size_t>(regs.rt_control.count),
                                           Tegra::Engines::Maxwell3D::Regs::NumRenderTargets);
        for (size_t i = 0; i < rt_count; ++i) {
            if (IsFloatRenderTargetFormat(regs.rt[i].format)) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] static bool HasTessellationStages(
        const GraphicsPipeline* pipeline, const Tegra::Engines::Maxwell3D::Regs& regs) noexcept {
        using ShaderType = Tegra::Engines::Maxwell3D::Regs::ShaderType;
        if (pipeline != nullptr) {
            return !pipeline->IsMeshPipeline() &&
                   (pipeline->Key().unique_hashes[static_cast<size_t>(
                        ShaderType::TessellationInit)] != 0 ||
                    pipeline->Key().unique_hashes[static_cast<size_t>(
                        ShaderType::Tessellation)] != 0);
        }
        return !regs.IsMeshEnabled() &&
               (regs.IsShaderConfigEnabled(ShaderType::TessellationInit) ||
                regs.IsShaderConfigEnabled(ShaderType::Tessellation));
    }

    [[nodiscard]] static VkImageSubresourceRange SubresourceRangeFromView(
        const ImageView& view) noexcept {
        auto range = view.range;
        if ((view.flags & VideoCommon::ImageViewFlagBits::Slice) !=
            VideoCommon::ImageViewFlagBits{}) {
            range.base.layer = 0;
            range.extent.layers = 1;
        }
        VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
        switch (VideoCore::Surface::GetFormatType(view.format)) {
        case VideoCore::Surface::SurfaceType::Depth:
            aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
            break;
        case VideoCore::Surface::SurfaceType::Stencil:
            aspect = VK_IMAGE_ASPECT_STENCIL_BIT;
            break;
        case VideoCore::Surface::SurfaceType::DepthStencil:
            aspect = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
            break;
        default:
            break;
        }
        return VkImageSubresourceRange{
            .aspectMask = aspect,
            .baseMipLevel = static_cast<u32>(range.base.level),
            .levelCount = range.extent.levels > 0 ? static_cast<u32>(range.extent.levels)
                                                  : VK_REMAINING_MIP_LEVELS,
            .baseArrayLayer = static_cast<u32>(range.base.layer),
            .layerCount = range.extent.layers > 0 ? static_cast<u32>(range.extent.layers)
                                                  : VK_REMAINING_ARRAY_LAYERS,
        };
    }
    void UpdateDepthClampEnable(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateAlphaToCoverageEnable(Tegra::Engines::Maxwell3D::Regs& regs, GraphicsPipeline* pipeline);
    void UpdateAlphaToOneEnable(Tegra::Engines::Maxwell3D::Regs& regs, GraphicsPipeline* pipeline);
    void UpdateFrontFace(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateStencilOp(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateStencilTestEnable(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateLogicOp(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateBlending(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateColorWriteEnable(Tegra::Engines::Maxwell3D::Regs& regs, GraphicsPipeline* pipeline);

    void UpdateVertexInput(Tegra::Engines::Maxwell3D::Regs& regs, const GraphicsPipeline* gp = nullptr);
    std::array<u32, Tegra::Engines::Maxwell3D::Regs::NumVertexArrays> input_strides{};
    u32 input_stride_streams{};
    u32 input_loads_mask{~0U};

    /// Frame skip state (Settings::values.frame_skip or EDEN_NX2_FRAMESKIP / EDEN_NX2_FRAMESKIP_AUTO).
    u64 frameskip_frame_counter = 0;
    u32 active_res_up_scale = 0;
    u32 active_res_down_shift = 0;
    bool frame_draws_skipped{};
    bool frame_clears_skipped{};
    bool frame_present_skipped{};
    u64 frameskip_dropped_draws = 0;
    u32 frameskip_logged_interval = 1;
    std::chrono::steady_clock::time_point frameskip_last_tick{};
    bool frameskip_previous_dropped{};
    bool frameskip_timed_from_dropped{};
    u64 frameskip_dropped_frames = 0;
    struct FrameskipTarget {
        u64 frame;
        bool drawn_frame_before;
    };
    std::unordered_map<u64, FrameskipTarget> frameskip_targets;
    bool frameskip_active{};
    bool FrameskipTargetsRepeat();

    Tegra::GPU& gpu;
    Tegra::MaxwellDeviceMemoryManager& device_memory;

    const Device& device;
    MemoryAllocator& memory_allocator;
    StateTracker& state_tracker;
    Scheduler& scheduler;

    StagingBufferPool staging_pool;
    DescriptorPool descriptor_pool;
    GuestDescriptorQueue guest_descriptor_queue;
    ComputePassDescriptorQueue compute_pass_descriptor_queue;
    DescriptorBufferRing descriptor_buffer_ring;
    BlitImageHelper blit_image;
    RenderPassCache render_pass_cache;

    TextureCacheRuntime texture_cache_runtime;
    TextureCache texture_cache;
    BufferCacheRuntime buffer_cache_runtime;
    BufferCache buffer_cache;
    QueryCacheRuntime query_cache_runtime;
    QueryCache query_cache;
    PipelineCache pipeline_cache;
    AccelerateDMA accelerate_dma;
    FenceManager fence_manager;

    vk::Event wfi_event;

    boost::container::static_vector<u32, MAX_IMAGE_VIEWS> image_view_indices;
    std::array<VideoCommon::ImageViewId, MAX_IMAGE_VIEWS> image_view_ids;
    boost::container::static_vector<VkSampler, MAX_TEXTURES> sampler_handles;

    u32 draw_counter = 0;
    bool mesh_draw{}; ///< the draw being prepared uses a task/mesh pipeline
    u32 last_dynamic_fb_height = 0;
    u64 last_vrs_key = ~u64{0};
    AdaptiveVrsController adaptive_vrs;
    IndirectDrawBatcher indirect_batcher;
    u32 last_dynamic_fb_width = 0;
    bool last_dynamic_fb_rescaled = false;
    u8 last_logic_op_enable = 2;
    VideoCommon::OotNetwork::BypassState oot_network_bypass;
    std::atomic<bool> oot_network_bypass_active{false};
#if STORM_ENABLE_GPU_CALL_LOGGING
    bool log_vulkan_calls_active{false};
#endif
    u64 current_title_id = 0;
    std::chrono::steady_clock::time_point last_tick_frame_time{};
    bool has_tick_frame_time{false};
};

} // namespace Vulkan
