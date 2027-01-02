// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <chrono>
#include <limits>
#include <utility>
#include <vector>
#if defined(__ANDROID__) || defined(__linux__)
#include <time.h>
#endif

#ifdef __ANDROID__
#include <android/api-level.h>
#endif

#include "common/logging.h"
#include "common/settings.h"
#include "common/settings_enums.h"
#include "core/dynamic_fps_ladder.h"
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

    const bool allow_hdr10 = Settings::values.enable_hdr10.GetValue();
    if (allow_hdr10) {
        // Prefer BT.2020 ST.2084 PQ (10-bit first, then FP16), then scRGB extended linear FP16.
        const auto find_fmt = [&](VkFormat fmt, VkColorSpaceKHR cs) {
            return std::find_if(formats.begin(), formats.end(), [fmt, cs](const auto& f) {
                return f.format == fmt && f.colorSpace == cs;
            });
        };
        if (const auto it = find_fmt(VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT);
            it != formats.end()) {
            return *it;
        }
        if (const auto it = find_fmt(VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_HDR10_ST2084_EXT);
            it != formats.end()) {
            return *it;
        }
        if (const auto it = find_fmt(VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT);
            it != formats.end()) {
            return *it;
        }
        if (const auto it = find_fmt(VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT);
            it != formats.end()) {
            return *it;
        }
    }

    const auto& found = std::find_if(formats.begin(), formats.end(), [](const auto& format) {
        return format.format == VK_FORMAT_B8G8R8A8_UNORM &&
               format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    });
    return found != formats.end() ? *found : formats[0];
}

static Settings::VSyncMode VkPresentModeToSetting(VkPresentModeKHR mode) noexcept {
    switch (mode) {
    case VK_PRESENT_MODE_IMMEDIATE_KHR:
        return Settings::VSyncMode::Immediate;
    case VK_PRESENT_MODE_MAILBOX_KHR:
        return Settings::VSyncMode::Mailbox;
    case VK_PRESENT_MODE_FIFO_RELAXED_KHR:
        return Settings::VSyncMode::FifoRelaxed;
#ifdef VK_EXT_PRESENT_MODE_FIFO_LATEST_READY_EXTENSION_NAME
    case VK_PRESENT_MODE_FIFO_LATEST_READY_EXT:
#endif
    case VK_PRESENT_MODE_FIFO_KHR:
    default:
        return Settings::VSyncMode::Fifo;
    }
}

static const char* VSyncModeName(Settings::VSyncMode mode) noexcept {
    switch (mode) {
    case Settings::VSyncMode::Immediate:
        return "Immediate";
    case Settings::VSyncMode::Mailbox:
        return "Mailbox";
    case Settings::VSyncMode::Fifo:
        return "FIFO";
    case Settings::VSyncMode::FifoRelaxed:
        return "FIFO Relaxed";
    default:
        return "FIFO";
    }
}

