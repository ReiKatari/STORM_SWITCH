// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <limits>
#include <thread>
#include <type_traits>

#include "common/alignment.h"
#include "common/assert.h"
#include "common/logging.h"
#include "common/scope_exit.h"
#include "core/core.h"
#include "core/hle/kernel/k_page_table.h"
#include "core/hle/kernel/k_process.h"
#include "memory_manager.h"
#include "video_core/guest_memory.h"
#include "video_core/host1x/host1x.h"
#include "video_core/invalidation_accumulator.h"
#include "video_core/memory_manager.h"
#include "video_core/nx2.h"
#include "video_core/rasterizer_interface.h"
#include "video_core/renderer_base.h"
#include "video_core/texture_cache/util.h"

namespace Tegra {

namespace {

struct TlbWay {
    size_t mm_id{(std::numeric_limits<size_t>::max)()};
    u64 gen{0};
    GPUVAddr page_mask{0};
    GPUVAddr gpu_page{0};
    DAddr dev_page{0};
};

struct TlbTlsCache {
    std::array<TlbWay, 2> ways{};
};

TlbTlsCache& GetTlbTlsCache() noexcept {
    thread_local TlbTlsCache cache;
    return cache;
}

} // namespace

bool MemoryManager::IsShuttingDown() const {
    return system.IsShuttingDown();
}

using Tegra::Memory::GuestMemoryFlags;

std::atomic<size_t> MemoryManager::unique_identifier_generator{};

MemoryManager::MemoryManager(Core::System& system_, MaxwellDeviceMemoryManager& memory_, u64 address_space_bits_, GPUVAddr split_address_, u64 big_page_bits_, u64 page_bits_)
    : system{system_}, memory{memory_}, address_space_bits{address_space_bits_}
    , split_address{split_address_}, page_bits{page_bits_}, big_page_bits{big_page_bits_}
    , entries{}, big_entries{}
    , page_table{address_space_bits, address_space_bits + page_bits - 38, page_bits != big_page_bits ? page_bits : 0}
    , kind_map{PTEKind::INVALID}, unique_identifier{unique_identifier_generator.fetch_add(1, std::memory_order_acq_rel)}
    , accumulator{}
{
    address_space_size = 1ULL << address_space_bits;
    page_size = 1ULL << page_bits;
    page_mask = page_size - 1ULL;
    big_page_size = 1ULL << big_page_bits;
    big_page_mask = big_page_size - 1ULL;
    // S2-GPU-03: Guard flat linear tables against >40-bit (49-bit T239) OOM explosions;
    // multi-level page_table handles full address_space_bits sparsely while flat tables stay <= 40-bit.
    const u64 flat_as_bits = (std::min)(address_space_bits, u64{40});
    const u64 page_table_bits = flat_as_bits - page_bits;
    const u64 big_page_table_bits = flat_as_bits - big_page_bits;
    const u64 page_table_size = 1ULL << page_table_bits;
    const u64 big_page_table_size = 1ULL << big_page_table_bits;
    page_table_mask = page_table_size - 1;
    big_page_table_mask = big_page_table_size - 1;

    big_entries_size = big_page_table_size / 32;
    big_entries = std::make_unique<std::atomic<u64>[]>(big_entries_size);
    big_page_table_dev.ResizeAndClear(big_page_table_size);
    big_page_continuous_size = big_page_table_size / continuous_bits;
    big_page_continuous = std::make_unique<std::atomic<u64>[]>(big_page_continuous_size);
    entries_size = page_table_size / 32;
    entries = std::make_unique<std::atomic<u64>[]>(entries_size);
}

MemoryManager::MemoryManager(Core::System& system_, u64 address_space_bits_, GPUVAddr split_address_, u64 big_page_bits_, u64 page_bits_)
    : MemoryManager(system_, system_.Host1x().MemoryManager(), address_space_bits_, split_address_, big_page_bits_, page_bits_)
{}

void MemoryManager::SetNativeSyncpointShim(GPUVAddr address) {
    native_syncpoint_shim.store(address, std::memory_order_release);
}

MemoryManager::~MemoryManager() = default;

MemoryManager::EntryType MemoryManager::GetEntry(size_t position, bool is_big_page) const {
    if (is_big_page) {
        position = position >> big_page_bits;
        const size_t idx = position / 32;
        if (idx >= big_entries_size) [[unlikely]] {
            return EntryType::Free;
        }
        const u64 entry_mask = big_entries[idx].load(std::memory_order_relaxed);
        const size_t sub_index = position % 32;
        return static_cast<EntryType>((entry_mask >> (2 * sub_index)) & 0x03ULL);
    } else {
        position = position >> page_bits;
        const size_t idx = position / 32;
        if (idx >= entries_size) [[unlikely]] {
            return EntryType::Free;
        }
        const u64 entry_mask = entries[idx].load(std::memory_order_relaxed);
        const size_t sub_index = position % 32;
        return static_cast<EntryType>((entry_mask >> (2 * sub_index)) & 0x03ULL);
    }
}

void MemoryManager::SetEntry(size_t position, MemoryManager::EntryType entry, bool is_big_page) {
    if (is_big_page) {
        position = position >> big_page_bits;
        const size_t idx = position / 32;
        if (idx >= big_entries_size) [[unlikely]] {
            return;
        }
        const u64 entry_mask = big_entries[idx].load(std::memory_order_relaxed);
        const size_t sub_index = position % 32;
        big_entries[idx].store(
            (~(3ULL << sub_index * 2) & entry_mask) | (static_cast<u64>(entry) << sub_index * 2),
            std::memory_order_relaxed);
    } else {
        position = position >> page_bits;
        const size_t idx = position / 32;
        if (idx >= entries_size) [[unlikely]] {
            return;
        }
        const u64 entry_mask = entries[idx].load(std::memory_order_relaxed);
        const size_t sub_index = position % 32;
        entries[idx].store(
            (~(3ULL << sub_index * 2) & entry_mask) | (static_cast<u64>(entry) << sub_index * 2),
            std::memory_order_relaxed);
    }
}

PTEKind MemoryManager::GetPageKind(GPUVAddr gpu_addr) const {
    std::unique_lock<std::mutex> lock(guard);
    return kind_map.GetValueAt(gpu_addr);
}

inline bool MemoryManager::IsBigPageContinuous(size_t big_page_index) const {
    const size_t idx = big_page_index / continuous_bits;
    if (idx >= big_page_continuous_size) [[unlikely]] {
        return false;
    }
    const u64 entry_mask = big_page_continuous[idx].load(std::memory_order_relaxed);
    const size_t sub_index = big_page_index % continuous_bits;
    return ((entry_mask >> sub_index) & 0x1ULL) != 0;
}

inline void MemoryManager::SetBigPageContinuous(size_t big_page_index, bool value) {
    const size_t idx = big_page_index / continuous_bits;
    if (idx >= big_page_continuous_size) [[unlikely]] {
        return;
    }
    const u64 continuous_mask = big_page_continuous[idx].load(std::memory_order_relaxed);
    const size_t sub_index = big_page_index % continuous_bits;
    big_page_continuous[idx].store(
        (~(1ULL << sub_index) & continuous_mask) | (value ? 1ULL << sub_index : 0),
        std::memory_order_relaxed);
}

template <typename Func>
auto MemoryManager::WithStablePageTables(Func&& func) const {
    for (;;) {
        const u64 gen1 = tlb_generation.load(std::memory_order_acquire);
        if ((gen1 & 1ULL) != 0) [[unlikely]] {
            std::this_thread::yield();
            continue;
        }
        if constexpr (std::is_void_v<decltype(func())>) {
            func();
            std::atomic_thread_fence(std::memory_order_acquire);
            if (tlb_generation.load(std::memory_order_acquire) == gen1) [[likely]] {
                return;
            }
        } else {
            auto result = func();
            std::atomic_thread_fence(std::memory_order_acquire);
            if (tlb_generation.load(std::memory_order_acquire) == gen1) [[likely]] {
                return result;
            }
        }
    }
}

void MemoryManager::FlushDirtyRanges(const DirtyRangeList& dirty_ranges) const {
    for (const auto& [dirty_start, dirty_size] : dirty_ranges) {
        rasterizer->ModifyGPUMemory(unique_identifier, dirty_start, dirty_size);
    }
}

void MemoryManager::PageTableOpLocked(GPUVAddr gpu_addr, [[maybe_unused]] DAddr dev_addr, size_t size, PTEKind kind, MemoryManager::EntryType entry_type, DirtyRangeList& dirty_ranges) {
    [[maybe_unused]] u64 remaining_size{size};
    if (entry_type == EntryType::Mapped) {
        page_table.ReserveRange(gpu_addr, size);
    }
    bool has_dirty = false;
    GPUVAddr dirty_start = 0;
    u64 dirty_size = 0;
    const auto flush_dirty = [&]() {
        if (has_dirty) {
            dirty_ranges.emplace_back(dirty_start, dirty_size);
            has_dirty = false;
            dirty_size = 0;
        }
    };
    for (u64 offset{}; offset < size; offset += page_size) {
        const GPUVAddr current_gpu_addr = gpu_addr + offset;
        [[maybe_unused]] const auto current_entry_type = GetEntry(current_gpu_addr, false);
        bool changed = (current_entry_type != entry_type);
        if (entry_type == EntryType::Mapped) {
            const DAddr current_dev_addr = dev_addr + offset;
            const auto index = PageEntryIndex(current_gpu_addr, false);
            const u32 sub_value = static_cast<u32>(current_dev_addr >> cpu_page_bits);
            if (current_entry_type == EntryType::Mapped && page_table[index] != sub_value) {
                changed = true;
            }
            page_table[index] = sub_value;
            std::atomic_thread_fence(std::memory_order_release);
        }
        SetEntry(current_gpu_addr, entry_type, false);
        if (changed) {
            if (has_dirty && dirty_start + dirty_size == current_gpu_addr) {
                dirty_size += page_size;
            } else {
                flush_dirty();
                has_dirty = true;
                dirty_start = current_gpu_addr;
                dirty_size = page_size;
            }
        } else if (has_dirty) {
            flush_dirty();
        }
        remaining_size -= page_size;
    }
    kind_map.Map(gpu_addr, gpu_addr + size, kind);
    flush_dirty();
}

void MemoryManager::BigPageTableOpLocked(GPUVAddr gpu_addr, [[maybe_unused]] DAddr dev_addr, size_t size, PTEKind kind, MemoryManager::EntryType entry_type, DirtyRangeList& dirty_ranges) {
    [[maybe_unused]] u64 remaining_size{size};
    bool has_dirty = false;
    GPUVAddr dirty_start = 0;
    u64 dirty_size = 0;
    const auto flush_dirty = [&]() {
        if (has_dirty) {
            dirty_ranges.emplace_back(dirty_start, dirty_size);
            has_dirty = false;
            dirty_size = 0;
        }
    };
    for (u64 offset{}; offset < size; offset += big_page_size) {
        const GPUVAddr current_gpu_addr = gpu_addr + offset;
        [[maybe_unused]] const auto current_entry_type = GetEntry(current_gpu_addr, true);
        bool changed = (current_entry_type != entry_type);
        if (entry_type == EntryType::Mapped) {
            const DAddr current_dev_addr = dev_addr + offset;
            const auto index = PageEntryIndex(current_gpu_addr, true);
            const u32 sub_value = static_cast<u32>(current_dev_addr >> cpu_page_bits);
            if (current_entry_type == EntryType::Mapped && big_page_table_dev[index] != sub_value) {
                changed = true;
            }
            big_page_table_dev.Set(index, sub_value);
            const bool is_continuous = ([&] {
                uintptr_t base_ptr{
                    reinterpret_cast<uintptr_t>(memory.GetPointer<u8>(current_dev_addr))};
                if (base_ptr == 0) {
                    return false;
                }
                for (DAddr start_cpu = current_dev_addr + page_size;
                     start_cpu < current_dev_addr + big_page_size; start_cpu += page_size) {
                    base_ptr += page_size;
                    auto next_ptr = reinterpret_cast<uintptr_t>(memory.GetPointer<u8>(start_cpu));
                    if (next_ptr == 0 || base_ptr != next_ptr) {
                        return false;
                    }
                }
                return true;
            })();
            SetBigPageContinuous(index, is_continuous);
            std::atomic_thread_fence(std::memory_order_release);
        }
        SetEntry(current_gpu_addr, entry_type, true);
        if (changed) {
            if (has_dirty && dirty_start + dirty_size == current_gpu_addr) {
                dirty_size += big_page_size;
            } else {
                flush_dirty();
                has_dirty = true;
                dirty_start = current_gpu_addr;
                dirty_size = big_page_size;
            }
        } else if (has_dirty) {
            flush_dirty();
        }
        remaining_size -= big_page_size;
    }
    kind_map.Map(gpu_addr, gpu_addr + size, kind);
    flush_dirty();
}

GPUVAddr MemoryManager::PageTableOp(GPUVAddr gpu_addr, [[maybe_unused]] DAddr dev_addr, size_t size, PTEKind kind, MemoryManager::EntryType entry_type) {
    DirtyRangeList dirty_ranges;
    {
        std::unique_lock<std::mutex> lock(guard);
        tlb_generation.fetch_add(1, std::memory_order_acq_rel);
        SCOPE_EXIT {
            tlb_generation.fetch_add(1, std::memory_order_release);
        };
        PageTableOpLocked(gpu_addr, dev_addr, size, kind, entry_type, dirty_ranges);
    }
    FlushDirtyRanges(dirty_ranges);
    return gpu_addr;
}

GPUVAddr MemoryManager::BigPageTableOp(GPUVAddr gpu_addr, [[maybe_unused]] DAddr dev_addr, size_t size, PTEKind kind, MemoryManager::EntryType entry_type) {
    DirtyRangeList dirty_ranges;
    {
        std::unique_lock<std::mutex> lock(guard);
        tlb_generation.fetch_add(1, std::memory_order_acq_rel);
        SCOPE_EXIT {
            tlb_generation.fetch_add(1, std::memory_order_release);
        };
        BigPageTableOpLocked(gpu_addr, dev_addr, size, kind, entry_type, dirty_ranges);
    }
    FlushDirtyRanges(dirty_ranges);
    return gpu_addr;
}

void MemoryManager::BindRasterizer(VideoCore::RasterizerInterface* rasterizer_) {
    rasterizer = rasterizer_;
}

GPUVAddr MemoryManager::Map(GPUVAddr gpu_addr, DAddr dev_addr, std::size_t size, PTEKind kind, bool is_big_pages) {
    if (is_big_pages)
        return BigPageTableOp(gpu_addr, dev_addr, size, kind, EntryType::Mapped);
    return PageTableOp(gpu_addr, dev_addr, size, kind, EntryType::Mapped);
}

GPUVAddr MemoryManager::MapSparse(GPUVAddr gpu_addr, std::size_t size, bool is_big_pages) {
    if (is_big_pages)
        return BigPageTableOp(gpu_addr, 0, size, PTEKind::INVALID, EntryType::Reserved);
    return PageTableOp(gpu_addr, 0, size, PTEKind::INVALID, EntryType::Reserved);
}

void MemoryManager::Unmap(GPUVAddr gpu_addr, std::size_t size) {
    if (size == 0) {
        return;
    }
    boost::container::small_vector<std::pair<DAddr, std::size_t>, 32> unmap_ranges;
    {
        std::unique_lock<std::mutex> lock(guard);
        GetSubmappedRangeImpl<false>(gpu_addr, size, unmap_ranges);
    }

    for (const auto& [map_addr, map_size] : unmap_ranges) {
        rasterizer->UnmapMemory(map_addr, map_size);
    }

    DirtyRangeList dirty_ranges;
    {
        std::unique_lock<std::mutex> lock(guard);
        tlb_generation.fetch_add(1, std::memory_order_acq_rel);
        SCOPE_EXIT {
            tlb_generation.fetch_add(1, std::memory_order_release);
        };
        BigPageTableOpLocked(gpu_addr, 0, size, PTEKind::INVALID, EntryType::Free, dirty_ranges);
        PageTableOpLocked(gpu_addr, 0, size, PTEKind::INVALID, EntryType::Free, dirty_ranges);
    }
    FlushDirtyRanges(dirty_ranges);
}

std::optional<DAddr> MemoryManager::GpuToCpuAddress(GPUVAddr gpu_addr) const {
    if (!IsWithinGPUAddressRange(gpu_addr)) [[unlikely]] {
        return std::nullopt;
    }

    const u64 gen = tlb_generation.load(std::memory_order_acquire);
    auto& tls = GetTlbTlsCache();
    if ((gen & 1ULL) == 0) [[likely]] {
        auto& w0 = tls.ways[0];
        if (w0.mm_id == unique_identifier && w0.gen == gen &&
            (gpu_addr & ~w0.page_mask) == w0.gpu_page) [[likely]] {
            return w0.dev_page + (gpu_addr & w0.page_mask);
        }
        auto& w1 = tls.ways[1];
        if (w1.mm_id == unique_identifier && w1.gen == gen &&
            (gpu_addr & ~w1.page_mask) == w1.gpu_page) {
            std::swap(w0, w1);
            return w0.dev_page + (gpu_addr & w0.page_mask);
        }
    }

    for (;;) {
        const u64 gen1 = tlb_generation.load(std::memory_order_acquire);
        if ((gen1 & 1ULL) != 0) [[unlikely]] {
            std::this_thread::yield();
            continue;
        }
        GPUVAddr used_mask{};
        DAddr dev_addr_base{};
        bool mapped = true;
        if (GetEntry(gpu_addr, true) != EntryType::Mapped) [[unlikely]] {
            if (GetEntry(gpu_addr, false) != EntryType::Mapped) {
                mapped = false;
            } else {
                used_mask = page_mask;
                dev_addr_base = DAddr(page_table[PageEntryIndex(gpu_addr, false)]) << cpu_page_bits;
            }
        } else {
            used_mask = big_page_mask;
            dev_addr_base = DAddr(big_page_table_dev[PageEntryIndex(gpu_addr, true)]) << cpu_page_bits;
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        const u64 gen2 = tlb_generation.load(std::memory_order_acquire);
        if (gen1 != gen2) [[unlikely]] {
            continue;
        }
        if (!mapped) {
            return std::nullopt;
        }
        tls.ways[1] = tls.ways[0];
        tls.ways[0] = TlbWay{
            .mm_id = unique_identifier,
            .gen = gen1,
            .page_mask = used_mask,
            .gpu_page = gpu_addr & ~used_mask,
            .dev_page = dev_addr_base,
        };
        return dev_addr_base + (gpu_addr & used_mask);
    }
}

std::optional<DAddr> MemoryManager::GpuToCpuAddress(GPUVAddr addr, std::size_t size) const {
    size_t page_index{addr >> page_bits};
    const size_t page_last{(addr + size + page_size - 1) >> page_bits};
    while (page_index < page_last) {
        const auto page_addr{GpuToCpuAddress(page_index << page_bits)};
        if (page_addr) {
            return page_addr;
        }
        ++page_index;
    }
    return std::nullopt;
}

template <typename T>
T MemoryManager::Read(GPUVAddr addr) const {
    if constexpr (sizeof(T) == sizeof(u32)) {
        const auto shim = native_syncpoint_shim.load(std::memory_order_acquire);
        if (shim && addr >= shim && addr - shim < 192 * sizeof(u32) &&
            Common::IsAligned(addr - shim, sizeof(u32))) {
            return static_cast<T>(system.Host1x().GetSyncpointManager().GetGuestSyncpointValue(
                static_cast<u32>((addr - shim) / sizeof(u32))));
        }
    }

    if (auto page_pointer{GetPointer(addr)}; page_pointer) {
        // NOTE: Avoid adding any extra logic to this fast-path block
        T value;
        std::memcpy(&value, page_pointer, sizeof(T));
        return value;
    }

    LOG_WARNING(HW_GPU, "Unmapped GPU read at addr={:#x}", addr);

    return {};
}

template <typename T>
void MemoryManager::Write(GPUVAddr addr, T data) {
    if (auto page_pointer{GetPointer(addr)}; page_pointer) {
        // NOTE: Avoid adding any extra logic to this fast-path block
        std::memcpy(page_pointer, &data, sizeof(T));
        return;
    }
    Tegra::Nx2BackSparseWrite(addr, sizeof(T));
    if (auto page_pointer{GetPointer(addr)}; page_pointer) {
        std::memcpy(page_pointer, &data, sizeof(T));
        return;
    }

    LOG_WARNING(HW_GPU, "Unmapped GPU write at addr={:#x}", addr);
}

template u8 MemoryManager::Read<u8>(GPUVAddr addr) const;
template u16 MemoryManager::Read<u16>(GPUVAddr addr) const;
template u32 MemoryManager::Read<u32>(GPUVAddr addr) const;
template u64 MemoryManager::Read<u64>(GPUVAddr addr) const;
template void MemoryManager::Write<u8>(GPUVAddr addr, u8 data);
template void MemoryManager::Write<u16>(GPUVAddr addr, u16 data);
template void MemoryManager::Write<u32>(GPUVAddr addr, u32 data);
template void MemoryManager::Write<u64>(GPUVAddr addr, u64 data);

u8* MemoryManager::GetPointer(GPUVAddr gpu_addr) {
    const auto address{GpuToCpuAddress(gpu_addr)};
    if (!address) {
        return {};
    }

    return memory.GetPointer<u8>(*address);
}

const u8* MemoryManager::GetPointer(GPUVAddr gpu_addr) const {
    const auto address{GpuToCpuAddress(gpu_addr)};
    if (!address) {
        return {};
    }

    return memory.GetPointer<u8>(*address);
}

#if defined(_MSC_VER) && !defined(__clang__) // no need for gcc / clang but msvc's compiler is more conservative with inlining.
#pragma inline_recursion(on)
#endif

template <typename FuncMapped, typename FuncReserved, typename FuncUnmapped>
inline void MemoryManager::MemoryOperation(GPUVAddr gpu_src_addr, std::size_t size, bool is_big_page, FuncMapped&& func_mapped, FuncReserved&& func_reserved, FuncUnmapped&& func_unmapped) const {
    using FuncMappedReturn =
        typename std::invoke_result<FuncMapped, std::size_t, std::size_t, std::size_t>::type;
    using FuncReservedReturn =
        typename std::invoke_result<FuncReserved, std::size_t, std::size_t, std::size_t>::type;
    using FuncUnmappedReturn =
        typename std::invoke_result<FuncUnmapped, std::size_t, std::size_t, std::size_t>::type;
    static constexpr bool BOOL_BREAK_MAPPED = std::is_same_v<FuncMappedReturn, bool>;
    static constexpr bool BOOL_BREAK_RESERVED = std::is_same_v<FuncReservedReturn, bool>;
    static constexpr bool BOOL_BREAK_UNMAPPED = std::is_same_v<FuncUnmappedReturn, bool>;
    u64 used_page_size;
    u64 used_page_mask;
    u64 used_page_bits;
    if (is_big_page) {
        used_page_size = big_page_size;
        used_page_mask = big_page_mask;
        used_page_bits = big_page_bits;
    } else {
        used_page_size = page_size;
        used_page_mask = page_mask;
        used_page_bits = page_bits;
    }
    std::size_t remaining_size{size};
    std::size_t page_index{gpu_src_addr >> used_page_bits};
    std::size_t page_offset{gpu_src_addr & used_page_mask};
    GPUVAddr current_address = gpu_src_addr;

    while (remaining_size > 0) {
        const std::size_t copy_amount{
            (std::min)(static_cast<std::size_t>(used_page_size) - page_offset, remaining_size)};
        auto entry = GetEntry(current_address, is_big_page);
        if (entry == EntryType::Mapped) [[likely]] {
            if constexpr (BOOL_BREAK_MAPPED) {
                if (func_mapped(page_index, page_offset, copy_amount)) {
                    return;
                }
            } else {
                func_mapped(page_index, page_offset, copy_amount);
            }

        } else if (entry == EntryType::Reserved) {
            if constexpr (BOOL_BREAK_RESERVED) {
                if (func_reserved(page_index, page_offset, copy_amount)) {
                    return;
                }
            } else {
                func_reserved(page_index, page_offset, copy_amount);
            }

        } else [[unlikely]] {
            if constexpr (BOOL_BREAK_UNMAPPED) {
                if (func_unmapped(page_index, page_offset, copy_amount)) {
                    return;
                }
            } else {
                func_unmapped(page_index, page_offset, copy_amount);
            }
        }
        page_index++;
        page_offset = 0;
        remaining_size -= copy_amount;
        current_address += copy_amount;
    }
}

bool MemoryManager::IsSingleContinuousPage(GPUVAddr gpu_addr, std::size_t size) const {
    if (size == 0) {
        return true;
    }
    if ((gpu_addr & Core::DEVICE_PAGEMASK) + size <= Core::DEVICE_PAGESIZE) {
        return true;
    }
    if ((gpu_addr & big_page_mask) + size <= big_page_size) {
        return WithStablePageTables([&] {
            if (GetEntry(gpu_addr, true) == EntryType::Mapped) {
                return IsBigPageContinuous(gpu_addr >> big_page_bits);
            }
            return false;
        });
    }
    return false;
}

void MemoryManager::ReadBlockImpl(GPUVAddr gpu_src_addr, void* dest_buffer, std::size_t size, [[maybe_unused]] VideoCommon::CacheType which, bool unsafe) const {
    if (unsafe && size > 0 && IsSingleContinuousPage(gpu_src_addr, size)) [[likely]] {
        if (const auto dev_addr = GpuToCpuAddress(gpu_src_addr)) {
            if (const u8* physical = memory.GetPointer<u8>(*dev_addr)) [[likely]] {
                std::memcpy(dest_buffer, physical, size);
                return;
            }
        }
    }
    auto set_to_zero = [&]([[maybe_unused]] std::size_t page_index, [[maybe_unused]] std::size_t offset, std::size_t copy_amount) {
        std::memset(dest_buffer, 0, copy_amount);
        dest_buffer = static_cast<u8*>(dest_buffer) + copy_amount;
    };
    auto mapped_normal = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
        const DAddr dev_addr_base = (DAddr(page_table[page_index]) << cpu_page_bits) + offset;
        if (!unsafe) {
            rasterizer->FlushRegion(dev_addr_base, copy_amount, which);
        }
        u8* physical = memory.GetPointer<u8>(dev_addr_base);
        if (!physical) [[unlikely]] {
            std::memset(dest_buffer, 0, copy_amount);
        } else {
            std::memcpy(dest_buffer, physical, copy_amount);
        }
        dest_buffer = static_cast<u8*>(dest_buffer) + copy_amount;
    };
    auto mapped_big = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
        const DAddr dev_addr_base = (DAddr(big_page_table_dev[page_index]) << cpu_page_bits) + offset;
        if (!unsafe) {
            rasterizer->FlushRegion(dev_addr_base, copy_amount, which);
        }
        if (!IsBigPageContinuous(page_index)) [[unlikely]] {
            memory.ReadBlockUnsafe(dev_addr_base, dest_buffer, copy_amount);
        } else {
            u8* physical = memory.GetPointer<u8>(dev_addr_base);
            if (!physical) [[unlikely]] {
                std::memset(dest_buffer, 0, copy_amount);
            } else {
                std::memcpy(dest_buffer, physical, copy_amount);
            }
        }
        dest_buffer = static_cast<u8*>(dest_buffer) + copy_amount;
    };
    auto read_short_pages = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
        GPUVAddr base = (page_index << big_page_bits) + offset;
        MemoryOperation(base, copy_amount, false, mapped_normal, set_to_zero, set_to_zero);
    };
    MemoryOperation(gpu_src_addr, size, true, mapped_big, set_to_zero, read_short_pages);
}

