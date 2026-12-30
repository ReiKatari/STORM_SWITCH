// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <chrono>

#include "common/common_types.h"

namespace Common {

/// 4-tier cross-platform thermal pressure ladder.
enum class ThermalLevel : u32 {
    Nominal = 0,
    Light = 1,
    Moderate = 2,
    Severe = 3,
};

/// Cross-platform thermal and power governor.
///
/// Android: queries AThermal_acquireManager / AThermal_getCurrentThermalStatus /
/// AThermal_getThermalHeadroom(mgr, 10) via dlopen("libandroid.so") with /sys/class/thermal
/// and battery temp fallback, plus external JNI thermal status injection.
/// Windows: queries GetSystemPowerStatus (battery saver / low battery on DC).
class ThermalGovernor {
public:
    static ThermalGovernor& Instance() noexcept;

    /// Throttled telemetry refresh (safe to call every frame; polls hardware at <= 1 Hz).
    void Poll() noexcept;

    /// Injects an external thermal tier (e.g. Android PowerManager thermal listener via JNI).
    void SetExternalThermalLevel(ThermalLevel level) noexcept;

    /// Maps Android ATHERMAL_STATUS_* integer codes (0..6) onto the 4-tier ladder.
    void SetExternalThermalStatus(int android_thermal_status) noexcept;

    /// Returns the effective current thermal tier (max of hardware poll and external feed).
    [[nodiscard]] ThermalLevel Level() const noexcept;

    /// Returns the last sampled AThermal_getThermalHeadroom(10s) value, or -1.0f if unavailable.
    [[nodiscard]] float Headroom() const noexcept {
        return last_headroom.load(std::memory_order_relaxed);
    }

    /// Returns the highest sampled sensor temperature in Celsius, or 0 if unavailable.
    [[nodiscard]] int MaxTempCelsius() const noexcept {
        return last_temp_c.load(std::memory_order_relaxed);
    }

    /// True when the system is at or above Light thermal pressure.
    [[nodiscard]] bool IsThermalThrottled() const noexcept {
        return Level() >= ThermalLevel::Light;
    }

    /// True when eco mode, eco frame pacing, or active thermal pressure recommends conserving power.
    [[nodiscard]] bool ShouldEcoThrottle() const noexcept;

private:
    ThermalGovernor();
    ~ThermalGovernor();

    ThermalGovernor(const ThermalGovernor&) = delete;
    ThermalGovernor& operator=(const ThermalGovernor&) = delete;

    void PollPlatform() noexcept;

    std::atomic<u32> polled_level{static_cast<u32>(ThermalLevel::Nominal)};
    std::atomic<u32> external_level{static_cast<u32>(ThermalLevel::Nominal)};
    std::atomic<float> last_headroom{-1.0f};
    std::atomic<int> last_temp_c{0};
    std::atomic<s64> next_poll_ns{0};
};

} // namespace Common
