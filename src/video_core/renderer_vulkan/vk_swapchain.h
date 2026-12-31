// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <atomic>
#include <mutex>
#include <vector>

#include "common/common_types.h"
#include "common/pll_frame_pacer.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Layout {
struct FramebufferLayout;
}

namespace Vulkan {

class Device;
class Scheduler;

class Swapchain {
public:
    explicit Swapchain(
        VkSurfaceKHR_T* surface,
        const Device& device,
        Scheduler& scheduler,
        u32 width,
        u32 height);
    ~Swapchain();

    /// Creates (or recreates) the swapchain with a given size.
    void Create(
        VkSurfaceKHR_T* surface,
        u32 width,
        u32 height);

    /// Acquires the next image in the swapchain, waits as needed.
    /// Acquires the next image in the swapchain, waits as needed.
    /// `may_flush`: false on the async present thread (see Scheduler::Wait).
    bool AcquireNextImage(bool may_flush = true);

    /// Presents the rendered image to the swapchain.
    void Present(VkSemaphore render_semaphore);

    /// Returns true when the swapchain is valid and ready for presentation.
    bool IsValid() const {
        return bool(swapchain) && image_count.load(std::memory_order_acquire) > 0 && !images.empty();
    }

    /// Returns true when the swapchain needs to be recreated or created after deferral.
    bool NeedsRecreation() const {
        return !swapchain || image_count.load(std::memory_order_acquire) == 0 || images.empty() ||
               IsSubOptimal() || NeedsPresentModeUpdate() || NeedsHdrOrVrrUpdate();
    }

    /// Returns true when the swapchain is outdated.
    bool IsOutDated() const {
        return is_outdated;
    }

    /// Returns true when the swapchain is suboptimal.
    bool IsSubOptimal() const {
        return is_suboptimal;
    }

    VkExtent2D GetSize() const {
        return extent;
    }

    std::size_t GetImageCount() const {
        return static_cast<std::size_t>(image_count.load(std::memory_order_acquire));
    }

    std::size_t GetImageIndex() const {
        return image_index;
    }

    std::size_t GetFrameIndex() const {
        return frame_index;
    }

    VkImage GetImageIndex(std::size_t index) const {
        return images[index];
    }

    VkImage CurrentImage() const {
        return (images.empty() || image_index >= images.size()) ? VK_NULL_HANDLE : images[image_index];
    }

    VkFormat GetImageViewFormat() const {
        return image_view_format;
    }

    VkFormat GetImageFormat() const {
        return surface_format.format;
    }

    VkColorSpaceKHR GetColorSpace() const noexcept {
        return active_color_space.load(std::memory_order_acquire);
    }

    VkSemaphore CurrentPresentSemaphore() const {
        return (present_semaphores.empty() || frame_index >= present_semaphores.size())
            ? VK_NULL_HANDLE : *present_semaphores[frame_index];
    }

    VkSemaphore CurrentRenderSemaphore() const {
        return (render_semaphores.empty() || image_index >= render_semaphores.size())
            ? VK_NULL_HANDLE : *render_semaphores[image_index];
    }

    u32 GetWidth() const {
        return width;
    }

    u32 GetHeight() const {
        return height;
    }

    VkExtent2D GetExtent() const {
        return extent;
    }

    bool IsHdr10Active() const noexcept {
        const VkColorSpaceKHR cs = active_color_space.load(std::memory_order_acquire);
        return cs == VK_COLOR_SPACE_HDR10_ST2084_EXT ||
               cs == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT;
    }

    void WaitPresentIdle();

    u32 GetDisplayRefreshHz() const noexcept {
#ifdef VK_GOOGLE_display_timing
        if (refresh_duration_ns > 0) {
            return static_cast<u32>(1'000'000'000ULL / refresh_duration_ns);
        }
#endif
        return 0;
    }

private:
    void CreateSwapchain(const VkSurfaceCapabilitiesKHR& capabilities);
    void CreateSemaphores();
    void CreateImageViews();

    void Destroy();

    bool NeedsPresentModeUpdate() const;
    bool NeedsHdrOrVrrUpdate() const;
#ifdef VK_GOOGLE_display_timing
    void QueryDisplayTiming();
    bool ShouldPacePresent() const;
    u64 ComputeDesiredPresentTimeNs();
#endif

    VkSurfaceKHR_T* surface;

    const Device& device;
    Scheduler& scheduler;

    vk::SwapchainKHR swapchain;

    std::atomic<u32> image_count{0};
    std::vector<VkImage> images;
    std::vector<u64> resource_ticks;
    std::vector<vk::Semaphore> present_semaphores;
    std::vector<vk::Semaphore> render_semaphores;

    u32 width;
    u32 height;

    u32 image_index{};
    u32 frame_index{};

    VkFormat image_view_format{};
    VkExtent2D extent{};
    VkPresentModeKHR present_mode{};
    VkSurfaceFormatKHR surface_format{};
    std::atomic<VkColorSpaceKHR> active_color_space{VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    bool has_imm{false};
    bool has_mailbox{false};
    bool has_fifo_relaxed{false};
    bool has_fifo_latest_ready{false};
    bool current_hdr10_enabled{false};
    bool current_vrr_enabled{false};
#ifdef VK_KHR_PRESENT_WAIT_EXTENSION_NAME
    PFN_vkWaitForPresentKHR wait_for_present{};
    u64 present_wait_id{0};
#endif

    bool is_outdated{};
    bool is_suboptimal{};
    std::mutex present_mutex;
    u32 suboptimal_recreations{0};
    VkExtent2D last_suboptimal_extent{0, 0};
#ifdef VK_GOOGLE_display_timing
    PFN_vkGetRefreshCycleDurationGOOGLE get_refresh_cycle_duration{};
    PFN_vkGetPastPresentationTimingGOOGLE get_past_presentation_timing{};
    u64 refresh_duration_ns{0};
    u64 next_present_time_ns{0};
    u32 google_present_id{0};
    u32 consecutive_late_presents{0};
    u32 display_timing_bypass_frames{0};
    u64 last_checked_actual_present_ns{0};
#endif
    Common::PllFramePacer pll_pacer{};
};

} // namespace Vulkan
