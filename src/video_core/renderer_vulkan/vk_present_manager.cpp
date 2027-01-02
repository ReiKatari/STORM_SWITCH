// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <chrono>
#include <thread>
#include <boost/container/static_vector.hpp>
#include "common/memory_detect.h"
#include "common/settings.h"
#include "common/thread.h"
#include "core/frontend/emu_window.h"
#ifdef HAS_LSFG
#include "video_core/renderer_vulkan/present/lsfg_common.h"
#endif
#include "video_core/renderer_vulkan/vk_present_manager.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_swapchain.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_surface.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {


namespace {

constexpr size_t MAX_FRAMES_IN_FLIGHT = 7;
#ifdef HAS_LSFG
static_assert(MAX_FRAMES_IN_FLIGHT <= LSFG_MAX_TARGETS);
#endif

bool CanStoreToFrame(const vk::PhysicalDevice& physical_device, VkFormat format) {
    const VkFormatProperties props{physical_device.GetFormatProperties(format)};
    return (props.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) != 0;
}

bool CanBlitToSwapchain(const vk::PhysicalDevice& physical_device, VkFormat format) {
    const VkFormatProperties props{physical_device.GetFormatProperties(format)};
    return (props.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT);
}

bool AreFormatsViewCompatible(VkFormat a, VkFormat b) {
    if (a == VK_FORMAT_UNDEFINED || b == VK_FORMAT_UNDEFINED) {
        return false;
    }
    if (a == b) {
        return true;
    }
    const auto is_bgra8 = [](VkFormat f) {
        return f == VK_FORMAT_B8G8R8A8_UNORM || f == VK_FORMAT_B8G8R8A8_SRGB;
    };
    const auto is_rgba8 = [](VkFormat f) {
        return f == VK_FORMAT_R8G8B8A8_UNORM || f == VK_FORMAT_R8G8B8A8_SRGB;
    };
    const auto is_abgr8 = [](VkFormat f) {
        return f == VK_FORMAT_A8B8G8R8_UNORM_PACK32 || f == VK_FORMAT_A8B8G8R8_SRGB_PACK32;
    };
    return (is_bgra8(a) && is_bgra8(b)) || (is_rgba8(a) && is_rgba8(b)) ||
           (is_abgr8(a) && is_abgr8(b));
}

[[nodiscard]] VkImageSubresourceLayers MakeImageSubresourceLayers() {
    return VkImageSubresourceLayers{
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .mipLevel = 0,
        .baseArrayLayer = 0,
        .layerCount = 1,
    };
}

[[nodiscard]] VkImageBlit MakeImageBlit(s32 frame_width, s32 frame_height, s32 swapchain_width,
                                        s32 swapchain_height) {
    return VkImageBlit{
        .srcSubresource = MakeImageSubresourceLayers(),
        .srcOffsets =
            {
                {
                    .x = 0,
                    .y = 0,
                    .z = 0,
                },
                {
                    .x = frame_width,
                    .y = frame_height,
                    .z = 1,
                },
            },
        .dstSubresource = MakeImageSubresourceLayers(),
        .dstOffsets =
            {
                {
                    .x = 0,
                    .y = 0,
                    .z = 0,
                },
                {
                    .x = swapchain_width,
                    .y = swapchain_height,
                    .z = 1,
                },
            },
    };
}

[[nodiscard]] VkImageCopy MakeImageCopy(u32 frame_width, u32 frame_height, u32 swapchain_width,
                                        u32 swapchain_height) {
    return VkImageCopy{
        .srcSubresource = MakeImageSubresourceLayers(),
        .srcOffset =
            {
                .x = 0,
                .y = 0,
                .z = 0,
            },
        .dstSubresource = MakeImageSubresourceLayers(),
        .dstOffset =
            {
                .x = 0,
                .y = 0,
                .z = 0,
            },
        .extent =
            {
                .width = (std::min)(frame_width, swapchain_width),
                .height = (std::min)(frame_height, swapchain_height),
                .depth = 1,
            },
    };
}

} // Anonymous namespace

