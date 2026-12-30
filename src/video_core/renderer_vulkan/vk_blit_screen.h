// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <list>
#include <memory>

#include "core/frontend/framebuffer_layout.h"
#include "video_core/host1x/gpu_device_memory_manager.h"
#include "video_core/renderer_vulkan/present/layer.h"
#include "video_core/renderer_vulkan/present/post_process_pass.h"
#include "video_core/vulkan_common/vulkan_memory_allocator.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Core {
class System;
}

struct PresentFilters;

namespace Tegra {
struct FramebufferConfig;
}

namespace Settings {
enum class AntiAliasing : u32;
enum class ScalingFilter : u32;
} // namespace Settings

namespace Vulkan {

class Device;
class RasterizerVulkan;
class Scheduler;
class PresentManager;
class WindowAdaptPass;

struct Frame;

struct FramebufferTextureInfo {
    VkImage image{};
    VkImageView image_view{};
    VkImage depth_image{};
    VkImageView depth_image_view{};
    u32 width{};
    u32 height{};
    u32 scaled_width{};
    u32 scaled_height{};
};

class BlitScreen {
public:
    explicit BlitScreen(Tegra::MaxwellDeviceMemoryManager& device_memory, const Device& device,
                        MemoryAllocator& memory_allocator, PresentManager& present_manager,
                        Scheduler& scheduler, const PresentFilters& filters);
    ~BlitScreen();

    void DrawToFrame(const Device& device, RasterizerVulkan& rasterizer, Frame* frame,
                     std::span<const Tegra::FramebufferConfig> framebuffers,
                     const Layout::FramebufferLayout& layout, size_t current_swapchain_image_count,
                     VkFormat current_swapchain_view_format);

    void PrepareFrame(const Device& device, Frame* frame, const Layout::FramebufferLayout& layout);

    [[nodiscard]] vk::Framebuffer CreateFramebuffer(const Device& device, const Layout::FramebufferLayout& layout,
                                                    VkImageView image_view,
                                                    VkFormat current_view_format);

private:
    /// Waits only for the last GPU timeline tick that referenced this blitter's pass/layers.
    void WaitForResources();
    /// Drains all in-flight graphics and presentation work before destroying live passes/layers.
    void DrainAllPresentWork();
    /// Waits only for the specific frame's fence/tick before recreating its image & framebuffer.
    void WaitForFrame(Frame* frame);
    [[nodiscard]] bool NeedsWindowAdaptRecreate(size_t current_swapchain_image_count,
                                                VkFormat current_view_format) const;
    void SetWindowAdaptPass(const Device& device);
    vk::Framebuffer CreateFramebuffer(const Device& device, const VkImageView& image_view, VkExtent2D extent,
                                      VkRenderPass render_pass);

    Tegra::MaxwellDeviceMemoryManager& device_memory;
    MemoryAllocator& memory_allocator;
    PresentManager& present_manager;
    Scheduler& scheduler;
    const PresentFilters& filters;
    std::size_t image_count{};
    std::size_t image_index{};
    VkFormat swapchain_view_format{};

    Settings::ScalingFilter scaling_filter{};
    std::unique_ptr<WindowAdaptPass> window_adapt{};
    PostProcessPass post_process_pass{};
    std::list<Layer> layers{};

    VkExtent2D current_window_size{};
    float current_up_factor{1.0f};
    Settings::AntiAliasing current_anti_aliasing{};
    int post_shader_id{0};
    bool depth_3d_active{false};
    bool window_adapt_uses_present_frag{false};
    bool post_process_was_active{false};
    u64 window_adapt_generation{0};
    u64 last_draw_tick{0};
};

} // namespace Vulkan
