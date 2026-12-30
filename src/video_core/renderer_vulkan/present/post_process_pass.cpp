// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <cstddef>

#include "common/common_types.h"
#include "common/settings.h"
#include "video_core/host_shaders/full_screen_triangle_vert_spv.h"
#include "video_core/host_shaders/vulkan_post_process_stack_frag_spv.h"
#include "video_core/renderer_vulkan/present/post_process_pass.h"
#include "video_core/renderer_vulkan/present/util.h"
#include "video_core/renderer_vulkan/vk_present_manager.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_memory_allocator.h"

namespace Vulkan {

namespace {

struct PostProcessPushConstants {
    std::array<f32, 2> tex_scale;
    std::array<f32, 2> tex_offset;
    std::array<f32, 4> params0; // sharpening, vibrance, saturation, contrast
    std::array<f32, 4> params1; // brightness, inv_gamma, bloom, hdr_tonemap
    std::array<f32, 4> params2; // temperature, vignette, deband, scanlines
    std::array<f32, 4> params3; // inv_tex_w, inv_tex_h, out_height, unused
};

static_assert(sizeof(PostProcessPushConstants) == 80,
              "PostProcessPushConstants must remain 80 bytes");
static_assert(sizeof(PostProcessPushConstants) <= 128,
              "Push constants exceed guaranteed 128-byte Vulkan minimum");

[[nodiscard]] vk::Pipeline CreatePostProcessPipeline(const Device& device,
                                                     VkRenderPass render_pass,
                                                     VkPipelineLayout layout,
                                                     VkShaderModule vert, VkShaderModule frag) {
    const std::array<VkPipelineShaderStageCreateInfo, 2> stages{{
        {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .stage = VK_SHADER_STAGE_VERTEX_BIT,
            .module = vert,
            .pName = "main",
            .pSpecializationInfo = nullptr,
        },
        {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
            .module = frag,
            .pName = "main",
            .pSpecializationInfo = nullptr,
        },
    }};
    static constexpr VkPipelineVertexInputStateCreateInfo vertex_input_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .vertexBindingDescriptionCount = 0,
        .pVertexBindingDescriptions = nullptr,
        .vertexAttributeDescriptionCount = 0,
        .pVertexAttributeDescriptions = nullptr,
    };
    static constexpr VkPipelineInputAssemblyStateCreateInfo input_assembly_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        .primitiveRestartEnable = VK_FALSE,
    };
    static constexpr VkPipelineViewportStateCreateInfo viewport_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .viewportCount = 1,
        .pViewports = nullptr,
        .scissorCount = 1,
        .pScissors = nullptr,
    };
    static constexpr VkPipelineRasterizationStateCreateInfo rasterization_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .depthClampEnable = VK_FALSE,
        .rasterizerDiscardEnable = VK_FALSE,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = VK_CULL_MODE_NONE,
        .frontFace = VK_FRONT_FACE_CLOCKWISE,
        .depthBiasEnable = VK_FALSE,
        .depthBiasConstantFactor = 0.0f,
        .depthBiasClamp = 0.0f,
        .depthBiasSlopeFactor = 0.0f,
        .lineWidth = 1.0f,
    };
    static constexpr VkPipelineMultisampleStateCreateInfo multisample_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
        .sampleShadingEnable = VK_FALSE,
        .minSampleShading = 0.0f,
        .pSampleMask = nullptr,
        .alphaToCoverageEnable = VK_FALSE,
        .alphaToOneEnable = VK_FALSE,
    };
    static constexpr VkPipelineColorBlendAttachmentState blend_attachment{
        .blendEnable = VK_FALSE,
        .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
        .dstColorBlendFactor = VK_BLEND_FACTOR_ZERO,
        .colorBlendOp = VK_BLEND_OP_ADD,
        .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
        .dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
        .alphaBlendOp = VK_BLEND_OP_ADD,
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
    };
    const VkPipelineColorBlendStateCreateInfo color_blend_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .logicOpEnable = VK_FALSE,
        .logicOp = VK_LOGIC_OP_COPY,
        .attachmentCount = 1,
        .pAttachments = &blend_attachment,
        .blendConstants = {0.0f, 0.0f, 0.0f, 0.0f},
    };
    static constexpr std::array<VkDynamicState, 2> dynamic_states{
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR,
    };
    const VkPipelineDynamicStateCreateInfo dynamic_state_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .dynamicStateCount = static_cast<u32>(dynamic_states.size()),
        .pDynamicStates = dynamic_states.data(),
    };
    return device.GetLogical().CreateGraphicsPipeline(VkGraphicsPipelineCreateInfo{
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .stageCount = static_cast<u32>(stages.size()),
        .pStages = stages.data(),
        .pVertexInputState = &vertex_input_ci,
        .pInputAssemblyState = &input_assembly_ci,
        .pTessellationState = nullptr,
        .pViewportState = &viewport_ci,
        .pRasterizationState = &rasterization_ci,
        .pMultisampleState = &multisample_ci,
        .pDepthStencilState = nullptr,
        .pColorBlendState = &color_blend_ci,
        .pDynamicState = &dynamic_state_ci,
        .layout = layout,
        .renderPass = render_pass,
        .subpass = 0,
        .basePipelineHandle = VK_NULL_HANDLE,
        .basePipelineIndex = 0,
    });
}

} // namespace

