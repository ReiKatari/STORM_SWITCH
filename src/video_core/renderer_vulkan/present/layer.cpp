// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2024 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <mutex>
#include <unordered_map>
#include <variant>
#include "video_core/present.h"
#include "video_core/renderer_vulkan/present/anti_alias_pass.h"
/* X11 defines */
#undef Success
#undef BadValue
#include "video_core/renderer_vulkan/vk_rasterizer.h"

#include "common/settings.h"
#include "core/dynamic_performance_scaler.h"
#include "video_core/framebuffer_config.h"
#include "video_core/renderer_vulkan/present/fsr.h"
#include "video_core/renderer_vulkan/present/sgsr.h"
#include "video_core/renderer_vulkan/present/fxaa.h"
#include "video_core/renderer_vulkan/present/layer.h"
#include "video_core/renderer_vulkan/present/present_push_constants.h"
#include "video_core/renderer_vulkan/present/smaa.h"
#include "video_core/renderer_vulkan/present/util.h"
#include "video_core/renderer_vulkan/vk_blit_screen.h"
#include "video_core/textures/decoders.h"

namespace Vulkan {

namespace {

constexpr u32 RAW_BUFFER_RELEASE_ACCEL_STREAK = 60;
std::mutex s_accel_streak_mutex;
std::unordered_map<const Layer*, u32> s_accel_streaks;

u32 GetBytesPerPixel(const Tegra::FramebufferConfig& framebuffer) {
    using namespace VideoCore::Surface;
    return BytesPerBlock(PixelFormatFromGPUPixelFormat(framebuffer.pixel_format));
}

std::size_t GetSizeInBytes(const Tegra::FramebufferConfig& framebuffer) {
    const std::size_t effective_stride =
        (std::max<std::size_t>)(1, framebuffer.stride != 0 ? framebuffer.stride : framebuffer.width);
    const std::size_t effective_height = (std::max<std::size_t>)(1, framebuffer.height);
    const std::size_t bpp = (std::max<std::size_t>)(1, GetBytesPerPixel(framebuffer));
    return effective_stride * effective_height * bpp;
}

VkFormat GetFormat(const Tegra::FramebufferConfig& framebuffer) {
    switch (framebuffer.pixel_format) {
    case Service::android::PixelFormat::Rgba8888:
    case Service::android::PixelFormat::Rgbx8888:
        return VK_FORMAT_A8B8G8R8_UNORM_PACK32;
    case Service::android::PixelFormat::Rgb565:
        return VK_FORMAT_R5G6B5_UNORM_PACK16;
    case Service::android::PixelFormat::Bgra8888:
        return VK_FORMAT_B8G8R8A8_UNORM;
    case Service::android::PixelFormat::Rgba1010102:
        return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    default:
        LOG_ERROR(Render_Vulkan, "Unknown framebuffer pixel format: {}",
                  static_cast<u32>(framebuffer.pixel_format));
        return VK_FORMAT_A8B8G8R8_UNORM_PACK32;
    }
}

} // Anonymous namespace

Layer::Layer(const Device& device, MemoryAllocator& memory_allocator_, Scheduler& scheduler_, Tegra::MaxwellDeviceMemoryManager& device_memory_, size_t image_count_, VkExtent2D output_size, VkDescriptorSetLayout layout, const PresentFilters& filters_, bool has_depth_binding_)
    : memory_allocator(memory_allocator_)
    , scheduler(scheduler_)
    , device_memory(device_memory_)
    , filters(filters_)
    , image_count((std::max<size_t>)(1, image_count_))
    , has_depth_binding(has_depth_binding_)
    , current_output_size{(std::max)(1u, output_size.width), (std::max)(1u, output_size.height)}
    , scaling_filter_setting(filters.get_scaling_filter())
{
    resource_ticks.resize(image_count, 0);
    CreateDescriptorPool(device);
    CreateDescriptorSets(device, layout);
    if (scaling_filter_setting == Settings::ScalingFilter::Fsr) {
        sr_filter.emplace<FSR>(device, memory_allocator, image_count, current_output_size);
    } else if (scaling_filter_setting == Settings::ScalingFilter::Fsr3 ||
               scaling_filter_setting == Settings::ScalingFilter::Fsr31) {
        sr_filter.emplace<FSR2::Pipeline>(
            device, memory_allocator, image_count, current_output_size,
            scaling_filter_setting == Settings::ScalingFilter::Fsr31);
    } else if (scaling_filter_setting == Settings::ScalingFilter::Sgsr) {
        sr_filter.emplace<SGSR>(device, memory_allocator, image_count, current_output_size, false);
    } else if (scaling_filter_setting == Settings::ScalingFilter::SgsrEdge) {
        sr_filter.emplace<SGSR>(device, memory_allocator, image_count, current_output_size, true);
    }
}

Layer::~Layer() {
    {
        std::scoped_lock lk{s_accel_streak_mutex};
        s_accel_streaks.erase(this);
    }
    ReleaseRawImages();
}

void Layer::ConfigureDraw(const Device& device, PresentPushConstants* out_push_constants,
                          VkDescriptorSet* out_descriptor_set, RasterizerVulkan& rasterizer,
                          VkSampler sampler, VkSampler depth_sampler, size_t image_index,
                          const Tegra::FramebufferConfig& framebuffer,
                          const Layout::FramebufferLayout& layout) {
    const auto texture_info = rasterizer.AccelerateDisplay(
        framebuffer, framebuffer.address + framebuffer.offset, framebuffer.stride);
    const u32 texture_width = texture_info ? texture_info->width : framebuffer.width;
    const u32 texture_height = texture_info ? texture_info->height : framebuffer.height;
    const u32 scaled_width = texture_info ? texture_info->scaled_width : texture_width;
    const u32 scaled_height = texture_info ? texture_info->scaled_height : texture_height;
    const bool use_accelerated = texture_info.has_value();
    const bool is_applet =
        (framebuffer.layer_stack_mask & (1U << 3)) == 0;

    if (resource_ticks.size() < image_count) {
        resource_ticks.resize(image_count, 0);
    }

    // Lazy-allocate CPU staging buffer and raw Vulkan images ONLY on software fallback frames,
    // and release them back to VMA after 60 consecutive accelerated frames (saves 30-96 MB RAM).
    if (!use_accelerated) {
        {
            std::scoped_lock lk{s_accel_streak_mutex};
            s_accel_streaks[this] = 0;
        }
        RefreshResources(device, framebuffer);
    } else if (!raw_images.empty() || buffer) {
        u32 streak = 0;
        {
            std::scoped_lock lk{s_accel_streak_mutex};
            streak = ++s_accel_streaks[this];
        }
        if (streak >= RAW_BUFFER_RELEASE_ACCEL_STREAK) {
            WaitForAllResources();
            ReleaseRawImages();
            raw_width = 0;
            raw_height = 0;
            {
                std::scoped_lock lk{s_accel_streak_mutex};
                s_accel_streaks[this] = 0;
            }
        }
    }

    const VkExtent2D current_render_extent{
        .width = (std::max)(1u, scaled_width),
        .height = (std::max)(1u, scaled_height),
    };

    SetAntiAliasPass(device, current_render_extent);

    const VkExtent2D raw_window_size{
        .width = (std::max)(1u, layout.screen.GetWidth()),
        .height = (std::max)(1u, layout.screen.GetHeight()),
    };
    VkExtent2D scaler_output_size = raw_window_size;
    // GH-139: Apply independent quality scaling factor when user selects Balanced/Performance/UltraPerformance
    // across any window adapting filter (preserving native resolution on default UltraQuality/NativeAA).
    const auto quality_mode = Settings::values.fsr2_quality_mode.GetValue();
    if (quality_mode == Settings::Fsr2QualityMode::Balanced ||
        quality_mode == Settings::Fsr2QualityMode::Performance ||
        quality_mode == Settings::Fsr2QualityMode::UltraPerformance) {
        const f32 scale_div = FSR2::GetScaleFactor(quality_mode);
        const f32 ratio = std::clamp(1.0f / (std::max)(1.0f, scale_div), 0.33f, 0.88f);
        const u32 scaled_w = (std::max)(320u, (static_cast<u32>(raw_window_size.width * ratio) + 1u) & ~1u);
        const u32 scaled_h = (std::max)(180u, (static_cast<u32>(raw_window_size.height * ratio) + 1u) & ~1u);
        scaler_output_size = {
            .width = (std::min)(raw_window_size.width, scaled_w),
            .height = (std::min)(raw_window_size.height, scaled_h),
        };
    }
    if (Settings::values.dynamic_performance_scaler.GetValue()) {
        const auto& ri = Settings::values.resolution_info;
        const float user_scale =
            (std::max)(0.25f, static_cast<float>(ri.up_scale) / static_cast<float>(1U << ri.down_shift));
        const float effective_scale = Core::DynamicPerformanceScaler::GetEffectiveScaleFactor();
        if (effective_scale < user_scale - 0.01f) {
            const float ratio = std::clamp(effective_scale / user_scale, 0.5f, 1.0f);
            const u32 scaled_w = (std::max)(320u, (static_cast<u32>(scaler_output_size.width * ratio) + 1u) & ~1u);
            const u32 scaled_h = (std::max)(180u, (static_cast<u32>(scaler_output_size.height * ratio) + 1u) & ~1u);
            scaler_output_size = {
                .width = (std::min)(scaler_output_size.width, scaled_w),
                .height = (std::min)(scaler_output_size.height, scaled_h),
            };
        }
    }
    UpdateScalingFilter(device, scaler_output_size);

    // Finish any pending renderpass
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Wait(resource_ticks[image_index]);
    SCOPE_EXIT {
        resource_ticks[image_index] = scheduler.CurrentTick();
    };

    if (!use_accelerated) {
        UpdateRawImage(framebuffer, image_index);
    }

    VkImage source_image = texture_info ? texture_info->image : *raw_images[image_index];
    VkImageView source_image_view =
        texture_info ? texture_info->image_view : *raw_image_views[image_index];

    if (auto* fxaa = std::get_if<FXAA>(&anti_alias)) {
        fxaa->Draw(device, scheduler, image_index, &source_image, &source_image_view);
    } else if (auto* smaa = std::get_if<SMAA>(&anti_alias)) {
        smaa->Draw(device, scheduler, image_index, &source_image, &source_image_view);
    }

    auto crop_rect = Tegra::NormalizeCrop(framebuffer, texture_width, texture_height);

    if (auto* fsr = std::get_if<FSR>(&sr_filter)) {
        source_image_view = fsr->Draw(device, scheduler, image_index, source_image, source_image_view, current_render_extent, crop_rect);
        crop_rect = {0, 0, 1, 1};
    } else if (auto* fsr3 = std::get_if<FSR2::Pipeline>(&sr_filter)) {
        if (!is_applet) {
            const VkImage d_mv_img = texture_info ? texture_info->depth_image : VK_NULL_HANDLE;
            const VkImageView d_mv_view =
                texture_info ? texture_info->depth_image_view : VK_NULL_HANDLE;
            source_image_view = fsr3->Draw(device, scheduler, image_index, source_image,
                                           source_image_view, current_render_extent, crop_rect,
                                           d_mv_img, d_mv_view);
            crop_rect = {0, 0, 1, 1};
        }
    } else if (auto* sgsr = std::get_if<SGSR>(&sr_filter)) {
        if (!is_applet) {
            source_image_view = sgsr->Draw(device, scheduler, image_index, source_image,
                                           source_image_view, current_render_extent, crop_rect);
            if (crop_rect.left == 0.0f && crop_rect.top == 0.0f &&
                crop_rect.right >= crop_rect.left && crop_rect.bottom >= crop_rect.top) {
                crop_rect = {0, 0, 1, 1};
            }
        }
    }

    const bool has_real_depth = has_depth_binding && texture_info &&
                                texture_info->depth_image != VK_NULL_HANDLE &&
                                texture_info->depth_image_view != VK_NULL_HANDLE;
    if (has_real_depth) {
        const VkImage d_img = texture_info->depth_image;
        scheduler.RequestOutsideRenderPassOperationContext();
        scheduler.Record([d_img](vk::CommandBuffer cmdbuf) {
            const VkImageMemoryBarrier barrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = d_img,
                .subresourceRange = {
                    .aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
                    .baseMipLevel = 0,
                    .levelCount = 1,
                    .baseArrayLayer = 0,
                    .layerCount = 1,
                },
            };
            cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                                       VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                       VK_PIPELINE_STAGE_TRANSFER_BIT,
                                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, barrier);
        });
    }
    SetMatrixData(device, *out_push_constants, layout, has_real_depth);
    SetVertexData(device, *out_push_constants, layout, crop_rect);

    const VkImageView d_view = has_real_depth ? texture_info->depth_image_view : source_image_view;
    const VkSampler d_sampler = (depth_sampler != VK_NULL_HANDLE) ? depth_sampler : sampler;
    UpdateDescriptorSet(device, source_image_view, sampler, d_view, d_sampler, image_index);
    *out_descriptor_set = descriptor_sets[image_index];
}

