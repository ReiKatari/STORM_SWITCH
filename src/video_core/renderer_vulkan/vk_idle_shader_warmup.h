// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <deque>
#include <functional>
#include <mutex>

#include "common/common_types.h"
#include "common/thread_worker.h"

namespace Vulkan {

/// Low-priority background shader warmup queue that executes deferred pipeline tasks
/// strictly on E-cores during idle frames or loading pauses under nominal thermals.
class IdleShaderWarmup {
public:
    static constexpr size_t MAX_QUEUE_SIZE = 128U;

    void Enqueue(std::function<void()> task);
    void Tick(Common::ThreadWorker& workers, int in_flight_shaders, double frame_ms);
    void Cancel() noexcept;

    [[nodiscard]] size_t PendingCount() const noexcept;
    [[nodiscard]] u64 WarmedCount() const noexcept {
        return warmed_count.load(std::memory_order_relaxed);
    }

private:
    mutable std::mutex mutex;
    std::deque<std::function<void()>> queue;
    std::atomic<bool> cancelled{false};
    std::atomic<u64> warmed_count{0};
    double ema_frame_ms{16.666};
};

} // namespace Vulkan
