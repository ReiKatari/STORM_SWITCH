// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <mutex>
#include <optional>
#include <span>
#include <memory>
#include <unordered_map>
#include <vector>
#include <boost/container/small_vector.hpp>
#include <bit>
#include <numeric>
#include "common/bit_util.h"
#include "common/logging.h"
#include "common/scope_exit.h"
#include "common/settings.h"
#include "common/thermal_governor.h"
#include "core/perf_bottleneck.h"

#include "video_core/renderer_vulkan/vk_texture_cache.h"
#include "video_core/nx2.h"
#include "video_core/gpu_logging/gpu_logging.h"

#include "video_core/engines/fermi_2d.h"
#include "video_core/renderer_vulkan/blit_image.h"
#include "video_core/renderer_vulkan/maxwell_to_vk.h"
#include "video_core/renderer_vulkan/vk_compute_pass.h"
#include "video_core/renderer_vulkan/vk_render_pass_cache.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_staging_buffer_pool.h"
#include "video_core/renderer_vulkan/vk_update_descriptor.h"
#include "video_core/surface.h"
#include "video_core/texture_cache/formatter.h"
#include "video_core/texture_cache/samples_helper.h"
#include "video_core/texture_cache/transcode_bcn_etc2.h"
#include "video_core/texture_cache/util.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_memory_allocator.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"
#include "video_core/textures/decoders.h"
#include "video_core/textures/nx2_compression.h"

namespace Vulkan {

using Tegra::Engines::Fermi2D;
using Tegra::Texture::SwizzleSource;
using Tegra::Texture::TextureMipmapFilter;
using VideoCommon::BufferImageCopy;
using VideoCommon::ImageFlagBits;
using VideoCommon::ImageInfo;
using VideoCommon::ImageType;
using VideoCommon::SubresourceRange;
using VideoCore::Surface::BytesPerBlock;
using VideoCore::Surface::HasAlpha;
using VideoCore::Surface::IsPixelFormatASTC;
using VideoCore::Surface::IsPixelFormatInteger;
using VideoCore::Surface::IsPixelFormatSRGB;
using VideoCore::Surface::SurfaceType;

namespace {
constexpr bool ENABLE_MSAA_RESOLVE_CONSUME = true;
constexpr bool ENABLE_MSAA_COLOR_DISCARD = true;

struct TempBufferUsageState {
    u64 frame_counter{0};
    std::array<u64, 64> last_used_frame{};
    std::array<u64, 64> last_used_tick{};
};

std::mutex g_temp_buffer_usage_mutex;
std::unordered_map<const TextureCacheRuntime*, TempBufferUsageState> g_temp_buffer_usage;

void NoteTempBufferUsed(const TextureCacheRuntime* rt, size_t level, u64 tick) noexcept {
    if (level >= 64) {
        return;
    }
    std::scoped_lock lk{g_temp_buffer_usage_mutex};
    auto& st = g_temp_buffer_usage[rt];
    st.last_used_frame[level] = st.frame_counter;
    st.last_used_tick[level] = tick;
}

void EraseTempBufferState(const TextureCacheRuntime* rt) noexcept {
    std::scoped_lock lk{g_temp_buffer_usage_mutex};
    g_temp_buffer_usage.erase(rt);
}

[[nodiscard]] constexpr bool NeedsExplicitBorderColorFormat(VkFormat format) {
    switch (format) {
    case VK_FORMAT_B4G4R4A4_UNORM_PACK16:
    case VK_FORMAT_B5G6R5_UNORM_PACK16:
    case VK_FORMAT_B5G5R5A1_UNORM_PACK16:
        return true;
    default:
        return false;
    }
}

constexpr VkBorderColor ConvertBorderColor(const std::array<float, 4>& color) {
    if (color == std::array<float, 4>{0, 0, 0, 0}) {
        return VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    } else if (color == std::array<float, 4>{0, 0, 0, 1}) {
        return VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    } else if (color == std::array<float, 4>{1, 1, 1, 1}) {
        return VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    }
    if (color[0] >= 0.99f && color[1] < 0.01f && color[2] < 0.01f) {
        // Depth/red-channel samplers (shadow maps) store far-plane border 1.0f in R only.
        return VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    }
    if (color[0] + color[1] + color[2] > 1.35f) {
        // If color elements are brighter than roughly 0.5 average, use white border
        return VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    } else if (color[3] > 0.5f) {
        return VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    } else {
        return VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    }
}

[[nodiscard]] VkImageType ConvertImageType(const ImageType type) {
    switch (type) {
    case ImageType::e1D:
        return VK_IMAGE_TYPE_1D;
    case ImageType::e2D:
    case ImageType::Linear:
        return VK_IMAGE_TYPE_2D;
    case ImageType::e3D:
        return VK_IMAGE_TYPE_3D;
    case ImageType::Buffer:
        break;
    }
    LOG_ERROR(Render_Vulkan, "Invalid image type={}", type);
    return VK_IMAGE_TYPE_2D;
}

[[nodiscard]] VkSampleCountFlagBits ConvertSampleCount(u32 num_samples) {
    if (num_samples >= 1 && num_samples <= 16 && std::has_single_bit(num_samples)) {
        return static_cast<VkSampleCountFlagBits>(num_samples);
    }
    LOG_ERROR(Render_Vulkan, "Invalid number of samples={}", num_samples);
    return VK_SAMPLE_COUNT_1_BIT;
}

[[nodiscard]] VkImageUsageFlags ImageUsageFlags(const Device& device,
                                                const MaxwellToVK::FormatInfo& info,
                                                PixelFormat format) {
    VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                              VK_IMAGE_USAGE_SAMPLED_BIT;
    if (info.attachable) {
        switch (VideoCore::Surface::GetFormatType(format)) {
        case VideoCore::Surface::SurfaceType::ColorTexture:
            usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
            if (device.UseInPassFeedbackLoopBarrier()) {
                usage |= VK_IMAGE_USAGE_ATTACHMENT_FEEDBACK_LOOP_BIT_EXT;
            }
            break;
        case VideoCore::Surface::SurfaceType::Depth:
        case VideoCore::Surface::SurfaceType::Stencil:
        case VideoCore::Surface::SurfaceType::DepthStencil:
            usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
            if (device.UseInPassFeedbackLoopBarrier()) {
                usage |= VK_IMAGE_USAGE_ATTACHMENT_FEEDBACK_LOOP_BIT_EXT;
            }
            break;
        default:
            LOG_ERROR(Render_Vulkan, "Invalid surface type");
            break;
        }
    }
    if (info.storage) {
        usage |= VK_IMAGE_USAGE_STORAGE_BIT;
    }
    return usage;
}

[[nodiscard]] bool WillUseAcceleratedAstcDecode(const Device& device, const ImageInfo& info) {
    if (!IsPixelFormatASTC(info.format) || device.IsOptimalAstcSupported()) {
        return false;
    }
    const auto mode = Settings::values.accelerate_astc.GetValue();
    if (mode != Settings::AstcDecodeMode::Gpu && mode != Settings::AstcDecodeMode::Hybrid) {
        return false;
    }
    return VideoCommon::EffectiveAstcRecompression(info) ==
               Settings::AstcRecompression::Uncompressed &&
           info.size.depth == 1 && info.type != ImageType::Linear && info.type != ImageType::Buffer;
}

[[nodiscard]] VkImageCreateInfo MakeImageCreateInfo(const Device& device, const ImageInfo& info,
                                                    std::optional<VkFormat> format_override = {}) {
    auto format_info =
        MaxwellToVK::SurfaceFormat(device, FormatType::Optimal, false, info.format);
    if (format_override) {
        format_info.format = *format_override;
        format_info.attachable = false;
        format_info.storage = device.IsFormatSupported(
            *format_override, VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT, FormatType::Optimal);
    }
    VkImageCreateFlags flags{};
    if (info.type == ImageType::e2D && info.resources.layers >= 6 &&
        info.size.width == info.size.height && !device.HasBrokenCubeImageCompatibility()) {
        flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    }
    if (info.type == ImageType::e3D) {
        flags |= VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT;
    }
    const auto [samples_x, samples_y] = VideoCommon::SamplesLog2(info.num_samples);
    return VkImageCreateInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = nullptr,
        .flags = flags,
        .imageType = ConvertImageType(info.type),
        .format = format_info.format,
        .extent{
            .width = info.size.width >> samples_x,
            .height = info.size.height >> samples_y,
            .depth = info.size.depth,
        },
        .mipLevels = static_cast<u32>(info.resources.levels),
        .arrayLayers = static_cast<u32>(info.resources.layers),
        .samples = device.ClampSampleCount(ConvertSampleCount(info.num_samples)),
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = ImageUsageFlags(device, format_info, info.format),
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
}

[[nodiscard]] bool IsUnwrittenSparse(const ImageInfo& info, GPUVAddr gpu_addr) {
    if (!Tegra::Nx2SparseHeuristicEnabled()) {
        return false;
    }
    const u64 min_size = Tegra::Nx2SparseUnwrittenMinBytes();
    const u64 size = VideoCommon::CalculateGuestSizeInBytes(info);
    return size >= min_size && info.type != ImageType::e1D && info.type != ImageType::Buffer &&
           info.type != ImageType::Linear && Tegra::Nx2SparseUnwritten(gpu_addr, size);
}

[[nodiscard]] vk::Image MakeImage(const Device& device, const MemoryAllocator& allocator,
                                  const ImageInfo& info, std::span<const VkFormat> view_formats,
                                  std::optional<VkFormat> format_override = {},
                                  bool unbacked = false) {
    if (info.type == ImageType::Buffer) {
        return vk::Image{};
    }
    VkImageCreateInfo image_ci = MakeImageCreateInfo(device, info, format_override);
    const VkImageFormatListCreateInfo image_format_list = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO,
        .pNext = nullptr,
        .viewFormatCount = static_cast<u32>(view_formats.size()),
        .pViewFormats = view_formats.data(),
    };
    if (view_formats.size() > 1) {
        image_ci.flags |=
            VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;

        const bool has_storage_compatible_view =
            std::any_of(view_formats.begin(), view_formats.end(), [&device](VkFormat view_format) {
                return device.IsFormatSupported(view_format, VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT,
                                                FormatType::Optimal);
            });
        if (has_storage_compatible_view) {
            image_ci.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
        }

        if (device.IsKhrImageFormatListSupported()) {
            image_ci.pNext = &image_format_list;
        }
    }
    VkImageCompressionControlEXT compression_control{};
    if (image_ci.samples > VK_SAMPLE_COUNT_1_BIT &&
        (device.IsQualcomm() || device.IsTurnip()) &&
        device.IsExtImageCompressionControlSupported()) {
        compression_control = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_COMPRESSION_CONTROL_EXT,
            .pNext = image_ci.pNext,
            .flags = VK_IMAGE_COMPRESSION_DISABLED_EXT,
            .compressionControlPlaneCount = 0,
            .pFixedRateFlags = nullptr,
        };
        image_ci.pNext = &compression_control;
    }
    if (unbacked) {
        if (vk::Image image = allocator.CreateUnbackedImage(image_ci)) {
            return image;
        }
    }
    return allocator.CreateImage(image_ci);
}

[[nodiscard]] vk::ImageView MakeStorageView(const vk::Device& device, u32 level, VkImage image,
                                            VkFormat format) {
    static constexpr VkImageViewUsageCreateInfo storage_image_view_usage_create_info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO,
        .pNext = nullptr,
        .usage = VK_IMAGE_USAGE_STORAGE_BIT,
    };
    return device.CreateImageView(VkImageViewCreateInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .pNext = &storage_image_view_usage_create_info,
        .flags = 0,
        .image = image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY,
        .format = format,
        .components{
            .r = VK_COMPONENT_SWIZZLE_IDENTITY,
            .g = VK_COMPONENT_SWIZZLE_IDENTITY,
            .b = VK_COMPONENT_SWIZZLE_IDENTITY,
            .a = VK_COMPONENT_SWIZZLE_IDENTITY,
        },
        .subresourceRange{
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel = level,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = VK_REMAINING_ARRAY_LAYERS,
        },
    });
}

[[nodiscard]] VkImageAspectFlags ImageAspectMask(PixelFormat format) {
    switch (VideoCore::Surface::GetFormatType(format)) {
    case VideoCore::Surface::SurfaceType::ColorTexture:
        return VK_IMAGE_ASPECT_COLOR_BIT;
    case VideoCore::Surface::SurfaceType::Depth:
        return VK_IMAGE_ASPECT_DEPTH_BIT;
    case VideoCore::Surface::SurfaceType::Stencil:
        return VK_IMAGE_ASPECT_STENCIL_BIT;
    case VideoCore::Surface::SurfaceType::DepthStencil:
        return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    default:
        LOG_ERROR(Render_Vulkan, "Invalid surface type");
        return VkImageAspectFlags{};
    }
}

[[nodiscard]] bool IsLdrAstcFormat(VkFormat format) {
    return format >= VK_FORMAT_ASTC_4x4_UNORM_BLOCK && format <= VK_FORMAT_ASTC_12x12_SRGB_BLOCK;
}

[[nodiscard]] VkImageAspectFlags ImageViewAspectMask(const VideoCommon::ImageViewInfo& info) {
    if (info.IsRenderTarget()) {
        return ImageAspectMask(info.format);
    }
    bool any_r =
        std::ranges::any_of(info.Swizzle(), [](SwizzleSource s) { return s == SwizzleSource::R; });
    switch (info.format) {
    case PixelFormat::D24_UNORM_S8_UINT:
    case PixelFormat::D32_FLOAT_S8_UINT:
        // R = depth, G = stencil
        return any_r ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_STENCIL_BIT;
    case PixelFormat::S8_UINT_D24_UNORM:
        // R = stencil, G = depth
        return any_r ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
    case PixelFormat::D16_UNORM:
    case PixelFormat::D32_FLOAT:
    case PixelFormat::X8_D24_UNORM:
        return VK_IMAGE_ASPECT_DEPTH_BIT;
    case PixelFormat::S8_UINT:
        return VK_IMAGE_ASPECT_STENCIL_BIT;
    default:
        return VK_IMAGE_ASPECT_COLOR_BIT;
    }
}

[[nodiscard]] VkComponentSwizzle ComponentSwizzle(SwizzleSource swizzle) {
    switch (swizzle) {
    case SwizzleSource::Zero:
        return VK_COMPONENT_SWIZZLE_ZERO;
    case SwizzleSource::R:
        return VK_COMPONENT_SWIZZLE_R;
    case SwizzleSource::G:
        return VK_COMPONENT_SWIZZLE_G;
    case SwizzleSource::B:
        return VK_COMPONENT_SWIZZLE_B;
    case SwizzleSource::A:
        return VK_COMPONENT_SWIZZLE_A;
    case SwizzleSource::OneFloat:
    case SwizzleSource::OneInt:
        return VK_COMPONENT_SWIZZLE_ONE;
    }
    LOG_ERROR(Render_Vulkan, "Invalid swizzle={}", swizzle);
    return VK_COMPONENT_SWIZZLE_ZERO;
}

void SanitizeDepthStencilSwizzle(std::array<SwizzleSource, 4>& swizzle,
                                 bool supports_depth_stencil_swizzle_one) {
    if (supports_depth_stencil_swizzle_one) {
        return;
    }
    std::replace_if(swizzle.begin(), swizzle.end(),
                    [](SwizzleSource value) {
                        return value == SwizzleSource::OneFloat ||
                               value == SwizzleSource::OneInt;
                    },
                    SwizzleSource::Zero);
}

[[nodiscard]] VkImageViewType ImageViewType(Shader::TextureType type) {
    switch (type) {
    case Shader::TextureType::Color1D:
        return VK_IMAGE_VIEW_TYPE_1D;
    case Shader::TextureType::Color2D:
    case Shader::TextureType::Color2DRect:
        return VK_IMAGE_VIEW_TYPE_2D;
    case Shader::TextureType::ColorCube:
        return VK_IMAGE_VIEW_TYPE_CUBE;
    case Shader::TextureType::Color3D:
        return VK_IMAGE_VIEW_TYPE_3D;
    case Shader::TextureType::ColorArray1D:
        return VK_IMAGE_VIEW_TYPE_1D_ARRAY;
    case Shader::TextureType::ColorArray2D:
        return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    case Shader::TextureType::ColorArrayCube:
        return VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
    case Shader::TextureType::Buffer:
        LOG_WARNING(Render_Vulkan, "Texture buffers can't be image views");
        return VK_IMAGE_VIEW_TYPE_1D;
    }
    LOG_ERROR(Render_Vulkan, "Invalid image view type={}", type);
    return VK_IMAGE_VIEW_TYPE_2D;
}

[[nodiscard]] VkImageViewType ImageViewType(VideoCommon::ImageViewType type) {
    switch (type) {
    case VideoCommon::ImageViewType::e1D:
        return VK_IMAGE_VIEW_TYPE_1D;
    case VideoCommon::ImageViewType::e2D:
    case VideoCommon::ImageViewType::Rect:
        return VK_IMAGE_VIEW_TYPE_2D;
    case VideoCommon::ImageViewType::Cube:
        return VK_IMAGE_VIEW_TYPE_CUBE;
    case VideoCommon::ImageViewType::e3D:
        return VK_IMAGE_VIEW_TYPE_3D;
    case VideoCommon::ImageViewType::e1DArray:
        return VK_IMAGE_VIEW_TYPE_1D_ARRAY;
    case VideoCommon::ImageViewType::e2DArray:
        return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    case VideoCommon::ImageViewType::CubeArray:
        return VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
    case VideoCommon::ImageViewType::Buffer:
        LOG_WARNING(Render_Vulkan, "Texture buffers can't be image views");
        return VK_IMAGE_VIEW_TYPE_1D;
    }
    LOG_ERROR(Render_Vulkan, "Invalid image view type={}", type);
    return VK_IMAGE_VIEW_TYPE_2D;
}

[[nodiscard]] VkImageSubresourceLayers MakeImageSubresourceLayers(
    VideoCommon::SubresourceLayers subresource, VkImageAspectFlags aspect_mask) {
    return VkImageSubresourceLayers{
        .aspectMask = aspect_mask,
        .mipLevel = static_cast<u32>(subresource.base_level),
        .baseArrayLayer = static_cast<u32>(subresource.base_layer),
        .layerCount = static_cast<u32>(subresource.num_layers),
    };
}

[[nodiscard]] VkOffset3D MakeOffset3D(VideoCommon::Offset3D offset3d) {
    return VkOffset3D{
        .x = offset3d.x,
        .y = offset3d.y,
        .z = offset3d.z,
    };
}

[[nodiscard]] VkExtent3D MakeExtent3D(VideoCommon::Extent3D extent3d) {
    return VkExtent3D{
        .width = static_cast<u32>(extent3d.width),
        .height = static_cast<u32>(extent3d.height),
        .depth = static_cast<u32>(extent3d.depth),
    };
}

[[nodiscard]] VkImageCopy MakeImageCopy(const VideoCommon::ImageCopy& copy,
                                        VkImageAspectFlags aspect_mask) noexcept {
    return VkImageCopy{
        .srcSubresource = MakeImageSubresourceLayers(copy.src_subresource, aspect_mask),
        .srcOffset = MakeOffset3D(copy.src_offset),
        .dstSubresource = MakeImageSubresourceLayers(copy.dst_subresource, aspect_mask),
        .dstOffset = MakeOffset3D(copy.dst_offset),
        .extent = MakeExtent3D(copy.extent),
    };
}

[[nodiscard]] VkBufferImageCopy MakeBufferImageCopy(const VideoCommon::ImageCopy& copy, bool is_src,
                                                    VkImageAspectFlags aspect_mask) noexcept {
    return VkBufferImageCopy{
        .bufferOffset = 0,
        .bufferRowLength = 0,
        .bufferImageHeight = 0,
        .imageSubresource = MakeImageSubresourceLayers(
            is_src ? copy.src_subresource : copy.dst_subresource, aspect_mask),
        .imageOffset = MakeOffset3D(is_src ? copy.src_offset : copy.dst_offset),
        .imageExtent = MakeExtent3D(copy.extent),
    };
}

[[maybe_unused]] [[nodiscard]] boost::container::small_vector<VkBufferCopy, 16>
TransformBufferCopies(std::span<const VideoCommon::BufferCopy> copies, size_t buffer_offset) {
    boost::container::small_vector<VkBufferCopy, 16> result(copies.size());
    std::ranges::transform(
        copies, result.begin(), [buffer_offset](const VideoCommon::BufferCopy& copy) {
            return VkBufferCopy{
                .srcOffset = static_cast<VkDeviceSize>(copy.src_offset + buffer_offset),
                .dstOffset = static_cast<VkDeviceSize>(copy.dst_offset),
                .size = static_cast<VkDeviceSize>(copy.size),
            };
        });
    return result;
}

[[nodiscard]] boost::container::small_vector<VkBufferImageCopy, 16> TransformBufferImageCopies(
    std::span<const BufferImageCopy> copies, size_t buffer_offset, VkImageAspectFlags aspect_mask) {
    const bool panvk_magenta_fix = Settings::values.enable_panvk_magenta_fix.GetValue();
    struct Maker {
        VkBufferImageCopy operator()(const BufferImageCopy& copy) const {
            VkBufferImageCopy region{};
            region.bufferOffset = copy.buffer_offset + buffer_offset;
            region.bufferRowLength = copy.buffer_row_length;
            region.bufferImageHeight = copy.buffer_image_height;
            region.imageSubresource = VkImageSubresourceLayers{
                .aspectMask = aspect_mask,
                .mipLevel = static_cast<u32>(copy.image_subresource.base_level),
                .baseArrayLayer = static_cast<u32>(copy.image_subresource.base_layer),
                .layerCount = static_cast<u32>(copy.image_subresource.num_layers),
            };
            region.imageOffset = VkOffset3D{
                .x = copy.image_offset.x,
                .y = copy.image_offset.y,
                .z = copy.image_offset.z,
            };
            region.imageExtent = VkExtent3D{
                .width = copy.image_extent.width,
                .height = copy.image_extent.height,
                .depth = copy.image_extent.depth,
            };
            if (panvk_magenta_fix) {
                if (region.bufferRowLength == region.imageExtent.width) {
                    region.bufferRowLength = 0;
                }
                if (region.bufferImageHeight == region.imageExtent.height) {
                    region.bufferImageHeight = 0;
                }
            }
            return region;
        }
        size_t buffer_offset;
        VkImageAspectFlags aspect_mask;
        bool panvk_magenta_fix;
    };
    if (aspect_mask == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)) {
        boost::container::small_vector<VkBufferImageCopy, 16> result(copies.size() * 2);
        std::ranges::transform(copies, result.begin(),
                               Maker{buffer_offset, VK_IMAGE_ASPECT_DEPTH_BIT, panvk_magenta_fix});
        std::ranges::transform(copies, result.begin() + copies.size(),
                               Maker{buffer_offset, VK_IMAGE_ASPECT_STENCIL_BIT, panvk_magenta_fix});
        return result;
    } else {
        boost::container::small_vector<VkBufferImageCopy, 16> result(copies.size());
        std::ranges::transform(copies, result.begin(),
                               Maker{buffer_offset, aspect_mask, panvk_magenta_fix});
        return result;
    }
}

[[nodiscard]] VkImageSubresourceRange MakeSubresourceRange(VkImageAspectFlags aspect_mask,
                                                           const SubresourceRange& range) {
    return VkImageSubresourceRange{
        .aspectMask = aspect_mask,
        .baseMipLevel = static_cast<u32>(range.base.level),
        .levelCount = static_cast<u32>(range.extent.levels),
        .baseArrayLayer = static_cast<u32>(range.base.layer),
        .layerCount = static_cast<u32>(range.extent.layers),
    };
}

