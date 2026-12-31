// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#include <fmt/format.h>

#include "video_core/renderer_vulkan/vk_query_cache.h"

#include "common/settings.h"
#include "common/thread.h"
#include "video_core/gpu_logging/gpu_logging.h"
#include "video_core/renderer_vulkan/vk_command_pool.h"
#include "video_core/renderer_vulkan/vk_graphics_pipeline.h"
#include "video_core/renderer_vulkan/vk_master_semaphore.h"
#include "video_core/renderer_vulkan/vk_render_pass_cache.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_state_tracker.h"
#include "video_core/renderer_vulkan/vk_texture_cache.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {

void Scheduler::CommandChunk::ExecuteAll(vk::CommandBuffer cmdbuf,
                                         vk::CommandBuffer upload_cmdbuf) {
    auto command = first;
    while (command != nullptr) {
        auto next = command->GetNext();
        command->Execute(cmdbuf, upload_cmdbuf);
        command->~Command();
        command = next;
    }
    submit = false;
    command_offset = 0;
    first = nullptr;
    last = nullptr;
}

Scheduler::Scheduler(const Device& device_, StateTracker& state_tracker_)
    : device{device_}, state_tracker{state_tracker_},
      master_semaphore{std::make_unique<MasterSemaphore>(device)},
      async_transfer{std::make_unique<AsyncTransferQueue>(device)},
      command_pool{std::make_unique<CommandPool>(*master_semaphore, device)} {

    AcquireNewChunk();
    AllocateWorkerCommandBuffer();
    worker_thread = std::jthread([this](std::stop_token token) { WorkerThread(token); });
}

Scheduler::~Scheduler() {
    Shutdown();
}

