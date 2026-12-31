// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstddef>
#include <cstring>
#include <algorithm>
#include <limits>
#include <span>
#include <type_traits>
#include <vector>

namespace Common {

/// Lock-free single-producer single-consumer bulk ring buffer preserving the legacy
/// Common::RingBuffer API while eliminating mutex contention on audio streams.
template <typename T, std::size_t capacity>
    requires std::is_trivial_v<T>
class RingBuffer {
    static constexpr std::size_t slot_size = sizeof(T);
    static constexpr std::size_t mask = capacity - 1;
    static_assert(capacity < (std::numeric_limits<std::size_t>::max)() / 2);
    static_assert((capacity & (capacity - 1)) == 0, "capacity must be a power of two");
    static_assert(std::atomic_size_t::is_always_lock_free);

public:
    std::size_t Push(const void* new_slots, std::size_t slot_count) noexcept {
        const std::size_t write_idx = write_index.load(std::memory_order_relaxed);
        const std::size_t read_idx = read_index.load(std::memory_order_acquire);
        const std::size_t slots_free = capacity - (write_idx - read_idx);
        const std::size_t push_count = (std::min)(slot_count, slots_free);
        if (push_count == 0) {
            return 0;
        }
        const std::size_t pos = write_idx & mask;
        const std::size_t first_copy = (std::min)(capacity - pos, push_count);
        const std::size_t second_copy = push_count - first_copy;

        const char* in = static_cast<const char*>(new_slots);
        std::memcpy(m_data.data() + pos, in, first_copy * slot_size);
        if (second_copy > 0) {
            std::memcpy(m_data.data(), in + first_copy * slot_size, second_copy * slot_size);
        }
        write_index.store(write_idx + push_count, std::memory_order_release);
        return push_count;
    }

    std::size_t Push(std::span<const T> input) noexcept {
        return Push(input.data(), input.size());
    }

    std::size_t Pop(void* output, std::size_t max_slots = ~std::size_t(0)) noexcept {
        const std::size_t read_idx = read_index.load(std::memory_order_relaxed);
        const std::size_t write_idx = write_index.load(std::memory_order_acquire);
        const std::size_t slots_filled = write_idx - read_idx;
        const std::size_t pop_count = (std::min)(slots_filled, max_slots);
        if (pop_count == 0) {
            return 0;
        }
        const std::size_t pos = read_idx & mask;
        const std::size_t first_copy = (std::min)(capacity - pos, pop_count);
        const std::size_t second_copy = pop_count - first_copy;

        char* out = static_cast<char*>(output);
        std::memcpy(out, m_data.data() + pos, first_copy * slot_size);
        if (second_copy > 0) {
            std::memcpy(out + first_copy * slot_size, m_data.data(), second_copy * slot_size);
        }
        read_index.store(read_idx + pop_count, std::memory_order_release);
        return pop_count;
    }

    std::vector<T> Pop(std::size_t max_slots = ~std::size_t(0)) {
        std::vector<T> out((std::min)(max_slots, capacity));
        const std::size_t count = Pop(out.data(), out.size());
        out.resize(count);
        return out;
    }

    [[nodiscard]] inline std::size_t Size() const noexcept {
        const std::size_t write_idx = write_index.load(std::memory_order_acquire);
        const std::size_t read_idx = read_index.load(std::memory_order_acquire);
        return write_idx - read_idx;
    }

    [[nodiscard]] consteval std::size_t Capacity() const noexcept {
        return capacity;
    }

private:
    std::array<T, capacity> m_data{};
    alignas(64) std::atomic<std::size_t> read_index{0};
    alignas(64) std::atomic<std::size_t> write_index{0};
};

} // namespace Common
