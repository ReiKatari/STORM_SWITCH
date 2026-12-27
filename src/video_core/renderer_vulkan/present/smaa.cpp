// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2022 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <list>

#include "common/assert.h"
#include <ranges>

#include "video_core/renderer_vulkan/present/smaa.h"
#include "video_core/renderer_vulkan/present/util.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/smaa_area_tex.h"
#include "video_core/smaa_search_tex.h"
#include "video_core/vulkan_common/vulkan_device.h"

#include "video_core/host_shaders/smaa_blending_weight_calculation_frag_spv.h"
#include "video_core/host_shaders/smaa_blending_weight_calculation_vert_spv.h"
#include "video_core/host_shaders/smaa_edge_detection_frag_spv.h"
#include "video_core/host_shaders/smaa_edge_detection_vert_spv.h"
#include "video_core/host_shaders/smaa_neighborhood_blending_frag_spv.h"
#include "video_core/host_shaders/smaa_neighborhood_blending_vert_spv.h"

namespace Vulkan {

SMAA::SMAA(const Device& device, MemoryAllocator& allocator, size_t image_count, VkExtent2D extent)
    : m_allocator(allocator)
    , m_extent(extent)
    , m_image_count(u32(image_count))
{
    CreateImages(device);
    CreateRenderPasses(device);
    CreateSampler(device);
    CreateShaders(device);
    CreateDescriptorPool(device);
    CreateDescriptorSetLayouts(device);
    CreateDescriptorSets(device);
    CreatePipelineLayouts(device);
    CreatePipelines(device);
}

SMAA::~SMAA() = default;

void SMAA::CreateImages(const Device& device) {
    static constexpr VkExtent2D area_extent{AREATEX_WIDTH, AREATEX_HEIGHT};
    static constexpr VkExtent2D search_extent{SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT};

    m_static_images[Area] = CreateWrappedImage(m_allocator, area_extent, VK_FORMAT_R8G8_UNORM);
    m_static_images[Search] = CreateWrappedImage(m_allocator, search_extent, VK_FORMAT_R8_UNORM);

    m_static_image_views[Area] =
        CreateWrappedImageView(device, m_static_images[Area], VK_FORMAT_R8G8_UNORM);
    m_static_image_views[Search] =
        CreateWrappedImageView(device, m_static_images[Search], VK_FORMAT_R8_UNORM);

    m_intermediate_format = SelectPresentIntermediateFormat(device);
    // SMAA Blend pass stores right-edge weight in Alpha (.a); A2B10G10R10 only has 2 alpha bits.
    // Always keep >=8-bit alpha for Blend (R8G8B8A8_UNORM on TBDR/integrated, RGBA16F on discrete).
    const VkFormat blend_format =
        (m_intermediate_format == VK_FORMAT_A2B10G10R10_UNORM_PACK32)
            ? VK_FORMAT_R8G8B8A8_UNORM
            : m_intermediate_format;
    for (u32 i = 0; i < m_image_count; i++) {
        Images& images = m_dynamic_images.emplace_back();

        images.images[Blend] =
            CreateWrappedImage(m_allocator, m_extent, blend_format);
        images.images[Edges] = CreateWrappedImage(m_allocator, m_extent, VK_FORMAT_R16G16_SFLOAT);
        images.images[Output] =
            CreateWrappedImage(m_allocator, m_extent, m_intermediate_format);

        images.image_views[Blend] =
            CreateWrappedImageView(device, images.images[Blend], blend_format);
        images.image_views[Edges] =
            CreateWrappedImageView(device, images.images[Edges], VK_FORMAT_R16G16_SFLOAT);
        images.image_views[Output] =
            CreateWrappedImageView(device, images.images[Output], m_intermediate_format);
    }
}

void SMAA::CreateRenderPasses(const Device& device) {
    const VkFormat blend_format =
        (m_intermediate_format == VK_FORMAT_A2B10G10R10_UNORM_PACK32)
            ? VK_FORMAT_R8G8B8A8_UNORM
            : m_intermediate_format;
    m_renderpasses[EdgeDetection] = CreateWrappedRenderPass(device, VK_FORMAT_R16G16_SFLOAT);
    m_renderpasses[BlendingWeightCalculation] =
        CreateWrappedRenderPass(device, blend_format);
    m_renderpasses[NeighborhoodBlending] =
        CreateWrappedRenderPass(device, m_intermediate_format);

    for (auto& images : m_dynamic_images) {
        images.framebuffers[EdgeDetection] = CreateWrappedFramebuffer(
            device, m_renderpasses[EdgeDetection], images.image_views[Edges], m_extent);

        images.framebuffers[BlendingWeightCalculation] =
            CreateWrappedFramebuffer(device, m_renderpasses[BlendingWeightCalculation],
                                     images.image_views[Blend], m_extent);

        images.framebuffers[NeighborhoodBlending] = CreateWrappedFramebuffer(
            device, m_renderpasses[NeighborhoodBlending], images.image_views[Output], m_extent);
    }
}

void SMAA::CreateSampler(const Device& device) {
    m_sampler = CreateWrappedSampler(device);
}

void SMAA::CreateShaders(const Device& device) {
    // These match the order of the SMAAStage enum
    static constexpr std::array vert_shader_sources{
        ARRAY_TO_SPAN(SMAA_EDGE_DETECTION_VERT_SPV),
        ARRAY_TO_SPAN(SMAA_BLENDING_WEIGHT_CALCULATION_VERT_SPV),
        ARRAY_TO_SPAN(SMAA_NEIGHBORHOOD_BLENDING_VERT_SPV),
    };
    static constexpr std::array frag_shader_sources{
        ARRAY_TO_SPAN(SMAA_EDGE_DETECTION_FRAG_SPV),
        ARRAY_TO_SPAN(SMAA_BLENDING_WEIGHT_CALCULATION_FRAG_SPV),
        ARRAY_TO_SPAN(SMAA_NEIGHBORHOOD_BLENDING_FRAG_SPV),
    };

    for (size_t i = 0; i < MaxSMAAStage; i++) {
        m_vertex_shaders[i] = CreateWrappedShaderModule(device, vert_shader_sources[i]);
        m_fragment_shaders[i] = CreateWrappedShaderModule(device, frag_shader_sources[i]);
    }
}

void SMAA::CreateDescriptorPool(const Device& device) {
    // Edge detection: 1 descriptor
    // Blending weight calculation: 3 descriptors
    // Neighborhood blending: 2 descriptors

    // 6 descriptors, 3 descriptor sets per image
    m_descriptor_pool = CreateWrappedDescriptorPool(device, 6 * m_image_count, 3 * m_image_count);
}

void SMAA::CreateDescriptorSetLayouts(const Device& device) {
    m_descriptor_set_layouts[EdgeDetection] =
        CreateWrappedDescriptorSetLayout(device, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER});
    m_descriptor_set_layouts[BlendingWeightCalculation] =
        CreateWrappedDescriptorSetLayout(device, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                    VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                    VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER});
    m_descriptor_set_layouts[NeighborhoodBlending] =
        CreateWrappedDescriptorSetLayout(device, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                    VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER});
}

