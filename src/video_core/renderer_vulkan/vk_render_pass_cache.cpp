// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <ankerl/unordered_dense.h>

#include <boost/container/static_vector.hpp>

#include "common/settings.h"
#include "video_core/renderer_vulkan/maxwell_to_vk.h"
#include "video_core/renderer_vulkan/vk_render_pass_cache.h"
#include "video_core/surface.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {
namespace {
using VideoCore::Surface::PixelFormat;
using VideoCore::Surface::SurfaceType;

        constexpr SurfaceType GetSurfaceType(PixelFormat format) {
            switch (format) {
                // Depth formats
                case PixelFormat::D16_UNORM:
                case PixelFormat::D32_FLOAT:
                case PixelFormat::X8_D24_UNORM:
                    return SurfaceType::Depth;

                    // Stencil formats
                case PixelFormat::S8_UINT:
                    return SurfaceType::Stencil;

                    // Depth+Stencil formats
                case PixelFormat::D24_UNORM_S8_UINT:
                case PixelFormat::S8_UINT_D24_UNORM:
                case PixelFormat::D32_FLOAT_S8_UINT:
                    return SurfaceType::DepthStencil;

                    // Everything else is a color texture
                default:
                    return SurfaceType::ColorTexture;
            }
        }

        VkAttachmentDescription AttachmentDescription(const Device& device, PixelFormat format,
                                                      VkSampleCountFlagBits samples,
                                                      VkAttachmentLoadOp load_op,
                                                      VkAttachmentStoreOp store_op,
                                                      bool allow_undefined_initial = false) {
            using MaxwellToVK::SurfaceFormat;

            const SurfaceType surface_type = GetSurfaceType(format);
            const bool has_stencil = surface_type == SurfaceType::DepthStencil ||
                                     surface_type == SurfaceType::Stencil;
            const VkImageLayout initial_layout =
                (allow_undefined_initial && load_op == VK_ATTACHMENT_LOAD_OP_CLEAR)
                    ? VK_IMAGE_LAYOUT_UNDEFINED
                    : VK_IMAGE_LAYOUT_GENERAL;

            return {
                .flags = {},
                .format = SurfaceFormat(device, FormatType::Optimal, true, format).format,
                .samples = samples,
                .loadOp = load_op,
                .storeOp = store_op,
                .stencilLoadOp = has_stencil ? load_op : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                .stencilStoreOp = has_stencil ? store_op : VK_ATTACHMENT_STORE_OP_DONT_CARE,
                .initialLayout = initial_layout,
                .finalLayout = VK_IMAGE_LAYOUT_GENERAL,
            };
        }
    } // Anonymous namespace

RenderPassCache::RenderPassCache(const Device& device_) : device{&device_} {}

void RenderPassCache::NotifyDepthImageRead(VkImage image) {
    if (image == VK_NULL_HANDLE || device == nullptr || !device->IsTileBasedGpu()) {
        return;
    }
    std::scoped_lock lock{mutex};
    auto& entry = depth_history[image];
    entry.persistent = true;
    entry.consecutive_clears = 0;
}

void RenderPassCache::NotifyDepthLoadedWithoutClear(VkImage image) {
    if (image == VK_NULL_HANDLE || device == nullptr || !device->IsTileBasedGpu()) {
        return;
    }
    std::scoped_lock lock{mutex};
    auto& entry = depth_history[image];
    entry.persistent = true;
    entry.consecutive_clears = 0;
}

void RenderPassCache::NotifyImageDestroyed(VkImage image) {
    if (image == VK_NULL_HANDLE) {
        return;
    }
    std::scoped_lock lock{mutex};
    depth_history.erase(image);
}

bool RenderPassCache::PredictDepthDiscardOnClear(VkImage depth_image) {
    if (depth_image == VK_NULL_HANDLE || device == nullptr || !device->IsTileBasedGpu()) {
        return false;
    }
    if (Settings::values.enable_panvk_gbuffer_fix.GetValue() || device->IsPanvk() ||
        Settings::IsGPULevelHigh() || Settings::IsGPULevelExtreme()) {
        return false;
    }
    std::scoped_lock lock{mutex};
    auto& entry = depth_history[depth_image];
    if (entry.persistent) {
        return false;
    }
    if (entry.consecutive_clears < 4U) {
        ++entry.consecutive_clears;
    }
    // Require >= 2 clean clear-only passes without intervening loads/samples before discarding.
    return entry.consecutive_clears >= 2U;
}

