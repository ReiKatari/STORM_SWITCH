// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>
#include <queue>

#include "common/polyfill_thread.h"
#include "common/thread.h"
#include "common/unique_function.h"

namespace Common {

/// Unified host CPU thread budget shared across shader, texture, and video worker pools
/// (D-10 / F-11 / G-04). Reserves logical threads for emulated CPU cores, GPU, audio,
/// and the OS compositor so auxiliary pools never oversubscribe the host CPU.
struct ThreadBudget {
    static constexpr size_t RESERVED_EMULATION_THREADS = 4;

    [[nodiscard]] static size_t HardwareThreads(size_t hw_threads = 0) noexcept {
        return hw_threads > 0
                   ? hw_threads
                   : static_cast<size_t>((std::max)(std::thread::hardware_concurrency(), 1U));
    }

    [[nodiscard]] static size_t BackgroundHeadroom(size_t hw_threads = 0) noexcept {
        const size_t hw = HardwareThreads(hw_threads);
        return hw > RESERVED_EMULATION_THREADS ? (hw - RESERVED_EMULATION_THREADS) : size_t{2};
    }

    /// Unified texture decode + ASTC/BCN transcode + speculative work pool (2..4 desktop, 2..3 Android).
    [[nodiscard]] static size_t TextureWorkers(size_t hw_threads = 0) noexcept {
        const size_t hw = HardwareThreads(hw_threads);
#ifdef __ANDROID__
        return (std::clamp<size_t>)(hw / 4ULL, size_t{2}, size_t{3});
#else
        return (std::clamp<size_t>)(hw / 4ULL, size_t{2}, size_t{4});
#endif
    }

    /// Software FFmpeg / AV1 (libdav1d) video decoder thread count.
    [[nodiscard]] static int VideoDecodeThreads(bool is_av1 = false,
                                                size_t hw_threads = 0) noexcept {
        const size_t headroom = BackgroundHeadroom(hw_threads);
#ifdef __ANDROID__
        const size_t cap = is_av1 ? size_t{3} : size_t{2};
#else
        const size_t cap = is_av1 ? size_t{4} : size_t{3};
#endif
        const size_t min_threads = is_av1 ? size_t{2} : size_t{1};
        return static_cast<int>((std::clamp<size_t>)(headroom / 2ULL, min_threads, cap));
    }

    /// OpenGL / steady-state shader builder pool (replaces oversubscribing hw - 1).
    [[nodiscard]] static size_t ShaderBuilderWorkers(size_t hw_threads = 0) noexcept {
        const size_t headroom = BackgroundHeadroom(hw_threads);
#ifdef __ANDROID__
        return (std::clamp<size_t>)(headroom, size_t{2}, size_t{4});
#else
        return (std::clamp<size_t>)(headroom, size_t{2}, size_t{8});
#endif
    }
};

template <class StateType = void>
class StatefulThreadWorker {
    static constexpr bool with_state = !std::is_same_v<StateType, void>;

    struct DummyCallable {
        int operator()() const noexcept {
            return 0;
        }
    };

    using Task =
        std::conditional_t<with_state, UniqueFunction<void, StateType*>, UniqueFunction<void>>;
    using StateMaker = std::conditional_t<with_state, std::function<StateType()>, DummyCallable>;

public:
    enum class Priority {
        Critical,
        High,
        Preload,
        Low,
        Background,
    };

