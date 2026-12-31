// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM / Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <span>

#include "common/settings.h"
#include "video_core/fsr.h"
#include "video_core/host_shaders/vulkan_fidelityfx_fsr2_temporal_frag_spv.h"
#include "video_core/host_shaders/vulkan_fidelityfx_fsr_rcas_fp16_frag_spv.h"
#include "video_core/host_shaders/vulkan_fidelityfx_fsr_rcas_fp32_frag_spv.h"
#include "video_core/host_shaders/vulkan_fidelityfx_fsr_vert_spv.h"
#include "video_core/renderer_vulkan/present/fsr2.h"
#include "video_core/renderer_vulkan/present/upscaler_backend.h"
#include "video_core/renderer_vulkan/present/util.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/vulkan_common/vulkan_device.h"

namespace Vulkan::FSR2 {

namespace {

struct TemporalPushConstants {
    std::array<f32, 4> render_size;     // xy: current input size, zw: 1.0 / input size
    std::array<f32, 4> display_size;    // xy: output size, zw: 1.0 / output size
    std::array<f32, 4> jitter_params;   // xy: subpixel jitter offset in UV, z: alpha, w: gamma
    std::array<f32, 4> crop_params;     // xy: crop offset (left, top), zw: crop scale (width, height)
    std::array<f32, 4> depth_mv_params; // x: has_depth, y: edge_thresh, z: hud_guard, w: sharpness_boost
};

using RcasPushConstants = std::array<u32, 4 * 4>;

} // anonymous namespace

QualityConfig GetQualityConfig(Settings::Fsr2QualityMode mode) {
    switch (mode) {
    case Settings::Fsr2QualityMode::NativeAA:
        return QualityConfig{
            .scale_factor = 1.0f,
            .jitter_phase_count = 8,
            .sharpness_bias = -0.05f,
        };
    case Settings::Fsr2QualityMode::UltraQuality:
        return QualityConfig{
            .scale_factor = 1.25f,
            .jitter_phase_count = 12,
            .sharpness_bias = -0.05f,
        };
    case Settings::Fsr2QualityMode::Quality:
        return QualityConfig{
            .scale_factor = 1.5f,
            .jitter_phase_count = 16,
            .sharpness_bias = 0.0f,
        };
    case Settings::Fsr2QualityMode::Balanced:
        return QualityConfig{
            .scale_factor = 1.7f,
            .jitter_phase_count = 20,
            .sharpness_bias = 0.1f,
        };
    case Settings::Fsr2QualityMode::Performance:
        return QualityConfig{
            .scale_factor = 2.0f,
            .jitter_phase_count = 24,
            .sharpness_bias = 0.2f,
        };
    case Settings::Fsr2QualityMode::UltraPerformance:
        return QualityConfig{
            .scale_factor = 3.0f,
            .jitter_phase_count = 32,
            .sharpness_bias = 0.3f,
        };
    default:
        return QualityConfig{
            .scale_factor = 1.25f,
            .jitter_phase_count = 12,
            .sharpness_bias = -0.05f,
        };
    }
}

f32 GetScaleFactor(Settings::Fsr2QualityMode mode) {
    return GetQualityConfig(mode).scale_factor;
}

u32 GetJitterPhaseCount(Settings::Fsr2QualityMode mode) {
    return GetQualityConfig(mode).jitter_phase_count;
}

Pipeline::Pipeline(const Device& device, MemoryAllocator& memory_allocator, size_t image_count,
                   VkExtent2D extent, bool enhanced_fsr31)
    : m_memory_allocator{memory_allocator}
    , m_image_count{image_count}
    , m_extent{extent}
    , m_enhanced_fsr31{enhanced_fsr31}
{
    CreateImages(device);
    CreateRenderPasses(device);
    CreateSamplers(device);
    CreateShaders(device);
    CreateDescriptorPool(device);
    CreateDescriptorSetLayouts(device);
    CreateDescriptorSets(device);
    CreatePipelineLayouts(device);
    CreatePipelines(device);
}

Pipeline::~Pipeline() = default;

void Pipeline::CreateImages(const Device& device) {
    m_intermediate_format = SelectPresentIntermediateFormat(device);
    m_history_images[0] = CreateWrappedImage(m_memory_allocator, m_extent, m_intermediate_format);
    m_history_images[1] = CreateWrappedImage(m_memory_allocator, m_extent, m_intermediate_format);
    m_history_views[0] = CreateWrappedImageView(device, m_history_images[0], m_intermediate_format);
    m_history_views[1] = CreateWrappedImageView(device, m_history_images[1], m_intermediate_format);

    m_frames.resize(m_image_count);
    for (auto& frame : m_frames) {
        frame.rcas_output_image = CreateWrappedImage(m_memory_allocator, m_extent, m_intermediate_format);
        frame.rcas_output_view = CreateWrappedImageView(device, frame.rcas_output_image, m_intermediate_format);
    }
}

void Pipeline::CreateRenderPasses(const Device& device) {
    m_temporal_renderpass = CreateWrappedRenderPass(device, m_intermediate_format,
                                                   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                                   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    m_history_framebuffers[0] = CreateWrappedFramebuffer(device, m_temporal_renderpass, m_history_views[0], m_extent);
    m_history_framebuffers[1] = CreateWrappedFramebuffer(device, m_temporal_renderpass, m_history_views[1], m_extent);

    m_rcas_renderpass = CreateWrappedRenderPass(device, m_intermediate_format,
                                               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    for (auto& frame : m_frames) {
        frame.rcas_framebuffer = CreateWrappedFramebuffer(device, m_rcas_renderpass, frame.rcas_output_view, m_extent);
    }
}

void Pipeline::CreateSamplers(const Device& device) {
    m_linear_sampler = CreateBilinearSampler(device);
    m_point_sampler = CreateNearestNeighborSampler(device);
}

void Pipeline::CreateShaders(const Device& device) {
    m_vert_shader = BuildShader(device, VULKAN_FIDELITYFX_FSR_VERT_SPV);
    m_temporal_shader = BuildShader(device, VULKAN_FIDELITYFX_FSR2_TEMPORAL_FRAG_SPV);

    if (device.IsFloat16Supported()) {
        m_rcas_shader = BuildShader(device, VULKAN_FIDELITYFX_FSR_RCAS_FP16_FRAG_SPV);
    } else {
        m_rcas_shader = BuildShader(device, VULKAN_FIDELITYFX_FSR_RCAS_FP32_FRAG_SPV);
    }
}

void Pipeline::CreateDescriptorPool(const Device& device) {
    // Temporal: 3 descriptors per frame (binding 0: current, binding 1: history, binding 2: depth)
    // RCAS: 1 descriptor per frame (binding 0: accumulated history)
    m_descriptor_pool = CreateWrappedDescriptorPool(device, 4 * m_image_count, 2 * m_image_count);
}

void Pipeline::CreateDescriptorSetLayouts(const Device& device) {
    m_temporal_descriptor_set_layout = CreateWrappedDescriptorSetLayout(
        device, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                 VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                 VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER});
    m_rcas_descriptor_set_layout = CreateWrappedDescriptorSetLayout(
        device, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER});
}

void Pipeline::CreateDescriptorSets(const Device& device) {
    std::vector<VkDescriptorSetLayout> temporal_layouts(1, *m_temporal_descriptor_set_layout);
    std::vector<VkDescriptorSetLayout> rcas_layouts(1, *m_rcas_descriptor_set_layout);

    for (auto& frame : m_frames) {
        frame.temporal_sets = CreateWrappedDescriptorSets(m_descriptor_pool, temporal_layouts);
        frame.rcas_sets = CreateWrappedDescriptorSets(m_descriptor_pool, rcas_layouts);
    }
}

void Pipeline::CreatePipelineLayouts(const Device& device) {
    const VkPushConstantRange temporal_range{
        .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(TemporalPushConstants),
    };
    VkPipelineLayoutCreateInfo temporal_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .setLayoutCount = 1,
        .pSetLayouts = m_temporal_descriptor_set_layout.address(),
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &temporal_range,
    };
    m_temporal_pipeline_layout = device.GetLogical().CreatePipelineLayout(temporal_ci);

