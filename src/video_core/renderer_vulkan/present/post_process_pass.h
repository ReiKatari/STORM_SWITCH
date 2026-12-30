// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <vector>

#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {

class Device;
struct Frame;
class MemoryAllocator;
class Scheduler;

/// Unified single-pass stackable post-processing pass (Issue #114).
/// Reads live Settings::values.post_proc_* values into push constants every frame
/// with zero pipeline rebuilds and zero GPU overhead when disabled or neutral.
class PostProcessPass final {
public:
    PostProcessPass() = default;
    ~PostProcessPass();

    PostProcessPass(const PostProcessPass&) = delete;
    PostProcessPass& operator=(const PostProcessPass&) = delete;

    /// True when post_proc_enabled is true and at least one of the 12 stack effects is non-neutral.
    [[nodiscard]] static bool IsStackActive() noexcept;

    /// Returns 0..1 independent CAS sharpening for filters without built-in FSR/SGSR/CAS sharpening.
    [[nodiscard]] static f32 EffectiveIndependentSharpness() noexcept;

    /// True when either the 12-effect stack or independent CAS sharpening is active.
    [[nodiscard]] static bool IsActive() noexcept;

    /// True when any offscreen source slots or pipeline objects are currently allocated.
    [[nodiscard]] bool HasAllocatedResources() const noexcept {
        return !slots.empty() || static_cast<bool>(pipeline);
    }

    /// Ensures the offscreen source target matches (extent, format, source_render_pass) so
    /// WindowAdaptPass can render directly into it with zero extra copy.
    struct SourceTarget {
        VkFramebuffer framebuffer{VK_NULL_HANDLE};
        VkExtent2D extent{};
    };
    [[nodiscard]] SourceTarget PrepareSourceTarget(const Device& device,
                                                   MemoryAllocator& memory_allocator,
                                                   size_t image_index, size_t image_count,
                                                   VkExtent2D extent, VkFormat format,
                                                   VkRenderPass source_render_pass);

    /// Executes the single fullscreen post-processing fragment pass reading from the prepared
    /// source Frame and writing directly into dst->framebuffer.
    /// `output_colorspace`: 0 = SDR sRGB, 1 = HDR10 BT.2020 ST.2084 PQ, 2 = scRGB Linear.
    void Apply(const Device& device, Scheduler& scheduler, size_t image_index, Frame* dst,
               u32 output_colorspace = 0);

    /// Releases cached Vulkan resources (called on resize, format change, or destruction).
    void Release();

private:
    struct SourceSlot {
        vk::Image image;
        vk::ImageView image_view;
        vk::Framebuffer framebuffer;
        VkDescriptorSet descriptor_set{VK_NULL_HANDLE};
        u32 width{};
        u32 height{};
        VkFormat format{VK_FORMAT_UNDEFINED};
        VkRenderPass source_render_pass{VK_NULL_HANDLE};
    };

    void EnsurePipeline(const Device& device, VkFormat format, size_t image_count);
    void EnsureSlotResources(const Device& device, MemoryAllocator& memory_allocator,
                             size_t image_index, VkExtent2D extent, VkFormat format,
                             VkRenderPass source_render_pass);

    vk::DescriptorSetLayout descriptor_set_layout;
    vk::DescriptorPool descriptor_pool;
    vk::PipelineLayout pipeline_layout;
    vk::Sampler sampler;
    vk::ShaderModule vertex_shader;
    vk::ShaderModule fragment_shader;
    vk::RenderPass render_pass;
    vk::Pipeline pipeline;

    VkFormat pipeline_format{VK_FORMAT_UNDEFINED};
    size_t pool_capacity{0};
    std::vector<SourceSlot> slots;
};

} // namespace Vulkan