void MemoryManager::ReadBlock(GPUVAddr gpu_src_addr, void* dest_buffer, std::size_t size, VideoCommon::CacheType which) const {
    ReadBlockImpl(gpu_src_addr, dest_buffer, size, which, false);
}

void MemoryManager::ReadBlockUnsafe(GPUVAddr gpu_src_addr, void* dest_buffer, const std::size_t size) const {
    ReadBlockImpl(gpu_src_addr, dest_buffer, size, VideoCommon::CacheType::None, true);
}

void MemoryManager::ReadWordsUnsafe(GPUVAddr gpu_src_addr, u32* dest, std::size_t count) const {
    const std::size_t size = count * sizeof(u32);
    if (size == 0) {
        return;
    }
    const auto shim = native_syncpoint_shim.load(std::memory_order_acquire);
    constexpr std::size_t num_shim_syncpoints = 192;
    if (shim && gpu_src_addr < shim + num_shim_syncpoints * sizeof(u32) && gpu_src_addr + size > shim) {
        for (std::size_t i = 0; i < count; ++i) {
            dest[i] = Read<u32>(gpu_src_addr + i * sizeof(u32));
        }
        return;
    }
    if (IsSingleContinuousPage(gpu_src_addr, size)) [[likely]] {
        if (const auto dev_addr = GpuToCpuAddress(gpu_src_addr)) {
            if (const u8* physical = memory.GetPointer<u8>(*dev_addr)) [[likely]] {
                std::memcpy(dest, physical, size);
                return;
            }
        }
    }
    ReadBlockUnsafe(gpu_src_addr, dest, size);
}

