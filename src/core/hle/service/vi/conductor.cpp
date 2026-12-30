// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2024 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <cstdlib>

#include "common/adpf.h"
#include "common/settings.h"
#include "common/thread.h"
#include "core/core.h"
#include "core/core_timing.h"
#include "core/hle/service/vi/conductor.h"
#include "core/hle/service/vi/container.h"
#include "core/hle/service/vi/display_list.h"
#include "core/hle/service/vi/vsync_manager.h"

constexpr s64 UNLOCKED_TARGET_DIVISOR = 4;

namespace Service::VI {

namespace {
std::atomic<f32> g_active_display_refresh_hz{60.f};
} // namespace

void Conductor::SetActiveRefreshRateHz(f32 refresh_rate_hz) {
    if (refresh_rate_hz >= 30.f && refresh_rate_hz <= 300.f) {
        g_active_display_refresh_hz.store(refresh_rate_hz, std::memory_order_relaxed);
    }
}

f32 Conductor::GetHostDisplayRefreshRateHz() {
    const f32 mode_hz = g_active_display_refresh_hz.load(std::memory_order_relaxed);
    return (mode_hz >= 30.f && mode_hz <= 300.f) ? mode_hz : 60.f;
}

f32 Conductor::GetActiveRefreshRateHz() {
    const auto pacing_mode = Settings::values.frame_pacing_mode.GetValue();
    const bool is_switch2 = Settings::IsCurrentProgramSwitch2();
    const bool unlock_60_120 = Settings::values.auto_60fps_unlock.GetValue();
    const bool speed_unlocked_or_boosted =
        !Settings::values.use_speed_limit.GetValue() || Settings::SpeedLimit() > 100;

    if (!is_switch2 && !unlock_60_120 && pacing_mode == Settings::FramePacingMode::Target_60 &&
        !speed_unlocked_or_boosted) {
        return 60.f;
    }

    if (is_switch2) {
        if (const char* text = Settings::GetDebugOverride("EDEN_NX2_VSYNC_HZ")) {
            const long long hz = std::strtoll(text, nullptr, 10);
            if (hz >= 30 && hz <= 300) {
                return static_cast<f32>(hz);
            }
        }

        const u32 cfg_hz = Settings::values.nx2_vsync_hz.GetValue();
        if (cfg_hz >= 30 && cfg_hz <= 300) {
            return static_cast<f32>(cfg_hz);
        }
    }

    switch (pacing_mode) {
    case Settings::FramePacingMode::Target_300:
        return 300.f;
    case Settings::FramePacingMode::Target_240:
        return 240.f;
    case Settings::FramePacingMode::Target_165:
        return 165.f;
    case Settings::FramePacingMode::Target_144:
        return 144.f;
    case Settings::FramePacingMode::Target_120:
        return 120.f;
    case Settings::FramePacingMode::Target_90:
        return 90.f;
    case Settings::FramePacingMode::Target_60:
        return 60.f;
    case Settings::FramePacingMode::Target_30:
        return (is_switch2 && !unlock_60_120) ? 30.f : 60.f;
    case Settings::FramePacingMode::Target_Custom:
        return static_cast<f32>(
            std::clamp<u16>(Settings::values.custom_fps_limit.GetValue(), 30U, 300U));
    case Settings::FramePacingMode::Target_Auto:
    default: {
        const f32 host_hz = GetHostDisplayRefreshRateHz();
        if (unlock_60_120) {
            // Raise Target_Auto VSync cadence to host display refresh rate (up to 120 Hz, 60 Hz floor)
            // for smooth 60/120 FPS unlocked presentation.
            return std::clamp(host_hz, 60.f, 120.f);
        }
        if (is_switch2) {
            return std::clamp(host_hz, 60.f, 120.f);
        }
        return 60.f;
    }
    }
}

Conductor::Conductor(Core::System& system, Container& container, DisplayList& displays)
    : m_system(system), m_container(container) {
    displays.ForEachDisplay([&](Display& display) {
        m_vsync_managers.insert({display.GetId(), VsyncManager{}});
    });

    const auto initial_frame_ns =
        std::chrono::nanoseconds{static_cast<s64>(1'000'000'000.f / GetActiveRefreshRateHz())};

    const auto compute_next_schedule = [this](std::chrono::nanoseconds ns_late) {
        const s64 next_ticks = this->GetNextTicks();
        // When Eco Frame Pacing is active under normal speed limiting, skip burst catch-up
        // wakeups after stalls by anchoring the next VSync a full period ahead of now.
        if (Settings::values.eco_frame_pacing.GetValue() &&
            Settings::values.use_speed_limit.GetValue() &&
            ns_late.count() > (next_ticks / 2)) {
            return std::chrono::nanoseconds(ns_late.count() + next_ticks);
        }
        return std::chrono::nanoseconds(next_ticks);
    };

    if (system.IsMulticore()) {
        m_event = Core::Timing::CreateEvent(
            "ScreenComposition",
            [this, compute_next_schedule](
                s64 time,
                std::chrono::nanoseconds ns_late) -> std::optional<std::chrono::nanoseconds> {
                m_signal.Set();
                return compute_next_schedule(ns_late);
            });

        system.CoreTiming().ScheduleLoopingEvent(initial_frame_ns, initial_frame_ns, m_event);
        m_thread = std::jthread([this](std::stop_token token) { this->VsyncThread(token); });
    } else {
        m_event = Core::Timing::CreateEvent(
            "ScreenComposition",
            [this, compute_next_schedule](
                s64 time,
                std::chrono::nanoseconds ns_late) -> std::optional<std::chrono::nanoseconds> {
                this->ProcessVsync();
                return compute_next_schedule(ns_late);
            });

        system.CoreTiming().ScheduleLoopingEvent(initial_frame_ns, initial_frame_ns, m_event);
    }
}

Conductor::~Conductor() {
    m_system.CoreTiming().UnscheduleEvent(m_event);

    if (m_system.IsMulticore()) {
        m_thread.request_stop();
        m_signal.Set();
    }
}

void Conductor::LinkVsyncEvent(u64 display_id, Event* event) {
    if (auto it = m_vsync_managers.find(display_id); it != m_vsync_managers.end()) {
        it->second.LinkVsyncEvent(event);
    }
}

void Conductor::UnlinkVsyncEvent(u64 display_id, Event* event) {
    if (auto it = m_vsync_managers.find(display_id); it != m_vsync_managers.end()) {
        it->second.UnlinkVsyncEvent(event);
    }
}

void Conductor::ProcessVsync() {
    Common::PollThreadPolicies();
    Common::ADPF::SetTargetWorkDuration(std::chrono::nanoseconds{this->GetFramePeriodNs()});

    for (auto& [display_id, manager] : m_vsync_managers) {
        m_container.ComposeOnDisplay(&m_swap_interval, &m_compose_speed_scale, display_id);
        manager.SignalVsync(m_system.Kernel());
    }
}

void Conductor::VsyncThread(std::stop_token token) {
    Common::SetCurrentThreadName("VSyncThread");
    Common::SetCurrentThreadPriority(Common::ThreadPriority::High);
    Common::SetCurrentThreadToPerformanceCores();

    while (!token.stop_requested()) {
        m_signal.Wait();

        if (m_system.IsShuttingDown()) {
            return;
        }

        this->ProcessVsync();
    }
}

s64 Conductor::GetNextTicks() const {
    const auto& settings = Settings::values;
    auto speed_scale = 1.f;
    if (settings.use_multi_core.GetValue()) {
        if (settings.use_speed_limit.GetValue()) {
            // Scales the speed based on speed_limit setting on MC. SC is handled by
            // SpeedLimiter::DoSpeedLimiting.
            const auto speed_limit = Settings::SpeedLimit();
            speed_scale = speed_limit > 0 ? (100.f / static_cast<f32>(speed_limit)) : 1.f;
        } else {
            // Run at unlocked framerate.
            speed_scale = 0.01f;
        }
    }

    // Adjust by speed limit determined during composition.
    if (m_compose_speed_scale > 0.05f) {
        const f32 effective_compose_scale =
            (settings.eco_frame_pacing.GetValue() && settings.use_speed_limit.GetValue() &&
             Settings::SpeedLimit() <= 100)
                ? std::min(m_compose_speed_scale, 1.0f)
                : m_compose_speed_scale;
        speed_scale /= effective_compose_scale;
    }

    if (m_system.GetNVDECActive() && settings.use_video_framerate.GetValue()) {
        // Run at intended presentation rate during video playback.
        speed_scale = 1.f;
    }

    const s32 safe_swap_interval =
        settings.auto_60fps_unlock.GetValue() ? 1 : std::clamp(m_swap_interval, 1, 4);
    const f32 effective_fps = GetActiveRefreshRateHz() / static_cast<f32>(safe_swap_interval);
    const s64 ticks = static_cast<s64>(speed_scale * (1000000000.f / effective_fps));

    // Hard-clamp tick interval: never allow VSync composition to exceed 33.3ms (minimum 30 FPS compositing).
    // When speed limit is unlocked, cap at ~300Hz (3.33ms) to eliminate timer wake-up spam while supporting 300 Hz VRR.
    const s64 min_ticks =
        (settings.use_multi_core.GetValue() && !settings.use_speed_limit.GetValue()) ? 3'333'333
                                                                                     : 1'000'000;
    return std::clamp<s64>(ticks, min_ticks, 33'333'333);
}

s64 Conductor::GetFramePeriodNs() const {
    const auto& settings = Settings::values;
    f32 speed_scale = 1.f;
    bool unlocked = false;
    if (settings.use_multi_core.GetValue()) {
        if (settings.use_speed_limit.GetValue()) {
            const auto speed_limit = Settings::SpeedLimit();
            speed_scale = speed_limit > 0 ? (100.f / static_cast<f32>(speed_limit)) : 1.f;
        } else {
            unlocked = true;
        }
    }
    if (m_compose_speed_scale > 0.05f) {
        const f32 effective_compose_scale =
            (settings.eco_frame_pacing.GetValue() && settings.use_speed_limit.GetValue() &&
             Settings::SpeedLimit() <= 100)
                ? std::min(m_compose_speed_scale, 1.0f)
                : m_compose_speed_scale;
        speed_scale /= effective_compose_scale;
    }

    const s32 safe_swap_interval =
        settings.auto_60fps_unlock.GetValue() ? 1 : std::clamp(m_swap_interval, 1, 4);
    const f32 effective_fps = GetActiveRefreshRateHz() / static_cast<f32>(safe_swap_interval);
    s64 period = static_cast<s64>(speed_scale * (1000000000.f / effective_fps));
    if (unlocked) {
        period /= UNLOCKED_TARGET_DIVISOR;
    }
    return std::clamp<s64>(period, 1'000'000, 33'333'333);
}

} // namespace Service::VI
