// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cmath>

#include "common/common_types.h"
#include "common/div_ceil.h"
#include "common/settings.h"

//#include "video_core/sgsr.h"
#include "video_core/host_shaders/sgsr1_shader_mobile_frag_spv.h"
#include "video_core/host_shaders/sgsr1_shader_mobile_edge_direction_frag_spv.h"
#include "video_core/host_shaders/sgsr1_shader_vert_spv.h"
#include "video_core/renderer_vulkan/present/fsr2.h"
#include "video_core/renderer_vulkan/present/sgsr.h"
#include "video_core/renderer_vulkan/present/util.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/vulkan_common/vulkan_device.h"

namespace Vulkan {

using PushConstants = std::array<u32, 4 + 2 + 1>;

SGSR::SGSR(const Device& device, MemoryAllocator& memory_allocator, size_t image_count, VkExtent2D extent, bool edge_dir)
    : m_memory_allocator{memory_allocator}
    , m_image_count{image_count}
    , m_extent{extent}
    , m_edge_dir{edge_dir}
{
    // Not finished yet initializing at ctor time?
    // Use 32-bpp intermediate on TBDR/mobile GPUs to halve memory bandwidth vs RGBA16F.
    VkFormat intermediate_format = VK_FORMAT_R16G16B16A16_SFLOAT;
    if (device.IsTileBasedGpu() || device.IsIntegrated()) {
        const VkFormatFeatureFlags req =
            VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
            VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
        const auto supports = [&](VkFormat fmt) {
            const auto props = device.GetPhysical().GetFormatProperties(fmt);
            return (props.optimalTilingFeatures & req) == req;
        };
        const bool legacy_mali = device.IsMali() && !device.IsMalisx2();
        if (!legacy_mali && supports(VK_FORMAT_A2B10G10R10_UNORM_PACK32)) {
            intermediate_format = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
        } else if (supports(VK_FORMAT_R8G8B8A8_UNORM)) {
            intermediate_format = VK_FORMAT_R8G8B8A8_UNORM;
        }
    }
    m_dynamic_images.resize(m_image_count);
    for (auto& images : m_dynamic_images) {
        images.image = CreateWrappedImage(m_memory_allocator, m_extent, intermediate_format);
        images.image_view = CreateWrappedImageView(device, images.image, intermediate_format);
    }

    m_renderpass = CreateWrappedRenderPass(device, intermediate_format);
    for (auto& images : m_dynamic_images)
        images.framebuffer = CreateWrappedFramebuffer(device, m_renderpass, images.image_view, m_extent);

    m_sampler = CreateBilinearSampler(device);
    m_vert_shader = BuildShader(device, SGSR1_SHADER_VERT_SPV);
    m_stage_shader = m_edge_dir
        ? BuildShader(device, SGSR1_SHADER_MOBILE_EDGE_DIRECTION_FRAG_SPV)
        : BuildShader(device, SGSR1_SHADER_MOBILE_FRAG_SPV);
    // 2 descriptors, 2 descriptor sets per invocation
    m_descriptor_pool = CreateWrappedDescriptorPool(device,  m_image_count, m_image_count);
    m_descriptor_set_layout = CreateWrappedDescriptorSetLayout(device, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER});

    VkDescriptorSetLayout layout = *m_descriptor_set_layout;
    for (auto& images : m_dynamic_images)
        images.descriptor_sets = CreateWrappedDescriptorSets(m_descriptor_pool, layout);

    const VkPushConstantRange range{
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(PushConstants),
    };
    VkPipelineLayoutCreateInfo ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .setLayoutCount = 1,
        .pSetLayouts = m_descriptor_set_layout.address(),
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &range,
    };
    m_pipeline_layout = device.GetLogical().CreatePipelineLayout(ci);
    m_stage_pipeline = CreateWrappedPipeline(device, m_renderpass, m_pipeline_layout, std::tie(m_vert_shader, m_stage_shader));
}

void SGSR::UpdateDescriptorSets(const Device& device, VkImageView image_view, size_t image_index) {
    Images& images = m_dynamic_images[image_index];
    const VkDescriptorImageInfo image_info{
        .sampler = *m_sampler,
        .imageView = image_view,
        .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
    };
    const VkWriteDescriptorSet update{
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .pNext = nullptr,
        .dstSet = images.descriptor_sets[0],
        .dstBinding = 0,
        .dstArrayElement = 0,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &image_info,
        .pBufferInfo = nullptr,
        .pTexelBufferView = nullptr,
    };
    device.GetLogical().UpdateDescriptorSets(std::span{&update, 1}, {});
}