PostProcessPass::~PostProcessPass() = default;

// Issue #120 / P0-07: Returns 0..1 independent CAS sharpening for scaling filters that do not run
// native FSR/FSR3/SGSR/CAS sharpening inside Layer (preventing double-sharpening).
// Direct 0..100 polarity on both Desktop and Android (0 = OFF, 100 = MAX).
f32 PostProcessPass::EffectiveIndependentSharpness() noexcept {
    const auto& v = Settings::values;
    const auto filter = v.scaling_filter.GetValue();
    if (filter == Settings::ScalingFilter::Fsr ||
        filter == Settings::ScalingFilter::Fsr3 ||
        filter == Settings::ScalingFilter::Fsr31 ||
        filter == Settings::ScalingFilter::Sgsr ||
        filter == Settings::ScalingFilter::SgsrEdge ||
        filter == Settings::ScalingFilter::Cas) {
        return 0.0f;
    }
    const int raw = std::clamp(v.fsr_sharpening_slider.GetValue(), 0, 100);
#ifdef __ANDROID__
    return std::clamp(static_cast<f32>(raw) / 100.0f, 0.0f, 1.0f);
#else
    return std::clamp(static_cast<f32>(raw) / 100.0f, 0.0f, 1.0f);
#endif
}

bool PostProcessPass::IsStackActive() noexcept {
    const auto& v = Settings::values;
    if (!v.post_proc_enabled.GetValue()) {
        return false;
    }
    return v.post_proc_sharpening.GetValue() != 0 ||
           v.post_proc_vibrance.GetValue() != 0 ||
           v.post_proc_saturation.GetValue() != 100 ||
           v.post_proc_contrast.GetValue() != 100 ||
           v.post_proc_brightness.GetValue() != 0 ||
           v.post_proc_gamma.GetValue() != 100 ||
           v.post_proc_bloom.GetValue() != 0 ||
           v.post_proc_hdr_tonemap.GetValue() != 0 ||
           v.post_proc_temperature.GetValue() != 0 ||
           v.post_proc_vignette.GetValue() != 0 ||
           v.post_proc_deband.GetValue() != 0 ||
           v.post_proc_scanlines.GetValue() != 0;
}

bool PostProcessPass::IsActive() noexcept {
    return IsStackActive() || EffectiveIndependentSharpness() > 0.001f;
}

void PostProcessPass::Release() {
    slots.clear();
    pipeline.reset();
    render_pass.reset();
    fragment_shader.reset();
    vertex_shader.reset();
    sampler.reset();
    pipeline_layout.reset();
    descriptor_pool.reset();
    descriptor_set_layout.reset();
    pipeline_format = VK_FORMAT_UNDEFINED;
    pool_capacity = 0;
}

