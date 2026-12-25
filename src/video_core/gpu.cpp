// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <list>
#include <memory>
#include <mutex>
#include <utility>

#include "common/assert.h"
#include "common/logging.h"
#include "common/scope_exit.h"
#include "common/settings.h"
#include "common/settings_enums.h"
#include <algorithm>
#include <cmath>
#include "core/core.h"
#include "core/core_timing.h"
#include "hid_core/frontend/emulated_console.h"
#include "hid_core/frontend/emulated_controller.h"
#include "hid_core/hid_core.h"
#include "core/frontend/emu_window.h"
#include "core/frontend/graphics_context.h"
#include "core/hle/service/nvdrv/nvdata.h"
#include "core/perf_stats.h"
#include "video_core/cdma_pusher.h"
#include "video_core/control/channel_state.h"
#include "video_core/control/scheduler.h"
#include "video_core/dma_pusher.h"
#include "video_core/engines/fermi_2d.h"
#include "video_core/engines/kepler_compute.h"
#include "video_core/engines/kepler_memory.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/engines/maxwell_dma.h"
#include "video_core/gpu.h"
#include "video_core/gpu_split.h"
#include "video_core/gpu_thread.h"
#include "video_core/gpu_timestamp.h"
#include "video_core/host1x/host1x.h"
#include "video_core/host1x/syncpoint_manager.h"
#include "video_core/memory_manager.h"
#include "video_core/nx2.h"
#include "video_core/renderer_base.h"
#include "video_core/shader_notify.h"

namespace Tegra {

namespace {
constexpr u64 GpuClockMultiplier(Settings::GpuClock clock) {
    switch (clock) {
    case Settings::GpuClock::Boost:
        return 2;
    case Settings::GpuClock::Overclock:
        return 4;
    case Settings::GpuClock::Custom: {
        const u32 mhz =
            std::clamp<u32>(Settings::values.custom_gpu_clock_mhz.GetValue(), 153U, 1600U);
        return (std::max)(1U, (mhz + 383U) / 384U);
    }
    case Settings::GpuClock::Normal:
    default:
        return 1;
    }
}
} // Anonymous namespace

struct GPU::Impl {
    explicit Impl(Core::System& system_, bool is_async_, bool use_nvdec_)
        : system{system_}
        , gpu_thread{system_}
        , use_nvdec{use_nvdec_}
        , shader_notify()
        , is_async{is_async_}
    {
        if (!Settings::IsCurrentProgramSwitch2()) {
            Tegra::g_nx2_ampere.store(false, std::memory_order_relaxed);
        }
    }

    ~Impl() {
        NotifyShutdown();
        renderer.reset();
        Tegra::g_nx2_ampere.store(false, std::memory_order_relaxed);
    }

    std::shared_ptr<Control::ChannelState> CreateChannel(s32 channel_id) {
        auto channel_state = std::make_shared<Tegra::Control::ChannelState>(channel_id);
        {
            std::scoped_lock lk{channels_mutex};
            channels.emplace(channel_id, channel_state);
        }
        scheduler.DeclareChannel(channel_state);
        return channel_state;
    }

    void BindChannel(s32 channel_id) {
        if (bound_channel != channel_id) {
            Tegra::Control::ChannelState* target_channel = nullptr;
            {
                std::scoped_lock lk{channels_mutex};
                auto it = channels.find(channel_id);
                ASSERT(it != channels.end());
                target_channel = it->second.get();
            }
            bound_channel = channel_id;
            current_channel = target_channel;
            renderer->ReadRasterizer()->BindChannel(*current_channel);
        }
    }

    std::shared_ptr<Control::ChannelState> AllocateChannel() {
        return CreateChannel(new_channel_id++);
    }

    void InitChannel(Control::ChannelState& to_init, u64 program_id) {
        to_init.Init(system, program_id);
        to_init.BindRasterizer(renderer->ReadRasterizer());
        renderer->ReadRasterizer()->InitializeChannel(to_init);
    }

    void InitAddressSpace(Tegra::MemoryManager& memory_manager) {
        memory_manager.BindRasterizer(renderer->ReadRasterizer());
    }

