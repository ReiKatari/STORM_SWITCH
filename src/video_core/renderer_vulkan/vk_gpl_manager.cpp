// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "video_core/renderer_vulkan/vk_gpl_manager.h"

#include <algorithm>
#include <thread>

#include "common/cityhash.h"
#include "common/thermal_governor.h"
#include "video_core/textures/workers.h"

namespace Vulkan {
namespace {
std::atomic<u32> g_active_lto_jobs{0};
std::atomic<u32> g_lto_session_count{0};
std::atomic<const void*> g_lto_session_cache{nullptr};
} // namespace

size_t GplStageKeyHash::operator()(const GplStageKey& k) const noexcept {
    return static_cast<size_t>(
        Common::CityHash64(reinterpret_cast<const char*>(&k), sizeof(GplStageKey)));
}

void GplStageLibraryCache::SetMaxEntries(size_t limit) noexcept {
    std::scoped_lock lock{mutex};
    max_entries = (std::max<size_t>)(limit, 32U);
}

std::shared_ptr<vk::Pipeline> GplStageLibraryCache::FindLocked(List& lru, Map& index,
                                                               const GplStageKey& key) noexcept {
    const auto it = index.find(key);
    if (it == index.end()) {
        misses.fetch_add(1U, std::memory_order_relaxed);
        return {};
    }
    lru.splice(lru.begin(), lru, it->second);
    hits.fetch_add(1U, std::memory_order_relaxed);
    return it->second->pipeline;
}

std::shared_ptr<vk::Pipeline> GplStageLibraryCache::InsertLocked(List& lru, Map& index,
                                                                 const GplStageKey& key,
                                                                 vk::Pipeline lib,
                                                                 u64 retire_tick) {
    if (!lib) {
        return {};
    }
    if (const auto it = index.find(key); it != index.end()) {
        lru.splice(lru.begin(), lru, it->second);
        return it->second->pipeline;
    }
    auto shared_lib = std::make_shared<vk::Pipeline>(std::move(lib));
    lru.push_front(Entry{key, shared_lib});
    index.emplace(key, lru.begin());
    while (lru.size() > max_entries) {
        auto last = std::prev(lru.end());
        index.erase(last->key);
        retired.push_back(Retired{retire_tick, std::move(last->pipeline)});
        lru.pop_back();
    }
    return shared_lib;
}

std::shared_ptr<vk::Pipeline> GplStageLibraryCache::FindPreRasterization(
    const GplStageKey& key) noexcept {
    std::scoped_lock lock{mutex};
    return FindLocked(pre_rast_lru, pre_rast_map, key);
}

std::shared_ptr<vk::Pipeline> GplStageLibraryCache::InsertPreRasterization(const GplStageKey& key,
                                                                           vk::Pipeline lib,
                                                                           u64 retire_tick) {
    std::scoped_lock lock{mutex};
    return InsertLocked(pre_rast_lru, pre_rast_map, key, std::move(lib), retire_tick);
}

std::shared_ptr<vk::Pipeline> GplStageLibraryCache::FindFragmentShader(
    const GplStageKey& key) noexcept {
    std::scoped_lock lock{mutex};
    return FindLocked(frag_lru, frag_map, key);
}

std::shared_ptr<vk::Pipeline> GplStageLibraryCache::InsertFragmentShader(const GplStageKey& key,
                                                                         vk::Pipeline lib,
                                                                         u64 retire_tick) {
    std::scoped_lock lock{mutex};
    return InsertLocked(frag_lru, frag_map, key, std::move(lib), retire_tick);
}

void GplStageLibraryCache::ReclaimRetired(u64 completed_tick) {
    std::vector<Retired> to_free;
    {
        std::scoped_lock lock{mutex};
        if (retired.empty()) {
            return;
        }
        auto it = std::partition(retired.begin(), retired.end(), [completed_tick](const Retired& r) {
            return r.tick > completed_tick;
        });
        to_free.assign(std::make_move_iterator(it), std::make_move_iterator(retired.end()));
        retired.erase(it, retired.end());
    }
    // Destroy outside lock.
    to_free.clear();
}

void GplStageLibraryCache::Clear() {
    std::scoped_lock lock{mutex};
    pre_rast_map.clear();
    pre_rast_lru.clear();
    frag_map.clear();
    frag_lru.clear();
    retired.clear();
}

u32 AdaptiveLtoScheduler::MaxConcurrentJobs() noexcept {
#ifdef __ANDROID__
    return 1U;
#else
    static const u32 max_jobs = std::thread::hardware_concurrency() >= 8U ? 2U : 1U;
    return max_jobs;
#endif
}

u32 AdaptiveLtoScheduler::SessionCap(bool is_switch2, bool is_low_ram) noexcept {
    if (Common::ThermalGovernor::Instance().Level() >= Common::ThermalLevel::Moderate) {
        return 0U;
    }
    if (is_low_ram) {
        return 48U;
    }
#ifdef __ANDROID__
    return is_switch2 ? 64U : 96U;
#else
    return is_switch2 ? 256U : 512U;
#endif
}

bool AdaptiveLtoScheduler::CanSchedule(const void* cache_id, size_t pending_workers,
                                       bool is_switch2, bool is_low_ram,
                                       int in_flight_count) noexcept {
    if (g_lto_session_cache.load(std::memory_order_acquire) != cache_id) {
        g_lto_session_cache.store(cache_id, std::memory_order_release);
        g_lto_session_count.store(0U, std::memory_order_release);
    }
    const u32 cap = SessionCap(is_switch2, is_low_ram);
    if (cap == 0U || pending_workers > 2 || in_flight_count > 6 ||
        g_active_lto_jobs.load(std::memory_order_acquire) >= MaxConcurrentJobs() ||
        Tegra::Texture::GetThreadWorkers().PendingCount() > 0) {
        return false;
    }
    return g_lto_session_count.load(std::memory_order_relaxed) < cap;
}

bool AdaptiveLtoScheduler::TryAcquireSessionSlot(const void* cache_id, size_t pending_workers,
                                                 bool is_switch2, bool is_low_ram,
                                                 int in_flight_count) noexcept {
    if (!CanSchedule(cache_id, pending_workers, is_switch2, is_low_ram, in_flight_count)) {
        return false;
    }
    const u32 cap = SessionCap(is_switch2, is_low_ram);
    u32 count = g_lto_session_count.load(std::memory_order_relaxed);
    while (count < cap) {
        if (g_lto_session_count.compare_exchange_weak(count, count + 1U,
                                                      std::memory_order_acq_rel,
                                                      std::memory_order_relaxed)) {
            return true;
        }
    }
    return false;
}

bool AdaptiveLtoScheduler::TryAcquireActiveJob() noexcept {
    const u32 max_jobs = MaxConcurrentJobs();
    u32 active = g_active_lto_jobs.load(std::memory_order_acquire);
    while (active < max_jobs) {
        if (g_active_lto_jobs.compare_exchange_weak(active, active + 1U,
                                                    std::memory_order_acq_rel,
                                                    std::memory_order_acquire)) {
            return true;
        }
    }
    return false;
}

void AdaptiveLtoScheduler::ReleaseActiveJob() noexcept {
    g_active_lto_jobs.fetch_sub(1U, std::memory_order_release);
}

bool AdaptiveLtoScheduler::AllowDeferredLto(bool is_switch2, bool skip_opt) noexcept {
    if (skip_opt) {
        return false;
    }
    if (Common::ThermalGovernor::Instance().Level() >= Common::ThermalLevel::Moderate) {
        return false;
    }
    return is_switch2 || true;
}

} // namespace Vulkan