void SMAA::CreateDescriptorSets(const Device& device) {
    std::vector<VkDescriptorSetLayout> layouts(m_descriptor_set_layouts.size());
    std::ranges::transform(m_descriptor_set_layouts, layouts.begin(),
                           [](auto& layout) { return *layout; });

    for (auto& images : m_dynamic_images) {
        images.descriptor_sets = CreateWrappedDescriptorSets(m_descriptor_pool, layouts);
    }
}

void SMAA::CreatePipelineLayouts(const Device& device) {
    for (size_t i = 0; i < MaxSMAAStage; i++) {
        m_pipeline_layouts[i] = CreateWrappedPipelineLayout(device, m_descriptor_set_layouts[i]);
    }
}

void SMAA::CreatePipelines(const Device& device) {
    for (size_t i = 0; i < MaxSMAAStage; i++) {
        m_pipelines[i] =
            CreateWrappedPipeline(device, m_renderpasses[i], m_pipeline_layouts[i],
                                  std::tie(m_vertex_shaders[i], m_fragment_shaders[i]));
    }
}

void SMAA::UpdateDescriptorSets(const Device& device, VkImageView image_view, size_t image_index) {
    Images& images = m_dynamic_images[image_index];
    const std::array<VkDescriptorImageInfo, 6> image_infos{{
        {.sampler = *m_sampler, .imageView = image_view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL},
        {.sampler = *m_sampler, .imageView = *images.image_views[Edges], .imageLayout = VK_IMAGE_LAYOUT_GENERAL},
        {.sampler = *m_sampler, .imageView = *m_static_image_views[Area], .imageLayout = VK_IMAGE_LAYOUT_GENERAL},
        {.sampler = *m_sampler, .imageView = *m_static_image_views[Search], .imageLayout = VK_IMAGE_LAYOUT_GENERAL},
        {.sampler = *m_sampler, .imageView = image_view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL},
        {.sampler = *m_sampler, .imageView = *images.image_views[Blend], .imageLayout = VK_IMAGE_LAYOUT_GENERAL},
    }};
    const auto make_write = [](VkDescriptorSet set, u32 binding, const VkDescriptorImageInfo& info) {
        return VkWriteDescriptorSet{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .pNext = nullptr,
            .dstSet = set,
            .dstBinding = binding,
            .dstArrayElement = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &info,
            .pBufferInfo = nullptr,
            .pTexelBufferView = nullptr,
        };
    };
    const std::array<VkWriteDescriptorSet, 6> updates{{
        make_write(images.descriptor_sets[EdgeDetection], 0, image_infos[0]),
        make_write(images.descriptor_sets[BlendingWeightCalculation], 0, image_infos[1]),
        make_write(images.descriptor_sets[BlendingWeightCalculation], 1, image_infos[2]),
        make_write(images.descriptor_sets[BlendingWeightCalculation], 2, image_infos[3]),
        make_write(images.descriptor_sets[NeighborhoodBlending], 0, image_infos[4]),
        make_write(images.descriptor_sets[NeighborhoodBlending], 1, image_infos[5]),
    }};
    device.GetLogical().UpdateDescriptorSets(updates, {});
}