    const VkPushConstantRange rcas_range{
        .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(RcasPushConstants),
    };
    VkPipelineLayoutCreateInfo rcas_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .setLayoutCount = 1,
        .pSetLayouts = m_rcas_descriptor_set_layout.address(),
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &rcas_range,
    };
    m_rcas_pipeline_layout = device.GetLogical().CreatePipelineLayout(rcas_ci);
}

void Pipeline::CreatePipelines(const Device& device) {
    m_temporal_pipeline = CreateWrappedPipeline(device, m_temporal_renderpass, m_temporal_pipeline_layout,
                                               std::tie(m_vert_shader, m_temporal_shader));
    m_rcas_pipeline = CreateWrappedPipeline(device, m_rcas_renderpass, m_rcas_pipeline_layout,
                                           std::tie(m_vert_shader, m_rcas_shader));
}

VkImageView Pipeline::Draw(const Device& device, Scheduler& scheduler, size_t image_index,
                           VkImage source_image, VkImageView source_image_view,
                           VkExtent2D input_image_extent, const Common::Rectangle<f32>& crop_rect,
                           VkImage depth_image, VkImageView depth_image_view) {
    FrameResources& frame = m_frames[image_index];

    const bool params_changed =
        m_last_input_extent.width != input_image_extent.width ||
        m_last_input_extent.height != input_image_extent.height ||
        m_last_crop_rect.left != crop_rect.left || m_last_crop_rect.top != crop_rect.top ||
        m_last_crop_rect.right != crop_rect.right || m_last_crop_rect.bottom != crop_rect.bottom;
    if (params_changed) {
        m_history_valid = false;
        m_last_input_extent = input_image_extent;
        m_last_crop_rect = crop_rect;
    }

    const size_t write_hist_idx = m_history_index;
    const size_t read_hist_idx = 1 - m_history_index;

    VkImage history_write_image = *m_history_images[write_hist_idx];
    VkFramebuffer history_framebuffer = *m_history_framebuffers[write_hist_idx];
    VkImageView history_write_view = *m_history_views[write_hist_idx];

    VkImageView history_read_view = m_history_valid ? *m_history_views[read_hist_idx] : source_image_view;

    VkImage rcas_output_image = *frame.rcas_output_image;
    VkImageView rcas_output_view = *frame.rcas_output_view;
    VkFramebuffer rcas_framebuffer = *frame.rcas_framebuffer;

    VkPipeline temporal_pipeline = *m_temporal_pipeline;
    VkPipeline rcas_pipeline = *m_rcas_pipeline;
    VkPipelineLayout temporal_pipeline_layout = *m_temporal_pipeline_layout;
    VkPipelineLayout rcas_pipeline_layout = *m_rcas_pipeline_layout;
    VkRenderPass temporal_renderpass = *m_temporal_renderpass;
    VkRenderPass rcas_renderpass = *m_rcas_renderpass;
    VkExtent2D extent = m_extent;

    // Enable motion-clamped YCoCg temporal accumulation once valid history exists
    ++m_frame_index;

    const u32 safe_input_w = (std::max)(1u, input_image_extent.width);
    const u32 safe_input_h = (std::max)(1u, input_image_extent.height);
    const u32 safe_out_w = (std::max)(1u, extent.width);
    const u32 safe_out_h = (std::max)(1u, extent.height);
    const f32 inv_input_w = 1.0f / static_cast<f32>(safe_input_w);
    const f32 inv_input_h = 1.0f / static_cast<f32>(safe_input_h);
    const f32 inv_out_w = 1.0f / static_cast<f32>(safe_out_w);
    const f32 inv_out_h = 1.0f / static_cast<f32>(safe_out_h);

    TemporalPushConstants temporal_con{};
    temporal_con.render_size = {static_cast<f32>(safe_input_w),
                                static_cast<f32>(safe_input_h),
                                inv_input_w, inv_input_h};
    temporal_con.display_size = {static_cast<f32>(safe_out_w),
                                 static_cast<f32>(safe_out_h),
                                 inv_out_w, inv_out_h};
    const auto tuning = UpscalerBackend::GetTemporalTuning(
        device, Settings::values.fsr2_quality_mode.GetValue(), m_enhanced_fsr31);
    const f32 temporal_weight = m_history_valid ? tuning.temporal_alpha : 0.0f;
    const f32 variance_gamma = tuning.variance_gamma;
    const bool use_depth_mv = depth_image != VK_NULL_HANDLE &&
                              depth_image_view != VK_NULL_HANDLE &&
                              Settings::values.use_depth_motion_vectors.GetValue();
    temporal_con.jitter_params = {0.0f, 0.0f, temporal_weight, variance_gamma};
    temporal_con.depth_mv_params = {use_depth_mv ? 1.0f : 0.0f, tuning.depth_edge_threshold,
                                    tuning.hud_depth_guard, tuning.sharpness_boost};

    const f32 crop_w = crop_rect.right - crop_rect.left;
    const f32 crop_h = crop_rect.bottom - crop_rect.top;
    temporal_con.crop_params = {
        crop_rect.left,
        crop_rect.top,
        crop_w > 0.0f ? crop_w : 1.0f,
        crop_h > 0.0f ? crop_h : 1.0f,
    };

    // Map direct 0..100 sharpening slider (0 = OFF, 100 = MAX) to full RCAS stop range [2.0, 0.0].
    const float slider_val = static_cast<float>(Settings::values.fsr_sharpening_slider.GetValue());
    const float eff_norm = std::clamp(slider_val / 100.0f + tuning.sharpness_boost, 0.0f, 1.0f);
    const float sharpening = 2.0f * (1.0f - eff_norm);

    RcasPushConstants rcas_con{};
    ::FSR::FsrRcasCon(rcas_con.data(), sharpening);

    const VkImageView bound_depth_target = use_depth_mv ? depth_image_view : source_image_view;
    // Update only descriptor bindings that changed since the previous use of this frame slot
    const std::array<VkDescriptorImageInfo, 4> image_infos{{
        {.sampler = *m_linear_sampler, .imageView = source_image_view, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {.sampler = *m_linear_sampler, .imageView = history_read_view, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {.sampler = *m_linear_sampler, .imageView = history_write_view, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {.sampler = *m_point_sampler, .imageView = bound_depth_target, .imageLayout = use_depth_mv ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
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
    std::array<VkWriteDescriptorSet, 4> updates{};
    u32 update_count = 0;
    if (frame.bound_source_view != source_image_view) {
        updates[update_count++] = make_write(frame.temporal_sets[0], 0, image_infos[0]);
        frame.bound_source_view = source_image_view;
    }
    if (frame.bound_history_read_view != history_read_view) {
        updates[update_count++] = make_write(frame.temporal_sets[0], 1, image_infos[1]);
        frame.bound_history_read_view = history_read_view;
    }
    if (frame.bound_history_write_view != history_write_view) {
        updates[update_count++] = make_write(frame.rcas_sets[0], 0, image_infos[2]);
        frame.bound_history_write_view = history_write_view;
    }
    if (frame.bound_depth_view != bound_depth_target) {
        updates[update_count++] = make_write(frame.temporal_sets[0], 2, image_infos[3]);
        frame.bound_depth_view = bound_depth_target;
    }
    if (update_count > 0) {
        device.GetLogical().UpdateDescriptorSets(
            std::span<const VkWriteDescriptorSet>(updates.data(), update_count), {});
    }

    VkDescriptorSet temporal_set = frame.temporal_sets[0];
    VkDescriptorSet rcas_set = frame.rcas_sets[0];
    const VkImageLayout history_write_old_layout = m_history_initialized[write_hist_idx]
                                                       ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                                                       : VK_IMAGE_LAYOUT_UNDEFINED;
    const VkImageLayout rcas_old_layout =
        frame.rcas_initialized ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED;

    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([=](vk::CommandBuffer cmdbuf) {
        if (use_depth_mv) {
            const VkImageMemoryBarrier depth_barrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_TRANSFER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = depth_image,
                .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1},
            };
            cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                                       VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                       VK_PIPELINE_STAGE_TRANSFER_BIT,
                                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, depth_barrier);
        }
        // 1. Ensure source image is in SHADER_READ_ONLY_OPTIMAL for Pass 1 sampling
        TransitionImageLayout(cmdbuf, source_image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                              VK_IMAGE_LAYOUT_GENERAL);

        // 2. Transition write history image to COLOR_ATTACHMENT_OPTIMAL
        TransitionImageLayout(cmdbuf, history_write_image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                              history_write_old_layout);

        // 3. Pass 1: Spatial Catmull-Rom + Motion/Variance-Clamped Temporal Accumulation
        BeginRenderPass(cmdbuf, temporal_renderpass, history_framebuffer, extent);
        cmdbuf.BindPipeline(VK_PIPELINE_BIND_POINT_GRAPHICS, temporal_pipeline);
        cmdbuf.BindDescriptorSets(VK_PIPELINE_BIND_POINT_GRAPHICS, temporal_pipeline_layout, 0,
                                  temporal_set, {});
        cmdbuf.PushConstants(temporal_pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT, temporal_con);
        cmdbuf.Draw(3, 1, 0, 0);
        cmdbuf.EndRenderPass();

        // Restore source image back to GENERAL layout for subsequent texture cache / SMAA reuse
        TransitionImageLayout(cmdbuf, source_image, VK_IMAGE_LAYOUT_GENERAL,
                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

        // 4. Transition newly written history to SHADER_READ_ONLY_OPTIMAL for Pass 2 & next frame
        TransitionImageLayout(cmdbuf, history_write_image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

        // 5. Transition RCAS output image to COLOR_ATTACHMENT_OPTIMAL
        TransitionImageLayout(cmdbuf, rcas_output_image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                              rcas_old_layout);

        // 6. Pass 2: Contrast-Adaptive Sharpening (RCAS)
        BeginRenderPass(cmdbuf, rcas_renderpass, rcas_framebuffer, extent);
        cmdbuf.BindPipeline(VK_PIPELINE_BIND_POINT_GRAPHICS, rcas_pipeline);
        cmdbuf.BindDescriptorSets(VK_PIPELINE_BIND_POINT_GRAPHICS, rcas_pipeline_layout, 0,
                                  rcas_set, {});
        cmdbuf.PushConstants(rcas_pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT, rcas_con);
        cmdbuf.Draw(3, 1, 0, 0);
        cmdbuf.EndRenderPass();

        // 7. Transition RCAS output to GENERAL for Layer::UpdateDescriptorSet presentation sampling
        TransitionImageLayout(cmdbuf, rcas_output_image, VK_IMAGE_LAYOUT_GENERAL,
                              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    });

    // Advance history ping-pong state
    m_history_initialized[write_hist_idx] = true;
    frame.rcas_initialized = true;
    m_history_valid = true;
    m_history_index = 1 - m_history_index;

    return rcas_output_view;
}

} // namespace Vulkan::FSR2