[[nodiscard]] VkImageSubresourceRange MakeSubresourceRange(const ImageView* image_view) {
    SubresourceRange range = image_view->range;
    if (True(image_view->flags & VideoCommon::ImageViewFlagBits::Slice)) {
        // Slice image views always affect a single layer, but their subresource range corresponds
        // to the slice. Override the value to affect a single layer.
        range.base.layer = 0;
        range.extent.layers = 1;
    }
    return MakeSubresourceRange(ImageAspectMask(image_view->format), range);
}

[[nodiscard]] VkImageSubresourceLayers MakeSubresourceLayers(const ImageView* image_view) {
    return VkImageSubresourceLayers{
        .aspectMask = ImageAspectMask(image_view->format),
        .mipLevel = static_cast<u32>(image_view->range.base.level),
        .baseArrayLayer = static_cast<u32>(image_view->range.base.layer),
        .layerCount = static_cast<u32>(image_view->range.extent.layers),
    };
}

[[nodiscard]] SwizzleSource ConvertGreenRed(SwizzleSource value) {
    switch (value) {
    case SwizzleSource::G:
        return SwizzleSource::R;
    default:
        return value;
    }
}

[[nodiscard]] SwizzleSource SwapBlueRed(SwizzleSource value) {
    switch (value) {
    case SwizzleSource::R:
        return SwizzleSource::B;
    case SwizzleSource::B:
        return SwizzleSource::R;
    default:
        return value;
    }
}

[[nodiscard]] SwizzleSource SwapGreenRed(SwizzleSource value) {
    switch (value) {
    case SwizzleSource::R:
        return SwizzleSource::G;
    case SwizzleSource::G:
        return SwizzleSource::R;
    default:
        return value;
    }
}

[[nodiscard]] SwizzleSource SwapSpecial(SwizzleSource value) {
    switch (value) {
    case SwizzleSource::A:
        return SwizzleSource::R;
    case SwizzleSource::R:
        return SwizzleSource::A;
    case SwizzleSource::G:
        return SwizzleSource::B;
    case SwizzleSource::B:
        return SwizzleSource::G;
    default:
        return value;
    }
}
struct RangedBarrierRange {
    u32 min_mip = (std::numeric_limits<u32>::max)();
    u32 max_mip = (std::numeric_limits<u32>::min)();
    u32 min_layer = (std::numeric_limits<u32>::max)();
    u32 max_layer = (std::numeric_limits<u32>::min)();

    void AddLayers(const VkImageSubresourceLayers& layers) {
        min_mip = (std::min)(min_mip, layers.mipLevel);
        max_mip = (std::max)(max_mip, layers.mipLevel + 1);
        min_layer = (std::min)(min_layer, layers.baseArrayLayer);
        max_layer = (std::max)(max_layer, layers.baseArrayLayer + layers.layerCount);
    }

    VkImageSubresourceRange SubresourceRange(VkImageAspectFlags aspect_mask) const noexcept {
        return VkImageSubresourceRange{
            .aspectMask = aspect_mask,
            .baseMipLevel = min_mip,
            .levelCount = max_mip - min_mip,
            .baseArrayLayer = min_layer,
            .layerCount = max_layer - min_layer,
        };
    }
};
void CopyBufferToImage(vk::CommandBuffer cmdbuf, VkBuffer src_buffer, VkImage image,
                       VkImageAspectFlags aspect_mask, bool is_initialized,
                       std::span<const VkBufferImageCopy> copies) {
    if (copies.empty() || src_buffer == VK_NULL_HANDLE || image == VK_NULL_HANDLE) {
        return;
    }
    static constexpr VkAccessFlags WRITE_ACCESS_FLAGS =
                                           VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                           VK_ACCESS_TRANSFER_WRITE_BIT;
    static constexpr VkAccessFlags READ_ACCESS_FLAGS = VK_ACCESS_SHADER_READ_BIT |
                                                       VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                                                       VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                                       VK_ACCESS_TRANSFER_READ_BIT;

    //  Compute exact mip/layer range being written to
    RangedBarrierRange range;
    for (const auto& region : copies) {
        range.AddLayers(region.imageSubresource);
    }
    const VkImageSubresourceRange subresource_range = range.SubresourceRange(aspect_mask);

    const VkImageMemoryBarrier read_barrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = WRITE_ACCESS_FLAGS | READ_ACCESS_FLAGS,
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout = is_initialized ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = subresource_range,
    };

    const VkImageMemoryBarrier write_barrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = WRITE_ACCESS_FLAGS | READ_ACCESS_FLAGS,
            .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = subresource_range,
    };

    const VkBufferMemoryBarrier buf_barrier{
        .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = WRITE_ACCESS_FLAGS,
        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = src_buffer,
        .offset = 0,
        .size = VK_WHOLE_SIZE,
    };
    cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, 0, nullptr, buf_barrier, read_barrier);
    cmdbuf.CopyBufferToImage(src_buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, copies);
    // TODO: Move this to another API
    cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT,
                           vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER, 0, nullptr, nullptr,
                           write_barrier);
}

[[nodiscard]] VkImageBlit MakeImageBlit(const Region2D& dst_region, const Region2D& src_region,
                                        const VkImageSubresourceLayers& dst_layers,
                                        const VkImageSubresourceLayers& src_layers) {
    return VkImageBlit{
        .srcSubresource = src_layers,
        .srcOffsets =
            {
                {
                    .x = src_region.start.x,
                    .y = src_region.start.y,
                    .z = 0,
                },
                {
                    .x = src_region.end.x,
                    .y = src_region.end.y,
                    .z = 1,
                },
            },
        .dstSubresource = dst_layers,
        .dstOffsets =
            {
                {
                    .x = dst_region.start.x,
                    .y = dst_region.start.y,
                    .z = 0,
                },
                {
                    .x = dst_region.end.x,
                    .y = dst_region.end.y,
                    .z = 1,
                },
            },
    };
}

[[nodiscard]] VkImageResolve MakeImageResolve(const Region2D& dst_region,
                                              const Region2D& src_region,
                                              const VkImageSubresourceLayers& dst_layers,
                                              const VkImageSubresourceLayers& src_layers) {
    return VkImageResolve{
        .srcSubresource = src_layers,
        .srcOffset =
            {
                .x = src_region.start.x,
                .y = src_region.start.y,
                .z = 0,
            },
        .dstSubresource = dst_layers,
        .dstOffset =
            {
                .x = dst_region.start.x,
                .y = dst_region.start.y,
                .z = 0,
            },
        .extent =
            {
                .width = static_cast<u32>(dst_region.end.x - dst_region.start.x),
                .height = static_cast<u32>(dst_region.end.y - dst_region.start.y),
                .depth = 1,
            },
    };
}

void TryTransformSwizzleIfNeeded(PixelFormat format, std::array<SwizzleSource, 4>& swizzle,
                                 bool emulate_bgr565, bool emulate_a4b4g4r4) {
    switch (format) {
    case PixelFormat::A1B5G5R5_UNORM:
        std::ranges::transform(swizzle, swizzle.begin(), SwapBlueRed);
        break;
    case PixelFormat::B5G6R5_UNORM:
        if (emulate_bgr565) {
            std::ranges::transform(swizzle, swizzle.begin(), SwapBlueRed);
        }
        break;
    case PixelFormat::A5B5G5R1_UNORM:
        std::ranges::transform(swizzle, swizzle.begin(), SwapSpecial);
        break;
    case PixelFormat::G4R4_UNORM:
        std::ranges::transform(swizzle, swizzle.begin(), SwapGreenRed);
        break;
    case PixelFormat::A4B4G4R4_UNORM:
        if (emulate_a4b4g4r4) {
            std::ranges::reverse(swizzle);
        }
        break;
    default:
        break;
    }
}



[[nodiscard]] VkFormat Format(Shader::ImageFormat format) {
    switch (format) {
    case Shader::ImageFormat::Typeless:
        break;
    case Shader::ImageFormat::R8_SINT:
        return VK_FORMAT_R8_SINT;
    case Shader::ImageFormat::R8_UINT:
        return VK_FORMAT_R8_UINT;
    case Shader::ImageFormat::R16_UINT:
        return VK_FORMAT_R16_UINT;
    case Shader::ImageFormat::R16_SINT:
        return VK_FORMAT_R16_SINT;
    case Shader::ImageFormat::R32_UINT:
        return VK_FORMAT_R32_UINT;
    case Shader::ImageFormat::R32G32_UINT:
        return VK_FORMAT_R32G32_UINT;
    case Shader::ImageFormat::R32G32B32A32_UINT:
        return VK_FORMAT_R32G32B32A32_UINT;
    }
    LOG_ERROR(Render_Vulkan, "Invalid image format={}", format);
    return VK_FORMAT_R32_UINT;
}

void BlitScale(Scheduler& scheduler, VkImage src_image, VkImage dst_image, const ImageInfo& info,
               VkImageAspectFlags aspect_mask, VkExtent2D scaled_extent,
               bool up_scaling = true) {
    const auto resources = info.resources;
    const VkExtent2D extent{
        .width = info.size.width,
        .height = info.size.height,
    };
    // Depth and integer formats must use NEAREST filter for blits.
    const bool is_color{aspect_mask == VK_IMAGE_ASPECT_COLOR_BIT};
    const bool is_bilinear{is_color && !IsPixelFormatInteger(info.format)};
    const VkFilter vk_filter = is_bilinear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;

    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([dst_image, src_image, extent, scaled_extent, resources, aspect_mask,
                      vk_filter, up_scaling](vk::CommandBuffer cmdbuf) {
        const VkOffset2D src_size{
            .x = static_cast<s32>(up_scaling ? extent.width : scaled_extent.width),
            .y = static_cast<s32>(up_scaling ? extent.height : scaled_extent.height),
        };
        const VkOffset2D dst_size{
            .x = static_cast<s32>(up_scaling ? scaled_extent.width : extent.width),
            .y = static_cast<s32>(up_scaling ? scaled_extent.height : extent.height),
        };
        boost::container::small_vector<VkImageBlit, 4> regions;
        regions.reserve(resources.levels);
        for (s32 level = 0; level < resources.levels; level++) {
            regions.push_back({
                .srcSubresource{
                    .aspectMask = aspect_mask,
                    .mipLevel = static_cast<u32>(level),
                    .baseArrayLayer = 0,
                    .layerCount = static_cast<u32>(resources.layers),
                },
                .srcOffsets{
                    {
                        .x = 0,
                        .y = 0,
                        .z = 0,
                    },
                    {
                        .x = (std::max)(1, src_size.x >> level),
                        .y = (std::max)(1, src_size.y >> level),
                        .z = 1,
                    },
                },
                .dstSubresource{
                    .aspectMask = aspect_mask,
                    .mipLevel = static_cast<u32>(level),
                    .baseArrayLayer = 0,
                    .layerCount = static_cast<u32>(resources.layers),
                },
                .dstOffsets{
                    {
                        .x = 0,
                        .y = 0,
                        .z = 0,
                    },
                    {
                        .x = (std::max)(1, dst_size.x >> level),
                        .y = (std::max)(1, dst_size.y >> level),
                        .z = 1,
                    },
                },
            });
        }
        const VkImageSubresourceRange subresource_range{
            .aspectMask = aspect_mask,
            .baseMipLevel = 0,
            .levelCount = VK_REMAINING_MIP_LEVELS,
            .baseArrayLayer = 0,
            .layerCount = VK_REMAINING_ARRAY_LAYERS,
        };
        const std::array read_barriers{
            VkImageMemoryBarrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = src_image,
                .subresourceRange = subresource_range,
            },
            VkImageMemoryBarrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_TRANSFER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, // Discard contents
                .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = dst_image,
                .subresourceRange = subresource_range,
            },
        };
        const std::array write_barriers{
            VkImageMemoryBarrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = 0,
                .dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = src_image,
                .subresourceRange = subresource_range,
            },
            VkImageMemoryBarrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = dst_image,
                .subresourceRange = subresource_range,
            },
        };
        cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       0, nullptr, nullptr, read_barriers);
        cmdbuf.BlitImage(src_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst_image,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, regions, vk_filter);
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT, vk::PIPELINE_STAGE_GRAPHICS_COMPUTE,
                       0, nullptr, nullptr, write_barriers);
    });
}

struct SparseSubresourceMask {
    bool all_bound{false};
    u32 tiles_x{0};
    u32 tiles_y{0};
    u32 tiles_z{0};
    std::vector<u64> bits;
};

struct SparseImageBindingState {
    std::unordered_map<u64, SparseSubresourceMask> subresources;
    std::unordered_map<u32, bool> bound_tails;
    std::vector<MemoryCommit> commits;
    u64 committed_bytes{0};
};

std::mutex g_sparse_image_mutex;
std::unordered_map<VkImage, SparseImageBindingState> g_sparse_image_states;
std::atomic<u64> g_sparse_committed_bytes{0};

void SubSatSparseCommittedBytes(u64 bytes) noexcept {
    if (bytes == 0) {
        return;
    }
    u64 cur = g_sparse_committed_bytes.load(std::memory_order_relaxed);
    while (cur > 0 &&
           !g_sparse_committed_bytes.compare_exchange_weak(
               cur, cur > bytes ? cur - bytes : 0ULL, std::memory_order_relaxed)) {
    }
}

void ReleaseSparseImageBindings(VkImage vk_image) {
    if (vk_image == VK_NULL_HANDLE) {
        return;
    }
    std::scoped_lock lock{g_sparse_image_mutex};
    if (const auto it = g_sparse_image_states.find(vk_image); it != g_sparse_image_states.end()) {
        SubSatSparseCommittedBytes(it->second.committed_bytes);
        g_sparse_image_states.erase(it);
    }
}

bool TestAndSetSparseTile(SparseSubresourceMask& mask, u32 tx, u32 ty, u32 tz) {
    const size_t total = static_cast<size_t>(mask.tiles_x) * mask.tiles_y * mask.tiles_z;
    const size_t words = (total + 63) / 64;
    if (mask.bits.size() < words) {
        mask.bits.resize(words, 0ULL);
    }
    const size_t idx = (static_cast<size_t>(tz) * mask.tiles_y + ty) * mask.tiles_x + tx;
    const u64 bit = 1ULL << (idx & 63);
    const bool was_set = (mask.bits[idx >> 6] & bit) != 0;
    mask.bits[idx >> 6] |= bit;
    return was_set;
}

bool BindSparseSubresources(TextureCacheRuntime& runtime, VkImage vk_image, const ImageInfo& info,
                            VkImageAspectFlags aspect_mask,
                            std::span<const BufferImageCopy> copies,
                            u64* out_added_bytes = nullptr) {
    if (out_added_bytes) {
        *out_added_bytes = 0;
    }
    if (vk_image == VK_NULL_HANDLE || copies.empty()) {
        return true;
    }
    const Device& device = runtime.device;
    const VkDevice logical = *device.GetLogical();
    const auto& dld = device.GetDispatchLoader();

    static std::mutex s_sparse_proc_mutex;
    static VkDevice s_cached_sparse_device = VK_NULL_HANDLE;
    static PFN_vkGetImageSparseMemoryRequirements s_pfn_get_sparse_reqs = nullptr;
    static PFN_vkQueueBindSparse s_pfn_queue_bind_sparse = nullptr;
    PFN_vkGetImageSparseMemoryRequirements pfn_get_sparse_reqs = nullptr;
    PFN_vkQueueBindSparse pfn_queue_bind_sparse = nullptr;
    {
        std::scoped_lock lk{s_sparse_proc_mutex};
        if (s_cached_sparse_device != logical) {
            s_cached_sparse_device = logical;
            s_pfn_get_sparse_reqs = reinterpret_cast<PFN_vkGetImageSparseMemoryRequirements>(
                dld.vkGetDeviceProcAddr(logical, "vkGetImageSparseMemoryRequirements"));
            s_pfn_queue_bind_sparse = reinterpret_cast<PFN_vkQueueBindSparse>(
                dld.vkGetDeviceProcAddr(logical, "vkQueueBindSparse"));
        }
        pfn_get_sparse_reqs = s_pfn_get_sparse_reqs;
        pfn_queue_bind_sparse = s_pfn_queue_bind_sparse;
    }
    if (!pfn_get_sparse_reqs || !pfn_queue_bind_sparse) {
        return false;
    }

    VkMemoryRequirements mem_reqs{};
    dld.vkGetImageMemoryRequirements(logical, vk_image, &mem_reqs);
    if (mem_reqs.alignment == 0) {
        return false;
    }

    u32 sparse_count = 0;
    pfn_get_sparse_reqs(logical, vk_image, &sparse_count, nullptr);
    if (sparse_count == 0) {
        return false;
    }
    boost::container::small_vector<VkSparseImageMemoryRequirements, 4> sparse_reqs(sparse_count);
    pfn_get_sparse_reqs(logical, vk_image, &sparse_count, sparse_reqs.data());

    const VkSparseImageMemoryRequirements* sparse_req = &sparse_reqs[0];
    for (const auto& req : sparse_reqs) {
        if ((req.formatProperties.aspectMask & aspect_mask) != 0) {
            sparse_req = &req;
            break;
        }
    }

    const u32 gw = (std::max)(1u, sparse_req->formatProperties.imageGranularity.width);
    const u32 gh = (std::max)(1u, sparse_req->formatProperties.imageGranularity.height);
    const u32 gd = (std::max)(1u, sparse_req->formatProperties.imageGranularity.depth);
    const VkImageAspectFlags bind_aspect =
        (sparse_req->formatProperties.aspectMask & aspect_mask) != 0
            ? (sparse_req->formatProperties.aspectMask & aspect_mask)
            : aspect_mask;

    std::vector<VkSparseImageMemoryBind> image_binds;
    std::vector<VkSparseMemoryBind> opaque_binds;
    std::vector<MemoryCommit> new_commits;
    std::vector<u32> pending_tail_keys;
    std::vector<u64> pending_full_sub_keys;
    struct PendingTileBind {
        u64 sub_key;
        u32 tiles_x;
        u32 tiles_y;
        u32 tiles_z;
        u32 tx;
        u32 ty;
        u32 tz;
    };
    std::vector<PendingTileBind> pending_tiles;
    u64 added_bytes = 0;

    auto allocate_commit = [&](u64 bytes) -> MemoryCommit {
        VkMemoryRequirements tile_reqs = mem_reqs;
        tile_reqs.size = bytes;
        return runtime.memory_allocator.Commit(tile_reqs, MemoryUsage::DeviceLocal);
    };

    try {
        std::scoped_lock lock{g_sparse_image_mutex};
        const SparseImageBindingState* existing_state = nullptr;
        if (const auto it = g_sparse_image_states.find(vk_image);
            it != g_sparse_image_states.end()) {
            existing_state = &it->second;
        }
        std::unordered_map<u32, bool> staged_tails;
        std::unordered_map<u64, SparseSubresourceMask> staged_subs;

        for (const auto& copy : copies) {
            const u32 mip = static_cast<u32>(copy.image_subresource.base_level);
            const u32 num_layers = static_cast<u32>((std::max)(copy.image_subresource.num_layers, 1));
            for (u32 layer_off = 0; layer_off < num_layers; ++layer_off) {
                const u32 layer = static_cast<u32>(copy.image_subresource.base_layer) + layer_off;
                if (mip >= sparse_req->imageMipTailFirstLod) {
                    if (sparse_req->imageMipTailSize == 0) {
                        continue;
                    }
                    const bool single_tail =
                        (sparse_req->formatProperties.flags &
                         VK_SPARSE_IMAGE_FORMAT_SINGLE_MIPTAIL_BIT) != 0;
                    const u32 tail_key = single_tail ? 0U : layer;
                    const bool already_bound =
                        staged_tails[tail_key] ||
                        (existing_state != nullptr && existing_state->bound_tails.contains(tail_key) &&
                         existing_state->bound_tails.at(tail_key));
                    if (already_bound) {
                        continue;
                    }
                    MemoryCommit commit = allocate_commit(sparse_req->imageMipTailSize);
                    opaque_binds.push_back(VkSparseMemoryBind{
                        .resourceOffset = sparse_req->imageMipTailOffset +
                                          u64{tail_key} * sparse_req->imageMipTailStride,
                        .size = sparse_req->imageMipTailSize,
                        .memory = commit.Memory(),
                        .memoryOffset = commit.Offset(),
                        .flags = 0,
                    });
                    staged_tails[tail_key] = true;
                    pending_tail_keys.push_back(tail_key);
                    added_bytes += sparse_req->imageMipTailSize;
                    new_commits.push_back(std::move(commit));
                    continue;
                }

                const u32 mip_w = (std::max)(1u, info.size.width >> mip);
                const u32 mip_h = (std::max)(1u, info.size.height >> mip);
                const u32 mip_d = (std::max)(1u, info.size.depth >> mip);
                const u32 ox = (static_cast<u32>((std::max)(0, copy.image_offset.x)) / gw) * gw;
                const u32 oy = (static_cast<u32>((std::max)(0, copy.image_offset.y)) / gh) * gh;
                const u32 oz = (static_cast<u32>((std::max)(0, copy.image_offset.z)) / gd) * gd;
                const u32 end_x = (std::min)(
                    mip_w, static_cast<u32>((std::max)(0, copy.image_offset.x)) + copy.image_extent.width);
                const u32 end_y = (std::min)(
                    mip_h, static_cast<u32>((std::max)(0, copy.image_offset.y)) + copy.image_extent.height);
                const u32 end_z = (std::min)(
                    mip_d, static_cast<u32>((std::max)(0, copy.image_offset.z)) + copy.image_extent.depth);
                if (end_x <= ox || end_y <= oy || end_z <= oz) {
                    continue;
                }
                const u32 ex = (std::min)(mip_w - ox, Common::AlignUp(end_x - ox, gw));
                const u32 ey = (std::min)(mip_h - oy, Common::AlignUp(end_y - oy, gh));
                const u32 ez = (std::min)(mip_d - oz, Common::AlignUp(end_z - oz, gd));

                const u64 sub_key = (u64{layer} << 16) | u64{mip};
                auto [staged_it, staged_new] = staged_subs.try_emplace(sub_key);
                if (staged_new && existing_state != nullptr) {
                    if (const auto sub_it = existing_state->subresources.find(sub_key);
                        sub_it != existing_state->subresources.end()) {
                        staged_it->second = sub_it->second;
                    }
                }
                SparseSubresourceMask& mask = staged_it->second;
                if (mask.all_bound) {
                    continue;
                }
                if (ox == 0 && oy == 0 && oz == 0 && ex == mip_w && ey == mip_h && ez == mip_d &&
                    mask.bits.empty()) {
                    const u64 tiles_x = Common::DivCeil(ex, gw);
                    const u64 tiles_y = Common::DivCeil(ey, gh);
                    const u64 tiles_z = Common::DivCeil(ez, gd);
                    const u64 bind_bytes = tiles_x * tiles_y * tiles_z * mem_reqs.alignment;
                    MemoryCommit commit = allocate_commit(bind_bytes);
                    image_binds.push_back(VkSparseImageMemoryBind{
                        .subresource{
                            .aspectMask = bind_aspect,
                            .mipLevel = mip,
                            .arrayLayer = layer,
                        },
                        .offset{0, 0, 0},
                        .extent{ex, ey, ez},
                        .memory = commit.Memory(),
                        .memoryOffset = commit.Offset(),
                        .flags = 0,
                    });
                    mask.all_bound = true;
                    pending_full_sub_keys.push_back(sub_key);
                    added_bytes += bind_bytes;
                    new_commits.push_back(std::move(commit));
                    continue;
                }

                mask.tiles_x = Common::DivCeil(mip_w, gw);
                mask.tiles_y = Common::DivCeil(mip_h, gh);
                mask.tiles_z = Common::DivCeil(mip_d, gd);
                const u32 tx0 = ox / gw;
                const u32 ty0 = oy / gh;
                const u32 tz0 = oz / gd;
                const u32 tx1 = (std::min)(mask.tiles_x, tx0 + Common::DivCeil(ex, gw));
                const u32 ty1 = (std::min)(mask.tiles_y, ty0 + Common::DivCeil(ey, gh));
                const u32 tz1 = (std::min)(mask.tiles_z, tz0 + Common::DivCeil(ez, gd));
                for (u32 tz = tz0; tz < tz1; ++tz) {
                    for (u32 ty = ty0; ty < ty1; ++ty) {
                        for (u32 tx = tx0; tx < tx1; ++tx) {
                            if (TestAndSetSparseTile(mask, tx, ty, tz)) {
                                continue;
                            }
                            const u32 bx = tx * gw;
                            const u32 by = ty * gh;
                            const u32 bz = tz * gd;
                            const u32 bex = (std::min)(gw, mip_w - bx);
                            const u32 bey = (std::min)(gh, mip_h - by);
                            const u32 bez = (std::min)(gd, mip_d - bz);
                            MemoryCommit commit = allocate_commit(mem_reqs.alignment);
                            image_binds.push_back(VkSparseImageMemoryBind{
                                .subresource{
                                    .aspectMask = bind_aspect,
                                    .mipLevel = mip,
                                    .arrayLayer = layer,
                                },
                                .offset{static_cast<s32>(bx), static_cast<s32>(by),
                                        static_cast<s32>(bz)},
                                .extent{bex, bey, bez},
                                .memory = commit.Memory(),
                                .memoryOffset = commit.Offset(),
                                .flags = 0,
                            });
                            pending_tiles.push_back({sub_key, mask.tiles_x, mask.tiles_y,
                                                     mask.tiles_z, tx, ty, tz});
                            added_bytes += mem_reqs.alignment;
                            new_commits.push_back(std::move(commit));
                        }
                    }
                }
            }
        }
    } catch (const vk::Exception& e) {
        LOG_WARNING(Render_Vulkan, "Sparse tile commit failed ({}x{}x{}): {}", info.size.width,
                    info.size.height, info.resources.layers, e.what());
        Common::Log::WriteGameDiag(
            "TEX.SPARSE_BIND",
            fmt::format("fail {}x{}x{} fmt={} err={}", info.size.width, info.size.height,
                        info.resources.layers, static_cast<u32>(info.format), e.what()));
        return false;
    }

    if (image_binds.empty() && opaque_binds.empty()) {
        return true;
    }

    // Drain active GPU work before altering physical page bindings on graphics_queue.
    runtime.scheduler.Finish();

    const VkSparseImageOpaqueMemoryBindInfo opaque_info{
        .image = vk_image,
        .bindCount = static_cast<u32>(opaque_binds.size()),
        .pBinds = opaque_binds.data(),
    };
    const VkSparseImageMemoryBindInfo image_info{
        .image = vk_image,
        .bindCount = static_cast<u32>(image_binds.size()),
        .pBinds = image_binds.data(),
    };
    const VkBindSparseInfo bind_info{
        .sType = VK_STRUCTURE_TYPE_BIND_SPARSE_INFO,
        .pNext = nullptr,
        .waitSemaphoreCount = 0,
        .pWaitSemaphores = nullptr,
        .bufferBindCount = 0,
        .pBufferBinds = nullptr,
        .imageOpaqueBindCount = opaque_binds.empty() ? 0U : 1U,
        .pImageOpaqueBinds = opaque_binds.empty() ? nullptr : &opaque_info,
        .imageBindCount = image_binds.empty() ? 0U : 1U,
        .pImageBinds = image_binds.empty() ? nullptr : &image_info,
        .signalSemaphoreCount = 0,
        .pSignalSemaphores = nullptr,
    };
    VkQueue graphics_queue = VK_NULL_HANDLE;
    dld.vkGetDeviceQueue(logical, device.GetGraphicsFamily(), 0, &graphics_queue);
    if (graphics_queue == VK_NULL_HANDLE) {
        return false;
    }
    const VkFenceCreateInfo fence_ci{
        .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
    };
    vk::Fence fence = device.GetLogical().CreateFence(fence_ci);
    VkResult bind_result = VK_ERROR_UNKNOWN;
    {
        std::scoped_lock lock{runtime.scheduler.submit_mutex};
        bind_result = pfn_queue_bind_sparse(graphics_queue, 1, &bind_info, *fence);
    }
    if (bind_result != VK_SUCCESS) {
        LOG_WARNING(Render_Vulkan, "vkQueueBindSparse failed ({}) for sparse image",
                    static_cast<s32>(bind_result));
        return false;
    }
    fence.Wait();

    {
        std::scoped_lock lock{g_sparse_image_mutex};
        SparseImageBindingState& state = g_sparse_image_states[vk_image];
        for (const u32 tail_key : pending_tail_keys) {
            state.bound_tails[tail_key] = true;
        }
        for (const u64 sub_key : pending_full_sub_keys) {
            state.subresources[sub_key].all_bound = true;
        }
        for (const auto& t : pending_tiles) {
            SparseSubresourceMask& mask = state.subresources[t.sub_key];
            mask.tiles_x = t.tiles_x;
            mask.tiles_y = t.tiles_y;
            mask.tiles_z = t.tiles_z;
            TestAndSetSparseTile(mask, t.tx, t.ty, t.tz);
        }
        state.committed_bytes += added_bytes;
        for (auto& c : new_commits) {
            state.commits.push_back(std::move(c));
        }
    }
    if (added_bytes > 0) {
        g_sparse_committed_bytes.fetch_add(added_bytes, std::memory_order_relaxed);
    }
    if (out_added_bytes) {
        *out_added_bytes = added_bytes;
    }
    return true;
}
} // Anonymous namespace

