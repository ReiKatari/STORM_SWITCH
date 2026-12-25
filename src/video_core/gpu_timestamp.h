// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>

#include "common/common_types.h"
#include "common/settings.h"
#include "common/settings_enums.h"

namespace Tegra {

/// How much faster Boost, Overclock, and Custom make Switch 2 GPU work look.
[[nodiscard]] inline u64 AmpereClockDivisor(Settings::GpuClock clock) noexcept {
    switch (clock) {
    case Settings::GpuClock::Boost:
        return 4;
    case Settings::GpuClock::Overclock:
        return 16;
    case Settings::GpuClock::Custom: {
        const u32 mhz =
            std::clamp<u32>(Settings::values.custom_gpu_clock_mhz.GetValue(), 153U, 1600U);
        return (std::max)(1U, (mhz * 4U) / 384U);
    }
    default:
        return 1;
    }
}

/// Switch 2 titles that keep pre-nanosecond timestamps (GPU ticks divided by the clock setting,
/// the non-ampere path below). Mario Kart World sizes its dynamic resolution from GPU timestamps:
/// with nanoseconds the emulator's GPU latency reads as a nearly full frame budget, the resolution
/// changes every few frames, and each change recreates and re-uploads its render targets.
[[nodiscard]] constexpr bool UsesLegacyAmpereTimestamps(u64 program_id) noexcept {
    constexpr u64 MarioKartWorldProgramId = 0x0400C3F00006E000ULL;
    constexpr u64 MarioKartWorldAltProgramId = 0x0400C3F00895E000ULL;
    return program_id == MarioKartWorldProgramId || program_id == MarioKartWorldAltProgramId;
}

/// The last present's CoreTiming time and the GPU clock latched with it, packed into one word so
/// both change together: a GPU Clocks change takes effect at the next present, never mid-frame.
struct AmpereAnchor {
    u64 bits{};

    [[nodiscard]] static constexpr AmpereAnchor At(u64 present_ns,
                                                   Settings::GpuClock clock) noexcept {
        return {(present_ns << 2) | static_cast<u64>(clock)};
    }
    [[nodiscard]] constexpr u64 PresentNs() const noexcept {
        return bits >> 2;
    }
    [[nodiscard]] constexpr Settings::GpuClock Clock() const noexcept {
        return static_cast<Settings::GpuClock>(bits & 3);
    }
};

/// Switch 2 titles read report timestamps as nanoseconds and calibrate them against CPU time, so
/// Boost and Overclock shrink only the time since the last present: GPU durations within a frame
/// look shorter, while a timestamp never runs ahead of the CPU clock and trails it by less than
/// the time since that present. Before the first present the clock is exact. Maxwell (and legacy
/// Ampere titles) scale GPU ticks by the current clock.
template <typename Timing>
[[nodiscard]] u64 ReadGpuTimestamp(const Timing& timing, bool ampere, Settings::GpuClock clock,
                                   AmpereAnchor anchor) {
    if (ampere) {
        const u64 now = static_cast<u64>(timing.GetGlobalTimeNs().count());
        const u64 present_ns = anchor.PresentNs();
        if (present_ns == 0 || now <= present_ns) {
            return now;
        }
        return present_ns + (now - present_ns) / AmpereClockDivisor(anchor.Clock());
    }
    const u64 ticks = timing.GetGPUTicks();
    switch (clock) {
    case Settings::GpuClock::Boost:
        return ticks / 256;
    case Settings::GpuClock::Overclock:
        return ticks / 512;
    case Settings::GpuClock::Custom: {
        const u32 mhz =
            std::clamp<u32>(Settings::values.custom_gpu_clock_mhz.GetValue(), 153U, 1600U);
        const u64 div = (std::max<u64>)(1ULL, (static_cast<u64>(mhz) * 256ULL) / 768ULL);
        return ticks / div;
    }
    default:
        return ticks;
    }
}

} // namespace Tegra
