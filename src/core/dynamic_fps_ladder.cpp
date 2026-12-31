// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/dynamic_fps_ladder.h"

#include <algorithm>
#include <array>

#include "common/settings.h"
#include "common/thermal_governor.h"

namespace Core {

DynamicFpsLadder& DynamicFpsLadder::Instance() noexcept {
    static DynamicFpsLadder instance;
    return instance;
}

void DynamicFpsLadder::Reset() noexcept {
    active_cap_fps.store(0U, std::memory_order_release);
    ema_frame_ms = 16.666;
    over_budget_streak = 0;
    under_budget_streak = 0;
    rung_index = 0;
}

void DynamicFpsLadder::ReportFrame(double frame_ms, u32 display_hz) noexcept {
    const auto mode = Settings::values.dynamic_fps_cap_ladder.GetValue();
    if (mode == Settings::DynamicFpsLadderMode::Off ||
        !Settings::values.use_speed_limit.GetValue() ||
        Settings::values.current_speed_mode.GetValue() == Settings::SpeedMode::Turbo) {
        if (active_cap_fps.load(std::memory_order_relaxed) != 0U) {
            Reset();
        }
        return;
    }

    if (display_hz > 0) {
        last_display_hz = display_hz;
    }
    const bool high_refresh = last_display_hz >= 110U;
    static constexpr std::array<u32, 4> kLadder120{60U, 45U, 40U, 30U};
    static constexpr std::array<u32, 4> kLadder60{60U, 45U, 30U, 30U};
    const auto& ladder = high_refresh ? kLadder120 : kLadder60;
    const u32 max_rung = high_refresh ? 3U : 2U;
    if (rung_index > max_rung) {
        rung_index = max_rung;
    }

    const double clamped_ms = std::clamp(frame_ms, 1.0, 120.0);
    ema_frame_ms = ema_frame_ms * 0.88 + clamped_ms * 0.12;

    const auto thermal = Common::ThermalGovernor::Instance().Level();
    const bool aggressive = mode == Settings::DynamicFpsLadderMode::Aggressive;
    const u32 down_threshold = aggressive ? 10U : 18U;
    const u32 up_threshold = aggressive ? 120U : 90U;

    const u32 cur_fps = ladder[rung_index];
    const double cur_budget_ms = 1000.0 / static_cast<double>(cur_fps);
    const double down_limit_ms = cur_budget_ms * (aggressive ? 1.06 : 1.12);

    const bool thermal_pressure = thermal >= Common::ThermalLevel::Moderate;
    if (ema_frame_ms > down_limit_ms || (thermal_pressure && rung_index < 1U)) {
        under_budget_streak = 0;
        if (++over_budget_streak >= down_threshold && rung_index < max_rung) {
            ++rung_index;
            over_budget_streak = 0;
        }
    } else if (rung_index > 0U && !thermal_pressure) {
        over_budget_streak = 0;
        const u32 prev_fps = ladder[rung_index - 1U];
        const double up_budget_ms = (1000.0 / static_cast<double>(prev_fps)) * 0.88;
        if (ema_frame_ms <= up_budget_ms) {
            if (++under_budget_streak >= up_threshold) {
                --rung_index;
                under_budget_streak = 0;
            }
        } else {
            under_budget_streak = 0;
        }
    } else {
        over_budget_streak = 0;
        under_budget_streak = 0;
    }

    const u32 next_cap = ladder[rung_index];
    active_cap_fps.store(next_cap, std::memory_order_release);
}

u64 DynamicFpsLadder::EffectivePeriodNs() const noexcept {
    const u32 cap = active_cap_fps.load(std::memory_order_acquire);
    if (cap == 0U) {
        return 0ULL;
    }
    return 1'000'000'000ULL / static_cast<u64>(cap);
}

} // namespace Core