u64 TextureCacheRuntime::SparseCommittedMemoryBytes() const noexcept {
    return g_sparse_committed_bytes.load(std::memory_order_relaxed);
}

void TextureCacheRuntime::RecoverFromSparseOom() {
    scheduler.Finish();
    staging_buffer_pool.PurgeAllUnusedBuffers();
    for (auto& entry : deferred_scaled_images) {
        entry.fb.reset();
        entry.view.reset();
        entry.image.reset();
    }
    deferred_scaled_images.clear();
    ClearResolveShadows();
    if (sparse_oom_gc_callback) {
        sparse_oom_gc_callback();
    }
}

TextureCacheRuntime::TextureCacheRuntime(const Device& device_, Scheduler& scheduler_,
                                         MemoryAllocator& memory_allocator_,
                                         StagingBufferPool& staging_buffer_pool_,
                                         BlitImageHelper& blit_image_helper_,
                                         RenderPassCache& render_pass_cache_,
                                         DescriptorPool& descriptor_pool_,
                                         ComputePassDescriptorQueue& compute_pass_descriptor_queue_)
    : device{device_}, scheduler{scheduler_}, memory_allocator{memory_allocator_},
      staging_buffer_pool{staging_buffer_pool_}, blit_image_helper{blit_image_helper_},
      render_pass_cache{render_pass_cache_}, descriptor_pool{descriptor_pool_},
      compute_pass_descriptor_queue{compute_pass_descriptor_queue_},
      resolution{Settings::values.resolution_info} {
    VideoCommon::SetHardwareEtc2BcnTranscodeEnabled(device.UseEtc2BcnTranscode());
    const auto astc_mode = Settings::values.accelerate_astc.GetValue();
    if (astc_mode == Settings::AstcDecodeMode::Gpu || astc_mode == Settings::AstcDecodeMode::Hybrid) {
        astc_decoder_pass.emplace(device, scheduler, descriptor_pool, staging_buffer_pool,
                                  compute_pass_descriptor_queue, memory_allocator);
    }
    if (Settings::values.gpu_unswizzle_enabled.GetValue()) {
        bl3d_unswizzle_pass.emplace(device, scheduler, descriptor_pool,
                                    staging_buffer_pool, compute_pass_descriptor_queue);
    }
    if (!device.IsKhrImageFormatListSupported()) {
        return;
    }
    const bool native_bgr = HasNativeBgr();
    for (size_t index_a = 0; index_a < VideoCore::Surface::MaxPixelFormat; index_a++) {
        const auto image_format = static_cast<PixelFormat>(index_a);
        if (IsPixelFormatASTC(image_format) && !device.IsOptimalAstcSupported()) {
            view_formats[index_a].push_back(VK_FORMAT_A8B8G8R8_UNORM_PACK32);
        }
        for (size_t index_b = 0; index_b < VideoCore::Surface::MaxPixelFormat; index_b++) {
            const auto view_format = static_cast<PixelFormat>(index_b);
            if (VideoCore::Surface::IsViewCompatible(image_format, view_format, false, native_bgr)) {
                const auto view_info =
                    MaxwellToVK::SurfaceFormat(device, FormatType::Optimal, true, view_format);
                if (std::ranges::find(view_formats[index_a], view_info.format) ==
                    view_formats[index_a].end()) {
                    view_formats[index_a].push_back(view_info.format);
                }
            }
        }
    }
}

TextureCacheRuntime::~TextureCacheRuntime() {
    VideoCommon::SetHardwareEtc2BcnTranscodeEnabled(false);
    EraseTempBufferState(this);
    void(device.GetLogical().WaitIdle());
    for (auto& entry : deferred_scaled_images) {
        entry.fb.reset();
        entry.view.reset();
        entry.image.reset();
    }
    deferred_scaled_images.clear();
    for (auto& entry : deferred_resolve_shadows) {
        entry.view.reset();
        entry.image.reset();
    }
    deferred_resolve_shadows.clear();
    resolve_shadows.clear();
}

void TextureCacheRuntime::BeginAsyncDownloadBatch() {
    async_download_batch_active = true;
    async_download_batch_images.clear();
}

void TextureCacheRuntime::EndAsyncDownloadBatch() {
    if (!async_download_batch_active) {
        return;
    }
    const auto batch_start = std::chrono::steady_clock::now();
    async_download_batch_active = false;
    if (async_download_batch_images.empty()) {
        return;
    }
    auto images = std::move(async_download_batch_images);
    async_download_batch_images.clear();
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([images = std::move(images)](vk::CommandBuffer cmdbuf) {
        const VkMemoryBarrier memory_write_barrier{
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
        };
        boost::container::small_vector<VkImageMemoryBarrier, 16> img_barriers;
        img_barriers.reserve(images.size());
        for (const auto& item : images) {
            img_barriers.push_back(VkImageMemoryBarrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = 0,
                .dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = item.image,
                .subresourceRange{
                    .aspectMask = item.aspect_mask,
                    .baseMipLevel = 0,
                    .levelCount = VK_REMAINING_MIP_LEVELS,
                    .baseArrayLayer = 0,
                    .layerCount = VK_REMAINING_ARRAY_LAYERS,
                },
            });
        }
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT, vk::PIPELINE_STAGE_GRAPHICS_COMPUTE,
                               0, vk::Span(&memory_write_barrier, 1), {},
                               vk::Span(img_barriers.data(), img_barriers.size()));
    });
    const auto elapsed_us = static_cast<u64>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - batch_start)
            .count());
    Core::PerfBottleneck::Instance().AddReadbackUs(elapsed_us);
}

void TextureCacheRuntime::DeferScaledImage(vk::Image&& image, std::unique_ptr<ImageView>&& view,
                                           std::optional<Framebuffer>&& fb) {
    if (!image && !view && !fb.has_value()) {
        return;
    }
    std::unique_ptr<Framebuffer> fb_ptr;
    if (fb.has_value()) {
        fb_ptr = std::make_unique<Framebuffer>(std::move(*fb));
        fb.reset();
    }
    deferred_scaled_images.push_back(DeferredScaledImage{
        .tick = scheduler.CurrentTick(),
        .image = std::move(image),
        .view = std::move(view),
        .fb = std::move(fb_ptr),
    });
}

void TextureCacheRuntime::Finish() {
    scheduler.Finish();
}

StagingBufferRef TextureCacheRuntime::UploadStagingBuffer(size_t size, bool deferred) {
    return staging_buffer_pool.Request(size, MemoryUsage::Upload, deferred);
}

StagingBufferRef TextureCacheRuntime::DownloadStagingBuffer(size_t size, bool deferred) {
    return staging_buffer_pool.Request(size, MemoryUsage::Download, deferred);
}

void TextureCacheRuntime::FreeDeferredStagingBuffer(StagingBufferRef& ref) {
    staging_buffer_pool.FreeDeferred(ref);
}

bool TextureCacheRuntime::ShouldReinterpret(Image& dst, Image& src) {
    if (dst.info.format == PixelFormat::D32_FLOAT_S8_UINT ||
        src.info.format == PixelFormat::D32_FLOAT_S8_UINT) {
        return true;
    }

    const bool single_sample = dst.info.num_samples == 1 && src.info.num_samples == 1;
    const auto is_d24s8 = [](PixelFormat fmt) {
        return fmt == PixelFormat::S8_UINT_D24_UNORM || fmt == PixelFormat::D24_UNORM_S8_UINT;
    };
    const auto is_abgr8_color = [](PixelFormat dst_fmt, PixelFormat src_fmt) {
        if (src_fmt == PixelFormat::A8B8G8R8_UNORM || src_fmt == PixelFormat::B8G8R8A8_UNORM) {
            return true;
        }
        return dst_fmt == PixelFormat::D24_UNORM_S8_UINT &&
               (src_fmt == PixelFormat::A8B8G8R8_SRGB || src_fmt == PixelFormat::B8G8R8A8_SRGB);
    };

    if (VideoCore::Surface::GetFormatType(dst.info.format) ==
            VideoCore::Surface::SurfaceType::DepthStencil &&
        !device.IsExtShaderStencilExportSupported()) {
        // ConvertABGR8ToD24S8 implements a core Vulkan 1.0 depth + stencil bit-plane path when
        // VK_EXT_shader_stencil_export is unavailable, avoiding invalid combined-aspect buffer copies.
        if (single_sample && is_d24s8(dst.info.format) &&
            is_abgr8_color(dst.info.format, src.info.format)) {
            return false;
        }
        return true;
    }

    if (VideoCore::Surface::GetFormatType(src.info.format) ==
            VideoCore::Surface::SurfaceType::DepthStencil &&
        !device.IsExtShaderStencilExportSupported()) {
        // ConvertD24S8ToABGR8 / ConvertS8D24ToABGR8 write to a color target and do not require
        // VK_EXT_shader_stencil_export.
        if (single_sample && is_d24s8(src.info.format) &&
            VideoCore::Surface::GetFormatType(dst.info.format) ==
                VideoCore::Surface::SurfaceType::ColorTexture &&
            BytesPerBlock(dst.info.format) == 4) {
            return false;
        }
        return true;
    }

    return false;
}

VkBuffer TextureCacheRuntime::GetTemporaryBuffer(size_t needed_size) {
    if (needed_size == 0) {
        needed_size = 1;
    }
    const auto level = (8 * sizeof(size_t)) - std::countl_zero(needed_size - 1ULL);
    if (buffers[level]) {
        NoteTempBufferUsed(this, level, scheduler.CurrentTick());
        return *buffers[level];
    }
    const auto new_size = Common::NextPow2(needed_size);
    static constexpr VkBufferUsageFlags flags =
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
        VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT;
    const VkBufferCreateInfo temp_ci{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .pNext = nullptr, .flags = 0,
        .size = new_size, .usage = flags, .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0, .pQueueFamilyIndices = nullptr,
    };
    buffers[level] = memory_allocator.CreateBuffer(temp_ci, MemoryUsage::DeviceLocal);
    NoteTempBufferUsed(this, level, scheduler.CurrentTick());
    return *buffers[level];
}

void TextureCacheRuntime::DeferResolveShadow(ResolveShadow& shadow) {
    if (shadow.image || shadow.view) {
        deferred_resolve_shadows.push_back(DeferredShadow{
            .tick = scheduler.CurrentTick(),
            .view = std::move(shadow.view),
            .image = std::move(shadow.image),
        });
    }
}

VkImageView TextureCacheRuntime::GetOrCreateResolveShadow(VkImage msaa_image, VkFormat format,
                                                          VkExtent2D extent, u32 layers) {
    ResolveShadow& shadow = resolve_shadows[msaa_image];
    if (shadow.image && shadow.format == format && shadow.extent.width == extent.width &&
        shadow.extent.height == extent.height && shadow.layers == layers) {
        shadow.up_to_date = true;
        return *shadow.view;
    }
    DeferResolveShadow(shadow);
    shadow.image = memory_allocator.CreateImage(VkImageCreateInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = nullptr, .flags = 0,
        .imageType = VK_IMAGE_TYPE_2D, .format = format, .extent = {extent.width, extent.height, 1},
        .mipLevels = 1, .arrayLayers = layers, .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                 VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    });
    shadow.view = device.GetLogical().CreateImageView(VkImageViewCreateInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .pNext = nullptr, .flags = 0,
        .image = *shadow.image,
        .viewType = layers > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D,
        .format = format, .components{},
        .subresourceRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers},
    });
    shadow.format = format;
    shadow.extent = extent;
    shadow.layers = layers;
    shadow.up_to_date = true;
    return *shadow.view;
}

const TextureCacheRuntime::ResolveShadow* TextureCacheRuntime::GetValidResolveShadow(
    VkImage msaa_image) const {
    const auto it = resolve_shadows.find(msaa_image);
    if (it == resolve_shadows.end() || !it->second.up_to_date || !it->second.image) {
        return nullptr;
    }
    return &it->second;
}

void TextureCacheRuntime::InvalidateResolveShadow(VkImage msaa_image) {
    const auto it = resolve_shadows.find(msaa_image);
    if (it != resolve_shadows.end()) {
        it->second.up_to_date = false;
    }
}

void TextureCacheRuntime::EraseResolveShadow(VkImage msaa_image) {
    const auto it = resolve_shadows.find(msaa_image);
    if (it != resolve_shadows.end()) {
        DeferResolveShadow(it->second);
        resolve_shadows.erase(it);
    }
}

void TextureCacheRuntime::BarrierFeedbackLoop() {
    // Keep the active VkRenderPass open using an in-pass BY_REGION self-dependency barrier
    // whenever VK_EXT_attachment_feedback_loop_layout is supported (eliminates ~65 tile-store
    // render-pass splits/frame in G-buffer decal games like TotK on both Android & Desktop).
    if (scheduler.IsRenderPassActive() && device.UseInPassFeedbackLoopBarrier()) {
        scheduler.Record([](vk::CommandBuffer cmdbuf) {
            static constexpr VkMemoryBarrier INPASS_FEEDBACK_BARRIER{
                .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
            };
            cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                       VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                       VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                   VK_DEPENDENCY_BY_REGION_BIT |
                                       VK_DEPENDENCY_FEEDBACK_LOOP_BIT_EXT,
                                   INPASS_FEEDBACK_BARRIER);
        });
        return;
    }
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([](vk::CommandBuffer cmdbuf) {
        static constexpr VkMemoryBarrier FEEDBACK_BARRIER{
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                             VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_INPUT_ATTACHMENT_READ_BIT,
        };
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                   VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                               VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                               0, FEEDBACK_BARRIER);
    });
}

