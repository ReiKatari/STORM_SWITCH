// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <mutex>
#include <vector>
#include "common/common_types.h"

namespace Core {

enum class BottleneckKind : u32 {
    Balanced = 0,
    CPU = 1,
    GPU = 2,
    Shader = 3,
    Readback = 4,
    VRAM = 5,
};

struct BottleneckSnapshot {
    u64 cpu_us{0};
    u64 gpu_wait_us{0};
    u64 shader_compile_us{0};
    u64 readback_us{0};
    u64 io_us{0};
    u32 vram_used_mb{0};
    u32 vram_budget_mb{0};
    BottleneckKind kind{BottleneckKind::Balanced};
};

struct BottleneckSample {
    u64 cpu_us{0};
    u64 gpu_wait_us{0};
    u64 shader_compile_us{0};
    u64 io_us{0};
    u32 vram_used_mb{0};
    u32 vram_budget_mb{0};
    u32 fps_x10{0};
    BottleneckKind kind{BottleneckKind::Balanced};
};

/// Zero-allocation, lock-free rolling telemetry for live bottleneck HUD breakdown
/// and cooperative CPU<->GPU workload routing (e.g. Hybrid ASTC decode, CPU index expansion).
class PerfBottleneck {
public:
    static PerfBottleneck& Instance() noexcept {
        static PerfBottleneck instance;
        return instance;
    }

    void RecordCpuUs(u64 us) noexcept {
        cpu_us.store(us, std::memory_order_relaxed);
    }

    void RecordGpuWaitUs(u64 us) noexcept {
        gpu_wait_us.store(us, std::memory_order_relaxed);
    }

    void AddGpuWaitUs(u64 us) noexcept {
        if (us > 0) {
            frame_gpu_wait_us.fetch_add(us, std::memory_order_relaxed);
        }
    }

    void AddIoReadUs(u64 us) noexcept {
        if (us > 0) {
            frame_io_us.fetch_add(us, std::memory_order_relaxed);
            io_read_us.fetch_add(us, std::memory_order_relaxed);
        }
    }

    void RecordFpsX10(u32 val) noexcept {
        last_fps_x10.store(val, std::memory_order_relaxed);
    }

    /// Commits one completed frame's CPU work time and accumulated GPU semaphore wait time,
    /// updating EMA averages, hysteresis-protected router state, and 120-sample history ring.
    void OnFrameComplete(u64 frame_cpu_us) noexcept {
        const u64 frame_wait_us = frame_gpu_wait_us.exchange(0, std::memory_order_relaxed);
        const u64 frame_io = frame_io_us.exchange(0, std::memory_order_relaxed);
        cpu_us.store(frame_cpu_us, std::memory_order_relaxed);
        gpu_wait_us.store(frame_wait_us, std::memory_order_relaxed);

        const u64 prev_cpu = ema_cpu_us.load(std::memory_order_relaxed);
        const u64 prev_gpu = ema_gpu_wait_us.load(std::memory_order_relaxed);
        const u64 next_cpu = prev_cpu == 0 ? frame_cpu_us : ((prev_cpu * 7ULL + frame_cpu_us) / 8ULL);
        const u64 next_gpu = prev_gpu == 0 ? frame_wait_us : ((prev_gpu * 7ULL + frame_wait_us) / 8ULL);
        ema_cpu_us.store(next_cpu, std::memory_order_relaxed);
        ema_gpu_wait_us.store(next_gpu, std::memory_order_relaxed);

        BottleneckKind candidate = BottleneckKind::Balanced;
        if (next_gpu >= 2500ULL && next_gpu * 10ULL >= next_cpu * 14ULL) {
            candidate = BottleneckKind::GPU;
        } else if (next_cpu >= 6000ULL && next_cpu * 10ULL >= next_gpu * 15ULL) {
            candidate = BottleneckKind::CPU;
        }

        const u32 current_mode = router_mode.load(std::memory_order_relaxed);
        if (static_cast<u32>(candidate) == current_mode) {
            hysteresis_count.store(0, std::memory_order_relaxed);
            pending_mode.store(current_mode, std::memory_order_relaxed);
        } else {
            const u32 prev_pending = pending_mode.load(std::memory_order_relaxed);
            if (prev_pending == static_cast<u32>(candidate)) {
                const u32 streak = hysteresis_count.fetch_add(1, std::memory_order_relaxed) + 1U;
                constexpr u32 HYSTERESIS_FRAMES = 6U;
                if (streak >= HYSTERESIS_FRAMES) {
                    router_mode.store(static_cast<u32>(candidate), std::memory_order_release);
                    hysteresis_count.store(0, std::memory_order_relaxed);
                }
            } else {
                pending_mode.store(static_cast<u32>(candidate), std::memory_order_relaxed);
                hysteresis_count.store(1, std::memory_order_relaxed);
            }
        }

        // Record into 120-sample circular history buffer for Live Bottleneck Inspector.
        const u64 shd_us = shader_compile_us.load(std::memory_order_relaxed);
        const u32 vram_used = vram_used_mb.load(std::memory_order_relaxed);
        const u32 vram_budget = vram_budget_mb.load(std::memory_order_relaxed);
        const u32 fps_x10 = last_fps_x10.load(std::memory_order_relaxed);
        const auto active_kind = static_cast<BottleneckKind>(router_mode.load(std::memory_order_relaxed));
        if (history_mutex.try_lock()) {
            history[history_head] = BottleneckSample{
                frame_cpu_us, frame_wait_us, shd_us, frame_io, vram_used, vram_budget, fps_x10, active_kind};
            history_head = (history_head + 1U) % HISTORY_CAPACITY;
            if (history_count < HISTORY_CAPACITY) {
                ++history_count;
            }
            history_mutex.unlock();
        }
    }