    explicit StatefulThreadWorker(size_t num_workers, std::string name, StateMaker func = {},
                                  ThreadPlacement placement = ThreadPlacement::Default)
        : workers_queued{num_workers}, max_active_workers{(std::max<size_t>)(1, num_workers)},
          thread_name{std::move(name)} {
        const auto lambda = [this, func, placement](std::stop_token stop_token) {
            Common::SetCurrentThreadName(thread_name.c_str());
            ThreadPriority current_priority = ThreadPriority::Normal;
            if (placement != ThreadPlacement::Default) {
                Common::SetCurrentThreadPriority(ThreadPriority::Low);
                current_priority = ThreadPriority::Low;
            }
            switch (placement) {
            case ThreadPlacement::Efficiency:
                Common::SetCurrentThreadToEfficiencyCores();
                break;
            case ThreadPlacement::Background:
                Common::SetCurrentThreadToBackgroundWork();
                break;
            default:
                Common::SetCurrentThreadToAllCores();
                break;
            }
            {
                [[maybe_unused]] std::conditional_t<with_state, StateType, int> state{func()};
                while (!stop_token.stop_requested()) {
                    Task task;
                    Priority task_priority = Priority::Low;
                    {
                        std::unique_lock lock{queue_mutex};
                        if (AllQueuesEmptyLocked()) {
                            wait_condition.notify_all();
                        }
                        condition.wait(lock, stop_token, [this] {
                            return !AllQueuesEmptyLocked() &&
                                   active_workers < max_active_workers.load(std::memory_order_acquire);
                        });
                        if (stop_token.stop_requested()) {
                            break;
                        }
                        if (!PopTaskLocked(Priority::Background, task, task_priority)) {
                            continue;
                        }
                        ++active_workers;
                    }
                    try {
                        const ThreadPriority desired_priority =
                            task_priority == Priority::Background
                                ? ThreadPriority::Low
                                : (task_priority != Priority::Low
                                       ? ThreadPriority::Normal
                                       : (placement != ThreadPlacement::Default
                                              ? ThreadPriority::Low
                                              : ThreadPriority::Normal));
                        if (desired_priority != current_priority) {
                            Common::SetCurrentThreadPriority(desired_priority);
                            current_priority = desired_priority;
                        }
                        if constexpr (with_state) {
                            task(&state);
                        } else {
                            task();
                        }
                    } catch (...) {
                        {
                            std::scoped_lock lock{queue_mutex};
                            if (active_workers > 0) {
                                --active_workers;
                            }
                        }
                        condition.notify_one();
                        throw;
                    }
                    {
                        std::scoped_lock lock{queue_mutex};
                        if (active_workers > 0) {
                            --active_workers;
                        }
                        ++work_done;
                        if (work_done.load(std::memory_order_relaxed) >=
                            work_scheduled.load(std::memory_order_relaxed)) {
                            wait_condition.notify_all();
                        }
                    }
                    condition.notify_one();
                }
            }
            ++workers_stopped;
            wait_condition.notify_all();
        };
        threads.reserve(num_workers);
        for (size_t i = 0; i < num_workers; ++i) {
            threads.emplace_back(lambda);
        }
    }

    StatefulThreadWorker& operator=(const StatefulThreadWorker&) = delete;
    StatefulThreadWorker(const StatefulThreadWorker&) = delete;

    StatefulThreadWorker& operator=(StatefulThreadWorker&&) = delete;
    StatefulThreadWorker(StatefulThreadWorker&&) = delete;

    void QueueWork(Task work, Priority priority = Priority::Low) {
        {
            std::unique_lock lock{queue_mutex};
            switch (priority) {
            case Priority::Critical:
                critical_requests.emplace(std::move(work));
                break;
            case Priority::High:
                high_requests.emplace(std::move(work));
                break;
            case Priority::Preload:
                preload_requests.emplace(std::move(work));
                break;
            case Priority::Background:
                background_requests.emplace(std::move(work));
                break;
            case Priority::Low:
            default:
                low_requests.emplace(std::move(work));
                break;
            }
            ++work_scheduled;
        }
        condition.notify_one();
    }

    void SetMaxActiveWorkers(size_t count) {
        {
            std::scoped_lock lock{queue_mutex};
            max_active_workers.store(
                (std::clamp<size_t>)(count, 1, (std::max<size_t>)(1, threads.size())),
                std::memory_order_release);
        }
        condition.notify_all();
    }