void Scheduler::Shutdown() {
    if (is_shutting_down.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    WaitWorker();
    if (worker_thread.joinable()) {
        worker_thread.request_stop();
        {
            std::scoped_lock ql{queue_mutex};
            event_cv.notify_all();
        }
        worker_thread.join();
    }
    worker_stopped.store(true, std::memory_order_release);
    {
        std::scoped_lock lk{tick_wait_mutex};
    }
    tick_wait_cv.notify_all();
    chunk.reset();
}

u64 Scheduler::Flush(VkSemaphore signal_semaphore, VkSemaphore wait_semaphore) {
    if (worker_stopped.load(std::memory_order_acquire)) {
        return master_semaphore->CurrentTick();
    }
    FlushBeforeRecord();
    // When flushing, we only send data to the worker thread; no waiting is necessary.
    const u64 signal_value = SubmitExecution(signal_semaphore, wait_semaphore);
    AllocateNewContext();
    return signal_value;
}

void Scheduler::Finish(VkSemaphore signal_semaphore, VkSemaphore wait_semaphore) {
    if (worker_stopped.load(std::memory_order_acquire)) {
        return;
    }
    FlushBeforeRecord();
    // When finishing, we need to wait for the submission to have executed on the device.
    const u64 presubmit_tick = CurrentTick();
    SubmitExecution(signal_semaphore, wait_semaphore);
    Wait(presubmit_tick);
    AllocateNewContext();
}

void Scheduler::WaitWorker() {
    if (is_lost.load(std::memory_order_relaxed) ||
        worker_stopped.load(std::memory_order_acquire)) {
        return;
    }
    DispatchWork();

    // Ensure the lock-free work ring and overflow queue are drained.
    {
        std::unique_lock ql{queue_mutex};
        event_cv.wait(ql, [this] {
            return pending_chunks.load(std::memory_order_seq_cst) == 0U ||
                   is_lost.load(std::memory_order_relaxed);
        });
    }

    if (is_lost.load(std::memory_order_relaxed)) {
        return;
    }

    // Now wait for execution to finish.
    std::scoped_lock el{execution_mutex};
}

void Scheduler::DispatchWork() {
    if (is_lost.load(std::memory_order_relaxed) ||
        worker_stopped.load(std::memory_order_acquire)) {
        return;
    }
    FlushBeforeRecord();
    if (chunk && !chunk->Empty()) {
        pending_chunks.fetch_add(1U, std::memory_order_seq_cst);
        if (!work_ring.TryPush(std::move(chunk))) {
            std::scoped_lock ql{queue_mutex};
            work_overflow.push(std::move(chunk));
        }
        std::atomic_thread_fence(std::memory_order_seq_cst);
        if (worker_sleeping.load(std::memory_order_seq_cst)) {
            std::scoped_lock ql{queue_mutex};
            event_cv.notify_one();
        }
        AcquireNewChunk();
    }
    if (!chunk) {
        AcquireNewChunk();
    }
}

void Scheduler::BeginRenderPassImpl(const Framebuffer* framebuffer, VkRenderPass renderpass,
                                    const VkClearValue* clear_values, u32 clear_value_count) {
    if (!framebuffer) {
        return;
    }
    const VkFramebuffer framebuffer_handle = framebuffer->Handle();
    const VkExtent2D render_area = framebuffer->RenderArea();
    if (renderpass == VK_NULL_HANDLE || framebuffer_handle == VK_NULL_HANDLE ||
        render_area.width == 0 || render_area.height == 0) {
        return;
    }
    state.renderpass = renderpass;
    state.framebuffer = framebuffer_handle;
    state.render_area = render_area;

#if STORM_ENABLE_GPU_CALL_LOGGING
    if (GPU::Logging::IsVulkanCallLoggingActive()) [[unlikely]] {
        const std::string render_pass_info =
            fmt::format("renderArea={}x{}, numImages={}", render_area.width, render_area.height,
                        framebuffer->NumImages());
        GPU::Logging::GPULogger::GetInstance().LogRenderPassBegin(render_pass_info);
    }
#endif

    std::array<VkClearValue, 9> values{};
    for (u32 i = 0; i < clear_value_count && i < values.size(); ++i) {
        values[i] = clear_values[i];
    }
    const bool after_compute = std::exchange(compute_writes_pending, false);
    Record([renderpass, framebuffer_handle, render_area, values, clear_value_count, after_compute](
               vk::CommandBuffer cmdbuf) {
        if (after_compute) {
            static constexpr VkMemoryBarrier COMPUTE_TO_GRAPHICS{
                .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                                 VK_ACCESS_UNIFORM_READ_BIT | VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT |
                                 VK_ACCESS_INDEX_READ_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT |
                                 VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            };
            cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                   VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT, 0, COMPUTE_TO_GRAPHICS);
        }
        const VkRenderPassBeginInfo renderpass_bi{
            .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
            .pNext = nullptr,
            .renderPass = renderpass,
            .framebuffer = framebuffer_handle,
            .renderArea =
                {
                    .offset = {.x = 0, .y = 0},
                    .extent = render_area,
                },
            .clearValueCount = clear_value_count,
            .pClearValues = clear_value_count != 0 ? values.data() : nullptr,
        };
        cmdbuf.BeginRenderPass(renderpass_bi, VK_SUBPASS_CONTENTS_INLINE);
    });
    num_renderpass_images = framebuffer->NumImages();
    renderpass_discards_msaa_color = framebuffer->DiscardsMsaaColor();
    renderpass_images = framebuffer->Images();
    renderpass_image_ranges = framebuffer->ImageRanges();
}