void Layer::CreateDescriptorPool(const Device& device) {
    const size_t total_desc = has_depth_binding ? (image_count * 2) : image_count;
    descriptor_pool = CreateWrappedDescriptorPool(device, total_desc, image_count);
}

void Layer::CreateDescriptorSets(const Device& device, VkDescriptorSetLayout layout) {
    const std::vector layouts(image_count, layout);
    descriptor_sets = CreateWrappedDescriptorSets(descriptor_pool, layouts);
    cached_descriptors.assign(image_count, CachedDescriptor{});
}

void Layer::CreateStagingBuffer(const Device& device, const Tegra::FramebufferConfig& framebuffer) {
    const VkBufferCreateInfo ci{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .size = CalculateBufferSize(framebuffer),
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                 VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
    };

    buffer = memory_allocator.CreateBuffer(ci, MemoryUsage::Upload);
}

void Layer::CreateRawImages(const Device& device, const Tegra::FramebufferConfig& framebuffer) {
    const auto format = GetFormat(framebuffer);
    resource_ticks.resize(image_count);
    raw_images.resize(image_count);
    raw_image_views.resize(image_count);

    const VkComponentMapping raw_components{
        .r = VK_COMPONENT_SWIZZLE_IDENTITY,
        .g = VK_COMPONENT_SWIZZLE_IDENTITY,
        .b = VK_COMPONENT_SWIZZLE_IDENTITY,
        .a = VK_COMPONENT_SWIZZLE_ONE,
    };

    const VkExtent2D raw_extent{
        .width = (std::max)(1u, framebuffer.width),
        .height = (std::max)(1u, framebuffer.height),
    };
    for (size_t i = 0; i < image_count; ++i) {
        raw_images[i] = CreateWrappedImage(memory_allocator, raw_extent, format);
        raw_image_views[i] = CreateWrappedImageView(device, raw_images[i], format, raw_components);
    }
}

