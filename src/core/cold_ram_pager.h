// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <chrono>
#include <mutex>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

#include "common/common_types.h"

namespace Core {

/// ZRAM-friendly cold guest RAM pager & LZ4 cold-blob compactor.
/// Never discards or zeroes live guest RAM without a fault handler: on Linux/Android 5.4+
/// advises the kernel with MADV_PAGEOUT / MADV_COLD so unmodified >30s banks compress 4x into
/// ZRAM safely, and also provides an LZ4 in-memory cold slab compactor (<= 32 MiB budget).
class ColdRamPager {
public:
    static constexpr size_t BANK_SIZE = 64ULL * 1024ULL;
    static constexpr size_t MAX_TRACKED_BANKS = 512U;
    static constexpr size_t MAX_COMPRESSED_POOL_BYTES = 32ULL * 1024ULL * 1024ULL;
    static constexpr std::chrono::seconds COLD_AGE_THRESHOLD{30};

    static ColdRamPager& Instance() noexcept;

    void Reset() noexcept;
    void Tick(u8* dram_base, size_t dram_size,
              std::span<const std::pair<u64, u64>> active_hot_ranges = {});

    [[nodiscard]] bool CompressColdBlob(u64 blob_id, std::span<const u8> raw);
    [[nodiscard]] bool DecompressColdBlob(u64 blob_id, size_t expected_size,
                                          std::vector<u8>& out_raw);
    void EraseColdBlob(u64 blob_id) noexcept;

    [[nodiscard]] u64 AdvisedColdBanks() const noexcept {
        return advised_cold_banks.load(std::memory_order_relaxed);
    }
    [[nodiscard]] size_t CompressedPoolBytes() const noexcept {
        return compressed_pool_bytes.load(std::memory_order_relaxed);
    }

private:
    ColdRamPager() = default;

    struct BankState {
        u64 last_hash{};
        std::chrono::steady_clock::time_point last_change{};
        bool advised{false};
    };

    struct CompressedBlob {
        size_t raw_size{};
        std::vector<u8> lz4_data;
    };

    std::mutex mutex;
    std::unordered_map<size_t, BankState> banks;
    std::unordered_map<u64, CompressedBlob> blobs;
    std::chrono::steady_clock::time_point last_scan{};
    size_t scan_cursor{0};
    std::atomic<u64> advised_cold_banks{0};
    std::atomic<size_t> compressed_pool_bytes{0};
};

} // namespace Core