PresentManager::PresentManager(const vk::Instance& instance_,
                               Core::Frontend::EmuWindow& render_window_,
                               const Device& device_,
                               MemoryAllocator& memory_allocator_,
                               Scheduler& scheduler_,
                               Swapchain& swapchain_,
                               vk::SurfaceKHR& surface_)
    : instance{instance_}
    , render_window{render_window_}
    , device{device_}
    , memory_allocator{memory_allocator_}
    , scheduler{scheduler_}
    , swapchain{swapchain_}
    , surface{surface_}
    , blit_supported{CanBlitToSwapchain(device.GetPhysical(), swapchain.GetImageViewFormat())}
    , storage_supported{CanStoreToFrame(device.GetPhysical(), swapchain.GetImageFormat())}
    , use_present_thread{Settings::values.async_presentation.GetValue()}
{
    last_frame_gen_enabled = Settings::values.frame_gen.GetValue() || Settings::values.enable_frame_interpolation.GetValue();
    last_eco_pacing_enabled = Settings::values.eco_frame_pacing.GetValue();
    const auto& init_layout = render_window.GetFramebufferLayout();
    if (init_layout.width > 0 && init_layout.height > 0) {
        Settings::values.active_window_aspect_ratio.store(
            static_cast<f32>(init_layout.width) / static_cast<f32>(init_layout.height),
            std::memory_order_relaxed);
    }
    SetImageCount();

    auto& dld = device.GetLogical();
    cmdpool = dld.CreateCommandPool({
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .pNext = nullptr,
        .flags =
            VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = device.GetGraphicsFamily(),
    });
    auto cmdbuffers = cmdpool.Allocate(image_count);

    frames.reserve(MAX_FRAMES_IN_FLIGHT);
    frames.resize(image_count);
    for (u32 i = 0; i < frames.size(); i++) {
        Frame& frame = frames[i];
        frame.index = i;
        frame.cmdbuf = vk::CommandBuffer{cmdbuffers[i], device.GetDispatchLoader()};
        frame.render_ready = dld.CreateSemaphore({
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
        });
        frame.present_done = dld.CreateFence({
            .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
        });
        free_queue.push_back(&frame);
    }

    if (use_present_thread) {
        present_thread = std::jthread([this](std::stop_token token) { PresentThread(token); });
    }
}

PresentManager::~PresentManager() {
    if (use_present_thread) {
        present_thread.request_stop();
        {
            std::unique_lock lock{queue_mutex};
            frame_cv.notify_all();
        }
        if (present_thread.joinable()) {
            present_thread.join();
        }
    }
    WaitSwapchainFrames();
}

Frame* PresentManager::GetRenderFrame() {
    // Wait passively for free presentation frames (zero busy polling).
    // When Eco Frame Pacing is active (and FrameGen is OFF), cap buffered frames cleanly.
    std::unique_lock lock{free_mutex};
    const bool fg_active = Settings::values.frame_gen.GetValue() ||
                           Settings::values.enable_frame_interpolation.GetValue();
    const bool eco_pacing = Settings::values.eco_frame_pacing.GetValue() && !fg_active;
    const size_t sc_images = swapchain.GetImageCount();
    const size_t eco_cap = std::clamp<size_t>(sc_images > 0 ? sc_images : 2, 2, 3);
    const size_t min_free_required =
        (eco_pacing && frames.size() > eco_cap) ? (frames.size() - eco_cap + 1) : 1;
    free_cv.wait(lock, [this, min_free_required] { return free_queue.size() >= min_free_required; });

    // Take the frame from the queue
    Frame* frame = free_queue.front();
    free_queue.pop_front();

    // Wait for the presentation to be finished so all frame resources are free
    if (frame->is_submitted) {
        frame->present_done.Wait();
        frame->present_done.Reset();
        frame->is_submitted = false;
        frame->used_swapchain = false;
        frame->blit_tick = 0;
    }

    return frame;
}

void PresentManager::Present(Frame* frame) {
    if (use_present_thread) {
        scheduler.Record([this, frame](vk::CommandBuffer) {
            std::unique_lock lock{queue_mutex};
            present_queue.push_back(frame);
            frame_cv.notify_one();
        });
    } else {
        scheduler.WaitWorker();
        CopyToSwapchain(frame);
        std::scoped_lock fl{free_mutex};
        free_queue.push_back(frame);
        free_cv.notify_one();
    }
}