void Scheduler::RealizeDeferredClear() {
    if (deferred_clear.framebuffer == nullptr) {
        return;
    }
    const DeferredClear dc = deferred_clear;
    deferred_clear = {};

    if (dc.framebuffer->Handle() == VK_NULL_HANDLE) {
        return;
    }
    const VkExtent2D render_area = dc.framebuffer->RenderArea();
    if (render_area.width == 0 || render_area.height == 0) {
        return;
    }

    std::array<VkClearValue, 9> clear_values{};
    u32 count = 0;
    const RenderPassKey& base = dc.framebuffer->RenderPassKeyBase();
    for (u32 slot = 0; slot < 8; ++slot) {
        if (base.color_formats[slot] == VideoCore::Surface::PixelFormat::Invalid) {
            continue;
        }
        clear_values[count++] = dc.color_values[slot];
    }
    if (base.depth_format != VideoCore::Surface::PixelFormat::Invalid) {
        clear_values[count++] = dc.depth_stencil_value;
    }
    const u32 color_discard_mask =
        dc.framebuffer->DiscardsMsaaColor() ? dc.color_clear_mask : 0u;
    const VkImage depth_img =
        ((dc.framebuffer->HasAspectDepthBit() || dc.framebuffer->HasAspectStencilBit()) &&
         dc.framebuffer->NumColorBuffers() < dc.framebuffer->NumImages())
            ? dc.framebuffer->Images()[dc.framebuffer->NumColorBuffers()]
            : VK_NULL_HANDLE;
    bool transient_depth_discard = false;
    if (depth_img != VK_NULL_HANDLE && render_pass_cache != nullptr) {
        if (dc.depth_stencil) {
            transient_depth_discard = render_pass_cache->PredictDepthDiscardOnClear(depth_img);
        } else {
            render_pass_cache->NotifyDepthLoadedWithoutClear(depth_img);
        }
    }
    const bool depth_discard =
        (dc.framebuffer->DiscardsMsaaColor() || transient_depth_discard) && dc.depth_stencil;
    const VkRenderPass renderpass = dc.framebuffer->RenderPassVariant(
        dc.color_clear_mask, dc.depth_stencil, color_discard_mask, depth_discard);
    if (renderpass == VK_NULL_HANDLE) {
        return;
    }
    EndRenderPass();
    renderpass_discards_depth = depth_discard;
    BeginRenderPassImpl(dc.framebuffer, renderpass, clear_values.data(), count);
}

bool Scheduler::DeferColorClear(const Framebuffer* framebuffer, u32 rt_slot,
                                const VkClearValue& value) {
    if (IsRenderPassActive()) {
        return false;
    }
    if (deferred_clear.framebuffer != nullptr && deferred_clear.framebuffer != framebuffer) {
        RealizeDeferredClear();
        EndRenderPass();
    }
    deferred_clear.framebuffer = framebuffer;
    deferred_clear.color_clear_mask |= 1u << rt_slot;
    deferred_clear.color_values[rt_slot] = value;
    return true;
}

bool Scheduler::DeferDepthStencilClear(const Framebuffer* framebuffer, const VkClearValue& value) {
    if (IsRenderPassActive()) {
        return false;
    }
    if (deferred_clear.framebuffer != nullptr && deferred_clear.framebuffer != framebuffer) {
        RealizeDeferredClear();
        EndRenderPass();
    }
    deferred_clear.framebuffer = framebuffer;
    deferred_clear.depth_stencil = true;
    deferred_clear.depth_stencil_value = value;
    return true;
}

void Scheduler::RequestRenderpass(const Framebuffer* framebuffer) {
    if (!framebuffer) {
        EndRenderPass();
        return;
    }
    const VkRenderPass renderpass = framebuffer->RenderPass();
    const VkFramebuffer framebuffer_handle = framebuffer->Handle();
    const VkExtent2D render_area = framebuffer->RenderArea();
    if (renderpass == VK_NULL_HANDLE || framebuffer_handle == VK_NULL_HANDLE ||
        render_area.width == 0 || render_area.height == 0) {
        EndRenderPass();
        return;
    }
    if (deferred_clear.framebuffer == framebuffer) {
        FlushBeforeRecord();
        RealizeDeferredClear();
        return;
    }
    if (renderpass == state.renderpass && framebuffer_handle == state.framebuffer &&
        render_area.width == state.render_area.width &&
        render_area.height == state.render_area.height) {
        return;
    }
    FlushBeforeRecord();
    // Ends any active pass and realizes a deferred clear
    EndRenderPass();
    if ((framebuffer->HasAspectDepthBit() || framebuffer->HasAspectStencilBit()) &&
        framebuffer->NumColorBuffers() < framebuffer->NumImages() && render_pass_cache != nullptr) {
        render_pass_cache->NotifyDepthLoadedWithoutClear(
            framebuffer->Images()[framebuffer->NumColorBuffers()]);
    }
    renderpass_discards_depth = false;
    BeginRenderPassImpl(framebuffer, renderpass, nullptr, 0);
}

void Scheduler::RequestOutsideRenderPassOperationContext() {
    FlushBeforeRecord();
    EndRenderPass();
    state.rescaling_words_defined = false;
}