void SMAA::UploadImages(const Device& device, Scheduler& scheduler) {
    if (m_images_ready) {
        return;
    }

    static constexpr VkExtent2D area_extent{AREATEX_WIDTH, AREATEX_HEIGHT};
    static constexpr VkExtent2D search_extent{SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT};

    UploadImage(device, m_allocator, scheduler, m_static_images[Area], area_extent,
                VK_FORMAT_R8G8_UNORM, ARRAY_TO_SPAN(areaTexBytes));
    UploadImage(device, m_allocator, scheduler, m_static_images[Search], search_extent,
                VK_FORMAT_R8_UNORM, ARRAY_TO_SPAN(searchTexBytes));

    std::vector<VkImage> images_to_clear;
    images_to_clear.reserve(m_dynamic_images.size() * MaxDynamicImage);
    for (const auto& images : m_dynamic_images) {
        for (size_t i = 0; i < MaxDynamicImage; i++) {
            images_to_clear.push_back(*images.images[i]);
        }
    }
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([images_to_clear = std::move(images_to_clear)](vk::CommandBuffer cmdbuf) {
        for (const VkImage img : images_to_clear) {
            ClearColorImage(cmdbuf, img);
        }
        const VkMemoryBarrier barrier{
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
        };
        cmdbuf.PipelineBarrier(
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
            barrier);
    });

    m_images_ready = true;
}

