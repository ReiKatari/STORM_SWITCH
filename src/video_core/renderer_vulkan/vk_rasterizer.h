// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>

#include <boost/container/static_vector.hpp>

#include "common/common_types.h"
#include "common/settings.h"
#include "video_core/control/channel_state_cache.h"
#include "video_core/engines/maxwell_dma.h"
#include "video_core/host1x/gpu_device_memory_manager.h"
#include "video_core/oot_network.h"
#include "video_core/rasterizer_interface.h"
#include "video_core/renderer_vulkan/blit_image.h"
#include "video_core/renderer_vulkan/vk_buffer_cache.h"
#include "video_core/renderer_vulkan/vk_descriptor_buffer.h"
#include "video_core/renderer_vulkan/vk_descriptor_pool.h"
#include "video_core/renderer_vulkan/vk_fence_manager.h"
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
        const u64 base_id = title_id & ~0x1FFFULL;
        for (const u64 id : NEEDS_D24) {
            if (base_id == (id & ~0x1FFFULL)) {
                return true;
            }
        }
        return false;
    }

private:
    static constexpr const u64 NEEDS_D24[] = {
        0x01007EF00011E000ULL, // The Legend of Zelda: Breath of the Wild
        0x01006A800016E000ULL, // SSBU
        0x0100FF500E34A000ULL, // Xenoblade Chronicles: Definitive Edition
        0x0100E95004038000ULL, // XC2
        0x010074F013262000ULL, // Xenoblade Chronicles 3
        0x0100A6301214E000ULL, // FE:Engage
        0x0100F2C0115B6000ULL, // Zelda: Tears of the Kingdom
        0x01008CF01BAAC000ULL, // Zelda: Echoes of Wisdom
        0x01008CF01BA04000ULL, // Zelda: Echoes of Wisdom (Alt)
        0x01006BB00C6F0000ULL, // Zelda: Link's Awakening
        0x01002DA013484000ULL, // Zelda: Skyward Sword HD
        0x01000B900D8B0000ULL, // Cadence of Hyrule
        0x0100D7C000B02000ULL, // Luigi's Mansion 3
        0x0100D870045B6000ULL, // Luigi's Mansion 3 (Alt)
        0x0100DCA0064A6000ULL, // Luigi's Mansion 3 (Alt 2)
        0x010093801237C000ULL, // Metroid Dread
        0x01005AF00BA7A000ULL, // Metroid Dread (Alt)
        0x0100121014688000ULL, // Metroid Prime Remastered
        0x01006560184E6000ULL, // Mortal Kombat 1
        0x0100D2800D5C2000ULL, // Mortal Kombat 1 (Alt)
        0x01002EF01A316000ULL, // Brotato
        0x010089A0197E4000ULL, // Vampire Survivors
        0x0100307018934000ULL, // Signalis
        0x0100E65002BB8000ULL, // Stardew Valley
        0x01002FC00412C000ULL, // Little Nightmares
        0x010097100EDD6000ULL, // Little Nightmares II
        0x010066101A55A000ULL, // Little Nightmares III
        0x010042D00D900000ULL, // LEGO Star Wars: The Skywalker Saga
        0x0100CEA007D08000ULL, // Crypt of the NecroDancer
        0x0100BDA01AABC000ULL, // Rift of the NecroDancer
        0x0100D59022590000ULL, // Scott Pilgrim vs. The World
        0x010094D023A28000ULL, // Drill Core
        0x0100000000010000ULL, // Super Mario Odyssey
        0x010028600EBDA000ULL, // Super Mario 3D World + Bowser's Fury
        0x01004D701742A000ULL, // Paper Mario: The Thousand-Year Door
    };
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
    void UpdateDepthClampEnable(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateAlphaToCoverageEnable(Tegra::Engines::Maxwell3D::Regs& regs, GraphicsPipeline* pipeline);
    void UpdateAlphaToOneEnable(Tegra::Engines::Maxwell3D::Regs& regs, GraphicsPipeline* pipeline);
    void UpdateFrontFace(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateStencilOp(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateStencilTestEnable(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateLogicOp(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateBlending(Tegra::Engines::Maxwell3D::Regs& regs);
    void UpdateColorWriteEnable(Tegra::Engines::Maxwell3D::Regs& regs, GraphicsPipeline* pipeline);

    void UpdateVertexInput(Tegra::Engines::Maxwell3D::Regs& regs);
    std::array<u32, Tegra::Engines::Maxwell3D::Regs::NumVertexArrays> input_strides{};
    u32 input_stride_streams{};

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
    u32 last_dynamic_fb_width = 0;
    bool last_dynamic_fb_rescaled = false;
    VideoCommon::OotNetwork::BypassState oot_network_bypass;
    u64 current_title_id = 0;
    std::chrono::steady_clock::time_point last_tick_frame_time{};
    bool has_tick_frame_time{false};
};

} // namespace Vulkan