void MemoryManager::WriteBlockImpl(GPUVAddr gpu_dest_addr, const void* src_buffer, std::size_t size, [[maybe_unused]] VideoCommon::CacheType which, bool unsafe) {
    Tegra::Nx2BackSparseWrite(gpu_dest_addr, size);
    if (unsafe && size > 0 && IsSingleContinuousPage(gpu_dest_addr, size)) [[likely]] {
        if (const auto dev_addr = GpuToCpuAddress(gpu_dest_addr)) {
            if (u8* physical = memory.GetPointer<u8>(*dev_addr)) [[likely]] {
                std::memcpy(physical, src_buffer, size);
                return;
            }
        }
    }
    auto just_advance = [&]([[maybe_unused]] std::size_t page_index, [[maybe_unused]] std::size_t offset, std::size_t copy_amount) {
        src_buffer = static_cast<const u8*>(src_buffer) + copy_amount;
    };
    auto mapped_normal = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
        const DAddr dev_addr_base = (DAddr(page_table[page_index]) << cpu_page_bits) + offset;
        if (!unsafe) {
            rasterizer->InvalidateRegion(dev_addr_base, copy_amount, which);
        }
        u8* physical = memory.GetPointer<u8>(dev_addr_base);
        if (physical) [[likely]] {
            std::memcpy(physical, src_buffer, copy_amount);
        }
        src_buffer = static_cast<const u8*>(src_buffer) + copy_amount;
    };
    auto mapped_big = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
        const DAddr dev_addr_base = (DAddr(big_page_table_dev[page_index]) << cpu_page_bits) + offset;
        if (!unsafe) {
            rasterizer->InvalidateRegion(dev_addr_base, copy_amount, which);
        }
        if (!IsBigPageContinuous(page_index)) [[unlikely]] {
            memory.WriteBlockUnsafe(dev_addr_base, src_buffer, copy_amount);
        } else {
            u8* physical = memory.GetPointer<u8>(dev_addr_base);
            if (physical) [[likely]] {
                std::memcpy(physical, src_buffer, copy_amount);
            }
        }
        src_buffer = static_cast<const u8*>(src_buffer) + copy_amount;
    };
    auto write_short_pages = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
        GPUVAddr base = (page_index << big_page_bits) + offset;
        MemoryOperation(base, copy_amount, false, mapped_normal, just_advance, just_advance);
    };
    MemoryOperation(gpu_dest_addr, size, true, mapped_big, just_advance, write_short_pages);
}

