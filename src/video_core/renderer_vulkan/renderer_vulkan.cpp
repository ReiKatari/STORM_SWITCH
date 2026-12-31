// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <fmt/ranges.h>

#include "common/adpf.h"
#include "common/compat_registry.h"
#include "common/logging.h"
#include <ranges>
#include "common/scope_exit.h"
#include "common/settings.h"
#include "common/thermal_governor.h"
#include "core/dynamic_performance_scaler.h"
#include "core/dynamic_fps_ladder.h"
#include "core/cold_ram_pager.h"
#include "video_core/host1x/vk_video_decoder.h"
#include <chrono>
#include "core/core_timing.h"
#include "core/frontend/graphics_context.h"
#include "core/perf_bottleneck.h"
#include "video_core/capture.h"
#include "video_core/capture/hw_recorder.h"
#include "video_core/gpu.h"
#include "video_core/present.h"
#include "video_core/renderer_vulkan/present/util.h"
#include "video_core/nx2.h"
#include "video_core/renderer_vulkan/renderer_vulkan.h"
#include "video_core/renderer_vulkan/vk_blit_screen.h"
#include "video_core/renderer_vulkan/vk_rasterizer.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_state_tracker.h"
#include "video_core/renderer_vulkan/vk_swapchain.h"
#include "video_core/textures/decoders.h"
#include "video_core/vulkan_common/vulkan_debug_callback.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_instance.h"
#include "video_core/vulkan_common/vulkan_library.h"
#include "video_core/vulkan_common/vulkan_memory_allocator.h"
#include "video_core/vulkan_common/vulkan_surface.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"
#ifdef __ANDROID__
#include <jni.h>
#endif
namespace Vulkan {
namespace {

constexpr VkExtent2D CaptureImageSize{
    .width = VideoCore::Capture::LinearWidth,
    .height = VideoCore::Capture::LinearHeight,
};

#ifdef HAS_LSFG
[[nodiscard]] VkExtent2D GuestExtent(std::span<const Tegra::FramebufferConfig> framebuffers) {
    if (framebuffers.empty()) {
        return VkExtent2D{};
    }

    const auto& framebuffer = framebuffers.front();
    if (framebuffer.crop_rect.IsEmpty()) {
        return VkExtent2D{.width = framebuffer.width, .height = framebuffer.height};
    }
    return VkExtent2D{
        .width = static_cast<u32>(framebuffer.crop_rect.GetWidth()),
        .height = static_cast<u32>(framebuffer.crop_rect.GetHeight()),
    };
}
#endif

constexpr VkExtent3D CaptureImageExtent{
    .width = VideoCore::Capture::LinearWidth,
    .height = VideoCore::Capture::LinearHeight,
    .depth = VideoCore::Capture::LinearDepth,
};

constexpr VkFormat CaptureFormat = VK_FORMAT_A8B8G8R8_UNORM_PACK32;

std::string GetReadableVersion(u32 version) {
    return fmt::format("{}.{}.{}", VK_VERSION_MAJOR(version), VK_VERSION_MINOR(version),
                       VK_VERSION_PATCH(version));
}

std::string GetDriverVersion(const Device& device) {
    // Extracted from
    // https://github.com/SaschaWillems/vulkan.gpuinfo.org/blob/5dddea46ea1120b0df14eef8f15ff8e318e35462/functions.php#L308-L314
    const u32 version = device.GetDriverVersion();

    if (device.GetDriverID() == VK_DRIVER_ID_NVIDIA_PROPRIETARY) {
        const u32 major = (version >> 22) & 0x3ff;
        const u32 minor = (version >> 14) & 0x0ff;
        const u32 secondary = (version >> 6) & 0x0ff;
        const u32 tertiary = version & 0x003f;
        return fmt::format("{}.{}.{}.{}", major, minor, secondary, tertiary);
    }
    if (device.GetDriverID() == VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS) {
        const u32 major = version >> 14;
        const u32 minor = version & 0x3fff;
        return fmt::format("{}.{}", major, minor);
    }
    return GetReadableVersion(version);
}

std::string BuildCommaSeparatedExtensions(
    const std::set<std::string, std::less<>>& available_extensions) {
    return fmt::format("{}", fmt::join(available_extensions, ","));
}

} // Anonymous namespace

Device CreateDevice(const vk::Instance& instance, const vk::InstanceDispatch& dld, VkSurfaceKHR surface) {
    const std::vector<VkPhysicalDevice> devices = instance.EnumeratePhysicalDevices();
    if (devices.empty()) {
        LOG_ERROR(Render_Vulkan, "No Vulkan physical devices found!");
        throw vk::Exception(VK_ERROR_INITIALIZATION_FAILED);
    }
    u32 device_index = Settings::values.vulkan_device.GetValue();
    if (device_index >= u32(devices.size())) {
        LOG_WARNING(Render_Vulkan, "Invalid device index {}! Falling back to 0", device_index);
        device_index = 0;
    }
    const vk::PhysicalDevice physical_device(devices[device_index], dld);
    return Device(*instance, physical_device, surface, dld);
}

RendererVulkan::RendererVulkan(Core::Frontend::EmuWindow& emu_window,
                               Tegra::MaxwellDeviceMemoryManager& device_memory_,
                               Tegra::GPU& gpu_,
                               std::unique_ptr<Core::Frontend::GraphicsContext> context_,
                               std::string_view app_name)
try
    : RendererBase(emu_window, std::move(context_))
    , device_memory(device_memory_)
    , gpu(gpu_)
    , library(OpenLibrary(context.get()))
    , dld()
    // Create raw Vulkan instance first
    , instance(CreateInstance(*library,
                            dld,
                            VK_API_VERSION_1_1,
                            render_window.GetWindowInfo().type,
                            Settings::values.renderer_debug.GetValue(),
                            app_name))
    // Create debug messenger if debug is enabled
    , debug_messenger(Settings::values.renderer_debug ? CreateDebugUtilsCallback(instance)
                                                    : vk::DebugUtilsMessenger{})
    // Create surface
    , surface(CreateSurface(instance, render_window.GetWindowInfo()))
    , device(CreateDevice(instance, dld, *surface))
    , memory_allocator(device)
    , state_tracker()
    , scheduler(device, state_tracker)
    , swapchain(*surface,
                device,
                scheduler,
               render_window.GetFramebufferLayout().width,
               render_window.GetFramebufferLayout().height)
    , present_manager(instance,
                      render_window,
                      device,
                      memory_allocator,
                      scheduler,
                      swapchain,
                      surface)
    , blit_swapchain(device_memory,
                   device,
                   memory_allocator,
                   present_manager,
                   scheduler,
                   PresentFiltersForDisplay)
    , blit_capture(device_memory,
                   device,
                   memory_allocator,
                   present_manager,
                   scheduler,
                   PresentFiltersForDisplay)
    , blit_applet(device_memory,
                  device,
                  memory_allocator,
                  present_manager,
                  scheduler,
                  PresentFiltersForAppletCapture)
    , rasterizer(render_window, gpu, device_memory, device, memory_allocator, state_tracker, scheduler)
#ifdef HAS_LSFG
    , frame_gen(memory_allocator, scheduler)
#endif
{

    if (!device.IsOptimalBcnSupported() &&
        Settings::values.astc_recompression.GetValue() != Settings::AstcRecompression::Uncompressed) {
        LOG_INFO(Render_Vulkan, "Device does not support optimal BCn textures; safely defaulting ASTC recompression to Uncompressed");
        Settings::values.astc_recompression.SetValue(Settings::AstcRecompression::Uncompressed);
    }
    const bool selective_s2_bc3 =
        !device.IsOptimalAstcSupported() && device.IsOptimalBcnSupported() &&
        Settings::IsCurrentProgramSwitch2() &&
        Common::Compat::HasQuirk(Settings::GetCurrentProgramID(),
                                 Common::Compat::Quirk::ForceAstcBc3Recompression);
    VideoCommon::SetSelectiveAstcBc3Enabled(selective_s2_bc3);
    if (!device.IsOptimalAstcSupported() && device.IsOptimalBcnSupported() && device.IsXclipse() &&
        Settings::values.astc_recompression.GetValue() == Settings::AstcRecompression::Uncompressed) {
        LOG_INFO(Render_Vulkan,
                 "Xclipse GPU: enabling BC3/BC1 ASTC recompression to avoid uncompressed ASTC overhead");
        Settings::values.astc_recompression.SetValue(Settings::AstcRecompression::Bc3);
    } else if (selective_s2_bc3 &&
               Settings::values.astc_recompression.GetValue() == Settings::AstcRecompression::Uncompressed) {
        LOG_INFO(Render_Vulkan,
                 "Switch 2 on non-ASTC GPU: enabling selective giant-atlas (>=64 MiB) BC3 ASTC recompression; smaller/HUD textures keep GPU compute ASTC decode");
    }

    if (Settings::values.renderer_force_max_clock.GetValue() && device.ShouldBoostClocks()) {
        turbo_mode.emplace(instance, dld);
        scheduler.RegisterOnSubmit([this] { turbo_mode->QueueSubmitted(); });
    }
    VideoCore::VulkanVideoBridge::RegisterDevice({
        .instance = *instance,
        .physical_device = static_cast<VkPhysicalDevice>(device.GetPhysical()),
        .device = *device.GetLogical(),
        .get_instance_proc_addr = dld.vkGetInstanceProcAddr,
        .graphics_family = device.GetGraphicsFamily(),
        .transfer_family = device.GetTransferFamily(),
        .compute_family = device.GetComputeFamily(),
        .video_decode_family = device.GetVideoDecodeFamily(),
        .has_video_decode_queue = device.HasVideoDecodeQueue(),
        .support_h264 = device.SupportsVulkanVideoH264(),
        .support_h265 = device.SupportsVulkanVideoH265(),
        .support_vp9 = device.SupportsVulkanVideoVp9(),
    });

    // Dynamic Performance Scaler - Atmosphere-style adaptive resolution
    if (Settings::values.dynamic_performance_scaler.GetValue()) {
        float target_fps = 60.0f;
        switch (Settings::values.frame_pacing_mode.GetValue()) {
        case Settings::FramePacingMode::Target_30:
            target_fps = 30.0f;
            break;
        case Settings::FramePacingMode::Target_60:
            target_fps = 60.0f;
            break;
        case Settings::FramePacingMode::Target_Auto: {
            const bool nx2_120hz = Settings::IsCurrentProgramSwitch2() &&
                                   (!Settings::IsDockedMode() ||
                                    Settings::values.auto_60fps_unlock.GetValue() ||
                                    swapchain.GetDisplayRefreshHz() >= 110U);
            target_fps = nx2_120hz ? 120.0f : 60.0f;
            break;
        }
        case Settings::FramePacingMode::Target_90:
            target_fps = 90.0f;
            break;
        case Settings::FramePacingMode::Target_120:
            target_fps = 120.0f;
            break;
        case Settings::FramePacingMode::Target_144:
            target_fps = 144.0f;
            break;
        case Settings::FramePacingMode::Target_165:
            target_fps = 165.0f;
            break;
        case Settings::FramePacingMode::Target_240:
            target_fps = 240.0f;
            break;
        case Settings::FramePacingMode::Target_300:
            target_fps = 300.0f;
            break;
        case Settings::FramePacingMode::Target_Custom:
            target_fps = static_cast<float>(
                std::clamp<u16>(Settings::values.custom_fps_limit.GetValue(), 30U, 300U));
            break;
        default:
            target_fps = 60.0f;
            break;
        }
        performance_scaler = std::make_unique<Core::DynamicPerformanceScaler>();
        performance_scaler->Initialize(
            Settings::values.resolution_setup.GetValue(), target_fps);
        last_composite_time = std::chrono::steady_clock::now();
        LOG_INFO(Render_Vulkan, "Dynamic Performance Scaler enabled (target {:.0f} FPS)",
                 target_fps);
    } else {
        performance_scaler.reset();
    }

    Report();
} catch (const vk::Exception& exception) {
    LOG_ERROR(Render_Vulkan, "Vulkan initialization failed with error: {}", exception.what());
    throw std::runtime_error{fmt::format("Vulkan initialization error {}", exception.what())};
}

RendererVulkan::~RendererVulkan() {
    Core::ColdRamPager::Instance().Reset();
    VideoCore::VulkanVideoBridge::UnregisterDevice();
    Core::DynamicFpsLadder::Instance().Reset();
    rasterizer.CancelPendingAsyncWork();
    scheduler.RegisterOnSubmit([] {});
    present_manager.WaitPresent();
    scheduler.Finish();
    scheduler.Shutdown();
    void(device.GetLogical().WaitIdle());
    VideoCommon::SetSelectiveAstcBc3Enabled(false);
    Tegra::Nx2ClearSemaphoreRegions();
    Tegra::Nx2ClearSparseRegions();
    Tegra::Nx2ClearGpuWrittenPages();
    performance_scaler.reset();
}

void RendererVulkan::Composite(std::span<const Tegra::FramebufferConfig> framebuffers) {
    const auto composite_start = std::chrono::steady_clock::now();
    Common::ThermalGovernor::Instance().Poll();
    SCOPE_EXIT {
        const auto elapsed_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                    std::chrono::steady_clock::now() - composite_start)
                                    .count();
        const auto elapsed_us = static_cast<u64>(elapsed_ns > 0 ? (elapsed_ns / 1000LL) : 0LL);
        Core::PerfBottleneck::Instance().RecordFpsX10(
            elapsed_us > 100ULL ? static_cast<u32>((std::min<u64>)(10000000ULL / elapsed_us, 9999ULL))
                                : 0U);
        Core::PerfBottleneck::Instance().OnFrameComplete(elapsed_us);
        const s64 target_ns =
            (performance_scaler && Settings::values.dynamic_performance_scaler.GetValue())
                ? static_cast<s64>(performance_scaler->GetTargetFrameTime() * 1'000'000.0)
                : 16'666'667LL;
        Common::ADPF::ReportActualWorkDurationNs(elapsed_ns, target_ns);
        const u64 local_mem = device.GetDeviceLocalMemory();
        if (local_mem > 0 && device.CanReportMemoryUsage()) {
            Core::PerfBottleneck::Instance().RecordVramMb(
                static_cast<u32>(device.GetDeviceMemoryUsage() >> 20),
                static_cast<u32>(local_mem >> 20));
        }
        render_window.OnFrameDisplayed();
    };

