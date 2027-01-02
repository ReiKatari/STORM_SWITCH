// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/cold_ram_pager.h"

#include <algorithm>
#include <lz4.h>

#include "common/cityhash.h"
#include "common/settings.h"

#if defined(__linux__) || defined(__ANDROID__)
#include <sys/mman.h>
#ifndef MADV_COLD
#define MADV_COLD 20
#endif
#ifndef MADV_PAGEOUT
#define MADV_PAGEOUT 21
#endif
#endif

namespace Core {

ColdRamPager& ColdRamPager::Instance() noexcept {
    static ColdRamPager instance;
    return instance;
}

void ColdRamPager::Reset() noexcept {
    std::scoped_lock lock{mutex};
    banks.clear();
    blobs.clear();
    last_scan = {};
    scan_cursor = 0;
    advised_cold_banks.store(0U, std::memory_order_relaxed);
    compressed_pool_bytes.store(0U, std::memory_order_relaxed);
}

void ColdRamPager::Tick(u8* dram_base, size_t dram_size,
                        std::span<const std::pair<u64, u64>> active_hot_ranges) {
#if !defined(__linux__) && !defined(__ANDROID__)
    // madvise(MADV_PAGEOUT / MADV_COLD) is Linux/Android-only; avoid wasting CPU compressing
    // probe buffers every 5s on Windows/macOS where the kernel cannot reclaim the pages.
    (void)dram_base;
    (void)dram_size;
    (void)active_hot_ranges;
    return;
#else
    if (!Settings::values.use_cold_ram_lz4_paging.GetValue() || dram_base == nullptr ||
        dram_size < BANK_SIZE) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    std::scoped_lock lock{mutex};
    if (last_scan.time_since_epoch().count() != 0 &&
        now - last_scan < std::chrono::seconds{5}) {
        return;
    }
    last_scan = now;

    const size_t total_banks = dram_size / BANK_SIZE;
    const size_t batch = (std::min<size_t>)(total_banks, 64U);
    std::vector<u8> probe(LZ4_compressBound(static_cast<int>(BANK_SIZE)));

    for (size_t i = 0; i < batch; ++i) {
        const size_t bank_idx = (scan_cursor + i) % total_banks;
        const size_t byte_off = bank_idx * BANK_SIZE;
        bool is_hot = false;
        for (const auto& [start, end] : active_hot_ranges) {
            if (byte_off < end && (byte_off + BANK_SIZE) > start) {
                is_hot = true;
                break;
            }
        }
        if (is_hot) {
            continue;
        }
        const u64 hash = Common::CityHash64(reinterpret_cast<const char*>(dram_base + byte_off),
                                            BANK_SIZE);
        if (banks.size() >= MAX_TRACKED_BANKS && !banks.contains(bank_idx)) {
            banks.erase(banks.begin());
        }
        auto& st = banks[bank_idx];
        if (st.last_hash != hash || st.last_change.time_since_epoch().count() == 0) {
            st.last_hash = hash;
            st.last_change = now;
            st.advised = false;
            continue;
        }
        if (st.advised || (now - st.last_change) < COLD_AGE_THRESHOLD) {
            continue;
        }
        const int comp_bytes = LZ4_compress_default(
            reinterpret_cast<const char*>(dram_base + byte_off),
            reinterpret_cast<char*>(probe.data()),
            static_cast<int>(BANK_SIZE), static_cast<int>(probe.size()));
        if (comp_bytes <= 0 || static_cast<size_t>(comp_bytes) * 5ULL > BANK_SIZE * 2ULL) {
            continue;
        }
#if defined(__linux__) || defined(__ANDROID__)
        // Non-destructive ZRAM hint: kernel preserves exact bytes while paging cold 64 KiB banks
        // straight into ZRAM at ~2.5x-4x compression without faulting guest execution.
        if (madvise(dram_base + byte_off, BANK_SIZE, MADV_PAGEOUT) != 0) {
            (void)madvise(dram_base + byte_off, BANK_SIZE, MADV_COLD);
        }
#endif
        st.advised = true;
        advised_cold_banks.fetch_add(1U, std::memory_order_relaxed);
    }
    scan_cursor = (scan_cursor + batch) % total_banks;
#endif
}

bool ColdRamPager::CompressColdBlob(u64 blob_id, std::span<const u8> raw) {
    if (raw.empty() || raw.size() > static_cast<size_t>(LZ4_MAX_INPUT_SIZE)) {
        return false;
    }
    const int bound = LZ4_compressBound(static_cast<int>(raw.size()));
    std::vector<u8> comp(static_cast<size_t>(bound));
    const int comp_size = LZ4_compress_default(
        reinterpret_cast<const char*>(raw.data()), reinterpret_cast<char*>(comp.data()),
        static_cast<int>(raw.size()), bound);
    if (comp_size <= 0 || static_cast<size_t>(comp_size) >= raw.size()) {
        return false;
    }
    comp.resize(static_cast<size_t>(comp_size));
    std::scoped_lock lock{mutex};
    const size_t cur = compressed_pool_bytes.load(std::memory_order_relaxed);
    if (cur + comp.size() > MAX_COMPRESSED_POOL_BYTES) {
        return false;
    }
    if (const auto it = blobs.find(blob_id); it != blobs.end()) {
        compressed_pool_bytes.fetch_sub(it->second.lz4_data.size(), std::memory_order_relaxed);
        it->second = CompressedBlob{raw.size(), std::move(comp)};
    } else {
        blobs.emplace(blob_id, CompressedBlob{raw.size(), std::move(comp)});
    }
    compressed_pool_bytes.fetch_add(blobs[blob_id].lz4_data.size(), std::memory_order_relaxed);
    return true;
}

bool ColdRamPager::DecompressColdBlob(u64 blob_id, size_t expected_size,
                                      std::vector<u8>& out_raw) {
    std::scoped_lock lock{mutex};
    const auto it = blobs.find(blob_id);
    if (it == blobs.end() || it->second.raw_size != expected_size) {
        return false;
    }
    out_raw.resize(expected_size);
    const int dec = LZ4_decompress_safe(
        reinterpret_cast<const char*>(it->second.lz4_data.data()),
        reinterpret_cast<char*>(out_raw.data()),
        static_cast<int>(it->second.lz4_data.size()),
        static_cast<int>(expected_size));
    return dec == static_cast<int>(expected_size);
}

void ColdRamPager::EraseColdBlob(u64 blob_id) noexcept {
    std::scoped_lock lock{mutex};
    if (const auto it = blobs.find(blob_id); it != blobs.end()) {
        compressed_pool_bytes.fetch_sub(it->second.lz4_data.size(), std::memory_order_relaxed);
        blobs.erase(it);
    }
}

} // namespace Core
