// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common/pll_frame_pacer.h"

#include <algorithm>
#include <cmath>

namespace Common {

void PllFramePacer::Reset() noexcept {
    last_desired_ns = 0;
    last_actual_ns = 0;
    next_present_ns = 0;
    integral_error_ns = 0.0;
    phase_offset_ns = 0;
}

void PllFramePacer::UpdateRefreshPeriod(u64 period_ns) noexcept {
    if (period_ns == 0) {
        return;
    }
    if (refresh_period_ns != 0 && period_ns != refresh_period_ns) {
        integral_error_ns = 0.0;
        phase_offset_ns = 0;
    }
    refresh_period_ns = period_ns;
}

void PllFramePacer::ObservePresentTiming(u64 desired_ns, u64 actual_ns) noexcept {
    if (actual_ns == 0 || refresh_period_ns == 0) {
        return;
    }
    last_actual_ns = actual_ns;
    if (desired_ns == 0) {
        return;
    }
    last_desired_ns = desired_ns;
    const double period = static_cast<double>(refresh_period_ns);
    const double raw_error = static_cast<double>(static_cast<s64>(actual_ns - desired_ns));
    // Drop outlier spikes (> 2 full vsync cycles) so shader compile pauses do not wind up the loop.
    if (std::abs(raw_error) > period * 2.0) {
        return;
    }
    const double deadband = period * DEADBAND_RATIO;
    const double filtered_error = (std::abs(raw_error) <= deadband) ? 0.0 : raw_error;
    const double max_integral = period * INTEGRAL_CLAMP_RATIO;
    integral_error_ns = std::clamp(integral_error_ns + filtered_error * KI,
                                   -max_integral, max_integral);
    const double correction = std::clamp(filtered_error * KP + integral_error_ns,
                                         -period * 0.40, period * 0.40);
    phase_offset_ns = static_cast<s64>(correction);
}

u64 PllFramePacer::PredictNextPresentNs(u64 now_ns, u64 target_period_ns) noexcept {
    const u64 period_ns = target_period_ns > 0 ? target_period_ns : refresh_period_ns;
    if (period_ns == 0) {
        return 0;
    }
    const u64 max_drift_ns = period_ns * 4ULL;
    const bool needs_reanchor =
        next_present_ns == 0 ||
        (now_ns > next_present_ns && (now_ns - next_present_ns) > max_drift_ns) ||
        (next_present_ns > now_ns && (next_present_ns - now_ns) > max_drift_ns);

    if (needs_reanchor) {
        if (last_actual_ns > 0 && last_actual_ns <= now_ns &&
            (now_ns - last_actual_ns) <= max_drift_ns) {
            const u64 cycles = ((now_ns - last_actual_ns) / period_ns) + 1ULL;
            next_present_ns = last_actual_ns + cycles * period_ns;
        } else {
            next_present_ns = now_ns + period_ns;
        }
    } else {
        const s64 adjusted_step = static_cast<s64>(period_ns) - (phase_offset_ns / 2);
        const u64 clamped_step = static_cast<u64>(
            std::clamp<s64>(adjusted_step, static_cast<s64>(period_ns / 2ULL),
                            static_cast<s64>(period_ns * 2ULL)));
        next_present_ns += clamped_step;
        if (last_actual_ns > 0 && next_present_ns > last_actual_ns) {
            const u64 rem = (next_present_ns - last_actual_ns) % period_ns;
            if (rem < period_ns / 2ULL) {
                next_present_ns -= rem;
            } else {
                next_present_ns += (period_ns - rem);
            }
        }
        if (next_present_ns <= now_ns) {
            const u64 behind = ((now_ns - next_present_ns) / period_ns) + 1ULL;
            next_present_ns += behind * period_ns;
        }
    }
    const u64 half_period = period_ns / 2ULL;
    return next_present_ns > half_period ? (next_present_ns - half_period) : 0ULL;
}

} // namespace Common
