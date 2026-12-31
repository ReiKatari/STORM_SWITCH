// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <list>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "common/common_types.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {

class Device;

struct GplStageKey {
    u64 shader_hash{};
    u64 layout_hash{};
    u64 state_hash{};
    u32 stage_flags{};
    u32 pipeline_flags{};

    bool operator==(const GplStageKey& rhs) const noexcept = default;
};

struct GplStageKeyHash {
    size_t operator()(const GplStageKey& k) const noexcept;
};

/// LRU cache for VK_GRAPHICS_PIPELINE_LIBRARY pre-rasterization and fragment shader
/// stage libraries so repeated Switch 2 material permutations fast-link in <0.2ms.
class GplStageLibraryCache {
public:
    explicit GplStageLibraryCache(size_t max_entries_ = 512U) noexcept
        : max_entries{max_entries_} {}

    void SetMaxEntries(size_t limit) noexcept;

    [[nodiscard]] std::shared_ptr<vk::Pipeline> FindPreRasterization(
        const GplStageKey& key) noexcept;
    [[nodiscard]] std::shared_ptr<vk::Pipeline> InsertPreRasterization(const GplStageKey& key,
                                                                       vk::Pipeline lib,
                                                                       u64 retire_tick = 0);

    [[nodiscard]] std::shared_ptr<vk::Pipeline> FindFragmentShader(
        const GplStageKey& key) noexcept;
    [[nodiscard]] std::shared_ptr<vk::Pipeline> InsertFragmentShader(const GplStageKey& key,
                                                                     vk::Pipeline lib,
                                                                     u64 retire_tick = 0);

    void ReclaimRetired(u64 completed_tick);
    void Clear();

    [[nodiscard]] u64 Hits() const noexcept { return hits.load(std::memory_order_relaxed); }
    [[nodiscard]] u64 Misses() const noexcept { return misses.load(std::memory_order_relaxed); }

private:
    struct Entry {
        GplStageKey key{};
        std::shared_ptr<vk::Pipeline> pipeline;
    };
    using List = std::list<Entry>;
    using Map = std::unordered_map<GplStageKey, List::iterator, GplStageKeyHash>;

    struct Retired {
        u64 tick{};
        std::shared_ptr<vk::Pipeline> pipeline;
    };

    std::shared_ptr<vk::Pipeline> FindLocked(List& lru, Map& index,
                                             const GplStageKey& key) noexcept;
    std::shared_ptr<vk::Pipeline> InsertLocked(List& lru, Map& index, const GplStageKey& key,
                                               vk::Pipeline lib, u64 retire_tick);

    size_t max_entries{512U};
    std::mutex mutex;
    List pre_rast_lru;
    Map pre_rast_map;
    List frag_lru;
    Map frag_map;
    std::vector<Retired> retired;
    std::atomic<u64> hits{0};
    std::atomic<u64> misses{0};
};

/// Thermal-aware adaptive background LTO scheduler replacing hard Switch 2 caps.
class AdaptiveLtoScheduler {
public:
    [[nodiscard]] static u32 MaxConcurrentJobs() noexcept;
    [[nodiscard]] static u32 SessionCap(bool is_switch2, bool is_low_ram) noexcept;
    [[nodiscard]] static bool CanSchedule(const void* cache_id, size_t pending_workers,
                                          bool is_switch2, bool is_low_ram,
                                          int in_flight_count) noexcept;
    [[nodiscard]] static bool TryAcquireSessionSlot(const void* cache_id, size_t pending_workers,
                                                    bool is_switch2, bool is_low_ram,
                                                    int in_flight_count) noexcept;
    [[nodiscard]] static bool TryAcquireActiveJob() noexcept;
    static void ReleaseActiveJob() noexcept;
    /// Allows Switch 2 GPL fast-link with deferred background LTO even when skip_opt is false.
    [[nodiscard]] static bool AllowDeferredLto(bool is_switch2, bool skip_opt) noexcept;
};

} // namespace Vulkan