bool Scheduler::UpdateGraphicsPipeline(GraphicsPipeline* pipeline) {
    if (state.graphics_pipeline == pipeline) {
        if (pipeline && pipeline->UsesExtendedDynamicState() &&
            state.needs_state_enable_refresh) {
            state_tracker.InvalidateStateEnableFlag();
            state.needs_state_enable_refresh = false;
        }
        return false;
    }

    state.graphics_pipeline = pipeline;

    if (!pipeline) {
        return true;
    }

    if (!pipeline->UsesExtendedDynamicState()) {
        state.needs_state_enable_refresh = true;
    } else if (state.needs_state_enable_refresh) {
        state_tracker.InvalidateStateEnableFlag();
        state.needs_state_enable_refresh = false;
    }

    return true;
}

bool Scheduler::UpdateRescaling(bool is_rescaling) {
    const f32 cur_down_factor = Settings::values.resolution_info.down_factor;
    if (state.rescaling_defined && is_rescaling == state.is_rescaling &&
        (!is_rescaling || cur_down_factor == state.rescaling_down_factor)) {
        return false;
    }
    state.rescaling_defined = true;
    state.is_rescaling = is_rescaling;
    state.rescaling_down_factor = cur_down_factor;
    return true;
}

bool Scheduler::UpdateRescalingWords(std::span<const u32> words) {
    if (words.size() > state.rescaling_words.size()) [[unlikely]] {
        state.rescaling_words_defined = false;
        return true;
    }
    if (state.rescaling_words_defined && state.rescaling_words_count == words.size() &&
        std::equal(words.begin(), words.end(), state.rescaling_words.begin())) {
        return false;
    }
    std::copy(words.begin(), words.end(), state.rescaling_words.begin());
    state.rescaling_words_count = words.size();
    state.rescaling_words_defined = true;
    return true;
}

bool Scheduler::UpdateDescriptorBufferChunk(u32 descriptor_chunk) {
    if (state.descriptor_buffer_bound && descriptor_chunk == state.descriptor_buffer_chunk) {
        return false;
    }
    state.descriptor_buffer_bound = true;
    state.descriptor_buffer_chunk = descriptor_chunk;
    return true;
}

bool Scheduler::UpdateIndexBuffer(VkBuffer buffer, VkDeviceSize offset, VkIndexType type) noexcept {
    if (state.index_buffer == buffer && state.index_offset == offset && state.index_type == type) {
        return false;
    }
    state.index_buffer = buffer;
    state.index_offset = offset;
    state.index_type = type;
    return true;
}

void Scheduler::InvalidateIndexBuffer() noexcept {
    state.index_buffer = VK_NULL_HANDLE;
    state.index_type = VK_INDEX_TYPE_MAX_ENUM;
}

void Scheduler::InvalidateVertexBuffers() noexcept {
    state.vertex_buffer_valid_mask = 0;
}

bool Scheduler::UpdateVertexBuffer(u32 index, VkBuffer buffer, VkDeviceSize offset,
                                   VkDeviceSize size, VkDeviceSize stride) noexcept {
    if (index >= state.vertex_buffers.size()) {
        return true;
    }
    const u32 bit = 1u << index;
    if ((state.vertex_buffer_valid_mask & bit) != 0 && state.vertex_buffers[index] == buffer &&
        state.vertex_offsets[index] == offset && state.vertex_sizes[index] == size &&
        state.vertex_strides[index] == stride) {
        return false;
    }
    state.vertex_buffer_valid_mask |= bit;
    state.vertex_buffers[index] = buffer;
    state.vertex_offsets[index] = offset;
    state.vertex_sizes[index] = size;
    state.vertex_strides[index] = stride;
    return true;
}

bool Scheduler::UpdateVertexBuffers(u32 min_binding, u32 count, const VkBuffer* buffers,
                                    const VkDeviceSize* offsets, const VkDeviceSize* sizes,
                                    const VkDeviceSize* strides) noexcept {
    if (min_binding + count > state.vertex_buffers.size()) {
        return true;
    }
    bool changed = false;
    for (u32 i = 0; i < count; ++i) {
        const u32 slot = min_binding + i;
        const u32 bit = 1u << slot;
        if ((state.vertex_buffer_valid_mask & bit) == 0 ||
            state.vertex_buffers[slot] != buffers[i] ||
            state.vertex_offsets[slot] != offsets[i] ||
            state.vertex_sizes[slot] != sizes[i] ||
            state.vertex_strides[slot] != strides[i]) {
            state.vertex_buffer_valid_mask |= bit;
            state.vertex_buffers[slot] = buffers[i];
            state.vertex_offsets[slot] = offsets[i];
            state.vertex_sizes[slot] = sizes[i];
            state.vertex_strides[slot] = strides[i];
            changed = true;
        }
    }
    return changed;
}

