// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <utility>

namespace Common {

/// Wait-free bounded single-producer single-consumer ring buffer with cache-line separation
/// and cached peer indices to avoid cross-core cache bouncing under Audio/HID/Vulkan load.
template <typename T, std::size_t Capacity>
class LockFreeSpscRing {
    static_assert(Capacity >= 2, "Capacity must be at least 2");
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");
    static constexpr std::size_t MASK = Capacity - 1;

public:
    LockFreeSpscRing() = default;
    LockFreeSpscRing(const LockFreeSpscRing&) = delete;
    LockFreeSpscRing& operator=(const LockFreeSpscRing&) = delete;

    [[nodiscard]] bool TryPush(T&& value) noexcept(std::is_nothrow_move_assignable_v<T>) {
        const std::size_t head = producer.head.load(std::memory_order_relaxed);
        if (head - producer.cached_tail >= Capacity) {
            producer.cached_tail = consumer.tail.load(std::memory_order_acquire);
            if (head - producer.cached_tail >= Capacity) {
                return false;
            }
        }
        slots[head & MASK] = std::move(value);
        producer.head.store(head + 1, std::memory_order_release);
        return true;
    }

    [[nodiscard]] bool TryPush(const T& value) noexcept(std::is_nothrow_copy_assignable_v<T>) {
        const std::size_t head = producer.head.load(std::memory_order_relaxed);
        if (head - producer.cached_tail >= Capacity) {
            producer.cached_tail = consumer.tail.load(std::memory_order_acquire);
            if (head - producer.cached_tail >= Capacity) {
                return false;
            }
        }
        slots[head & MASK] = value;
        producer.head.store(head + 1, std::memory_order_release);
        return true;
    }

    [[nodiscard]] bool TryPop(T& out) noexcept(std::is_nothrow_move_assignable_v<T>) {
        const std::size_t tail = consumer.tail.load(std::memory_order_relaxed);
        if (consumer.cached_head == tail) {
            consumer.cached_head = producer.head.load(std::memory_order_acquire);
            if (consumer.cached_head == tail) {
                return false;
            }
        }
        out = std::move(slots[tail & MASK]);
        consumer.tail.store(tail + 1, std::memory_order_release);
        return true;
    }

    [[nodiscard]] std::size_t SizeApprox() const noexcept {
        const std::size_t head = producer.head.load(std::memory_order_acquire);
        const std::size_t tail = consumer.tail.load(std::memory_order_acquire);
        return head - tail;
    }

    [[nodiscard]] bool Empty() const noexcept {
        return SizeApprox() == 0;
    }

    void Clear() noexcept {
        T tmp{};
        while (TryPop(tmp)) {
        }
    }

    [[nodiscard]] static constexpr std::size_t MaxCapacity() noexcept {
        return Capacity;
    }

private:
    std::array<T, Capacity> slots{};
    alignas(64) struct {
        std::atomic<std::size_t> head{0};
        std::size_t cached_tail{0};
    } producer{};
    alignas(64) struct {
        std::atomic<std::size_t> tail{0};
        std::size_t cached_head{0};
    } consumer{};
};

} // namespace Common