    last_framebuffers.assign(framebuffers.begin(), framebuffers.end());

    // Synchronize any live resolution multiplier switch on the GPU thread BEFORE Present/BlitScreen
    // touches swapchain layers or scaled render targets.
    rasterizer.ApplyPendingResolutionChange();

    if (!render_window.IsShown()) {
        if (ConsumeMemoryFlushRequest()) {
            rasterizer.FlushMemoryCaches();
        }
        return;
    }
    if (rasterizer.FramePresentSkipped()) {
        // The screen keeps the last frame shown.
        gpu.RendererFrameEndNotify();
        rasterizer.TickFrame();
        if (ConsumeMemoryFlushRequest()) {
            rasterizer.FlushMemoryCaches();
        }
        return;
    }

    const auto current_extent = swapchain.GetExtent();
    Layout::FramebufferLayout effective_layout = render_window.GetFramebufferLayout();
    if (current_extent.width > 0 && current_extent.height > 0 &&
        (current_extent.width != effective_layout.width || current_extent.height != effective_layout.height)) {
        render_window.UpdateCurrentFramebufferLayout(current_extent.width, current_extent.height);
        effective_layout = render_window.GetFramebufferLayout();
        if (effective_layout.width != current_extent.width || effective_layout.height != current_extent.height) {
            effective_layout = Layout::DefaultFrameLayout(current_extent.width, current_extent.height);
        }
    }