size_t PresentManager::MaxExtraFrames() const {
    return image_count > 0 ? (image_count - 1) : 0;
}

VkColorSpaceKHR PresentManager::GetSwapchainColorSpace() const noexcept {
    return swapchain.GetColorSpace();
}

void PresentManager::RecreateFrame(Frame* frame, u32 width, u32 height, VkFormat image_view_format,
                                   VkRenderPass rd) {
    auto& dld = device.GetLogical();

    const VkFormat swapchain_image_format = swapchain.GetImageFormat();
    const VkFormat effective_view_format =
        (image_view_format != VK_FORMAT_UNDEFINED)
            ? image_view_format
            : (swapchain_image_format != VK_FORMAT_UNDEFINED ? swapchain.GetImageViewFormat()
                                                             : VK_FORMAT_B8G8R8A8_UNORM);
    const VkFormat frame_image_format =
        (swapchain_image_format != VK_FORMAT_UNDEFINED &&
         AreFormatsViewCompatible(swapchain_image_format, effective_view_format))
            ? swapchain_image_format
            : effective_view_format;

    frame->width = width;
    frame->height = height;
    frame->image_view_format = effective_view_format;
    frame->blit_tick = 0;

    const bool frame_storage_supported =
        (frame_image_format == swapchain_image_format)
            ? storage_supported
            : CanStoreToFrame(device.GetPhysical(), frame_image_format);
    const VkImageUsageFlags storage_usage =
        frame_storage_supported ? static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_STORAGE_BIT) : 0;

    frame->image = memory_allocator.CreateImage({
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = nullptr,
        .flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = frame_image_format,
        .extent =
            {
                .width = width,
                .height = height,
                .depth = 1,
            },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | storage_usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    });

    frame->image_view = dld.CreateImageView({
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .image = *frame->image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = effective_view_format,
        .components =
            {
                .r = VK_COMPONENT_SWIZZLE_IDENTITY,
                .g = VK_COMPONENT_SWIZZLE_IDENTITY,
                .b = VK_COMPONENT_SWIZZLE_IDENTITY,
                .a = VK_COMPONENT_SWIZZLE_IDENTITY,
            },
        .subresourceRange =
            {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel = 0,
                .levelCount = 1,
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
    });

    frame->storage_view = vk::ImageView{};
    if (frame_storage_supported) {
        frame->storage_view = dld.CreateImageView({
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .image = *frame->image,
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = frame_image_format,
            .components =
                {
                    .r = VK_COMPONENT_SWIZZLE_IDENTITY,
                    .g = VK_COMPONENT_SWIZZLE_IDENTITY,
                    .b = VK_COMPONENT_SWIZZLE_IDENTITY,
                    .a = VK_COMPONENT_SWIZZLE_IDENTITY,
                },
            .subresourceRange =
                {
                    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                    .baseMipLevel = 0,
                    .levelCount = 1,
                    .baseArrayLayer = 0,
                    .layerCount = 1,
                },
        });
    }

    const VkImageView image_view{*frame->image_view};
    frame->framebuffer = dld.CreateFramebuffer({
        .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .renderPass = rd,
        .attachmentCount = 1,
        .pAttachments = &image_view,
        .width = width,
        .height = height,
        .layers = 1,
    });
}

void PresentManager::WaitPresent() {
    if (!use_present_thread) {
        return;
    }

    // Wait for the present queue to be empty
    {
        std::unique_lock queue_lock{queue_mutex};
        frame_cv.wait_for(queue_lock, std::chrono::seconds(3), [this] { return present_queue.empty(); });
    }

    // The above condition will be satisfied when the last frame is taken from the queue.
    // To ensure that frame has been presented as well take hold of the swapchain
    // mutex.
    std::scoped_lock swapchain_lock{swapchain_mutex};
}

