// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#ifdef _WIN32

#include <array>
#include <atomic>
#include <iterator>
#include "common/container/unordered_map.h"
#include <boost/icl/separate_interval_set.hpp>
#include <windows.h>
#include "common/dynamic_library.h"

#else // ^^^ Windows ^^^ vvv POSIX vvv

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <array>
#include <boost/icl/interval_set.hpp>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include "common/scope_exit.h"

#if defined(__linux__)
#include <linux/falloc.h>
#include <sys/random.h>
#elif defined(__APPLE__)
#include <sys/types.h>
#include <sys/random.h>
#include <mach/vm_map.h>
#include <mach/mach.h>
#elif defined(__FreeBSD__)
#include <sys/shm.h>
#elif defined(__OPENORBIS__)
#include <orbis/libkernel.h>
#endif

// FreeBSD
#ifndef MAP_NORESERVE
#define MAP_NORESERVE 0
#endif
// Solaris 11 and illumos
#ifndef MAP_ALIGNED_SUPER
#define MAP_ALIGNED_SUPER 0
#endif
// macOS
#ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS MAP_ANON
#endif

#endif // ^^^ POSIX ^^^

#include <algorithm>
#include <atomic>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "common/alignment.h"
#include "common/assert.h"
#include "common/free_region_manager.h"
#include "common/host_memory.h"
#include "common/logging.h"

#if defined(__ANDROID__) && __ANDROID_API__ < 30
#include <sys/syscall.h>
#ifndef MFD_CLOEXEC
#define MFD_CLOEXEC 0x0001U
#endif
static int memfd_create(const char* name, unsigned int flags) {
    return syscall(__NR_memfd_create, name, flags);
}
#endif

namespace Common {

[[maybe_unused]] constexpr size_t PageAlignment = 0x1000;
[[maybe_unused]] constexpr size_t HugePageSize = 0x200000;

#ifdef _WIN32

// Manually imported for MinGW compatibility
#ifndef MEM_RESERVE_PLACEHOLDER
#define MEM_RESERVE_PLACEHOLDER 0x00040000
#endif
#ifndef MEM_REPLACE_PLACEHOLDER
#define MEM_REPLACE_PLACEHOLDER 0x00004000
#endif
#ifndef MEM_COALESCE_PLACEHOLDERS
#define MEM_COALESCE_PLACEHOLDERS 0x00000001
#endif
#ifndef MEM_PRESERVE_PLACEHOLDER
#define MEM_PRESERVE_PLACEHOLDER 0x00000002
#endif

using PFN_CreateFileMapping2 = _Ret_maybenull_ HANDLE(WINAPI*)(
    _In_ HANDLE File, _In_opt_ SECURITY_ATTRIBUTES* SecurityAttributes, _In_ ULONG DesiredAccess,
    _In_ ULONG PageProtection, _In_ ULONG AllocationAttributes, _In_ ULONG64 MaximumSize,
    _In_opt_ PCWSTR Name,
    _Inout_updates_opt_(ParameterCount) MEM_EXTENDED_PARAMETER* ExtendedParameters,
    _In_ ULONG ParameterCount);

using PFN_VirtualAlloc2 = _Ret_maybenull_ PVOID(WINAPI*)(
    _In_opt_ HANDLE Process, _In_opt_ PVOID BaseAddress, _In_ SIZE_T Size,
    _In_ ULONG AllocationType, _In_ ULONG PageProtection,
    _Inout_updates_opt_(ParameterCount) MEM_EXTENDED_PARAMETER* ExtendedParameters,
    _In_ ULONG ParameterCount);

using PFN_MapViewOfFile3 = _Ret_maybenull_ PVOID(WINAPI*)(
    _In_ HANDLE FileMapping, _In_opt_ HANDLE Process, _In_opt_ PVOID BaseAddress,
    _In_ ULONG64 Offset, _In_ SIZE_T ViewSize, _In_ ULONG AllocationType, _In_ ULONG PageProtection,
    _Inout_updates_opt_(ParameterCount) MEM_EXTENDED_PARAMETER* ExtendedParameters,
    _In_ ULONG ParameterCount);

using PFN_UnmapViewOfFile2 = BOOL(WINAPI*)(_In_ HANDLE Process, _In_ PVOID BaseAddress,
                                           _In_ ULONG UnmapFlags);

template <typename T>
static void GetFuncAddress(Common::DynamicLibrary& dll, const char* name, T& pfn) {
    if (!dll.GetSymbol(name, &pfn)) {
        LOG_CRITICAL(HW_Memory, "Failed to load {}", name);
    }
}

class HostMemory::Impl {
public:
    explicit Impl(size_t backing_size_, size_t virtual_size_)
        : backing_size{backing_size_}
        , virtual_size{virtual_size_}
        , process{GetCurrentProcess()}
        , kernelbase_dll("Kernelbase")
    {}

    bool Init() {
        if (!kernelbase_dll.IsOpen()) {
            LOG_CRITICAL(HW_Memory, "Failed to load Kernelbase.dll");
            return false;
        }
        GetFuncAddress(kernelbase_dll, "CreateFileMapping2", pfn_CreateFileMapping2);
        GetFuncAddress(kernelbase_dll, "VirtualAlloc2", pfn_VirtualAlloc2);
        GetFuncAddress(kernelbase_dll, "MapViewOfFile3", pfn_MapViewOfFile3);
        GetFuncAddress(kernelbase_dll, "UnmapViewOfFile2", pfn_UnmapViewOfFile2);

        if (!pfn_CreateFileMapping2 || !pfn_VirtualAlloc2 || !pfn_MapViewOfFile3 || !pfn_UnmapViewOfFile2) {
            LOG_CRITICAL(HW_Memory, "Failed to find functions for virtual allocs");
            return false;
        }

        // Windows: core code accesses guest physical memory through backing_base; use SEC_COMMIT
        // when ample pagefile commit headroom is available, otherwise fall back to sparse
        // SEC_RESERVE with demand-commit VEH so WDDM/Vulkan retains commit headroom.
        MEMORYSTATUSEX mem_status{};
        mem_status.dwLength = sizeof(mem_status);
        const bool have_mem = GlobalMemoryStatusEx(&mem_status) != 0;
        const bool have_commit_headroom =
            have_mem && mem_status.ullAvailPageFile >= backing_size + (8ULL << 30);
        const bool prefer_sparse = !have_commit_headroom;

        if (!prefer_sparse) {
            backing_handle = pfn_CreateFileMapping2(INVALID_HANDLE_VALUE, nullptr,
                                                    FILE_MAP_WRITE | FILE_MAP_READ, PAGE_READWRITE,
                                                    SEC_COMMIT, backing_size, nullptr, nullptr, 0);
        }
        if (backing_handle) {
            backing_block_committed.assign((backing_size + 0xFFFFULL) >> 16, 1U);
        } else {
            if (prefer_sparse) {
                LOG_INFO(HW_Memory, "Using sparse SEC_RESERVE demand-commit for {} MiB backing memory",
                         backing_size >> 20);
            } else {
                LOG_WARNING(HW_Memory,
                            "Failed to commit {} MiB of backing memory, falling back to sparse SEC_RESERVE with demand-commit VEH",
                            backing_size >> 20);
            }
            backing_handle = pfn_CreateFileMapping2(INVALID_HANDLE_VALUE, nullptr,
                                                    FILE_MAP_WRITE | FILE_MAP_READ, PAGE_READWRITE,
                                                    SEC_RESERVE, backing_size, nullptr, nullptr, 0);
            backing_block_committed.assign((backing_size + 0xFFFFULL) >> 16, 0U);
            sparse_backing = true;
        }
        if (!backing_handle) {
            LOG_CRITICAL(HW_Memory, "Failed to allocate {} MiB of backing memory", backing_size >> 20);
            return false;
        }
        // Allocate a virtual memory for the backing file map as placeholder
        backing_base = static_cast<u8*>(pfn_VirtualAlloc2(process, nullptr, backing_size, MEM_RESERVE | MEM_RESERVE_PLACEHOLDER, PAGE_NOACCESS, nullptr, 0));
        if (!backing_base) {
            Release();
            LOG_CRITICAL(HW_Memory, "Failed to reserve {} MiB of virtual memory", backing_size >> 20);
            return false;
        }
        // Map backing placeholder
        void* const ret = pfn_MapViewOfFile3(backing_handle, process, backing_base, 0, backing_size, MEM_REPLACE_PLACEHOLDER, PAGE_READWRITE, nullptr, 0);
        if (ret != backing_base) {
            Release();
            LOG_CRITICAL(HW_Memory, "Failed to map {} MiB of virtual memory", backing_size >> 20);
            return false;
        }
        if (sparse_backing) {
            RegisterSparseBackingVeh();
        }
        // Allocate virtual address placeholder
        virtual_base = static_cast<u8*>(pfn_VirtualAlloc2(process, nullptr, virtual_size, MEM_RESERVE | MEM_RESERVE_PLACEHOLDER, PAGE_NOACCESS, nullptr, 0));
        if (!virtual_base) {
            Release();
            LOG_CRITICAL(HW_Memory, "Failed to reserve {} GiB of virtual memory", virtual_size >> 30);
            return false;
        }
        return true;
    }