void TextureCacheRuntime::ReinterpretImage(Image& dst, Image& src,
                                           std::span<const VideoCommon::ImageCopy> copies) {
    if (copies.empty() || dst.Handle() == VK_NULL_HANDLE || src.Handle() == VK_NULL_HANDLE ||
        dst.info.type == ImageType::Buffer || src.info.type == ImageType::Buffer) {
        return;
    }
    if ((src.AspectMask() & (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)) != 0) {
        render_pass_cache.NotifyDepthImageRead(src.Handle());
    }
    if (dst.info.num_samples > 1 || src.info.num_samples > 1) {
        static std::atomic<bool> logged_msaa_reinterpret{false};
        if (!logged_msaa_reinterpret.exchange(true, std::memory_order_relaxed)) {
            LOG_WARNING(Render_Vulkan,
                        "ReinterpretImage skipped for multisampled images (src={}x, dst={}x)",
                        src.info.num_samples, dst.info.num_samples);
        }
        return;
    }
    if (ENABLE_MSAA_RESOLVE_CONSUME) {
        InvalidateResolveShadow(dst.Handle());
    }
    const VkImageAspectFlags src_aspect_mask = src.AspectMask();
    const VkImageAspectFlags dst_aspect_mask = dst.AspectMask();

    const auto aspect_element_bytes = [](PixelFormat format, VkImageAspectFlags aspect) -> u32 {
        if (aspect == VK_IMAGE_ASPECT_STENCIL_BIT) {
            return 1U;
        }
        if (aspect == VK_IMAGE_ASPECT_DEPTH_BIT) {
            switch (format) {
            case PixelFormat::D16_UNORM:
                return 2U;
            case PixelFormat::D32_FLOAT:
            case PixelFormat::X8_D24_UNORM:
            case PixelFormat::D24_UNORM_S8_UINT:
            case PixelFormat::S8_UINT_D24_UNORM:
            case PixelFormat::D32_FLOAT_S8_UINT:
                return 4U;
            default:
                return BytesPerBlock(format);
            }
        }
        return BytesPerBlock(format);
    };

    struct AspectPair {
        VkImageAspectFlags src;
        VkImageAspectFlags dst;
    };
    boost::container::small_vector<AspectPair, 2> aspect_pairs;
    constexpr VkImageAspectFlags DEPTH_STENCIL_MASK =
        VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    if (src_aspect_mask == DEPTH_STENCIL_MASK && dst_aspect_mask == DEPTH_STENCIL_MASK) {
        aspect_pairs.push_back({VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_ASPECT_DEPTH_BIT});
        aspect_pairs.push_back({VK_IMAGE_ASPECT_STENCIL_BIT, VK_IMAGE_ASPECT_STENCIL_BIT});
    } else if (src_aspect_mask == DEPTH_STENCIL_MASK) {
        if (dst_aspect_mask == VK_IMAGE_ASPECT_DEPTH_BIT) {
            aspect_pairs.push_back({VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_ASPECT_DEPTH_BIT});
        } else if (dst_aspect_mask == VK_IMAGE_ASPECT_STENCIL_BIT) {
            aspect_pairs.push_back({VK_IMAGE_ASPECT_STENCIL_BIT, VK_IMAGE_ASPECT_STENCIL_BIT});
        } else if (BytesPerBlock(dst.info.format) == 1) {
            aspect_pairs.push_back({VK_IMAGE_ASPECT_STENCIL_BIT, dst_aspect_mask});
        } else {
            aspect_pairs.push_back({VK_IMAGE_ASPECT_DEPTH_BIT, dst_aspect_mask});
        }
    } else if (dst_aspect_mask == DEPTH_STENCIL_MASK) {
        if (src_aspect_mask == VK_IMAGE_ASPECT_DEPTH_BIT) {
            aspect_pairs.push_back({VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_ASPECT_DEPTH_BIT});
        } else if (src_aspect_mask == VK_IMAGE_ASPECT_STENCIL_BIT) {
            aspect_pairs.push_back({VK_IMAGE_ASPECT_STENCIL_BIT, VK_IMAGE_ASPECT_STENCIL_BIT});
        } else if (BytesPerBlock(src.info.format) == 1) {
            aspect_pairs.push_back({src_aspect_mask, VK_IMAGE_ASPECT_STENCIL_BIT});
        } else {
            aspect_pairs.push_back({src_aspect_mask, VK_IMAGE_ASPECT_DEPTH_BIT});
        }
    } else {
        aspect_pairs.push_back({src_aspect_mask, dst_aspect_mask});
    }

    const auto normalize_and_clamp = [](VkBufferImageCopy& region, const ImageInfo& info) -> bool {
        if (region.imageSubresource.mipLevel >= static_cast<u32>((std::max)(1, info.resources.levels))) {
            return false;
        }
        const u32 level = region.imageSubresource.mipLevel;
        const u32 mip_w = (std::max)(1U, info.size.width >> level);
        const u32 mip_h = (std::max)(1U, info.size.height >> level);
        const u32 mip_d =
            info.type == ImageType::e3D ? (std::max)(1U, info.size.depth >> level) : 1U;
        if (info.type == ImageType::e1D) {
            region.imageOffset.y = 0;
            region.imageOffset.z = 0;
            region.imageExtent.height = 1;
            region.imageExtent.depth = 1;
        } else if (info.type == ImageType::e2D || info.type == ImageType::Linear) {
            if (region.imageSubresource.layerCount <= 1 && region.imageExtent.depth > 1) {
                region.imageSubresource.layerCount = region.imageExtent.depth;
            }
            region.imageOffset.z = 0;
            region.imageExtent.depth = 1;
        } else if (info.type == ImageType::e3D) {
            if (region.imageExtent.depth <= 1 && region.imageSubresource.layerCount > 1) {
                region.imageExtent.depth = region.imageSubresource.layerCount;
            }
            region.imageSubresource.baseArrayLayer = 0;
            region.imageSubresource.layerCount = 1;
        }
        if (region.imageOffset.x < 0 || region.imageOffset.y < 0 || region.imageOffset.z < 0) {
            return false;
        }
        const u32 ox = static_cast<u32>(region.imageOffset.x);
        const u32 oy = static_cast<u32>(region.imageOffset.y);
        const u32 oz = static_cast<u32>(region.imageOffset.z);
        if (ox >= mip_w || oy >= mip_h || oz >= mip_d) {
            return false;
        }
        region.imageExtent.width = (std::min)(region.imageExtent.width, mip_w - ox);
        region.imageExtent.height = (std::min)(region.imageExtent.height, mip_h - oy);
        region.imageExtent.depth = (std::min)(region.imageExtent.depth, mip_d - oz);
        const u32 total_layers = static_cast<u32>((std::max)(1, info.resources.layers));
        if (region.imageSubresource.baseArrayLayer >= total_layers) {
            return false;
        }
        region.imageSubresource.layerCount = (std::min)(
            region.imageSubresource.layerCount, total_layers - region.imageSubresource.baseArrayLayer);
        return region.imageExtent.width > 0 && region.imageExtent.height > 0 &&
               region.imageExtent.depth > 0 && region.imageSubresource.layerCount > 0;
    };

    const u32 src_block_w = (std::max)(1U, DefaultBlockWidth(src.info.format));
    const u32 src_block_h = (std::max)(1U, DefaultBlockHeight(src.info.format));
    const u32 dst_block_w = (std::max)(1U, DefaultBlockWidth(dst.info.format));
    const u32 dst_block_h = (std::max)(1U, DefaultBlockHeight(dst.info.format));

    boost::container::small_vector<VkBufferImageCopy, 16> vk_in_copies;
    boost::container::small_vector<VkBufferImageCopy, 16> vk_out_copies;
    vk_in_copies.reserve(copies.size() * aspect_pairs.size());
    vk_out_copies.reserve(copies.size() * aspect_pairs.size());
    size_t buffer_offset = 0;
    size_t total_size = 0;
    for (const AspectPair& pair : aspect_pairs) {
        const u32 src_elem_bytes = aspect_element_bytes(src.info.format, pair.src);
        const u32 dst_elem_bytes = aspect_element_bytes(dst.info.format, pair.dst);
        const u32 bpp_in = src_elem_bytes / src_block_w;
        const u32 bpp_out = dst_elem_bytes / dst_block_w;
        if (bpp_in == 0 || bpp_out == 0) {
            continue;
        }
        for (const auto& copy : copies) {
            auto src_copy = copy;
            src_copy.src_offset.x = (bpp_out * copy.src_offset.x) / bpp_in;
            src_copy.extent.width = (bpp_out * copy.extent.width) / bpp_in;
            if (copy.extent.width == 0 || copy.extent.height == 0 || copy.extent.depth == 0 ||
                src_copy.extent.width == 0) {
                continue;
            }
            VkBufferImageCopy in_copy = MakeBufferImageCopy(src_copy, true, pair.src);
            VkBufferImageCopy out_copy = MakeBufferImageCopy(copy, false, pair.dst);
            if (!normalize_and_clamp(in_copy, src.info) ||
                !normalize_and_clamp(out_copy, dst.info)) {
                continue;
            }
            const u32 src_slices = in_copy.imageExtent.depth * in_copy.imageSubresource.layerCount;
            const u32 dst_slices =
                out_copy.imageExtent.depth * out_copy.imageSubresource.layerCount;
            const u32 common_slices = (std::min)(src_slices, dst_slices);
            if (common_slices == 0) {
                continue;
            }
            if (src.info.type == ImageType::e3D) {
                in_copy.imageExtent.depth = common_slices;
            } else {
                in_copy.imageSubresource.layerCount = common_slices;
            }
            if (dst.info.type == ImageType::e3D) {
                out_copy.imageExtent.depth = common_slices;
            } else {
                out_copy.imageSubresource.layerCount = common_slices;
            }
            in_copy.bufferOffset = buffer_offset;
            out_copy.bufferOffset = buffer_offset;
            const size_t in_blocks_x = (in_copy.imageExtent.width + src_block_w - 1U) / src_block_w;
            const size_t in_blocks_y =
                (in_copy.imageExtent.height + src_block_h - 1U) / src_block_h;
            const size_t out_blocks_x =
                (out_copy.imageExtent.width + dst_block_w - 1U) / dst_block_w;
            const size_t out_blocks_y =
                (out_copy.imageExtent.height + dst_block_h - 1U) / dst_block_h;
            const size_t in_bytes = in_blocks_x * in_blocks_y * in_copy.imageExtent.depth *
                                    in_copy.imageSubresource.layerCount * src_elem_bytes;
            const size_t out_bytes = out_blocks_x * out_blocks_y * out_copy.imageExtent.depth *
                                     out_copy.imageSubresource.layerCount * dst_elem_bytes;
            const size_t region_bytes = (std::max)(in_bytes, out_bytes);
            if (region_bytes == 0) {
                continue;
            }
            // Keep each queued sub-copy 16-byte aligned and non-overlapping inside the scratch buffer.
            const size_t aligned_region = (region_bytes + 15ULL) & ~15ULL;
            buffer_offset += aligned_region;
            total_size += aligned_region;
            vk_in_copies.push_back(in_copy);
            vk_out_copies.push_back(out_copy);
        }
    }
    if (vk_in_copies.empty() || total_size == 0) {
        return;
    }
    const VkBuffer copy_buffer = GetTemporaryBuffer(total_size);
    const VkImage dst_image = dst.Handle();
    const VkImage src_image = src.Handle();
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([dst_image, src_image, copy_buffer, src_aspect_mask, dst_aspect_mask,
                      vk_in_copies, vk_out_copies](vk::CommandBuffer cmdbuf) {
        RangedBarrierRange dst_range;
        RangedBarrierRange src_range;
        for (const VkBufferImageCopy& copy : vk_in_copies) {
            src_range.AddLayers(copy.imageSubresource);
        }
        for (const VkBufferImageCopy& copy : vk_out_copies) {
            dst_range.AddLayers(copy.imageSubresource);
        }
        static constexpr VkMemoryBarrier READ_BARRIER{
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
        };
        static constexpr VkMemoryBarrier WRITE_BARRIER{
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
        };
        const std::array pre_barriers{
            VkImageMemoryBarrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_TRANSFER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = src_image,
                .subresourceRange = src_range.SubresourceRange(src_aspect_mask),
            },
        };
        const std::array middle_in_barrier{
            VkImageMemoryBarrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = 0,
                .dstAccessMask = 0,
                .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = src_image,
                .subresourceRange = src_range.SubresourceRange(src_aspect_mask),
            },
        };
        const std::array middle_out_barrier{
            VkImageMemoryBarrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_TRANSFER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = dst_image,
                .subresourceRange = dst_range.SubresourceRange(dst_aspect_mask),
            },
        };
        const std::array post_barriers{
            VkImageMemoryBarrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                                 VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = dst_image,
                .subresourceRange = dst_range.SubresourceRange(dst_aspect_mask),
            },
        };
        cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       0, {}, {}, pre_barriers);

        cmdbuf.CopyImageToBuffer(src_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, copy_buffer,
                                 vk_in_copies);
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT, vk::PIPELINE_STAGE_GRAPHICS_COMPUTE,
                       0, WRITE_BARRIER, nullptr, middle_in_barrier);

        cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       0, READ_BARRIER, {}, middle_out_barrier);
        cmdbuf.CopyBufferToImage(copy_buffer, dst_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                 vk_out_copies);
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT, vk::PIPELINE_STAGE_GRAPHICS_COMPUTE,
                       0, {}, {}, post_barriers);
    });
}

bool TextureCacheRuntime::TemporalUpscale(Framebuffer* dst_framebuffer, ImageView& dst,
                                          ImageView& input_color, ImageView& motion_vectors,
                                          std::array<f32, 2> jitter,
                                          std::array<f32, 2> motion_scale, bool use_history) {
    if (dst.Samples() != VK_SAMPLE_COUNT_1_BIT ||
        ImageAspectMask(dst.format) != VK_IMAGE_ASPECT_COLOR_BIT) {
        return false;
    }
    const VkFormat format =
        MaxwellToVK::SurfaceFormat(device, FormatType::Optimal, false, dst.format).format;
    const VkExtent2D extent = dst_framebuffer->RenderArea();
    const VkImage output = dst.ImageHandle();
    bool reset = false;
    TemporalHistory* active_history = nullptr;
    if (use_history) {
        ++temporal_history_frame;
        for (auto& entry : temporal_histories) {
            if (entry.image && entry.format == format &&
                entry.extent.width == extent.width && entry.extent.height == extent.height) {
                active_history = &entry;
                entry.last_used_frame = temporal_history_frame;
                break;
            }
        }
        if (active_history == nullptr) {
            constexpr size_t MaxTemporalHistories = 4;
            if (temporal_histories.size() >= MaxTemporalHistories) {
                size_t lru_idx = 0;
                for (size_t i = 1; i < temporal_histories.size(); ++i) {
                    if (temporal_histories[i].last_used_frame <
                        temporal_histories[lru_idx].last_used_frame) {
                        lru_idx = i;
                    }
                }
                active_history = &temporal_histories[lru_idx];
                if (active_history->last_used_tick != 0) {
                    scheduler.Wait(active_history->last_used_tick);
                }
            } else {
                temporal_histories.emplace_back();
                active_history = &temporal_histories.back();
            }
            active_history->image = memory_allocator.CreateImage(VkImageCreateInfo{
                .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .imageType = VK_IMAGE_TYPE_2D,
                .format = format,
                .extent = {extent.width, extent.height, 1},
                .mipLevels = 1,
                .arrayLayers = 1,
                .samples = VK_SAMPLE_COUNT_1_BIT,
                .tiling = VK_IMAGE_TILING_OPTIMAL,
                .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                .queueFamilyIndexCount = 0,
                .pQueueFamilyIndices = nullptr,
                .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            });
            active_history->view = device.GetLogical().CreateImageView(VkImageViewCreateInfo{
                .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .image = *active_history->image,
                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                .format = format,
                .components{},
                .subresourceRange{
                    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                    .baseMipLevel = 0,
                    .levelCount = 1,
                    .baseArrayLayer = 0,
                    .layerCount = 1,
                },
            });
            active_history->format = format;
            active_history->extent = extent;
            active_history->last_used_frame = temporal_history_frame;
            reset = true;
            LOG_INFO(Render_Vulkan, "Temporal upscale into {}x{} (format {})", extent.width,
                     extent.height, static_cast<u32>(format));
        }
    }

    // The history holds this pass's previous result, copied right after drawing it: the game may
    // draw into its DLSS output afterwards (post-processing), which must not feed back. The history
    // stays in the GENERAL layout, which the blit helper's descriptors use.
    const VkImage history = (use_history && active_history != nullptr)
                                ? *active_history->image
                                : VK_NULL_HANDLE;
    const VkImageSubresourceLayers output_layers{
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .mipLevel = static_cast<u32>(dst.range.base.level),
        .baseArrayLayer = static_cast<u32>(dst.range.base.layer),
        .layerCount = 1,
    };
    static constexpr VkImageSubresourceLayers history_layers{
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .mipLevel = 0,
        .baseArrayLayer = 0,
        .layerCount = 1,
    };
    const auto barrier = [](VkImage image, VkAccessFlags src_access, VkAccessFlags dst_access,
                            VkImageLayout old_layout, const VkImageSubresourceLayers& layers) {
        return VkImageMemoryBarrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = src_access,
            .dstAccessMask = dst_access,
            .oldLayout = old_layout,
            .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange{
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel = layers.mipLevel,
                .levelCount = 1,
                .baseArrayLayer = layers.baseArrayLayer,
                .layerCount = 1,
            },
        };
    };
    if (reset) {
        // A new history image has no contents yet; the first frame does not read it.
        scheduler.RequestOutsideRenderPassOperationContext();
        scheduler.Record([history, barrier](vk::CommandBuffer cmdbuf) {
            cmdbuf.PipelineBarrier(
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0,
                barrier(history, 0, VK_ACCESS_SHADER_READ_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                        history_layers));
        });
    }
    const Region2D dst_region{
        .start = {0, 0},
        .end = {static_cast<s32>(extent.width), static_cast<s32>(extent.height)},
    };
    // Each frame weighs at most 0.1 against the history (scaled by how close its samples land to
    // the pixel; the neighbourhood clip limits what older samples contribute).
    constexpr f32 current_weight = 0.1f;
    const VkImageView history_view =
        (use_history && active_history != nullptr)
            ? *active_history->view
            : input_color.Handle(Shader::TextureType::Color2D);
    blit_image_helper.TemporalUpscale(dst_framebuffer, input_color, motion_vectors, history_view,
                                      dst_region, jitter, motion_scale,
                                      (!use_history || reset) ? 1.0f : current_weight);
    if (!use_history) {
        scheduler.RequestOutsideRenderPassOperationContext();
        scheduler.Record([output, output_layers, barrier](vk::CommandBuffer cmdbuf) {
            const VkImageMemoryBarrier after = barrier(
                output, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                    VK_ACCESS_TRANSFER_READ_BIT,
                VK_IMAGE_LAYOUT_GENERAL, output_layers);
            cmdbuf.PipelineBarrier(
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                    VK_PIPELINE_STAGE_TRANSFER_BIT,
                0, {}, {}, after);
        });
        return true;
    }
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([output, history, extent, output_layers, barrier](vk::CommandBuffer cmdbuf) {
        constexpr VkAccessFlags written = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        const std::array before{
            barrier(output, written, VK_ACCESS_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_GENERAL,
                    output_layers),
            barrier(history, VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_IMAGE_LAYOUT_GENERAL, history_layers),
        };
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                               VK_PIPELINE_STAGE_TRANSFER_BIT, 0, {}, {}, before);
        const VkImageCopy copy{
            .srcSubresource = output_layers,
            .srcOffset = {0, 0, 0},
            .dstSubresource = history_layers,
            .dstOffset = {0, 0, 0},
            .extent = {extent.width, extent.height, 1},
        };
        cmdbuf.CopyImage(output, VK_IMAGE_LAYOUT_GENERAL, history, VK_IMAGE_LAYOUT_GENERAL, copy);
        const std::array after{
            barrier(output, VK_ACCESS_TRANSFER_READ_BIT,
                    VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                        VK_ACCESS_TRANSFER_READ_BIT,
                    VK_IMAGE_LAYOUT_GENERAL, output_layers),
            barrier(history, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                    VK_IMAGE_LAYOUT_GENERAL, history_layers),
        };
        cmdbuf.PipelineBarrier(
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
            0, {}, {}, after);
    });
    if (active_history != nullptr) {
        active_history->last_used_tick = scheduler.CurrentTick();
    }
    return true;
}

void TextureCacheRuntime::BlitImage(Framebuffer* dst_framebuffer, ImageView& dst, ImageView& src,
                                    const Region2D& dst_region, const Region2D& src_region,
                                    Tegra::Engines::Fermi2D::Filter filter,
                                    Tegra::Engines::Fermi2D::Operation operation) {
    const VkImageAspectFlags aspect_mask = ImageAspectMask(src.format);
    if ((aspect_mask & (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)) != 0) {
        render_pass_cache.NotifyDepthImageRead(src.ImageHandle());
    }
    const bool is_dst_msaa = dst.Samples() != VK_SAMPLE_COUNT_1_BIT;
    const bool is_src_msaa = src.Samples() != VK_SAMPLE_COUNT_1_BIT;
    if (aspect_mask != ImageAspectMask(dst.format)) {
        LOG_WARNING(Render_Vulkan, "Incompatible blit from format {} to {}", src.format, dst.format);
        return;
    }
    const bool sanitize_float_blit =
        Settings::values.fix_bloom_effects.GetValue() &&
        (src.format == VideoCore::Surface::PixelFormat::B10G11R11_FLOAT ||
         src.format == VideoCore::Surface::PixelFormat::R16G16B16A16_FLOAT ||
         dst.format == VideoCore::Surface::PixelFormat::B10G11R11_FLOAT ||
         dst.format == VideoCore::Surface::PixelFormat::R16G16B16A16_FLOAT);
    const Tegra::Engines::Fermi2D::Filter effective_filter =
        sanitize_float_blit ? Tegra::Engines::Fermi2D::Filter::Point : filter;
    if (aspect_mask == VK_IMAGE_ASPECT_COLOR_BIT && !is_src_msaa && !is_dst_msaa) {
        blit_image_helper.BlitColor(dst_framebuffer, src, dst_region, src_region, effective_filter,
                                    operation);
        return;
    }
    if (src.format != dst.format) {
        LOG_WARNING(Render_Vulkan, "Blit with mismatched formats {} vs {}", src.format, dst.format);
        return;
    }
    if (is_src_msaa && !is_dst_msaa &&
        (aspect_mask & (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)) != 0) {
        if ((aspect_mask & VK_IMAGE_ASPECT_DEPTH_BIT) == 0) {
            LOG_WARNING(Render_Vulkan, "Stencil-only MSAA resolve is not supported");
            return;
        }
        blit_image_helper.ResolveDepthStencil(dst_framebuffer, src, dst_region, src_region);
        return;
    }
    if (aspect_mask == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)) {
        const auto format = src.format;
        const auto can_blit_depth_stencil = [this, format] {
            switch (format) {
            case VideoCore::Surface::PixelFormat::D24_UNORM_S8_UINT:
            case VideoCore::Surface::PixelFormat::S8_UINT_D24_UNORM:
                return device.IsBlitDepth24Stencil8Supported();
            case VideoCore::Surface::PixelFormat::D32_FLOAT_S8_UINT:
                return device.IsBlitDepth32Stencil8Supported();
            default:
                return false;
            }
        }();
        // Use shader-based depth/stencil blits if hardware doesn't support the format
        // Note: MSAA resolves (MSAA->single) use vkCmdResolveImage which works fine
        if (!can_blit_depth_stencil) {
            if (is_src_msaa || is_dst_msaa) {
                LOG_WARNING(Render_Vulkan, "MSAA depth/stencil blit unsupported on this driver");
                return;
            }
            blit_image_helper.BlitDepthStencil(dst_framebuffer, src, dst_region, src_region,
                                               filter, operation);
            return;
        }
    }
    ASSERT(!(is_dst_msaa && !is_src_msaa));
    ASSERT(operation == Fermi2D::Operation::SrcCopy);

    const bool is_msaa_to_msaa = is_src_msaa && is_dst_msaa;
    if (is_msaa_to_msaa && aspect_mask == VK_IMAGE_ASPECT_COLOR_BIT) {
        blit_image_helper.BlitColorMSAA(dst_framebuffer, src, dst_region, src_region);
        return;
    }
    if (is_msaa_to_msaa && device.CantBlitMSAA()) {
        LOG_WARNING(Render_Vulkan, "MSAA to MSAA depth-stencil blit is not supported on this driver");
        return;
    }

    const VkImage dst_image = dst.ImageHandle();
    const VkImage src_image = src.ImageHandle();
    const VkImageSubresourceLayers dst_layers = MakeSubresourceLayers(&dst);
    const VkImageSubresourceLayers src_layers = MakeSubresourceLayers(&src);
    const bool is_resolve = is_src_msaa && !is_dst_msaa;
    // A blit inside one image keeps it in GENERAL so source subresources remain readable.
    const VkImageLayout dst_layout =
        src_image == dst_image ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([filter = effective_filter, dst_region, src_region, dst_image, src_image, dst_layers, src_layers,
                      aspect_mask, is_resolve, dst_layout](vk::CommandBuffer cmdbuf) {
        const std::array read_barriers{
            VkImageMemoryBarrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT |
                                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_TRANSFER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = src_image,
                .subresourceRange{
                    .aspectMask = aspect_mask,
                    .baseMipLevel = 0,
                    .levelCount = VK_REMAINING_MIP_LEVELS,
                    .baseArrayLayer = 0,
                    .layerCount = VK_REMAINING_ARRAY_LAYERS,
                },
            },
            VkImageMemoryBarrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT |
                                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_TRANSFER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                .newLayout = dst_layout,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = dst_image,
                .subresourceRange{
                    .aspectMask = aspect_mask,
                    .baseMipLevel = 0,
                    .levelCount = VK_REMAINING_MIP_LEVELS,
                    .baseArrayLayer = 0,
                    .layerCount = VK_REMAINING_ARRAY_LAYERS,
                },
            },
        };
        VkImageMemoryBarrier write_barrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                             VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                             VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                             VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                             VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout = dst_layout,
            .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = dst_image,
            .subresourceRange{
                .aspectMask = aspect_mask,
                .baseMipLevel = 0,
                .levelCount = VK_REMAINING_MIP_LEVELS,
                .baseArrayLayer = 0,
                .layerCount = VK_REMAINING_ARRAY_LAYERS,
            },
        };
        cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       0, nullptr, nullptr, read_barriers);
        if (is_resolve) {
            cmdbuf.ResolveImage(src_image, VK_IMAGE_LAYOUT_GENERAL, dst_image, dst_layout,
                                MakeImageResolve(dst_region, src_region, dst_layers, src_layers));
        } else {
            const bool is_linear = filter == Fermi2D::Filter::Bilinear;
            const VkFilter vk_filter = is_linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
            cmdbuf.BlitImage(
                src_image, VK_IMAGE_LAYOUT_GENERAL, dst_image, dst_layout,
                MakeImageBlit(dst_region, src_region, dst_layers, src_layers), vk_filter);
        }
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT, vk::PIPELINE_STAGE_GRAPHICS_COMPUTE,
                       0, write_barrier);
    });
}

