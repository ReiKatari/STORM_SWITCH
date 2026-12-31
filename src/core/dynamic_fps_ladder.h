// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>

#include "common/common_types.h"

namespace Core {

/// Dynamic FPS Cap Ladder: steps target FPS smoothly across 60 -> 45 -> 40 (120Hz) -> 30
/// under sustained load or thermal pressure so 120Hz screens lock onto exact 3rd-frame 40 FPS
/// instead of jittering between 35 and 48 FPS.
class DynamicFpsLadder {
public:
    static DynamicFpsLadder& Instance() noexcept;

    void Reset() noexcept;
    void ReportFrame(double frame_ms, u32 display_hz) noexcept;
    [[nodiscard]] u32 EffectiveCapFps() const noexcept {
        return active_cap_fps.load(std::memory_order_acquire);
    }
    [[nodiscard]] u64 EffectivePeriodNs() const noexcept;

private:
    DynamicFpsLadder() = default;

    std::atomic<u32> active_cap_fps{0};
    double ema_frame_ms{16.666};
    u32 over_budget_streak{0};
    u32 under_budget_streak{0};
    u32 rung_index{0};
    u32 last_display_hz{60};
};

} // namespace Core
