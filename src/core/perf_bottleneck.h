// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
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
    u32 vram_used_mb{0};
    u32 vram_budget_mb{0};
    BottleneckKind kind{BottleneckKind::Balanced};
};

/// Zero-allocation, lock-free rolling telemetry for live bottleneck HUD breakdown.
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
            snap.kind = BottleneckKind::Balanced;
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
    std::atomic<u64> shader_compile_us{0};
    std::atomic<u64> readback_us{0};
    std::atomic<u32> vram_used_mb{0};
    std::atomic<u32> vram_budget_mb{0};
};

} // namespace Core