void TextureCacheRuntime::ConvertImage(Framebuffer* dst, ImageView& dst_view, ImageView& src_view) {
    if (!dst->RenderPass()) {
        return;
    }
    if ((ImageAspectMask(src_view.format) &
         (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)) != 0) {
        render_pass_cache.NotifyDepthImageRead(src_view.ImageHandle());
    }

    switch (dst_view.format) {
    case PixelFormat::R16_UNORM:
        if (src_view.format == PixelFormat::D16_UNORM) {
            return blit_image_helper.ConvertD16ToR16(dst, src_view);
        }
        break;
    case PixelFormat::A8B8G8R8_SRGB:
    case PixelFormat::B8G8R8A8_SRGB:
    case PixelFormat::B8G8R8A8_UNORM:
        if (src_view.format == PixelFormat::D32_FLOAT) {
            return blit_image_helper.ConvertD32FToABGR8(dst, src_view);
        }
        break;
    case PixelFormat::A8B8G8R8_UNORM:
        if (src_view.format == PixelFormat::S8_UINT_D24_UNORM) {
            return blit_image_helper.ConvertD24S8ToABGR8(dst, src_view);
        }
        if (src_view.format == PixelFormat::D24_UNORM_S8_UINT) {
            return blit_image_helper.ConvertS8D24ToABGR8(dst, src_view);
        }
        if (src_view.format == PixelFormat::D32_FLOAT) {
            return blit_image_helper.ConvertD32FToABGR8(dst, src_view);
        }
        break;
    case PixelFormat::R32_FLOAT:
        if (src_view.format == PixelFormat::D32_FLOAT) {
            return blit_image_helper.ConvertD32ToR32(dst, src_view);
        }
        break;
    case PixelFormat::D16_UNORM:
        if (src_view.format == PixelFormat::R16_UNORM) {
            return blit_image_helper.ConvertR16ToD16(dst, src_view);
        }
        break;
    case PixelFormat::S8_UINT_D24_UNORM:
        if (src_view.format == PixelFormat::A8B8G8R8_UNORM ||
            src_view.format == PixelFormat::B8G8R8A8_UNORM) {
            return blit_image_helper.ConvertABGR8ToD24S8(dst, src_view);
        }
        break;
    case PixelFormat::D32_FLOAT:
        if (src_view.format == PixelFormat::A8B8G8R8_UNORM ||
            src_view.format == PixelFormat::B8G8R8A8_UNORM ||
            src_view.format == PixelFormat::A8B8G8R8_SRGB ||
            src_view.format == PixelFormat::B8G8R8A8_SRGB) {
            return blit_image_helper.ConvertABGR8ToD32F(dst, src_view);
        }
        if (src_view.format == PixelFormat::R32_FLOAT) {
            return blit_image_helper.ConvertR32ToD32(dst, src_view);
        }
        break;
    case PixelFormat::D24_UNORM_S8_UINT:
        if (src_view.format == PixelFormat::A8B8G8R8_UNORM ||
            src_view.format == PixelFormat::B8G8R8A8_UNORM ||
            src_view.format == PixelFormat::A8B8G8R8_SRGB ||
            src_view.format == PixelFormat::B8G8R8A8_SRGB) {
            return blit_image_helper.ConvertABGR8ToD24S8(dst, src_view);
        }
        break;
    default:
        break;
    }

    auto is_float_color = [](PixelFormat fmt) {
        switch (fmt) {
        case PixelFormat::R16G16B16A16_FLOAT:
        case PixelFormat::B10G11R11_FLOAT:
        case PixelFormat::R32G32B32A32_FLOAT:
        case PixelFormat::R32G32_FLOAT:
        case PixelFormat::R32_FLOAT:
        case PixelFormat::R16_FLOAT:
        case PixelFormat::R16G16_FLOAT:
        case PixelFormat::R32G32B32_FLOAT:
        case PixelFormat::R16G16B16X16_FLOAT:
        case PixelFormat::E5B9G9R9_FLOAT:
            return true;
        default:
            return false;
        }
    };
    if (src_view.format == PixelFormat::D32_FLOAT &&
        (dst_view.format == PixelFormat::B5G6R5_UNORM ||
         (Settings::values.fix_bloom_effects.GetValue() &&
          !is_float_color(dst_view.format) &&
          !IsPixelFormatInteger(dst_view.format) &&
          VideoCore::Surface::GetFormatType(dst_view.format) ==
              VideoCore::Surface::SurfaceType::ColorTexture))) {
        const Region2D region{
            .start = {0, 0},
            .end = {static_cast<s32>(dst->RenderArea().width),
                    static_cast<s32>(dst->RenderArea().height)},
        };
        return blit_image_helper.BlitColor(dst, src_view, region, region,
                                           Tegra::Engines::Fermi2D::Filter::Point,
                                           Tegra::Engines::Fermi2D::Operation::SrcCopy);
    }

    LOG_DEBUG(Render_Vulkan, "Unimplemented texture conversion from {} to {} format type",
              src_view.format, dst_view.format);
}

VkFormat TextureCacheRuntime::GetSupportedFormat(VkFormat requested_format,
                                                VkFormatFeatureFlags required_features) const {
    if (requested_format == VK_FORMAT_A8B8G8R8_SRGB_PACK32 &&
        (required_features & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) {
        // Force valid depth format when sRGB requested in depth context
        return VK_FORMAT_D24_UNORM_S8_UINT;
    }
    return requested_format;
}

// Helper functions for format compatibility checks
bool TextureCacheRuntime::IsFormatDitherable(PixelFormat format) {
    switch (format) {
    case PixelFormat::B8G8R8A8_UNORM:
    case PixelFormat::A8B8G8R8_UNORM:
    case PixelFormat::B8G8R8A8_SRGB:
    case PixelFormat::A8B8G8R8_SRGB:
        return true;
    default:
        return false;
    }
}

bool TextureCacheRuntime::IsFormatScalable(PixelFormat format) {
    switch (format) {
    case PixelFormat::B8G8R8A8_UNORM:
    case PixelFormat::A8B8G8R8_UNORM:
    case PixelFormat::R16G16B16A16_FLOAT:
    case PixelFormat::R32G32B32A32_FLOAT:
        return true;
    default:
        return false;
    }
}

void TextureCacheRuntime::CopyImage(Image& dst, Image& src,
                                    std::span<const VideoCommon::ImageCopy> copies) {
    if (copies.empty() || dst.Handle() == VK_NULL_HANDLE || src.Handle() == VK_NULL_HANDLE) {
        return;
    }
    if ((src.AspectMask() & (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)) != 0) {
        render_pass_cache.NotifyDepthImageRead(src.Handle());
    }
    if (ENABLE_MSAA_RESOLVE_CONSUME) {
        InvalidateResolveShadow(dst.Handle());
    }
    // As per the size-compatible formats section of vulkan, copy manually via ReinterpretImage
    // these images that aren't size-compatible
    if (BytesPerBlock(src.info.format) != BytesPerBlock(dst.info.format)) {
        const u32 bpp_in = BytesPerBlock(src.info.format);
        const u32 bpp_out = BytesPerBlock(dst.info.format);
        if (bpp_in == 0 || bpp_out == 0) {
            return;
        }
        auto safe_extent = dst.info.size;
        if (src.info.type == ImageType::Linear || dst.info.type == ImageType::Linear) {
            // Compute exact byte-aligned extent bounded by both Linear/Optimal dimensions so
            // mismatched pitch-linear transfers execute cleanly without zero-width or OOB copies.
            if (DefaultBlockWidth(src.info.format) != 1 ||
                DefaultBlockHeight(src.info.format) != 1 ||
                DefaultBlockWidth(dst.info.format) != 1 ||
                DefaultBlockHeight(dst.info.format) != 1) {
                return;
            }
            u32 gcd_a = bpp_in;
            u32 gcd_b = bpp_out;
            while (gcd_b != 0) {
                const u32 t = gcd_a % gcd_b;
                gcd_a = gcd_b;
                gcd_b = t;
            }
            const u32 row_unit = (bpp_in / gcd_a) * bpp_out;
            const u32 src_row_bytes = src.info.size.width * bpp_in;
            const u32 dst_row_bytes = dst.info.size.width * bpp_out;
            const u32 common_bytes = ((std::min)(src_row_bytes, dst_row_bytes) / row_unit) * row_unit;
            if (common_bytes == 0) {
                return;
            }
            safe_extent.width = common_bytes / bpp_out;
            safe_extent.height = (std::min)(src.info.size.height, dst.info.size.height);
            safe_extent.depth = (std::min)(src.info.size.depth, dst.info.size.depth);
            if (safe_extent.width == 0 || safe_extent.height == 0 || safe_extent.depth == 0) {
                return;
            }
        }
        auto oneCopy = VideoCommon::ImageCopy{
            .src_offset = VideoCommon::Offset3D(0, 0, 0),
            .dst_offset = VideoCommon::Offset3D(0, 0, 0),
            .extent = safe_extent,
        };
        return ReinterpretImage(dst, src, std::span{&oneCopy, 1});
    }
    boost::container::small_vector<VkImageCopy, 16> vk_copies(copies.size());
    const VkImageAspectFlags aspect_mask = dst.AspectMask();
    ASSERT(aspect_mask == src.AspectMask());

    std::ranges::transform(copies, vk_copies.begin(), [aspect_mask](const auto& copy) {
        return MakeImageCopy(copy, aspect_mask);
    });
    const VkImage dst_image = dst.Handle();
    const VkImage src_image = src.Handle();
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([dst_image, src_image, aspect_mask, vk_copies](vk::CommandBuffer cmdbuf) {
        RangedBarrierRange dst_range;
        RangedBarrierRange src_range;
        for (const VkImageCopy& copy : vk_copies) {
            dst_range.AddLayers(copy.dstSubresource);
            src_range.AddLayers(copy.srcSubresource);
        }
        const std::array pre_barriers{
            VkImageMemoryBarrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_TRANSFER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = src_image,
                .subresourceRange = src_range.SubresourceRange(aspect_mask),
            },
            VkImageMemoryBarrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_TRANSFER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = dst_image,
                .subresourceRange = dst_range.SubresourceRange(aspect_mask),
            },
        };
        const std::array post_barriers{
            VkImageMemoryBarrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = 0,
                .dstAccessMask = 0,
                .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = src_image,
                .subresourceRange = src_range.SubresourceRange(aspect_mask),
            },
            VkImageMemoryBarrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                                 VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = dst_image,
                .subresourceRange = dst_range.SubresourceRange(aspect_mask),
            },
        };
        cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER,
                               VK_PIPELINE_STAGE_TRANSFER_BIT, 0, nullptr, nullptr, pre_barriers);
        cmdbuf.CopyImage(src_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst_image,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VideoCommon::FixSmallVectorADL(vk_copies));
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT,
                               vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER, 0, nullptr, nullptr,
                               post_barriers);
    });
}

void TextureCacheRuntime::CopyImageMSAA(Image& dst, Image& src,
                                        std::span<const VideoCommon::ImageCopy> copies) {
    const bool msaa_to_non_msaa = src.info.num_samples > 1 && dst.info.num_samples == 1;
    const u32 num_samples = msaa_to_non_msaa ? src.info.num_samples : dst.info.num_samples;
    if (dst.AspectMask() != VK_IMAGE_ASPECT_COLOR_BIT ||
        VideoCore::Surface::IsPixelFormatInteger(dst.info.format)) {
        LOG_WARNING(Render_Vulkan, "Copying images with different samples is not supported.");
        return;
    }
    if (ENABLE_MSAA_RESOLVE_CONSUME && msaa_to_non_msaa && copies.size() == 1 &&
        src.info.format == dst.info.format) {
        const VideoCommon::ImageCopy& copy = copies.front();
        const ResolveShadow* const shadow = GetValidResolveShadow(src.Handle());
        if (shadow != nullptr && copy.src_offset.x == 0 && copy.src_offset.y == 0 &&
            copy.src_subresource.base_level == 0 &&
            static_cast<u32>(copy.extent.width) <= shadow->extent.width &&
            static_cast<u32>(copy.extent.height) <= shadow->extent.height) {
            const VkImage shadow_image = *shadow->image;
            const VkImage dst_image = dst.Handle();
            const VkImageCopy region{
                .srcSubresource{
                    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                    .mipLevel = 0,
                    .baseArrayLayer = static_cast<u32>(copy.src_subresource.base_layer),
                    .layerCount = static_cast<u32>(copy.src_subresource.num_layers),
                },
                .srcOffset = {0, 0, 0},
                .dstSubresource{
                    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                    .mipLevel = static_cast<u32>(copy.dst_subresource.base_level),
                    .baseArrayLayer = static_cast<u32>(copy.dst_subresource.base_layer),
                    .layerCount = static_cast<u32>(copy.dst_subresource.num_layers),
                },
                .dstOffset = {copy.dst_offset.x, copy.dst_offset.y, copy.dst_offset.z},
                .extent = {copy.extent.width, copy.extent.height, 1},
            };
            scheduler.RequestOutsideRenderPassOperationContext();
            scheduler.Record([shadow_image, dst_image, region](vk::CommandBuffer cmdbuf) {
                const std::array pre_barriers{
                    VkImageMemoryBarrier{
                        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                        .pNext = nullptr,
                        .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
                        .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .image = shadow_image,
                        .subresourceRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0,
                                          VK_REMAINING_ARRAY_LAYERS},
                    },
                    VkImageMemoryBarrier{
                        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                        .pNext = nullptr,
                        .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT |
                                         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                         VK_ACCESS_TRANSFER_WRITE_BIT,
                        .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                        .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .image = dst_image,
                        .subresourceRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0,
                                          VK_REMAINING_ARRAY_LAYERS},
                    },
                };
                const std::array post_barriers{
                    VkImageMemoryBarrier{
                        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                        .pNext = nullptr,
                        .srcAccessMask = 0,
                        .dstAccessMask = 0,
                        .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                        .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .image = shadow_image,
                        .subresourceRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0,
                                          VK_REMAINING_ARRAY_LAYERS},
                    },
                    VkImageMemoryBarrier{
                        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                        .pNext = nullptr,
                        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                        .dstAccessMask = VK_ACCESS_SHADER_READ_BIT |
                                         VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                                         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                         VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                        .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                        .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .image = dst_image,
                        .subresourceRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0,
                                          VK_REMAINING_ARRAY_LAYERS},
                    },
                };
                cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                           VK_PIPELINE_STAGE_TRANSFER_BIT,
                                       VK_PIPELINE_STAGE_TRANSFER_BIT, 0, nullptr, nullptr,
                                       pre_barriers);
                cmdbuf.CopyImage(shadow_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst_image,
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, region);
                cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT,
                                       VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, nullptr, nullptr,
                                       post_barriers);
            });
            return;
        }
    }
    if (!device.IsMsaaSupported()) {
        // Ensure uninitialized dst transitions UNDEFINED -> GENERAL before single-sampled BlitImage fallback
        TransitionImageLayout(dst);
    }
    blit_image_helper.CopyMSAA(render_pass_cache, dst.Handle(), dst.info.format, src.Handle(),
                               src.info.format, num_samples, copies, msaa_to_non_msaa);
}

u64 TextureCacheRuntime::GetDeviceLocalMemory() const {
    const u64 mem = device.GetDeviceLocalMemory();
    if (Settings::values.storm_lowend_turbo.GetValue()) {
        return (mem * 7) / 10;
    }
    if (Settings::values.vram_garbage_collection.GetValue()) {
        return (mem * 85) / 100;
    }
    if (Settings::values.vram_budget_governor.GetValue()) {
        return (mem * 85) / 100;
    }
    return mem;
}

u64 TextureCacheRuntime::GetDeviceMemoryUsage() const {
    return device.GetDeviceMemoryUsage();
}

u64 TextureCacheRuntime::GetDeviceMemoryBudget() const {
    return device.GetDeviceMemoryBudget();
}

bool TextureCacheRuntime::IsSparseResidencyNonResidentStrict() const noexcept {
    return device.IsSparseResidencyNonResidentStrict();
}

u64 TextureCacheRuntime::GetDeviceMemorySlack() const {
    return memory_allocator.GetDeviceMemorySlack();
}

// Vulkan's standard sparse block shape for single-sampled 2D images (64 KiB blocks), in texel
// blocks, for a texel block of `block_bytes`. Only valid when the device reports
// residencyStandard2DBlockShape.
[[nodiscard]] bool StandardSparseBlockShape(const Device& device, u64 block_bytes,
                                            VkExtent3D& shape) {
    if (!device.GetPhysical().GetProperties().sparseProperties.residencyStandard2DBlockShape) {
        return false;
    }
    switch (block_bytes) {
    case 1:
        shape = {256, 256, 1};
        return true;
    case 2:
        shape = {256, 128, 1};
        return true;
    case 4:
        shape = {128, 128, 1};
        return true;
    case 8:
        shape = {128, 64, 1};
        return true;
    case 16:
        shape = {64, 64, 1};
        return true;
    default:
        return false;
    }
}

bool TextureCacheRuntime::CanReportMemoryUsage() const {
    return device.CanReportMemoryUsage();
}

constexpr std::array<VkFormat, 2> OPAQUE_ASTC_VIEW_FORMATS{
    VK_FORMAT_BC1_RGBA_UNORM_BLOCK,
    VK_FORMAT_BC1_RGBA_SRGB_BLOCK,
};

constexpr std::array<VkFormat, 2> BC3_ASTC_VIEW_FORMATS{
    VK_FORMAT_BC3_UNORM_BLOCK,
    VK_FORMAT_BC3_SRGB_BLOCK,
};

constexpr std::array<VkFormat, 2> ETC2_RGB8A1_VIEW_FORMATS{
    VK_FORMAT_ETC2_R8G8B8A1_UNORM_BLOCK,
    VK_FORMAT_ETC2_R8G8B8A1_SRGB_BLOCK,
};

constexpr std::array<VkFormat, 2> ETC2_RGBA8_VIEW_FORMATS{
    VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK,
    VK_FORMAT_ETC2_R8G8B8A8_SRGB_BLOCK,
};

constexpr std::array<VkFormat, 2> EAC_R11_VIEW_FORMATS{
    VK_FORMAT_EAC_R11_UNORM_BLOCK,
    VK_FORMAT_EAC_R11_SNORM_BLOCK,
};

constexpr std::array<VkFormat, 2> EAC_R11G11_VIEW_FORMATS{
    VK_FORMAT_EAC_R11G11_UNORM_BLOCK,
    VK_FORMAT_EAC_R11G11_SNORM_BLOCK,
};

[[nodiscard]] std::optional<VkFormat> Etc2VkFormatForBcn(PixelFormat format) noexcept {
    switch (format) {
    case PixelFormat::BC1_RGBA_UNORM:
        return VK_FORMAT_ETC2_R8G8B8A1_UNORM_BLOCK;
    case PixelFormat::BC1_RGBA_SRGB:
        return VK_FORMAT_ETC2_R8G8B8A1_SRGB_BLOCK;
    case PixelFormat::BC2_UNORM:
    case PixelFormat::BC3_UNORM:
        return VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK;
    case PixelFormat::BC2_SRGB:
    case PixelFormat::BC3_SRGB:
        return VK_FORMAT_ETC2_R8G8B8A8_SRGB_BLOCK;
    case PixelFormat::BC4_UNORM:
        return VK_FORMAT_EAC_R11_UNORM_BLOCK;
    case PixelFormat::BC4_SNORM:
        return VK_FORMAT_EAC_R11_SNORM_BLOCK;
    case PixelFormat::BC5_UNORM:
        return VK_FORMAT_EAC_R11G11_UNORM_BLOCK;
    case PixelFormat::BC5_SNORM:
        return VK_FORMAT_EAC_R11G11_SNORM_BLOCK;
    default:
        return std::nullopt;
    }
}

[[nodiscard]] bool IsEtc2TranscodedBcn(const TextureCacheRuntime& runtime,
                                       const ImageInfo& info) noexcept {
    return runtime.device.UseEtc2BcnTranscode() && VideoCommon::ShouldTranscodeBcnToEtc2(info);
}

[[nodiscard]] bool IsOpaqueBc1Astc(const TextureCacheRuntime& runtime, const ImageInfo& info) {
    return info.astc_opaque && IsPixelFormatASTC(info.format) && runtime.UseOpaqueAstcFormat() &&
           VideoCommon::EffectiveAstcRecompression(info) == Settings::AstcRecompression::Bc3;
}

[[nodiscard]] bool IsSelectiveBc3Astc(const TextureCacheRuntime& runtime, const ImageInfo& info) {
    return !IsOpaqueBc1Astc(runtime, info) && IsPixelFormatASTC(info.format) &&
           !runtime.device.IsOptimalAstcSupported() && runtime.device.IsOptimalBcnSupported() &&
           VideoCommon::EffectiveAstcRecompression(info) == Settings::AstcRecompression::Bc3;
}

[[nodiscard]] std::span<const VkFormat> AstcViewFormats(TextureCacheRuntime& runtime,
                                                        const ImageInfo& info) {
    if (IsEtc2TranscodedBcn(runtime, info)) {
        switch (info.format) {
        case PixelFormat::BC1_RGBA_UNORM:
        case PixelFormat::BC1_RGBA_SRGB:
            return ETC2_RGB8A1_VIEW_FORMATS;
        case PixelFormat::BC2_UNORM:
        case PixelFormat::BC2_SRGB:
        case PixelFormat::BC3_UNORM:
        case PixelFormat::BC3_SRGB:
            return ETC2_RGBA8_VIEW_FORMATS;
        case PixelFormat::BC4_UNORM:
        case PixelFormat::BC4_SNORM:
            return EAC_R11_VIEW_FORMATS;
        case PixelFormat::BC5_UNORM:
        case PixelFormat::BC5_SNORM:
            return EAC_R11G11_VIEW_FORMATS;
        default:
            break;
        }
    }
    if (IsOpaqueBc1Astc(runtime, info)) {
        return OPAQUE_ASTC_VIEW_FORMATS;
    }
    if (IsSelectiveBc3Astc(runtime, info)) {
        return BC3_ASTC_VIEW_FORMATS;
    }
    return runtime.ViewFormats(info.format);
}

[[nodiscard]] std::optional<VkFormat> AstcHostFormat(const TextureCacheRuntime& runtime,
                                                     const ImageInfo& info) {
    if (IsEtc2TranscodedBcn(runtime, info)) {
        return Etc2VkFormatForBcn(info.format);
    }
    if (IsOpaqueBc1Astc(runtime, info)) {
        return VideoCore::Surface::IsPixelFormatSRGB(info.format) ? VK_FORMAT_BC1_RGBA_SRGB_BLOCK
                                                                  : VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
    }
    if (IsSelectiveBc3Astc(runtime, info)) {
        return VideoCore::Surface::IsPixelFormatSRGB(info.format) ? VK_FORMAT_BC3_SRGB_BLOCK
                                                                  : VK_FORMAT_BC3_UNORM_BLOCK;
    }
    return std::nullopt;
}

bool TextureCacheRuntime::UseOpaqueAstcFormat() const {
    // EDEN_NX2_ASTC_BC1=0 keeps every re-compressed ASTC image in BC3.
    static const bool enabled = [] {
        const char* value = Settings::GetDebugOverride("EDEN_NX2_ASTC_BC1");
        return value == nullptr || value[0] != '0';
    }();
    return enabled && !device.IsOptimalAstcSupported() && device.IsOptimalBcnSupported() &&
           (Settings::values.astc_recompression.GetValue() == Settings::AstcRecompression::Bc3 ||
            VideoCommon::IsSelectiveAstcBc3Enabled());
}


