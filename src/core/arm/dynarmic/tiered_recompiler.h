// SPDX-FileCopyrightText: Copyright 2026 STORM EDEN Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#include "common/common_types.h"

namespace Core::Arm {

constexpr u32 TIER2_RECOMPILATION_THRESHOLD = 256;
constexpr u32 TIER2_RECOMPILATION_THRESHOLD_LOW_RAM = 512;
constexpr size_t TIER2_MAX_BLOCK_MAP_ENTRIES = 32768;
constexpr size_t TIER2_MAX_PENDING_QUEUE = 2048;

struct BasicBlockProfile {
    u64 guest_vaddr{0};
    size_t code_size{0};
    u64 generation{0};
    u32 execution_count{0};
    u32 tier_level{1};
    void* compiled_func_ptr{nullptr};
};

class TieredRecompiler {
public:
    explicit TieredRecompiler();
    ~TieredRecompiler();

    void Initialize();
    void Shutdown();

    /// Track execution of a JIT basic block. Returns updated func pointer if Tier-2 is ready
    void* ReportExecution(u64 guest_vaddr, size_t code_size, void* current_ptr);

    /// Register a custom Tier-2 recompiler callback
    void SetTier2RecompileCallback(const std::function<void*(u64 vaddr, size_t size)>& callback);

    /// Invalidate cached Tier-1/Tier-2 profiling entries overlapping [start_vaddr, start_vaddr + size)
    void InvalidateRange(u64 start_vaddr, size_t size);

    [[nodiscard]] size_t GetHotBlockCount() const;
    [[nodiscard]] size_t GetTier2OptimizedBlockCount() const;

private:
    void BackgroundCompilationLoop();

    mutable std::mutex mutex;
    std::condition_variable cv;
    std::atomic<bool> is_running{false};
    u32 m_promotion_threshold{TIER2_RECOMPILATION_THRESHOLD};
    std::atomic<u64> m_invalidate_epoch{1};
    std::atomic<u64> m_next_generation{1};

    std::unordered_map<u64, BasicBlockProfile> block_map;
    std::deque<std::pair<u64, u64>> pending_recompile_queue;
    std::function<void*(u64, size_t)> tier2_callback;
    std::thread background_thread;

    std::atomic<size_t> tier2_optimized_count{0};

    struct FastTierEntry {
        std::atomic<u64> vaddr{0};
        std::atomic<u64> generation{0};
        std::atomic<void*> ptr{nullptr};
        std::atomic<u32> count{0};
        // 0 = empty, 1 = Tier 1 live, 2 = pending compilation, 3 = Tier 2 optimized, 4 = initializing
        std::atomic<u32> tier{0};
        std::atomic<size_t> code_size{0};
    };
    static constexpr size_t FAST_TIER_CACHE_SIZE = 16384;
    std::array<FastTierEntry, FAST_TIER_CACHE_SIZE> fast_tier_cache{};
};

} // namespace Core::Arm