    // Frame composition proceeds directly without skipping to preserve smooth VSync pacing

    RenderScreenshot(framebuffers);
    if (VideoCore::HwRecorder::Instance().IsActive()) {
        const auto& cap_layout = render_window.GetFramebufferLayout();
        if (cap_layout.width >= 16 && cap_layout.height >= 16) {
            const auto cap_buf = RenderToBuffer(
                framebuffers, cap_layout, VK_FORMAT_B8G8R8A8_UNORM,
                static_cast<VkDeviceSize>(cap_layout.width) * cap_layout.height * 4U);
            VideoCore::HwRecorder::Instance().SubmitFrame(
                cap_buf.Mapped().data(), cap_layout.width, cap_layout.height, cap_layout.width * 4U);
        }
    }
    gpu.UpdateDepth3DTiltFromHID();

    Frame* frame = present_manager.GetRenderFrame();

    scheduler.RequestOutsideRenderPassOperationContext();
    blit_swapchain.DrawToFrame(device, rasterizer, frame, framebuffers,
                               effective_layout, swapchain.GetImageCount(),
                               swapchain.GetImageViewFormat());

#ifdef HAS_LSFG
    if (Settings::values.frame_gen.GetValue() || Settings::values.enable_frame_interpolation.GetValue()) {
        void(frame_gen.WantedGenerations(present_manager.MaxExtraFrames()));

        frame_gen.Process(device, frame, swapchain.GetImageFormat(), GuestExtent(framebuffers));

        const size_t generated_frames = frame_gen.GeneratedFrameCount();
        if (generated_frames > 0) {
            for (size_t generation = 0; generation < generated_frames; ++generation) {
                Frame* generated = present_manager.GetRenderFrame();
                blit_swapchain.PrepareFrame(device, generated, effective_layout);
                frame_gen.GenerateInto(device, generated, generation);
                scheduler.Flush(*generated->render_ready);
                present_manager.Present(generated);
            }
        }
    }
#endif