void PostProcessPass::EnsurePipeline(const Device& device, VkFormat format, size_t image_count) {
    const size_t needed_count = (std::max<size_t>)(1, image_count);
    if (pipeline && pipeline_format == format && pool_capacity >= needed_count) {
        return;
    }
    slots.clear();
    pipeline.reset();
    render_pass.reset();
    if (!descriptor_set_layout) {
        descriptor_set_layout = CreateWrappedDescriptorSetLayout(
            device, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER}, VK_SHADER_STAGE_FRAGMENT_BIT);
    }
    if (!pipeline_layout) {
        const VkPushConstantRange push_range{
            .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            .offset = 0,
            .size = sizeof(PostProcessPushConstants),
        };
        pipeline_layout = device.GetLogical().CreatePipelineLayout(VkPipelineLayoutCreateInfo{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .setLayoutCount = 1,
            .pSetLayouts = descriptor_set_layout.address(),
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &push_range,
        });
    }
    if (!sampler) {
        sampler = CreateBilinearSampler(device, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    }
    if (!vertex_shader) {
        vertex_shader = BuildShader(device, FULL_SCREEN_TRIANGLE_VERT_SPV);
    }
    if (!fragment_shader) {
        fragment_shader = BuildShader(device, VULKAN_POST_PROCESS_STACK_FRAG_SPV);
    }
    if (!descriptor_pool || pool_capacity < needed_count) {
        descriptor_pool = CreateWrappedDescriptorPool(device, needed_count, needed_count);
        pool_capacity = needed_count;
    }
    render_pass = CreateWrappedRenderPass(device, format, VK_IMAGE_LAYOUT_UNDEFINED,
                                          VK_IMAGE_LAYOUT_GENERAL);
    pipeline = CreatePostProcessPipeline(device, *render_pass, *pipeline_layout, *vertex_shader,
                                         *fragment_shader);
    pipeline_format = format;
    slots.resize(pool_capacity);
}

void PostProcessPass::EnsureSlotResources(const Device& device, MemoryAllocator& memory_allocator,
                                          size_t image_index, VkExtent2D extent, VkFormat format,
                                          VkRenderPass source_render_pass) {
    auto& slot = slots[image_index];
    const bool need_image = !slot.image || slot.width != extent.width ||
                            slot.height != extent.height || slot.format != format;
    const bool need_fb = need_image || !slot.framebuffer ||
                         slot.source_render_pass != source_render_pass;
    if (need_image) {
        slot.framebuffer.reset();
        slot.image_view.reset();
        slot.image = CreateWrappedImage(memory_allocator, extent, format);
        slot.image_view = CreateWrappedImageView(device, slot.image, format);
        slot.width = extent.width;
        slot.height = extent.height;
        slot.format = format;
        if (slot.descriptor_set == VK_NULL_HANDLE) {
            auto sets = CreateWrappedDescriptorSets(descriptor_pool, *descriptor_set_layout);
            slot.descriptor_set = sets[0];
        }
        const VkDescriptorImageInfo image_info{
            .sampler = *sampler,
            .imageView = *slot.image_view,
            .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
        };
        const VkWriteDescriptorSet write{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .pNext = nullptr,
            .dstSet = slot.descriptor_set,
            .dstBinding = 0,
            .dstArrayElement = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &image_info,
            .pBufferInfo = nullptr,
            .pTexelBufferView = nullptr,
        };
        device.GetLogical().UpdateDescriptorSets(std::span{&write, 1}, {});
    }
    if (need_fb) {
        if (source_render_pass == *render_pass) {
            slot.framebuffer = CreateWrappedFramebuffer(device, render_pass, slot.image_view, extent);
        } else {
            const VkImageView view = *slot.image_view;
            slot.framebuffer = device.GetLogical().CreateFramebuffer(VkFramebufferCreateInfo{
                .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .renderPass = source_render_pass,
                .attachmentCount = 1,
                .pAttachments = &view,
                .width = extent.width,
                .height = extent.height,
                .layers = 1,
            });
        }
        slot.source_render_pass = source_render_pass;
    }
}

PostProcessPass::SourceTarget PostProcessPass::PrepareSourceTarget(
    const Device& device, MemoryAllocator& memory_allocator, size_t image_index,
    size_t image_count, VkExtent2D extent, VkFormat format, VkRenderPass source_render_pass) {
    if (extent.width == 0 || extent.height == 0) {
        return {};
    }
    EnsurePipeline(device, format, image_count);
    const size_t slot_idx = image_index % slots.size();
    EnsureSlotResources(device, memory_allocator, slot_idx, extent, format, source_render_pass);
    const auto& slot = slots[slot_idx];
    return SourceTarget{
        .framebuffer = *slot.framebuffer,
        .extent = VkExtent2D{.width = slot.width, .height = slot.height},
    };
}