void Layer::WaitForAllResources() {
    for (u64& tick : resource_ticks) {
        if (tick != 0) {
            scheduler.Wait(tick);
            tick = 0;
        }
    }
}

void Layer::RefreshResources(const Device& device, const Tegra::FramebufferConfig& framebuffer) {
    if (framebuffer.width == raw_width && framebuffer.height == raw_height &&
        framebuffer.pixel_format == pixel_format && !raw_images.empty() && buffer) {
        return;
    }

    WaitForAllResources();

    raw_width = framebuffer.width;
    raw_height = framebuffer.height;
    pixel_format = framebuffer.pixel_format;

    ReleaseRawImages();
    CreateStagingBuffer(device, framebuffer);
    CreateRawImages(device, framebuffer);
}

void Layer::SetAntiAliasPass(const Device& device, VkExtent2D render_area) {
    const auto active_aa = filters.get_anti_aliasing();
    if (anti_alias_setting == active_aa &&
        current_aa_extent.width == render_area.width &&
        current_aa_extent.height == render_area.height) {
        return;
    }

    if (!std::holds_alternative<std::monostate>(anti_alias)) {
        WaitForAllResources();
    }

    anti_alias_setting = active_aa;
    current_aa_extent = render_area;

    const u32 max_dim = (std::min)({device.GetMaxImageDimension2D(),
                                    device.GetMaxFramebufferWidth(),
                                    device.GetMaxFramebufferHeight()});
    const u64 aa_pixels = static_cast<u64>(render_area.width) * static_cast<u64>(render_area.height);
    // Above 4K (3X..8X), native supersampling downscaling already provides superior anti-aliasing,
    // whereas full-res FP16 SMAA/FXAA buffers consume 2-8+ GB of VRAM and risk OOM/stalls.
    if (render_area.width == 0 || render_area.height == 0 ||
        render_area.width > max_dim || render_area.height > max_dim ||
        aa_pixels > 3840ULL * 2160ULL) {
        if (anti_alias_setting != Settings::AntiAliasing::None) {
            LOG_INFO(Render_Vulkan,
                     "Bypassing post-process AA pass at {}x{} (supersampled >=3X / max {})",
                     render_area.width, render_area.height, max_dim);
        }
        anti_alias.emplace<std::monostate>();
        return;
    }

    try {
        switch (anti_alias_setting) {
        case Settings::AntiAliasing::Fxaa:
            anti_alias.emplace<FXAA>(device, memory_allocator, image_count, render_area);
            break;
        case Settings::AntiAliasing::Smaa:
            anti_alias.emplace<SMAA>(device, memory_allocator, image_count, render_area);
            break;
        default:
            anti_alias.emplace<std::monostate>();
            break;
        }
    } catch (const vk::Exception& e) {
        LOG_WARNING(Render_Vulkan,
                    "AA pass allocation failed at {}x{} ({}); falling back to no AA",
                    render_area.width, render_area.height, e.what());
        anti_alias.emplace<std::monostate>();
    }
}

