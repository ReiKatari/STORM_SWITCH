// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <new>

#include "common/polyfill_thread.h"

namespace Common {

namespace detail {
constexpr size_t DefaultCapacity = 0x1000;
} // namespace detail

template <typename T, size_t Capacity = detail::DefaultCapacity>
class SPSCQueue {
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two.");

public:
    template <typename... Args>
    bool TryEmplace(Args&&... args) noexcept {
        return Emplace<PushMode::Try>(std::forward<Args>(args)...);
    }

    template <typename... Args>
    void EmplaceWait(Args&&... args) noexcept {
        Emplace<PushMode::Wait>(std::forward<Args>(args)...);
    }

    bool TryPop(T& t) noexcept {
        return Pop<PopMode::Try>(t);
    }

    template <typename Rep, typename Period>
    bool TryPopWait(T& t, const std::chrono::duration<Rep, Period>& timeout,
                    std::stop_token stop_token = {}) noexcept {
        const std::size_t read_index = consumer.index.load(std::memory_order::relaxed);
        if (read_index == producer.index.load(std::memory_order::acquire)) {
            std::unique_lock lock{consumer.cv_mutex};
            consumer.waiters.fetch_add(1U, std::memory_order::seq_cst);
            struct WaiterGuard {
                std::atomic<unsigned>& w;
                ~WaiterGuard() noexcept { w.fetch_sub(1U, std::memory_order::release); }
            } guard{consumer.waiters};
            const bool ready = consumer.cv.wait_for(
                lock, stop_token, timeout, [this, read_index] {
                    return read_index != producer.index.load(std::memory_order::seq_cst);
                });
            if (!ready) {
                return false;
            }
        }
        const std::size_t pos = read_index % Capacity;
        t = std::move(m_data[pos]);
        consumer.index.store(read_index + 1, std::memory_order::seq_cst);
        if (producer.waiters.load(std::memory_order::seq_cst) > 0U) {
            std::scoped_lock lock{producer.cv_mutex};
            producer.cv.notify_one();
        }
        return true;
    }

    void PopWait(T& t) noexcept {
        Pop<PopMode::Wait>(t);
    }

    void PopWait(T& t, const std::stop_token stop_token) noexcept {
        Pop<PopMode::WaitWithStopToken>(t, stop_token);
    }

    T PopWait() noexcept {
        T t{};
        Pop<PopMode::Wait>(t);
        return t;
    }

    T PopWait(const std::stop_token stop_token) noexcept {
        T t{};
        Pop<PopMode::WaitWithStopToken>(t, stop_token);
        return t;
    }

private:
    enum class PushMode {
        Try,
        Wait,
        Count,
    };

    enum class PopMode {
        Try,
        Wait,
        WaitWithStopToken,
        Count,
    };

    template <PushMode Mode, typename... Args>
    bool Emplace(Args&&... args) noexcept {
        const std::size_t write_index = producer.index.load(std::memory_order::relaxed);
        if constexpr (Mode == PushMode::Try) {
            // Check if we have free slots to write to.
            if ((write_index - consumer.index.load(std::memory_order::acquire)) == Capacity) {
                return false;
            }
        } else if constexpr (Mode == PushMode::Wait) {
            std::unique_lock lock{producer.cv_mutex};
            producer.waiters.fetch_add(1U, std::memory_order::seq_cst);
            struct WaiterGuard {
                std::atomic<unsigned>& w;
                ~WaiterGuard() noexcept { w.fetch_sub(1U, std::memory_order::release); }
            } guard{producer.waiters};
            producer.cv.wait(lock, [this, write_index] {
                return (write_index - consumer.index.load(std::memory_order::seq_cst)) < Capacity;
            });
        } else {
            static_assert(Mode < PushMode::Count, "Invalid PushMode.");
        }
        const std::size_t pos = write_index % Capacity;
        std::construct_at(std::addressof(m_data[pos]), std::forward<Args>(args)...);
        producer.index.store(write_index + 1, std::memory_order::seq_cst);
        if (consumer.waiters.load(std::memory_order::seq_cst) > 0U) {
            std::scoped_lock lock{consumer.cv_mutex};
            consumer.cv.notify_one();
        }
        return true;
    }

