// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <cstring>
#include <vector>

#include "common/alignment.h"
#include "common/common_types.h"
#include "common/div_ceil.h"
#include "common/assert.h"
#include "video_core/memory_manager.h"
#include "video_core/rasterizer_interface.h"

namespace VideoCommon {

template <typename T>
class DescriptorTable {
public:
    [[nodiscard]] bool Synchronize(GPUVAddr gpu_addr, u32 limit) noexcept {
        bool ret = !(current_gpu_addr == gpu_addr && current_limit == limit);
        if (ret) {
            Refresh(gpu_addr, limit);
        }
        return ret;
    }

    void Invalidate() noexcept {
        std::ranges::fill(read_descriptors, 0);
        rejected_indices.clear();
        rejected_overflow = false;
    }

    void MarkRejected(u32 index, u64 tlb_gen) noexcept {
        rejected_tlb_gen = tlb_gen;
        if (rejected_overflow) {
            return;
        }
        if (std::ranges::find(rejected_indices, index) != rejected_indices.end()) {
            return;
        }
        if (rejected_indices.size() >= 64) {
            rejected_overflow = true;
            return;
        }
        rejected_indices.push_back(index);
    }

    [[nodiscard]] bool ClearRejectedIfTlbChanged(u64 current_tlb_gen) noexcept {
        if ((rejected_indices.empty() && !rejected_overflow) ||
            current_tlb_gen == rejected_tlb_gen) [[likely]] {
            return false;
        }
        if (rejected_overflow) {
            Invalidate();
            return true;
        }
        for (const u32 index : rejected_indices) {
            const size_t word = index >> 6;
            if (word < read_descriptors.size()) {
                read_descriptors[word] &= ~(1ULL << (index & 63));
            }
        }
        rejected_indices.clear();
        return true;
    }

    [[nodiscard]] const T* ReadChanged(Tegra::MemoryManager const& gpu_memory, u32 index) noexcept {
        DEBUG_ASSERT(index <= current_limit);
        const GPUVAddr gpu_addr = current_gpu_addr + index * sizeof(T);
        const u64 bit = 1ULL << (index & 63);
        auto& mask_word = read_descriptors[index >> 6];
        const bool was_read = (mask_word & bit) != 0;
        if (((gpu_addr & 0xFFF) + sizeof(T)) <= 0x1000) [[likely]] {
            if (const u8* ptr = gpu_memory.GetPointer(gpu_addr); ptr != nullptr) [[likely]] {
                if (was_read && std::memcmp(ptr, std::addressof(descriptors[index]), sizeof(T)) == 0) [[likely]] {
                    return nullptr;
                }
                std::memcpy(std::addressof(descriptors[index]), ptr, sizeof(T));
                mask_word |= bit;
                return std::addressof(descriptors[index]);
            }
        }
        T tmp;
        gpu_memory.ReadBlockUnsafe(gpu_addr, std::addressof(tmp), sizeof(T));
        if (was_read && tmp == descriptors[index]) [[likely]] {
            return nullptr;
        }
        descriptors[index] = tmp;
        mask_word |= bit;
        return std::addressof(descriptors[index]);
    }

    [[nodiscard]] std::pair<T, bool> Read(Tegra::MemoryManager const& gpu_memory, u32 index) noexcept {
        DEBUG_ASSERT(index <= current_limit);
        const GPUVAddr gpu_addr = current_gpu_addr + index * sizeof(T);
        std::pair<T, bool> result;
        gpu_memory.ReadBlockUnsafe(gpu_addr, std::addressof(result.first), sizeof(T));
        if ((read_descriptors[index / 64] & (1ULL << (index % 64))) != 0) {
            result.second = result.first != descriptors[index];
        } else {
            read_descriptors[index / 64] |= 1ULL << (index % 64);
            result.second = true;
        }
        if (result.second) {
            descriptors[index] = result.first;
        }
        return result;
    }

    void Refresh(GPUVAddr gpu_addr, u32 limit) noexcept {
        current_gpu_addr = gpu_addr;
        current_limit = limit;
        // Mario Brothership reallocates a lot of times, so use aggressive pre-alloc sizes
        // std::vector<T> by default uses quadratic growth, but that isn't even enough to satisfy brothership
        const size_t num_descriptors = ((limit + 0x80000) & (~0x7ffff)) + 1;
        size_t old_size = read_descriptors.size();
        read_descriptors.resize(Common::DivCeil(num_descriptors, 64U));
        old_size = (std::min)(old_size, read_descriptors.size());
        std::fill(read_descriptors.begin(), read_descriptors.begin() + old_size, 0);
        rejected_indices.clear();
        rejected_overflow = false;
        //
        descriptors.resize(num_descriptors);
    }

    std::vector<u64> read_descriptors;
    std::vector<T> descriptors;
    std::vector<u32> rejected_indices;
    u64 rejected_tlb_gen{};
    bool rejected_overflow{};
    GPUVAddr current_gpu_addr{};
    u32 current_limit{};
};

} // namespace VideoCommon