void Layer::UpdateScalingFilter(const Device& device, VkExtent2D output_size) {
    const auto active_filter = filters.get_scaling_filter();
    if (scaling_filter_setting == active_filter &&
        current_output_size.width == output_size.width &&
        current_output_size.height == output_size.height) {
        return;
    }

    if (!std::holds_alternative<std::monostate>(sr_filter)) {
        WaitForAllResources();
    }

    scaling_filter_setting = active_filter;
    current_output_size = output_size;

    try {
        if (scaling_filter_setting == Settings::ScalingFilter::Fsr) {
            sr_filter.emplace<FSR>(device, memory_allocator, image_count, current_output_size);
        } else if (scaling_filter_setting == Settings::ScalingFilter::Fsr3 ||
                   scaling_filter_setting == Settings::ScalingFilter::Fsr31) {
            sr_filter.emplace<FSR2::Pipeline>(
                device, memory_allocator, image_count, current_output_size,
                scaling_filter_setting == Settings::ScalingFilter::Fsr31);
        } else if (scaling_filter_setting == Settings::ScalingFilter::Sgsr) {
            sr_filter.emplace<SGSR>(device, memory_allocator, image_count, current_output_size, false);
        } else if (scaling_filter_setting == Settings::ScalingFilter::SgsrEdge) {
            sr_filter.emplace<SGSR>(device, memory_allocator, image_count, current_output_size, true);
        } else {
            sr_filter.emplace<std::monostate>();
        }
    } catch (const vk::Exception& e) {
        LOG_WARNING(Render_Vulkan,
                    "Scaling filter allocation failed at {}x{} ({}); falling back to default",
                    output_size.width, output_size.height, e.what());
        sr_filter.emplace<std::monostate>();
    }
}

