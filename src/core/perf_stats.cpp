// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2017 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <chrono>
#include <iterator>
#include <mutex>
#include <numeric>
#include <sstream>
#include <thread>
#include <fmt/chrono.h>
#include <fmt/ranges.h>
#include "common/fs/file.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/settings.h"
#include "core/perf_stats.h"
#include "core/dynamic_fps_ladder.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <time.h>
#endif

using namespace std::chrono_literals;
using DoubleSecs = std::chrono::duration<double, std::chrono::seconds::period>;
using std::chrono::duration_cast;
using std::chrono::microseconds;

// Purposefully ignore the first five frames, as there's a significant amount of overhead in
// booting that we shouldn't account for
constexpr std::size_t IgnoreFrames = 5;

namespace Core {

#ifdef _WIN32
namespace {
class ScopedWaitableTimer {
public:
    ScopedWaitableTimer() noexcept {
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
        handle = CreateWaitableTimerExW(nullptr, nullptr,
                                        CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!handle) {
            handle = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
        }
    }

    ~ScopedWaitableTimer() noexcept {
        if (handle) {
            CloseHandle(handle);
            handle = nullptr;
        }
    }

    ScopedWaitableTimer(const ScopedWaitableTimer&) = delete;
    ScopedWaitableTimer& operator=(const ScopedWaitableTimer&) = delete;