void PresentManager::PresentThread(std::stop_token token) {
    Common::SetCurrentThreadName("VulkanPresent");
    const auto apply_present_thread_affinity = [](bool eco_cores) {
        if (eco_cores) {
            Common::SetCurrentThreadPriority(Common::ThreadPriority::Normal);
            Common::SetCurrentThreadToEfficiencyCores();
        } else {
            Common::SetCurrentThreadPriority(Common::ThreadPriority::High);
            Common::SetCurrentThreadToPerformanceCores();
        }
    };
    bool last_eco_cores = Settings::values.eco_frame_pacing.GetValue() ||
                          Settings::values.eco_thermal_mode.GetValue() ||
                          device.IsTiler();
    apply_present_thread_affinity(last_eco_cores);

    while (!token.stop_requested()) {
        std::unique_lock lock{queue_mutex};
        // Wait passively for presentation frames (zero busy polling)
        frame_cv.wait(lock, token, [this] { return !present_queue.empty(); });
        if (!token.stop_requested()) {
            const bool want_eco_cores = Settings::values.eco_frame_pacing.GetValue() ||
                                        Settings::values.eco_thermal_mode.GetValue() ||
                                        device.IsTiler();
            if (want_eco_cores != last_eco_cores) {
                last_eco_cores = want_eco_cores;
                apply_present_thread_affinity(last_eco_cores);
            }

            // Take the frame and notify anyone waiting
            Frame* frame = present_queue.front();
            present_queue.pop_front();
            frame_cv.notify_one();

            // By exchanging the lock ownership we take the swapchain lock
            // before the queue lock goes out of scope. This way the swapchain
            // lock in WaitPresent is guaranteed to occur after here.
            std::exchange(lock, std::unique_lock{swapchain_mutex});

            CopyToSwapchain(frame);

            // Free the frame for reuse
            std::scoped_lock fl{free_mutex};
            free_queue.push_back(frame);
            free_cv.notify_one();
        }
    }
}

void PresentManager::WaitSwapchainFrames() {
    bool waited_any = false;
    {
        std::scoped_lock lock{free_mutex};
        boost::container::static_vector<VkFence, MAX_FRAMES_IN_FLIGHT> swapchain_fences;
        boost::container::static_vector<Frame*, MAX_FRAMES_IN_FLIGHT> swapchain_frames;
        for (Frame& f : frames) {
            if (f.is_submitted && f.used_swapchain) {
                swapchain_fences.push_back(*f.present_done);
                swapchain_frames.push_back(&f);
            }
        }
        if (!swapchain_fences.empty()) {
            waited_any = true;
            constexpr u64 WAIT_TIMEOUT_NS = 2'000'000'000ULL;
            const VkResult wait_res =
                device.GetLogical().WaitFences(swapchain_fences, true, WAIT_TIMEOUT_NS);
            if (wait_res == VK_SUCCESS) {
                device.GetLogical().ResetFences(swapchain_fences);
                for (Frame* f : swapchain_frames) {
                    f->is_submitted = false;
                    f->used_swapchain = false;
                    f->blit_tick = 0;
                }
            } else if (wait_res == VK_ERROR_DEVICE_LOST) {
                device.ReportLoss("PresentManager::WaitSwapchainFrames");
            } else {
                LOG_WARNING(Render_Vulkan,
                            "WaitSwapchainFrames timed out or failed ({}); waiting per-frame",
                            static_cast<s32>(wait_res));
                for (Frame* f : swapchain_frames) {
                    const VkResult res = f->present_done.Wait();
                    if (res == VK_SUCCESS) {
                        f->present_done.Reset();
                        f->is_submitted = false;
                        f->used_swapchain = false;
                        f->blit_tick = 0;
                    } else if (res == VK_ERROR_DEVICE_LOST) {
                        device.ReportLoss("PresentManager::WaitSwapchainFrames");
                        break;
                    }
                }
            }
        }
    }
    // Always drain presentation/graphics queues via swapchain.WaitPresentIdle() which acquires
    // scheduler.submit_mutex when graphics_family == present_family (VUID-vkQueueWaitIdle).
    if (waited_any) {
        swapchain.WaitPresentIdle();
    }
}