void Layer::ReleaseRawImages() {
    for (u64& tick : resource_ticks) {
        if (tick != 0) {
            scheduler.Wait(tick);
            tick = 0;
        }
    }
    raw_image_views.clear();
    raw_images.clear();
    buffer.reset();
}

u64 Layer::CalculateBufferSize(const Tegra::FramebufferConfig& framebuffer) const {
    return GetSizeInBytes(framebuffer) * image_count;
}

u64 Layer::GetRawImageOffset(const Tegra::FramebufferConfig& framebuffer,
                             size_t image_index) const {
    return GetSizeInBytes(framebuffer) * image_index;
}

void Layer::SetMatrixData(const Device& device, PresentPushConstants& data, const Layout::FramebufferLayout& layout, bool has_real_depth) const {
    data.modelview_matrix = MakeOrthographicMatrix(f32(layout.width), static_cast<f32>(layout.height));
    static const auto s_start_time = std::chrono::steady_clock::now();
    const float elapsed_sec = std::chrono::duration<float>(std::chrono::steady_clock::now() - s_start_time).count();
    data.modelview_matrix[8] = static_cast<f32>(Settings::values.post_processing_shader.GetValue());
    data.modelview_matrix[9] = elapsed_sec;
    data.modelview_matrix[10] = static_cast<f32>(std::max(1u, layout.screen.GetWidth()));
    data.modelview_matrix[11] = static_cast<f32>(std::max(1u, layout.screen.GetHeight()));

    const u32 mode_u = static_cast<u32>(Settings::values.depth_3d_mode.GetValue());
    const u32 swap_bit = Settings::values.depth_3d_swap_eyes.GetValue() ? 16u : 0u;
    const u32 depth_bit = has_real_depth ? 32u : 0u;
    const int strength_pct = std::clamp(Settings::values.depth_3d_strength.GetValue(), 0, 100);
    const int conv_pct = std::clamp(Settings::values.depth_3d_convergence.GetValue(), 0, 100);
    const f32 tilt_x = std::clamp(Settings::values.depth_3d_tilt_x.load(std::memory_order_relaxed), -1.0f, 1.0f);
    const f32 tilt_y = std::clamp(Settings::values.depth_3d_tilt_y.load(std::memory_order_relaxed), -1.0f, 1.0f);
    // Pack into unused columns/elements of modelview_matrix[0].zw and [1].zw to fit within Vulkan's 128-byte limit
    data.modelview_matrix[2] = static_cast<f32>(mode_u | swap_bit | depth_bit);
    data.modelview_matrix[3] = tilt_x;
    data.modelview_matrix[6] = tilt_y;
    data.modelview_matrix[7] = static_cast<f32>(strength_pct * 256 + conv_pct);
}

