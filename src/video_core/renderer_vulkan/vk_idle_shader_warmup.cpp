// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "video_core/renderer_vulkan/vk_idle_shader_warmup.h"

#include <algorithm>

#include "common/settings.h"
#include "common/thermal_governor.h"
#include "common/thread.h"
#include "common/thread_worker.h"

namespace Vulkan {

void IdleShaderWarmup::Enqueue(std::function<void()> task) {
    if (!task || cancelled.load(std::memory_order_acquire)) {
        return;
    }
    std::scoped_lock lock{mutex};
    if (queue.size() >= MAX_QUEUE_SIZE) {
        return;
    }
    queue.push_back(std::move(task));
}

void IdleShaderWarmup::Tick(Common::ThreadWorker& workers, int in_flight_shaders,
                            double frame_ms) {
    if (cancelled.load(std::memory_order_acquire) ||
        !Settings::values.use_idle_shader_warmup.GetValue()) {
        return;
    }
    ema_frame_ms = ema_frame_ms * 0.85 + std::clamp(frame_ms, 1.0, 200.0) * 0.15;
    if (in_flight_shaders > 0 || workers.PendingCount() > 0) {
        return;
    }
    if (Common::ThermalGovernor::Instance().Level() >= Common::ThermalLevel::Moderate) {
        return;
    }
    const bool idle_or_loading = (ema_frame_ms <= 20.0) || (frame_ms >= 80.0);
    if (!idle_or_loading) {
        return;
    }
    std::function<void()> task;
    {
        std::scoped_lock lock{mutex};
        if (queue.empty()) {
            return;
        }
        task = std::move(queue.front());
        queue.pop_front();
    }
    if (!task) {
        return;
    }
    workers.QueueWork(
        [this, job = std::move(task)] {
            if (cancelled.load(std::memory_order_acquire)) {
                return;
            }
            Common::SetCurrentThreadToEfficiencyCores();
            job();
            warmed_count.fetch_add(1U, std::memory_order_relaxed);
        },
        Common::ThreadWorker::Priority::Background);
}

void IdleShaderWarmup::Cancel() noexcept {
    cancelled.store(true, std::memory_order_release);
    std::scoped_lock lock{mutex};
    queue.clear();
}

size_t IdleShaderWarmup::PendingCount() const noexcept {
    std::scoped_lock lock{mutex};
    return queue.size();
}

} // namespace Vulkan