void MemoryManager::WriteBlock(GPUVAddr gpu_dest_addr, const void* src_buffer, std::size_t size, VideoCommon::CacheType which) {
    WriteBlockImpl(gpu_dest_addr, src_buffer, size, which, false);
}

void MemoryManager::WriteBlockUnsafe(GPUVAddr gpu_dest_addr, const void* src_buffer, std::size_t size) {
    WriteBlockImpl(gpu_dest_addr, src_buffer, size, VideoCommon::CacheType::None, true);
}

void MemoryManager::WriteBlockCached(GPUVAddr gpu_dest_addr, const void* src_buffer, std::size_t size) {
    WriteBlockImpl(gpu_dest_addr, src_buffer, size, VideoCommon::CacheType::None, true);
    accumulator.Add(gpu_dest_addr, size);
}

void MemoryManager::FlushRegion(GPUVAddr gpu_addr, size_t size,
                                VideoCommon::CacheType which) const {
    auto do_nothing = [&]([[maybe_unused]] std::size_t page_index,
                          [[maybe_unused]] std::size_t offset,
                          [[maybe_unused]] std::size_t copy_amount) {};

    auto mapped_normal = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
        const DAddr dev_addr_base = (DAddr(page_table[page_index]) << cpu_page_bits) + offset;
        rasterizer->FlushRegion(dev_addr_base, copy_amount, which);
    };
    auto mapped_big = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
        const DAddr dev_addr_base = (DAddr(big_page_table_dev[page_index]) << cpu_page_bits) + offset;
        rasterizer->FlushRegion(dev_addr_base, copy_amount, which);
    };
    auto flush_short_pages = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
        GPUVAddr base = (page_index << big_page_bits) + offset;
        MemoryOperation(base, copy_amount, false, mapped_normal, do_nothing, do_nothing);
    };
    MemoryOperation(gpu_addr, size, true, mapped_big, do_nothing, flush_short_pages);
}

