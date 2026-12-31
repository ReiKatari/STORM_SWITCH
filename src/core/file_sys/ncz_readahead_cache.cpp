// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/file_sys/ncz_readahead_cache.h"

#include <zstd.h>

#include "common/settings.h"
#include "common/thread.h"

namespace FileSys {

NczReadAheadCache::DCtxLease::~DCtxLease() {
    if (owner && ctx) {
        owner->ReleaseDCtx(ctx);
    }
}

NczReadAheadCache& NczReadAheadCache::Instance() noexcept {
    static NczReadAheadCache instance;
    return instance;
}

NczReadAheadCache::NczReadAheadCache()
    : worker([this](std::stop_token token) { WorkerLoop(token); }) {}

NczReadAheadCache::~NczReadAheadCache() {
    stopping.store(true, std::memory_order_release);
    worker.request_stop();
    cv.notify_all();
    if (worker.joinable()) {
        worker.join();
    }
    std::scoped_lock lock{ctx_mutex};
    for (ZSTD_DCtx* ctx : free_ctxs) {
        ZSTD_freeDCtx(ctx);
    }
    free_ctxs.clear();
    for (auto& entry : dict_lru) {
        ZSTD_freeDDict(entry.ddict);
    }
    dict_lru.clear();
    dict_map.clear();
}

NczReadAheadCache::DCtxLease NczReadAheadCache::AcquireDCtx() {
    ZSTD_DCtx* ctx = nullptr;
    {
        std::scoped_lock lock{ctx_mutex};
        if (!free_ctxs.empty()) {
            ctx = free_ctxs.back();
            free_ctxs.pop_back();
        }
    }
    if (!ctx) {
        ctx = ZSTD_createDCtx();
    }
    return DCtxLease{*this, ctx};
}

void NczReadAheadCache::ReleaseDCtx(ZSTD_DCtx* ctx) noexcept {
    if (!ctx) {
        return;
    }
    ZSTD_DCtx_reset(ctx, ZSTD_reset_session_only);
    std::scoped_lock lock{ctx_mutex};
    if (free_ctxs.size() < 8U) {
        free_ctxs.push_back(ctx);
    } else {
        ZSTD_freeDCtx(ctx);
    }
}

ZSTD_DDict* NczReadAheadCache::GetOrCreateDDict(u64 dict_hash, std::span<const u8> dict_bytes) {
    if (dict_bytes.empty()) {
        return nullptr;
    }
    std::scoped_lock lock{ctx_mutex};
    if (const auto it = dict_map.find(dict_hash); it != dict_map.end()) {
        dict_lru.splice(dict_lru.begin(), dict_lru, it->second);
        return it->second->ddict;
    }
    ZSTD_DDict* ddict = ZSTD_createDDict(dict_bytes.data(), dict_bytes.size());
    if (!ddict) {
        return nullptr;
    }
    dict_lru.push_front(DictEntry{dict_hash, ddict});
    dict_map.emplace(dict_hash, dict_lru.begin());
    while (dict_lru.size() > MAX_DICTS) {
        auto last = std::prev(dict_lru.end());
        dict_map.erase(last->hash);
        ZSTD_freeDDict(last->ddict);
        dict_lru.pop_back();
    }
    return ddict;
}

bool NczReadAheadCache::TryTakeBlock(u64 file_id, u32 block_index, std::vector<u8>& out_data) {
    std::scoped_lock lock{cache_mutex};
    const auto it = block_map.find(BlockKey{file_id, block_index});
    if (it == block_map.end()) {
        return false;
    }
    block_lru.splice(block_lru.begin(), block_lru, it->second);
    out_data = it->second->data;
    return true;
}

void NczReadAheadCache::StoreBlock(u64 file_id, u32 block_index, std::vector<u8> data) {
    if (data.empty() || data.size() > MAX_CACHE_BYTES) {
        return;
    }
    const BlockKey key{file_id, block_index};
    std::scoped_lock lock{cache_mutex};
    if (const auto it = block_map.find(key); it != block_map.end()) {
        block_lru.splice(block_lru.begin(), block_lru, it->second);
        return;
    }
    cached_bytes += data.size();
    block_lru.push_front(BlockEntry{key, std::move(data)});
    block_map.emplace(key, block_lru.begin());
    while (cached_bytes > MAX_CACHE_BYTES && !block_lru.empty()) {
        auto last = std::prev(block_lru.end());
        cached_bytes = cached_bytes > last->data.size() ? (cached_bytes - last->data.size()) : 0;
        block_map.erase(last->key);
        block_lru.pop_back();
    }
}

void NczReadAheadCache::PrefetchBlock(u64 file_id, u32 block_index,
                                      std::function<std::vector<u8>()> loader) {
    if (!Settings::values.use_ncz_async_readahead.GetValue() || !loader ||
        stopping.load(std::memory_order_acquire)) {
        return;
    }
    const BlockKey key{file_id, block_index};
    {
        std::scoped_lock lock{cache_mutex};
        if (block_map.contains(key)) {
            return;
        }
    }
    std::scoped_lock ql{queue_mutex};
    if (prefetch_queue.size() >= MAX_PREFETCH_QUEUE) {
        return;
    }
    for (const auto& j : prefetch_queue) {
        if (j.key == key) {
            return;
        }
    }
    prefetch_queue.push_back(PrefetchJob{key, std::move(loader)});
    cv.notify_one();
}

void NczReadAheadCache::ClearFile(u64 file_id) {
    {
        std::scoped_lock ql{queue_mutex};
        std::erase_if(prefetch_queue, [file_id](const PrefetchJob& j) {
            return j.key.file_id == file_id;
        });
    }
    std::scoped_lock lock{cache_mutex};
    for (auto it = block_lru.begin(); it != block_lru.end();) {
        if (it->key.file_id == file_id) {
            cached_bytes = cached_bytes > it->data.size() ? (cached_bytes - it->data.size()) : 0;
            block_map.erase(it->key);
            it = block_lru.erase(it);
        } else {
            ++it;
        }
    }
}

void NczReadAheadCache::WorkerLoop(std::stop_token token) {
    Common::SetCurrentThreadName("NczReadAhead");
    Common::SetCurrentThreadToEfficiencyCores();
    while (!token.stop_requested()) {
        PrefetchJob job;
        {
            std::unique_lock lock{queue_mutex};
            cv.wait(lock, token, [this] { return !prefetch_queue.empty(); });
            if (token.stop_requested()) {
                return;
            }
            if (prefetch_queue.empty()) {
                continue;
            }
            job = std::move(prefetch_queue.front());
            prefetch_queue.pop_front();
        }
        auto data = job.loader();
        if (!data.empty()) {
            StoreBlock(job.key.file_id, job.key.block_index, std::move(data));
        }
    }
}

} // namespace FileSys