    void CopyHistory(std::vector<BottleneckSample>& out) const {
        std::scoped_lock lock{history_mutex};
        out.clear();
        out.reserve(history_count);
        const size_t start = (history_head + HISTORY_CAPACITY - history_count) % HISTORY_CAPACITY;
        for (size_t i = 0; i < history_count; ++i) {
            out.push_back(history[(start + i) % HISTORY_CAPACITY]);
        }
    }

    [[nodiscard]] BottleneckKind CurrentRouterMode() const noexcept {
        return static_cast<BottleneckKind>(router_mode.load(std::memory_order_acquire));
    }

    [[nodiscard]] bool IsGpuBound() const noexcept {
        return CurrentRouterMode() == BottleneckKind::GPU;
    }

    [[nodiscard]] bool IsCpuBound() const noexcept {
        return CurrentRouterMode() == BottleneckKind::CPU;
    }

    void AddShaderCompileUs(u64 us) noexcept {
        shader_compile_us.fetch_add(us, std::memory_order_relaxed);
    }

    void AddReadbackUs(u64 us) noexcept {
        readback_us.fetch_add(us, std::memory_order_relaxed);
    }

    void RecordVramMb(u32 used_mb, u32 budget_mb) noexcept {
        vram_used_mb.store(used_mb, std::memory_order_relaxed);
        vram_budget_mb.store(budget_mb, std::memory_order_relaxed);
    }

    [[nodiscard]] BottleneckSnapshot TakeIntervalSnapshot() noexcept {
        BottleneckSnapshot snap{};
        snap.cpu_us = cpu_us.load(std::memory_order_relaxed);
        snap.gpu_wait_us = gpu_wait_us.load(std::memory_order_relaxed);
        snap.shader_compile_us = shader_compile_us.exchange(0, std::memory_order_relaxed);
        snap.readback_us = readback_us.exchange(0, std::memory_order_relaxed);
        snap.io_us = io_read_us.exchange(0, std::memory_order_relaxed);
        snap.vram_used_mb = vram_used_mb.load(std::memory_order_relaxed);
        snap.vram_budget_mb = vram_budget_mb.load(std::memory_order_relaxed);

        if (snap.vram_budget_mb > 0 &&
            static_cast<u64>(snap.vram_used_mb) * 100ULL >=
                static_cast<u64>(snap.vram_budget_mb) * 92ULL) {
            snap.kind = BottleneckKind::VRAM;
        } else if (snap.shader_compile_us >= 12000ULL) {
            snap.kind = BottleneckKind::Shader;
        } else if (snap.readback_us >= 4000ULL) {
            snap.kind = BottleneckKind::Readback;
        } else if (snap.gpu_wait_us > snap.cpu_us * 2ULL && snap.gpu_wait_us >= 3000ULL) {
            snap.kind = BottleneckKind::GPU;
        } else if (snap.cpu_us > snap.gpu_wait_us * 2ULL && snap.cpu_us >= 8000ULL) {
            snap.kind = BottleneckKind::CPU;
        } else {
            snap.kind = CurrentRouterMode();
        }
        return snap;
    }

    [[nodiscard]] static const char* KindCode(BottleneckKind kind) noexcept {
        switch (kind) {
        case BottleneckKind::CPU:
            return "CPU";
        case BottleneckKind::GPU:
            return "GPU";
        case BottleneckKind::Shader:
            return "SHD";
        case BottleneckKind::Readback:
            return "RBK";
        case BottleneckKind::VRAM:
            return "VRAM";
        default:
            return "OK";
        }
    }

private:
    std::atomic<u64> cpu_us{0};
    std::atomic<u64> gpu_wait_us{0};
    std::atomic<u64> frame_gpu_wait_us{0};
    std::atomic<u64> ema_cpu_us{0};
    std::atomic<u64> ema_gpu_wait_us{0};
    std::atomic<u64> shader_compile_us{0};
    std::atomic<u64> readback_us{0};
    std::atomic<u64> frame_io_us{0};
    std::atomic<u64> io_read_us{0};
    std::atomic<u32> vram_used_mb{0};
    std::atomic<u32> vram_budget_mb{0};
    std::atomic<u32> last_fps_x10{0};
    std::atomic<u32> router_mode{static_cast<u32>(BottleneckKind::Balanced)};
    std::atomic<u32> pending_mode{static_cast<u32>(BottleneckKind::Balanced)};
    std::atomic<u32> hysteresis_count{0};

    static constexpr size_t HISTORY_CAPACITY = 120U;
    mutable std::mutex history_mutex;
    std::array<BottleneckSample, HISTORY_CAPACITY> history{};
    size_t history_head{0};
    size_t history_count{0};
};

} // namespace Core