    ~Impl() {
        Release();
    }

    void* Allocate(size_t size) {
        auto* ptr = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (ptr == nullptr) {
            // Lazy fallback: reserve without upfront commit if host commit limit is reached
            ptr = VirtualAlloc(nullptr, size, MEM_RESERVE, PAGE_READWRITE);
            if (ptr != nullptr) {
                LOG_WARNING(HW_Memory, "Allocated fallback buffer with MEM_RESERVE (lazy commit) for size {:#x}", size);
            } else {
                LOG_CRITICAL(HW_Memory, "Failed to allocate fallback buffer with size {:#x}, error {}", size, GetLastError());
            }
        }
        return ptr;
    }

    void CommitBackingBlocks(size_t host_offset, size_t length) {
        if (length == 0 || backing_block_committed.empty() || !sparse_backing) {
            return;
        }
        // S2-CORE-21: Coalesce contiguous uncommitted 64 KiB blocks into large (up to 16 MiB)
        // VirtualAlloc(MEM_COMMIT) calls outside placeholder_mutex to slash Switch 2 boot stalls.
        constexpr size_t MaxCommitRunBlocks = 256; // 16 MiB per VirtualAlloc
        const size_t first_blk = host_offset >> 16;
        const size_t last_blk =
            (std::min)((host_offset + length + 0xFFFFULL) >> 16, backing_block_committed.size());
        size_t blk = first_blk;
        while (blk < last_blk) {
            if (std::atomic_ref<u8>{backing_block_committed[blk]}.load(std::memory_order_acquire) != 0U) {
                ++blk;
                continue;
            }
            const size_t run_start = blk;
            while (blk < last_blk && (blk - run_start) < MaxCommitRunBlocks &&
                   std::atomic_ref<u8>{backing_block_committed[blk]}.load(std::memory_order_acquire) == 0U) {
                ++blk;
            }
            const size_t off = run_start << 16;
            const size_t sz = (std::min)((blk - run_start) << 16, backing_size - off);
            if (VirtualAlloc(backing_base + off, sz, MEM_COMMIT, PAGE_READWRITE) != nullptr) {
                for (size_t b = run_start; b < blk; ++b) {
                    std::atomic_ref<u8>{backing_block_committed[b]}.store(1U, std::memory_order_release);
                }
            }
        }
    }

    void Map(size_t virtual_offset, size_t host_offset, size_t length, MemoryPermission perms) {
        CommitBackingBlocks(host_offset, length);
        std::unique_lock lock{placeholder_mutex};
        if (!IsNiechePlaceholder(virtual_offset, length)) {
            Split(virtual_offset, length);
        }
        ASSERT(placeholders.find({virtual_offset, virtual_offset + length}) == placeholders.end());
        TrackPlaceholder(virtual_offset, host_offset, length);

        MapView(virtual_offset, host_offset, length);
    }

    void Unmap(size_t virtual_offset, size_t length) {
        std::scoped_lock lock{placeholder_mutex};

        // Unmap until there are no more placeholders
        while (UnmapOnePlaceholder(virtual_offset, length)) {
        }
    }

    void Protect(size_t virtual_offset, size_t length, bool read, bool write, bool execute) {
        DWORD new_flags{};
        if (read && write) {
            new_flags = PAGE_READWRITE;
        } else if (read && !write) {
            new_flags = PAGE_READONLY;
        } else if (!read && !write) {
            new_flags = PAGE_NOACCESS;
        } else {
            UNIMPLEMENTED_MSG("Protection flag combination read={} write={}", read, write);
        }
        const size_t virtual_end = virtual_offset + length;

        std::scoped_lock lock{placeholder_mutex};
        auto [it, end] = placeholders.equal_range({virtual_offset, virtual_end});
        while (it != end) {
            const size_t offset = (std::max)(it->lower(), virtual_offset);
            const size_t protect_length = (std::min)(it->upper(), virtual_end) - offset;
            DWORD old_flags{};
            if (!VirtualProtect(virtual_base + offset, protect_length, new_flags, &old_flags)) {
                LOG_CRITICAL(HW_Memory, "Failed to change virtual memory protect rules");
            }
            ++it;
        }
    }

    void EnableDirectMappedAddress() {
        // TODO
        UNREACHABLE();
    }

    void ClearBackingRegion(size_t physical_offset, size_t length, u32 fill_value) {
        if (length == 0 || !backing_base || physical_offset >= backing_size) {
            return;
        }
        const size_t clamped_len = (std::min)(length, backing_size - physical_offset);
        const u8 fill_byte = static_cast<u8>(fill_value);
        const size_t end_off = physical_offset + clamped_len;
        const size_t first_blk = physical_offset >> 16;
        const size_t last_blk = (end_off - 1) >> 16;

        std::scoped_lock lock{placeholder_mutex};
        for (size_t blk = first_blk; blk <= last_blk && blk < backing_block_committed.size(); ++blk) {
            const size_t blk_begin = blk << 16;
            const size_t blk_sz = (std::min)(size_t{0x10000}, backing_size - blk_begin);
            const size_t ov_begin = (std::max)(physical_offset, blk_begin);
            const size_t ov_end = (std::min)(end_off, blk_begin + blk_sz);
            if (ov_end <= ov_begin) {
                continue;
            }
            std::atomic_ref<u8> committed_flag{backing_block_committed[blk]};
            if (committed_flag.load(std::memory_order_acquire) == 0U) {
                if (fill_byte == 0U) {
                    // Block is uncommitted SEC_RESERVE; next MEM_COMMIT guarantees OS zero pages.
                    continue;
                }
                if (VirtualAlloc(backing_base + blk_begin, blk_sz, MEM_COMMIT, PAGE_READWRITE) ==
                    nullptr) {
                    LOG_CRITICAL(HW_Memory, "Failed to commit backing block at {:#x}", blk_begin);
                    continue;
                }
                committed_flag.store(1U, std::memory_order_release);
            }
            std::memset(backing_base + ov_begin, fill_byte, ov_end - ov_begin);
        }
    }

    const size_t backing_size; ///< Size of the backing memory in bytes
    const size_t virtual_size; ///< Size of the virtual address placeholder in bytes