    void ReleaseChannel(Control::ChannelState& to_release) {
        const s32 channel_id = to_release.bind_id;
        const bool was_initialized = to_release.initialized;
        {
            std::scoped_lock lk{channels_mutex};
            channels.erase(channel_id);
        }
        if (was_initialized && renderer && renderer->ReadRasterizer()) {
            if (gpu_started.load(std::memory_order_acquire) &&
                !shutting_down.load(std::memory_order_acquire)) {
                const u64 fence = RequestSyncOperation([this, channel_id]() {
                    if (bound_channel == channel_id) {
                        bound_channel = -1;
                        current_channel = nullptr;
                    }
                    if (renderer && renderer->ReadRasterizer()) {
                        renderer->ReadRasterizer()->ReleaseChannel(channel_id);
                    }
                });
                gpu_thread.TickGPU(is_async);
                WaitForSyncOperation(fence);
            } else if (!gpu_started.load(std::memory_order_acquire)) {
                if (bound_channel == channel_id) {
                    bound_channel = -1;
                    current_channel = nullptr;
                }
                renderer->ReadRasterizer()->ReleaseChannel(channel_id);
            }
        }
        to_release.initialized = false;
        to_release.payload.reset();
        to_release.memory_manager_owner.reset();
        to_release.memory_manager = nullptr;
        LOG_DEBUG(HW_GPU, "Released GPU channel {}", channel_id);
    }

    /// Binds a renderer to the GPU.
    void BindRenderer(std::unique_ptr<VideoCore::RendererBase> renderer_) {
        renderer = std::move(renderer_);
        system.Host1x().memory_manager.BindInterface(renderer->ReadRasterizer());
        system.Host1x().gmmu_manager.BindRasterizer(renderer->ReadRasterizer());
    }

    /// Flush all current written commands into the host GPU for execution.
    void FlushCommands() {
        renderer->ReadRasterizer()->FlushCommands();
    }

    /// Synchronizes CPU writes with Host GPU memory.
    void InvalidateGPUCache() {
        std::function<void(PAddr, size_t)> callback_writes([this](PAddr address, size_t size) {
            renderer->ReadRasterizer()->OnCacheInvalidation(address, size);
        });
        system.GatherGPUDirtyMemory(callback_writes);
    }

    /// Signal the ending of command list.
    void OnCommandListEnd() {
        renderer->ReadRasterizer()->ReleaseFences(false);
        Settings::UpdateGPUAccuracy();
    }

    /// Request a host GPU memory flush from the CPU.
    template <typename Func>
    [[nodiscard]] u64 RequestSyncOperation(Func&& action) {
        std::unique_lock lck{sync_request_mutex};
        const u64 fence = ++last_sync_fence;
        sync_requests.emplace_back(std::forward<Func>(action));
        pending_sync_requests.fetch_add(1, std::memory_order_release);
        return fence;
    }

    /// Obtains current flush request fence id.
    [[nodiscard]] u64 CurrentSyncRequestFence() const {
        return current_sync_fence.load(std::memory_order_relaxed);
    }

    void WaitForSyncOperation(const u64 fence) {
        std::unique_lock lck{sync_request_mutex};
        sync_request_cv.wait(lck, [this, fence] {
            return CurrentSyncRequestFence() >= fence ||
                   shutting_down.load(std::memory_order_acquire);
        });
    }

    u64 RunOnGpuThread(std::function<void()>&& action) {
        const u64 fence = RequestSyncOperation(std::move(action));
        gpu_thread.TickGPU(is_async);
        return fence;
    }

    // Queued without waiting, also with synchronous GPU: callers hold the nx2:gpu region, GPU
    // memory registry or address space lock, which the GPU thread takes when work queued earlier
    // writes into a lazily backed sparse region (BackSparseWrite).
    void RunInOrder(std::function<void()>&& func) {
        static_cast<void>(RequestSyncOperation(std::move(func)));
        gpu_thread.TickGPU(true);
    }

    void WaitForIdle() {
        WaitForSyncOperation(CurrentSyncRequestFence());
    }