void PresentManager::RecreateSwapchain(Frame* frame) {
    WaitSwapchainFrames();
    const auto& layout = render_window.GetFramebufferLayout();
    const u32 target_w = (layout.width > 0) ? layout.width : (frame ? frame->width : 0);
    const u32 target_h = (layout.height > 0) ? layout.height : (frame ? frame->height : 0);
    const auto now = std::chrono::steady_clock::now();
    // Coalesce burst swapchain recreations (e.g. Exclusive fullscreen / rapid resize on NVIDIA).
    if (last_recreate_time_.time_since_epoch().count() != 0 &&
        target_w == last_requested_w && target_h == last_requested_h &&
        (now - last_recreate_time_) < std::chrono::milliseconds(40)) {
        return;
    }
    if (target_w == 0 || target_h == 0) {
        return;
    }
    // Synchronized drain of queued work before destroying oldSwapchain inside vkCreateSwapchainKHR.
    swapchain.WaitPresentIdle();
    last_recreate_time_ = now;
    last_requested_w = target_w;
    last_requested_h = target_h;
    swapchain.Create(*surface, target_w, target_h); // Pass raw pointer
    const auto actual_extent = swapchain.GetExtent();
    if (actual_extent.width > 0 && actual_extent.height > 0) {
        Settings::values.active_window_aspect_ratio.store(
            static_cast<f32>(actual_extent.width) / static_cast<f32>(actual_extent.height),
            std::memory_order_relaxed);
    }
    if (actual_extent.width > 0 && actual_extent.height > 0 &&
        (actual_extent.width != layout.width || actual_extent.height != layout.height)) {
        render_window.UpdateCurrentFramebufferLayout(actual_extent.width, actual_extent.height);
    }
    if (swapchain.GetImageViewFormat() != VK_FORMAT_UNDEFINED) {
        blit_supported = CanBlitToSwapchain(device.GetPhysical(), swapchain.GetImageViewFormat());
    }
    if (swapchain.GetImageFormat() != VK_FORMAT_UNDEFINED) {
        storage_supported = CanStoreToFrame(device.GetPhysical(), swapchain.GetImageFormat());
    }
    SetImageCount();
}

void PresentManager::SetImageCount() {
    // We cannot have more than 7 images in flight at any given time.
    // FRAMES_IN_FLIGHT is 8, and the cache TICKS_TO_DESTROY is 8.
    // Mali drivers will give us 6.
    if (Settings::values.frame_gen.GetValue() || Settings::values.enable_frame_interpolation.GetValue()) {
        const size_t generations = Settings::FrameGenMaxGenerations();
        const size_t queued_composites = Settings::values.frame_gen_queue_target.GetValue() + 1;
        image_count =
            std::clamp<size_t>((generations + 1) * queued_composites, swapchain.GetImageCount(),
                               MAX_FRAMES_IN_FLIGHT);
        // Clamp images-in-flight safely on Mali and tile-based mobile GPUs
        if (device.GetDriverID() == VK_DRIVER_ID_ARM_PROPRIETARY || device.IsTiler()) {
            image_count = std::min(image_count, size_t{6});
        }
    } else {
        const size_t sc_count = (std::max<size_t>)(1, swapchain.GetImageCount());
        constexpr u64 LOW_RAM_THRESHOLD_BYTES = (4ULL << 30) + (512ULL << 20); // 4.5 GiB
        const u64 total_ram = Common::GetMemInfo().TotalPhysicalMemory;
        const bool is_low_ram = total_ram > 0 && total_ram <= LOW_RAM_THRESHOLD_BYTES;
        const bool eco_pacing = Settings::values.eco_frame_pacing.GetValue();

        if (is_low_ram) {
            image_count = (std::min<size_t>)(sc_count, 3);
        } else if (eco_pacing && !Settings::values.low_latency_display.GetValue()) {
            image_count = std::clamp<size_t>(sc_count, 2, 3);
        } else {
            const size_t min_count = use_present_thread ? 4ULL : sc_count;
            const size_t target_count = use_present_thread ? (sc_count + 1) : sc_count;
            image_count = std::clamp<size_t>((std::max)(target_count, min_count), sc_count,
                                             MAX_FRAMES_IN_FLIGHT);
        }
#ifdef __ANDROID__
        if (use_present_thread && Settings::values.vsync_mode.GetValue() == Settings::VSyncMode::Mailbox) {
            image_count = (std::min)(image_count, size_t{2});
        }
#endif
    }

    if (frames.size() < image_count && cmdpool) {
        std::unique_lock lock{free_mutex};
        const size_t old_size = frames.size();
        const size_t diff = image_count - old_size;
        auto& dld = device.GetLogical();
        auto cmdbuffers = cmdpool.Allocate(diff);
        for (size_t i = 0; i < diff; i++) {
            const size_t idx = old_size + i;
            frames.emplace_back();
            Frame& frame = frames.back();
            frame.index = static_cast<u32>(idx);
            frame.cmdbuf = vk::CommandBuffer{cmdbuffers[i], device.GetDispatchLoader()};
            frame.render_ready = dld.CreateSemaphore({
                .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
            });
            frame.present_done = dld.CreateFence({
                .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
            });
            free_queue.push_back(&frame);
        }
        free_cv.notify_all();
    }
}