void PostProcessPass::Apply(const Device&, Scheduler& scheduler, size_t image_index, Frame* dst,
                            u32 output_colorspace) {
    if (!pipeline || !dst || slots.empty()) {
        return;
    }
    const size_t slot_idx = image_index % slots.size();
    const auto& slot = slots[slot_idx];
    if (!slot.image || slot.descriptor_set == VK_NULL_HANDLE) {
        return;
    }

    const auto& v = Settings::values;
    const bool pp_on = v.post_proc_enabled.GetValue();
    const f32 indep_sharp = EffectiveIndependentSharpness();
    const f32 pp_sharp = pp_on
                             ? std::clamp(static_cast<f32>(v.post_proc_sharpening.GetValue()) / 100.0f, 0.0f, 1.0f)
                             : 0.0f;
    const f32 gamma_val =
        pp_on ? std::clamp(static_cast<f32>(v.post_proc_gamma.GetValue()) / 100.0f, 0.5f, 2.0f)
              : 1.0f;
    const PostProcessPushConstants push{
        .tex_scale = {1.0f, 1.0f},
        .tex_offset = {0.0f, 0.0f},
        .params0 = {
            (std::max)(pp_sharp, indep_sharp),
            pp_on ? std::clamp(static_cast<f32>(v.post_proc_vibrance.GetValue()) / 100.0f, -0.5f, 1.0f) : 0.0f,
            pp_on ? std::clamp(static_cast<f32>(v.post_proc_saturation.GetValue()) / 100.0f, 0.0f, 2.0f) : 1.0f,
            pp_on ? std::clamp(static_cast<f32>(v.post_proc_contrast.GetValue()) / 100.0f, 0.5f, 1.5f) : 1.0f,
        },
        .params1 = {
            pp_on ? std::clamp(static_cast<f32>(v.post_proc_brightness.GetValue()) / 100.0f, -0.5f, 0.5f) : 0.0f,
            1.0f / gamma_val,
            pp_on ? std::clamp(static_cast<f32>(v.post_proc_bloom.GetValue()) / 100.0f, 0.0f, 1.0f) : 0.0f,
            pp_on ? std::clamp(static_cast<f32>(v.post_proc_hdr_tonemap.GetValue()) / 100.0f, 0.0f, 1.0f) : 0.0f,
        },
        .params2 = {
            pp_on ? std::clamp(static_cast<f32>(v.post_proc_temperature.GetValue()) / 100.0f, -0.5f, 0.5f) : 0.0f,
            pp_on ? std::clamp(static_cast<f32>(v.post_proc_vignette.GetValue()) / 100.0f, 0.0f, 1.0f) : 0.0f,
            pp_on ? std::clamp(static_cast<f32>(v.post_proc_deband.GetValue()) / 100.0f, 0.0f, 1.0f) : 0.0f,
            pp_on ? std::clamp(static_cast<f32>(v.post_proc_scanlines.GetValue()) / 100.0f, 0.0f, 1.0f) : 0.0f,
        },
        .params3 = {
            1.0f / static_cast<f32>((std::max)(1U, slot.width)),
            1.0f / static_cast<f32>((std::max)(1U, slot.height)),
            static_cast<f32>((std::max)(1U, dst->height)),
            static_cast<f32>(output_colorspace),
        },
    };

    const VkImage src_image = *slot.image;
    const VkFramebuffer dst_fb = *dst->framebuffer;
    const VkExtent2D render_area{.width = dst->width, .height = dst->height};
    const VkRenderPass rp = *render_pass;
    const VkPipeline pipe = *pipeline;
    const VkPipelineLayout layout = *pipeline_layout;
    const VkDescriptorSet dset = slot.descriptor_set;

    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([=](vk::CommandBuffer cmdbuf) {
        const VkImageMemoryBarrier src_barrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
            .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = src_image,
            .subresourceRange = {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel = 0,
                .levelCount = 1,
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
        };
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, src_barrier);
        BeginRenderPass(cmdbuf, rp, dst_fb, render_area);
        cmdbuf.BindPipeline(VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        cmdbuf.BindDescriptorSets(VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, dset, {});
        cmdbuf.PushConstants(layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                             push);
        cmdbuf.Draw(3, 1, 0, 0);
        cmdbuf.EndRenderPass();
    });
}

} // namespace Vulkan