    /// Tick pending requests within the GPU.
    void TickWork() {
        // Called on every draw (0.7% of the split's back thread taking the mutex to find nothing).
        // A request queued just after this check runs on the next tick, as one queued just after
        // the mutex was released did.
        if (pending_sync_requests.load(std::memory_order_acquire) == 0) {
            return;
        }
        // Serialize sync_requests execution across GPU and GPUBack threads in strict FIFO order.
        // Guard against re-entrant TickWork() calls from inside a request() callback so a nested
        // tick cannot pull and run subsequent requests out of order before the current one finishes.
        std::unique_lock exec_lck{sync_exec_mutex};
        if (in_tick_work) {
            return;
        }
        in_tick_work = true;
        SCOPE_EXIT {
            in_tick_work = false;
        };
        std::unique_lock lck{sync_request_mutex};
        bool ran_any = false;
        while (!sync_requests.empty()) {
            auto request = std::move(sync_requests.front());
            sync_requests.pop_front();
            pending_sync_requests.fetch_sub(1, std::memory_order_relaxed);
            lck.unlock();
            request();
            current_sync_fence.fetch_add(1, std::memory_order_release);
            ran_any = true;
            lck.lock();
        }
        lck.unlock();
        if (ran_any) {
            sync_request_cv.notify_all();
        }
    }

    [[nodiscard]] u64 GetTicks() const {
        if (VideoCore::Nx2IsActive() || Settings::IsCurrentProgramSwitch2()) {
            if (LegacyTimestamps()) {
                return ReadGpuTimestamp(system.CoreTiming(), false,
                                        Settings::values.gpu_clock.GetValue(),
                                        ampere_anchor.load(std::memory_order_relaxed));
            }
            return system.CoreTiming().GetGPUTicks();
        }
        const u64 gpu_tick = system.CoreTiming().GetGPUTicks();
        const auto clock = Settings::values.gpu_clock.GetValue();
        const u64 mult = GpuClockMultiplier(clock);
        if (Settings::values.use_fast_gpu_time.GetValue() ||
            Settings::values.storm_lowend_turbo.GetValue()) {
            const u64 divisor = Settings::values.drs_resolution_lock.GetValue()
                                    ? (std::min<u64>)(u64{512}, u64{256} * mult)
                                    : (256ULL * mult);
            const u64 scaled = gpu_tick / divisor;
            return (gpu_tick > 0 && scaled == 0) ? u64{1} : scaled;
        }
        return gpu_tick / mult;
    }

    /// Whether the running Switch 2 title keeps GPU tick timestamps (UsesLegacyAmpereTimestamps).
    /// Known once the application process exists; until then (program id 0) defaults to false.
    [[nodiscard]] bool LegacyTimestamps() const {
        s8 known = legacy_timestamps.load(std::memory_order_relaxed);
        if (known < 0) {
            const u64 program_id = system.GetApplicationProcessProgramID();
            if (program_id == 0) {
                return false;
            }
            known = UsesLegacyAmpereTimestamps(program_id) ? 1 : 0;
            legacy_timestamps.store(known, std::memory_order_relaxed);
        }
        return known != 0;
    }

    void RendererFrameEndNotify() {
        ampere_anchor.store(
            AmpereAnchor::At(static_cast<u64>(system.CoreTiming().GetGlobalTimeNs().count()),
                             Settings::values.gpu_clock.GetValue()),
            std::memory_order_relaxed);
        system.GetPerfStats().EndGameFrame();
    }

    /// Performs any additional setup necessary in order to begin GPU emulation.
    /// This can be used to launch any necessary threads and register any necessary
    /// core timing events.
    void Start() {
        Settings::UpdateGPUAccuracy();
        gpu_started.store(true, std::memory_order_release);
        gpu_thread.StartThread(*renderer, renderer->Context(), scheduler);
    }

    void SignalShutdown() {
        shutting_down.store(true, std::memory_order_release);
        gpu_started.store(false, std::memory_order_release);
        {
            std::scoped_lock lk{sync_mutex};
            sync_cv.notify_all();
        }
        {
            std::scoped_lock lk{sync_request_mutex};
            sync_request_cv.notify_all();
        }
        gpu_thread.SignalShutdown();
        VideoCommon::GpuSplit::Get().SignalStop();
        if (renderer) {
            if (auto* rast = renderer->ReadRasterizer()) {
                rast->SignalShutdownAsync();
            }
        }
    }

