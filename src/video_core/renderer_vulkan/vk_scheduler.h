// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <chrono>
#include <thread>
#include <utility>
#ifdef _MSC_VER
#include <intrin.h>
#elif defined(ARCHITECTURE_x86_64)
#include <xmmintrin.h>
#endif

#include "common/alignment.h"
#include "common/common_types.h"
#include "common/lockfree_ring_buffer.h"
#include "common/polyfill_thread.h"
#include "common/settings.h"
#include "video_core/renderer_vulkan/vk_async_transfer_queue.h"
#include "video_core/renderer_vulkan/vk_master_semaphore.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace VideoCommon {
template <typename Trait>
class QueryCacheBase;
}

namespace Vulkan {

class CommandPool;
class Device;
class Framebuffer;
class GraphicsPipeline;
class RenderPassCache;
class StateTracker;

struct QueryCacheParams;

/// The scheduler abstracts command buffer and fence management with an interface that's able to do
/// OpenGL-like operations on Vulkan command buffers.
class Scheduler {
public:
    explicit Scheduler(const Device& device, StateTracker& state_tracker);
    ~Scheduler();

    /// Sends the current execution context to the GPU.
    u64 Flush(VkSemaphore signal_semaphore = {}, VkSemaphore wait_semaphore = {});

    /// Sends the current execution context to the GPU and waits for it to complete.
    void Finish(VkSemaphore signal_semaphore = {}, VkSemaphore wait_semaphore = {});

    /// Waits for the worker thread to finish executing everything. After this function returns it's
    /// safe to touch worker resources.
    void WaitWorker();

    /// Stops and joins the background Vulkan worker thread before vkDeviceWaitIdle/destruction.
    void Shutdown();

    /// Returns true if a fatal device loss occurred on the Vulkan device.
    bool IsLost() const {
        return is_lost.load(std::memory_order_relaxed);
    }

    /// Sends currently recorded work to the worker thread.
    void DispatchWork();

    /// Requests to begin a renderpass.
    void RequestRenderpass(const Framebuffer* framebuffer);

    /// Defers a full-attachment color clear so it becomes the next render pass.
    bool DeferColorClear(const Framebuffer* framebuffer, u32 rt_slot, const VkClearValue& value);

    /// Defers a full depth/stencil clear so it becomes the next render pass.
    bool DeferDepthStencilClear(const Framebuffer* framebuffer, const VkClearValue& value);

    /// Requests the current execution context to be able to execute operations only allowed outside
    /// of a renderpass.
    void RequestOutsideRenderPassOperationContext();

    void NotifyComputeDispatch() noexcept {
        compute_writes_pending = true;
    }

    /// Returns true when a render pass is currently active in the scheduler state.
    bool IsRenderPassActive() const {
        return state.renderpass != VK_NULL_HANDLE;
    }

    /// Update the pipeline to the current execution context.
    bool UpdateGraphicsPipeline(GraphicsPipeline* pipeline);

    /// Update the rescaling state. Returns true if the state has to be updated.
    bool UpdateRescaling(bool is_rescaling);

    /// Update the rescaling texture/image bitmask words. Returns true if push constants changed.
    bool UpdateRescalingWords(std::span<const u32> words);

    /// Returns true when the descriptor buffer chunk has to be bound into the command buffer.
    bool UpdateDescriptorBufferChunk(u32 descriptor_chunk);

    /// Deduplicates index/vertex buffer binds within a command buffer.
    bool UpdateIndexBuffer(VkBuffer buffer, VkDeviceSize offset, VkIndexType type) noexcept;
    void InvalidateIndexBuffer() noexcept;
    void InvalidateVertexBuffers() noexcept;
    bool UpdateVertexBuffer(u32 index, VkBuffer buffer, VkDeviceSize offset, VkDeviceSize size,
                            VkDeviceSize stride) noexcept;
    bool UpdateVertexBuffers(u32 min_binding, u32 count, const VkBuffer* buffers,
                             const VkDeviceSize* offsets, const VkDeviceSize* sizes,
                             const VkDeviceSize* strides) noexcept;

    /// Invalidates current command buffer state except for render passes
    void InvalidateState();

    /// Notifies that transform feedback was used in the current render pass.
    void NotifyTransformFeedbackUsage() noexcept {
        state.has_xfb = true;
    }

    [[nodiscard]] bool HasTransformFeedback() const noexcept {
        return state.has_xfb;
    }

    /// Assigns the query cache.
    void SetQueryCache(VideoCommon::QueryCacheBase<QueryCacheParams>& query_cache_) {
        query_cache = &query_cache_;
    }

    /// Assigns the render pass cache for self-correcting TBDR transient depth prediction.
    void SetRenderPassCache(RenderPassCache* render_pass_cache_) noexcept {
        render_pass_cache = render_pass_cache_;
    }

    // Registers a callback to perform on queue submission.
    void RegisterOnSubmit(std::function<void()>&& func) {
        on_submit = std::move(func);
    }