void Layer::SetVertexData(const Device& device, PresentPushConstants& data, const Layout::FramebufferLayout& layout, const Common::Rectangle<f32>& crop) const {
    // Map the coordinates to the screen.
    const auto& screen = layout.screen;
    const auto x = f32(screen.left);
    const auto y = f32(screen.top);
    const auto w = f32(screen.GetWidth());
    const auto h = f32(screen.GetHeight());

    data.vertices[0] = ScreenRectVertex(x, y, crop.left, crop.top);
    data.vertices[1] = ScreenRectVertex(x + w, y, crop.right, crop.top);
    data.vertices[2] = ScreenRectVertex(x, y + h, crop.left, crop.bottom);
    data.vertices[3] = ScreenRectVertex(x + w, y + h, crop.right, crop.bottom);
}

void Layer::UpdateDescriptorSet(const Device& device, VkImageView image_view, VkSampler sampler, VkImageView depth_view, VkSampler depth_sampler, size_t image_index) {
    if (image_index < cached_descriptors.size()) {
        auto& cache = cached_descriptors[image_index];
        if (cache.image_view == image_view && cache.sampler == sampler &&
            (!has_depth_binding || (cache.depth_view == depth_view && cache.depth_sampler == depth_sampler))) {
            return;
        }
        cache.image_view = image_view;
        cache.sampler = sampler;
        cache.depth_view = depth_view;
        cache.depth_sampler = depth_sampler;
    }
    const VkDescriptorImageInfo image_info{
        .sampler = sampler,
        .imageView = image_view,
        .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
    };
    const VkDescriptorImageInfo depth_info{
        .sampler = depth_sampler,
        .imageView = depth_view,
        .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
    };

    if (has_depth_binding) {
        const std::array<VkWriteDescriptorSet, 2> writes{{
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = nullptr,
                .dstSet = descriptor_sets[image_index],
                .dstBinding = 0,
                .dstArrayElement = 0,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .pImageInfo = &image_info,
                .pBufferInfo = nullptr,
                .pTexelBufferView = nullptr,
            },
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = nullptr,
                .dstSet = descriptor_sets[image_index],
                .dstBinding = 1,
                .dstArrayElement = 0,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .pImageInfo = &depth_info,
                .pBufferInfo = nullptr,
                .pTexelBufferView = nullptr,
            },
        }};
        device.GetLogical().UpdateDescriptorSets(writes, {});
    } else {
        const VkWriteDescriptorSet sampler_write{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .pNext = nullptr,
            .dstSet = descriptor_sets[image_index],
            .dstBinding = 0,
            .dstArrayElement = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &image_info,
            .pBufferInfo = nullptr,
            .pTexelBufferView = nullptr,
        };
        device.GetLogical().UpdateDescriptorSets(std::array{sampler_write}, {});
    }
}