    [[nodiscard]] HANDLE Get() const noexcept {
        return handle;
    }

private:
    HANDLE handle = nullptr;
};
} // namespace
#endif

PerfStats::PerfStats(u64 title_id_) : title_id(title_id_) {}

PerfStats::~PerfStats() {
    if (!Settings::values.record_frame_times || title_id == 0) {
        return;
    }

    const std::time_t t = std::time(nullptr);
    std::ostringstream stream;
    std::copy(perf_history.begin() + IgnoreFrames, perf_history.begin() + current_index,
              std::ostream_iterator<double>(stream, "\n"));

    const auto path = Common::FS::GetEdenPath(Common::FS::EdenPath::LogDir);
    // %F Date format expanded is "%Y-%m-%d"
    const auto filename = fmt::format("{}_{:016X}.csv",
        [&] {
            std::ostringstream oss;
            oss << std::put_time(std::localtime(&t), "%F-%H-%M");
            return oss.str();
        }(),
        title_id);

    const auto filepath = path / filename;

    if (Common::FS::CreateParentDir(filepath)) {
        Common::FS::IOFile file(filepath, Common::FS::FileAccessMode::Write,
                                Common::FS::FileType::TextFile);
        void(file.WriteString(stream.str()));
    }
}

void PerfStats::BeginSystemFrame() {
    frame_begin_ns.store(Clock::now().time_since_epoch().count(), std::memory_order_relaxed);
}

void PerfStats::EndSystemFrame() {
    const auto frame_end = Clock::now();
    const s64 begin_ns = frame_begin_ns.load(std::memory_order_relaxed);
    const auto frame_begin_tp =
        begin_ns > 0 ? Clock::time_point{Clock::duration{begin_ns}} : frame_end;
    const auto frame_time = frame_end - frame_begin_tp;
    std::scoped_lock lock{object_mutex};
    if (current_index < perf_history.size()) {
        perf_history[current_index++] =
            std::chrono::duration<double, std::milli>(frame_time).count();
    }
    accumulated_frametime += frame_time;
    system_frames += 1;

    previous_frame_length = frame_end - previous_frame_end;
    previous_frame_end = frame_end;
}

void PerfStats::EndGameFrame() {
    game_frames.fetch_add(1, std::memory_order_relaxed);
}

double PerfStats::GetMeanFrametime() const {
    std::scoped_lock lock{object_mutex};

    if (current_index <= IgnoreFrames) {
        return 0;
    }

    const double sum = std::accumulate(perf_history.begin() + IgnoreFrames,
                                       perf_history.begin() + current_index, 0.0);
    return sum / static_cast<double>(current_index - IgnoreFrames);
}

PerfStatsResults PerfStats::GetAndResetStats(microseconds current_system_time_us) {
    std::scoped_lock lock{object_mutex};

    const auto now = Clock::now();
    // Walltime elapsed since stats were reset
    const auto interval = duration_cast<DoubleSecs>(now - reset_point).count();

    const auto system_us_per_second = (current_system_time_us - reset_point_system_us) / interval;
    const auto current_frames = static_cast<double>(game_frames.load(std::memory_order_relaxed));
    const auto current_fps = current_frames / interval;
    const PerfStatsResults results{
        .system_fps = static_cast<double>(system_frames) / interval,
        .average_game_fps = (current_fps + previous_fps) / 2.0,
        .frametime = duration_cast<DoubleSecs>(accumulated_frametime).count() /
                     static_cast<double>(system_frames),
        .emulation_speed = system_us_per_second.count() / 1'000'000.0,
    };

    // Reset counters
    reset_point = now;
    reset_point_system_us = current_system_time_us;
    accumulated_frametime = Clock::duration::zero();
    system_frames = 0;
    game_frames.store(0, std::memory_order_relaxed);
    previous_fps = current_fps;

    return results;
}

double PerfStats::GetLastFrameTimeScale() const {
    std::scoped_lock lock{object_mutex};

    constexpr double FRAME_LENGTH = 1.0 / 60;
    return duration_cast<DoubleSecs>(previous_frame_length).count() / FRAME_LENGTH;
}

void SpeedLimiter::DoSpeedLimiting(microseconds current_system_time_us) {
    const bool eco_thermal = Settings::values.eco_thermal_mode.GetValue();
    if (Settings::values.use_multi_core.GetValue() ||
        (!Settings::values.use_speed_limit.GetValue() && !eco_thermal)) {
        frame_pacer.Reset();
        return;
    }

    auto now = Clock::now();

    const u16 speed_limit = Settings::SpeedLimit();
    const double sleep_scale = (speed_limit > 0 ? speed_limit : 100) / 100.0;

    // Max lag caused by slow frames. Shouldn't be more than the length of a frame at the current
    // speed percent or it will clamp too much and prevent this from properly limiting to that
    // percent. High values means it'll take longer after a slow frame to recover and start
    // limiting
    auto frame_period_ns = duration_cast<std::chrono::nanoseconds>(
        std::chrono::duration<double, std::chrono::microseconds::period>(
            (current_system_time_us - previous_system_time_us) / sleep_scale));
    if (Settings::values.current_speed_mode.GetValue() != Settings::SpeedMode::Turbo) {
        const u64 ladder_ns = Core::DynamicFpsLadder::Instance().EffectivePeriodNs();
        if (ladder_ns > 0 && frame_period_ns.count() < static_cast<s64>(ladder_ns)) {
            frame_period_ns = std::chrono::nanoseconds(static_cast<s64>(ladder_ns));
        }
    }
    // Monotonic FramePacer: preserves phase on minor jitter, resets cadence on >=1 frame lag
    // so stutters never trigger fast-forward catch-up bursts.
    const auto pace_wait = frame_pacer.ComputeWait(now, frame_period_ns);
    speed_limiting_delta_err = duration_cast<microseconds>(pace_wait);

    if (speed_limiting_delta_err > microseconds::zero()) {
        const auto target_time = now + speed_limiting_delta_err;
#ifdef _WIN32
        thread_local ScopedWaitableTimer timer;
        HANDLE timer_handle = timer.Get();
        // G-03 / G-11: Sleep directly via RAII high-resolution waitable timer with no busy-spin tail.
        // FramePacer's monotonic deadline grid absorbs sub-millisecond jitter without drift.
        for (int attempt = 0; attempt < 2; ++attempt) {
            const auto remaining = target_time - Clock::now();
            if (remaining <= microseconds(200)) {
                break;
            }
            if (timer_handle) {
                LARGE_INTEGER due_time;
                due_time.QuadPart = -static_cast<LONGLONG>(
                    duration_cast<std::chrono::nanoseconds>(remaining).count() / 100);
                if (SetWaitableTimer(timer_handle, &due_time, 0, nullptr, nullptr, FALSE)) {
                    WaitForSingleObject(timer_handle, INFINITE);
                } else {
                    std::this_thread::sleep_for(remaining);
                }
            } else {
                std::this_thread::sleep_for(remaining);
            }
        }
#else
        const auto sleep_dur = speed_limiting_delta_err;
        // G-03: Sleep directly via OS monotonic timer without a busy-spin tail.
        if (sleep_dur > microseconds(200)) {
#if defined(__APPLE__)
            struct timespec req;
            req.tv_sec = static_cast<time_t>(duration_cast<std::chrono::seconds>(sleep_dur).count());
            req.tv_nsec = static_cast<long>((duration_cast<std::chrono::nanoseconds>(sleep_dur) % 1s).count());
            nanosleep(&req, nullptr);
#else
            struct timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            const auto nsecs = ts.tv_nsec + duration_cast<std::chrono::nanoseconds>(sleep_dur).count();
            ts.tv_sec += static_cast<time_t>(nsecs / 1000000000LL);
            ts.tv_nsec = static_cast<long>(nsecs % 1000000000LL);
            while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr) == EINTR) {
            }
#endif
        }
#endif
        auto now_after_sleep = Clock::now();
        speed_limiting_delta_err -= duration_cast<microseconds>(now_after_sleep - now);
        now = now_after_sleep;
    }

    previous_system_time_us = current_system_time_us;
    previous_walltime = now;
}

} // namespace Core