    // Registers a callback invoked right after EndRenderPass() ends the active render pass.
    void RegisterOnEndRenderPass(std::function<void()>&& func) {
        on_end_renderpass = std::move(func);
    }

    // Registers a callback invoked before any command record, flush, or render pass transition.
    void RegisterBeforeRecord(std::function<void()>&& func) {
        before_record = std::move(func);
    }

    void FlushBeforeRecord() {
        if (!in_before_record && before_record) [[unlikely]] {
            in_before_record = true;
            struct ResetGuard {
                bool& flag;
                ~ResetGuard() noexcept { flag = false; }
            } guard{in_before_record};
            before_record();
        }
    }

    /// Send work to a separate thread.
    template <typename T>
        requires std::is_invocable_v<T, vk::CommandBuffer, vk::CommandBuffer>
    void RecordWithUploadBuffer(T&& command) {
        if (worker_stopped.load(std::memory_order_acquire)) {
            return;
        }
        FlushBeforeRecord();
        if (!chunk) {
            AcquireNewChunk();
        }
        if (chunk && chunk->Record(command)) {
            return;
        }
        DispatchWork();
        if (!chunk) {
            AcquireNewChunk();
        }
        if (chunk) {
            (void)chunk->Record(command);
        }
    }

    template <typename T>
        requires std::is_invocable_v<T, vk::CommandBuffer>
    void Record(T&& c) {
        this->RecordWithUploadBuffer(
            [command = std::move(c)](vk::CommandBuffer cmdbuf, vk::CommandBuffer) {
                command(cmdbuf);
            });
    }

    /// Returns the current command buffer tick.
    [[nodiscard]] u64 CurrentTick() const noexcept {
        return master_semaphore->CurrentTick();
    }

    /// Returns true when a tick has been triggered by the GPU.
    [[nodiscard]] bool IsFree(u64 tick) const noexcept {
        return master_semaphore->IsFree(tick);
    }

