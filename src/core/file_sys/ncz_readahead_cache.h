// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <list>
#include <mutex>
#include <span>
#include <thread>
#include <unordered_map>
#include <vector>

#include "common/common_types.h"
#include "common/polyfill_thread.h"

typedef struct ZSTD_DCtx_s ZSTD_DCtx;
typedef struct ZSTD_DDict_s ZSTD_DDict;

namespace FileSys {

/// Reusable ZSTD_DCtx pool, ZSTD_DDict LRU cache, and E-core sequential block read-ahead
/// cache for streaming NSZ/XCZ compressed game loads.
class NczReadAheadCache {
public:
    static constexpr size_t MAX_CACHE_BYTES = 32ULL * 1024ULL * 1024ULL;
    static constexpr size_t MAX_DICTS = 16U;
    static constexpr size_t MAX_PREFETCH_QUEUE = 16U;

    class DCtxLease {
    public:
        explicit DCtxLease(NczReadAheadCache& owner_, ZSTD_DCtx* ctx_) noexcept
            : owner{&owner_}, ctx{ctx_} {}
        ~DCtxLease();
        DCtxLease(const DCtxLease&) = delete;
        DCtxLease& operator=(const DCtxLease&) = delete;
        DCtxLease(DCtxLease&& other) noexcept : owner{other.owner}, ctx{other.ctx} {
            other.owner = nullptr;
            other.ctx = nullptr;
        }
        [[nodiscard]] ZSTD_DCtx* Get() const noexcept { return ctx; }

    private:
        NczReadAheadCache* owner{};
        ZSTD_DCtx* ctx{};
    };

    static NczReadAheadCache& Instance() noexcept;

    [[nodiscard]] DCtxLease AcquireDCtx();
    [[nodiscard]] ZSTD_DDict* GetOrCreateDDict(u64 dict_hash, std::span<const u8> dict_bytes);

    [[nodiscard]] bool TryTakeBlock(u64 file_id, u32 block_index, std::vector<u8>& out_data);
    void StoreBlock(u64 file_id, u32 block_index, std::vector<u8> data);
    void PrefetchBlock(u64 file_id, u32 block_index, std::function<std::vector<u8>()> loader);
    void ClearFile(u64 file_id);

private:
    NczReadAheadCache();
    ~NczReadAheadCache();

    void ReleaseDCtx(ZSTD_DCtx* ctx) noexcept;
    void WorkerLoop(std::stop_token token);

    struct BlockKey {
        u64 file_id{};
        u32 block_index{};
        bool operator==(const BlockKey&) const noexcept = default;
    };
    struct BlockKeyHash {
        size_t operator()(const BlockKey& k) const noexcept {
            return static_cast<size_t>(k.file_id ^ (static_cast<u64>(k.block_index) * 0x9E3779B97F4A7C15ULL));
        }
    };
    struct BlockEntry {
        BlockKey key{};
        std::vector<u8> data;
    };
    struct PrefetchJob {
        BlockKey key{};
        std::function<std::vector<u8>()> loader;
    };
    struct DictEntry {
        u64 hash{};
        ZSTD_DDict* ddict{};
    };

    std::mutex ctx_mutex;
    std::vector<ZSTD_DCtx*> free_ctxs;
    std::list<DictEntry> dict_lru;
    std::unordered_map<u64, std::list<DictEntry>::iterator> dict_map;

    std::mutex cache_mutex;
    std::list<BlockEntry> block_lru;
    std::unordered_map<BlockKey, std::list<BlockEntry>::iterator, BlockKeyHash> block_map;
    size_t cached_bytes{0};

    std::mutex queue_mutex;
    std::condition_variable_any cv;
    std::deque<PrefetchJob> prefetch_queue;
    std::atomic<bool> stopping{false};
    std::jthread worker;
};

} // namespace FileSys