void Scheduler::WorkerThread(std::stop_token stop_token) {
    Common::SetCurrentThreadName("VulkanWorker");
    Common::SetCurrentThreadPriority(Common::ThreadPriority::High);
    Common::SetCurrentThreadTier(Common::ThreadTier::BalancedAll);

    const auto TryPopQueue{[this](auto& work) -> bool {
        if (work_ring.TryPop(work)) {
            return true;
        }
        std::scoped_lock ql{queue_mutex};
        if (!work_overflow.empty()) {
            work = std::move(work_overflow.front());
            work_overflow.pop();
            return true;
        }
        return false;
    }};

    while (!stop_token.stop_requested()) {
        std::unique_ptr<CommandChunk> work;
        if (!TryPopQueue(work)) {
            std::unique_lock lk{queue_mutex};
            worker_sleeping.store(true, std::memory_order_seq_cst);
            if (!work_ring.TryPop(work) && work_overflow.empty()) {
                event_cv.wait(lk, stop_token, [&] {
                    if (work_ring.TryPop(work)) {
                        return true;
                    }
                    if (!work_overflow.empty()) {
                        work = std::move(work_overflow.front());
                        work_overflow.pop();
                        return true;
                    }
                    return false;
                });
            } else if (!work && !work_overflow.empty()) {
                work = std::move(work_overflow.front());
                work_overflow.pop();
            }
            worker_sleeping.store(false, std::memory_order_release);
            if (stop_token.stop_requested() || !work) {
                continue;
            }
        }
        if (!work) {
            continue;
        }
        {
            std::scoped_lock el{execution_mutex};
            const bool has_submit = work->HasSubmit();
            try {
                work->ExecuteAll(current_cmdbuf, current_upload_cmdbuf);
            } catch (const vk::Exception& ex) {
                LOG_CRITICAL(Render_Vulkan, "Vulkan worker thread caught exception: {} ({})",
                             ex.what(), static_cast<int>(ex.GetResult()));
                if (ex.GetResult() == VK_ERROR_DEVICE_LOST) {
                    is_lost.store(true, std::memory_order_release);
                    device.ReportLoss("Scheduler::WorkerThread");
                    if (master_semaphore) {
                        master_semaphore->Refresh();
                    }
                    std::unique_ptr<CommandChunk> discarded;
                    while (work_ring.TryPop(discarded)) {
                    }
                    {
                        std::scoped_lock ql{queue_mutex};
                        while (!work_overflow.empty()) {
                            work_overflow.pop();
                        }
                    }
                    pending_chunks.store(0U, std::memory_order_seq_cst);
                    {
                        std::scoped_lock ql{queue_mutex};
                        event_cv.notify_all();
                    }
                    return;
                }
            } catch (const std::exception& ex) {
                LOG_CRITICAL(Render_Vulkan, "Vulkan worker thread caught std::exception: {}",
                             ex.what());
            }
            if (has_submit) {
                AllocateWorkerCommandBuffer();
            }
        }
        if (pending_chunks.fetch_sub(1U, std::memory_order_seq_cst) == 1U) {
            std::scoped_lock ql{queue_mutex};
            event_cv.notify_all();
        }
        if (work) {
            std::scoped_lock rl{reserve_mutex};
            chunk_reserve.emplace_back(std::move(work));
        }
    }
}

void Scheduler::AllocateWorkerCommandBuffer() {
    current_cmdbuf = vk::CommandBuffer(command_pool->Commit(), device.GetDispatchLoader());
    current_cmdbuf.Begin({
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .pNext = nullptr,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        .pInheritanceInfo = nullptr,
    });
    current_upload_cmdbuf = vk::CommandBuffer(command_pool->Commit(), device.GetDispatchLoader());
    current_upload_cmdbuf.Begin({
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .pNext = nullptr,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        .pInheritanceInfo = nullptr,
    });
}

