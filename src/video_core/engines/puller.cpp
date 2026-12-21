// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2022 yuzu Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <atomic>
#include <cstdlib>

#include "common/assert.h"
#include "common/logging.h"
#include "common/settings.h"
#include "core/core.h"
#include "video_core/control/channel_state.h"
#include "video_core/dma_pusher.h"
#include "video_core/engines/fermi_2d.h"
#include "video_core/engines/kepler_compute.h"
#include "video_core/engines/kepler_memory.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/engines/maxwell_dma.h"
#include "video_core/engines/puller.h"
#include "video_core/gpu.h"
#include "video_core/host1x/host1x.h"
#include "video_core/memory_manager.h"
#include "video_core/native_query_trace.h"
#include "video_core/nx2.h"
#include "video_core/nx2_profile.h"
#include "video_core/rasterizer_interface.h"

namespace Tegra::Engines {

namespace {

constexpr u32 Gf100BindClassMask = 0xffff;
constexpr u32 Gf100BindValidMask =  0x1f0000 | Gf100BindClassMask;

u32 ReadNativeSemaphoreWord(DmaPusher& dma_pusher, GPUVAddr address) {
    const auto cpu_address = dma_pusher.memory_manager.GpuToCpuAddress(address);
    constexpr auto sem_caches = VideoCommon::CacheType::BufferCache | VideoCommon::CacheType::QueryCache;
    if (cpu_address && dma_pusher.rasterizer->MustFlushRegion(*cpu_address, sizeof(u32), sem_caches)) {
        dma_pusher.rasterizer->FlushRegion(*cpu_address, sizeof(u32), sem_caches);
        const u32 value = dma_pusher.memory_manager.Read<u32>(address);
        LOG_WARNING(HW_GPU, "Native semaphore buffer readback: address={:#x}, current={}", address, value);
        VideoCommon::TraceNativeQuery(6, dma_pusher.memory_manager.GetID(), address, *cpu_address, 0, value, 0);
        return value;
    }
    return dma_pusher.memory_manager.Read<u32>(address);
}


} // Anonymous namespace

void Puller::ProcessBindMethod(DmaPusher& dma_pusher, const MethodCall& method_call) {
    LOG_DEBUG(HW_GPU, "Binding subchannel {} to engine {:#x}", method_call.subchannel, method_call.argument);
    u32 engine = method_call.argument;
    if ((engine & ~Gf100BindClassMask) != 0 && (engine & ~Gf100BindValidMask) == 0) {
        engine &= Gf100BindClassMask;
    }

    if (dma_pusher.channel_state.native_abi) dma_pusher.memory_manager.EnableNativeTiling();
    const auto engine_id = static_cast<EngineID>(engine);
    bound_engines[method_call.subchannel] = engine_id;
    switch (engine_id) {
    case EngineID::FERMI_TWOD_A:
        dma_pusher.BindSubchannel(&dma_pusher.channel_state.payload->fermi_2d, method_call.subchannel, EngineTypes::Fermi2D);
        break;
    case EngineID::AMPERE_B:
    case EngineID::AMPERE_A:
    case EngineID::TURING_A:
        if (!dma_pusher.channel_state.native_abi) { UNIMPLEMENTED_MSG("Native GPU class on legacy channel"); return; }
        dma_pusher.channel_state.payload->maxwell_3d.SetNativeTuringMacroMode(true);
        dma_pusher.BindSubchannel(&dma_pusher.channel_state.payload->maxwell_3d, method_call.subchannel, EngineTypes::Maxwell3D);
        break;
    case EngineID::PASCAL_B:
    case EngineID::MAXWELL_B:
        dma_pusher.channel_state.payload->maxwell_3d.SetNativeTuringMacroMode(false);
        dma_pusher.BindSubchannel(&dma_pusher.channel_state.payload->maxwell_3d, method_call.subchannel, EngineTypes::Maxwell3D);
        break;
    case EngineID::AMPERE_COMPUTE_B:
    case EngineID::AMPERE_COMPUTE_A:
        if (!dma_pusher.channel_state.native_abi) { UNIMPLEMENTED_MSG("Native GPU class on legacy channel"); return; }
        [[fallthrough]];
    case EngineID::PASCAL_COMPUTE_B:
    case EngineID::KEPLER_COMPUTE_B: {
        const bool is_ampere_compute = (engine_id == EngineID::AMPERE_COMPUTE_B || engine_id == EngineID::AMPERE_COMPUTE_A);
        if (is_ampere_compute && dma_pusher.channel_state.native_macro_context) {
            auto& context = *dma_pusher.channel_state.native_macro_context;
            dma_pusher.channel_state.payload->kepler_compute.SetNativeMacroMode(&context.engine, context.positions, &context);
        } else {
            dma_pusher.channel_state.payload->kepler_compute.SetNativeMacroMode(
                is_ampere_compute ? &dma_pusher.channel_state.payload->maxwell_3d.GetNativeMacroEngine() : nullptr,
                dma_pusher.channel_state.payload->maxwell_3d.GetNativeMacroPositions());
        }
        dma_pusher.BindSubchannel(&dma_pusher.channel_state.payload->kepler_compute, method_call.subchannel, EngineTypes::KeplerCompute);
        break;
    }
    case EngineID::AMPERE_DMA_COPY_B:
    case EngineID::AMPERE_DMA_COPY_A:
        if (!dma_pusher.channel_state.native_abi) { UNIMPLEMENTED_MSG("Native GPU class on legacy channel"); return; }
        [[fallthrough]];
    case EngineID::PASCAL_DMA_COPY_A:
    case EngineID::MAXWELL_DMA_COPY_B:
    case EngineID::MAXWELL_DMA_COPY_A:
        dma_pusher.BindSubchannel(&dma_pusher.channel_state.payload->maxwell_dma, method_call.subchannel, EngineTypes::MaxwellDMA);
        break;
    case EngineID::KEPLER_INLINE_TO_MEMORY_B:
        dma_pusher.BindSubchannel(&dma_pusher.channel_state.payload->kepler_memory, method_call.subchannel, EngineTypes::KeplerMemory);
        break;
    case EngineID::NV01_TIMER:
        dma_pusher.BindSubchannel(&dma_pusher.channel_state.payload->nv01_timer, method_call.subchannel, EngineTypes::Nv01Timer);
        break;
    default:
        LOG_ERROR(HW_GPU, "Unimplemented engine {:04X}", engine_id);
        break;
    }
}

void Puller::ProcessFenceActionMethod(DmaPusher& dma_pusher) {
    switch (regs.fence_action.op) {
    case Puller::FenceOperation::Acquire: {
        // S2-GPU-07: On Switch 2 multi-queue channels, flush pending fences and wait bounded on syncpoint.
        if (dma_pusher.channel_state.native_abi) {
            dma_pusher.rasterizer->ReleaseFences(false);
            auto& sp = dma_pusher.system.Host1x().GetSyncpointManager();
            const u32 sid = regs.fence_action.syncpoint_id;
            const u32 target = regs.fence_value;
            if (sid < sp.GetSyncpointCount() && !sp.IsReadyGuest(sid, target) &&
                !dma_pusher.memory_manager.IsShuttingDown()) {
                (void)sp.WaitGuestFor(sid, target, std::chrono::milliseconds{4});
            }
        } else {
            dma_pusher.rasterizer->ReleaseFences();
        }
        break;
    }
    case Puller::FenceOperation::Increment:
        if (dma_pusher.channel_state.native_abi) {
            const auto& context = dma_pusher.channel_state.native_macro_context;
            if (context && (context->engine.native_execution_failed || context->compute_engine.native_execution_failed)) {
                LOG_ERROR(HW_GPU, "Native submission completion blocked by failed GPU work: syncpoint={}", regs.fence_action.syncpoint_id.Value());
                break;
            }
        }
        dma_pusher.rasterizer->SignalSyncPoint(regs.fence_action.syncpoint_id);
        break;
    default:
        LOG_ERROR(HW_GPU, "Unimplemented operation {}", regs.fence_action.op.Value());
        break;
    }
}

Puller::~Puller() {
    Tegra::Nx2SemaphoreWaiters::Get().Remove(this);
}

bool Puller::CanResumeNativeAcquire(DmaPusher& dma_pusher) const {
    return native_acquire && !dma_pusher.memory_manager.IsShuttingDown() &&
           (Tegra::Nx2SemaphoreWaiters::Get().Latched(this) ||
            native_acquire->Matches(ReadNativeSemaphoreWord(dma_pusher, native_acquire->address)));
}

bool Puller::ResumeNativeAcquire(DmaPusher& dma_pusher) {
    if (!native_acquire) return true;
    if (!CanResumeNativeAcquire(dma_pusher)) return false;
    LOG_DEBUG(HW_GPU, "Native channel resumed after semaphore: channel={}, address={:#x}, current={}, required={}",
              dma_pusher.channel_state.bind_id, native_acquire->address,
              dma_pusher.memory_manager.Read<u32>(native_acquire->address), native_acquire->value);
    VideoCommon::TraceNativeQuery(5, dma_pusher.memory_manager.GetID(), native_acquire->address,
        dma_pusher.memory_manager.GpuToCpuAddress(native_acquire->address).value_or(0),
        0, native_acquire->value, native_acquire->operation);
    Tegra::Nx2SemaphoreWaiters::Get().Remove(this);
    native_acquire.reset();
    return true;
}

void Puller::ProcessSemaphoreTriggerMethod(DmaPusher& dma_pusher) {
    const auto semaphoreOperationMask = 0xF;
    const auto op = GpuSemaphoreOperation(regs.semaphore_trigger & semaphoreOperationMask);
    if (op == GpuSemaphoreOperation::WriteLong) {
        const GPUVAddr sequence_address{regs.semaphore_address.SemaphoreAddress()};
        const u32 payload = regs.semaphore_sequence;
        const auto properties = dma_pusher.channel_state.native_abi
            ? ((regs.semaphore_trigger & (1U << 24))
                   ? VideoCommon::QueryPropertiesFlags::IsAFence
                   : (VideoCommon::QueryPropertiesFlags::IsAFence | VideoCommon::QueryPropertiesFlags::HasTimeout))
            : VideoCommon::QueryPropertiesFlags::HasTimeout;
        dma_pusher.rasterizer->Query(sequence_address, VideoCommon::QueryType::Payload, properties, payload, 0);
        if (const u64 mirror = Tegra::Nx2SemaphoreMirror(sequence_address); mirror != 0) {
            dma_pusher.rasterizer->Query(mirror, VideoCommon::QueryType::Payload, properties, payload, 0);
        }
    } else {
        do {
            u32 word{};
            if (dma_pusher.channel_state.native_abi) {
                VideoCommon::Nx2Profile::Add(VideoCommon::Nx2Profile::Counter::AcquireChecks, 1);
                word = ReadNativeSemaphoreWord(dma_pusher, regs.semaphore_address.SemaphoreAddress());
                const auto ready = [&] {
                    if (op == GpuSemaphoreOperation::AcquireEqual) return word == regs.semaphore_sequence;
                    if (op == GpuSemaphoreOperation::AcquireGequal) return word >= regs.semaphore_sequence;
                    if (op == GpuSemaphoreOperation::AcquireMask) return (word & regs.semaphore_sequence) != 0;
                    return false;
                };
                if (!ready()) {
                    // Non-blocking fence poll only: never stall the entire host GPU queue here,
                    // since the releasing command often lives on another channel waiting for this
                    // channel to suspend via Nx2SemaphoreWaiters.
                    dma_pusher.rasterizer->ReleaseFences(false);
                    word = ReadNativeSemaphoreWord(dma_pusher, regs.semaphore_address.SemaphoreAddress());
                    static u32 native_wait_traces{};
                    static const bool native_draw_diag = Settings::GetDebugOverride("EDEN_NATIVE_DRAW_DIAGNOSTICS") != nullptr;
                    if (native_draw_diag && ready() && native_wait_traces++ < 8) [[unlikely]] {
                        LOG_WARNING(HW_GPU, "Native semaphore completed after pending GPU fences: address={:#x}, current={}, required={}",
                                    regs.semaphore_address.SemaphoreAddress(), word, regs.semaphore_sequence);
                    }
                }
                if (!ready()) {
                    VideoCommon::Nx2Profile::Add(VideoCommon::Nx2Profile::Counter::AcquireWaits, 1);
                    if (!NativeSemaphoreWait::Supported(static_cast<u32>(op))) {
                        if (auto context = dma_pusher.channel_state.native_macro_context) context->engine.native_execution_failed = true;
                        LOG_ERROR(HW_GPU, "Unsupported native semaphore operation {}", static_cast<u32>(op));
                    } else {
                        const GPUVAddr wait_addr = regs.semaphore_address.SemaphoreAddress();
                        const auto wait_cpu = dma_pusher.memory_manager.GpuToCpuAddress(wait_addr);
                        if (wait_cpu) {
                            Tegra::Nx2SemaphoreWaiters::Get().Add(this, *wait_cpu, regs.semaphore_sequence, static_cast<u32>(op));
                        } else if (const auto syncpoint_id =
                                       dma_pusher.memory_manager.NativeSyncpointShimId(wait_addr)) {
                            Tegra::Nx2SemaphoreWaiters::Get().Add(
                                this, Tegra::Nx2SemaphoreWaiters::SyncpointKey(*syncpoint_id),
                                regs.semaphore_sequence, static_cast<u32>(op));
                        } else {
                            static std::atomic<u32> unmapped_wait_count{0};
                            const u32 count =
                                unmapped_wait_count.fetch_add(1, std::memory_order_relaxed) + 1;
                            if (count <= 16 || (count % 1024) == 0) {
                                LOG_WARNING(HW_GPU,
                                            "Native semaphore acquire on unmapped GPU address={:#x} "
                                            "channel={} required={} op={} (#{})",
                                            wait_addr, dma_pusher.channel_state.bind_id,
                                            regs.semaphore_sequence, static_cast<u32>(op), count);
                            }
                        }
                        // Re-check once after registering waiter to close any race with async fence thread.
                        word = ReadNativeSemaphoreWord(dma_pusher, wait_addr);
                        if (ready() || Tegra::Nx2SemaphoreWaiters::Get().Latched(this)) {
                            Tegra::Nx2SemaphoreWaiters::Get().Remove(this);
                            break;
                        }
                        native_acquire = NativeSemaphoreWait{wait_addr, regs.semaphore_sequence, static_cast<u32>(op)};
                        VideoCommon::TraceNativeQuery(4, dma_pusher.memory_manager.GetID(), native_acquire->address,
                            wait_cpu.value_or(0), 0, native_acquire->value, native_acquire->operation);
                        LOG_DEBUG(HW_GPU, "Native channel suspended for semaphore: channel={}, address={:#x}, current={}, required={}",
                                  dma_pusher.channel_state.bind_id, native_acquire->address, word, native_acquire->value);
                    }
                }
                break;
            }
            word = dma_pusher.memory_manager.Read<u32>(regs.semaphore_address.SemaphoreAddress());
            regs.acquire_source = true;
            regs.acquire_value = regs.semaphore_sequence;
            if (op == GpuSemaphoreOperation::AcquireEqual) {
                regs.acquire_active = true;
                regs.acquire_mode = false;
                if (word != regs.acquire_value) {
                    dma_pusher.rasterizer->ReleaseFences();
                    continue;
                }
            } else if (op == GpuSemaphoreOperation::AcquireGequal) {
                regs.acquire_active = true;
                regs.acquire_mode = true;
                if (word < regs.acquire_value) {
                    dma_pusher.rasterizer->ReleaseFences();
                    continue;
                }
            } else if (op == GpuSemaphoreOperation::AcquireMask) {
                if (word && regs.semaphore_sequence == 0) {
                    dma_pusher.rasterizer->ReleaseFences();
                    continue;
                }
            } else {
                LOG_ERROR(HW_GPU, "Invalid semaphore operation");
            }
        } while (false);
    }
}

void Puller::ProcessSemaphoreRelease(DmaPusher& dma_pusher) {
    const GPUVAddr sequence_address{regs.semaphore_address.SemaphoreAddress()};
    const u32 payload = regs.semaphore_release;
    dma_pusher.rasterizer->Query(sequence_address, VideoCommon::QueryType::Payload, VideoCommon::QueryPropertiesFlags::IsAFence, payload, 0);
    if (const u64 mirror = Tegra::Nx2SemaphoreMirror(sequence_address); mirror != 0) {
        dma_pusher.rasterizer->Query(mirror, VideoCommon::QueryType::Payload, VideoCommon::QueryPropertiesFlags::IsAFence, payload, 0);
    }
}

void Puller::ProcessSemaphoreAcquire(DmaPusher& dma_pusher) {
    const GPUVAddr sem_addr = regs.semaphore_address.SemaphoreAddress();
    const auto value = regs.semaphore_acquire;
    // S2-GPU-06: On Switch 2 native_abi, route SemaphoreAcquire through non-blocking
    // ReadNativeSemaphoreWord + Nx2SemaphoreWaiters suspension so cross-channel waits never deadlock.
    if (dma_pusher.channel_state.native_abi) {
        u32 word = ReadNativeSemaphoreWord(dma_pusher, sem_addr);
        if (word != value) {
            dma_pusher.rasterizer->ReleaseFences(false);
            word = ReadNativeSemaphoreWord(dma_pusher, sem_addr);
        }
        if (word != value && !dma_pusher.memory_manager.IsShuttingDown()) {
            const auto wait_cpu = dma_pusher.memory_manager.GpuToCpuAddress(sem_addr);
            if (wait_cpu) {
                Tegra::Nx2SemaphoreWaiters::Get().Add(
                    this, *wait_cpu, value, static_cast<u32>(GpuSemaphoreOperation::AcquireEqual));
            }
            word = ReadNativeSemaphoreWord(dma_pusher, sem_addr);
            if (word == value || Tegra::Nx2SemaphoreWaiters::Get().Latched(this)) {
                Tegra::Nx2SemaphoreWaiters::Get().Remove(this);
                return;
            }
            native_acquire = NativeSemaphoreWait{
                sem_addr, value, static_cast<u32>(GpuSemaphoreOperation::AcquireEqual)};
        }
        return;
    }
    u32 word = dma_pusher.memory_manager.Read<u32>(sem_addr);
    while (word != value && !dma_pusher.memory_manager.IsShuttingDown()) {
        regs.acquire_active = true;
        regs.acquire_value = value;
        dma_pusher.rasterizer->ReleaseFences();
        word = dma_pusher.memory_manager.Read<u32>(sem_addr);
        regs.acquire_mode = false;
        regs.acquire_source = false;
    }
}

/// Calls a GPU puller method.
void Puller::CallPullerMethod(DmaPusher& dma_pusher, const MethodCall& method_call) {
    regs.reg_array[method_call.method] = method_call.argument;
    const auto method = static_cast<BufferMethods>(method_call.method);

    switch (method) {
    case BufferMethods::BindObject: {
        ProcessBindMethod(dma_pusher, method_call);
        break;
    }
    case BufferMethods::Nop:
    case BufferMethods::SemaphoreAddressHigh:
    case BufferMethods::SemaphoreAddressLow:
    case BufferMethods::SemaphoreSequencePayload:
    case BufferMethods::SyncpointPayload:
    case BufferMethods::WrcacheFlush:
        break;
    case BufferMethods::RefCnt:
        dma_pusher.rasterizer->SignalReference();
        break;
    case BufferMethods::SyncpointOperation:
        ProcessFenceActionMethod(dma_pusher);
        break;
    case BufferMethods::WaitForIdle:
        dma_pusher.rasterizer->WaitForIdle();
        break;
    case BufferMethods::SemaphoreOperation: {
        ProcessSemaphoreTriggerMethod(dma_pusher);
        break;
    }
    case BufferMethods::NonStallInterrupt: {
        // Notifies the host that the GPU reached this point without stalling the pusher (934a1ba).
        dma_pusher.rasterizer->SignalReference();
        break;
    }
    case BufferMethods::MemOpA: {
        LOG_TRACE(HW_GPU, "Memory Operation A");
        break;
    }
    case BufferMethods::MemOpB: {
        // Implement this better.
        dma_pusher.rasterizer->InvalidateGPUCache();
        break;
    }
    case BufferMethods::MemOpC:
        LOG_TRACE(HW_GPU, "Memory Operation C");
        break;
    case BufferMethods::MemOpD: {
        LOG_TRACE(HW_GPU, "Memory Operation D");
        break;
    }
    case BufferMethods::SemaphoreAcquire: {
        ProcessSemaphoreAcquire(dma_pusher);
        break;
    }
    case BufferMethods::SemaphoreRelease: {
        ProcessSemaphoreRelease(dma_pusher);
        break;
    }
    case BufferMethods::Yield: {
        // TODO(Kmather73): Research and implement this method.
        LOG_ERROR(HW_GPU, "Special puller engine method Yield not implemented");
        break;
    }
    default:
        LOG_ERROR(HW_GPU, "Special puller engine method {:X} not implemented", method);
        break;
    }
}

/// Calls a GPU engine method.
void Puller::CallEngineMethod(DmaPusher& dma_pusher, const MethodCall& method_call) {
    const EngineID engine = bound_engines[method_call.subchannel];
    switch (engine) {
    case EngineID::FERMI_TWOD_A:
        dma_pusher.channel_state.payload->fermi_2d.CallMethod(dma_pusher.system, method_call.method, method_call.argument, method_call.IsLastCall());
        break;
    case EngineID::AMPERE_B:
    case EngineID::AMPERE_A:
    case EngineID::TURING_A:
    case EngineID::PASCAL_B:
    case EngineID::MAXWELL_B:
        dma_pusher.channel_state.payload->maxwell_3d.CallMethod(dma_pusher.system, method_call.method, method_call.argument, method_call.IsLastCall());
        break;
    case EngineID::AMPERE_COMPUTE_B:
    case EngineID::AMPERE_COMPUTE_A:
        if (!dma_pusher.channel_state.native_abi) { UNIMPLEMENTED_MSG("Native GPU class on legacy channel"); return; }
        [[fallthrough]];
    case EngineID::PASCAL_COMPUTE_B:
    case EngineID::KEPLER_COMPUTE_B:
        dma_pusher.channel_state.payload->kepler_compute.CallMethod(dma_pusher.system, method_call.method, method_call.argument, method_call.IsLastCall());
        break;
    case EngineID::AMPERE_DMA_COPY_B:
    case EngineID::AMPERE_DMA_COPY_A:
        if (!dma_pusher.channel_state.native_abi) { UNIMPLEMENTED_MSG("Native GPU class on legacy channel"); return; }
        [[fallthrough]];
    case EngineID::PASCAL_DMA_COPY_A:
    case EngineID::MAXWELL_DMA_COPY_B:
    case EngineID::MAXWELL_DMA_COPY_A:
        dma_pusher.channel_state.payload->maxwell_dma.CallMethod(dma_pusher.system, method_call.method, method_call.argument, method_call.IsLastCall());
        break;
    case EngineID::KEPLER_INLINE_TO_MEMORY_B:
        dma_pusher.channel_state.payload->kepler_memory.CallMethod(dma_pusher.system, method_call.method, method_call.argument, method_call.IsLastCall());
        break;
    case EngineID::NV01_TIMER:
        dma_pusher.channel_state.payload->nv01_timer.CallMethod(dma_pusher.system, method_call.method, method_call.argument, method_call.IsLastCall());
        break;
    default:
        LOG_ERROR(HW_GPU, "Unimplemented engine");
        break;
    }
}

/// Calls a GPU engine multivalue method.
void Puller::CallEngineMultiMethod(DmaPusher& dma_pusher, u32 method, u32 subchannel, const u32* base_start, u32 amount, u32 methods_pending) {
    if (subchannel >= bound_engines.size()) {
        return;
    }
    const EngineID engine = bound_engines[subchannel];
    switch (engine) {
    case EngineID::FERMI_TWOD_A:
        dma_pusher.channel_state.payload->fermi_2d.CallMultiMethod(dma_pusher.system, method, base_start, amount, methods_pending);
        break;
    case EngineID::AMPERE_B:
    case EngineID::AMPERE_A:
    case EngineID::TURING_A:
    case EngineID::PASCAL_B:
    case EngineID::MAXWELL_B:
        dma_pusher.channel_state.payload->maxwell_3d.CallMultiMethod(dma_pusher.system, method, base_start, amount, methods_pending);
        break;
    case EngineID::AMPERE_COMPUTE_B:
    case EngineID::AMPERE_COMPUTE_A:
        if (!dma_pusher.channel_state.native_abi) { UNIMPLEMENTED_MSG("Native GPU class on legacy channel"); return; }
        [[fallthrough]];
    case EngineID::PASCAL_COMPUTE_B:
    case EngineID::KEPLER_COMPUTE_B:
        dma_pusher.channel_state.payload->kepler_compute.CallMultiMethod(dma_pusher.system, method, base_start, amount, methods_pending);
        break;
    case EngineID::AMPERE_DMA_COPY_B:
    case EngineID::AMPERE_DMA_COPY_A:
        if (!dma_pusher.channel_state.native_abi) { UNIMPLEMENTED_MSG("Native GPU class on legacy channel"); return; }
        [[fallthrough]];
    case EngineID::PASCAL_DMA_COPY_A:
    case EngineID::MAXWELL_DMA_COPY_B:
    case EngineID::MAXWELL_DMA_COPY_A:
        dma_pusher.channel_state.payload->maxwell_dma.CallMultiMethod(dma_pusher.system, method, base_start, amount, methods_pending);
        break;
    case EngineID::KEPLER_INLINE_TO_MEMORY_B:
        dma_pusher.channel_state.payload->kepler_memory.CallMultiMethod(dma_pusher.system, method, base_start, amount, methods_pending);
        break;
    case EngineID::NV01_TIMER:
        dma_pusher.channel_state.payload->nv01_timer.CallMultiMethod(dma_pusher.system, method, base_start, amount, methods_pending);
        break;
    default:
        LOG_ERROR(HW_GPU, "Unimplemented engine");
        break;
    }
}

/// Calls a GPU method.
void Puller::CallMethod(DmaPusher& dma_pusher, const MethodCall& method_call) {
    LOG_TRACE(HW_GPU, "Processing method {:08X} on subchannel {}", method_call.method, method_call.subchannel);
    if (method_call.subchannel >= bound_engines.size()) {
        return;
    }

    if (ExecuteMethodOnEngine(dma_pusher, method_call.method)) {
        CallEngineMethod(dma_pusher, method_call);
    } else {
        CallPullerMethod(dma_pusher, method_call);
    }
}

/// Calls a GPU multivalue method.
void Puller::CallMultiMethod(DmaPusher& dma_pusher, u32 method, u32 subchannel, const u32* base_start, u32 amount, u32 methods_pending) {
    LOG_TRACE(HW_GPU, "Processing method {:08X} on subchannel {}", method, subchannel);
    if (subchannel >= bound_engines.size()) {
        return;
    }
    if (ExecuteMethodOnEngine(dma_pusher, method)) {
        CallEngineMultiMethod(dma_pusher, method, subchannel, base_start, amount, methods_pending);
    } else {
        for (u32 i = 0; i < amount; i++) {
            CallPullerMethod(dma_pusher, MethodCall{
                method,
                base_start[i],
                subchannel,
                methods_pending - i,
            });
        }
    }
}

/// Determines where the method should be executed.
[[nodiscard]] bool Puller::ExecuteMethodOnEngine(DmaPusher& dma_pusher, u32 method) {
    const auto buffer_method = BufferMethods(method);
    return buffer_method >= BufferMethods::NonPullerMethods;
}

} // namespace Tegra::Engines