void PresentManager::DrainSkippedFrame(Frame* frame) {
    if (!frame || scheduler.IsLost()) {
        return;
    }
    vk::CommandBuffer cmdbuf{frame->cmdbuf};
    cmdbuf.Begin({
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .pNext = nullptr,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        .pInheritanceInfo = nullptr,
    });
    cmdbuf.End();
    const VkSemaphore wait_sem = *frame->render_ready;
    static constexpr VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    const VkSubmitInfo submit_info{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .pNext = nullptr,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &wait_sem,
        .pWaitDstStageMask = &wait_stage,
        .commandBufferCount = 1,
        .pCommandBuffers = cmdbuf.address(),
        .signalSemaphoreCount = 0,
        .pSignalSemaphores = nullptr,
    };
    std::scoped_lock submit_lock{scheduler.submit_mutex};
    if (device.GetGraphicsQueue().Submit(submit_info, *frame->present_done) == VK_SUCCESS) {
        frame->is_submitted = true;
        frame->used_swapchain = false;
    }
}

void PresentManager::CopyToSwapchain(Frame* frame) {
    if (Settings::values.enable_frame_skipping.GetValue()) {
        bool queue_backed_up = false;
        if (use_present_thread) {
            std::scoped_lock lock{queue_mutex};
            queue_backed_up = present_queue.size() >= 4;
        }
        // Only skip when the presentation queue actually backs up, never twice in a row.
        if (queue_backed_up && consecutive_skips == 0) {
            ++consecutive_skips;
            DrainSkippedFrame(frame);
            return;
        }
    }
    consecutive_skips = 0;

    const bool current_fg = Settings::values.frame_gen.GetValue() || Settings::values.enable_frame_interpolation.GetValue();
    bool requires_recreation = (current_fg != last_frame_gen_enabled) || surface_was_lost || !surface;
    if (current_fg != last_frame_gen_enabled) {
        last_frame_gen_enabled = current_fg;
    }

    int retry_count = 0;
    while (true) {
        if (scheduler.IsLost()) {
            return;
        }
        if (use_present_thread && present_thread.get_stop_token().stop_requested()) {
            return;
        }
#ifdef __ANDROID__
        if (render_window.GetWindowInfo().render_surface == nullptr) {
            surface_was_lost = true;
            DrainSkippedFrame(frame);
            return;
        }
#endif
        try {
            // Recreate surface and swapchain if needed.
            if (requires_recreation) {
#ifdef __ANDROID__
                // Must tear down existing VkSwapchainKHR and VkSurfaceKHR BEFORE calling
                // vkCreateAndroidSurfaceKHR, because Android allows only one connected Vulkan
                // surface per ANativeWindow (otherwise VK_ERROR_INITIALIZATION_FAILED is thrown).
                // Wait only on fences of frames that actually used the outgoing swapchain instead
                // of stalling the entire device with vkDeviceWaitIdle.
                WaitSwapchainFrames();
                swapchain.Create(nullptr, 0, 0);
                surface.reset();
                if (render_window.GetWindowInfo().render_surface == nullptr) {
                    surface_was_lost = true;
                    DrainSkippedFrame(frame);
                    return;
                }
                surface = CreateSurface(instance, render_window.GetWindowInfo());
#endif
                RecreateSwapchain(frame);
                requires_recreation = false;
                surface_was_lost = false;
            }

            // Draw to swapchain.
            return CopyToSwapchainImpl(frame);
        } catch (const vk::Exception& except) {
            const auto res = except.GetResult();
            if (res == VK_ERROR_DEVICE_LOST) {
                LOG_CRITICAL(Render_Vulkan, "STORM Vulkan Device Recovery: Device lost detected, stopping present thread safely...");
                return;
            }
            if (res == VK_TIMEOUT || res == VK_NOT_READY) {
                LOG_DEBUG(Render_Vulkan, "Swapchain acquire timed out during GPU busy burst; skipping present frame without teardown");
                DrainSkippedFrame(frame);
                return;
            }
            if (res == VK_ERROR_OUT_OF_DEVICE_MEMORY || res == VK_ERROR_OUT_OF_HOST_MEMORY) {
                LOG_WARNING(Render_Vulkan, "Present skipped frame on transient {} without terminating present thread", except.what());
                DrainSkippedFrame(frame);
                return;
            }
            requires_recreation = true;
            surface_was_lost = true;
            if (++retry_count >= 3) {
                LOG_WARNING(Render_Vulkan, "Deferring frame presentation until Android surface stabilizes ({})", except.what());
                DrainSkippedFrame(frame);
                return;
            }
            if (res != VK_ERROR_SURFACE_LOST_KHR &&
                res != VK_ERROR_OUT_OF_DATE_KHR &&
                res != VK_SUBOPTIMAL_KHR &&
                res != VK_ERROR_NATIVE_WINDOW_IN_USE_KHR) {
                LOG_ERROR(Render_Vulkan, "Unexpected Vulkan exception in present: {}", except.what());
                std::this_thread::sleep_for(std::chrono::milliseconds(8));
            }
        }
    }
}