static VkPresentModeKHR ChooseSwapPresentMode(bool has_imm, bool has_mailbox,
                                              bool has_fifo_relaxed,
                                              bool has_fifo_latest_ready) {
    const bool vrr_enabled = Settings::values.enable_vrr.GetValue();
    const bool eco_pacing = Settings::values.eco_frame_pacing.GetValue();
    const bool low_latency = Settings::values.low_latency_display.GetValue();

    const auto fifo_mode = [&]() noexcept -> VkPresentModeKHR {
#ifdef VK_EXT_PRESENT_MODE_FIFO_LATEST_READY_EXTENSION_NAME
        if (has_fifo_latest_ready && (vrr_enabled || low_latency)) {
            return VK_PRESENT_MODE_FIFO_LATEST_READY_EXT;
        }
#else
        (void)has_fifo_latest_ready;
#endif
        // Never fall back to tearing FIFO_RELAXED when VRR is enabled.
        return VK_PRESENT_MODE_FIFO_KHR;
    };
#ifdef __ANDROID__
    if (low_latency && has_mailbox) {
        return VK_PRESENT_MODE_MAILBOX_KHR;
    }
    return fifo_mode();
#else
    if (low_latency && has_mailbox) {
        return VK_PRESENT_MODE_MAILBOX_KHR;
    }
    Settings::VSyncMode setting = Settings::values.vsync_mode.GetValue();
    const bool fg_active = Settings::values.frame_gen.GetValue() ||
                           Settings::values.enable_frame_interpolation.GetValue();
    if (fg_active) {
        setting = (!vrr_enabled && setting == Settings::VSyncMode::FifoRelaxed)
                      ? setting
                      : Settings::VSyncMode::Fifo;
    }
    if (eco_pacing && !low_latency && setting == Settings::VSyncMode::Mailbox) {
        // Eco Frame Pacing prefers smooth paced FIFO over Mailbox power burn.
        setting = Settings::VSyncMode::Fifo;
    }
    if (vrr_enabled && setting == Settings::VSyncMode::FifoRelaxed) {
        // Never tear with FIFO_RELAXED under VRR; use FIFO_LATEST_READY or FIFO.
        setting = Settings::VSyncMode::Fifo;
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
        return fifo_mode();
    case Settings::VSyncMode::FifoRelaxed:
        return VK_PRESENT_MODE_FIFO_RELAXED_KHR;
    default:
        return fifo_mode();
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

VkFormat ChooseImageViewFormat(VkFormat surface_format, bool mutable_format_enabled) {
    if (!mutable_format_enabled) {
        return surface_format;
    }
    switch (surface_format) {
    case VK_FORMAT_B8G8R8A8_SRGB:
        return VK_FORMAT_B8G8R8A8_UNORM;
    case VK_FORMAT_R8G8B8A8_SRGB:
        return VK_FORMAT_R8G8B8A8_UNORM;
    case VK_FORMAT_A8B8G8R8_SRGB_PACK32:
        return VK_FORMAT_A8B8G8R8_UNORM_PACK32;
    default:
        return surface_format;
    }
}

#ifdef VK_GOOGLE_display_timing
constexpr u64 MIN_REFRESH_DURATION_NS = 1'000'000ULL;
constexpr u64 MAX_REFRESH_DURATION_NS = 1'000'000'000ULL;

u64 GetMonotonicTimeNs() noexcept {
#if defined(__ANDROID__) || defined(__linux__)
    timespec ts{};
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        return static_cast<u64>(ts.tv_sec) * 1'000'000'000ULL +
               static_cast<u64>(ts.tv_nsec);
    }
#endif
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count();
    return ns > 0 ? static_cast<u64>(ns) : 0ULL;
}
#endif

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
#ifdef VK_KHR_PRESENT_WAIT_EXTENSION_NAME
    if (device.IsKhrPresentWaitSupported() && device.GetDispatchLoader().vkGetDeviceProcAddr) {
        wait_for_present = reinterpret_cast<PFN_vkWaitForPresentKHR>(
            device.GetDispatchLoader().vkGetDeviceProcAddr(*device.GetLogical(), "vkWaitForPresentKHR"));
    }
#endif
#ifdef VK_GOOGLE_display_timing
    if (device.IsGoogleDisplayTimingSupported()) {
        const auto& dld = device.GetDispatchLoader();
        if (dld.vkGetDeviceProcAddr) {
            get_refresh_cycle_duration = reinterpret_cast<PFN_vkGetRefreshCycleDurationGOOGLE>(
                dld.vkGetDeviceProcAddr(*device.GetLogical(), "vkGetRefreshCycleDurationGOOGLE"));
            get_past_presentation_timing =
                reinterpret_cast<PFN_vkGetPastPresentationTimingGOOGLE>(
                    dld.vkGetDeviceProcAddr(*device.GetLogical(),
                                            "vkGetPastPresentationTimingGOOGLE"));
        }
    }
#endif
    Create(surface, width_, height_);
}

Swapchain::~Swapchain() {
    Settings::values.active_present_mode.store(-1, std::memory_order_relaxed);
    Settings::values.supported_present_modes_mask.store(0, std::memory_order_relaxed);
}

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
    image_count.store(0, std::memory_order_release);
#ifdef VK_GOOGLE_display_timing
    refresh_duration_ns = 0;
    next_present_time_ns = 0;
    google_present_id = 0;
    consecutive_late_presents = 0;
    display_timing_bypass_frames = 0;
    last_checked_actual_present_ns = 0;
#endif
    images.clear();
    resource_ticks.clear();
    present_semaphores.clear();
    render_semaphores.clear();

    CreateSwapchain(capabilities);
    if (!swapchain) {
        return;
    }
#ifdef VK_GOOGLE_display_timing
    QueryDisplayTiming();