void TextureCacheRuntime::TickFrame() {
    std::erase_if(pending_msaa_images, [this](const auto& pending) {
        return scheduler.IsFree(pending.first);
    });
    std::erase_if(deferred_scaled_images, [this](DeferredScaledImage& entry) {
        if (!scheduler.IsFree(entry.tick)) {
            return false;
        }
        entry.fb.reset();
        entry.view.reset();
        entry.image.reset();
        return true;
    });
    std::erase_if(deferred_resolve_shadows, [this](DeferredShadow& entry) {
        if (!scheduler.IsFree(entry.tick)) {
            return false;
        }
        entry.view.reset();
        entry.image.reset();
        return true;
    });
    // Trim unused device-local scratch buffers after 60 idle frames once GPU work completes.
    {
        std::scoped_lock lk{g_temp_buffer_usage_mutex};
        auto& st = g_temp_buffer_usage[this];
        const u64 cur_frame = ++st.frame_counter;
        const size_t limit = (std::min)(buffers.size(), st.last_used_frame.size());
        for (size_t level = 0; level < limit; ++level) {
            if (buffers[level] && cur_frame >= st.last_used_frame[level] + 60ULL &&
                scheduler.IsFree(st.last_used_tick[level])) {
                buffers[level].reset();
            }
        }
    }
}

Image::Image(TextureCacheRuntime& runtime_, const ImageInfo& info_, GPUVAddr gpu_addr_,
             VAddr cpu_addr_)
    : VideoCommon::ImageBase(info_, gpu_addr_, cpu_addr_), scheduler{&runtime_.scheduler},
      runtime{&runtime_},
      original_image(MakeImage(runtime_.device, runtime_.memory_allocator, info,
                               AstcViewFormats(runtime_, info),
                               AstcHostFormat(runtime_, info),
                               IsUnwrittenSparse(info, gpu_addr_))),
      aspect_mask(ImageAspectMask(info.format)) {
    if (original_image.IsUnbacked()) {
        flags |= VideoCommon::ImageFlagBits::Unbacked;
        const u64 texels = u64{info.size.width} * info.size.height * info.size.depth *
                           static_cast<u64>(info.resources.layers);
        if (texels <= (u64{1} << 28)) {
            flags |= VideoCommon::ImageFlagBits::UnwrittenSparse;
        }
    }
    if (IsPixelFormatASTC(info.format) && !runtime->device.IsOptimalAstcSupported()) {
        if (!original_image.IsUnbacked()) {
            switch (Settings::values.accelerate_astc.GetValue()) {
            case Settings::AstcDecodeMode::Gpu:
                if (WillUseAcceleratedAstcDecode(runtime->device, info)) {
                    flags |= VideoCommon::ImageFlagBits::AcceleratedUpload;
                } else if (info.size.depth == 1) {
                    flags |= VideoCommon::ImageFlagBits::AsynchronousDecode;
                }
                break;
            case Settings::AstcDecodeMode::Hybrid: {
                const auto& pb = Core::PerfBottleneck::Instance();
                const bool thermal_gpu_save =
                    Common::ThermalGovernor::Instance().Level() >= Common::ThermalLevel::Moderate;
                // Dynamically route Hybrid ASTC via PerfBottleneck & ThermalGovernor:
                // offload to CPU E-cores when GPU-bound or thermally throttled, keep GPU compute
                // when CPU-bound or balanced (on non-native Switch 1 tiling).
                const bool prefer_gpu_decode =
                    !info.native_tiling && !pb.IsGpuBound() && !thermal_gpu_save;
                if (prefer_gpu_decode && WillUseAcceleratedAstcDecode(runtime->device, info)) {
                    flags |= VideoCommon::ImageFlagBits::AcceleratedUpload;
                } else if (info.size.depth == 1) {
                    flags |= VideoCommon::ImageFlagBits::AsynchronousDecode;
                }
                break;
            }
            case Settings::AstcDecodeMode::CpuAsynchronous:
                flags |= VideoCommon::ImageFlagBits::AsynchronousDecode;
                break;
            default:
#ifdef __ANDROID__
                if (info.size.depth == 1) {
                    flags |= VideoCommon::ImageFlagBits::AsynchronousDecode;
                }
#endif
                break;
            }
        }
        flags |= VideoCommon::ImageFlagBits::Converted;
        flags |= VideoCommon::ImageFlagBits::CostlyLoad;
    }
    if (IsPixelFormatBCn(info.format) && !runtime->device.IsOptimalBcnSupported()) {
        flags |= VideoCommon::ImageFlagBits::Converted;
        flags |= VideoCommon::ImageFlagBits::CostlyLoad;
        if (IsEtc2TranscodedBcn(*runtime, info)) {
            // ETC2/EAC 4x4 blocks have the exact same byte footprint (8B or 16B/block) as BC1-BC5.
            converted_size_bytes = unswizzled_size_bytes;
        }
        if (!original_image.IsUnbacked() && info.size.depth == 1 &&
            info.type != ImageType::Linear && info.type != ImageType::Buffer) {
            flags |= VideoCommon::ImageFlagBits::AsynchronousDecode;
        }
    }
    if (runtime->device.HasDebuggingToolAttached()) {
        original_image.SetObjectNameEXT(VideoCommon::Name(*this).c_str());
    }
    current_image = &Image::original_image;
    storage_image_views.resize(info.resources.levels);
    if (True(flags & VideoCommon::ImageFlagBits::AcceleratedUpload)) {
        const auto& device = runtime->device.GetLogical();
        const VkFormat storage_format = VK_FORMAT_A8B8G8R8_UNORM_PACK32;
        for (s32 level = 0; level < info.resources.levels; ++level) {
            storage_image_views[level] =
                MakeStorageView(device, level, *original_image, storage_format);
        }
    }
}

Image::Image(const VideoCommon::NullImageParams& params) : VideoCommon::ImageBase{params} {}

Image::~Image() {
    if (original_image && original_image.IsUnbacked()) {
        ReleaseSparseImageBindings(*original_image);
    }
    if (original_image || scaled_image) {
        BumpDescriptorResourceEpoch();
    }
    if (runtime != nullptr) {
        if (original_image) {
            runtime->render_pass_cache.NotifyImageDestroyed(*original_image);
        }
        if (scaled_image) {
            runtime->render_pass_cache.NotifyImageDestroyed(*scaled_image);
        }
    }
    if (ENABLE_MSAA_RESOLVE_CONSUME && runtime != nullptr) {
        if (original_image) {
            runtime->EraseResolveShadow(*original_image);
        }
        if (scaled_image) {
            runtime->EraseResolveShadow(*scaled_image);
        }
    }
}

void Image::AllocateComputeUnswizzleBuffer(u32 max_slices) {
    using VideoCore::Surface::BytesPerBlock;

    const u32 block_bytes  = BytesPerBlock(info.format); // 8 for BC1, 16 for BC6H
    const u32 block_width  = 4;
    const u32 block_height = 4;

    // BCn is 4x4x1 blocks
    const u32 blocks_x = (info.size.width  + block_width  - 1) / block_width;
    const u32 blocks_y = (info.size.height + block_height - 1) / block_height;
    const u32 blocks_z = (std::min)(max_slices, info.size.depth);

    const u64 block_count =
        static_cast<u64>(blocks_x) *
        static_cast<u64>(blocks_y) *
        static_cast<u64>(blocks_z);

    const VkDeviceSize required_size = block_count * block_bytes;
    if (has_compute_unswizzle_buffer && required_size <= compute_unswizzle_buffer_size) {
        return;
    }

    compute_unswizzle_buffer_size = required_size;

    VkBufferCreateInfo ci{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .size = compute_unswizzle_buffer_size,
        .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
    };

    compute_unswizzle_buffer =
        runtime->memory_allocator.CreateBuffer(ci, MemoryUsage::DeviceLocal);

    has_compute_unswizzle_buffer = true;
}

void Image::UploadMemory(VkBuffer buffer, VkDeviceSize offset,
                         std::span<const VideoCommon::BufferImageCopy> copies) {
    // TODO: Move this to another API
    if (ENABLE_MSAA_RESOLVE_CONSUME && runtime != nullptr) {
        runtime->InvalidateResolveShadow(Handle());
    }
    const bool is_rescaled = True(flags & ImageFlagBits::Rescaled);
    if (is_rescaled) {
        ScaleDown(true);
    }

    const bool wants_msaa_upload = info.num_samples > 1
        && (aspect_mask & VK_IMAGE_ASPECT_COLOR_BIT) != 0
        && !VideoCore::Surface::IsPixelFormatInteger(info.format);

    if (wants_msaa_upload) {
        ImageInfo temp_info = info;
        temp_info.num_samples = 1;

        VkImageCreateInfo image_ci = MakeImageCreateInfo(runtime->device, temp_info);
        image_ci.format =
            MaxwellToVK::SurfaceFormat(runtime->device, FormatType::Optimal, true, info.format)
                .format;
        image_ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                         VK_IMAGE_USAGE_SAMPLED_BIT;
        vk::Image temp_image = runtime->memory_allocator.CreateImage(image_ci);

        scheduler->RequestOutsideRenderPassOperationContext();
        auto vk_copies = TransformBufferImageCopies(copies, offset, aspect_mask);
        const VkBuffer src_buffer = buffer;
        const VkImage temp_vk_image = *temp_image;
        const VkImageAspectFlags vk_aspect_mask = aspect_mask;

        scheduler->Record([src_buffer, temp_vk_image, vk_aspect_mask,
                           vk_copies](vk::CommandBuffer cmdbuf) {
            CopyBufferToImage(cmdbuf, src_buffer, temp_vk_image, vk_aspect_mask, false, VideoCommon::FixSmallVectorADL(vk_copies));
        });

        const auto [samples_x, samples_y] = VideoCommon::SamplesLog2(info.num_samples);
        std::vector<VideoCommon::ImageCopy> image_copies;
        image_copies.reserve(copies.size());
        for (const auto& copy : copies) {
            VideoCommon::ImageCopy image_copy{};
            image_copy.src_offset = {0, 0, 0};
            image_copy.dst_offset = {copy.image_offset.x >> samples_x,
                                     copy.image_offset.y >> samples_y, copy.image_offset.z};
            image_copy.src_subresource = copy.image_subresource;
            image_copy.dst_subresource = copy.image_subresource;
            image_copy.extent = {copy.image_extent.width >> samples_x,
                                 copy.image_extent.height >> samples_y, copy.image_extent.depth};
            image_copies.push_back(image_copy);
        }

        if (!initialized && !runtime->device.IsMsaaSupported()) {
            const VkImage dst_vk_image = Handle();
            const VkImageAspectFlags dst_aspect = aspect_mask;
            scheduler->RequestOutsideRenderPassOperationContext();
            scheduler->Record([dst_vk_image, dst_aspect](vk::CommandBuffer cmdbuf) {
                const VkImageMemoryBarrier init_barrier{
                    .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                    .pNext = nullptr,
                    .srcAccessMask = 0,
                    .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                    .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                    .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .image = dst_vk_image,
                    .subresourceRange{dst_aspect, 0, VK_REMAINING_MIP_LEVELS, 0,
                                      VK_REMAINING_ARRAY_LAYERS},
                };
                cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                       VK_PIPELINE_STAGE_TRANSFER_BIT, 0, init_barrier);
            });
        }
        runtime->blit_image_helper.CopyMSAA(runtime->render_pass_cache, Handle(), info.format,
                                            temp_vk_image, info.format, info.num_samples,
                                            image_copies, false);
        initialized = true;
        runtime->pending_msaa_images.emplace_back(scheduler->CurrentTick(), std::move(temp_image));

        if (is_rescaled) {
            ScaleUp();
        }
        return;
    }

    if (info.num_samples > 1) {
        LOG_WARNING(Render_Vulkan, "MSAA upload not implemented for format {}", info.format);
        // Ensure image layout is transitioned from UNDEFINED to GENERAL to prevent GPU device loss
        scheduler->RequestOutsideRenderPassOperationContext();
        if (aspect_mask == 0) {
            aspect_mask = ImageAspectMask(info.format);
        }
        const VkImage vk_image = *original_image;
        const VkImageAspectFlags vk_aspect_mask = aspect_mask;
        const bool was_initialized = std::exchange(initialized, true);
        if (!was_initialized) {
            scheduler->Record([vk_image, vk_aspect_mask](vk::CommandBuffer cmdbuf) {
                const VkImageSubresourceRange subresource_range{
                    .aspectMask = vk_aspect_mask,
                    .baseMipLevel = 0,
                    .levelCount = VK_REMAINING_MIP_LEVELS,
                    .baseArrayLayer = 0,
                    .layerCount = VK_REMAINING_ARRAY_LAYERS,
                };
                const VkImageMemoryBarrier barrier{
                    .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                    .pNext = nullptr,
                    .srcAccessMask = 0,
                    .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                                     VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                                     VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                     VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                     VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                     VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                    .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                    .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .image = vk_image,
                    .subresourceRange = subresource_range,
                };
                cmdbuf.PipelineBarrier(
                    VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                    VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                    0, barrier);
            });
        }
        if (is_rescaled && info.rescaleable) {
            ScaleUp();
        }
        return;
    }

    if (original_image.IsUnbacked()) {
        u64 added_sparse_bytes = 0;
        if (!BindSparseSubresources(*runtime, *original_image, info, aspect_mask, copies,
                                    &added_sparse_bytes)) {
            static std::atomic<u32> sparse_bind_warn_count{0};
            const u32 warn_n = sparse_bind_warn_count.fetch_add(1, std::memory_order_relaxed) + 1;
            if (warn_n <= 8 || (warn_n & (warn_n - 1)) == 0) {
                LOG_WARNING(Render_Vulkan,
                            "Sparse tile bind failed for {}x{}x{} (count={}); triggering emergency GC recovery and retrying",
                            info.size.width, info.size.height, info.resources.layers, warn_n);
            }
            const bool was_decoding = True(flags & ImageFlagBits::IsDecoding);
            flags |= ImageFlagBits::IsDecoding;
            SCOPE_EXIT {
                if (!was_decoding) {
                    flags &= ~ImageFlagBits::IsDecoding;
                }
            };
            runtime->RecoverFromSparseOom();
            if (!BindSparseSubresources(*runtime, *original_image, info, aspect_mask, copies,
                                        &added_sparse_bytes)) {
                LOG_ERROR(Render_Vulkan,
                          "Sparse tile bind retry failed for {}x{}x{}; aborting upload",
                          info.size.width, info.size.height, info.resources.layers);
                return;
            }
        }
        sparse_committed_bytes += added_sparse_bytes;
        if (!initialized) {
            runtime->TransitionImageLayout(*this);
        }
    }

    scheduler->RequestOutsideRenderPassOperationContext();
    auto vk_copies = TransformBufferImageCopies(copies, offset, aspect_mask);
    const VkBuffer src_buffer = buffer;
    const VkImage vk_image = *original_image;
    const VkImageAspectFlags vk_aspect_mask = aspect_mask;
    const bool was_initialized = std::exchange(initialized, true);

    scheduler->Record([src_buffer, vk_image, vk_aspect_mask, was_initialized,
                       vk_copies](vk::CommandBuffer cmdbuf) {
        CopyBufferToImage(cmdbuf, src_buffer, vk_image, vk_aspect_mask, was_initialized, VideoCommon::FixSmallVectorADL(vk_copies));
    });

    if (is_rescaled) {
        ScaleUp();
    }
}

void Image::UploadMemory(const StagingBufferRef& map, std::span<const BufferImageCopy> copies) {
    UploadMemory(map.buffer, map.offset, copies);
}

void Image::DownloadMemory(VkBuffer buffer, size_t offset,
                           std::span<const VideoCommon::BufferImageCopy> copies) {
    std::array buffer_handles{
        buffer,
    };
    std::array buffer_offsets{
        offset,
    };
    DownloadMemory(buffer_handles, buffer_offsets, copies);
}

void Image::DownloadMemory(std::span<VkBuffer> buffers_span, std::span<size_t> offsets_span,
                            std::span<const VideoCommon::BufferImageCopy> copies) {
    if (runtime != nullptr &&
        (aspect_mask & (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)) != 0) {
        runtime->render_pass_cache.NotifyDepthImageRead(Handle());
    }
    if (!original_image) {
        LOG_CRITICAL(Render_Vulkan, "Missing image at download: gpu={:#x}, cpu={:#x}, type={}, format={}, flags={:#x}, size={}, dimensions={}x{}",
                     gpu_addr, cpu_addr, static_cast<u32>(info.type), static_cast<u32>(info.format),
                     static_cast<u32>(flags), unswizzled_size_bytes, info.size.width, info.size.height);
    }
    const bool is_rescaled = True(flags & ImageFlagBits::Rescaled);
    if (is_rescaled) {
        ScaleDown();
    }

    if (info.num_samples > 1) {
        if (aspect_mask == VK_IMAGE_ASPECT_COLOR_BIT &&
            !VideoCore::Surface::IsPixelFormatInteger(info.format)) {
            ImageInfo temp_info = info;
            temp_info.num_samples = 1;

            VkImageCreateInfo image_ci = MakeImageCreateInfo(runtime->device, temp_info);
            image_ci.format =
                MaxwellToVK::SurfaceFormat(runtime->device, FormatType::Optimal, true, info.format)
                    .format;
            image_ci.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
            vk::Image temp_image = runtime->memory_allocator.CreateImage(image_ci);
            const VkImage temp_vk_image = *temp_image;

            scheduler->RequestOutsideRenderPassOperationContext();
            scheduler->Record([temp_vk_image](vk::CommandBuffer cmdbuf) {
                const VkImageMemoryBarrier init_barrier{
                    .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                    .pNext = nullptr,
                    .srcAccessMask = 0,
                    .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                                     VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                    .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                    .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .image = temp_vk_image,
                    .subresourceRange{
                        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                        .baseMipLevel = 0,
                        .levelCount = VK_REMAINING_MIP_LEVELS,
                        .baseArrayLayer = 0,
                        .layerCount = VK_REMAINING_ARRAY_LAYERS,
                    },
                };
                cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
                                       init_barrier);
            });

            std::vector<VideoCommon::ImageCopy> image_copies;
            for (const auto& copy : copies) {
                VideoCommon::ImageCopy image_copy;
                image_copy.src_offset = copy.image_offset;
                image_copy.dst_offset = copy.image_offset;
                image_copy.src_subresource = copy.image_subresource;
                image_copy.dst_subresource = copy.image_subresource;
                image_copy.extent = copy.image_extent;
                image_copies.push_back(image_copy);
            }

            runtime->blit_image_helper.CopyMSAA(runtime->render_pass_cache, temp_vk_image,
                                                info.format, Handle(), info.format,
                                                info.num_samples, image_copies, true);

            boost::container::small_vector<VkBuffer, 8> buffers_vector{};
            boost::container::small_vector<boost::container::small_vector<VkBufferImageCopy, 16>, 8>
                vk_copies;
            for (size_t index = 0; index < buffers_span.size(); index++) {
                buffers_vector.emplace_back(buffers_span[index]);
                vk_copies.emplace_back(
                    TransformBufferImageCopies(copies, offsets_span[index], aspect_mask));
            }

            scheduler->RequestOutsideRenderPassOperationContext();
            scheduler->Record([buffers = std::move(buffers_vector), image = temp_vk_image,
                               aspect_mask_ = aspect_mask, vk_copies](vk::CommandBuffer cmdbuf) {
                const VkImageMemoryBarrier read_barrier{
                    .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                    .pNext = nullptr,
                    .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                    .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
                    .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                    .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .image = image,
                    .subresourceRange{
                        .aspectMask = aspect_mask_,
                        .baseMipLevel = 0,
                        .levelCount = VK_REMAINING_MIP_LEVELS,
                        .baseArrayLayer = 0,
                        .layerCount = VK_REMAINING_ARRAY_LAYERS,
                    },
                };
                cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                       0, read_barrier);

                for (size_t index = 0; index < buffers.size(); index++) {
                    if (buffers[index] == VK_NULL_HANDLE || vk_copies[index].empty()) {
                        continue;
                    }
                    cmdbuf.CopyImageToBuffer(image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffers[index],
                                             vk_copies[index]);
                }

                const VkMemoryBarrier memory_write_barrier{
                    .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                    .pNext = nullptr,
                    .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                    .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                };
                const VkImageMemoryBarrier image_write_barrier{
                    .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                    .pNext = nullptr,
                    .srcAccessMask = 0,
                    .dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                    .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .image = image,
                    .subresourceRange{
                        .aspectMask = aspect_mask_,
                        .baseMipLevel = 0,
                        .levelCount = VK_REMAINING_MIP_LEVELS,
                        .baseArrayLayer = 0,
                        .layerCount = VK_REMAINING_ARRAY_LAYERS,
                    },
                };
                cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT, vk::PIPELINE_STAGE_GRAPHICS_COMPUTE,
                                       0, memory_write_barrier, nullptr, image_write_barrier);
            });
            runtime->pending_msaa_images.emplace_back(scheduler->CurrentTick(),
                                                      std::move(temp_image));
            return;
        }
    } else {
        boost::container::small_vector<VkBuffer, 8> buffers_vector{};
        boost::container::small_vector<boost::container::small_vector<VkBufferImageCopy, 16>, 8>
            vk_copies;
        for (size_t index = 0; index < buffers_span.size(); index++) {
            buffers_vector.emplace_back(buffers_span[index]);
            vk_copies.emplace_back(
                TransformBufferImageCopies(copies, offsets_span[index], aspect_mask));
        }
        const bool defer_post_barrier = runtime->async_download_batch_active && !is_rescaled;
        if (defer_post_barrier) {
            runtime->async_download_batch_images.push_back(
                TextureCacheRuntime::PendingDownloadBarrier{*original_image, aspect_mask});
        }
        scheduler->RequestOutsideRenderPassOperationContext();
        scheduler->Record([buffers = std::move(buffers_vector), image = *original_image,
                           aspect_mask_ = aspect_mask, vk_copies,
                           defer_post_barrier](vk::CommandBuffer cmdbuf) {
            const VkImageMemoryBarrier read_barrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = image,
                .subresourceRange{
                    .aspectMask = aspect_mask_,
                    .baseMipLevel = 0,
                    .levelCount = VK_REMAINING_MIP_LEVELS,
                    .baseArrayLayer = 0,
                    .layerCount = VK_REMAINING_ARRAY_LAYERS,
                },
            };
            cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                   0, read_barrier);

            for (size_t index = 0; index < buffers.size(); index++) {
                if (buffers[index] == VK_NULL_HANDLE || vk_copies[index].empty()) {
                    continue;
                }
                cmdbuf.CopyImageToBuffer(image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffers[index],
                                         vk_copies[index]);
            }

            if (defer_post_barrier) {
                return;
            }
            const VkMemoryBarrier memory_write_barrier{
                .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
            };
            const VkImageMemoryBarrier image_write_barrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = 0,
                .dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = image,
                .subresourceRange{
                    .aspectMask = aspect_mask_,
                    .baseMipLevel = 0,
                    .levelCount = VK_REMAINING_MIP_LEVELS,
                    .baseArrayLayer = 0,
                    .layerCount = VK_REMAINING_ARRAY_LAYERS,
                },
            };
            cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT, vk::PIPELINE_STAGE_GRAPHICS_COMPUTE,
                                   0, memory_write_barrier, nullptr, image_write_barrier);
        });
    }

    if (VideoCore::Nx2IsActive() && True(flags & ImageFlagBits::RenderTarget)) {
        Tegra::Texture::Nx2Compression::GlobalTracker().MarkGuestDecompressed(gpu_addr);
    }
    if (is_rescaled) {
        ScaleUp(true);
    }
}

void Image::DownloadMemory(const StagingBufferRef& map, std::span<const BufferImageCopy> copies) {
    std::array buffers{
        map.buffer,
    };
    std::array offsets{
        static_cast<size_t>(map.offset),
    };
    DownloadMemory(buffers, offsets, copies);
}