    scheduler.Flush(*frame->render_ready);

    present_manager.Present(frame);
    scheduler.DispatchWork();

    gpu.RendererFrameEndNotify();
    rasterizer.TickFrame();

    // Issue #115: Execute user-requested VRAM/cache trim cleanly on the GPU thread at frame end.
    if (ConsumeMemoryFlushRequest()) {
        rasterizer.FlushMemoryCaches();
    }

    // Dynamic Performance Scaler & Dynamic FPS Cap Ladder - feed frame time with thermal pressure
    Core::ColdRamPager::Instance().Tick(device_memory.BackingBasePointer(), device_memory.GetBackingSize());
    const auto end_time = std::chrono::steady_clock::now();
    if (last_composite_time.time_since_epoch().count() != 0) {
        const double frame_ms =
            std::chrono::duration<double, std::milli>(end_time - last_composite_time).count();
        Core::DynamicFpsLadder::Instance().ReportFrame(frame_ms, swapchain.GetDisplayRefreshHz());
        if (Settings::values.dynamic_performance_scaler.GetValue() && performance_scaler) {
            performance_scaler->ReportFrameTimeWithThermal(frame_ms);
        }
    }
    last_composite_time = end_time;
}

void RendererVulkan::RefreshPresent() {
    if (last_framebuffers.empty()) {
        return;
    }
    const auto framebuffers_copy = last_framebuffers;
    if (renderer_settings.screenshot_requested) {
        RenderScreenshot(framebuffers_copy);
    }
    if (!render_window.IsShown()) {
        return;
    }
    Composite(framebuffers_copy);
}

