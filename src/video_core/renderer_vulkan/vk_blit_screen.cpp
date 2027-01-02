// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2024 Torzu Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <vulkan/vulkan_core.h>
#include "common/settings.h"
#include "video_core/framebuffer_config.h"
#include "video_core/present.h"
#include "video_core/renderer_vulkan/present/filters.h"
#include "video_core/renderer_vulkan/present/layer.h"
#include "video_core/renderer_vulkan/vk_blit_screen.h"
#include "video_core/renderer_vulkan/vk_present_manager.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/vulkan_common/vulkan_device.h"

namespace Vulkan {

namespace {
[[nodiscard]] bool IsHdr10SwapchainFormat(VkFormat fmt) noexcept {
    return fmt == VK_FORMAT_A2B10G10R10_UNORM_PACK32 || fmt == VK_FORMAT_R16G16B16A16_SFLOAT;
}
} // namespace

BlitScreen::BlitScreen(Tegra::MaxwellDeviceMemoryManager& device_memory_, const Device& device_, MemoryAllocator& memory_allocator_, PresentManager& present_manager_, Scheduler& scheduler_, const PresentFilters& filters_)
    : device_memory{device_memory_}
    , memory_allocator{memory_allocator_}
    , present_manager{present_manager_}
    , scheduler{scheduler_}
    , filters{filters_}
    , image_count{1}
    , image_index{0}
    , swapchain_view_format{VK_FORMAT_B8G8R8A8_UNORM}
{}

BlitScreen::~BlitScreen() {
    WaitForResources();
    post_process_pass.Release();
}

void BlitScreen::WaitForResources() {
    if (last_draw_tick == 0) {
        return;
    }
    scheduler.Wait(last_draw_tick);
    last_draw_tick = 0;
}

void BlitScreen::DrainAllPresentWork() {
    scheduler.Finish();
    present_manager.WaitPresent();
    present_manager.WaitSwapchainFrames();
    last_draw_tick = 0;
}

void BlitScreen::WaitForFrame(Frame* frame) {
    if (!frame) {
        return;
    }
    if (frame->is_submitted) {
        if (frame->present_done.Wait() == VK_SUCCESS) {
            frame->present_done.Reset();
        }
        frame->is_submitted = false;
        frame->used_swapchain = false;
        frame->blit_tick = 0;
        return;
    }
    if (frame->blit_tick != 0) {
        scheduler.Wait(frame->blit_tick);
        frame->blit_tick = 0;
    }
}

bool BlitScreen::NeedsWindowAdaptRecreate(size_t current_swapchain_image_count,
                                          VkFormat current_view_format) const {
    const int want_post_shader = Settings::values.post_processing_shader.GetValue();
    const bool want_depth_3d =
        Settings::values.depth_3d_mode.GetValue() != Settings::Depth3DMode::Off;
    return !window_adapt || scaling_filter != filters.get_scaling_filter() ||
           post_shader_id != want_post_shader || depth_3d_active != want_depth_3d ||
           image_count != current_swapchain_image_count ||
           swapchain_view_format != current_view_format;
}

void BlitScreen::SetWindowAdaptPass(const Device& device) {
    layers.clear();
    scaling_filter = filters.get_scaling_filter();
    post_shader_id = Settings::values.post_processing_shader.GetValue();
    depth_3d_active = Settings::values.depth_3d_mode.GetValue() != Settings::Depth3DMode::Off;
    window_adapt_uses_present_frag = false;
    ++window_adapt_generation;

    if (depth_3d_active) {
        window_adapt = Make3DDepthPass(device, swapchain_view_format);
        return;
    }

    if (post_shader_id == 1) {
        if (IsHdr10SwapchainFormat(swapchain_view_format)) {
            // Safe guard for CRT-Royale under HDR10: route through vulkan_present.frag (shader 1)
            // which applies CRT-Royale followed by exact ST.2084 PQ / scRGB colorimetry.
            window_adapt = MakeBilinear(device, swapchain_view_format);
            window_adapt_uses_present_frag = true;
        } else {
            window_adapt = MakeCrtRoyale(device, swapchain_view_format);
        }
        return;
    }
    if (post_shader_id > 1) {
        // All RetroArch shaders 2..74 execute inside vulkan_present.frag with full SDR and HDR10 support.
        window_adapt = MakeBilinear(device, swapchain_view_format);
        window_adapt_uses_present_frag = true;
        return;
    }

    switch (scaling_filter) {
    case Settings::ScalingFilter::NearestNeighbor:
        window_adapt = MakeNearestNeighbor(device, swapchain_view_format);
        window_adapt_uses_present_frag = true;
        break;
    case Settings::ScalingFilter::Bicubic:
        window_adapt = MakeBicubic(device, swapchain_view_format, VK_CUBIC_FILTER_WEIGHTS_CATMULL_ROM_QCOM);
        window_adapt_uses_present_frag = device.IsExtFilterCubicSupported();
        break;
    case Settings::ScalingFilter::ZeroTangent:
        window_adapt = MakeBicubic(device, swapchain_view_format, VK_CUBIC_FILTER_WEIGHTS_ZERO_TANGENT_CARDINAL_QCOM);
        window_adapt_uses_present_frag =
            device.IsExtFilterCubicSupported() && device.IsQcomFilterCubicWeightsSupported();
        break;
    case Settings::ScalingFilter::BSpline:
        window_adapt = MakeBicubic(device, swapchain_view_format, VK_CUBIC_FILTER_WEIGHTS_B_SPLINE_QCOM);
        window_adapt_uses_present_frag =
            device.IsExtFilterCubicSupported() && device.IsQcomFilterCubicWeightsSupported();
        break;
    case Settings::ScalingFilter::Mitchell:
        window_adapt = MakeBicubic(device, swapchain_view_format, VK_CUBIC_FILTER_WEIGHTS_MITCHELL_NETRAVALI_QCOM);
        window_adapt_uses_present_frag =
            device.IsExtFilterCubicSupported() && device.IsQcomFilterCubicWeightsSupported();
        break;
    case Settings::ScalingFilter::Spline1:
        window_adapt = MakeSpline1(device, swapchain_view_format);
        break;
    case Settings::ScalingFilter::Gaussian:
        window_adapt = MakeGaussian(device, swapchain_view_format);
        break;
    case Settings::ScalingFilter::Lanczos:
        window_adapt = MakeLanczos(device, swapchain_view_format);
        break;
    case Settings::ScalingFilter::ScaleForce:
        window_adapt = MakeScaleForce(device, swapchain_view_format);
        break;
    case Settings::ScalingFilter::Area:
        window_adapt = MakeArea(device, swapchain_view_format);
        break;
    case Settings::ScalingFilter::Mmpx:
        if (Settings::values.resolution_info.up_factor > 1.5f) {
            window_adapt = MakeArea(device, swapchain_view_format);
        } else {
            window_adapt = MakeMmpx(device, swapchain_view_format);
        }
        break;
    case Settings::ScalingFilter::Cas:
        window_adapt = MakeCas(device, swapchain_view_format);
        break;
    case Settings::ScalingFilter::OmniScale:
        window_adapt = MakeOmniScale(device, swapchain_view_format);
        break;
    case Settings::ScalingFilter::Fsr:
    case Settings::ScalingFilter::Fsr3:
    case Settings::ScalingFilter::Fsr31:
    case Settings::ScalingFilter::Sgsr:
    case Settings::ScalingFilter::SgsrEdge:
    case Settings::ScalingFilter::Bilinear:
    default:
        window_adapt = MakeBilinear(device, swapchain_view_format);
        window_adapt_uses_present_frag = true;
        break;
    }
}

void BlitScreen::PrepareFrame([[maybe_unused]] const Device& device, Frame* frame,
                              const Layout::FramebufferLayout& layout) {
    if (!window_adapt || !frame ||
        (frame->width == layout.width && frame->height == layout.height &&
         frame->render_pass_generation == window_adapt_generation &&
         (frame->image_view_format == VK_FORMAT_UNDEFINED ||
          frame->image_view_format == swapchain_view_format))) {
        return;
    }

    WaitForFrame(frame);
    present_manager.RecreateFrame(frame, layout.width, layout.height, swapchain_view_format,
                                  window_adapt->GetRenderPass());
    frame->render_pass_generation = window_adapt_generation;
}

void BlitScreen::DrawToFrame(const Device& device, RasterizerVulkan& rasterizer, Frame* frame,
                             std::span<const Tegra::FramebufferConfig> framebuffers,
                             const Layout::FramebufferLayout& layout,
                             size_t current_swapchain_image_count,
                             VkFormat current_swapchain_view_format) {
    if (!frame || layout.width == 0 || layout.height == 0) {
        return;
    }
    current_swapchain_image_count = (std::max<size_t>)(1, current_swapchain_image_count);
    const VkExtent2D window_size{
        .width = (std::max)(1u, layout.screen.GetWidth()),
        .height = (std::max)(1u, layout.screen.GetHeight()),
    };
    const float up_factor = Settings::values.resolution_info.up_factor;
    const auto active_aa = filters.get_anti_aliasing();

    const bool mmpx_downscale_toggled =
        (scaling_filter == Settings::ScalingFilter::Mmpx) &&
        ((current_up_factor > 1.5f) != (up_factor > 1.5f));
    const bool resource_update_required =
        NeedsWindowAdaptRecreate(current_swapchain_image_count, current_swapchain_view_format) ||
        mmpx_downscale_toggled;

    if (current_window_size.width != window_size.width ||
        current_window_size.height != window_size.height ||
        current_up_factor != up_factor ||
        current_anti_aliasing != active_aa) {
        DrainAllPresentWork();
        layers.clear();
        current_window_size = window_size;
        current_up_factor = up_factor;
        current_anti_aliasing = active_aa;
    }

    if (resource_update_required) {
        DrainAllPresentWork();
        const bool hdr_changed = IsHdr10SwapchainFormat(swapchain_view_format) !=
                                 IsHdr10SwapchainFormat(current_swapchain_view_format);
        const bool format_or_count_changed =
            image_count != current_swapchain_image_count ||
            swapchain_view_format != current_swapchain_view_format;
        if (format_or_count_changed) {
            post_process_pass.Release();
        }
        image_count = current_swapchain_image_count;
        swapchain_view_format = current_swapchain_view_format;
        if (hdr_changed) {
            layers.clear();
        }
        SetWindowAdaptPass(device);
        image_index = 0;
    }

    const bool is_managed_frame =
        !frame->image || frame->image_view_format != VK_FORMAT_UNDEFINED;
    if (is_managed_frame) {
        if (resource_update_required || layout.width != frame->width ||
            layout.height != frame->height || frame->image_view_format != swapchain_view_format ||
            frame->render_pass_generation != window_adapt_generation) {
            WaitForFrame(frame);
            present_manager.RecreateFrame(frame, layout.width, layout.height, swapchain_view_format,
                                          window_adapt->GetRenderPass());
            frame->render_pass_generation = window_adapt_generation;
        }
    } else if (resource_update_required ||
               (frame->render_pass_generation != 0 &&
                frame->render_pass_generation != window_adapt_generation)) {
        WaitForFrame(frame);
        frame->framebuffer = CreateFramebuffer(device, *frame->image_view,
                                               VkExtent2D{frame->width, frame->height},
                                               window_adapt->GetRenderPass());
        frame->render_pass_generation = window_adapt_generation;
    } else if (frame->render_pass_generation == 0) {
        frame->render_pass_generation = window_adapt_generation;
    }

    if (layers.size() != framebuffers.size()) {
        if (!layers.empty()) {
            DrainAllPresentWork();
        }
        layers.clear();
        for (size_t i = 0; i < framebuffers.size(); ++i) {
            layers.emplace_back(device, memory_allocator, scheduler, device_memory, image_count,
                                window_size, window_adapt->GetDescriptorSetLayout(), filters,
                                window_adapt->HasDepthTexture());
        }
    }

    // Resolve display output colorspace: screenshots/applets (8-bit formats) always remain SDR sRGB (0).
    const u32 output_colorspace = [&]() -> u32 {
        if (!IsHdr10SwapchainFormat(current_swapchain_view_format)) {
            return 0u;
        }
        const VkColorSpaceKHR cs = present_manager.GetSwapchainColorSpace();
        if (cs == VK_COLOR_SPACE_HDR10_ST2084_EXT) {
            return 1u;
        }
        if (cs == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT) {
            return 2u;
        }
        return 0u;
    }();

    const bool stack_active = PostProcessPass::IsStackActive();
    const f32 indep_sharpness = PostProcessPass::EffectiveIndependentSharpness();
    // Fast-path single-pass CAS sharpening directly inside vulkan_present.frag when the 12-effect
    // post-processing stack is inactive (zero extra offscreen render target or TBDR pass!).
    const bool can_fuse_cas = !stack_active && indep_sharpness > 0.001f &&
                              window_adapt_uses_present_frag && post_shader_id == 0 &&
                              !depth_3d_active;
    const bool needs_hdr_post_pass = output_colorspace != 0u && !window_adapt_uses_present_frag;
    const bool run_post_process = stack_active ||
                                  (indep_sharpness > 0.001f && !can_fuse_cas) ||
                                  needs_hdr_post_pass;

    if (!run_post_process && post_process_was_active && post_process_pass.HasAllocatedResources()) {
        DrainAllPresentWork();
        post_process_pass.Release();
    }
    post_process_was_active = run_post_process;

    if (run_post_process) {
        const auto src_target = post_process_pass.PrepareSourceTarget(
            device, memory_allocator, image_index, image_count,
            VkExtent2D{.width = frame->width, .height = frame->height}, swapchain_view_format,
            window_adapt->GetRenderPass());
        if (src_target.framebuffer != VK_NULL_HANDLE) {
            window_adapt->Draw(device, rasterizer, scheduler, image_index, layers, framebuffers,
                               layout, src_target.framebuffer, src_target.extent, 0u, 0.0f);
            post_process_pass.Apply(device, scheduler, image_index, frame, output_colorspace);
        } else {
            window_adapt->Draw(device, rasterizer, scheduler, image_index, layers, framebuffers,
                               layout, frame, output_colorspace,
                               can_fuse_cas ? indep_sharpness : 0.0f);
        }
    } else {
        window_adapt->Draw(device, rasterizer, scheduler, image_index, layers, framebuffers, layout,
                           frame, output_colorspace, can_fuse_cas ? indep_sharpness : 0.0f);
    }
    const u64 draw_tick = scheduler.CurrentTick();
    last_draw_tick = draw_tick;
    frame->blit_tick = draw_tick;

    if (++image_index >= image_count) {
        image_index = 0;
    }
}

vk::Framebuffer BlitScreen::CreateFramebuffer(const Device& device, const Layout::FramebufferLayout& layout,
                                              VkImageView image_view,
                                              VkFormat current_view_format) {
    if (NeedsWindowAdaptRecreate(image_count, current_view_format)) {
        WaitForResources();
        swapchain_view_format = current_view_format;
        SetWindowAdaptPass(device);
        image_index = 0;
    }

    const VkExtent2D extent{
        .width = layout.width,
        .height = layout.height,
    };

    return CreateFramebuffer(device, image_view, extent, window_adapt->GetRenderPass());
}

vk::Framebuffer BlitScreen::CreateFramebuffer(const Device& device, const VkImageView& image_view, VkExtent2D extent,
                                              VkRenderPass render_pass) {
    return device.GetLogical().CreateFramebuffer(VkFramebufferCreateInfo{
        .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .renderPass = render_pass,
        .attachmentCount = 1,
        .pAttachments = &image_view,
        .width = extent.width,
        .height = extent.height,
        .layers = 1,
    });
}

} // namespace Vulkan