bool MemoryManager::IsMemoryDirty(GPUVAddr gpu_addr, size_t size,
                                  VideoCommon::CacheType which) const {
    bool result = false;
    auto do_nothing = [&]([[maybe_unused]] std::size_t page_index,
                          [[maybe_unused]] std::size_t offset,
                          [[maybe_unused]] std::size_t copy_amount) { return false; };

    auto mapped_normal = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
        const DAddr dev_addr_base =
            (static_cast<DAddr>(page_table[page_index]) << cpu_page_bits) + offset;
        result |= rasterizer->MustFlushRegion(dev_addr_base, copy_amount, which);
        return result;
    };
    auto mapped_big = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
        const DAddr dev_addr_base =
            (static_cast<DAddr>(big_page_table_dev[page_index]) << cpu_page_bits) + offset;
        result |= rasterizer->MustFlushRegion(dev_addr_base, copy_amount, which);
        return result;
    };
    auto check_short_pages = [&](std::size_t page_index, std::size_t offset,
                                 std::size_t copy_amount) {
        GPUVAddr base = (page_index << big_page_bits) + offset;
        MemoryOperation(base, copy_amount, false, mapped_normal, do_nothing, do_nothing);
        return result;
    };
    MemoryOperation(gpu_addr, size, true, mapped_big, do_nothing, check_short_pages);
    return result;
}