u64 Scheduler::SubmitExecution(VkSemaphore signal_semaphore, VkSemaphore wait_semaphore) {
    EndPendingOperations();
    InvalidateState();

    const u64 signal_value = master_semaphore->NextTick();
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (tick_waiters.load(std::memory_order_seq_cst) > 0U) {
        {
            std::scoped_lock lk{tick_wait_mutex};
        }
        tick_wait_cv.notify_all();
    }
    RecordWithUploadBuffer([signal_semaphore, wait_semaphore, signal_value,
                            this](vk::CommandBuffer cmdbuf, vk::CommandBuffer upload_cmdbuf) {
        static constexpr VkMemoryBarrier WRITE_BARRIER{
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
        };
        upload_cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, WRITE_BARRIER);
        upload_cmdbuf.End();
        cmdbuf.End();

        if (on_submit) {
            on_submit();
        }

        VkSemaphore transfer_wait_sem = VK_NULL_HANDLE;
        u64 transfer_wait_val = 0;
        if (async_transfer) {
            (void)async_transfer->ConsumePendingWait(transfer_wait_sem, transfer_wait_val);
        }
        std::scoped_lock lock{submit_mutex};
        switch (const VkResult result = master_semaphore->SubmitQueue(
                    cmdbuf, upload_cmdbuf, signal_semaphore, wait_semaphore, signal_value,
                    transfer_wait_sem, transfer_wait_val)) {
        case VK_SUCCESS:
#if STORM_ENABLE_GPU_CALL_LOGGING
            // Log successful queue submission
            if (GPU::Logging::IsVulkanCallLoggingActive()) [[unlikely]] {
                GPU::Logging::GPULogger::GetInstance().LogVulkanCall(
                    "vkQueueSubmit", "", VK_SUCCESS);
            }
#endif
            break;
        case VK_ERROR_DEVICE_LOST:
            is_lost.store(true, std::memory_order_release);
            device.ReportLoss("Scheduler::SubmitExecution");
            if (master_semaphore) {
                master_semaphore->Refresh();
            }
            [[fallthrough]];
        default:
            vk::Check(result);
            break;
        }
    });
    if (!chunk) {
        AcquireNewChunk();
    }
    if (chunk) {
        chunk->MarkSubmit();
    }
    DispatchWork();
    return signal_value;
}

void Scheduler::AllocateNewContext() {
    // Enable counters once again. These are disabled when a command buffer is finished.
}

void Scheduler::InvalidateState() {
    state.graphics_pipeline = nullptr;
    state.rescaling_defined = false;
    state.rescaling_words_defined = false;
    state.descriptor_buffer_bound = false;
    state.has_xfb = false;
    state.index_buffer = VK_NULL_HANDLE;
    state.index_type = VK_INDEX_TYPE_MAX_ENUM;
    state.vertex_buffer_valid_mask = 0;
    state_tracker.InvalidateCommandBufferState();
}

void Scheduler::EndPendingOperations() {
    query_cache->CounterClose(VideoCommon::QueryType::StreamingByteCount);
    query_cache->CounterEnable(VideoCommon::QueryType::ZPassPixelCount64, false);
    query_cache->CounterReset(VideoCommon::QueryType::ZPassPixelCount64);
    query_cache->NotifySegment(false);
    EndRenderPass();
}