    void NotifyShutdown() {
        SignalShutdown();
        gpu_thread.NotifyShutdown();
        VideoCommon::GpuSplit::Get().Stop();
        if (renderer) {
            if (auto* rast = renderer->ReadRasterizer()) {
                rast->CancelPendingAsyncWork();
            }
        }
        {
            std::scoped_lock lk{sync_mutex};
            sync_cv.notify_all();
        }
        {
            std::scoped_lock lk{sync_request_mutex};
            sync_request_cv.notify_all();
        }
    }

    /// Obtain the CPU Context
    void ObtainContext() {
        if (!cpu_context) {
            cpu_context = renderer->GetRenderWindow().CreateSharedContext();
        }
        cpu_context->MakeCurrent();
    }

    /// Release the CPU Context
    void ReleaseContext() {
        cpu_context->DoneCurrent();
    }

    /// Push GPU command entries to be processed
    void PushGPUEntries(s32 channel, Tegra::CommandList&& entries) {
        gpu_thread.SubmitList(channel, std::move(entries), is_async);
    }

    /// Notify rasterizer that any caches of the specified region should be flushed to Switch memory
    void FlushRegion(DAddr addr, u64 size) {
        gpu_thread.FlushRegion(addr, size, is_async);
    }

    VideoCore::RasterizerDownloadArea OnCPURead(DAddr addr, u64 size) {
        auto raster_area = renderer->ReadRasterizer()->GetFlushArea(addr, size);
        if (raster_area.preemtive) {
            return raster_area;
        }
        raster_area.preemtive = true;
        const u64 fence = RequestSyncOperation([this, &raster_area]() {
            renderer->ReadRasterizer()->FlushRegion(raster_area.start_address, raster_area.end_address - raster_area.start_address);
        });
        gpu_thread.TickGPU(is_async);
        WaitForSyncOperation(fence);
        return raster_area;
    }

    /// Notify rasterizer that any caches of the specified region should be invalidated
    void InvalidateRegion(DAddr addr, u64 size, [[maybe_unused]] bool preserve_gpu_writes = false) {
        gpu_thread.InvalidateRegion(addr, size);
    }

    bool OnCPUWrite(DAddr addr, u64 size) {
        return renderer->ReadRasterizer()->OnCPUWrite(addr, size);
    }

    bool MustFlushRegion(DAddr addr, u64 size) {
        if (!renderer || !renderer->ReadRasterizer()) {
            return false;
        }
        return renderer->ReadRasterizer()->MustFlushRegion(addr, size);
    }

    /// Notify rasterizer that any caches of the specified region should be flushed and invalidated
    void FlushAndInvalidateRegion(DAddr addr, u64 size) {
        gpu_thread.FlushAndInvalidateRegion(addr, size, is_async);
    }

    std::vector<std::pair<DAddr, std::size_t>> SyncAndSnapshotForSaveState() {
        std::vector<std::pair<DAddr, std::size_t>> ranges;
        if (!renderer || !renderer->ReadRasterizer() || shutting_down.load(std::memory_order_relaxed)) {
            return ranges;
        }
        const u64 fence = RequestSyncOperation([this, &ranges]() {
            renderer->ReadRasterizer()->FlushAndSnapshotForSaveState(ranges);
        });
        gpu_thread.TickGPU(is_async);
        WaitForSyncOperation(fence);
        return ranges;
    }

    void WaitIdleForLoadState() {
        if (!renderer || !renderer->ReadRasterizer() || shutting_down.load(std::memory_order_relaxed)) {
            return;
        }
        const u64 fence = RequestSyncOperation([this]() {
            renderer->ReadRasterizer()->WaitIdleForLoadState();
        });
        gpu_thread.TickGPU(is_async);
        WaitForSyncOperation(fence);
    }

    void SyncAndInvalidateForLoadState(std::span<const std::pair<DAddr, std::size_t>> sequences) {
        if (!renderer || !renderer->ReadRasterizer() || shutting_down.load(std::memory_order_relaxed)) {
            return;
        }
        const u64 fence = RequestSyncOperation([this, sequences]() {
            renderer->ReadRasterizer()->InvalidateForLoadState(sequences);
        });
        gpu_thread.TickGPU(is_async);
        WaitForSyncOperation(fence);
    }

