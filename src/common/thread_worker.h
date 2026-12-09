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
        High,
        Low,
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
                    bool is_high_priority = false;
                    {
                        std::unique_lock lock{queue_mutex};
                        if (high_requests.empty() && low_requests.empty()) {
                            wait_condition.notify_all();
                        }
                        condition.wait(lock, stop_token, [this] {
                            return (!high_requests.empty() || !low_requests.empty()) &&
                                   active_workers < max_active_workers.load(std::memory_order_acquire);
                        });
                        if (stop_token.stop_requested()) {
                            break;
                        }
                        if (!high_requests.empty()) {
                            task = std::move(high_requests.front());
                            high_requests.pop();
                            is_high_priority = true;
                        } else {
                            task = std::move(low_requests.front());
                            low_requests.pop();
                        }
                        ++active_workers;
                    }
                    try {
                        const ThreadPriority desired_priority =
                            is_high_priority
                                ? ThreadPriority::Normal
                                : (placement != ThreadPlacement::Default ? ThreadPriority::Low
                                                                         : current_priority);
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
            if (priority == Priority::High) {
                high_requests.emplace(std::move(work));
            } else {
                low_requests.emplace(std::move(work));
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
    std::queue<Task> high_requests;
    std::queue<Task> low_requests;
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