size_t MemoryManager::MaxContinuousRange(GPUVAddr gpu_addr, size_t size) const {
    return WithStablePageTables([&] {
        std::optional<DAddr> old_page_addr{};
        size_t range_so_far = 0;
        bool result{false};
        auto fail = [&]([[maybe_unused]] std::size_t page_index, [[maybe_unused]] std::size_t offset,
                        std::size_t copy_amount) {
            result = true;
            return true;
        };
        auto short_check = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
            const DAddr dev_addr_base =
                (static_cast<DAddr>(page_table[page_index]) << cpu_page_bits) + offset;
            if (old_page_addr && *old_page_addr != dev_addr_base) {
                result = true;
                return true;
            }
            range_so_far += copy_amount;
            old_page_addr = {dev_addr_base + copy_amount};
            return false;
        };
        auto big_check = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
            const DAddr dev_addr_base =
                (static_cast<DAddr>(big_page_table_dev[page_index]) << cpu_page_bits) + offset;
            if (old_page_addr && *old_page_addr != dev_addr_base) {
                return true;
            }
            range_so_far += copy_amount;
            old_page_addr = {dev_addr_base + copy_amount};
            return false;
        };
        auto check_short_pages = [&](std::size_t page_index, std::size_t offset,
                                     std::size_t copy_amount) {
            GPUVAddr base = (page_index << big_page_bits) + offset;
            MemoryOperation(base, copy_amount, false, short_check, fail, fail);
            return result;
        };
        MemoryOperation(gpu_addr, size, true, big_check, fail, check_short_pages);
        return range_so_far;
    });
}