    void RequestComposite(std::vector<Tegra::FramebufferConfig>&& layers, std::vector<Service::Nvidia::NvFence>&& fences) {
        const size_t num_fences{fences.size()};
        size_t current_request_counter{};
        if (num_fences != 0) {
            std::unique_lock<std::mutex> lk(request_swap_mutex);
            if (free_swap_counters.empty()) {
                current_request_counter = request_swap_counters.size();
                request_swap_counters.emplace_back(num_fences);
            } else {
                current_request_counter = free_swap_counters.front();
                request_swap_counters[current_request_counter] = num_fences;
                free_swap_counters.pop_front();
            }
        }
        pending_composite_fence = RequestSyncOperation(
            [this, current_request_counter, num_fences, composite_layers = std::move(layers),
             composite_fences = std::move(fences)] {
                if (num_fences == 0) {
                    renderer->Composite(composite_layers);
                    return;
                }
                auto& syncpoint_manager = system.Host1x().GetSyncpointManager();
                const auto executer = [this, current_request_counter, composite_layers]() {
                    {
                        std::unique_lock<std::mutex> lk(request_swap_mutex);
                        if (--request_swap_counters[current_request_counter] != 0) {
                            return;
                        }
                        free_swap_counters.push_back(current_request_counter);
                    }
                    renderer->Composite(composite_layers);
                };
                for (size_t i = 0; i < num_fences; i++) {
                    syncpoint_manager.RegisterGuestAction(composite_fences[i].id,
                                                          composite_fences[i].value, executer);
                }
            });
        gpu_thread.TickGPU(is_async);
    }

    void WaitForComposite() {
        const u64 fence = pending_composite_fence;
        if (fence == 0) {
            return;
        }
        pending_composite_fence = 0;
        if (shutting_down.load(std::memory_order_relaxed)) {
            return;
        }
        WaitForSyncOperation(fence);
    }

    void RefreshPresent() {
        if (shutting_down.load(std::memory_order_relaxed) || !renderer) {
            return;
        }
        bool expected = false;
        if (!refresh_present_pending.compare_exchange_strong(expected, true,
                                                             std::memory_order_acq_rel)) {
            return;
        }
        (void)RequestSyncOperation([this] {
            refresh_present_pending.store(false, std::memory_order_release);
            if (!shutting_down.load(std::memory_order_relaxed) && renderer) {
                renderer->RefreshPresent();
            }
        });
        gpu_thread.TickGPU(is_async);
    }

    std::vector<u8> GetAppletCaptureBuffer() {
        std::vector<u8> out;

        const auto wait_fence =
            RequestSyncOperation([&] { out = renderer->GetAppletCaptureBuffer(); });
        gpu_thread.TickGPU(is_async);
        WaitForSyncOperation(wait_fence);

        return out;
    }

    Core::System& system;

    // Destruction of thread must be done before all (non trivial)
    // previous members has been destroyed
    VideoCommon::GPUThread::ThreadManager gpu_thread;

    std::unique_ptr<VideoCore::RendererBase> renderer;
    const bool use_nvdec;

    s32 new_channel_id{1};
    /// Shader build notifier
    VideoCore::ShaderNotify shader_notify;
    /// When true, we are about to shut down emulation session, so terminate outstanding tasks
    std::atomic_bool shutting_down{};
    std::atomic_bool gpu_started{};
    std::atomic_bool refresh_present_pending{false};

    std::array<std::atomic<u32>, Service::Nvidia::MaxSyncPoints> syncpoints{};

    std::array<std::list<u32>, Service::Nvidia::MaxSyncPoints> syncpt_interrupts;

    std::mutex sync_mutex;
    std::mutex device_mutex;

    std::condition_variable sync_cv;