    /// Whether the recording thread submitted `tick` within 20 ms.
    [[nodiscard]] bool WaitForSubmission(u64 tick) const {
        if (tick < master_semaphore->CurrentTick()) {
            return true;
        }
        if (worker_stopped.load(std::memory_order_acquire)) {
            return false;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds{20};
        tick_waiters.fetch_add(1U, std::memory_order_seq_cst);
        std::unique_lock lk{tick_wait_mutex};
        const bool ready = tick_wait_cv.wait_until(lk, deadline, [&] {
            return tick < master_semaphore->CurrentTick() ||
                   worker_stopped.load(std::memory_order_acquire);
        });
        lk.unlock();
        tick_waiters.fetch_sub(1U, std::memory_order_seq_cst);
        return ready && tick < master_semaphore->CurrentTick();
    }

    /// Waits for the given GPU tick. Threads other than the one that
    /// records (the async present thread) pass may_flush = false: flushing from there records
    /// into the current chunk while that thread does (corrupt command buffers, crashes). They
    /// wait for the recording thread to submit the tick instead, and give up after 20 ms (it may
    /// be waiting for them).
    void Wait(u64 tick, [[maybe_unused]] double target_fps = 0.0, bool may_flush = true) {
        if (worker_stopped.load(std::memory_order_acquire)) {
            return;
        }
        if (tick > 0) {
            if (may_flush) {
                if (tick >= master_semaphore->CurrentTick()) {
                    Flush();
                }
                master_semaphore->Wait(tick);
            } else if (WaitForSubmission(tick)) {
                master_semaphore->Wait(tick);
            }
        }
    }

    /// Returns the master timeline semaphore.
    [[nodiscard]] MasterSemaphore& GetMasterSemaphore() const noexcept {
        return *master_semaphore;
    }

    /// Returns the optional dedicated async DMA transfer queue (may be null or inactive).
    [[nodiscard]] AsyncTransferQueue* AsyncTransfer() const noexcept {
        return async_transfer.get();
    }

    std::mutex submit_mutex;

private:
    class Command {
    public:
        virtual ~Command() = default;

        virtual void Execute(vk::CommandBuffer cmdbuf, vk::CommandBuffer upload_cmdbuf) const = 0;

        Command* GetNext() const {
            return next;
        }

        void SetNext(Command* next_) {
            next = next_;
        }

    private:
        Command* next = nullptr;
    };

    template <typename T>
    class TypedCommand final : public Command {
    public:
        explicit TypedCommand(T&& command_) : command{std::move(command_)} {}
        ~TypedCommand() override = default;

        TypedCommand(TypedCommand&&) = delete;
        TypedCommand& operator=(TypedCommand&&) = delete;

        void Execute(vk::CommandBuffer cmdbuf, vk::CommandBuffer upload_cmdbuf) const override {

            command(cmdbuf, upload_cmdbuf);
        }

    private:
        T command;
    };

    class CommandChunk final {
    public:
        void ExecuteAll(vk::CommandBuffer cmdbuf, vk::CommandBuffer upload_cmdbuf);

        template <typename T>
        bool Record(T& command) {
            using FuncType = TypedCommand<T>;
            static_assert(sizeof(FuncType) < sizeof(data), "Lambda is too large");

            command_offset = Common::AlignUp(command_offset, alignof(FuncType));
            if (command_offset > sizeof(data) - sizeof(FuncType)) {
                return false;
            }
            Command* const current_last = last;
            last = new (data.data() + command_offset) FuncType(std::move(command));

            if (current_last) {
                current_last->SetNext(last);
            } else {
                first = last;
            }
            command_offset += sizeof(FuncType);
            return true;
        }

        void MarkSubmit() {
            submit = true;
        }

        bool Empty() const {
            return command_offset == 0;
        }

        bool HasSubmit() const {
            return submit;
        }

    private:
        Command* first = nullptr;
        Command* last = nullptr;

        size_t command_offset = 0;
        bool submit = false;
        alignas(std::max_align_t) std::array<u8, 0x20000> data{};
    };

    struct State {
        VkRenderPass renderpass{};
        VkFramebuffer framebuffer{};
        VkExtent2D render_area = {0, 0};
        GraphicsPipeline* graphics_pipeline = nullptr;
        bool is_rescaling = false;
        bool rescaling_defined = false;
        f32 rescaling_down_factor = 1.0f;
        bool rescaling_words_defined = false;
        std::array<u32, 8> rescaling_words{};
        size_t rescaling_words_count = 0;
        bool needs_state_enable_refresh = false;
        u32 descriptor_buffer_chunk = 0;
        bool descriptor_buffer_bound = false;
        bool has_xfb = false;
        VkBuffer index_buffer = VK_NULL_HANDLE;
        VkDeviceSize index_offset = 0;
        VkIndexType index_type = VK_INDEX_TYPE_MAX_ENUM;
        u32 vertex_buffer_valid_mask = 0;
        std::array<VkBuffer, 32> vertex_buffers{};
        std::array<VkDeviceSize, 32> vertex_offsets{};
        std::array<VkDeviceSize, 32> vertex_sizes{};
        std::array<VkDeviceSize, 32> vertex_strides{};
    };

    struct DeferredClear {
        const Framebuffer* framebuffer = nullptr;
        u32 color_clear_mask = 0;
        std::array<VkClearValue, 8> color_values{};
        bool depth_stencil = false;
        VkClearValue depth_stencil_value{};
    };

    /// Begins a render pass for the given framebuffer, optionally with clear values.
    void BeginRenderPassImpl(const Framebuffer* framebuffer, VkRenderPass renderpass,
                             const VkClearValue* clear_values, u32 clear_value_count);

    /// If a deferred clear is pending.
    void RealizeDeferredClear();

    void WorkerThread(std::stop_token stop_token);

    void AllocateWorkerCommandBuffer();

    u64 SubmitExecution(VkSemaphore signal_semaphore, VkSemaphore wait_semaphore);

    void AllocateNewContext();

    void EndPendingOperations();

    void EndRenderPass();

    void AcquireNewChunk();

    const Device& device;
    StateTracker& state_tracker;

    std::unique_ptr<MasterSemaphore> master_semaphore;
    std::unique_ptr<AsyncTransferQueue> async_transfer;
    bool compute_writes_pending = false;
    std::unique_ptr<CommandPool> command_pool;

    VideoCommon::QueryCacheBase<QueryCacheParams>* query_cache = nullptr;
    RenderPassCache* render_pass_cache = nullptr;

    vk::CommandBuffer current_cmdbuf;
    vk::CommandBuffer current_upload_cmdbuf;

    DeferredClear deferred_clear;

    std::unique_ptr<CommandChunk> chunk;
    std::function<void()> on_submit;
    std::function<void()> on_end_renderpass;
    std::function<void()> before_record;
    bool in_before_record = false;

    State state;

    u32 num_renderpass_images = 0;
    bool renderpass_discards_msaa_color = false;
    bool renderpass_discards_depth = false;
    std::array<VkImage, 9> renderpass_images{};
    std::array<VkImageSubresourceRange, 9> renderpass_image_ranges{};

    Common::LockFreeSpscRing<std::unique_ptr<CommandChunk>, 256> work_ring;
    std::queue<std::unique_ptr<CommandChunk>> work_overflow;
    std::vector<std::unique_ptr<CommandChunk>> chunk_reserve;
    std::mutex execution_mutex;
    std::mutex reserve_mutex;
    std::mutex queue_mutex;
    std::atomic<bool> worker_sleeping{false};
    std::atomic<u32> pending_chunks{0};
    std::condition_variable_any event_cv;
    mutable std::mutex tick_wait_mutex;
    mutable std::condition_variable tick_wait_cv;
    mutable std::atomic<u32> tick_waiters{0};
    std::atomic<bool> is_lost{false};
    std::atomic<bool> is_shutting_down{false};
    std::atomic<bool> worker_stopped{false};
    std::jthread worker_thread;
};

} // namespace Vulkan