void Scheduler::EndRenderPass()
    {
        RealizeDeferredClear();
        if (!state.renderpass) {
            return;
        }

        query_cache->CounterClose(VideoCommon::QueryType::StreamingByteCount);

#if STORM_ENABLE_GPU_CALL_LOGGING
        // Log render pass end
        if (GPU::Logging::IsVulkanCallLoggingActive()) [[unlikely]] {
            GPU::Logging::GPULogger::GetInstance().LogRenderPassEnd();
        }
#endif

        query_cache->CounterEnable(VideoCommon::QueryType::ZPassPixelCount64, false);
        query_cache->NotifySegment(false);

        const bool emit_xfb_barrier = device.IsExtTransformFeedbackSupported() && state.has_xfb;
        state.has_xfb = false;

        const bool skip_discarded_msaa_barrier =
            renderpass_discards_msaa_color &&
            (!device.IsMali() || device.IsMalisx2() ||
             device.GetDriverID() == VK_DRIVER_ID_MESA_PANVK);
        const bool skip_discarded_depth_barrier = renderpass_discards_depth;
        renderpass_discards_depth = false;
        const bool is_tiler_gpu = device.IsTileBasedGpu();
        Record([num_images = num_renderpass_images,
                       discards_msaa_color = skip_discarded_msaa_barrier,
                       discards_depth = skip_discarded_depth_barrier,
                       is_tiler_gpu,
                       images = renderpass_images,
                       ranges = renderpass_image_ranges,
                       emit_xfb_barrier](
                          vk::CommandBuffer cmdbuf) {
            std::array<VkImageMemoryBarrier, 9> barriers;
            size_t valid_barriers = 0;
            VkPipelineStageFlags src_stages = 0;
            for (size_t i = 0; i < num_images; ++i) {
                if (images[i] == VK_NULL_HANDLE) {
                    continue;
                }
                const VkImageSubresourceRange& range = ranges[i];
                const bool is_color = (range.aspectMask & VK_IMAGE_ASPECT_COLOR_BIT) != 0;
                // Skip post-pass GENERAL->GENERAL barriers for MSAA color attachments discarded
                // by VK_ATTACHMENT_STORE_OP_DONT_CARE inside the render pass (kept on legacy Mali/PanVK).
                if (discards_msaa_color && is_color) {
                    continue;
                }
                const bool is_depth_stencil = (range.aspectMask
                                              & (VK_IMAGE_ASPECT_DEPTH_BIT
                                                 | VK_IMAGE_ASPECT_STENCIL_BIT)) != 0;
                if (discards_depth && is_depth_stencil && !is_color) {
                    continue;
                }

                VkAccessFlags src_access = 0;
                if (is_color) {
                    src_access |= VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
                    src_stages |= VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
                } else if (is_depth_stencil) {
                    src_access |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
                    src_stages |= VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                  VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
                } else {
                    src_access |= VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                  VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
                    src_stages |= VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                  VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                  VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
                }

                const VkAccessFlags dst_access =
                    is_tiler_gpu
                        ? (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                           VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT |
                           (is_color ? (VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT)
                                     : (VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT)))
                        : (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                           VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                           VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                           VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);

                barriers[valid_barriers++] = VkImageMemoryBarrier{
                        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                        .pNext = nullptr,
                        .srcAccessMask = src_access,
                        .dstAccessMask = dst_access,
                        .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                        .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .image = images[i],
                        .subresourceRange = range,
                };
            }
            cmdbuf.EndRenderPass();
            if (valid_barriers > 0) {
                cmdbuf.PipelineBarrier(src_stages != 0
                                           ? src_stages
                                           : (VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                              VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                                              VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT),
                                       vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER,
                                       0, nullptr, nullptr, vk::Span(barriers.data(), valid_barriers));
            }
            if (emit_xfb_barrier) {
                static constexpr VkMemoryBarrier XFB_OUTPUT_BARRIER{
                    .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                    .pNext = nullptr,
                    .srcAccessMask = VK_ACCESS_TRANSFORM_FEEDBACK_WRITE_BIT_EXT,
                    .dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT,
                };
                cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFORM_FEEDBACK_BIT_EXT,
                                       VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                                       0, XFB_OUTPUT_BARRIER);
            }
        });

        state.renderpass = VkRenderPass{};
        num_renderpass_images = 0;
        if (on_end_renderpass) {
            on_end_renderpass();
        }
    }


void Scheduler::AcquireNewChunk() {
    std::scoped_lock rl{reserve_mutex};

    while (!chunk_reserve.empty() && !chunk_reserve.back()) {
        chunk_reserve.pop_back();
    }

    if (chunk_reserve.empty()) {
        // If we don't have anything reserved, we need to make a new chunk.
        chunk = std::make_unique<CommandChunk>();
    } else {
        // Otherwise, we can just take from the reserve.
        chunk = std::move(chunk_reserve.back());
        chunk_reserve.pop_back();
    }

    if (!chunk) {
        chunk = std::make_unique<CommandChunk>();
    }
}

} // namespace Vulkan