void Layer::UpdateRawImage(const Tegra::FramebufferConfig& framebuffer, size_t image_index) {
    if (framebuffer.width == 0 || framebuffer.height == 0 || !buffer ||
        image_index >= raw_images.size()) {
        return;
    }
    const std::span<u8> mapped_span = buffer.Mapped();

    const u64 image_offset = GetRawImageOffset(framebuffer, image_index);

    const DAddr framebuffer_addr = framebuffer.address + framebuffer.offset;
    const u8* const host_ptr = device_memory.GetPointer<u8>(framebuffer_addr);

    // TODO(Rodrigo): Read this from HLE
    constexpr u32 block_height_log2 = 4;
    const u32 bytes_per_pixel = GetBytesPerPixel(framebuffer);
    const u32 effective_stride = framebuffer.stride != 0 ? framebuffer.stride : framebuffer.width;
    const u64 linear_size{GetSizeInBytes(framebuffer)};
    const u64 tiled_size{Tegra::Texture::CalculateSize(
        true, bytes_per_pixel, effective_stride, framebuffer.height, 1, block_height_log2, 0)};
    if (host_ptr) {
        Tegra::Texture::UnswizzleTexture(
            mapped_span.subspan(image_offset, linear_size), std::span(host_ptr, tiled_size),
            bytes_per_pixel, framebuffer.width, framebuffer.height, 1, block_height_log2, 0, 1, framebuffer.native_tiling);
        buffer.Flush();  // Ensure host writes are visible before the GPU copy.
    }

    const VkBufferImageCopy copy{
        .bufferOffset = image_offset,
        .bufferRowLength = 0,
        .bufferImageHeight = 0,
        .imageSubresource =
            {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .mipLevel = 0,
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
        .imageOffset = {.x = 0, .y = 0, .z = 0},
        .imageExtent =
            {
                .width = framebuffer.width,
                .height = framebuffer.height,
                .depth = 1,
            },
    };
    scheduler.Record([this, copy, index = image_index](vk::CommandBuffer cmdbuf) {
        const VkImage image = *raw_images[index];
        const VkImageMemoryBarrier base_barrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = 0,
            .dstAccessMask = 0,
            .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
            .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange{
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel = 0,
                .levelCount = 1,
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
        };
        VkImageMemoryBarrier read_barrier = base_barrier;
        read_barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        read_barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        read_barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;

        VkImageMemoryBarrier write_barrier = base_barrier;
        write_barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        write_barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        write_barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;

        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                               read_barrier);
        cmdbuf.CopyBufferToImage(*buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, copy);
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT,
                               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                               0, write_barrier);
    });
}

} // namespace Vulkan