void PresentManager::CopyToSwapchainImpl(Frame* frame) {

    // If the size of the incoming frames has changed, recreate the swapchain
    // to account for that.
    const bool current_fg_impl = Settings::values.frame_gen.GetValue() || Settings::values.enable_frame_interpolation.GetValue();
    const bool fg_changed = (current_fg_impl != last_frame_gen_enabled);
    if (fg_changed) {
        last_frame_gen_enabled = current_fg_impl;
    }
    const bool current_eco_impl = Settings::values.eco_frame_pacing.GetValue();
    if (current_eco_impl != last_eco_pacing_enabled) {
        last_eco_pacing_enabled = current_eco_impl;
        SetImageCount();
        free_cv.notify_all();
    }
    const bool is_suboptimal = swapchain.NeedsRecreation() || fg_changed;
    const auto& fb_layout = render_window.GetFramebufferLayout();
    const u32 target_w = (fb_layout.width > 0) ? fb_layout.width : frame->width;
    const u32 target_h = (fb_layout.height > 0) ? fb_layout.height : frame->height;
    const bool size_changed =
        (swapchain.GetWidth() != target_w || swapchain.GetHeight() != target_h) &&
        (target_w != last_requested_w || target_h != last_requested_h);
    if (is_suboptimal || size_changed) {
        RecreateSwapchain(frame);
    }

    const VkExtent2D pre_extent = swapchain.GetExtent();
    if (pre_extent.width == 0 || pre_extent.height == 0 || swapchain.GetImageCount() == 0) {
        DrainSkippedFrame(frame);
        return;
    }

    u32 acquire_attempts = 0;
    while (swapchain.AcquireNextImage(!use_present_thread)) {
        if (++acquire_attempts >= 3) {
            DrainSkippedFrame(frame);
            return;
        }
        RecreateSwapchain(frame);
    }

    const VkExtent2D extent = swapchain.GetExtent();
    if (extent.width > 0 && extent.height > 0) {
        const auto& cur_layout = render_window.GetFramebufferLayout();
        if (extent.width != cur_layout.width || extent.height != cur_layout.height) {
            render_window.UpdateCurrentFramebufferLayout(extent.width, extent.height);
        }
    }

    vk::CommandBuffer cmdbuf{frame->cmdbuf};
    cmdbuf.Begin({
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .pNext = nullptr,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        .pInheritanceInfo = nullptr,
    });

    const VkImage image{swapchain.CurrentImage()};
    const std::array pre_barriers{
        VkImageMemoryBarrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = 0,
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange{
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel = 0,
                .levelCount = 1,
                .baseArrayLayer = 0,
                .layerCount = VK_REMAINING_ARRAY_LAYERS,
            },
        },
        VkImageMemoryBarrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = *frame->image,
            .subresourceRange{
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel = 0,
                .levelCount = 1,
                .baseArrayLayer = 0,
                .layerCount = VK_REMAINING_ARRAY_LAYERS,
            },
        },
    };
    const std::array post_barriers{
        VkImageMemoryBarrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange{
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel = 0,
                .levelCount = 1,
                .baseArrayLayer = 0,
                .layerCount = VK_REMAINING_ARRAY_LAYERS,
            },
        },
        VkImageMemoryBarrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
            .dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = *frame->image,
            .subresourceRange{
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel = 0,
                .levelCount = 1,
                .baseArrayLayer = 0,
                .layerCount = VK_REMAINING_ARRAY_LAYERS,
            },
        },
    };

    cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER, VK_PIPELINE_STAGE_TRANSFER_BIT, {},
                           {}, {}, pre_barriers);

    const bool can_blit = blit_supported ||
                          (swapchain.GetImageFormat() != VK_FORMAT_UNDEFINED &&
                           CanBlitToSwapchain(device.GetPhysical(), swapchain.GetImageFormat()));
    if (can_blit && !blit_supported) {
        blit_supported = true;
    }

    if (!can_blit || frame->width != extent.width || frame->height != extent.height) {
        const VkClearColorValue bg_clear{
            .float32 = {
                static_cast<f32>(Settings::values.bg_red.GetValue()) / 255.0f,
                static_cast<f32>(Settings::values.bg_green.GetValue()) / 255.0f,
                static_cast<f32>(Settings::values.bg_blue.GetValue()) / 255.0f,
                1.0f,
            },
        };
        static constexpr std::array<VkImageSubresourceRange, 1> subresources{{{
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
        }}};
        cmdbuf.ClearColorImage(image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, bg_clear,
                               subresources);
        static constexpr std::array<VkMemoryBarrier, 1> clear_barriers{{{
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        }}};
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, {},
                               clear_barriers, {}, {});
    }

    if (can_blit) {
        cmdbuf.BlitImage(*frame->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         MakeImageBlit(frame->width, frame->height, extent.width, extent.height),
                         VK_FILTER_LINEAR);
    } else if (frame->image_view_format == VK_FORMAT_UNDEFINED ||
               frame->image_view_format == swapchain.GetImageFormat() ||
               AreFormatsViewCompatible(frame->image_view_format, swapchain.GetImageFormat())) {
        cmdbuf.CopyImage(*frame->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         MakeImageCopy(frame->width, frame->height, extent.width, extent.height));
    }

    cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT, {},
                           {}, {}, post_barriers);

    cmdbuf.End();

    const VkSemaphore present_semaphore = swapchain.CurrentPresentSemaphore();
    const VkSemaphore render_semaphore = swapchain.CurrentRenderSemaphore();
    const std::array wait_semaphores = {present_semaphore, *frame->render_ready};

    static constexpr std::array<VkPipelineStageFlags, 2> wait_stage_masks{
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
    };

    const VkSubmitInfo submit_info{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .pNext = nullptr,
        .waitSemaphoreCount = 2U,
        .pWaitSemaphores = wait_semaphores.data(),
        .pWaitDstStageMask = wait_stage_masks.data(),
        .commandBufferCount = 1,
        .pCommandBuffers = cmdbuf.address(),
        .signalSemaphoreCount = 1U,
        .pSignalSemaphores = &render_semaphore,
    };

    // Submit the image copy/blit to the swapchain
    {
        std::scoped_lock submit_lock{scheduler.submit_mutex};
        switch (const VkResult result =
                    device.GetGraphicsQueue().Submit(submit_info, *frame->present_done)) {
        case VK_SUCCESS:
            frame->is_submitted = true;
            frame->used_swapchain = true;
            break;
        case VK_ERROR_DEVICE_LOST:
            device.ReportLoss("PresentManager::Submit");
            [[fallthrough]];
        default:
            vk::Check(result);
            break;
        }
    }

    // Present
    swapchain.Present(render_semaphore);
}

} // namespace Vulkan