VkImageView Image::StorageImageView(s32 level) noexcept {
    if (level < 0 || static_cast<size_t>(level) >= storage_image_views.size()) {
        return VK_NULL_HANDLE;
    }
    auto& view = storage_image_views[level];
    if (!view) {
        auto format_info =
            MaxwellToVK::SurfaceFormat(runtime->device, FormatType::Optimal, false, info.format);
        if (True(flags & VideoCommon::ImageFlagBits::AcceleratedUpload)) {
            format_info.format = VK_FORMAT_A8B8G8R8_UNORM_PACK32;
        } else if (!format_info.storage) {
            switch (BytesPerBlock(info.format)) {
            case 1:
                format_info.format = VK_FORMAT_R8_UINT;
                break;
            case 2:
                format_info.format = VK_FORMAT_R16_UINT;
                break;
            case 4:
                format_info.format = VK_FORMAT_A8B8G8R8_UNORM_PACK32;
                break;
            case 8:
                format_info.format = VK_FORMAT_R16G16B16A16_UINT;
                break;
            case 16:
                format_info.format = VK_FORMAT_R32G32B32A32_UINT;
                break;
            default:
                break;
            }
        }
        view = MakeStorageView(runtime->device.GetLogical(), level, *(this->*current_image),
                               format_info.format);
    }
    return *view;
}

u32 TextureCacheRuntime::GetMaxScaledExtent() const noexcept {
    const auto& limits = device.GetPhysical().GetProperties().limits;
    return (std::min)({device.GetMaxImageDimension2D(), device.GetMaxFramebufferWidth(),
                       device.GetMaxFramebufferHeight(), limits.maxViewportDimensions[0],
                       limits.maxViewportDimensions[1]});
}

bool Image::IsRescaled() const noexcept {
    return True(flags & ImageFlagBits::Rescaled);
}

bool TextureCacheRuntime::CanScaleExtent(u32 width, u32 height, bool is_2d) const noexcept {
    const u32 scaled_w = resolution.ScaleUp(width);
    const u32 scaled_h = is_2d ? resolution.ScaleUp(height) : height;
    const auto& limits = device.GetPhysical().GetProperties().limits;
    const u64 vram_bytes = device.GetDeviceLocalMemory();
    const bool is_desktop_gpu = !device.IsMali() && vram_bytes >= (6ULL * 1024ULL * 1024ULL * 1024ULL);
    const u32 nx2_cap = is_desktop_gpu ? 16384U
                                       : ((vram_bytes >= (6ULL * 1024ULL * 1024ULL * 1024ULL)) ? 8192U : 5120U);
    const u32 dim_cap = Settings::IsCurrentProgramSwitch2() ? nx2_cap : 16384U;
    const u32 max_img = (std::min)(device.GetMaxImageDimension2D(), dim_cap);
    const u32 max_fb_w = (std::min)({device.GetMaxFramebufferWidth(), limits.maxViewportDimensions[0], dim_cap});
    const u32 max_fb_h = (std::min)({device.GetMaxFramebufferHeight(), limits.maxViewportDimensions[1], dim_cap});
    if (scaled_w == 0 || scaled_h == 0 ||
        scaled_w > max_img || scaled_h > max_img ||
        scaled_w > max_fb_w || scaled_h > max_fb_h) {
        return false;
    }
    // Guard against extreme 6X..8X VRAM / WDDM shared-RAM exhaustion without silently
    // dropping desktop GPUs to 1X on Switch 2 or high-resolution render targets.
    const u64 est_bytes = static_cast<u64>(scaled_w) * static_cast<u64>(scaled_h) * 8ULL;
    if (vram_bytes > 0) {
        const u64 max_single_target = is_desktop_gpu ? (vram_bytes / 3ULL) : (vram_bytes / 8ULL);
        const u64 usage_limit_pct = is_desktop_gpu ? 92ULL : 88ULL;
        if (est_bytes > max_single_target) {
            return false;
        }
        if (CanReportMemoryUsage()) {
            const u64 used = GetDeviceMemoryUsage();
            if (used + est_bytes > (vram_bytes * usage_limit_pct) / 100ULL) {
                return false;
            }
        }
    }
    return true;
}

void Image::ReleaseScaledImage() {
    bool switched = false;
    if (True(flags & ImageFlagBits::Rescaled)) {
        flags &= ~ImageFlagBits::Rescaled;
        current_image = &Image::original_image;
        switched = true;
    }
    if (scaled_image) {
        switched = true;
    }
    for (auto& view : storage_image_views) {
        view.reset();
    }
    storage_image_views.resize(info.resources.levels);
    if (runtime) {
        runtime->DeferScaledImage(std::move(scaled_image), std::move(scale_view),
                                  std::move(scale_framebuffer));
    } else {
        scale_framebuffer.reset();
        scale_view.reset();
        scaled_image.reset();
    }
    scaled_extent = {};
    has_scaled = false;
    if (switched) {
        ++image_generation;
        descriptor_generation = NextDescriptorResourceGeneration();
        BumpDescriptorResourceEpoch();
    }
}

bool Image::ScaleUp(bool ignore) {
    if (!runtime) {
        return false;
    }
    const auto& resolution = runtime->resolution;
    if (!resolution.active) {
        return false;
    }
    if (True(flags & ImageFlagBits::Rescaled)) {
        return false;
    }
    ASSERT(info.type != ImageType::Linear);
    if (!info.rescaleable) {
        return false;
    }
    const bool is_2d = info.type == ImageType::e2D;
    const u32 scaled_width = resolution.ScaleUp(info.size.width);
    const u32 scaled_height = is_2d ? resolution.ScaleUp(info.size.height) : info.size.height;
    if (!runtime->CanScaleExtent(info.size.width, info.size.height, is_2d)) {
        flags |= ImageFlagBits::RescaleFailed;
        return false;
    }
    if (scaled_image && (scaled_extent.width != scaled_width || scaled_extent.height != scaled_height)) {
        ReleaseScaledImage();
    }
    if (!scaled_image) {
        auto scaled_info = info;
        scaled_info.size.width = scaled_width;
        scaled_info.size.height = scaled_height;
        try {
            scaled_image = MakeImage(runtime->device, runtime->memory_allocator, scaled_info,
                                     AstcViewFormats(*runtime, scaled_info),
                                     AstcHostFormat(*runtime, scaled_info));
            scaled_extent = {scaled_width, scaled_height};
            ignore = false;
        } catch (const vk::Exception& e) {
            LOG_WARNING(Render_Vulkan,
                        "ScaleUp allocation failed for {}x{} -> {}x{} ({}); staying at 1X",
                        info.size.width, info.size.height, scaled_width, scaled_height, e.what());
            scaled_image.reset();
            scaled_extent = {};
            has_scaled = false;
            flags |= ImageFlagBits::RescaleFailed;
            return false;
        }
    }
    flags |= ImageFlagBits::Rescaled;
    has_scaled = true;
    current_image = &Image::scaled_image;
    ++image_generation;
    storage_image_views.clear();
    storage_image_views.resize(info.resources.levels);
    descriptor_generation = NextDescriptorResourceGeneration();
    BumpDescriptorResourceEpoch();
    if (ignore) {
        return true;
    }
    if (aspect_mask == 0) {
        aspect_mask = ImageAspectMask(info.format);
    }
    if (NeedsScaleHelper()) {
        const bool success = BlitScaleHelper(true);
        if (!success) {
            flags &= ~ImageFlagBits::Rescaled;
            current_image = &Image::original_image;
            ++image_generation;
            ReleaseScaledImage();
            descriptor_generation = NextDescriptorResourceGeneration();
            BumpDescriptorResourceEpoch();
            return false;
        }
        return true;
    } else {
        BlitScale(*scheduler, *original_image, *scaled_image, info, aspect_mask, scaled_extent, true);
    }
    return true;
}

bool Image::ScaleDown(bool ignore) {
    if (!runtime) {
        return false;
    }
    if (False(flags & ImageFlagBits::Rescaled)) {
        return false;
    }
    ASSERT(info.type != ImageType::Linear);
    flags &= ~ImageFlagBits::Rescaled;
    current_image = &Image::original_image;
    ++image_generation;
    storage_image_views.clear();
    storage_image_views.resize(info.resources.levels);
    descriptor_generation = NextDescriptorResourceGeneration();
    BumpDescriptorResourceEpoch();
    if (ignore || !scaled_image || scaled_extent.width == 0 || scaled_extent.height == 0) {
        return true;
    }
    if (aspect_mask == 0) {
        aspect_mask = ImageAspectMask(info.format);
    }
    if (NeedsScaleHelper()) {
        (void)BlitScaleHelper(false);
        current_image = &Image::original_image;
        return true;
    } else {
        BlitScale(*scheduler, *scaled_image, *original_image, info, aspect_mask, scaled_extent, false);
    }
    return true;
}

bool Image::BlitScaleHelper(bool scale_up) {
    using namespace VideoCommon;
    static constexpr auto BLIT_OPERATION = Tegra::Engines::Fermi2D::Operation::SrcCopy;
    const bool is_color{aspect_mask == VK_IMAGE_ASPECT_COLOR_BIT};
    const bool is_bilinear{is_color && !IsPixelFormatInteger(info.format)};
    const auto operation = is_bilinear ? Tegra::Engines::Fermi2D::Filter::Bilinear
                                       : Tegra::Engines::Fermi2D::Filter::Point;

    const bool is_2d = info.type == ImageType::e2D;
    const auto& resolution = runtime->resolution;
    const u32 scaled_width = scaled_extent.width > 0 ? scaled_extent.width : resolution.ScaleUp(info.size.width);
    const u32 scaled_height = scaled_extent.height > 0 ? scaled_extent.height : (is_2d ? resolution.ScaleUp(info.size.height) : info.size.height);

    if (!normal_view) {
        const auto prev_image = current_image;
        current_image = &Image::original_image;
        const auto view_info = ImageViewInfo(ImageViewType::e2D, info.format);
        normal_view = std::make_unique<ImageView>(*runtime, view_info, NULL_IMAGE_ID, *this);
        current_image = prev_image;
    }
    if (!scale_view) {
        const auto prev_image = current_image;
        current_image = &Image::scaled_image;
        const auto view_info = ImageViewInfo(ImageViewType::e2D, info.format);
        scale_view = std::make_unique<ImageView>(*runtime, view_info, NULL_IMAGE_ID, *this);
        current_image = prev_image;
    }

    const auto [samples_x, samples_y] = VideoCommon::SamplesLog2(info.num_samples);
    const u32 src_width = (scale_up ? info.size.width : scaled_width) >> samples_x;
    const u32 src_height = (scale_up ? info.size.height : scaled_height) >> samples_y;
    const u32 dst_width = (scale_up ? scaled_width : info.size.width) >> samples_x;
    const u32 dst_height = (scale_up ? scaled_height : info.size.height) >> samples_y;
    const Region2D src_region{
        .start = {0, 0},
        .end = {s32(src_width), s32(src_height)},
    };
    const Region2D dst_region{
        .start = {0, 0},
        .end = {s32(dst_width), s32(dst_height)},
    };
    const VkExtent2D extent{
        .width = dst_width,
        .height = dst_height,
    };

    ImageView* const dst_view = scale_up ? scale_view.get() : normal_view.get();
    ImageView& src_view = scale_up ? *normal_view : *scale_view;
    std::optional<Framebuffer>& blit_framebuffer = scale_up ? scale_framebuffer : normal_framebuffer;

    if (aspect_mask == VK_IMAGE_ASPECT_COLOR_BIT) {
        if (!blit_framebuffer) {
            blit_framebuffer.emplace(*runtime, dst_view, nullptr, extent, scale_up);
        }
        if (info.num_samples > 1 && runtime->device.IsMsaaSupported()) {
            runtime->blit_image_helper.BlitColorMSAA(&*blit_framebuffer, src_view,
                dst_region, src_region);
        } else {
            runtime->blit_image_helper.BlitColor(&*blit_framebuffer, src_view,
                dst_region, src_region, operation, BLIT_OPERATION);
        }
    } else if (aspect_mask == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT) &&
               runtime->device.IsExtShaderStencilExportSupported()) {
        if (!blit_framebuffer) {
            blit_framebuffer.emplace(*runtime, nullptr, dst_view, extent, scale_up);
        }
        if (info.num_samples > 1 && runtime->device.IsMsaaSupported()) {
            runtime->blit_image_helper.ResolveDepthStencil(&*blit_framebuffer, src_view,
                dst_region, src_region);
        } else {
            runtime->blit_image_helper.BlitDepthStencil(&*blit_framebuffer, src_view,
                dst_region, src_region, operation, BLIT_OPERATION);
        }
    } else {
        // Device does not support scaling this format
        flags &= ~ImageFlagBits::Rescaled;
        current_image = &Image::original_image;
        LOG_WARNING(Render_Vulkan, "Device does not support scaling format {}", info.format);
        return false;
    }
    current_image = scale_up ? &Image::scaled_image : &Image::original_image;
    return true;
}

bool Image::NeedsScaleHelper() const {
    if (info.num_samples > 1 && runtime->device.IsMsaaSupported()) {
        return true;
    }
    const auto& device = runtime->device;
    static constexpr auto OPTIMAL_FORMAT = FormatType::Optimal;
    const auto vk_format =
        MaxwellToVK::SurfaceFormat(device, OPTIMAL_FORMAT, false, info.format).format;
    const auto blit_usage = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
    const bool needs_blit_helper = !device.IsFormatSupported(vk_format, blit_usage, OPTIMAL_FORMAT);
    return needs_blit_helper;
}

ImageView::ImageView(TextureCacheRuntime& runtime, const VideoCommon::ImageViewInfo& info,
                     ImageId image_id_, Image& image)
    : VideoCommon::ImageViewBase{info, image.info, image_id_, image.gpu_addr},
      device{&runtime.device}, runtime_ptr{&runtime}, cached_view_info{info},
      samples(runtime.device.ClampSampleCount(ConvertSampleCount(image.info.num_samples))) {
    RebuildViews(image);
}

void ImageView::SyncWithImage(Image& image) {
    if (runtime_ptr == nullptr || IsBuffer() || !image_id) {
        return;
    }
    const u32 gen = image.CurrentImageGeneration();
    if (cached_image_generation != gen || image_handle != image.Handle()) [[unlikely]] {
        RebuildViews(image);
    }
}

void ImageView::RebuildViews(Image& image) {
    using Shader::TextureType;

    for (auto& view : image_views) {
        view.reset();
    }
    storage_views.reset();
    typeless_storage_view.reset();
    depth_view.reset();
    depth_2d_view.reset();
    stencil_view.reset();
    color_view.reset();
    render_target = VK_NULL_HANDLE;

    image_handle = image.Handle();
    cached_image_generation = image.CurrentImageGeneration();
    descriptor_generation = NextDescriptorResourceGeneration();
    BumpDescriptorResourceEpoch();

    auto& runtime = *runtime_ptr;
    const auto& info = cached_view_info;
    const VkImageAspectFlags aspect_mask = ImageViewAspectMask(info);
    std::array<SwizzleSource, 4> swizzle{
        SwizzleSource::R,
        SwizzleSource::G,
        SwizzleSource::B,
        SwizzleSource::A,
    };
    if (!info.IsRenderTarget()) {
        swizzle = info.Swizzle();
        TryTransformSwizzleIfNeeded(format, swizzle,
                        device->MustEmulateBGR565(),
                        !device->IsExt4444FormatsSupported());
        if ((aspect_mask & (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)) != 0) {
            runtime.render_pass_cache.NotifyDepthImageRead(image_handle);
            std::ranges::transform(swizzle, swizzle.begin(), ConvertGreenRed);
            SanitizeDepthStencilSwizzle(swizzle, device->SupportsDepthStencilSwizzleOne());
        }
    }
    auto format_info = MaxwellToVK::SurfaceFormat(*device, FormatType::Optimal, true, format);
    if (IsEtc2TranscodedBcn(runtime, image.info)) {
        if (const auto etc2_fmt = Etc2VkFormatForBcn(format)) {
            format_info.format = *etc2_fmt;
        } else if (const auto img_etc2_fmt = Etc2VkFormatForBcn(image.info.format)) {
            format_info.format = *img_etc2_fmt;
        }
    } else if (IsOpaqueBc1Astc(runtime, image.info) && IsPixelFormatASTC(format)) {
        format_info.format = VideoCore::Surface::IsPixelFormatSRGB(format)
                                 ? VK_FORMAT_BC1_RGBA_SRGB_BLOCK
                                 : VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
    } else if (IsSelectiveBc3Astc(runtime, image.info) && IsPixelFormatASTC(format)) {
        format_info.format = VideoCore::Surface::IsPixelFormatSRGB(format)
                                 ? VK_FORMAT_BC3_SRGB_BLOCK
                                 : VK_FORMAT_BC3_UNORM_BLOCK;
    }
    if (device->ApiVersion() >= VK_API_VERSION_1_3) {
        const VkFormatProperties3 properties3 =
            device->GetPhysical().GetFormatProperties3(format_info.format);
        supports_depth_comparison =
            (properties3.optimalTilingFeatures &
             VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_DEPTH_COMPARISON_BIT) != 0;
        supports_minmax_filter = (properties3.optimalTilingFeatures &
                                  VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_FILTER_MINMAX_BIT) != 0;
    } else {
        supports_depth_comparison = true;
        supports_minmax_filter =
            (device->GetPhysical().GetFormatProperties(format_info.format).optimalTilingFeatures &
             VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_MINMAX_BIT) != 0;
    }
    requires_border_color_format = NeedsExplicitBorderColorFormat(format_info.format);
    swizzle_mapping = VkComponentMapping{
        .r = ComponentSwizzle(swizzle[0]),
        .g = ComponentSwizzle(swizzle[1]),
        .b = ComponentSwizzle(swizzle[2]),
        .a = ComponentSwizzle(swizzle[3]),
    };

    has_identity_swizzle = swizzle[0] == SwizzleSource::R && swizzle[1] == SwizzleSource::G &&
                           swizzle[2] == SwizzleSource::B && swizzle[3] == SwizzleSource::A;
    const VkImageUsageFlags requested_view_usage = ImageUsageFlags(runtime.device, format_info, format);
    const VkImageUsageFlags image_usage = image.UsageFlags();
    const VkImageUsageFlags clamped_view_usage = requested_view_usage & image_usage;
    const VkImageViewUsageCreateInfo image_view_usage{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO,
        .pNext = nullptr,
        .usage = clamped_view_usage,
    };
    const VkImageViewASTCDecodeModeEXT astc_decode_mode{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_ASTC_DECODE_MODE_EXT,
        .pNext = &image_view_usage,
        .decodeMode = VK_FORMAT_R8G8B8A8_UNORM,
    };
    const void* view_next = &image_view_usage;
    if (device->IsExtAstcDecodeModeSupported() && IsLdrAstcFormat(format_info.format)) {
        view_next = &astc_decode_mode;
    }
    const VkImageViewCreateInfo create_info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .pNext = view_next,
        .flags = 0,
        .image = image.Handle(),
        .viewType = VkImageViewType{},
        .format = format_info.format,
        .components = swizzle_mapping,
        .subresourceRange = MakeSubresourceRange(aspect_mask, info.range),
    };
    const auto create = [&](TextureType tex_type, std::optional<u32> num_layers) {
        VkImageViewCreateInfo ci{create_info};
        ci.viewType = ImageViewType(tex_type);
        if (num_layers) {
            ci.subresourceRange.layerCount = *num_layers;
        }
        vk::ImageView handle = device->GetLogical().CreateImageView(ci);
        if (device->HasDebuggingToolAttached()) {
            handle.SetObjectNameEXT(VideoCommon::Name(*this, gpu_addr).c_str());
        }
        image_views[static_cast<size_t>(tex_type)] = std::move(handle);
    };
    switch (info.type) {
    case VideoCommon::ImageViewType::e1D:
    case VideoCommon::ImageViewType::e1DArray:
        create(TextureType::Color1D, 1);
        create(TextureType::ColorArray1D, std::nullopt);
        render_target = Handle(TextureType::ColorArray1D);
        break;
    case VideoCommon::ImageViewType::e2D:
    case VideoCommon::ImageViewType::e2DArray:
    case VideoCommon::ImageViewType::Rect:
        create(TextureType::Color2D, 1);
        create(TextureType::ColorArray2D, std::nullopt);
        render_target = Handle(Shader::TextureType::ColorArray2D);
        break;
    case VideoCommon::ImageViewType::e3D:
        create(TextureType::Color3D, std::nullopt);
        render_target = Handle(Shader::TextureType::Color3D);
        break;
    case VideoCommon::ImageViewType::Cube:
    case VideoCommon::ImageViewType::CubeArray:
        create(TextureType::ColorCube, 6);
        create(TextureType::ColorArrayCube, std::nullopt);
        break;
    case VideoCommon::ImageViewType::Buffer:
        LOG_WARNING(Render_Vulkan, "Unexpected ImageViewType::Buffer in ImageView constructor");
        break;
    }
}

ImageView::ImageView(TextureCacheRuntime& runtime, const VideoCommon::ImageViewInfo& info, ImageId image_id_, Image& image, const SlotVector<Image>& slot_imgs)
    : ImageView{runtime, info, image_id_, image}
{
    slot_images = &slot_imgs;
}

ImageView::ImageView(TextureCacheRuntime& runtime, const VideoCommon::ImageInfo& info,
                     const VideoCommon::ImageViewInfo& view_info, GPUVAddr gpu_addr_)
    : VideoCommon::ImageViewBase{info, view_info, gpu_addr_},
      buffer_size{static_cast<u32>((std::min<u64>)(VideoCommon::CalculateGuestSizeInBytes(info),
                                                    std::numeric_limits<u32>::max()))} {}

ImageView::ImageView(TextureCacheRuntime& runtime, const VideoCommon::NullImageViewParams& params)
    : VideoCommon::ImageViewBase{params}, device{&runtime.device} {
    if (device->HasNullDescriptor()) {
        return;
    }

    // Handle fallback for devices without nullDescriptor
    ImageInfo info{};
    info.format = PixelFormat::A8B8G8R8_UNORM;

    null_image = MakeImage(*device, runtime.memory_allocator, info, {});
    image_handle = *null_image;
    for (u32 i = 0; i < Shader::NUM_TEXTURE_TYPES; i++) {
        image_views[i] = MakeView(VK_FORMAT_A8B8G8R8_UNORM_PACK32, VK_IMAGE_ASPECT_COLOR_BIT);
    }
}

ImageView::~ImageView() {
    if (image_handle != VK_NULL_HANDLE || render_target != VK_NULL_HANDLE ||
        depth_view || stencil_view || color_view || typeless_storage_view) {
        BumpDescriptorResourceEpoch();
    }
}

VkImageView ImageView::DepthView() {
    if (!image_handle) {
        return VK_NULL_HANDLE;
    }
    if (runtime_ptr != nullptr) {
        runtime_ptr->render_pass_cache.NotifyDepthImageRead(image_handle);
    }
    if (depth_view) {
        return *depth_view;
    }
    const auto& info = MaxwellToVK::SurfaceFormat(*device, FormatType::Optimal, true, format);
    depth_view = MakeView(info.format, VK_IMAGE_ASPECT_DEPTH_BIT);
    return *depth_view;
}

VkImageView ImageView::Depth2DView() {
    if (!image_handle) {
        return VK_NULL_HANDLE;
    }
    if (runtime_ptr != nullptr) {
        runtime_ptr->render_pass_cache.NotifyDepthImageRead(image_handle);
    }
    if (depth_2d_view) {
        return *depth_2d_view;
    }
    const auto& info = MaxwellToVK::SurfaceFormat(*device, FormatType::Optimal, true, format);
    depth_2d_view = MakeView(info.format, VK_IMAGE_ASPECT_DEPTH_BIT, Shader::TextureType::Color2D);
    return *depth_2d_view;
}