void SMAA::Draw(const Device& device, Scheduler& scheduler, size_t image_index, VkImage* inout_image, VkImageView* inout_image_view) {
    Images& images = m_dynamic_images[image_index];

    VkImage input_image = *inout_image;
    VkImage output_image = *images.images[Output];
    VkImage edges_image = *images.images[Edges];
    VkImage blend_image = *images.images[Blend];

    VkDescriptorSet edge_detection_descriptor_set = images.descriptor_sets[EdgeDetection];
    VkDescriptorSet blending_weight_calculation_descriptor_set =
        images.descriptor_sets[BlendingWeightCalculation];
    VkDescriptorSet neighborhood_blending_descriptor_set =
        images.descriptor_sets[NeighborhoodBlending];

    VkFramebuffer edge_detection_framebuffer = *images.framebuffers[EdgeDetection];
    VkFramebuffer blending_weight_calculation_framebuffer =
        *images.framebuffers[BlendingWeightCalculation];
    VkFramebuffer neighborhood_blending_framebuffer = *images.framebuffers[NeighborhoodBlending];

    UploadImages(device, scheduler);
    UpdateDescriptorSets(device, *inout_image_view, image_index);

    const VkRenderPass rp_edge = *m_renderpasses[EdgeDetection];
    const VkRenderPass rp_blend = *m_renderpasses[BlendingWeightCalculation];
    const VkRenderPass rp_neigh = *m_renderpasses[NeighborhoodBlending];
    const VkPipeline pipe_edge = *m_pipelines[EdgeDetection];
    const VkPipeline pipe_blend = *m_pipelines[BlendingWeightCalculation];
    const VkPipeline pipe_neigh = *m_pipelines[NeighborhoodBlending];
    const VkPipelineLayout layout_edge = *m_pipeline_layouts[EdgeDetection];
    const VkPipelineLayout layout_blend = *m_pipeline_layouts[BlendingWeightCalculation];
    const VkPipelineLayout layout_neigh = *m_pipeline_layouts[NeighborhoodBlending];
    const VkExtent2D extent = m_extent;

    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([=](vk::CommandBuffer cmdbuf) {
        TransitionImageLayout(cmdbuf, input_image, VK_IMAGE_LAYOUT_GENERAL);
        TransitionImageLayout(cmdbuf, edges_image, VK_IMAGE_LAYOUT_GENERAL);
        BeginRenderPass(cmdbuf, rp_edge, edge_detection_framebuffer, extent);
        cmdbuf.BindPipeline(VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_edge);
        cmdbuf.BindDescriptorSets(VK_PIPELINE_BIND_POINT_GRAPHICS, layout_edge, 0,
                                  edge_detection_descriptor_set, {});
        cmdbuf.Draw(3, 1, 0, 0);
        cmdbuf.EndRenderPass();

        TransitionImageLayout(cmdbuf, edges_image, VK_IMAGE_LAYOUT_GENERAL);
        TransitionImageLayout(cmdbuf, blend_image, VK_IMAGE_LAYOUT_GENERAL);
        BeginRenderPass(cmdbuf, rp_blend, blending_weight_calculation_framebuffer, extent);
        cmdbuf.BindPipeline(VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_blend);
        cmdbuf.BindDescriptorSets(VK_PIPELINE_BIND_POINT_GRAPHICS, layout_blend, 0,
                                  blending_weight_calculation_descriptor_set, {});
        cmdbuf.Draw(3, 1, 0, 0);
        cmdbuf.EndRenderPass();

        TransitionImageLayout(cmdbuf, blend_image, VK_IMAGE_LAYOUT_GENERAL);
        TransitionImageLayout(cmdbuf, output_image, VK_IMAGE_LAYOUT_GENERAL);
        BeginRenderPass(cmdbuf, rp_neigh, neighborhood_blending_framebuffer, extent);
        cmdbuf.BindPipeline(VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_neigh);
        cmdbuf.BindDescriptorSets(VK_PIPELINE_BIND_POINT_GRAPHICS, layout_neigh, 0,
                                  neighborhood_blending_descriptor_set, {});
        cmdbuf.Draw(3, 1, 0, 0);
        cmdbuf.EndRenderPass();
        TransitionImageLayout(cmdbuf, output_image, VK_IMAGE_LAYOUT_GENERAL);
    });

    *inout_image = *images.images[Output];
    *inout_image_view = *images.image_views[Output];
}

} // namespace Vulkan