    template <PopMode Mode>
    bool Pop(T& t, [[maybe_unused]] std::stop_token stop_token = {}) noexcept {
        const std::size_t read_index = consumer.index.load(std::memory_order::relaxed);
        if constexpr (Mode == PopMode::Try) {
            // Check if the queue is empty.
            if (read_index == producer.index.load(std::memory_order::acquire)) {
                return false;
            }
        } else if constexpr (Mode == PopMode::Wait) {
            std::unique_lock lock{consumer.cv_mutex};
            consumer.waiters.fetch_add(1U, std::memory_order::seq_cst);
            struct WaiterGuard {
                std::atomic<unsigned>& w;
                ~WaiterGuard() noexcept { w.fetch_sub(1U, std::memory_order::release); }
            } guard{consumer.waiters};
            consumer.cv.wait(lock, [this, read_index] {
                return read_index != producer.index.load(std::memory_order::seq_cst);
            });
        } else if constexpr (Mode == PopMode::WaitWithStopToken) {
            std::unique_lock lock{consumer.cv_mutex};
            consumer.waiters.fetch_add(1U, std::memory_order::seq_cst);
            struct WaiterGuard {
                std::atomic<unsigned>& w;
                ~WaiterGuard() noexcept { w.fetch_sub(1U, std::memory_order::release); }
            } guard{consumer.waiters};
            consumer.cv.wait(lock, stop_token, [this, read_index] {
                return read_index != producer.index.load(std::memory_order::seq_cst);
            });
            if (stop_token.stop_requested()) {
                return false;
            }
        } else {
            static_assert(Mode < PopMode::Count, "Invalid PopMode.");
        }
        const std::size_t pos = read_index % Capacity;
        t = std::move(m_data[pos]);
        consumer.index.store(read_index + 1, std::memory_order::seq_cst);
        if (producer.waiters.load(std::memory_order::seq_cst) > 0U) {
            std::scoped_lock lock{producer.cv_mutex};
            producer.cv.notify_one();
        }
        return true;
    }

    std::array<T, Capacity> m_data;
    alignas(64) struct {
        std::atomic_size_t index{0};
        std::atomic<unsigned> waiters{0};
        std::condition_variable_any cv;
        std::mutex cv_mutex;
    } producer;
    alignas(64) struct {
        std::atomic_size_t index{0};
        std::atomic<unsigned> waiters{0};
        std::condition_variable_any cv;
        std::mutex cv_mutex;
    } consumer;
};

template <typename T, size_t Capacity = detail::DefaultCapacity>
class MPSCQueue {
public:
    template <typename... Args>
    bool TryEmplace(Args&&... args) {
        std::scoped_lock lock{write_mutex};
        return spsc_queue.TryEmplace(std::forward<Args>(args)...);
    }

    template <typename... Args>
    void EmplaceWait(Args&&... args) {
        std::scoped_lock lock{write_mutex};
        spsc_queue.EmplaceWait(std::forward<Args>(args)...);
    }

    bool TryPop(T& t) {
        return spsc_queue.TryPop(t);
    }

    template <typename Rep, typename Period>
    bool TryPopWait(T& t, const std::chrono::duration<Rep, Period>& timeout,
                    std::stop_token stop_token = {}) {
        return spsc_queue.TryPopWait(t, timeout, stop_token);
    }

    void PopWait(T& t) {
        spsc_queue.PopWait(t);
    }

    void PopWait(T& t, std::stop_token stop_token) {
        spsc_queue.PopWait(t, stop_token);
    }

    T PopWait() {
        return spsc_queue.PopWait();
    }

    T PopWait(std::stop_token stop_token) {
        return spsc_queue.PopWait(stop_token);
    }

private:
    SPSCQueue<T, Capacity> spsc_queue;
    std::mutex write_mutex;
};

template <typename T, size_t Capacity = detail::DefaultCapacity>
class MPMCQueue {
public:
    template <typename... Args>
    bool TryEmplace(Args&&... args) {
        std::scoped_lock lock{write_mutex};
        return spsc_queue.TryEmplace(std::forward<Args>(args)...);
    }

    template <typename... Args>
    void EmplaceWait(Args&&... args) {
        std::scoped_lock lock{write_mutex};
        spsc_queue.EmplaceWait(std::forward<Args>(args)...);
    }

    bool TryPop(T& t) {
        std::scoped_lock lock{read_mutex};
        return spsc_queue.TryPop(t);
    }

    void PopWait(T& t) {
        std::scoped_lock lock{read_mutex};
        spsc_queue.PopWait(t);
    }

    void PopWait(T& t, std::stop_token stop_token) {
        std::scoped_lock lock{read_mutex};
        spsc_queue.PopWait(t, stop_token);
    }

    T PopWait() {
        std::scoped_lock lock{read_mutex};
        return spsc_queue.PopWait();
    }

    T PopWait(std::stop_token stop_token) {
        std::scoped_lock lock{read_mutex};
        return spsc_queue.PopWait(stop_token);
    }

private:
    SPSCQueue<T, Capacity> spsc_queue;
    alignas(64) std::mutex write_mutex;
    alignas(64) std::mutex read_mutex;
};

} // namespace Common
