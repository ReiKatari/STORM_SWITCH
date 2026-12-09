// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <limits>
#include <vector>

#ifdef __ANDROID__
#include <android/api-level.h>
#endif

#include "common/logging.h"
#include "common/settings.h"
#include "common/settings_enums.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_swapchain.h"

#ifdef __ANDROID__
#include <unistd.h>
extern "C" __attribute__((weak)) void SetRenderThreadTid(pid_t tid);
#endif
#include "video_core/vulkan_common/vk_enum_string_helper.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"
#include "vulkan/vulkan_core.h"

namespace Vulkan {

namespace {

VkSurfaceFormatKHR ChooseSwapSurfaceFormat(vk::Span<VkSurfaceFormatKHR> formats) {
    if (formats.empty()) {
        VkSurfaceFormatKHR format;
        format.format = VK_FORMAT_B8G8R8A8_UNORM;
        format.colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        return format;
    }

    if (formats.size() == 1 && formats[0].format == VK_FORMAT_UNDEFINED) {
        VkSurfaceFormatKHR format;
        format.format = VK_FORMAT_B8G8R8A8_UNORM;
        format.colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        return format;
    }

    if (Settings::values.enable_hdr10.GetValue() && Settings::IsDockedMode()) {
        const auto& hdr10 = std::find_if(formats.begin(), formats.end(), [](const auto& format) {
            return (format.format == VK_FORMAT_A2B10G10R10_UNORM_PACK32 ||
                    format.format == VK_FORMAT_R16G16B16A16_SFLOAT) &&
                   (format.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT ||
                    format.colorSpace == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT);
        });
        if (hdr10 != formats.end()) {
            return *hdr10;
        }
    }

    const auto& found = std::find_if(formats.begin(), formats.end(), [](const auto& format) {
        return format.format == VK_FORMAT_B8G8R8A8_UNORM &&
               format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    });
    return found != formats.end() ? *found : formats[0];
}

static VkPresentModeKHR ChooseSwapPresentMode(bool has_imm, bool has_mailbox,
                                              bool has_fifo_relaxed) {
#ifdef __ANDROID__
    if (Settings::values.low_latency_display.GetValue() && has_mailbox) {
        return VK_PRESENT_MODE_MAILBOX_KHR;
    }
    // On Android, force FIFO present mode to eliminate frame-pacing judder, tearing, and thermal spikes
    return VK_PRESENT_MODE_FIFO_KHR;
#else
    if (Settings::values.low_latency_display.GetValue() && has_mailbox) {
        return VK_PRESENT_MODE_MAILBOX_KHR;
    }
    // Desktop: respect user VSync choice independently of speed limit / turbo mode
    Settings::VSyncMode setting = Settings::values.vsync_mode.GetValue();
    if (Settings::values.frame_gen.GetValue()) {
        setting = setting == Settings::VSyncMode::FifoRelaxed ? setting : Settings::VSyncMode::Fifo;
    }
    if (setting == Settings::VSyncMode::Immediate && !has_imm) {
        setting = has_mailbox ? Settings::VSyncMode::Mailbox : Settings::VSyncMode::Fifo;
    }
    if (setting == Settings::VSyncMode::Mailbox && !has_mailbox) {
        setting = Settings::VSyncMode::Fifo;
    }
    if (setting == Settings::VSyncMode::FifoRelaxed && !has_fifo_relaxed) {
        setting = Settings::VSyncMode::Fifo;
    }

    switch (setting) {
    case Settings::VSyncMode::Immediate:
        return VK_PRESENT_MODE_IMMEDIATE_KHR;
    case Settings::VSyncMode::Mailbox:
        return VK_PRESENT_MODE_MAILBOX_KHR;
    case Settings::VSyncMode::Fifo:
        return VK_PRESENT_MODE_FIFO_KHR;
    case Settings::VSyncMode::FifoRelaxed:
        return VK_PRESENT_MODE_FIFO_RELAXED_KHR;
    default:
        return VK_PRESENT_MODE_FIFO_KHR;
    }
#endif
}

VkExtent2D ChooseSwapExtent(const VkSurfaceCapabilitiesKHR& capabilities, u32 width, u32 height) {
    constexpr auto undefined_size{(std::numeric_limits<u32>::max)()};
    if (capabilities.currentExtent.width != undefined_size) {
        return capabilities.currentExtent;
    }
    VkExtent2D extent;
    extent.width = (std::max)(capabilities.minImageExtent.width,
                            (std::min)(capabilities.maxImageExtent.width, width));
    extent.height = (std::max)(capabilities.minImageExtent.height,
                             (std::min)(capabilities.maxImageExtent.height, height));
    return extent;
}

VkCompositeAlphaFlagBitsKHR ChooseAlphaFlags(const VkSurfaceCapabilitiesKHR& capabilities) {
    if (capabilities.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) {
        return VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    } else if (capabilities.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR) {
        return VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    } else if (capabilities.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR) {
        return VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
    } else if (capabilities.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR) {
        return VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR;
    } else {
        LOG_WARNING(Render_Vulkan, "Unknown composite alpha flags value {:#x}, falling back to OPAQUE",
                    capabilities.supportedCompositeAlpha);
        return VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    }
}

} // Anonymous namespace

Swapchain::Swapchain(
    VkSurfaceKHR_T* surface_,
    const Device& device_,
    Scheduler& scheduler_,
    u32 width_,
    u32 height_)
    : surface(surface_)
    , device{device_}
    , scheduler{scheduler_}
{
    Create(surface, width_, height_);
}

Swapchain::~Swapchain() = default;

void Swapchain::Create(
    VkSurfaceKHR_T* surface_,
    u32 width_,
    u32 height_)
{
    const bool recreating_for_suboptimal = is_suboptimal;
    is_outdated = false;
    is_suboptimal = false;
    width = width_;
    height = height_;
    surface = surface_;

    // Deferred Swapchain Surface Safety: Minimized window or folded/locked screen (0x0 extent)
    if (!surface || width == 0 || height == 0) {
        LOG_INFO(Render_Vulkan, "Deferred swapchain creation: surface is null or zero extent ({}x{})", width, height);
        Destroy();
        return;
    }

    const auto physical_device = device.GetPhysical();
    const auto capabilities{physical_device.GetSurfaceCapabilitiesKHR(VkSurfaceKHR(surface))};
    if (capabilities.maxImageExtent.width == 0 || capabilities.maxImageExtent.height == 0 ||
        capabilities.currentExtent.width == 0 || capabilities.currentExtent.height == 0) {
        LOG_INFO(Render_Vulkan, "Deferred swapchain creation: surface capabilities zero extent (current: {}x{}, max: {}x{})",
                 capabilities.currentExtent.width, capabilities.currentExtent.height,
                 capabilities.maxImageExtent.width, capabilities.maxImageExtent.height);
        Destroy();
        return;
    }

    frame_index = 0;
    image_index = 0;
    image_count = 0;
    images.clear();
    resource_ticks.clear();
    present_semaphores.clear();
    render_semaphores.clear();

    CreateSwapchain(capabilities);
    if (!swapchain) {
        return;
    }
    if (extent.width != last_suboptimal_extent.width || extent.height != last_suboptimal_extent.height) {
        suboptimal_recreations = 0;
        last_suboptimal_extent = {};
    } else if (recreating_for_suboptimal) {
        ++suboptimal_recreations;
    }
    CreateSemaphores();

    resource_ticks.clear();
    resource_ticks.resize(image_count);
}

bool Swapchain::AcquireNextImage(bool may_flush) {
    if (!swapchain || image_count == 0 || images.empty()) {
        return true;
    }
#ifdef __ANDROID__
    static thread_local bool s_registered_tid = false;
    if (!s_registered_tid) {
        s_registered_tid = true;
        if (SetRenderThreadTid) {
            SetRenderThreadTid(gettid());
        }
    }
    const u64 timeout =
        Settings::IsCurrentProgramSwitch2() ? 100'000'000ULL : 1'000'000'000ULL;
#else
    constexpr u64 timeout = 500'000'000ULL; // 500 ms bounded timeout prevents AMD DXGI swapchain deadlock
#endif
    const VkResult result = device.GetLogical().AcquireNextImageKHR(
        *swapchain, timeout, *present_semaphores[frame_index],
        VK_NULL_HANDLE, &image_index);
    switch (result) {
    case VK_SUCCESS:
        suboptimal_recreations = 0;
        last_suboptimal_extent = {};
        break;
    case VK_SUBOPTIMAL_KHR:
        // Do not abandon an already-acquired image or loop infinitely on Windows Exclusive/DWM or Android rotation.
        if (extent.width == last_suboptimal_extent.width &&
            extent.height == last_suboptimal_extent.height &&
            suboptimal_recreations >= 2) {
            is_suboptimal = false;
        } else {
            is_suboptimal = true;
            last_suboptimal_extent = extent;
        }
        break;
    case VK_TIMEOUT:
    case VK_NOT_READY:
        // Skip frame safely without deadlocking or forcing full swapchain/surface teardown
        LOG_DEBUG(Render_Vulkan, "vkAcquireNextImageKHR timed out or not ready; skipping frame");
        throw vk::Exception(result);
    case VK_ERROR_OUT_OF_DATE_KHR:
    case VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT:
        is_outdated = true;
        return true;
    case VK_ERROR_SURFACE_LOST_KHR:
        LOG_WARNING(Render_Vulkan, "Surface lost during acquire, recreating swapchain");
        is_outdated = true;
        return true;
    case VK_ERROR_DEVICE_LOST:
        throw vk::Exception(result);
    default:
        LOG_ERROR(Render_Vulkan, "vkAcquireNextImageKHR returned {}", string_VkResult(result));
        break;
    }

    if (may_flush) {
        scheduler.Wait(resource_ticks[image_index], 0.0, true);
        resource_ticks[image_index] = scheduler.CurrentTick();
    }

    return is_outdated;
}

void Swapchain::Present(VkSemaphore render_semaphore) {
    if (!swapchain || image_count == 0 || images.empty()) {
        return;
    }
    const auto present_queue{device.GetPresentQueue()};
    const VkPresentInfoKHR present_info{
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .pNext = nullptr,
        .waitSemaphoreCount = render_semaphore ? 1U : 0U,
        .pWaitSemaphores = &render_semaphore,
        .swapchainCount = 1,
        .pSwapchains = swapchain.address(),
        .pImageIndices = &image_index,
        .pResults = nullptr,
    };
    std::scoped_lock lock{scheduler.submit_mutex};
    switch (const VkResult result = present_queue.Present(present_info)) {
    case VK_SUCCESS:
        break;
    case VK_SUBOPTIMAL_KHR:
        LOG_DEBUG(Render_Vulkan, "Suboptimal swapchain");
        break;
    case VK_ERROR_OUT_OF_DATE_KHR:
        is_outdated = true;
        break;
    case VK_ERROR_SURFACE_LOST_KHR:
        LOG_WARNING(Render_Vulkan, "Surface lost during present, recreating swapchain");
        is_outdated = true;
        break;
    default:
        LOG_CRITICAL(Render_Vulkan, "Failed to present with error {}", string_VkResult(result));
        break;
    }
    ++frame_index;
    if (frame_index >= image_count) {
        frame_index = 0;
    }
}

void Swapchain::CreateSwapchain(const VkSurfaceCapabilitiesKHR& capabilities) {
    const auto physical_device{device.GetPhysical()};
    const auto formats{physical_device.GetSurfaceFormatsKHR(VkSurfaceKHR(surface))};
    const auto present_modes = physical_device.GetSurfacePresentModesKHR(VkSurfaceKHR(surface));

    has_mailbox = std::find(present_modes.begin(), present_modes.end(), VK_PRESENT_MODE_MAILBOX_KHR)
                  != present_modes.end();
    has_imm = std::find(present_modes.begin(), present_modes.end(),
                        VK_PRESENT_MODE_IMMEDIATE_KHR) != present_modes.end();
    has_fifo_relaxed = std::find(present_modes.begin(), present_modes.end(),
                                 VK_PRESENT_MODE_FIFO_RELAXED_KHR) != present_modes.end();

    const VkCompositeAlphaFlagBitsKHR alpha_flags{ChooseAlphaFlags(capabilities)};
    surface_format = ChooseSwapSurfaceFormat(formats);
    present_mode = ChooseSwapPresentMode(has_imm, has_mailbox, has_fifo_relaxed);

    u32 requested_image_count{capabilities.minImageCount + 1};
    const bool needs_triple_buffer =
        !Settings::values.low_latency_display.GetValue() ||
        present_mode == VK_PRESENT_MODE_MAILBOX_KHR;
    if (!needs_triple_buffer) {
        if (capabilities.maxImageCount > 0 && requested_image_count > capabilities.maxImageCount) {
            requested_image_count = capabilities.maxImageCount;
        }
    } else {
        // Ensure Triple buffering when Mailbox is used or low-latency 2-buffer mode is disabled.
        if (capabilities.maxImageCount > 0) {
            if (requested_image_count > capabilities.maxImageCount) {
                requested_image_count = capabilities.maxImageCount;
            } else {
                requested_image_count =
                    (std::max)(requested_image_count, (std::min)(3U, capabilities.maxImageCount));
            }
        } else {
            requested_image_count = (std::max)(requested_image_count, 3U);
        }
    }
    VkImageUsageFlags image_usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (capabilities.supportedUsageFlags != 0) {
        image_usage &= capabilities.supportedUsageFlags;
        if (!(image_usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) {
            image_usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        }
    }

    VkSwapchainCreateInfoKHR swapchain_ci{
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .pNext = nullptr,
        .flags = 0,
        .surface = VkSurfaceKHR(surface),
        .minImageCount = requested_image_count,
        .imageFormat = surface_format.format,
        .imageColorSpace = surface_format.colorSpace,
        .imageExtent = {},
        .imageArrayLayers = 1,
        .imageUsage = image_usage,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
#ifdef __ANDROID__
        // On Android, prefer identity transform if supported, otherwise use currentTransform.
        .preTransform = (capabilities.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                            ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
                            : capabilities.currentTransform,
#else
        .preTransform = capabilities.currentTransform,
#endif
        .compositeAlpha = alpha_flags,
        .presentMode = present_mode,
        .clipped = VK_FALSE,
        .oldSwapchain = *swapchain,
    };
    const u32 graphics_family{device.GetGraphicsFamily()};
    const u32 present_family{device.GetPresentFamily()};
    const std::array<u32, 2> queue_indices{graphics_family, present_family};
    if (graphics_family != present_family) {
        swapchain_ci.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        swapchain_ci.queueFamilyIndexCount = static_cast<u32>(queue_indices.size());
        swapchain_ci.pQueueFamilyIndices = queue_indices.data();
    }
    // According to Vulkan spec, when using VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR,
    // the base format (imageFormat) MUST be included in pViewFormats
    std::vector<VkFormat> view_formats;
    view_formats.push_back(swapchain_ci.imageFormat);
    const auto add_view_format = [&](VkFormat fmt) {
        if (std::find(view_formats.begin(), view_formats.end(), fmt) == view_formats.end()) {
            view_formats.push_back(fmt);
        }
    };
    add_view_format(VK_FORMAT_B8G8R8A8_UNORM);
    add_view_format(VK_FORMAT_B8G8R8A8_SRGB);
#ifdef __ANDROID__
    add_view_format(VK_FORMAT_R8G8B8A8_UNORM);
    add_view_format(VK_FORMAT_R8G8B8A8_SRGB);
#endif
    VkImageFormatListCreateInfo format_list{
        .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO_KHR,
        .pNext = nullptr,
        .viewFormatCount = static_cast<u32>(view_formats.size()),
        .pViewFormats = view_formats.data(),
    };
    if (device.IsKhrSwapchainMutableFormatEnabled()) {
        format_list.pNext = std::exchange(swapchain_ci.pNext, &format_list);
        swapchain_ci.flags |= VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR;
    }
    // Request the size again to reduce the possibility of a TOCTOU race condition.
    const auto updated_capabilities = physical_device.GetSurfaceCapabilitiesKHR(VkSurfaceKHR(surface));
    swapchain_ci.imageExtent = ChooseSwapExtent(updated_capabilities, width, height);
    if (swapchain_ci.imageExtent.width == 0 || swapchain_ci.imageExtent.height == 0) {
        LOG_INFO(Render_Vulkan, "Deferred swapchain creation: chosen image extent is 0x0");
        return;
    }
    // Don't add code within this and the swapchain creation.
    vk::SwapchainKHR new_swapchain = device.GetLogical().CreateSwapchainKHR(swapchain_ci);
    swapchain = std::move(new_swapchain);

    extent = swapchain_ci.imageExtent;
    width = extent.width;
    height = extent.height;

    images = swapchain.GetImages();
    image_count = static_cast<u32>(images.size());
#ifdef __ANDROID__
    // Android is already ordered the same as Switch.
    image_view_format = VK_FORMAT_R8G8B8A8_UNORM;
#else
    image_view_format = VK_FORMAT_B8G8R8A8_UNORM;
#endif
}

void Swapchain::CreateSemaphores() {
    present_semaphores.resize(image_count);
    std::ranges::generate(present_semaphores,
                          [this] { return device.GetLogical().CreateSemaphore(); });
    render_semaphores.resize(image_count);
    std::ranges::generate(render_semaphores,
                          [this] { return device.GetLogical().CreateSemaphore(); });
}

void Swapchain::Destroy() {
    frame_index = 0;
    image_index = 0;
    image_count = 0;
    images.clear();
    resource_ticks.clear();
    present_semaphores.clear();
    render_semaphores.clear();
    swapchain.reset();
}

bool Swapchain::NeedsPresentModeUpdate() const {
    const auto requested_mode = ChooseSwapPresentMode(has_imm, has_mailbox, has_fifo_relaxed);
    return present_mode != requested_mode;
}

} // namespace Vulkan