#endif
    if (extent.width != last_suboptimal_extent.width || extent.height != last_suboptimal_extent.height) {
        suboptimal_recreations = 0;
        last_suboptimal_extent = {};
    } else if (recreating_for_suboptimal) {
        ++suboptimal_recreations;
    }
    CreateSemaphores();

    resource_ticks.clear();
    resource_ticks.resize(image_count.load(std::memory_order_relaxed));
}

bool Swapchain::AcquireNextImage(bool may_flush) {
    if (!swapchain || image_count.load(std::memory_order_acquire) == 0 || images.empty()) {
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

    if (may_flush && image_index < resource_ticks.size()) {
        const u64 wait_tick = resource_ticks[image_index];
        if (wait_tick > 0 && wait_tick < scheduler.CurrentTick()) {
            scheduler.Wait(wait_tick, 0.0, true);
        }
        resource_ticks[image_index] = scheduler.CurrentTick();
    }

    return is_outdated;
}

void Swapchain::WaitPresentIdle() {
    std::mutex& queue_lock_mutex =
        (device.GetPresentFamily() != device.GetGraphicsFamily()) ? present_mutex
                                                                 : scheduler.submit_mutex;
    std::scoped_lock lock{queue_lock_mutex};
    static_cast<void>(device.GetPresentQueue().WaitIdle());
}

void Swapchain::Present(VkSemaphore render_semaphore) {
    if (!swapchain || image_count.load(std::memory_order_acquire) == 0 || images.empty()) {
        return;
    }
    const auto present_queue{device.GetPresentQueue()};
    VkPresentInfoKHR present_info{
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .pNext = nullptr,
        .waitSemaphoreCount = render_semaphore ? 1U : 0U,
        .pWaitSemaphores = &render_semaphore,
        .swapchainCount = 1,
        .pSwapchains = swapchain.address(),
        .pImageIndices = &image_index,
        .pResults = nullptr,
    };
#ifdef VK_GOOGLE_display_timing
    VkPresentTimeGOOGLE present_time{};
    VkPresentTimesInfoGOOGLE present_times_info{};
    if (ShouldPacePresent()) {
        const u64 desired_present_time_ns = ComputeDesiredPresentTimeNs();
        if (desired_present_time_ns > 0) {
            if (++google_present_id == 0) {
                google_present_id = 1;
            }
            present_time = VkPresentTimeGOOGLE{
                .presentID = google_present_id,
                .desiredPresentTime = desired_present_time_ns,
            };
            present_times_info = VkPresentTimesInfoGOOGLE{
                .sType = VK_STRUCTURE_TYPE_PRESENT_TIMES_INFO_GOOGLE,
                .pNext = present_info.pNext,
                .swapchainCount = 1,
                .pTimes = &present_time,
            };
            present_info.pNext = &present_times_info;
        }
    } else {
        if (display_timing_bypass_frames > 0) {
            --display_timing_bypass_frames;
        }
        next_present_time_ns = 0;
    }
#endif
#ifdef VK_KHR_PRESENT_WAIT_EXTENSION_NAME
    VkPresentIdKHR present_id_info{};
    u64 active_present_id = 0;
    if (device.IsKhrPresentWaitSupported()) {
        active_present_id = ++present_wait_id;
        present_id_info = VkPresentIdKHR{
            .sType = VK_STRUCTURE_TYPE_PRESENT_ID_KHR,
            .pNext = present_info.pNext,
            .swapchainCount = 1,
            .pPresentIds = &active_present_id,
        };
        present_info.pNext = &present_id_info;
    }
#endif
    {
        std::mutex& queue_lock_mutex =
            (device.GetPresentFamily() != device.GetGraphicsFamily()) ? present_mutex
                                                                     : scheduler.submit_mutex;
        std::scoped_lock lock{queue_lock_mutex};
        switch (const VkResult result = present_queue.Present(present_info)) {
        case VK_SUCCESS:
            break;
        case VK_SUBOPTIMAL_KHR:
            LOG_DEBUG(Render_Vulkan, "Suboptimal swapchain");
            break;
        case VK_ERROR_OUT_OF_DATE_KHR:
            is_outdated = true;
#ifdef VK_GOOGLE_display_timing
            next_present_time_ns = 0;
            consecutive_late_presents = 0;
            display_timing_bypass_frames = 0;
            last_checked_actual_present_ns = 0;
#endif
            pll_pacer.Reset();
            break;
        case VK_ERROR_SURFACE_LOST_KHR:
            LOG_WARNING(Render_Vulkan, "Surface lost during present, recreating swapchain");
            is_outdated = true;
#ifdef VK_GOOGLE_display_timing
            next_present_time_ns = 0;
            consecutive_late_presents = 0;
            display_timing_bypass_frames = 0;
            last_checked_actual_present_ns = 0;
#endif
            pll_pacer.Reset();
            break;
        default:
            LOG_CRITICAL(Render_Vulkan, "Failed to present with error {}", string_VkResult(result));
            break;
        }
        ++frame_index;
        if (frame_index >= image_count.load(std::memory_order_relaxed)) {
            frame_index = 0;
        }
    }
#ifdef VK_KHR_PRESENT_WAIT_EXTENSION_NAME
    const bool waitable_present_mode = present_mode == VK_PRESENT_MODE_FIFO_KHR ||
                                       present_mode == VK_PRESENT_MODE_FIFO_RELAXED_KHR
#ifdef VK_EXT_PRESENT_MODE_FIFO_LATEST_READY_EXTENSION_NAME
                                       || present_mode == VK_PRESENT_MODE_FIFO_LATEST_READY_EXT
#endif
        ;
    if (wait_for_present && active_present_id > 1 && Settings::values.low_latency_display.GetValue() &&
        waitable_present_mode) {
        (void)wait_for_present(*device.GetLogical(), *swapchain, active_present_id - 1, 16'000'000ULL);
        if (Settings::values.use_pll_frame_pacer.GetValue()) {
            pll_pacer.ObservePresentTiming(0, GetMonotonicTimeNs());
        }
    }
#endif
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
#ifdef VK_EXT_PRESENT_MODE_FIFO_LATEST_READY_EXTENSION_NAME
    has_fifo_latest_ready = device.IsExtPresentModeFifoLatestReadySupported() &&
                            std::find(present_modes.begin(), present_modes.end(),
                                      VK_PRESENT_MODE_FIFO_LATEST_READY_EXT) != present_modes.end();
#endif

    const VkCompositeAlphaFlagBitsKHR alpha_flags{ChooseAlphaFlags(capabilities)};
    current_hdr10_enabled = Settings::values.enable_hdr10.GetValue();
    current_vrr_enabled = Settings::values.enable_vrr.GetValue();
    surface_format = ChooseSwapSurfaceFormat(formats);
    active_color_space.store(surface_format.colorSpace, std::memory_order_release);
    present_mode = ChooseSwapPresentMode(has_imm, has_mailbox, has_fifo_relaxed, has_fifo_latest_ready);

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
    // the base format (imageFormat) MUST be included in pViewFormats, and every format
    // in pViewFormats MUST belong to the same Vulkan format compatibility class.
    std::vector<VkFormat> view_formats;
    view_formats.push_back(swapchain_ci.imageFormat);
    const auto add_view_format = [&](VkFormat fmt) {
        if (std::find(view_formats.begin(), view_formats.end(), fmt) == view_formats.end()) {
            view_formats.push_back(fmt);
        }
    };
    switch (swapchain_ci.imageFormat) {
    case VK_FORMAT_B8G8R8A8_UNORM:
    case VK_FORMAT_B8G8R8A8_SRGB:
        add_view_format(VK_FORMAT_B8G8R8A8_UNORM);
        add_view_format(VK_FORMAT_B8G8R8A8_SRGB);
        break;
    case VK_FORMAT_R8G8B8A8_UNORM:
    case VK_FORMAT_R8G8B8A8_SRGB:
        add_view_format(VK_FORMAT_R8G8B8A8_UNORM);
        add_view_format(VK_FORMAT_R8G8B8A8_SRGB);
        break;
    case VK_FORMAT_A8B8G8R8_UNORM_PACK32:
    case VK_FORMAT_A8B8G8R8_SRGB_PACK32:
        add_view_format(VK_FORMAT_A8B8G8R8_UNORM_PACK32);
        add_view_format(VK_FORMAT_A8B8G8R8_SRGB_PACK32);
        break;
    default:
        // Keep ONLY {surface_format.format} for HDR10 formats (A2B10G10R10_UNORM_PACK32,
        // R16G16B16A16_SFLOAT) and other formats to never mix incompatible format classes.
        break;
    }
    VkImageFormatListCreateInfo format_list{
        .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO_KHR,
        .pNext = nullptr,
        .viewFormatCount = static_cast<u32>(view_formats.size()),
        .pViewFormats = view_formats.data(),
    };
    const bool mutable_format_enabled = device.IsKhrSwapchainMutableFormatEnabled();
    if (mutable_format_enabled) {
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
    // Keep oldSwapchain alive until queued WSI operations finish on NVIDIA ICD (nvoglv64.dll).
    // Drain via WaitPresentIdle() so scheduler.submit_mutex stays locked (VUID-vkDeviceWaitIdle).
    vk::SwapchainKHR retiring_swapchain = std::move(swapchain);
    swapchain = std::move(new_swapchain);
    if (retiring_swapchain) {
        WaitPresentIdle();
        retiring_swapchain.reset();
    }
    if (device.IsExtHdrMetadataSupported() && IsHdr10Active()) {
        const VkHdrMetadataEXT hdr_metadata{
            .sType = VK_STRUCTURE_TYPE_HDR_METADATA_EXT,
            .pNext = nullptr,
            .displayPrimaryRed = {0.708f, 0.292f},
            .displayPrimaryGreen = {0.170f, 0.797f},
            .displayPrimaryBlue = {0.131f, 0.046f},
            .whitePoint = {0.3127f, 0.3290f},
            .maxLuminance = 1000.0f,
            .minLuminance = 0.001f,
            .maxContentLightLevel = 1000.0f,
            .maxFrameAverageLightLevel = 400.0f,
        };
        device.SetHdrMetadataEXT(*swapchain, hdr_metadata);
    }

    const u32 supported_mask =
        (1u << static_cast<u32>(Settings::VSyncMode::Fifo)) |
        (has_imm ? (1u << static_cast<u32>(Settings::VSyncMode::Immediate)) : 0u) |
        (has_mailbox ? (1u << static_cast<u32>(Settings::VSyncMode::Mailbox)) : 0u) |
        (has_fifo_relaxed ? (1u << static_cast<u32>(Settings::VSyncMode::FifoRelaxed)) : 0u);
    const Settings::VSyncMode requested_mode = Settings::values.vsync_mode.GetValue();
    const Settings::VSyncMode active_mode = VkPresentModeToSetting(present_mode);
    Settings::values.supported_present_modes_mask.store(supported_mask, std::memory_order_relaxed);
    Settings::values.active_present_mode.store(static_cast<s32>(active_mode),
                                               std::memory_order_relaxed);
    if (requested_mode != active_mode) {
        LOG_INFO(Render_Vulkan,
                 "Swapchain present mode: requested {} -> active {} "
                 "(supported: immediate={}, mailbox={}, fifo=true, fifo_relaxed={})",
                 VSyncModeName(requested_mode), VSyncModeName(active_mode), has_imm, has_mailbox,
                 has_fifo_relaxed);
    }

    extent = swapchain_ci.imageExtent;
    width = extent.width;
    height = extent.height;
    if (width > 0 && height > 0) {
        Settings::values.active_window_aspect_ratio.store(
            static_cast<f32>(width) / static_cast<f32>(height), std::memory_order_relaxed);
    }

    images = swapchain.GetImages();
    image_count.store(static_cast<u32>(images.size()), std::memory_order_release);
    image_view_format = ChooseImageViewFormat(surface_format.format, mutable_format_enabled);
}

void Swapchain::CreateSemaphores() {
    const u32 count = image_count.load(std::memory_order_relaxed);
    present_semaphores.resize(count);
    std::ranges::generate(present_semaphores,
                          [this] { return device.GetLogical().CreateSemaphore(); });
    render_semaphores.resize(count);
    std::ranges::generate(render_semaphores,
                          [this] { return device.GetLogical().CreateSemaphore(); });
}

void Swapchain::Destroy() {
    Settings::values.active_present_mode.store(-1, std::memory_order_relaxed);
    frame_index = 0;
    image_index = 0;
    image_count.store(0, std::memory_order_release);
    active_color_space.store(VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, std::memory_order_release);
#ifdef VK_GOOGLE_display_timing
    refresh_duration_ns = 0;
    next_present_time_ns = 0;
    google_present_id = 0;
    consecutive_late_presents = 0;
    display_timing_bypass_frames = 0;
    last_checked_actual_present_ns = 0;
#endif
    images.clear();
    resource_ticks.clear();
    present_semaphores.clear();
    render_semaphores.clear();
    swapchain.reset();
}

bool Swapchain::NeedsPresentModeUpdate() const {
    const auto requested_mode = ChooseSwapPresentMode(has_imm, has_mailbox, has_fifo_relaxed, has_fifo_latest_ready);
    return present_mode != requested_mode;
}

bool Swapchain::NeedsHdrOrVrrUpdate() const {
    return current_hdr10_enabled != Settings::values.enable_hdr10.GetValue() ||
           current_vrr_enabled != Settings::values.enable_vrr.GetValue();
}

#ifdef VK_GOOGLE_display_timing
void Swapchain::QueryDisplayTiming() {
    refresh_duration_ns = 0;
    next_present_time_ns = 0;
    consecutive_late_presents = 0;
    display_timing_bypass_frames = 0;
    last_checked_actual_present_ns = 0;
    if (!swapchain || !device.IsGoogleDisplayTimingSupported() || !get_refresh_cycle_duration) {
        return;
    }
    const std::string_view model_name = device.GetModelName();
    if (model_name.find("Adreno (TM) 61") != std::string_view::npos ||
        model_name.find("Adreno 61") != std::string_view::npos) {
        LOG_INFO(Render_Vulkan, "Bypassing VK_GOOGLE_display_timing on {} to avoid FIFO stalls",
                 model_name);
        return;
    }
    VkRefreshCycleDurationGOOGLE timing{};
    const VkResult result = get_refresh_cycle_duration(*device.GetLogical(), *swapchain, &timing);
    if (result == VK_SUCCESS && timing.refreshDuration >= MIN_REFRESH_DURATION_NS &&
        timing.refreshDuration <= MAX_REFRESH_DURATION_NS) {
        refresh_duration_ns = timing.refreshDuration;
        LOG_INFO(Render_Vulkan,
                 "VK_GOOGLE_display_timing active: refreshDuration={} ns ({:.2f} Hz)",
                 refresh_duration_ns, 1'000'000'000.0 / static_cast<double>(refresh_duration_ns));
    } else if (result != VK_SUCCESS) {
        LOG_WARNING(Render_Vulkan, "vkGetRefreshCycleDurationGOOGLE returned {}",
                    string_VkResult(result));
    }
}

bool Swapchain::ShouldPacePresent() const {
    if (refresh_duration_ns == 0 || is_outdated) {
        return false;
    }
    if (present_mode != VK_PRESENT_MODE_FIFO_KHR &&
        present_mode != VK_PRESENT_MODE_FIFO_RELAXED_KHR) {
        return false;
    }
    if (Settings::values.low_latency_display.GetValue()) {
        return false;
    }
    if (Settings::values.enable_vrr.GetValue()) {
        // Bypass fixed-interval display_timing pacing so VRR displays adapt freely.
        return false;
    }
    if (!Settings::values.eco_frame_pacing.GetValue()) {
        return false;
    }
    if (!Settings::values.use_speed_limit.GetValue()) {
        return false;
    }
    if (Settings::values.current_speed_mode.GetValue() == Settings::SpeedMode::Turbo) {
        return false;
    }
    if (Settings::SpeedLimit() != 100) {
        return false;
    }
    if (display_timing_bypass_frames > 0) {
        return false;
    }
    return true;
}

u64 Swapchain::ComputeDesiredPresentTimeNs() {
    if (display_timing_bypass_frames > 0) {
        --display_timing_bypass_frames;
        next_present_time_ns = 0;
        return 0ULL;
    }

    const u64 now_ns = GetMonotonicTimeNs();
    const u64 period_ns = refresh_duration_ns;
    const u64 target_period_ns =
        (std::max)(period_ns, Core::DynamicFpsLadder::Instance().EffectivePeriodNs());
    const u64 max_drift_ns = 4ULL * target_period_ns;
    pll_pacer.UpdateRefreshPeriod(target_period_ns);

    if (next_present_time_ns != 0 && now_ns >= next_present_time_ns) {
        next_present_time_ns = 0;
        const u32 late_threshold =
            (Settings::values.frame_skip.GetValue() > 0 || device.IsMali()) ? 3U : 12U;
        if (++consecutive_late_presents >= late_threshold) {
            display_timing_bypass_frames = 60;
            consecutive_late_presents = 0;
            pll_pacer.Reset();
            LOG_WARNING(Render_Vulkan,
                        "VK_GOOGLE_display_timing bypassed for 60 frames after {} consecutive missed present deadlines",
                        late_threshold);
        }
        return 0ULL;
    }
    consecutive_late_presents = 0;

    u64 latest_actual_present_ns = 0;
    if (get_past_presentation_timing) {
        u64 batch_max_actual_ns = last_checked_actual_present_ns;
        std::array<VkPastPresentationTimingGOOGLE, 16> timings{};
        for (u32 iter = 0; iter < 4; ++iter) {
            u32 count = static_cast<u32>(timings.size());
            const VkResult res = get_past_presentation_timing(
                *device.GetLogical(), *swapchain, &count, timings.data());
            if (res != VK_SUCCESS && res != VK_INCOMPLETE) {
                break;
            }
            const u32 valid_count = (std::min<u32>)(count, static_cast<u32>(timings.size()));
            for (u32 i = 0; i < valid_count; ++i) {
                const auto& t = timings[i];
                if (t.actualPresentTime > latest_actual_present_ns) {
                    latest_actual_present_ns = t.actualPresentTime;
                }
                pll_pacer.ObservePresentTiming(t.desiredPresentTime, t.actualPresentTime);
                if (t.actualPresentTime > last_checked_actual_present_ns && t.desiredPresentTime > 0) {
                    if (t.actualPresentTime > batch_max_actual_ns) {
                        batch_max_actual_ns = t.actualPresentTime;
                    }
                    const u64 late_threshold_ns = target_period_ns + (target_period_ns / 2ULL);
                    if (t.actualPresentTime > t.desiredPresentTime &&
                        (t.actualPresentTime - t.desiredPresentTime) > late_threshold_ns) {
                        if (++consecutive_late_presents >= 3) {
                            display_timing_bypass_frames = 60;
                            consecutive_late_presents = 0;
                            next_present_time_ns = 0;
                            pll_pacer.Reset();
                            last_checked_actual_present_ns = batch_max_actual_ns;
                            LOG_WARNING(Render_Vulkan,
                                        "VK_GOOGLE_display_timing bypassed for 60 frames after repeated SurfaceFlinger present delays");
                            return 0ULL;
                        }
                    } else {
                        consecutive_late_presents = 0;
                    }
                }
            }
            if (res != VK_INCOMPLETE || count == 0) {
                break;
            }
        }
        last_checked_actual_present_ns = batch_max_actual_ns;
    }

    if (Settings::values.use_pll_frame_pacer.GetValue()) {
        const u64 predicted = pll_pacer.PredictNextPresentNs(now_ns, target_period_ns);
        if (predicted > 0) {
            next_present_time_ns = predicted + (target_period_ns / 2ULL);
            return predicted;
        }
    }

    const bool has_valid_actual = latest_actual_present_ns > 0 &&
                                  latest_actual_present_ns <= now_ns &&
                                  (now_ns - latest_actual_present_ns) <= max_drift_ns;
    const bool needs_reanchor =
        next_present_time_ns == 0 ||
        (now_ns > next_present_time_ns && (now_ns - next_present_time_ns) > max_drift_ns) ||
        (next_present_time_ns > now_ns && (next_present_time_ns - now_ns) > max_drift_ns);

    if (needs_reanchor) {
        if (has_valid_actual) {
            const u64 elapsed = now_ns - latest_actual_present_ns;
            const u64 cycles = (elapsed / period_ns) + 1ULL;
            next_present_time_ns = latest_actual_present_ns + cycles * period_ns;
        } else {
            next_present_time_ns = now_ns + period_ns;
        }
    } else {
        next_present_time_ns += period_ns;
        if (has_valid_actual && next_present_time_ns > latest_actual_present_ns) {
            const u64 offset = (next_present_time_ns - latest_actual_present_ns) % period_ns;
            if (offset < period_ns / 2ULL) {
                next_present_time_ns -= offset;
            } else {
                next_present_time_ns += (period_ns - offset);
            }
        }
        if (next_present_time_ns < now_ns) {
            const u64 behind_cycles = ((now_ns - next_present_time_ns) / period_ns) + 1ULL;
            next_present_time_ns += behind_cycles * period_ns;
        }
    }

    const u64 half_period_ns = period_ns / 2ULL;
    return next_present_time_ns > half_period_ns ? (next_present_time_ns - half_period_ns) : 0ULL;
}
#endif

} // namespace Vulkan