void RendererVulkan::Report() const {
    using namespace Common::Literals;
    const std::string vendor_name{device.GetVendorName()};
    const std::string model_name{device.GetModelName()};
    const std::string driver_version = GetDriverVersion(device);
    const std::string driver_name = fmt::format("{} {}", vendor_name, driver_version);

    const VkDriverId driver_id = device.GetDriverID();
    std::string driver_summary;
    if (driver_id == VK_DRIVER_ID_MESA_TURNIP) {
        const std::string custom_display_name = Vulkan::GetCustomDriverDisplayName();
        if (!custom_display_name.empty()) {
            driver_summary = custom_display_name;
        } else {
            driver_summary = "Mesa Turnip";
        }
    } else if (driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY) {
        driver_summary = fmt::format("Qualcomm {}", driver_version);
    } else {
        driver_summary = fmt::format("{} {}", vendor_name, driver_version);
    }
    Vulkan::SetActiveVulkanDriverSummary(driver_summary);

    const std::string api_version = GetReadableVersion(device.ApiVersion());

    const std::string extensions = BuildCommaSeparatedExtensions(device.GetAvailableExtensions());

    const auto physical_vram = static_cast<f64>(device.GetDevicePhysicalMemory()) / f64{1_GiB};
    const auto available_vram = static_cast<f64>(device.GetDeviceLocalMemory()) / f64{1_GiB};

    LOG_INFO(Render_Vulkan, "Driver: {}", driver_name);
    LOG_INFO(Render_Vulkan, "Device: {}", model_name);
    LOG_INFO(Render_Vulkan, "Vulkan: {}", api_version);
    LOG_INFO(Render_Vulkan, "Physical VRAM: {:.2f} GiB", physical_vram);
    LOG_INFO(Render_Vulkan, "Available VRAM: {:.2f} GiB", available_vram);
    LOG_INFO(Render_Vulkan, "Depth clip enable (VK_EXT_depth_clip_enable): {}",
             device.IsExtDepthClipEnableSupported() ? "supported" : "not supported");
}