void SGSR::UploadImages(const Device& device, Scheduler& scheduler) {
    if (!m_images_ready) {
        m_images_ready = true;
        std::vector<VkImage> images_to_clear;
        images_to_clear.reserve(m_dynamic_images.size());
        for (const auto& image : m_dynamic_images) {
            images_to_clear.push_back(*image.image);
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
    }
}

VkImageView SGSR::Draw(const Device& device, Scheduler& scheduler, size_t image_index, VkImage source_image, VkImageView source_image_view, VkExtent2D input_image_extent, const Common::Rectangle<f32>& crop_rect) {
    Images& images = m_dynamic_images[image_index];
    auto const output_image = *images.image;
    auto const descriptor_set = images.descriptor_sets[0];
    auto const framebuffer = *images.framebuffer;
    auto const pipeline = *m_stage_pipeline;

    VkPipelineLayout layout = *m_pipeline_layout;
    VkRenderPass renderpass = *m_renderpass;
    VkExtent2D extent = m_extent;

    const f32 input_image_width = (std::max)(f32(input_image_extent.width), 1.0f);
    const f32 input_image_height = (std::max)(f32(input_image_extent.height), 1.0f);
    // SGSR's vertex shader always samples from UV (0, 0), so when crop_rect has a non-zero
    // left/top origin or inverted bounds, upscale the full source image and let Layer crop it.
    const bool has_crop_origin_or_flip = crop_rect.left != 0.0f || crop_rect.top != 0.0f ||
                                         crop_rect.right < crop_rect.left ||
                                         crop_rect.bottom < crop_rect.top;
    const f32 raw_viewport_width = has_crop_origin_or_flip
                                       ? input_image_width
                                       : (crop_rect.right - crop_rect.left) * input_image_width;
    const f32 raw_viewport_height = has_crop_origin_or_flip
                                        ? input_image_height
                                        : (crop_rect.bottom - crop_rect.top) * input_image_height;
    const f32 viewport_width = (std::max)(std::abs(raw_viewport_width), 1.0f);
    const f32 viewport_height = (std::max)(std::abs(raw_viewport_height), 1.0f);
    const auto fsr2_cfg = FSR2::GetQualityConfig(Settings::values.fsr2_quality_mode.GetValue());
    // expected [0, 2]; Desktop ReverseSlider maps UI 0% -> 200, UI 100% -> 0.
#ifdef ANDROID
    const f32 sharpening = std::clamp(
        (f32(Settings::values.fsr_sharpening_slider.GetValue()) / 100.0f) + fsr2_cfg.sharpness_bias,
        0.0f, 2.0f);
#else
    const int raw_slider = std::clamp(Settings::values.fsr_sharpening_slider.GetValue(), 0, 200);
    const f32 sharpening =
        std::clamp((f32(200 - raw_slider) / 100.0f) + fsr2_cfg.sharpness_bias, 0.0f, 2.0f);
#endif

    // p = (tex * viewport) / input = [0,n] (normalized texcoords)
    // p * input = [0,1024], [0,768]
    // layout( push_constant ) uniform constants {
    //     highp vec4 ViewportInfo[1];
    //     highp vec2 ResizeFactor;
    //     highp float EdgeSharpness;
    // };
    PushConstants viewport_con{};
    viewport_con[0] = std::bit_cast<u32>(1.f / viewport_width);
    viewport_con[1] = std::bit_cast<u32>(1.f / viewport_height);
    viewport_con[2] = std::bit_cast<u32>(viewport_width);
    viewport_con[3] = std::bit_cast<u32>(viewport_height);
    viewport_con[4] = std::bit_cast<u32>(viewport_width / input_image_width);
    viewport_con[5] = std::bit_cast<u32>(viewport_height / input_image_height);
    viewport_con[6] = std::bit_cast<u32>(sharpening);

    UploadImages(device, scheduler);
    UpdateDescriptorSets(device, source_image_view, image_index);

    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([=](vk::CommandBuffer cmdbuf) {
        TransitionImageLayout(cmdbuf, source_image, VK_IMAGE_LAYOUT_GENERAL);
        TransitionImageLayout(cmdbuf, output_image, VK_IMAGE_LAYOUT_GENERAL);
        BeginRenderPass(cmdbuf, renderpass, framebuffer, extent);
        cmdbuf.BindPipeline(VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        cmdbuf.BindDescriptorSets(VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, descriptor_set, {});
        cmdbuf.PushConstants(layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, viewport_con);
        cmdbuf.Draw(3, 1, 0, 0);
        cmdbuf.EndRenderPass();
        TransitionImageLayout(cmdbuf, output_image, VK_IMAGE_LAYOUT_GENERAL);
    });
    return *images.image_view;
}

} // namespace Vulkan