size_t MemoryManager::GetMemoryLayoutSize(GPUVAddr gpu_addr, size_t max_size) const {
    std::unique_lock<std::mutex> lock(guard);
    return kind_map.GetContinuousSizeFrom(gpu_addr);
}

void MemoryManager::InvalidateRegion(GPUVAddr gpu_addr, size_t size,
                                     VideoCommon::CacheType which) const {
    auto do_nothing = [&]([[maybe_unused]] std::size_t page_index,
                          [[maybe_unused]] std::size_t offset,
                          [[maybe_unused]] std::size_t copy_amount) {};

    auto mapped_normal = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
        const DAddr dev_addr_base = (DAddr(page_table[page_index]) << cpu_page_bits) + offset;
        rasterizer->InvalidateRegion(dev_addr_base, copy_amount, which);
    };
    auto mapped_big = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
        const DAddr dev_addr_base = (DAddr(big_page_table_dev[page_index]) << cpu_page_bits) + offset;
        rasterizer->InvalidateRegion(dev_addr_base, copy_amount, which);
    };
    auto invalidate_short_pages = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
        GPUVAddr base = (page_index << big_page_bits) + offset;
        MemoryOperation(base, copy_amount, false, mapped_normal, do_nothing, do_nothing);
    };
    MemoryOperation(gpu_addr, size, true, mapped_big, do_nothing, invalidate_short_pages);
}

void MemoryManager::CopyBlock(GPUVAddr gpu_dest_addr, GPUVAddr gpu_src_addr, std::size_t size,
                              VideoCommon::CacheType which) {
    Tegra::Memory::GpuGuestMemoryScoped<u8, GuestMemoryFlags::SafeReadWrite> data(
        *this, gpu_src_addr, size);
    data.SetAddressAndSize(gpu_dest_addr, size);
    FlushRegion(gpu_dest_addr, size, which);
}

bool MemoryManager::IsGranularRange(GPUVAddr gpu_addr, std::size_t size) const {
    return WithStablePageTables([&] {
        if (GetEntry(gpu_addr, true) == EntryType::Mapped) [[likely]] {
            size_t page_index = gpu_addr >> big_page_bits;
            if (IsBigPageContinuous(page_index)) [[likely]] {
                const std::size_t page{(page_index & big_page_mask) + size};
                return page <= big_page_size;
            }
            const std::size_t page{(gpu_addr & Core::DEVICE_PAGEMASK) + size};
            return page <= Core::DEVICE_PAGESIZE;
        }
        if (GetEntry(gpu_addr, false) != EntryType::Mapped) {
            return false;
        }
        const std::size_t page{(gpu_addr & Core::DEVICE_PAGEMASK) + size};
        return page <= Core::DEVICE_PAGESIZE;
    });
}

bool MemoryManager::IsContinuousRange(GPUVAddr gpu_addr, std::size_t size) const {
    return WithStablePageTables([&] {
        std::optional<DAddr> old_page_addr{};
        bool result{true};
        auto fail = [&]([[maybe_unused]] std::size_t page_index, [[maybe_unused]] std::size_t offset,
                        std::size_t copy_amount) {
            result = false;
            return true;
        };
        auto short_check = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
            const DAddr dev_addr_base =
                (static_cast<DAddr>(page_table[page_index]) << cpu_page_bits) + offset;
            if (old_page_addr && *old_page_addr != dev_addr_base) {
                result = false;
                return true;
            }
            old_page_addr = {dev_addr_base + copy_amount};
            return false;
        };
        auto big_check = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
            const DAddr dev_addr_base =
                (static_cast<DAddr>(big_page_table_dev[page_index]) << cpu_page_bits) + offset;
            if (old_page_addr && *old_page_addr != dev_addr_base) {
                result = false;
                return true;
            }
            old_page_addr = {dev_addr_base + copy_amount};
            return false;
        };
        auto check_short_pages = [&](std::size_t page_index, std::size_t offset,
                                     std::size_t copy_amount) {
            GPUVAddr base = (page_index << big_page_bits) + offset;
            MemoryOperation(base, copy_amount, false, short_check, fail, fail);
            return !result;
        };
        MemoryOperation(gpu_addr, size, true, big_check, fail, check_short_pages);
        return result;
    });
}