    u8* backing_base{};
    u8* virtual_base{};

private:
    struct SparseBackingSlot {
        std::atomic<uintptr_t> base{0};
        size_t size{0};
        u8* committed_bitmap{nullptr};
        size_t committed_count{0};
    };

    static inline std::array<SparseBackingSlot, 32> g_sparse_slots{};
    static inline std::mutex g_sparse_veh_mutex{};
    static inline PVOID g_sparse_veh_handle{nullptr};
    static inline size_t g_sparse_veh_refcount{0};

    static LONG CALLBACK SparseBackingVeh(PEXCEPTION_POINTERS ep) {
        if (ep == nullptr || ep->ExceptionRecord == nullptr ||
            ep->ExceptionRecord->ExceptionCode != STATUS_ACCESS_VIOLATION ||
            ep->ExceptionRecord->NumberParameters < 2) {
            return EXCEPTION_CONTINUE_SEARCH;
        }
        const uintptr_t fault = static_cast<uintptr_t>(ep->ExceptionRecord->ExceptionInformation[1]);
        bool any_candidate = false;
        for (const auto& slot : g_sparse_slots) {
            const uintptr_t base = slot.base.load(std::memory_order_acquire);
            if (base != 0 && fault >= base && fault < base + slot.size) {
                any_candidate = true;
                break;
            }
        }
        if (!any_candidate) {
            return EXCEPTION_CONTINUE_SEARCH;
        }
        std::scoped_lock veh_lk{g_sparse_veh_mutex};
        for (auto& slot : g_sparse_slots) {
            const uintptr_t base = slot.base.load(std::memory_order_acquire);
            if (base == 0 || fault < base || fault >= base + slot.size) {
                continue;
            }
            const size_t offset = static_cast<size_t>(fault - base);
            const size_t blk = offset >> 16;
            if (slot.committed_bitmap != nullptr && blk < slot.committed_count &&
                std::atomic_ref<u8>{slot.committed_bitmap[blk]}.load(std::memory_order_acquire) != 0U) {
                return EXCEPTION_CONTINUE_EXECUTION;
            }
            // S2-CORE-21: Demand-commit 2 MiB aligned chunks (32x fewer VEH faults on Switch 2).
            constexpr size_t VehChunkBlocks = 32; // 2 MiB
            const size_t chunk_first = blk & ~(VehChunkBlocks - 1);
            const size_t chunk_last = (std::min)(chunk_first + VehChunkBlocks, slot.committed_count);
            const size_t chunk_off = chunk_first << 16;
            const size_t chunk_sz = (std::min)((chunk_last - chunk_first) << 16, slot.size - chunk_off);
            if (VirtualAlloc(reinterpret_cast<void*>(base + chunk_off), chunk_sz, MEM_COMMIT,
                             PAGE_READWRITE) != nullptr) {
                if (slot.committed_bitmap != nullptr) {
                    for (size_t b = chunk_first; b < chunk_last; ++b) {
                        std::atomic_ref<u8>{slot.committed_bitmap[b]}.store(1U, std::memory_order_release);
                    }
                }
                return EXCEPTION_CONTINUE_EXECUTION;
            }
            const size_t blk_off = blk << 16;
            const size_t sz = (std::min)(size_t{0x10000}, slot.size - blk_off);
            if (VirtualAlloc(reinterpret_cast<void*>(base + blk_off), sz, MEM_COMMIT,
                             PAGE_READWRITE) != nullptr) {
                if (slot.committed_bitmap != nullptr && blk < slot.committed_count) {
                    std::atomic_ref<u8>{slot.committed_bitmap[blk]}.store(1U, std::memory_order_release);
                }
                return EXCEPTION_CONTINUE_EXECUTION;
            }
            return EXCEPTION_CONTINUE_SEARCH;
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }

    void RegisterSparseBackingVeh() {
        std::scoped_lock lk{g_sparse_veh_mutex};
        if (g_sparse_veh_handle == nullptr) {
            g_sparse_veh_handle = AddVectoredExceptionHandler(1, SparseBackingVeh);
        }
        for (size_t i = 0; i < g_sparse_slots.size(); ++i) {
            if (g_sparse_slots[i].base.load(std::memory_order_relaxed) == 0) {
                g_sparse_slots[i].size = backing_size;
                g_sparse_slots[i].committed_bitmap = backing_block_committed.data();
                g_sparse_slots[i].committed_count = backing_block_committed.size();
                g_sparse_slots[i].base.store(reinterpret_cast<uintptr_t>(backing_base),
                                             std::memory_order_release);
                sparse_veh_slot = static_cast<int>(i);
                ++g_sparse_veh_refcount;
                return;
            }
        }
        LOG_WARNING(HW_Memory, "Sparse backing VEH slot table full (max {})", g_sparse_slots.size());
    }

    void UnregisterSparseBackingVeh() {
        if (sparse_veh_slot < 0) {
            return;
        }
        std::scoped_lock lk{g_sparse_veh_mutex};
        auto& slot = g_sparse_slots[static_cast<size_t>(sparse_veh_slot)];
        slot.base.store(0, std::memory_order_release);
        slot.committed_bitmap = nullptr;
        slot.committed_count = 0;
        sparse_veh_slot = -1;
        if (g_sparse_veh_refcount > 0 && --g_sparse_veh_refcount == 0 && g_sparse_veh_handle != nullptr) {
            RemoveVectoredExceptionHandler(g_sparse_veh_handle);
            g_sparse_veh_handle = nullptr;
        }
    }

    /// Release all resources in the object
    void Release() {
        UnregisterSparseBackingVeh();
        if (!placeholders.empty()) {
            for (const auto& placeholder : placeholders) {
                if (!pfn_UnmapViewOfFile2(process, virtual_base + placeholder.lower(), 0)) {
                    LOG_CRITICAL(HW_Memory, "Failed to unmap virtual memory placeholder");
                }
            }
            MEMORY_BASIC_INFORMATION mbi;
            u8* current = virtual_base;
            u8* const end = virtual_base + virtual_size;
            while (current < end && VirtualQuery(current, &mbi, sizeof(mbi))) {
                if (mbi.State != MEM_FREE) {
                    VirtualFree(mbi.BaseAddress, 0, MEM_RELEASE);
                }
                current = static_cast<u8*>(mbi.BaseAddress) + mbi.RegionSize;
            }
            virtual_base = nullptr;
        }
        if (virtual_base) {
            if (!VirtualFree(virtual_base, 0, MEM_RELEASE)) {
                LOG_CRITICAL(HW_Memory, "Failed to free virtual memory");
            }
        }
        if (backing_base) {
            if (!pfn_UnmapViewOfFile2(process, backing_base, MEM_PRESERVE_PLACEHOLDER)) {
                LOG_CRITICAL(HW_Memory, "Failed to unmap backing memory placeholder");
            }
            if (!VirtualFreeEx(process, backing_base, 0, MEM_RELEASE)) {
                LOG_CRITICAL(HW_Memory, "Failed to free backing memory");
            }
        }
        if (!CloseHandle(backing_handle)) {
            LOG_CRITICAL(HW_Memory, "Failed to free backing memory file handle");
        }
    }

    /// Unmap one placeholder in the given range (partial unmaps are supported)
    /// Return true when there are no more placeholders to unmap
    bool UnmapOnePlaceholder(size_t virtual_offset, size_t length) {
        const auto it = placeholders.find({virtual_offset, virtual_offset + length});
        const auto begin = placeholders.begin();
        const auto end = placeholders.end();
        if (it == end) {
            return false;
        }
        const size_t placeholder_begin = it->lower();
        const size_t placeholder_end = it->upper();
        const size_t unmap_begin = (std::max)(virtual_offset, placeholder_begin);
        const size_t unmap_end = (std::min)(virtual_offset + length, placeholder_end);
        ASSERT(unmap_begin >= placeholder_begin && unmap_begin < placeholder_end);
        ASSERT(unmap_end <= placeholder_end && unmap_end > placeholder_begin);

        const auto host_pointer_it = placeholder_host_pointers.find(placeholder_begin);
        ASSERT(host_pointer_it != placeholder_host_pointers.end());
        const size_t host_offset = host_pointer_it->second;

        const bool split_left = unmap_begin > placeholder_begin;
        const bool split_right = unmap_end < placeholder_end;

        if (!pfn_UnmapViewOfFile2(process, virtual_base + placeholder_begin,
                                  MEM_PRESERVE_PLACEHOLDER)) {
            LOG_CRITICAL(HW_Memory, "Failed to unmap placeholder");
        }
        // If we have to remap memory regions due to partial unmaps, we are in a data race as
        // Windows doesn't support remapping memory without unmapping first. Avoid adding any extra
        // logic within the panic region described below.

        // Panic region, we are in a data race right now
        if (split_left || split_right) {
            Split(unmap_begin, unmap_end - unmap_begin);
        }
        if (split_left) {
            MapView(placeholder_begin, host_offset, unmap_begin - placeholder_begin);
        }
        if (split_right) {
            MapView(unmap_end, host_offset + unmap_end - placeholder_begin,
                    placeholder_end - unmap_end);
        }
        // End panic region

        size_t coalesce_begin = unmap_begin;
        if (!split_left) {
            // Try to coalesce pages to the left
            coalesce_begin = it == begin ? 0 : std::prev(it)->upper();
            if (coalesce_begin != placeholder_begin) {
                Coalesce(coalesce_begin, unmap_end - coalesce_begin);
            }
        }
        if (!split_right) {
            // Try to coalesce pages to the right
            const auto next = std::next(it);
            const size_t next_begin = next == end ? virtual_size : next->lower();
            if (placeholder_end != next_begin) {
                // We can coalesce to the right
                Coalesce(coalesce_begin, next_begin - coalesce_begin);
            }
        }
        // Remove and reinsert placeholder trackers
        UntrackPlaceholder(it);
        if (split_left) {
            TrackPlaceholder(placeholder_begin, host_offset, unmap_begin - placeholder_begin);
        }
        if (split_right) {
            TrackPlaceholder(unmap_end, host_offset + unmap_end - placeholder_begin,
                             placeholder_end - unmap_end);
        }
        return true;
    }

    void MapView(size_t virtual_offset, size_t host_offset, size_t length) {
        if (!pfn_MapViewOfFile3(backing_handle, process, virtual_base + virtual_offset, host_offset,
                                length, MEM_REPLACE_PLACEHOLDER, PAGE_READWRITE, nullptr, 0)) {
            LOG_CRITICAL(HW_Memory, "Failed to map placeholder");
            return;
        }
        VirtualAlloc(virtual_base + virtual_offset, length, MEM_COMMIT, PAGE_READWRITE);
    }

    void Split(size_t virtual_offset, size_t length) {
        if (!VirtualFreeEx(process, reinterpret_cast<LPVOID>(virtual_base + virtual_offset), length,
                           MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER)) {
            LOG_CRITICAL(HW_Memory, "Failed to split placeholder");
        }
    }

    void Coalesce(size_t virtual_offset, size_t length) {
        if (!VirtualFreeEx(process, reinterpret_cast<LPVOID>(virtual_base + virtual_offset), length,
                           MEM_RELEASE | MEM_COALESCE_PLACEHOLDERS)) {
            LOG_CRITICAL(HW_Memory, "Failed to coalesce placeholders");
        }
    }

    void TrackPlaceholder(size_t virtual_offset, size_t host_offset, size_t length) {
        placeholders.insert({virtual_offset, virtual_offset + length});
        placeholder_host_pointers.emplace(virtual_offset, host_offset);
    }

    void UntrackPlaceholder(boost::icl::separate_interval_set<size_t>::iterator it) {
        placeholder_host_pointers.erase(it->lower());
        placeholders.erase(it);
    }

    /// Return true when a given memory region is a "nieche" and the placeholders don't have to be
    /// split.
    bool IsNiechePlaceholder(size_t virtual_offset, size_t length) const {
        const auto it = placeholders.upper_bound({virtual_offset, virtual_offset + length});
        if (it != placeholders.end() && it->lower() == virtual_offset + length) {
            return it == placeholders.begin() ? virtual_offset == 0
                                              : std::prev(it)->upper() == virtual_offset;
        }
        return false;
    }

    HANDLE process{};        ///< Current process handle
    HANDLE backing_handle{}; ///< File based backing memory

    DynamicLibrary kernelbase_dll;
    PFN_CreateFileMapping2 pfn_CreateFileMapping2{};
    PFN_VirtualAlloc2 pfn_VirtualAlloc2{};
    PFN_MapViewOfFile3 pfn_MapViewOfFile3{};
    PFN_UnmapViewOfFile2 pfn_UnmapViewOfFile2{};

    std::mutex placeholder_mutex;                                 ///< Mutex for placeholders
    boost::icl::separate_interval_set<size_t> placeholders;       ///< Mapped placeholders
    ::Common::unordered_map<size_t, size_t> placeholder_host_pointers; ///< Placeholder backing offset
    std::vector<u8> backing_block_committed; ///< 64 KiB physical backing block commit state
    bool sparse_backing{false};
    int sparse_veh_slot{-1};
};

#elif defined(__OPENORBIS__) || defined(__managarm__)
// None of the luxuries of POSIX, all of the suffering
// For managarm: see https://github.com/managarm/managarm/issues/1370
#else // ^^^ Windows ^^^ vvv POSIX vvv

#ifndef MAP_NOCORE
#define MAP_NOCORE 0
#endif

#ifdef ARCHITECTURE_arm64

static void* TryMapFreeGapFromProcMaps(size_t virtual_size, uintptr_t min_addr, uintptr_t max_addr) {
    if (max_addr <= min_addr || (max_addr - min_addr) < virtual_size) {
        return MAP_FAILED;
    }
    std::ifstream maps("/proc/self/maps");
    if (!maps.is_open()) {
        return MAP_FAILED;
    }
    std::vector<std::pair<uintptr_t, uintptr_t>> used;
    std::string line;
    while (std::getline(maps, line)) {
        const auto dash = line.find('-');
        const auto space = line.find(' ');
        if (dash == std::string::npos || space == std::string::npos || dash >= space) {
            continue;
        }
        try {
            const uintptr_t s = static_cast<uintptr_t>(std::stoull(line.substr(0, dash), nullptr, 16));
            const uintptr_t e =
                static_cast<uintptr_t>(std::stoull(line.substr(dash + 1, space - dash - 1), nullptr, 16));
            if (e > min_addr && s < max_addr) {
                used.emplace_back(s, e);
            }
        } catch (const std::exception& e) {
            LOG_DEBUG(Common_Memory, "Skipping unparseable /proc/self/maps line: {}", e.what());
        }
    }
    std::sort(used.begin(), used.end());

    uintptr_t cursor = Common::AlignUp(min_addr, HugePageSize);
    auto try_gap = [&](uintptr_t gap_end) -> void* {
        if (gap_end <= cursor || (gap_end - cursor) < virtual_size) {
            return MAP_FAILED;
        }
        void* p = mmap(reinterpret_cast<void*>(cursor), virtual_size, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_NOCORE, -1, 0);
        if (reinterpret_cast<uintptr_t>(p) == cursor) {
            return p;
        }
        if (p != MAP_FAILED) {
            munmap(p, virtual_size);
        }
        return MAP_FAILED;
    };

    for (const auto& [s, e] : used) {
        const uintptr_t clamped_s = (std::min<uintptr_t>)(s, max_addr);
        if (void* p = try_gap(clamped_s); p != MAP_FAILED) {
            return p;
        }
        if (e > cursor) {
            cursor = Common::AlignUp(e, HugePageSize);
        }
        if (cursor >= max_addr) {
            break;
        }
    }
    return try_gap(max_addr);
}

static uintptr_t DetectHostUserVaCeiling() {
    constexpr uintptr_t Map39BitSize = (1ULL << 39);
    constexpr uintptr_t Map40BitSize = (1ULL << 40);
    constexpr uintptr_t Map47BitSize = (1ULL << 47);

    // Probe a single guard page at 512 GiB: on 39-bit ARM64 Android kernels mmap returns
    // an address strictly below 1<<39 (or MAP_FAILED), confirming 39-bit user VA ceiling.
    void* probe = mmap(reinterpret_cast<void*>(Map39BitSize), 0x1000, PROT_NONE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (probe != MAP_FAILED) {
        const uintptr_t addr = reinterpret_cast<uintptr_t>(probe);
        munmap(probe, 0x1000);
        if (addr >= Map39BitSize) {
            return (addr >= Map40BitSize) ? Map47BitSize : Map40BitSize;
        }
    }
    return Map39BitSize;
}

static std::pair<uintptr_t, size_t> FindLargestFreeGapFromProcMaps(uintptr_t min_addr,
                                                                   uintptr_t max_addr) {
    if (max_addr <= min_addr) {
        return {0, 0};
    }
    std::ifstream maps("/proc/self/maps");
    if (!maps.is_open()) {
        return {0, 0};
    }
    std::vector<std::pair<uintptr_t, uintptr_t>> used;
    std::string line;
    while (std::getline(maps, line)) {
        const auto dash = line.find('-');
        const auto space = line.find(' ');
        if (dash == std::string::npos || space == std::string::npos || dash >= space) {
            continue;
        }
        try {
            const uintptr_t s = static_cast<uintptr_t>(std::stoull(line.substr(0, dash), nullptr, 16));
            const uintptr_t e =
                static_cast<uintptr_t>(std::stoull(line.substr(dash + 1, space - dash - 1), nullptr, 16));
            if (e > min_addr && s < max_addr) {
                used.emplace_back(s, e);
            }
        } catch (const std::exception& e) {
            LOG_DEBUG(Common_Memory, "Skipping unparseable /proc/self/maps line: {}", e.what());
        }
    }
    std::sort(used.begin(), used.end());

    uintptr_t cursor = Common::AlignUp(min_addr, HugePageSize);
    uintptr_t best_start = 0;
    size_t best_size = 0;
    for (const auto& [s, e] : used) {
        const uintptr_t clamped_s = (std::min<uintptr_t>)(s, max_addr);
        if (clamped_s > cursor) {
            const size_t gap = Common::AlignDown(clamped_s - cursor, HugePageSize);
            if (gap > best_size) {
                best_size = gap;
                best_start = cursor;
            }
        }
        if (e > cursor) {
            cursor = Common::AlignUp(e, HugePageSize);
        }
        if (cursor >= max_addr) {
            break;
        }
    }
    if (max_addr > cursor) {
        const size_t tail = Common::AlignDown(max_addr - cursor, HugePageSize);
        if (tail > best_size) {
            best_size = tail;
            best_start = cursor;
        }
    }
    return {best_start, best_size};
}

static void* ChooseVirtualBase(size_t virtual_size) {
    constexpr uintptr_t Map36BitSize = (1ULL << 36);
    constexpr uintptr_t LowVaFloor = (1ULL << 28); // 256 MiB floor for fallback scan

    // Respect real kernel VA ceiling (39-bit vs 40-bit vs 47-bit) instead of forcing 1 TiB hints
    // on 39-bit ARM64 Android kernels where mmap can silently reject or fragment the address space.
    const uintptr_t va_limit = DetectHostUserVaCeiling();
    if (virtual_size + HugePageSize > va_limit) {
        return MAP_FAILED;
    }

    // This is not a cryptographic application, we just want something random.
    std::mt19937_64 rng;

    // We want to ensure we are allocating at an address aligned to the L2 block size.
    // For Qualcomm devices, prefer allocating above 36 bits when the arena fits there.
    const size_t min_base = (virtual_size + Map36BitSize + HugePageSize <= va_limit) ? Map36BitSize : LowVaFloor;
    const size_t lower = min_base / HugePageSize;
    const size_t upper = (va_limit - virtual_size) / HugePageSize;
    const size_t range = (upper > lower) ? (upper - lower) : 1;

    // Try up to 64 times to allocate memory at random addresses in the range.
    for (int i = 0; i < 64; i++) {
        // Calculate a possible location.
        uintptr_t hint_address = ((rng() % range) + lower) * HugePageSize;

        // Try to map.
        void* map_pointer =
            mmap(reinterpret_cast<void*>(hint_address), virtual_size, PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_NOCORE, -1, 0);

        // If we successfully mapped, we're done.
        if (reinterpret_cast<uintptr_t>(map_pointer) == hint_address) {
            return map_pointer;
        }

        // Unmap if necessary, and try again.
        if (map_pointer != MAP_FAILED) {
            munmap(map_pointer, virtual_size);
        }
    }

    // Deterministic fallback: inspect /proc/self/maps for a contiguous free gap within va_limit.
    if (void* p = TryMapFreeGapFromProcMaps(virtual_size, Map36BitSize, va_limit); p != MAP_FAILED) {
        return p;
    }
    if (void* p = TryMapFreeGapFromProcMaps(virtual_size, LowVaFloor, va_limit); p != MAP_FAILED) {
        return p;
    }

    // Final deterministic mmap(nullptr, ...) attempt, verifying it fits inside host VA ceiling.
    void* auto_ptr = mmap(nullptr, virtual_size, PROT_READ | PROT_WRITE,
                          MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_NOCORE, -1, 0);
    if (auto_ptr != MAP_FAILED) {
        const uintptr_t addr = reinterpret_cast<uintptr_t>(auto_ptr);
        if (addr <= va_limit - virtual_size) {
            return auto_ptr;
        }
        munmap(auto_ptr, virtual_size);
    }

    return MAP_FAILED;
}

#else

static void* ChooseVirtualBase(size_t virtual_size) {
#if defined(__FreeBSD__) || defined(__DragonFly__) || defined(__OpenBSD__) || defined(__sun__) || defined(__HAIKU__) || defined(__managarm__) || defined(__AIX__)
    void* virtual_base = mmap(nullptr, virtual_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_ALIGNED_SUPER | MAP_NOCORE, -1, 0);
    if (virtual_base != MAP_FAILED)
        return virtual_base;
#endif
    return mmap(nullptr, virtual_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_NOCORE, -1, 0);
}

#endif

#if defined(__sun__) || defined(__HAIKU__) || defined(__NetBSD__) || defined(__DragonFly__)
/// Most Unices don't have a portable shm_open (AIX, OpenBSD, NetBSD, Solaris 11, OpenIndiana)
/// Portable implementation of shm_open(SHM_ANON, ...) - roughly equivalent but without
/// OS support - may fail sporadically, beware!
static int shm_open_anon(int flags, mode_t mode) {
    char name[16] = "/shm-";
    char *const limit = name + sizeof(name) - 1;
    *limit = '\0';
    char *start = name + strlen(name);
    for (int tries = 0; tries < 4; tries++) {
        struct timespec tv;
        clock_gettime(CLOCK_REALTIME, &tv);
        unsigned long r = (unsigned long)tv.tv_sec + (unsigned long)tv.tv_nsec;
        for (char *fill = start; fill < limit; r /= 8)
            *fill++ = '0' + (r % 8);
        int fd = shm_open(name, flags, mode);
        if (fd != -1) {
            if (shm_unlink(name) == -1) {
                int tmp = errno;
                close(fd);
                errno = tmp;
                return -1;
            }
            return fd;
        }
        if (errno != EEXIST)
            break;
    }
    return -1;
}
#elif defined(__OpenBSD__)
/// Except OpenBSD which explicitly uses shm_mkstemp instead (as a more secure alternative)
static int shm_open_anon(int flags, mode_t mode) {
    char name[16] = "/shm-XXXXXXXXXX";
    int fd;
    if ((fd = shm_mkstemp(name)) == -1)
        return -1;
    if (shm_unlink(name) == -1) {
        int tmp = errno;
        close(fd);
        errno = tmp;
        return -1;
    }
    return fd;
}
#endif

class HostMemory::Impl {
public:
    explicit Impl(size_t backing_size_, size_t virtual_size_)
        : backing_size{backing_size_}
        , virtual_size{virtual_size_}
    {}

    bool Init() {
        long page_size = sysconf(_SC_PAGESIZE);
        if (page_size != 0x1000) {
            LOG_WARNING(HW_Memory, "Host page size {:#x} is incompatible with 4K fastmem; falling back", page_size);
            return false;
        }
        // Backing memory initialization
#if defined(__sun__) || defined(__HAIKU__) || defined(__NetBSD__) || defined(__DragonFly__)
        fd = shm_open_anon(O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
#elif defined(__OpenBSD__)
        fd = shm_open_anon(O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
#elif defined(__FreeBSD__)
        fd = shm_open(SHM_ANON, O_RDWR, 0600);
#elif defined(__APPLE__) || defined(__managarm__)
        // macOS doesn't have memfd_create, use anonymous temporary file
        char template_path[] = "/tmp/eden_mem_XXXXXX";
        fd = mkstemp(template_path);
        if (fd >= 0) {
            unlink(template_path);
        }
#else
        fd = memfd_create("HostMemory", 0);
#endif
        bool use_anon = false;
        if (fd <= 0) {
            LOG_WARNING(Common_Memory, "memfd_create: {}", strerror(errno));
            use_anon = true;
        }
        if (!use_anon) {
            // Defined to extend the file with zeros
            int ret = ftruncate(fd, backing_size);
            if (ret != 0) {
                LOG_WARNING(Common_Memory, "ftruncate: {} (likely out-of-emory)", strerror(errno));
                use_anon = true;
            }
        }
        if (use_anon) {
            LOG_WARNING(Common_Memory, "Using private mappings instead of shared ones");
            backing_base = static_cast<u8*>(mmap(nullptr, backing_size, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE | MAP_NORESERVE | MAP_NOCORE, -1, 0));
            if (fd > 0) {
                close(fd);
                fd = -1;
            }
        } else {
            backing_base = static_cast<u8*>(mmap(nullptr, backing_size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_NORESERVE | MAP_NOCORE, fd, 0));
        }
        if (backing_base == MAP_FAILED) {
            LOG_CRITICAL(HW_Memory, "mmap failed: {}", strerror(errno));
            return false;
        }

        // Virtual memory initialization
        virtual_base = virtual_map_base = static_cast<u8*>(ChooseVirtualBase(virtual_size));
        if (virtual_base == MAP_FAILED) {
            LOG_CRITICAL(HW_Memory, "mmap failed: {}", strerror(errno));
            return false;
        }

#if defined(__linux__)
#if defined(MADV_NOHUGEPAGE)
        if (!use_anon) {
            // Preserve 64 KiB FALLOC_FL_PUNCH_HOLE granularity instead of promoting memfd holes into 2 MiB THP pages.
            madvise(virtual_base, virtual_size, MADV_NOHUGEPAGE);
        } else {
#if !defined(__ANDROID__)
            madvise(virtual_base, virtual_size, MADV_HUGEPAGE);
#else
            madvise(virtual_base, virtual_size, MADV_NOHUGEPAGE);
#endif
        }
#elif !defined(__ANDROID__)
        madvise(virtual_base, virtual_size, MADV_HUGEPAGE);
#endif
#endif
        free_manager.SetAddressSpace(virtual_base, virtual_size);
        return true;
    }

    ~Impl() {
        Release();
    }

    void* Allocate(size_t size) {
        auto* ptr = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE | MAP_NORESERVE, -1, 0);
        if (ptr == MAP_FAILED) {
            LOG_CRITICAL(HW_Memory, "Failed to allocate fallback buffer with size {:#x}, {}", size, strerror(errno));
        }
        return ptr;
    }

    void Map(size_t virtual_offset, size_t host_offset, size_t length, MemoryPermission perms) {
        // Intersect the range with our address space.
        const size_t orig_voff = virtual_offset;
        AdjustMap(&virtual_offset, &length);
        if (length == 0) {
            return;
        }
        host_offset += (virtual_offset - orig_voff);

        std::scoped_lock lock{mapping_mutex};

        // We are removing a placeholder.
        free_manager.AllocateBlock(virtual_base + virtual_offset, length);

        // Deduce mapping protection flags.
        int prot_flags = PROT_NONE;
        if (True(perms & MemoryPermission::Read))
            prot_flags |= PROT_READ;
        if (True(perms & MemoryPermission::Write))
            prot_flags |= PROT_WRITE;
#ifdef ARCHITECTURE_arm64
        if (True(perms & MemoryPermission::Execute))
            prot_flags |= PROT_EXEC;
#endif
        int flags = (fd >= 0 ? MAP_SHARED : (MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE)) | MAP_FIXED;
        const off_t map_offset = (fd >= 0) ? static_cast<off_t>(host_offset) : 0;
        void* ret = mmap(virtual_base + virtual_offset, length, prot_flags, flags, fd, map_offset);
        ASSERT_MSG(ret != MAP_FAILED, "mmap: {} {}", strerror(errno), fd);
    }

    void Unmap(size_t virtual_offset, size_t length) {
        // The method name is wrong. We're still talking about the virtual range.
        // We don't want to unmap, we want to reserve this memory.

        // Intersect the range with our address space.
        AdjustMap(&virtual_offset, &length);
        if (length == 0) {
            return;
        }

        std::scoped_lock lock{mapping_mutex};

#ifdef MADV_DONTNEED
        if (fd < 0) {
            const uintptr_t page_mask = static_cast<uintptr_t>(sysconf(_SC_PAGESIZE)) - 1;
            const uintptr_t unmap_addr = reinterpret_cast<uintptr_t>(virtual_base + virtual_offset);
            const uintptr_t aligned_addr = (unmap_addr + page_mask) & ~page_mask;
            const uintptr_t end_addr = (unmap_addr + length) & ~page_mask;
            if (end_addr > aligned_addr) {
                madvise(reinterpret_cast<void*>(aligned_addr), end_addr - aligned_addr, MADV_DONTNEED);
            }
        }
#endif
        // Merge with any adjacent placeholder mappings.
        auto [merged_pointer, merged_size] =
            free_manager.FreeBlock(virtual_base + virtual_offset, length);

        void* ret = mmap(merged_pointer, merged_size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0);
        ASSERT_MSG(ret != MAP_FAILED, "mmap: {}", strerror(errno));
    }

    void Protect(size_t virtual_offset, size_t length, bool read, bool write, bool execute) {
        // Intersect the range with our address space.
        AdjustMap(&virtual_offset, &length);

        int flags = PROT_NONE;
        if (read) {
            flags |= PROT_READ;
        }
        if (write) {
            flags |= PROT_WRITE;
        }
#ifdef HAS_NCE
        if (execute) {
            flags |= PROT_EXEC;
        }
#endif
        uintptr_t addr = reinterpret_cast<uintptr_t>(virtual_base + virtual_offset);
        size_t len = length;
        static const size_t os_page_size = []() {
#ifdef _SC_PAGESIZE
            const long sz = sysconf(_SC_PAGESIZE);
            return sz > 0 ? static_cast<size_t>(sz) : 4096UL;
#else
            return 4096UL;
#endif
        }();
        // On 16KB-page kernels (Android 15-17 / Linux), mprotect requires 16KB-aligned addresses.
        // On 4KB kernels, keep exact 4KB behavior unchanged for precise NCE fault tracking.
        if (os_page_size > 4096) {
            const uintptr_t aligned_addr = addr & ~(os_page_size - 1);
            len = (addr + len + os_page_size - 1) & ~(os_page_size - 1);
            len -= aligned_addr;
            addr = aligned_addr;
        }
        int ret = mprotect(reinterpret_cast<void*>(addr), len, flags);
        ASSERT_MSG(ret == 0, "mprotect failed: {}", strerror(errno));
    }

    void EnableDirectMappedAddress() {
        virtual_base = nullptr;
    }

    void ClearBackingRegion(size_t physical_offset, size_t length, u32 fill_value) {
        if (length == 0 || backing_base == MAP_FAILED || physical_offset >= backing_size) {
            return;
        }
        const size_t clamped_len = (std::min)(length, backing_size - physical_offset);
        const u8 fill_byte = static_cast<u8>(fill_value);
        if (fill_byte == 0U) {
            if (fd >= 0) {
#if defined(__linux__) && defined(FALLOC_FL_PUNCH_HOLE) && defined(FALLOC_FL_KEEP_SIZE)
                {
                    std::scoped_lock lock{mapping_mutex};
                    if (punch_hole_supported) {
                        int ret = 0;
                        do {
                            ret = fallocate(fd, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE,
                                            static_cast<off_t>(physical_offset),
                                            static_cast<off_t>(clamped_len));
                        } while (ret != 0 && errno == EINTR);
                        if (ret == 0) {
                            return;
                        }
                        if (errno == EOPNOTSUPP || errno == ENOSYS) {
                            punch_hole_supported = false;
                        }
                    }
                }
#endif
#if defined(__linux__) && defined(MADV_REMOVE)
                const size_t page_size = static_cast<size_t>(sysconf(_SC_PAGESIZE));
                const size_t page_mask = page_size - 1;
                const uintptr_t base_addr = reinterpret_cast<uintptr_t>(backing_base + physical_offset);
                const uintptr_t end_addr = base_addr + clamped_len;
                const uintptr_t aligned_begin = (base_addr + page_mask) & ~page_mask;
                const uintptr_t aligned_end = end_addr & ~page_mask;
                if (aligned_end > aligned_begin &&
                    madvise(reinterpret_cast<void*>(aligned_begin), aligned_end - aligned_begin,
                            MADV_REMOVE) == 0) {
                    if (aligned_begin > base_addr) {
                        std::memset(reinterpret_cast<void*>(base_addr), 0, aligned_begin - base_addr);
                    }
                    if (end_addr > aligned_end) {
                        std::memset(reinterpret_cast<void*>(aligned_end), 0, end_addr - aligned_end);
                    }
                    return;
                }
#endif
            } else {
#ifdef MADV_DONTNEED
                const size_t page_size = static_cast<size_t>(sysconf(_SC_PAGESIZE));
                const size_t page_mask = page_size - 1;
                const uintptr_t base_addr = reinterpret_cast<uintptr_t>(backing_base + physical_offset);
                const uintptr_t end_addr = base_addr + clamped_len;
                const uintptr_t aligned_begin = (base_addr + page_mask) & ~page_mask;
                const uintptr_t aligned_end = end_addr & ~page_mask;
                if (aligned_end > aligned_begin) {
                    if (aligned_begin > base_addr) {
                        std::memset(reinterpret_cast<void*>(base_addr), 0, aligned_begin - base_addr);
                    }
                    madvise(reinterpret_cast<void*>(aligned_begin), aligned_end - aligned_begin, MADV_DONTNEED);
                    if (end_addr > aligned_end) {
                        std::memset(reinterpret_cast<void*>(aligned_end), 0, end_addr - aligned_end);
                    }
                    return;
                }
#endif
            }
        }
        std::memset(backing_base + physical_offset, fill_byte, clamped_len);
    }

    const size_t backing_size; ///< Size of the backing memory in bytes
    const size_t virtual_size; ///< Size of the virtual address placeholder in bytes

    u8* backing_base{reinterpret_cast<u8*>(MAP_FAILED)};
    u8* virtual_base{reinterpret_cast<u8*>(MAP_FAILED)};
    u8* virtual_map_base{reinterpret_cast<u8*>(MAP_FAILED)};

private:
    /// Release all resources in the object
    void Release() {
        if (virtual_map_base != MAP_FAILED) {
            int ret = munmap(virtual_map_base, virtual_size);
            ASSERT_MSG(ret == 0, "munmap failed: {}", strerror(errno));
        }

        if (backing_base != MAP_FAILED) {
            int ret = munmap(backing_base, backing_size);
            ASSERT_MSG(ret == 0, "munmap failed: {}", strerror(errno));
        }

        if (fd != -1) {
            int ret = close(fd);
            ASSERT_MSG(ret == 0, "close failed: {}", strerror(errno));
        }
    }

    void AdjustMap(size_t* virtual_offset, size_t* length) {
        if (virtual_base != nullptr) {
            return;
        }

        // If we are direct mapped, we want to make sure we are operating on a region
        // that is in range of our virtual mapping.
        size_t intended_start = *virtual_offset;
        size_t intended_end = intended_start + *length;
        size_t address_space_start = reinterpret_cast<size_t>(virtual_map_base);
        size_t address_space_end = address_space_start + virtual_size;

        if (address_space_start > intended_end || intended_start > address_space_end) {
            *virtual_offset = 0;
            *length = 0;
        } else {
            *virtual_offset = (std::max)(intended_start, address_space_start);
            *length = (std::min)(intended_end, address_space_end) - *virtual_offset;
        }
    }

    int fd{-1}; // memfd file descriptor, -1 is the error value of memfd_create
    bool punch_hole_supported{true};
    std::mutex mapping_mutex{};
    FreeRegionManager free_manager{};
};

#endif // ^^^ POSIX ^^^

namespace {
std::atomic<bool> g_fastmem_arena_available{true};
std::atomic<size_t> g_fastmem_arena_bytes{0};
} // namespace

bool HostMemory::IsFastmemArenaAvailable() noexcept {
    return g_fastmem_arena_available.load(std::memory_order_acquire);
}

size_t HostMemory::GetFastmemArenaSize() noexcept {
    return g_fastmem_arena_bytes.load(std::memory_order_acquire);
}

HostMemory::HostMemory(size_t backing_size_, size_t virtual_size_)
    : backing_size(backing_size_)
    , virtual_size(virtual_size_)
{
#if defined(__OPENORBIS__) || defined(__managarm__)
    LOG_WARNING(HW_Memory, "Platform doesn't support fastmem");
    backing_base = static_cast<u8*>(mmap(nullptr, backing_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    virtual_base = nullptr;
#else
    // Try to allocate a fastmem arena; on fragmented ARM64 VA spaces (e.g. 39-bit Android 15/16),
    // progressively fall back to smaller contiguous HugePage-aligned reservations so NCE stays enabled.
    const size_t aligned_backing = AlignUp(backing_size, PageAlignment);
    size_t reserved_virtual = virtual_size;
    impl = std::make_unique<HostMemory::Impl>(aligned_backing, AlignUp(reserved_virtual, PageAlignment) + HugePageSize);
    bool init_ok = impl->Init();
#if defined(ARCHITECTURE_arm64) && !defined(_WIN32)
    if (!init_ok && virtual_size_ >= (32ULL << 30)) {
        static constexpr std::array<size_t, 6> kFallbackArenaSizes = {
            192ULL << 30, 128ULL << 30, 96ULL << 30, 64ULL << 30, 48ULL << 30, 32ULL << 30,
        };
        const size_t min_usable_arena = 24ULL << 30;
        for (const size_t candidate : kFallbackArenaSizes) {
            if (candidate >= virtual_size_) {
                continue;
            }
            auto retry = std::make_unique<HostMemory::Impl>(aligned_backing, candidate + HugePageSize);
            if (retry->Init()) {
                impl = std::move(retry);
                reserved_virtual = candidate;
                init_ok = true;
                LOG_INFO(HW_Memory, "ARM64 fastmem/NCE arena resized to {} GiB after fragmentation fallback",
                         candidate >> 30);
                break;
            }
        }
        if (!init_ok) {
            const uintptr_t va_limit = DetectHostUserVaCeiling();
            const auto [gap_start, gap_size] = FindLargestFreeGapFromProcMaps(1ULL << 28, va_limit);
            (void)gap_start;
            if (gap_size > min_usable_arena + HugePageSize) {
                const size_t candidate = Common::AlignDown(gap_size - HugePageSize, HugePageSize);
                if (candidate >= min_usable_arena) {
                    auto retry = std::make_unique<HostMemory::Impl>(aligned_backing, candidate + HugePageSize);
                    if (retry->Init()) {
                        impl = std::move(retry);
                        reserved_virtual = candidate;
                        init_ok = true;
                        LOG_INFO(HW_Memory,
                                 "ARM64 fastmem/NCE arena reserved from largest VA gap: {} GiB",
                                 candidate >> 30);
                    }
                }
            }
        }
    }
#endif
    if (init_ok) {
        virtual_size = reserved_virtual;
        backing_base = impl->backing_base;
        virtual_base = impl->virtual_base;
        if (virtual_base) {
            // Ensure the virtual base is aligned to the L2 block size.
            virtual_base = reinterpret_cast<u8*>(Common::AlignUp(uintptr_t(virtual_base), HugePageSize));
            virtual_base_offset = virtual_base - impl->virtual_base;
            LOG_INFO(HW_Memory, "Fastmem/NCE virtual arena reserved: base={:#x}, size={} GiB",
                     reinterpret_cast<uintptr_t>(virtual_base), virtual_size >> 30);
        }
    } else {
        LOG_WARNING(HW_Memory, "Platform can support fastmem, but can't create it");
        fallback_buffer = true;
        backing_base = static_cast<u8*>(impl->Allocate(backing_size));
        virtual_base = nullptr;
        impl.reset();
    }
#endif
    if (virtual_size_ >= (1ULL << 36)) {
        const bool ok = virtual_base != nullptr && !fallback_buffer;
        g_fastmem_arena_available.store(ok, std::memory_order_release);
        g_fastmem_arena_bytes.store(ok ? virtual_size : 0, std::memory_order_release);
    }
}

HostMemory::~HostMemory() {
#ifdef _WIN32
    if (fallback_buffer) {
        VirtualFree(backing_base, backing_size, MEM_RELEASE);
    }
#else
    if (fallback_buffer) {
        munmap(backing_base, backing_size);
    }
#endif
}

HostMemory::HostMemory(HostMemory&&) noexcept = default;

HostMemory& HostMemory::operator=(HostMemory&&) noexcept = default;

namespace {
std::atomic<u64> g_mapped_bytes{};
} // namespace

void HostMemory::Map(size_t virtual_offset, size_t host_offset, size_t length, MemoryPermission perms, bool separate_heap) {
#if !(defined(__OPENORBIS__) || defined(__managarm__))
    ASSERT(virtual_offset % PageAlignment == 0);
    ASSERT(host_offset % PageAlignment == 0);
    ASSERT(length % PageAlignment == 0);
    ASSERT(virtual_offset + length <= virtual_size);
    ASSERT(host_offset + length <= backing_size);
    if (length == 0 || !virtual_base || !impl) {
        return;
    }
    g_mapped_bytes.fetch_add(length, std::memory_order_relaxed);
    impl->Map(virtual_offset + virtual_base_offset, host_offset, length, perms);
#endif
}

void HostMemory::Unmap(size_t virtual_offset, size_t length, bool separate_heap) {
#if !(defined(__OPENORBIS__) || defined(__managarm__))
    ASSERT(virtual_offset % PageAlignment == 0);
    ASSERT(length % PageAlignment == 0);
    ASSERT(virtual_offset + length <= virtual_size);
    if (length == 0 || !virtual_base || !impl) {
        return;
    }
    g_mapped_bytes.fetch_add(length, std::memory_order_relaxed);
    impl->Unmap(virtual_offset + virtual_base_offset, length);
#endif
}

void HostMemory::Protect(size_t virtual_offset, size_t length, MemoryPermission perm) {
#if !(defined(__OPENORBIS__) || defined(__managarm__))
    ASSERT(virtual_offset % PageAlignment == 0);
    ASSERT(length % PageAlignment == 0);
    ASSERT(virtual_offset + length <= virtual_size);
    if (length == 0 || !virtual_base || !impl) {
        return;
    }
    const bool read = True(perm & MemoryPermission::Read);
    const bool write = True(perm & MemoryPermission::Write);
    const bool execute = True(perm & MemoryPermission::Execute);
    g_mapped_bytes.fetch_add(length, std::memory_order_relaxed);
    impl->Protect(virtual_offset + virtual_base_offset, length, read, write, execute);
#endif
}

void HostMemory::ClearBackingRegion(size_t physical_offset, size_t length, u32 fill_value) {
#if !(defined(__OPENORBIS__) || defined(__managarm__))
    if (impl) {
        impl->ClearBackingRegion(physical_offset, length, fill_value);
        return;
    }
#endif
    if (length == 0 || !backing_base || physical_offset >= backing_size) {
        return;
    }
    const size_t clamped_len = (std::min)(length, backing_size - physical_offset);
#if defined(__linux__) && defined(MADV_DONTNEED)
    if (static_cast<u8>(fill_value) == 0U) {
        const size_t page_size = static_cast<size_t>(sysconf(_SC_PAGESIZE));
        const size_t page_mask = page_size - 1;
        const uintptr_t base_addr = reinterpret_cast<uintptr_t>(backing_base + physical_offset);
        const uintptr_t end_addr = base_addr + clamped_len;
        const uintptr_t aligned_begin = (base_addr + page_mask) & ~page_mask;
        const uintptr_t aligned_end = end_addr & ~page_mask;
        if (aligned_end > aligned_begin) {
            if (aligned_begin > base_addr) {
                std::memset(reinterpret_cast<void*>(base_addr), 0, aligned_begin - base_addr);
            }
            madvise(reinterpret_cast<void*>(aligned_begin), aligned_end - aligned_begin, MADV_DONTNEED);
            if (end_addr > aligned_end) {
                std::memset(reinterpret_cast<void*>(aligned_end), 0, end_addr - aligned_end);
            }
            return;
        }
    }
#endif
    std::memset(backing_base + physical_offset, static_cast<int>(fill_value & 0xFFU), clamped_len);
}

void HostMemory::EnableDirectMappedAddress() {
#if !(defined(__OPENORBIS__) || defined(__managarm__))
    if (impl && !direct_mapped_enabled) {
        direct_mapped_enabled = true;
        impl->EnableDirectMappedAddress();
        virtual_size += reinterpret_cast<uintptr_t>(virtual_base);
    }
#endif
}

u64 HostMemory::MappedBytes() noexcept {
    return g_mapped_bytes.load(std::memory_order_relaxed);
}

} // namespace Common