vk::Buffer RendererVulkan::RenderToBuffer(std::span<const Tegra::FramebufferConfig> framebuffers,
                                          const Layout::FramebufferLayout& layout, VkFormat format,
                                          VkDeviceSize buffer_size) {
    auto frame = [&]() {
        Frame f{};
        f.width = layout.width;
        f.height = layout.height;
        f.image =
            CreateWrappedImage(memory_allocator, VkExtent2D{layout.width, layout.height}, format);
        f.image_view = CreateWrappedImageView(device, f.image, format);
        f.framebuffer = blit_capture.CreateFramebuffer(device, layout, *f.image_view, format);
        return f;
    }();

    auto dst_buffer = CreateWrappedBuffer(memory_allocator, buffer_size, MemoryUsage::Download);
    blit_capture.DrawToFrame(device, rasterizer, &frame, framebuffers, layout, 1, format);

    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([image = *frame.image, buffer = *dst_buffer,
                      extent = VkExtent3D{layout.width, layout.height, 1}](vk::CommandBuffer cmdbuf) {
        DownloadColorImage(cmdbuf, image, buffer, extent);
    });

    // Ensure the copy is fully completed before saving the capture
    scheduler.Finish();

    // Copy backing image data to the capture buffer
    dst_buffer.Invalidate();
    return dst_buffer;
}

void RendererVulkan::RenderScreenshot(std::span<const Tegra::FramebufferConfig> framebuffers) {
    Layout::FramebufferLayout layout{};
    void* bits = nullptr;
    std::function<void(bool)> callback;
    {
        std::scoped_lock lk{screenshot_mutex};
        if (!renderer_settings.screenshot_requested) {
            return;
        }
        layout = renderer_settings.screenshot_framebuffer_layout;
        bits = renderer_settings.screenshot_bits;
        callback = renderer_settings.screenshot_complete_callback;
    }

    const auto dst_buffer = RenderToBuffer(framebuffers, layout, VK_FORMAT_B8G8R8A8_UNORM,
                                           layout.width * layout.height * 4);

    if (bits != nullptr) {
        std::memcpy(bits, dst_buffer.Mapped().data(), dst_buffer.Mapped().size());
    }
    {
        std::scoped_lock lk{screenshot_mutex};
        renderer_settings.screenshot_requested = false;
        renderer_settings.screenshot_bits = nullptr;
        renderer_settings.screenshot_complete_callback = {};
    }
    if (callback) {
        callback(false);
    }
}

std::vector<u8> RendererVulkan::GetAppletCaptureBuffer() {
    using namespace VideoCore::Capture;

    std::vector<u8> out(VideoCore::Capture::TiledSize);

    if (!last_framebuffers.empty()) {
        RenderAppletCaptureLayer(last_framebuffers);
    }

    if (!applet_frame.image) {
        return out;
    }

    const auto dst_buffer =
        CreateWrappedBuffer(memory_allocator, VideoCore::Capture::TiledSize, MemoryUsage::Download);

    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([image = *applet_frame.image, buffer = *dst_buffer,
                      extent = CaptureImageExtent](vk::CommandBuffer cmdbuf) {
        DownloadColorImage(cmdbuf, image, buffer, extent);
    });

    // Ensure the copy is fully completed before writing the capture
    scheduler.Finish();

    // Swizzle image data to the capture buffer
    dst_buffer.Invalidate();
    Tegra::Texture::SwizzleTexture(out, dst_buffer.Mapped(), BytesPerPixel, LinearWidth,
                                   LinearHeight, LinearDepth, BlockHeight, BlockDepth);

    return out;
}

void RendererVulkan::RenderAppletCaptureLayer(
    std::span<const Tegra::FramebufferConfig> framebuffers) {
    if (!applet_frame.image) {
        applet_frame.image = CreateWrappedImage(memory_allocator, CaptureImageSize, CaptureFormat);
        applet_frame.image_view = CreateWrappedImageView(device, applet_frame.image, CaptureFormat);
        applet_frame.framebuffer = blit_applet.CreateFramebuffer(device,
            VideoCore::Capture::Layout, *applet_frame.image_view, CaptureFormat);
    }

    scheduler.RequestOutsideRenderPassOperationContext();
    blit_applet.DrawToFrame(device, rasterizer, &applet_frame, framebuffers, VideoCore::Capture::Layout, 1,
                            CaptureFormat);
    scheduler.InvalidateState();
}

} // namespace Vulkan
