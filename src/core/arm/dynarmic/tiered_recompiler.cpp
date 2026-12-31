// SPDX-FileCopyrightText: Copyright 2026 STORM EDEN Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common/logging.h"
#include "common/memory_detect.h"
#include "common/thread.h"
#include "core/arm/dynarmic/tiered_recompiler.h"

namespace Core::Arm {

namespace {
[[nodiscard]] u32 GetAdaptivePromotionThreshold() noexcept {
    const u64 host_ram = Common::GetMemInfo().TotalPhysicalMemory;
    return (host_ram > 0 && host_ram <= (6656ULL * 1024ULL * 1024ULL))
               ? TIER2_RECOMPILATION_THRESHOLD_LOW_RAM
               : TIER2_RECOMPILATION_THRESHOLD;
}
} // namespace

TieredRecompiler::TieredRecompiler() = default;

TieredRecompiler::~TieredRecompiler() {
    Shutdown();
}

void TieredRecompiler::Initialize() {
    std::unique_lock lock(mutex);
    m_promotion_threshold = GetAdaptivePromotionThreshold();
    is_running = true;
    block_map.clear();
    pending_recompile_queue.clear();
    tier2_optimized_count = 0;
    for (auto& entry : fast_tier_cache) {
        entry.vaddr.store(0, std::memory_order_relaxed);
        entry.generation.store(0, std::memory_order_relaxed);
        entry.ptr.store(nullptr, std::memory_order_relaxed);
        entry.count.store(0, std::memory_order_relaxed);
        entry.tier.store(0, std::memory_order_relaxed);
        entry.code_size.store(0, std::memory_order_relaxed);
    }

    background_thread = std::thread(&TieredRecompiler::BackgroundCompilationLoop, this);
    LOG_INFO(Core_ARM, "STORM COMPILER (JIT): Tier-2 Profiler Initialized (Threshold = {} executions)",
             m_promotion_threshold);
}

void TieredRecompiler::Shutdown() {
    {
        std::unique_lock lock(mutex);
        if (!is_running.load(std::memory_order_relaxed)) {
            return;
        }
        is_running.store(false, std::memory_order_release);
    }
    cv.notify_all();

    if (background_thread.joinable()) {
        background_thread.join();
    }
}

void* TieredRecompiler::ReportExecution(u64 guest_vaddr, size_t code_size, void* current_ptr) {
    if (!is_running.load(std::memory_order_relaxed)) {
        return current_ptr;
    }

    const size_t base_idx = (guest_vaddr ^ (guest_vaddr >> 12)) & (FAST_TIER_CACHE_SIZE - 1);

    // Lock-free 4-way probing in fast tier cache (tier 4 guards in-flight slot initialization)
    for (size_t way = 0; way < 4; ++way) {
        const size_t cache_idx = (base_idx + way) & (FAST_TIER_CACHE_SIZE - 1);
        auto& entry = fast_tier_cache[cache_idx];
        const u32 tier = entry.tier.load(std::memory_order_acquire);

        if (tier == 1 || tier == 2 || tier == 3) {
            if (entry.vaddr.load(std::memory_order_relaxed) == guest_vaddr) {
                if (tier == 3) {
                    void* const opt_ptr = entry.ptr.load(std::memory_order_relaxed);
                    return opt_ptr ? opt_ptr : current_ptr;
                }
                if (tier == 2) {
                    return current_ptr;
                }
                // Tier 1 hot path: lock-free atomic execution counter
                const u32 count = entry.count.fetch_add(1, std::memory_order_relaxed) + 1;
                if (count >= m_promotion_threshold) {
                    u32 expected_tier = 1;
                    if (entry.tier.compare_exchange_strong(expected_tier, 2, std::memory_order_acq_rel)) {
                        const u64 slot_gen = entry.generation.load(std::memory_order_relaxed);
                        // Try-lock when promoting block to higher tier to never stall the guest thread
                        std::unique_lock lock(mutex, std::try_to_lock);
                        if (lock.owns_lock() &&
                            pending_recompile_queue.size() < TIER2_MAX_PENDING_QUEUE &&
                            (block_map.size() < TIER2_MAX_BLOCK_MAP_ENTRIES ||
                             block_map.contains(guest_vaddr))) {
                            auto& profile = block_map[guest_vaddr];
                            profile.guest_vaddr = guest_vaddr;
                            profile.code_size = code_size;
                            profile.generation = slot_gen;
                            profile.execution_count = count;
                            profile.tier_level = 2;
                            profile.compiled_func_ptr = current_ptr;
                            pending_recompile_queue.emplace_back(guest_vaddr, slot_gen);
                            cv.notify_one();
                        } else {
                            // Revert only if still pending (never resurrect an invalidated tier-0 slot)
                            u32 exp_pending = 2;
                            entry.tier.compare_exchange_strong(exp_pending, 1, std::memory_order_release);
                        }
                    }
                }
                return current_ptr;
            }
            continue;
        }

        if (tier == 4) {
            continue;
        }

        // Empty slot (tier == 0): claim exclusively via 0 -> 4 before writing metadata
        const u64 start_epoch = m_invalidate_epoch.load(std::memory_order_acquire);
        u32 expected_empty = 0;
        if (entry.tier.compare_exchange_strong(expected_empty, 4, std::memory_order_acq_rel)) {
            const u64 slot_gen = m_next_generation.fetch_add(1, std::memory_order_relaxed);
            entry.vaddr.store(guest_vaddr, std::memory_order_relaxed);
            entry.code_size.store(code_size, std::memory_order_relaxed);
            entry.generation.store(slot_gen, std::memory_order_relaxed);
            entry.ptr.store(current_ptr, std::memory_order_relaxed);
            entry.count.store(1, std::memory_order_relaxed);
            if (m_invalidate_epoch.load(std::memory_order_acquire) != start_epoch) {
                entry.vaddr.store(0, std::memory_order_relaxed);
                entry.code_size.store(0, std::memory_order_relaxed);
                entry.generation.store(0, std::memory_order_relaxed);
                entry.ptr.store(nullptr, std::memory_order_relaxed);
                entry.count.store(0, std::memory_order_relaxed);
                entry.tier.store(0, std::memory_order_release);
            } else {
                entry.tier.store(1, std::memory_order_release);
            }
            return current_ptr;
        }
    }

    // Fallback on 4-way collision: try-lock block_map so guest threads never block
    std::unique_lock lock(mutex, std::try_to_lock);
    if (!lock.owns_lock()) {
        return current_ptr;
    }
    if (block_map.size() >= TIER2_MAX_BLOCK_MAP_ENTRIES && !block_map.contains(guest_vaddr)) {
        return current_ptr;
    }
    auto& profile = block_map[guest_vaddr];
    if (profile.guest_vaddr == 0) {
        profile.guest_vaddr = guest_vaddr;
        profile.code_size = code_size;
        profile.generation = m_next_generation.fetch_add(1, std::memory_order_relaxed);
        profile.tier_level = 1;
        profile.compiled_func_ptr = current_ptr;
    }

    if (profile.tier_level == 3) {
        return profile.compiled_func_ptr;
    }

    profile.execution_count++;
    if (profile.tier_level == 1 && profile.execution_count >= m_promotion_threshold &&
        pending_recompile_queue.size() < TIER2_MAX_PENDING_QUEUE) {
        profile.tier_level = 2; // Marked as pending Tier-2
        pending_recompile_queue.emplace_back(guest_vaddr, profile.generation);
        cv.notify_one();
    }

    return profile.compiled_func_ptr;
}

void TieredRecompiler::SetTier2RecompileCallback(
    const std::function<void*(u64, size_t)>& callback) {
    std::unique_lock lock(mutex);
    tier2_callback = callback;
}

void TieredRecompiler::InvalidateRange(u64 start_vaddr, size_t size) {
    if (size == 0) {
        return;
    }
    const u64 end_vaddr = (size > UINT64_MAX - start_vaddr) ? UINT64_MAX : (start_vaddr + size);
    // Bump epoch before scanning so any in-flight tier-4 slot initializer self-aborts
    m_invalidate_epoch.fetch_add(1, std::memory_order_acq_rel);
    std::unique_lock lock(mutex);
    for (auto& entry : fast_tier_cache) {
        const u32 tier = entry.tier.load(std::memory_order_acquire);
        if (tier != 1 && tier != 2 && tier != 3) {
            continue;
        }
        const u64 v = entry.vaddr.load(std::memory_order_relaxed);
        const u64 sz = static_cast<u64>(entry.code_size.load(std::memory_order_relaxed));
        const u64 entry_end = (sz > UINT64_MAX - v) ? UINT64_MAX : (v + std::max<u64>(sz, 4));
        if (v < end_vaddr && entry_end > start_vaddr) {
            entry.tier.store(0, std::memory_order_release);
            entry.ptr.store(nullptr, std::memory_order_relaxed);
            entry.count.store(0, std::memory_order_relaxed);
            entry.code_size.store(0, std::memory_order_relaxed);
            entry.generation.store(0, std::memory_order_relaxed);
            entry.vaddr.store(0, std::memory_order_release);
        }
    }
    for (auto it = block_map.begin(); it != block_map.end();) {
        const u64 v = it->first;
        const u64 entry_end =
            (it->second.code_size > UINT64_MAX - v) ? UINT64_MAX : (v + std::max<u64>(it->second.code_size, 4));
        if (v < end_vaddr && entry_end > start_vaddr) {
            it = block_map.erase(it);
        } else {
            ++it;
        }
    }
    std::erase_if(pending_recompile_queue, [start_vaddr, end_vaddr](const auto& item) {
        return item.first >= start_vaddr && item.first < end_vaddr;
    });
}

size_t TieredRecompiler::GetHotBlockCount() const {
    std::unique_lock lock(mutex);
    return block_map.size();
}

size_t TieredRecompiler::GetTier2OptimizedBlockCount() const {
    return tier2_optimized_count.load();
}

void TieredRecompiler::BackgroundCompilationLoop() {
    Common::SetCurrentThreadName("StormCompilerT2");
    Common::SetCurrentThreadToEfficiencyCores();
    constexpr size_t kMaxBatchSize = 8;
    struct BatchItem {
        u64 vaddr{0};
        size_t size{0};
        u64 generation{0};
    };
    struct BatchResult {
        u64 vaddr{0};
        u64 generation{0};
        void* ptr{nullptr};
    };
    std::array<BatchItem, kMaxBatchSize> batch{};
    std::array<BatchResult, kMaxBatchSize> results{};
    while (true) {
        size_t batch_count = 0;
        std::function<void*(u64, size_t)> cb_copy;
        {
            std::unique_lock lock(mutex);
            cv.wait(lock, [this] {
                return !is_running.load(std::memory_order_relaxed) || !pending_recompile_queue.empty();
            });
            if (!is_running.load(std::memory_order_relaxed)) {
                break;
            }
            cb_copy = tier2_callback;
            while (!pending_recompile_queue.empty() && batch_count < kMaxBatchSize) {
                const auto [vaddr, gen] = pending_recompile_queue.front();
                pending_recompile_queue.pop_front();
                if (const auto it = block_map.find(vaddr);
                    it != block_map.end() && it->second.generation == gen) {
                    batch[batch_count++] = {vaddr, it->second.code_size, gen};
                }
            }
        }
        if (!cb_copy || batch_count == 0) {
            continue;
        }
        size_t result_count = 0;
        for (size_t i = 0; i < batch_count; ++i) {
            if (!is_running.load(std::memory_order_relaxed)) {
                break;
            }
            if (void* new_ptr = cb_copy(batch[i].vaddr, batch[i].size)) {
                results[result_count++] = {batch[i].vaddr, batch[i].generation, new_ptr};
            }
        }
        if (result_count == 0) {
            continue;
        }
        std::unique_lock lock(mutex);
        for (size_t i = 0; i < result_count; ++i) {
            const auto& r = results[i];
            const auto it = block_map.find(r.vaddr);
            if (it == block_map.end() || it->second.generation != r.generation) {
                continue;
            }
            it->second.compiled_func_ptr = r.ptr;
            it->second.tier_level = 3; // Fully Tier-2 Optimized
            tier2_optimized_count++;
            const size_t base_idx = (r.vaddr ^ (r.vaddr >> 12)) & (FAST_TIER_CACHE_SIZE - 1);
            for (size_t way = 0; way < 4; ++way) {
                const size_t c_idx = (base_idx + way) & (FAST_TIER_CACHE_SIZE - 1);
                auto& entry = fast_tier_cache[c_idx];
                if (entry.tier.load(std::memory_order_acquire) == 2 &&
                    entry.vaddr.load(std::memory_order_relaxed) == r.vaddr &&
                    entry.generation.load(std::memory_order_relaxed) == r.generation) {
                    entry.ptr.store(r.ptr, std::memory_order_relaxed);
                    u32 expected_pending = 2;
                    entry.tier.compare_exchange_strong(expected_pending, 3, std::memory_order_release);
                    break;
                }
            }
        }
    }
}

} // namespace Core::Arm
