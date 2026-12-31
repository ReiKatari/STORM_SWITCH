// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <mutex>
#include <span>
#include <thread>
#include <vector>

#include "common/common_types.h"
#include "common/polyfill_thread.h"

namespace VideoCommon {

/// Persistent LRU disk cache for transcoded ETC2/EAC/ASTC texture blocks.
/// Avoids repeating CPU block transcoding on subsequent game launches and area transitions.
class DiskTranscodeCache {
public:
    static DiskTranscodeCache& Instance() noexcept;

    [[nodiscard]] u64 ComputeKey(u64 title_id, u32 format_id, u32 width, u32 height,
                                 u32 layers, std::span<const u8> input) const noexcept;
    [[nodiscard]] bool TryLoad(u64 title_id, u64 key, std::span<u8> output) const;
    void StoreAsync(u64 title_id, u64 key, std::span<const u8> data);
    void FlushPending();

private:
    DiskTranscodeCache();
    ~DiskTranscodeCache();

    struct EntryHeader {
        u32 magic{};
        u32 version{};
        u32 crc32{};
        u32 payload_size{};
    };

    struct WriteJob {
        u64 title_id{};
        u64 key{};
        std::vector<u8> bytes;
    };

    [[nodiscard]] std::filesystem::path EntryPath(u64 title_id, u64 key) const;
    [[nodiscard]] u64 MaxCacheBytes() const noexcept;
    void WorkerLoop(std::stop_token token);
    void EvictIfNeeded(const std::filesystem::path& dir);

    std::mutex mutex;
    std::condition_variable_any cv;
    std::deque<WriteJob> pending;
    std::atomic<bool> stopping{false};
    std::atomic<u64> cache_hits{0};
    std::atomic<u64> cache_stores{0};
    std::jthread worker;
};

} // namespace VideoCommon