VkImageView ImageView::StencilView() {
    if (!image_handle) {
        return VK_NULL_HANDLE;
    }
    if (runtime_ptr != nullptr) {
        runtime_ptr->render_pass_cache.NotifyDepthImageRead(image_handle);
    }
    if (stencil_view) {
        return *stencil_view;
    }
    const auto& info = MaxwellToVK::SurfaceFormat(*device, FormatType::Optimal, true, format);
    stencil_view = MakeView(info.format, VK_IMAGE_ASPECT_STENCIL_BIT);
    return *stencil_view;
}

VkImageView ImageView::ColorView() {
    if (!image_handle) {
        return VK_NULL_HANDLE;
    }
    if (color_view) {
        return *color_view;
    }
    color_view = MakeView(VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT);
    return *color_view;
}

VkImageView ImageView::StorageView(Shader::TextureType texture_type,
                                   Shader::ImageFormat image_format) {
    if (image_handle) {
        if (image_format == Shader::ImageFormat::Typeless) {
            if (!typeless_storage_view) {
                auto info = MaxwellToVK::SurfaceFormat(*device, FormatType::Optimal, true, format);
                typeless_storage_view = MakeView(info.format, VK_IMAGE_ASPECT_COLOR_BIT, texture_type);
            }
            return *typeless_storage_view;
        }
        const bool is_signed = image_format == Shader::ImageFormat::R8_SINT
            || image_format == Shader::ImageFormat::R16_SINT;
        if (!storage_views)
            storage_views.emplace();
        auto& views{is_signed ? storage_views->signeds : storage_views->unsigneds};
        auto& view{views[size_t(texture_type)]};
        if (!view)
            view = MakeView(Format(image_format), VK_IMAGE_ASPECT_COLOR_BIT, texture_type);
        return *view;
    }
    return VK_NULL_HANDLE;
}

bool ImageView::IsRescaled() const noexcept {
    return (*slot_images)[image_id].IsRescaled();
}

vk::ImageView ImageView::MakeView(VkFormat vk_format, VkImageAspectFlags aspect_mask,
                                  std::optional<Shader::TextureType> texture_type) {
    VkImageViewType view_type = ImageViewType(type);
    VkImageSubresourceRange subresource_range = MakeSubresourceRange(aspect_mask, range);
    if (texture_type) {
        view_type = ImageViewType(*texture_type);
        switch (view_type) {
        case VK_IMAGE_VIEW_TYPE_1D_ARRAY:
        case VK_IMAGE_VIEW_TYPE_2D_ARRAY:
        case VK_IMAGE_VIEW_TYPE_CUBE_ARRAY:
            break;
        default:
            subresource_range.layerCount = 1;
            break;
        }
    }
    return device->GetLogical().CreateImageView({
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .image = image_handle,
        .viewType = view_type,
        .format = vk_format,
        .components{
            .r = VK_COMPONENT_SWIZZLE_IDENTITY,
            .g = VK_COMPONENT_SWIZZLE_IDENTITY,
            .b = VK_COMPONENT_SWIZZLE_IDENTITY,
            .a = VK_COMPONENT_SWIZZLE_IDENTITY,
        },
        .subresourceRange = subresource_range,
    });
}

CustomBorderColorBudget::~CustomBorderColorBudget() {
    Release();
}

CustomBorderColorBudget::CustomBorderColorBudget(CustomBorderColorBudget&& rhs) noexcept
    : device_ptr{std::exchange(rhs.device_ptr, nullptr)}, held{std::exchange(rhs.held, 0)} {}

CustomBorderColorBudget& CustomBorderColorBudget::operator=(
    CustomBorderColorBudget&& rhs) noexcept {
    if (this != &rhs) {
        Release();
        device_ptr = std::exchange(rhs.device_ptr, nullptr);
        held = std::exchange(rhs.held, 0);
    }
    return *this;
}

bool CustomBorderColorBudget::TryAcquire(const Device& device, size_t count) {
    if (!device.TryReserveCustomBorderColorSamplers(count)) {
        return false;
    }
    device_ptr = &device;
    held += count;
    return true;
}

void CustomBorderColorBudget::Release() noexcept {
    if (device_ptr != nullptr) {
        device_ptr->ReleaseCustomBorderColorSamplers(held);
    }
    device_ptr = nullptr;
    held = 0;
}

Sampler::Sampler(TextureCacheRuntime& runtime, const Tegra::Texture::TSCEntry& tsc) {
    const auto& device = runtime.device;
    device_ptr = &device;
    border_color = tsc.BorderColor();
    srgb_border_color = tsc.SrgbBorderColor();

    const f32 device_max_anisotropy =
        device.IsSamplerAnisotropySupported() ? (std::min)(16.0f, device.GetMaxSamplerAnisotropy()) : 1.0f;
    const f32 max_anisotropy = std::clamp(tsc.MaxAnisotropy(), 1.0f, device_max_anisotropy);
    default_anisotropy = std::clamp(static_cast<f32>(1U << tsc.max_anisotropy), 1.0f, device_max_anisotropy);

    const VkFilter mag_filter{MaxwellToVK::Sampler::Filter(tsc.mag_filter)};
    const VkFilter min_filter{MaxwellToVK::Sampler::Filter(tsc.min_filter)};
    const VkSamplerMipmapMode mipmap_mode{MaxwellToVK::Sampler::MipmapMode(tsc.mipmap_filter)};

    const VkSamplerAddressMode wrap_u{
        MaxwellToVK::Sampler::WrapMode(device, tsc.wrap_u, tsc.mag_filter)};
    const VkSamplerAddressMode wrap_v{
        MaxwellToVK::Sampler::WrapMode(device, tsc.wrap_v, tsc.mag_filter)};
    const VkSamplerAddressMode wrap_p{
        MaxwellToVK::Sampler::WrapMode(device, tsc.wrap_p, tsc.mag_filter)};
    const bool samples_border = wrap_u == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER ||
                                wrap_v == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER ||
                                wrap_p == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;

    reduction_mode = MaxwellToVK::SamplerReduction(tsc.reduction_filter);

    has_added_anisotropy = max_anisotropy > default_anisotropy;
    has_linear_filtering = mag_filter == VK_FILTER_LINEAR || min_filter == VK_FILTER_LINEAR ||
                           mipmap_mode == VK_SAMPLER_MIPMAP_MODE_LINEAR;
    has_depth_comparison = tsc.depth_compare_enabled != 0;
    has_minmax_reduction = reduction_mode != VK_SAMPLER_REDUCTION_MODE_WEIGHTED_AVERAGE_EXT;
    has_srgb_border_color = tsc.srgb_conversion != 0 && srgb_border_color != border_color;
    if (has_minmax_reduction && !device.IsExtSamplerFilterMinmaxSupported()) {
        LOG_WARNING(Render_Vulkan, "VK_EXT_sampler_filter_minmax is required");
        has_minmax_reduction = false;
    }
    has_custom_border_colors = samples_border && device.IsCustomBorderColorUsable();
    needs_swizzle_mapping = has_custom_border_colors && device.NeedsBorderColorSwizzleMapping();

    if (has_custom_border_colors && GPU::Logging::IsActive()) {
        GPU::Logging::GPULogger::GetInstance().LogExtensionUsage(
            "VK_EXT_custom_border_color", "Sampler::Sampler");
    }
    if (device.IsExtBorderColorSwizzleSupported() && GPU::Logging::IsActive()) {
        GPU::Logging::GPULogger::GetInstance().LogExtensionUsage(
            "VK_EXT_border_color_swizzle", "Sampler::Sampler");
    }

    f32 min_lod = 0.0f;
    f32 max_lod = 0.25f;
    if (tsc.mipmap_filter != TextureMipmapFilter::None) {
        min_lod = tsc.MinLod();
        max_lod = tsc.MaxLod();
    }
    f32 effective_lod_bias = tsc.LodBias();
    if (Settings::values.resolution_info.up_factor > 1.0f && tsc.mipmap_filter != TextureMipmapFilter::None) {
        const f32 max_bias = device.GetPhysical().GetProperties().limits.maxSamplerLodBias;
        const f32 scale_bias = -0.5f * std::log2(Settings::values.resolution_info.up_factor);
        effective_lod_bias = std::clamp(effective_lod_bias + scale_bias, -max_bias, max_bias);
    }
    base_ci = VkSamplerCreateInfo{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .magFilter = mag_filter,
        .minFilter = min_filter,
        .mipmapMode = mipmap_mode,
        .addressModeU = wrap_u,
        .addressModeV = wrap_v,
        .addressModeW = wrap_p,
        .mipLodBias = effective_lod_bias,
        .anisotropyEnable = static_cast<VkBool32>(device.IsSamplerAnisotropySupported() && max_anisotropy > 1.0f),
        .maxAnisotropy = max_anisotropy,
        .compareEnable = static_cast<VkBool32>(tsc.depth_compare_enabled),
        .compareOp = MaxwellToVK::Sampler::DepthCompareFunction(tsc.depth_compare_func),
        .minLod = min_lod,
        .maxLod = max_lod,
        .borderColor = VK_BORDER_COLOR_FLOAT_CUSTOM_EXT,
        .unnormalizedCoordinates = VK_FALSE,
    };
    variants.reserve(1);
    Emplace(VariantKey{});
}

Sampler::VariantKey Sampler::MakeKey(const ImageView& image_view, bool is_depth) const noexcept {
    VariantKey key{};
    key.reduce_anisotropy = has_added_anisotropy && !image_view.SupportsAnisotropy();
    key.force_nearest = has_linear_filtering && IsPixelFormatInteger(image_view.format);
    key.drop_reduction = has_minmax_reduction && !image_view.SupportsMinmaxFilter();
    key.drop_custom_border = has_custom_border_colors && image_view.RequiresBorderColorFormat();
    key.srgb_border = has_srgb_border_color && IsPixelFormatSRGB(image_view.format);
    if (needs_swizzle_mapping && !key.drop_custom_border && !image_view.HasIdentitySwizzle()) {
        const VkComponentMapping& mapping = image_view.Swizzle();
        key.swizzle = {mapping.r, mapping.g, mapping.b, mapping.a};
    }
    return key;
}

VkSampler Sampler::Find(const VariantKey& key) const noexcept {
    const auto it = std::ranges::find(variants, key, &Variant::key);
    if (it == variants.end()) {
        return VK_NULL_HANDLE;
    }
    return *it->sampler;
}

VkSampler Sampler::Emplace(VariantKey key) {
    bool custom_border = has_custom_border_colors && !key.drop_custom_border;
    if (custom_border && !custom_border_color_budget.TryAcquire(*device_ptr, 1)) {
        static bool warned_budget = false;
        if (!warned_budget) {
            warned_budget = true;
        }
        custom_border = false;
        key.drop_custom_border = true;
        key.swizzle = {};
        if (const VkSampler existing = Find(key); existing != VK_NULL_HANDLE) {
            return existing;
        }
    }

    std::array<float, 4> color = border_color;
    if (key.srgb_border) {
        color = srgb_border_color;
    }
    const VkSamplerCustomBorderColorCreateInfoEXT border_ci{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CUSTOM_BORDER_COLOR_CREATE_INFO_EXT,
        .pNext = nullptr,
        .customBorderColor = std::bit_cast<VkClearColorValue>(color),
        .format = VK_FORMAT_UNDEFINED,
    };
    const VkSamplerBorderColorComponentMappingCreateInfoEXT mapping_ci{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_BORDER_COLOR_COMPONENT_MAPPING_CREATE_INFO_EXT,
        .pNext = &border_ci,
        .components{key.swizzle[0], key.swizzle[1], key.swizzle[2], key.swizzle[3]},
        .srgb = VK_FALSE,
    };
    const void* chain = nullptr;
    if (custom_border) {
        chain = &border_ci;
        if (key.HasSwizzle()) {
            chain = &mapping_ci;
        }
    }
    const VkSamplerReductionModeCreateInfoEXT reduction_ci{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_REDUCTION_MODE_CREATE_INFO_EXT,
        .pNext = chain,
        .reductionMode = reduction_mode,
    };
    if (has_minmax_reduction && !key.drop_reduction) {
        chain = &reduction_ci;
    }

    VkSamplerCreateInfo create_info = base_ci;
    create_info.pNext = chain;
    if (key.force_nearest) {
        create_info.magFilter = VK_FILTER_NEAREST;
        create_info.minFilter = VK_FILTER_NEAREST;
        create_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        create_info.anisotropyEnable = VK_FALSE;
        create_info.maxAnisotropy = 1.0f;
    } else if (key.reduce_anisotropy) {
        create_info.anisotropyEnable = static_cast<VkBool32>(default_anisotropy > 1.0f);
        create_info.maxAnisotropy = default_anisotropy;
    }
    if (!custom_border) {
        create_info.borderColor = ConvertBorderColor(color);
    }
    variants.push_back(Variant{
        .key = key,
        .sampler = device_ptr->GetLogical().CreateSampler(create_info),
    });
    return *variants.back().sampler;
}

Sampler::~Sampler() {
    if (!variants.empty()) {
        BumpDescriptorResourceEpoch();
    }
}

VkSampler Sampler::HandleFor(const ImageView& image_view, bool is_depth) {
    VariantKey key = MakeKey(image_view, is_depth);
    if (!variants.empty() && variants[0].key == key) [[likely]] {
        return *variants[0].sampler;
    }
    if (variants.size() >= MAX_VARIANTS) {
        key.srgb_border = false;
        key.swizzle = {};
    }
    if (const VkSampler existing = Find(key); existing != VK_NULL_HANDLE) {
        return existing;
    }
    return Emplace(key);
}

Framebuffer::Framebuffer(TextureCacheRuntime& runtime, std::span<ImageView*, NUM_RT> color_buffers,
                         ImageView* depth_buffer, const VideoCommon::RenderTargets& key)
    : render_area{VkExtent2D{
          .width = key.size.width,
          .height = key.size.height,
      }} {
    CreateFramebuffer(runtime, color_buffers, depth_buffer, key.is_rescaled);
    if (runtime.device.HasDebuggingToolAttached()) {
        framebuffer.SetObjectNameEXT(VideoCommon::Name(key).c_str());
    }
}

Framebuffer::Framebuffer(TextureCacheRuntime& runtime, ImageView* color_buffer,
                         ImageView* depth_buffer, VkExtent2D extent, bool is_rescaled_)
    : render_area{extent} {
    std::array<ImageView*, NUM_RT> color_buffers{color_buffer};
    CreateFramebuffer(runtime, color_buffers, depth_buffer, is_rescaled_);
}

Framebuffer::~Framebuffer() = default;

void Framebuffer::CreateFramebuffer(TextureCacheRuntime& runtime,
                                    std::span<ImageView*, NUM_RT> color_buffers,
                                    ImageView* depth_buffer, bool is_rescaled_) {
    boost::container::small_vector<VkImageView, NUM_RT + 1> attachments;
    RenderPassKey renderpass_key{};
    const bool is_s2 = Settings::IsCurrentProgramSwitch2();
    s32 num_layers = is_s2 ? (std::numeric_limits<s32>::max)() : 1;
    const auto update_layers = [&](const ImageView* view) {
        const s32 att_layers = (std::max)(view->range.extent.layers, 1);
        num_layers = is_s2 ? (std::min)(num_layers, att_layers)
                           : (std::max)(num_layers, att_layers);
    };

    is_rescaled = is_rescaled_;
    const auto& resolution = runtime.resolution;

    u32 width = (std::numeric_limits<u32>::max)();
    u32 height = (std::numeric_limits<u32>::max)();
    for (size_t index = 0; index < NUM_RT; ++index) {
        const ImageView* const color_buffer = color_buffers[index];
        if (!color_buffer) {
            renderpass_key.color_formats[index] = PixelFormat::Invalid;
            continue;
        }
        width = (std::min)(width, is_rescaled ? resolution.ScaleUp(color_buffer->size.width)
                                            : color_buffer->size.width);
        height = (std::min)(height, is_rescaled ? resolution.ScaleUp(color_buffer->size.height)
                                              : color_buffer->size.height);
        attachments.push_back(color_buffer->RenderTarget());
        renderpass_key.color_formats[index] = color_buffer->format;
        update_layers(color_buffer);
        images[num_images] = color_buffer->ImageHandle();
        image_ranges[num_images] = MakeSubresourceRange(color_buffer);
        rt_map[index] = num_images;
        samples = color_buffer->Samples();
        ++num_images;
    }
    const size_t num_colors = attachments.size();
    if (depth_buffer) {
        width = (std::min)(width, is_rescaled ? resolution.ScaleUp(depth_buffer->size.width)
                                            : depth_buffer->size.width);
        height = (std::min)(height, is_rescaled ? resolution.ScaleUp(depth_buffer->size.height)
                                              : depth_buffer->size.height);
        attachments.push_back(depth_buffer->RenderTarget());
        renderpass_key.depth_format = depth_buffer->format;
        update_layers(depth_buffer);
        images[num_images] = depth_buffer->ImageHandle();
        const VkImageSubresourceRange subresource_range = MakeSubresourceRange(depth_buffer);
        image_ranges[num_images] = subresource_range;
        samples = depth_buffer->Samples();
        ++num_images;
        has_depth = (subresource_range.aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT) != 0;
        has_stencil = (subresource_range.aspectMask & VK_IMAGE_ASPECT_STENCIL_BIT) != 0;
    } else {
        renderpass_key.depth_format = PixelFormat::Invalid;
    }
    if (num_layers == (std::numeric_limits<s32>::max)()) {
        num_layers = 1;
    }
    layers = static_cast<u32>((std::max)(num_layers, 1));
    renderpass_key.samples = samples;
    const bool do_resolve_color =
        samples != VK_SAMPLE_COUNT_1_BIT && num_colors > 0 && runtime.device.IsTiler();
    renderpass_key.resolve_color = do_resolve_color;

    const bool preserve_gbuffer =
        Settings::values.enable_panvk_gbuffer_fix.GetValue() || runtime.device.IsPanvk();
    discard_msaa_color =
        !preserve_gbuffer && ENABLE_MSAA_RESOLVE_CONSUME && ENABLE_MSAA_COLOR_DISCARD &&
        do_resolve_color;

    renderpass = runtime.render_pass_cache.Get(renderpass_key);
    render_pass_key = renderpass_key;
    render_pass_cache = &runtime.render_pass_cache;
    render_area.width = (std::min)(render_area.width, width);
    render_area.height = (std::min)(render_area.height, height);
    if (is_s2) {
        render_area.width = (std::max)(render_area.width, 1U);
        render_area.height = (std::max)(render_area.height, 1U);
    }

    if (do_resolve_color) {
        for (size_t index = 0; index < NUM_RT; ++index) {
            const PixelFormat format = renderpass_key.color_formats[index];
            if (format == PixelFormat::Invalid) {
                continue;
            }
            const VkFormat vk_format =
                MaxwellToVK::SurfaceFormat(runtime.device, FormatType::Optimal, true, format).format;
            if (ENABLE_MSAA_RESOLVE_CONSUME) {
                const VkImage msaa_image = images[rt_map[index]];
                attachments.push_back(runtime.GetOrCreateResolveShadow(msaa_image, vk_format,
                                                                       render_area, layers));
                continue;
            }
            VkImageCreateInfo resolve_ci{
                .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = nullptr, .flags = 0,
                .imageType = VK_IMAGE_TYPE_2D, .format = vk_format,
                .extent = {render_area.width, render_area.height, 1}, .mipLevels = 1,
                .arrayLayers = layers, .samples = VK_SAMPLE_COUNT_1_BIT,
                .tiling = VK_IMAGE_TILING_OPTIMAL,
                .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                         VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .queueFamilyIndexCount = 0,
                .pQueueFamilyIndices = nullptr, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            };
            vk::Image resolve_image = runtime.memory_allocator.CreateImage(resolve_ci);
            vk::ImageView resolve_view =
                runtime.device.GetLogical().CreateImageView(VkImageViewCreateInfo{
                    .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .pNext = nullptr, .flags = 0,
                    .image = *resolve_image,
                    .viewType = layers > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D,
                    .format = vk_format, .components{},
                    .subresourceRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers},
                });
            attachments.push_back(*resolve_view);
            resolve_images.push_back(std::move(resolve_image));
            resolve_image_views.push_back(std::move(resolve_view));
        }
    }

    num_color_buffers = static_cast<u32>(num_colors);
    framebuffer = runtime.device.GetLogical().CreateFramebuffer({
        .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .renderPass = renderpass,
        .attachmentCount = static_cast<u32>(attachments.size()),
        .pAttachments = attachments.data(),
        .width = render_area.width,
        .height = render_area.height,
        .layers = layers,
    });
}

VkRenderPass Framebuffer::RenderPassVariant(u32 color_clear_mask, bool depth_stencil_clear,
                                            u32 color_discard_mask, bool depth_stencil_discard) const {
    if (render_pass_cache != nullptr &&
        Settings::values.enable_panvk_gbuffer_fix.GetValue()) {
        color_discard_mask = 0;
        depth_stencil_discard = false;
    }
    if (color_clear_mask == 0 && !depth_stencil_clear && color_discard_mask == 0 && !depth_stencil_discard)
        return renderpass;
    RenderPassKey key = render_pass_key;
    key.color_clear_mask = color_clear_mask;
    key.depth_stencil_clear = depth_stencil_clear;
    key.color_discard_mask = color_discard_mask;
    key.depth_stencil_discard = depth_stencil_discard;
    return render_pass_cache->Get(key);
}

void TextureCacheRuntime::AccelerateImageUpload(
    Image& image, const StagingBufferRef& map,
    std::span<const VideoCommon::SwizzleParameters> swizzles,
    u32 z_start, u32 z_count) {

    if (IsPixelFormatASTC(image.info.format)) {
        image.ScaleDown(true);
        if (!astc_decoder_pass) {
            astc_decoder_pass.emplace(device, scheduler, descriptor_pool, staging_buffer_pool,
                                      compute_pass_descriptor_queue, memory_allocator);
        }
        return astc_decoder_pass->Assemble(image, map, swizzles);
    }

    if (Settings::values.gpu_unswizzle_enabled.GetValue() && !bl3d_unswizzle_pass) {
        bl3d_unswizzle_pass.emplace(device, scheduler, descriptor_pool,
                                    staging_buffer_pool, compute_pass_descriptor_queue);
    }

    if (!Settings::values.gpu_unswizzle_enabled.GetValue() || !bl3d_unswizzle_pass) {
        if (IsPixelFormatBCn(image.info.format) && image.info.type == ImageType::e3D) {
            LOG_WARNING(Render_Vulkan, "GPU unswizzle is disabled for BCn 3D texture");
        }
        return;
    }

    if (bl3d_unswizzle_pass && IsPixelFormatBCn(image.info.format) && image.info.type == ImageType::e3D && image.info.resources.levels == 1 && image.info.resources.layers == 1) {
        return bl3d_unswizzle_pass->Unswizzle(image, map, swizzles, z_start, z_count);
    }

    LOG_WARNING(Render_Vulkan, "Unsupported texture configuration for unswizzle pass");
}

void TextureCacheRuntime::TransitionImageLayout(Image& image) {
    if (!image.ExchangeInitialization()) {
        VkImageMemoryBarrier barrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_NONE,
            .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image.Handle(),
            .subresourceRange{
                .aspectMask = image.AspectMask(),
                .baseMipLevel = 0,
                .levelCount = VK_REMAINING_MIP_LEVELS,
                .baseArrayLayer = 0,
                .layerCount = VK_REMAINING_ARRAY_LAYERS,
            },
        };
        scheduler.RequestOutsideRenderPassOperationContext();
        scheduler.Record([barrier](vk::CommandBuffer cmdbuf) {
            cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER,
                                   vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER, 0, barrier);
        });
    }
}

} // namespace Vulkan