    std::deque<std::function<void()>> sync_requests;
    /// sync_requests.size(), read without the mutex: TickWork runs on every draw and the queue
    /// is almost always empty.
    std::atomic<u32> pending_sync_requests{};
    std::atomic<u64> current_sync_fence{};
    std::atomic<AmpereAnchor> ampere_anchor{};
    mutable std::atomic<s8> legacy_timestamps{-1};
    u64 last_sync_fence{};
    std::recursive_mutex sync_exec_mutex;
    bool in_tick_work{false};
    std::mutex sync_request_mutex;
    std::condition_variable sync_request_cv;

    const bool is_async;

    std::unique_ptr<Core::Frontend::GraphicsContext> cpu_context;

    Tegra::Control::Scheduler scheduler;
    std::mutex channels_mutex;
    ankerl::unordered_dense::map<s32, std::shared_ptr<Tegra::Control::ChannelState>> channels;
    Tegra::Control::ChannelState* current_channel;
    s32 bound_channel{-1};

    std::deque<size_t> free_swap_counters;
    std::deque<size_t> request_swap_counters;
    std::mutex request_swap_mutex;
    u64 pending_composite_fence{};
    f32 depth_3d_center_x{0.0f};
    f32 depth_3d_center_y{0.0f};
    f32 depth_3d_smooth_x{0.0f};
    f32 depth_3d_smooth_y{0.0f};
    bool depth_3d_center_init{false};
};

GPU::GPU(Core::System& system, bool is_async, bool use_nvdec)
    : impl{std::make_unique<Impl>(system, is_async, use_nvdec)}
{}

GPU::~GPU() = default;

std::shared_ptr<Control::ChannelState> GPU::AllocateChannel() {
    return impl->AllocateChannel();
}

void GPU::InitChannel(Control::ChannelState& to_init, u64 program_id) {
    impl->InitChannel(to_init, program_id);
}

void GPU::BindChannel(s32 channel_id) {
    impl->BindChannel(channel_id);
}

void GPU::ReleaseChannel(Control::ChannelState& to_release) {
    impl->ReleaseChannel(to_release);
}

void GPU::InitAddressSpace(Tegra::MemoryManager& memory_manager) {
    impl->InitAddressSpace(memory_manager);
}

void GPU::BindRenderer(std::unique_ptr<VideoCore::RendererBase> renderer) {
    impl->BindRenderer(std::move(renderer));
}

void GPU::FlushCommands() {
    impl->FlushCommands();
}

void GPU::InvalidateGPUCache() {
    impl->InvalidateGPUCache();
}

void GPU::OnCommandListEnd() {
    impl->OnCommandListEnd();
}

u64 GPU::RequestFlush(DAddr addr, std::size_t size) {
    return impl->RequestSyncOperation([this, addr, size]() {
        impl->renderer->ReadRasterizer()->FlushRegion(addr, size);
    });
}

u64 GPU::CurrentSyncRequestFence() const {
    return impl->CurrentSyncRequestFence();
}

void GPU::WaitForSyncOperation(u64 fence) {
    return impl->WaitForSyncOperation(fence);
}

void GPU::TickWork() {
    impl->TickWork();
}

/// Gets a mutable reference to the Host1x interface
Host1x::Host1x& GPU::Host1x() {
    return impl->system.Host1x();
}

/// Gets an immutable reference to the Host1x interface.
const Host1x::Host1x& GPU::Host1x() const {
    return impl->system.Host1x();
}

Engines::Maxwell3D& GPU::Maxwell3D() {
    return impl->current_channel->payload->maxwell_3d;
}

const Engines::Maxwell3D& GPU::Maxwell3D() const {
    return impl->current_channel->payload->maxwell_3d;
}

Engines::KeplerCompute& GPU::KeplerCompute() {
    return impl->current_channel->payload->kepler_compute;
}

const Engines::KeplerCompute& GPU::KeplerCompute() const {
    return impl->current_channel->payload->kepler_compute;
}

Tegra::DmaPusher& GPU::DmaPusher() {
    return impl->current_channel->payload->dma_pusher;
}

const Tegra::DmaPusher& GPU::DmaPusher() const {
    return impl->current_channel->payload->dma_pusher;
}

VideoCore::RendererBase& GPU::Renderer() {
    return *impl->renderer;
}

const VideoCore::RendererBase& GPU::Renderer() const {
    return *impl->renderer;
}

VideoCore::ShaderNotify& GPU::ShaderNotify() {
    return impl->shader_notify;
}

const VideoCore::ShaderNotify& GPU::ShaderNotify() const {
    return impl->shader_notify;
}

void GPU::RequestComposite(std::vector<Tegra::FramebufferConfig>&& layers,
                           std::vector<Service::Nvidia::NvFence>&& fences) {
    impl->RequestComposite(std::move(layers), std::move(fences));
}

void GPU::WaitForComposite() {
    impl->WaitForComposite();
}

void GPU::RefreshPresent() {
    impl->RefreshPresent();
}

std::vector<u8> GPU::GetAppletCaptureBuffer() {
    return impl->GetAppletCaptureBuffer();
}

u64 GPU::GetTicks() const {
    return impl->GetTicks();
}

bool GPU::IsAsync() const {
    return impl->is_async;
}

bool GPU::UseNvdec() const {
    return impl->use_nvdec;
}

void GPU::RendererFrameEndNotify() {
    impl->RendererFrameEndNotify();
}

void GPU::Start() {
    impl->Start();
}

void GPU::SignalShutdown() {
    impl->SignalShutdown();
}

void GPU::NotifyShutdown() {
    impl->NotifyShutdown();
}

void GPU::ObtainContext() {
    impl->ObtainContext();
}

void GPU::ReleaseContext() {
    impl->ReleaseContext();
}

void GPU::PushGPUEntries(s32 channel, Tegra::CommandList&& entries) {
    impl->PushGPUEntries(channel, std::move(entries));
}

VideoCore::RasterizerDownloadArea GPU::OnCPURead(PAddr addr, u64 size) {
    return impl->OnCPURead(addr, size);
}

void GPU::FlushRegion(DAddr addr, u64 size) {
    impl->FlushRegion(addr, size);
}

u64 GPU::RunOnGpuThread(std::function<void()>&& action) {
    return impl->RunOnGpuThread(std::move(action));
}

void GPU::RunInOrder(std::function<void()>&& func) {
    impl->RunInOrder(std::move(func));
}

void GPU::WaitForIdle() {
    impl->WaitForIdle();
}

void GPU::InvalidateRegion(DAddr addr, u64 size, bool preserve_gpu_writes) {
    impl->InvalidateRegion(addr, size, preserve_gpu_writes);
}

void GPU::InvalidateRegionImmediate(DAddr addr, u64 size) {
    if (impl->renderer && impl->renderer->ReadRasterizer()) {
        impl->renderer->ReadRasterizer()->InvalidateRegion(addr, size);
    }
}

void GPU::FlushQueryCacheImmediate(DAddr addr, u64 size) {
    if (impl->renderer && impl->renderer->ReadRasterizer()) {
        impl->renderer->ReadRasterizer()->FlushRegion(addr, size, VideoCommon::CacheType::QueryCache);
    }
}

bool GPU::OnCPUWrite(DAddr addr, u64 size) {
    return impl->OnCPUWrite(addr, size);
}

bool GPU::MustFlushRegion(DAddr addr, u64 size) {
    return impl->MustFlushRegion(addr, size);
}

void GPU::FlushAndInvalidateRegion(DAddr addr, u64 size) {
    impl->FlushAndInvalidateRegion(addr, size);
}

void GPU::UpdateDepth3DTiltFromHID() {
    if (Settings::values.depth_3d_mode.GetValue() != Settings::Depth3DMode::GyroParallax) {
        return;
    }
    f32 raw_x = 0.0f;
    f32 raw_y = 0.0f;
    bool has_imu = false;
    auto& hid = impl->system.HIDCore();
    if (const auto* console = hid.GetEmulatedConsole()) {
        const auto motion = console->GetMotionValues();
        const f32 ax = motion.raw_status.accel.x.value;
        const f32 ay = motion.raw_status.accel.y.value;
        const f32 az = motion.raw_status.accel.z.value;
        const f32 mag2 = ax * ax + ay * ay + az * az;
        if (mag2 > 0.16f && mag2 < 4.0f) {
            raw_x = ax;
            raw_y = ay;
            has_imu = true;
        }
    }
    if (!has_imu) {
        if (const auto* p1 = hid.GetEmulatedController(Core::HID::NpadIdType::Player1)) {
            const auto motions = p1->GetMotionValues();
            for (const auto& m : motions) {
                const f32 ax = m.raw_status.accel.x.value;
                const f32 ay = m.raw_status.accel.y.value;
                const f32 az = m.raw_status.accel.z.value;
                const f32 mag2 = ax * ax + ay * ay + az * az;
                if (mag2 > 0.16f && mag2 < 4.0f) {
                    raw_x = ax;
                    raw_y = ay;
                    has_imu = true;
                    break;
                }
            }
        }
    }
    const auto now_ms = static_cast<u64>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
    if (has_imu) {
        if (!impl->depth_3d_center_init) {
            impl->depth_3d_center_x = raw_x;
            impl->depth_3d_center_y = raw_y;
            impl->depth_3d_center_init = true;
        } else {
            impl->depth_3d_center_x += (raw_x - impl->depth_3d_center_x) * 0.005f;
            impl->depth_3d_center_y += (raw_y - impl->depth_3d_center_y) * 0.005f;
        }
        // Accelerometer values in G (~1.0 G = 9.8 m/s^2); normalize +/-0.45 G tilt to [-1..1]
        const f32 target_x = std::clamp((raw_x - impl->depth_3d_center_x) / 0.45f, -1.0f, 1.0f);
        const f32 target_y = std::clamp((raw_y - impl->depth_3d_center_y) / 0.45f, -1.0f, 1.0f);
        impl->depth_3d_smooth_x = impl->depth_3d_smooth_x * 0.78f + target_x * 0.22f;
        impl->depth_3d_smooth_y = impl->depth_3d_smooth_y * 0.78f + target_y * 0.22f;
        Settings::values.depth_3d_tilt_x.store(impl->depth_3d_smooth_x, std::memory_order_relaxed);
        Settings::values.depth_3d_tilt_y.store(impl->depth_3d_smooth_y, std::memory_order_relaxed);
        Settings::values.depth_3d_last_input_ms.store(now_ms, std::memory_order_relaxed);
    }
}

std::vector<std::pair<DAddr, std::size_t>> GPU::SyncAndSnapshotForSaveState() {
    return impl->SyncAndSnapshotForSaveState();
}

void GPU::WaitIdleForLoadState() {
    impl->WaitIdleForLoadState();
}

void GPU::SyncAndInvalidateForLoadState(std::span<const std::pair<DAddr, std::size_t>> sequences) {
    impl->SyncAndInvalidateForLoadState(sequences);
}

GPU::EngineSnapshot GPU::SnapshotEngines() {
    EngineSnapshot snapshot;
    if (impl->current_channel && impl->current_channel->payload) {
        const auto& m3d = impl->current_channel->payload->maxwell_3d;
        snapshot.maxwell3d_state.resize(sizeof(m3d.regs));
        std::memcpy(snapshot.maxwell3d_state.data(), &m3d.regs, sizeof(m3d.regs));

        const auto& kc = impl->current_channel->payload->kepler_compute;
        snapshot.kepler_compute_state.resize(sizeof(kc.regs));
        std::memcpy(snapshot.kepler_compute_state.data(), &kc.regs, sizeof(kc.regs));
    }
    return snapshot;
}

void GPU::RestoreEngines(const EngineSnapshot& snapshot) {
    if (impl->current_channel && impl->current_channel->payload) {
        if (!snapshot.maxwell3d_state.empty()) {
            auto& m3d = impl->current_channel->payload->maxwell_3d;
            const size_t sz = std::min(sizeof(m3d.regs), snapshot.maxwell3d_state.size());
            std::memcpy(&m3d.regs, snapshot.maxwell3d_state.data(), sz);
        }
        if (!snapshot.kepler_compute_state.empty()) {
            auto& kc = impl->current_channel->payload->kepler_compute;
            const size_t sz = std::min(sizeof(kc.regs), snapshot.kepler_compute_state.size());
            std::memcpy(&kc.regs, snapshot.kepler_compute_state.data(), sz);
        }
    }
}

} // namespace Tegra