bool MemoryManager::IsFullyMappedRange(GPUVAddr gpu_addr, std::size_t size) const {
    if (size == 0) {
        return true;
    }
    if (!IsWithinGPUAddressRange(gpu_addr)) {
        return false;
    }
    return WithStablePageTables([gpu_addr, size, this] {
        GPUVAddr cur_addr = gpu_addr;
        std::size_t cur_size = size;
        if ((cur_addr & big_page_mask) + cur_size <= big_page_size &&
            GetEntry(cur_addr, true) == EntryType::Mapped) [[likely]] {
            return true;
        }
        // Word-level fastpath over big_entries (32 big pages per 64-bit word).
        constexpr u64 AllMappedWord = 0xAAAAAAAAAAAAAAAAULL;
        const std::size_t word_span = static_cast<std::size_t>(big_page_size) * 32;
        while (cur_size >= word_span && (cur_addr & (word_span - 1)) == 0 &&
               cur_addr + word_span <= address_space_size) {
            const size_t idx = (cur_addr >> big_page_bits) / 32;
            if (idx >= big_entries_size ||
                big_entries[idx].load(std::memory_order_relaxed) != AllMappedWord) {
                break;
            }
            cur_addr += word_span;
            cur_size -= word_span;
        }
        if (cur_size == 0) {
            return true;
        }
        bool result{true};
        auto fail = [&]([[maybe_unused]] std::size_t page_index, [[maybe_unused]] std::size_t offset,
                        [[maybe_unused]] std::size_t copy_amount) {
            result = false;
            return true;
        };
        auto pass = [&]([[maybe_unused]] std::size_t page_index, [[maybe_unused]] std::size_t offset,
                        [[maybe_unused]] std::size_t copy_amount) { return false; };
        auto check_short_pages = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
            GPUVAddr base = (page_index << big_page_bits) + offset;
            MemoryOperation(base, copy_amount, false, pass, pass, fail);
            return !result;
        };
        MemoryOperation(cur_addr, cur_size, true, pass, fail, check_short_pages);
        return result;
    });
}

boost::container::small_vector<std::pair<GPUVAddr, std::size_t>, 32>
MemoryManager::GetSubmappedRange(GPUVAddr gpu_addr, std::size_t size) const {
    boost::container::small_vector<std::pair<GPUVAddr, std::size_t>, 32> result{};
    WithStablePageTables([&] {
        result.clear();
        GetSubmappedRangeImpl<true>(gpu_addr, size, result);
    });
    return result;
}

template <bool is_gpu_address>
void MemoryManager::GetSubmappedRangeImpl(GPUVAddr gpu_addr, std::size_t size, boost::container::small_vector<std::pair<std::conditional_t<is_gpu_address, GPUVAddr, DAddr>, std::size_t>, 32>& result)
    const {
    std::optional<std::pair<std::conditional_t<is_gpu_address, GPUVAddr, DAddr>, std::size_t>> last_segment{};
    std::optional<DAddr> old_page_addr{};
    const auto split = [&last_segment, &result]([[maybe_unused]] std::size_t page_index,
                                                [[maybe_unused]] std::size_t offset,
                                                [[maybe_unused]] std::size_t copy_amount) {
        if (last_segment) {
            result.push_back(*last_segment);
            last_segment = std::nullopt;
        }
    };
    const auto extend_size_big = [this, &split, &old_page_addr,
                                  &last_segment](std::size_t page_index, std::size_t offset,
                                                 std::size_t copy_amount) {
        const DAddr dev_addr_base =
            (static_cast<DAddr>(big_page_table_dev[page_index]) << cpu_page_bits) + offset;
        if (old_page_addr) {
            if (*old_page_addr != dev_addr_base) {
                split(0, 0, 0);
            }
        }
        old_page_addr = {dev_addr_base + copy_amount};
        if (!last_segment) {
            if constexpr (is_gpu_address) {
                const GPUVAddr new_base_addr = (page_index << big_page_bits) + offset;
                last_segment = {new_base_addr, copy_amount};
            } else {
                last_segment = {dev_addr_base, copy_amount};
            }
        } else {
            last_segment->second += copy_amount;
        }
    };
    const auto extend_size_short = [this, &split, &old_page_addr,
                                    &last_segment](std::size_t page_index, std::size_t offset,
                                                   std::size_t copy_amount) {
        const DAddr dev_addr_base =
            (static_cast<DAddr>(page_table[page_index]) << cpu_page_bits) + offset;
        if (old_page_addr) {
            if (*old_page_addr != dev_addr_base) {
                split(0, 0, 0);
            }
        }
        old_page_addr = {dev_addr_base + copy_amount};
        if (!last_segment) {
            if constexpr (is_gpu_address) {
                const GPUVAddr new_base_addr = (page_index << page_bits) + offset;
                last_segment = {new_base_addr, copy_amount};
            } else {
                last_segment = {dev_addr_base, copy_amount};
            }
        } else {
            last_segment->second += copy_amount;
        }
    };
    auto do_short_pages = [&](std::size_t page_index, std::size_t offset, std::size_t copy_amount) {
        GPUVAddr base = (page_index << big_page_bits) + offset;
        MemoryOperation(base, copy_amount, false, extend_size_short, split, split);
    };
    MemoryOperation(gpu_addr, size, true, extend_size_big, split, do_short_pages);
    split(0, 0, 0);
}

void MemoryManager::FlushCaching() {
    // Flush from the invalidate accumulator
    boost::container::small_vector<std::pair<DAddr, std::size_t>, 32> flush_stash;
    if (accumulator.InvalidateAll([this, &flush_stash](GPUVAddr addr, size_t size) {
            WithStablePageTables([&] {
                flush_stash.clear();
                GetSubmappedRangeImpl<false>(addr, size, flush_stash);
            });
        })) {
        rasterizer->InnerInvalidation(VideoCommon::FixSmallVectorADL(flush_stash));
    }
}

const u8* MemoryManager::GetSpan(const GPUVAddr src_addr, const std::size_t size) const {
    if (!IsContinuousRange(src_addr, size)) {
        return nullptr;
    }
    auto dev_addr = GpuToCpuAddress(src_addr);
    if (dev_addr) {
        return memory.GetSpan(*dev_addr, size);
    }
    return nullptr;
}

u8* MemoryManager::GetSpan(const GPUVAddr src_addr, const std::size_t size) {
    if (!IsContinuousRange(src_addr, size)) {
        return nullptr;
    }
    auto dev_addr = GpuToCpuAddress(src_addr);
    if (dev_addr) {
        return memory.GetSpan(*dev_addr, size);
    }
    return nullptr;
}

} // namespace Tegra
