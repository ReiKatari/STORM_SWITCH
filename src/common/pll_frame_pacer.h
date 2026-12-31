// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "common/common_types.h"

namespace Common {

/// Closed-loop PI phase-locked loop (PLL) frame pacer aligned to display timing feedback.
/// Smooths 16.6ms <-> 33.3ms micro-stutters via integral drift correction and a +/-30% jitter
/// hysteresis deadband while resisting windup on loading pauses.
class PllFramePacer {
public:
    void Reset() noexcept;
    void UpdateRefreshPeriod(u64 period_ns) noexcept;
    void ObservePresentTiming(u64 desired_ns, u64 actual_ns) noexcept;
    [[nodiscard]] u64 PredictNextPresentNs(u64 now_ns, u64 target_period_ns) noexcept;
    [[nodiscard]] s64 PhaseOffsetNs() const noexcept { return phase_offset_ns; }

private:
    static constexpr double KP = 0.12;
    static constexpr double KI = 0.015;
    static constexpr double INTEGRAL_CLAMP_RATIO = 0.15;
    static constexpr double DEADBAND_RATIO = 0.30;

    u64 refresh_period_ns{0};
    u64 last_desired_ns{0};
    u64 last_actual_ns{0};
    u64 next_present_ns{0};
    double integral_error_ns{0.0};
    s64 phase_offset_ns{0};
};

} // namespace Common