    size_t MaxActiveWorkers() const {
        return max_active_workers.load(std::memory_order_acquire);
    }

    size_t TotalWorkers() const noexcept {
        return threads.size();
    }

    size_t PendingCount() const noexcept {
        const size_t scheduled = work_scheduled.load(std::memory_order_acquire);
        const size_t done = work_done.load(std::memory_order_acquire);
        return scheduled > done ? (scheduled - done) : 0;
    }

    /// Runs at most one pending task with priority <= min_priority on the calling thread.
    /// Enables deadlock-free work-stealing for nested leaf subtasks (e.g. ASTC/BCN row stripes)
    /// without recursing into lower-priority outer jobs.
    bool RunOneTask(Priority min_priority = Priority::Background)
        requires(!with_state)
    {
        Task task;
        [[maybe_unused]] Priority task_priority = Priority::Low;
        {
            std::scoped_lock lock{queue_mutex};
            if (!PopTaskLocked(min_priority, task, task_priority)) {
                return false;
            }
        }
        const auto finish_task = [this] {
            std::scoped_lock lock{queue_mutex};
            ++work_done;
            if (work_done.load(std::memory_order_relaxed) >=
                work_scheduled.load(std::memory_order_relaxed)) {
                wait_condition.notify_all();
            }
        };
        try {
            task();
        } catch (...) {
            finish_task();
            throw;
        }
        finish_task();
        return true;
    }

    void WaitForRequests(std::stop_token stop_token = {}) {
        std::stop_callback callback(stop_token, [this] {
            for (auto& thread : threads) {
                thread.request_stop();
            }
        });
        std::unique_lock lock{queue_mutex};
        wait_condition.wait(lock, [this] {
            return workers_stopped >= workers_queued || work_done >= work_scheduled;
        });
    }

private:
    [[nodiscard]] bool PopTaskLocked(Priority min_priority, Task& out_task,
                                     Priority& out_priority) {
        if (!critical_requests.empty()) {
            out_task = std::move(critical_requests.front());
            critical_requests.pop();
            out_priority = Priority::Critical;
            return true;
        }
        if (min_priority >= Priority::High && !high_requests.empty()) {
            out_task = std::move(high_requests.front());
            high_requests.pop();
            out_priority = Priority::High;
            return true;
        }
        if (min_priority >= Priority::Preload && !preload_requests.empty()) {
            out_task = std::move(preload_requests.front());
            preload_requests.pop();
            out_priority = Priority::Preload;
            return true;
        }
        if (min_priority >= Priority::Low && !low_requests.empty()) {
            out_task = std::move(low_requests.front());
            low_requests.pop();
            out_priority = Priority::Low;
            return true;
        }
        if (min_priority >= Priority::Background && !background_requests.empty()) {
            out_task = std::move(background_requests.front());
            background_requests.pop();
            out_priority = Priority::Background;
            return true;
        }
        return false;
    }

    [[nodiscard]] bool AllQueuesEmptyLocked() const noexcept {
        return critical_requests.empty() && high_requests.empty() && preload_requests.empty() &&
               low_requests.empty() && background_requests.empty();
    }

    std::queue<Task> critical_requests;
    std::queue<Task> high_requests;
    std::queue<Task> preload_requests;
    std::queue<Task> low_requests;
    std::queue<Task> background_requests;
    std::mutex queue_mutex;
    std::condition_variable_any condition;
    std::condition_variable wait_condition;
    std::atomic<size_t> work_scheduled{};
    std::atomic<size_t> work_done{};
    std::atomic<size_t> workers_stopped{};
    std::atomic<size_t> workers_queued{};
    std::atomic<size_t> max_active_workers{1};
    size_t active_workers{0};
    std::string thread_name;
    std::vector<std::jthread> threads;
};

using ThreadWorker = StatefulThreadWorker<>;

} // namespace Common