VkRenderPass RenderPassCache::Get(const RenderPassKey& key) {
    std::scoped_lock lock{mutex};
    const auto [pair, is_new] = cache.try_emplace(key);
    if (!is_new) {
        return *pair->second;
    }
    const bool preserve_gbuffer =
        Settings::values.enable_panvk_gbuffer_fix.GetValue() || device->IsPanvk();
    // On mobile TBDR GPUs (Mali/Adreno/Xclipse) when feedback loops are handled outside the
    // render pass, use optimal subpass attachment layouts to unlock ARM AFBC / Qualcomm UBWC
    // tile compression while keeping finalLayout=GENERAL for seamless external image tracking.
    const bool use_optimal_layouts =
        device->IsTileBasedGpu() && !preserve_gbuffer && !device->UseInPassFeedbackLoopBarrier();
    const VkImageLayout color_subpass_layout =
        use_optimal_layouts ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL;
    const VkImageLayout depth_subpass_layout =
        use_optimal_layouts ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                            : VK_IMAGE_LAYOUT_GENERAL;

    boost::container::static_vector<VkAttachmentDescription, 17> descriptions;
    std::array<VkAttachmentReference, 8> references{};
    u32 num_attachments{};
    u32 num_colors{};
    for (size_t index = 0; index < key.color_formats.size(); ++index) {
        const PixelFormat format{key.color_formats[index]};
        const bool is_valid{format != PixelFormat::Invalid};
        references[index] = VkAttachmentReference{
            .attachment = is_valid ? num_colors : VK_ATTACHMENT_UNUSED,
            .layout = color_subpass_layout,
        };
        if (is_valid) {
            const VkAttachmentLoadOp load_op = (key.color_clear_mask & (1u << index)) != 0
                                                   ? VK_ATTACHMENT_LOAD_OP_CLEAR
                                                   : VK_ATTACHMENT_LOAD_OP_LOAD;
            const VkAttachmentStoreOp store_op =
                (!preserve_gbuffer && (key.color_discard_mask & (1u << index)) != 0)
                    ? VK_ATTACHMENT_STORE_OP_DONT_CARE
                    : VK_ATTACHMENT_STORE_OP_STORE;
            descriptions.push_back(AttachmentDescription(
                *device, format, key.samples, load_op, store_op, use_optimal_layouts));
            num_attachments = static_cast<u32>(index + 1);
            ++num_colors;
        }
    }
    const bool has_depth{key.depth_format != PixelFormat::Invalid};
    VkAttachmentReference depth_reference{};
    if (key.depth_format != PixelFormat::Invalid) {
        depth_reference = VkAttachmentReference{
            .attachment = num_colors,
            .layout = depth_subpass_layout,
        };
        const VkAttachmentLoadOp depth_load_op = key.depth_stencil_clear
                                                     ? VK_ATTACHMENT_LOAD_OP_CLEAR
                                                     : VK_ATTACHMENT_LOAD_OP_LOAD;
        const VkAttachmentStoreOp depth_store_op =
            (!preserve_gbuffer && key.depth_stencil_discard)
                ? VK_ATTACHMENT_STORE_OP_DONT_CARE
                : VK_ATTACHMENT_STORE_OP_STORE;
        descriptions.push_back(AttachmentDescription(
            *device, key.depth_format, key.samples, depth_load_op, depth_store_op,
            use_optimal_layouts));
    }
    std::array<VkAttachmentReference, 8> resolve_references{};
    const bool do_resolve_color =
        key.resolve_color && key.samples != VK_SAMPLE_COUNT_1_BIT && num_colors > 0;
    if (do_resolve_color) {
        for (size_t index = 0; index < key.color_formats.size(); ++index) {
            const PixelFormat format{key.color_formats[index]};
            const bool is_valid{format != PixelFormat::Invalid};
            resolve_references[index] = VkAttachmentReference{
                .attachment = is_valid ? static_cast<u32>(descriptions.size()) : VK_ATTACHMENT_UNUSED,
                .layout = color_subpass_layout,
            };
            if (is_valid) {
                VkAttachmentDescription resolve_desc =
                    AttachmentDescription(*device, format, VK_SAMPLE_COUNT_1_BIT,
                                          preserve_gbuffer ? VK_ATTACHMENT_LOAD_OP_LOAD
                                                           : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                          VK_ATTACHMENT_STORE_OP_STORE);
                resolve_desc.initialLayout =
                    preserve_gbuffer ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED;
                descriptions.push_back(resolve_desc);
            }
        }
    }
    const VkSubpassDescription subpass{
        .flags = 0,
        .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .inputAttachmentCount = 0,
        .pInputAttachments = nullptr,
        .colorAttachmentCount = num_attachments,
        .pColorAttachments = references.data(),
        .pResolveAttachments = do_resolve_color ? resolve_references.data() : nullptr,
        .pDepthStencilAttachment = has_depth ? &depth_reference : nullptr,
        .preserveAttachmentCount = 0,
        .pPreserveAttachments = nullptr,
    };
    const VkSubpassDependency dependency{
            .srcSubpass = 0,  // Current subpass
            .dstSubpass = 0,  // Same subpass (self-dependency)
            .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                            VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                             VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
            .dependencyFlags = static_cast<VkDependencyFlags>(
                VK_DEPENDENCY_BY_REGION_BIT |
                (device->UseInPassFeedbackLoopBarrier()
                     ? VK_DEPENDENCY_FEEDBACK_LOOP_BIT_EXT
                     : 0))
    };
    pair->second = device->GetLogical().CreateRenderPass({
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .attachmentCount = static_cast<u32>(descriptions.size()),
        .pAttachments = descriptions.empty() ? nullptr : descriptions.data(),
        .subpassCount = 1,
        .pSubpasses = &subpass,
        .dependencyCount = 1,
        .pDependencies = &dependency,
    });
    return *pair->second;
}

} // namespace Vulkan
