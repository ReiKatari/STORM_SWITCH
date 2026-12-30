// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2022 yuzu Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <boost/container/small_vector.hpp>
#include <memory>
#include <numeric>
#include <stdexcept>

#if defined(__linux__) || defined(__ANDROID__)
#include <sys/mman.h>
#include <unistd.h>
#endif

#if defined(__ARM_NEON) || defined(__aarch64__)
#include <arm_neon.h>
#elif defined(__AVX2__) || defined(__SSE2__) || defined(_M_X64)
#include <immintrin.h>
#endif

#include "common/alignment.h"
#include "common/memory_detect.h"
#include "common/range_sets.inc"
#include "core/perf_bottleneck.h"
#include "shader_recompiler/shader_info.h"
#include "video_core/buffer_cache/buffer_cache_base.h"
#include "video_core/guest_memory.h"
#include "video_core/host1x/gpu_device_memory_manager.h"
#include "video_core/nx2.h"
#include "video_core/texture_cache/memory_budget.h"
#include "video_core/texture_cache/util.h"

namespace VideoCommon {

namespace detail {

[[nodiscard]] inline bool IsLowRamBufferHost() noexcept {
    static const bool low_ram = [] {
        const u64 host_ram = Common::GetMemInfo().TotalPhysicalMemory;
        return host_ram > 0 && host_ram <= (4608ULL * 1024ULL * 1024ULL);
    }();
    return low_ram;
}

inline void ReleaseScratchBufferIfOversized(Common::ScratchBuffer<u8>& buf,
                                            size_t max_bytes) noexcept {
    const size_t cap = buf.capacity();
    if (cap <= max_bytes) {
        return;
    }
#if defined(__linux__) || defined(__ANDROID__)
    if (buf.data() != nullptr && cap >= 4096) {
        static const size_t page_size = [] {
            const long ps = sysconf(_SC_PAGESIZE);
            return ps > 0 ? static_cast<size_t>(ps) : size_t{4096};
        }();
        const uintptr_t raw_begin = reinterpret_cast<uintptr_t>(buf.data());
        const uintptr_t raw_end = raw_begin + cap;
        const uintptr_t aligned_begin = Common::AlignUp(raw_begin, page_size);
        const uintptr_t aligned_end = Common::AlignDown(raw_end, page_size);
        if (aligned_end > aligned_begin) {
            (void)madvise(reinterpret_cast<void*>(aligned_begin),
                          static_cast<size_t>(aligned_end - aligned_begin), MADV_DONTNEED);
        }
    }
#endif
    buf.release();
}

inline void ExpandUint8IndicesToUint16(const u8* src, u16* dst, u32 count) noexcept {
    u32 i = 0;
#if defined(__ARM_NEON) || defined(__aarch64__)
    for (; i + 16U <= count; i += 16U) {
        const uint8x16_t v = vld1q_u8(src + i);
        vst1q_u16(dst + i, vmovl_u8(vget_low_u8(v)));
        vst1q_u16(dst + i + 8U, vmovl_u8(vget_high_u8(v)));
    }
#elif defined(__AVX2__)
    for (; i + 16U <= count; i += 16U) {
        const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i));
        const __m256i widened = _mm256_cvtepu8_epi16(v);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), widened);
    }
#elif defined(__SSE2__) || defined(_M_X64)
    const __m128i zero = _mm_setzero_si128();
    for (; i + 16U <= count; i += 16U) {
        const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + i), _mm_unpacklo_epi8(v, zero));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + i + 8U), _mm_unpackhi_epi8(v, zero));
    }
#endif
    for (; i < count; ++i) {
        dst[i] = static_cast<u16>(src[i]);
    }
}

inline void ExpandQuadIndicesToTrianglesU32(const u8* src, u32* dst, u32 num_prims, u32 elem_size,
                                            bool is_strip) noexcept {
    const u32 stride = is_strip ? 2U : 4U;
    const u32 s0 = 0U;
    const u32 s1 = is_strip ? 3U : 1U;
    const u32 s2 = is_strip ? 1U : 2U;
    const u32 s3 = 0U;
    const u32 s4 = 2U;
    const u32 s5 = 3U;
    if (elem_size == 2U) {
        for (u32 p = 0; p < num_prims; ++p) {
            const u32 base = p * stride;
            u16 idx[4];
            std::memcpy(idx, src + static_cast<size_t>(base) * sizeof(u16), sizeof(idx));
            u32* out = dst + static_cast<size_t>(p) * 6U;
            out[0] = idx[s0];
            out[1] = idx[s1];
            out[2] = idx[s2];
            out[3] = idx[s3];
            out[4] = idx[s4];
            out[5] = idx[s5];
        }
    } else if (elem_size == 4U) {
        for (u32 p = 0; p < num_prims; ++p) {
            const u32 base = p * stride;
            u32 idx[4];
            std::memcpy(idx, src + static_cast<size_t>(base) * sizeof(u32), sizeof(idx));
            u32* out = dst + static_cast<size_t>(p) * 6U;
            out[0] = idx[s0];
            out[1] = idx[s1];
            out[2] = idx[s2];
            out[3] = idx[s3];
            out[4] = idx[s4];
            out[5] = idx[s5];
        }
    } else {
        for (u32 p = 0; p < num_prims; ++p) {
            const u32 base = p * stride;
            const u8* in = src + base;
            u32* out = dst + static_cast<size_t>(p) * 6U;
            out[0] = in[s0];
            out[1] = in[s1];
            out[2] = in[s2];
            out[3] = in[s3];
            out[4] = in[s4];
            out[5] = in[s5];
        }
    }
}

} // namespace detail

using Core::DEVICE_PAGESIZE;

template <class P>
BufferCache<P>::BufferCache(Tegra::MaxwellDeviceMemoryManager& device_memory_, Runtime& runtime_)
    : runtime{runtime_}, device_memory{device_memory_}, memory_tracker{device_memory} {
    // Ensure the first slot is used for the null buffer
    void(slot_buffers.insert(runtime, NullBufferParams{}));
    gpu_modified_ranges.Clear();
#ifdef __ANDROID__
    use_optimized_vertex_buffers = Settings::values.use_optimized_vertex_buffers.GetValue();
#else
    use_optimized_vertex_buffers = true;
#endif
    inline_buffer_id = NULL_BUFFER_ID;
    const auto vram_mode = Settings::values.vram_usage_mode.GetValue();
    immediately_free = detail::IsLowRamBufferHost() ||
                       vram_mode == Settings::VramUsageMode::Conservative ||
                       vram_mode == Settings::VramUsageMode::Aggressive;
    if (!runtime.CanReportMemoryUsage()) {
        minimum_memory = DEFAULT_EXPECTED_MEMORY;
        critical_memory = DEFAULT_CRITICAL_MEMORY;
        return;
    }

    const s64 device_local_memory = static_cast<s64>(runtime.GetDeviceLocalMemory());
    const s64 min_spacing_expected = device_local_memory - 1_GiB;
    const s64 min_spacing_critical = device_local_memory - 512_MiB;
    const s64 mem_threshold = (std::min)(device_local_memory, TARGET_THRESHOLD);
    const s64 min_vacancy_expected = (6 * mem_threshold) / 10;
    const s64 min_vacancy_critical = (2 * mem_threshold) / 10;
    minimum_memory = static_cast<u64>(
        (std::max)((std::min)(device_local_memory - min_vacancy_expected, min_spacing_expected),
                 DEFAULT_EXPECTED_MEMORY));
    critical_memory = static_cast<u64>(
        (std::max)((std::min)(device_local_memory - min_vacancy_critical, min_spacing_critical),
                 DEFAULT_CRITICAL_MEMORY));
#ifdef __ANDROID__
    // On UMA mobile devices, scale buffer cache caps to physical RAM so 3-4 GB phones survive LMKD.
    const u64 host_ram_buf = Common::GetMemInfo().TotalPhysicalMemory;
    const u64 buf_min_cap = host_ram_buf < (5500ULL * 1024ULL * 1024ULL) ? 128_MiB : 384_MiB;
    const u64 buf_crit_cap = host_ram_buf < (5500ULL * 1024ULL * 1024ULL) ? 256_MiB : 640_MiB;
    minimum_memory = (std::min)(minimum_memory, buf_min_cap);
    critical_memory = (std::min)(critical_memory, buf_crit_cap);
#endif
}

template <class P>
BufferCache<P>::~BufferCache() = default;

template <class P>
void BufferCache<P>::RunGarbageCollector(bool aggressive_gc, u64 idle_frames) {
    const u64 ticks_to_destroy = idle_frames != 0 ? idle_frames : aggressive_gc ? 60 : 120;
    if (frame_tick <= ticks_to_destroy) {
        return;
    }
    int num_iterations = aggressive_gc ? 64 : 32;
    boost::container::small_vector<BufferId, 64> evicted;
    lru_cache.ForEachItemBelow(frame_tick - ticks_to_destroy, [&](BufferId buffer_id) {
        if (num_iterations == 0) { return true; }
        --num_iterations;
        const Buffer& buffer = slot_buffers[buffer_id];
        if (!aggressive_gc && gpu_modified_ranges.Intersects(buffer.CpuAddr(), buffer.SizeBytes())) {
            return false;
        }
        evicted.push_back(buffer_id);
        return false;
    });
    if constexpr (USE_MEMORY_MAPS) {
        DownloadBuffersMemory(evicted);
    } else {
        for (const BufferId buffer_id : evicted) {
            DownloadBufferMemory(slot_buffers[buffer_id]);
        }
    }
    for (const BufferId buffer_id : evicted) {
        DeleteBuffer(buffer_id);
    }
}

template <class P>
void BufferCache<P>::TickFrame() {
    // Homebrew console apps don't create or bind any channels, so this will be nullptr.
    if (!channel_state) {
        return;
    }
    runtime.TickFrame(slot_buffers);

    // Calculate hits and shots and move hit bits to the right
    auto& u_hits = channel_state->uniform_cache_hits;
    auto& u_shots = channel_state->uniform_cache_shots;
    const u32 hits = std::reduce(u_hits.begin(), u_hits.end());
    const u32 shots = std::reduce(u_shots.begin(), u_shots.end());
    std::copy_n(u_hits.begin(), u_hits.size() - 1, u_hits.begin() + 1);
    std::copy_n(u_shots.begin(), u_shots.size() - 1, u_shots.begin() + 1);
    channel_state->uniform_cache_hits[0] = 0;
    channel_state->uniform_cache_shots[0] = 0;

    const bool skip_preferred = hits * 256 < shots * 251;
    channel_state->uniform_buffer_skip_cache_size = skip_preferred ? DEFAULT_SKIP_CACHE_SIZE : 0;

    // If we can obtain the memory info, use it instead of the estimate.
    if (runtime.CanReportMemoryUsage()) {
        total_used_memory = runtime.GetDeviceMemoryUsage();
    }
    const bool use_lru = Settings::values.use_lru_cache.GetValue();
    const bool vram_gc = Settings::values.vram_garbage_collection.GetValue();
    const bool is_low_ram = detail::IsLowRamBufferHost();
    if (use_lru) {
        if (gpu_memory != nullptr && gpu_memory->UsesNativeTiling()) {
#ifdef __ANDROID__
            const auto s2 = ComputeSwitch2BufferThresholds(runtime.GetDeviceLocalMemory(), true);
            const u64 gc_threshold = vram_gc ? s2.expected : s2.critical;
            if (buffer_bytes >= gc_threshold) {
                RunGarbageCollector(buffer_bytes >= s2.critical);
            } else if ((vram_gc || is_low_ram) && (frame_tick % 30) == 0) {
                RunGarbageCollector(false, is_low_ram ? 300ULL : 1200ULL);
            }
#else
            const u64 dev_mem = runtime.GetDeviceLocalMemory();
            const u64 phys = dev_mem > 0 ? dev_mem : 8_GiB;
            const auto s2 = ComputeSwitch2BufferThresholds(phys, false);
            const u64 gc_threshold = vram_gc ? s2.expected : s2.critical;
            const bool vram_pressure = total_used_memory >= (phys * 90ULL) / 100ULL && buffer_bytes >= s2.expected / 2;
            if (buffer_bytes >= gc_threshold || vram_pressure) {
                RunGarbageCollector(buffer_bytes >= s2.critical || vram_pressure);
            } else if ((frame_tick % (vram_gc ? 60 : 120)) == 0) {
                RunGarbageCollector(false, is_low_ram ? 300ULL : (vram_gc ? 3600ULL : 7200ULL));
            }
#endif
        } else {
#ifdef __ANDROID__
            const u64 gc_threshold = vram_gc ? minimum_memory : critical_memory;
            if (buffer_bytes >= gc_threshold) {
                RunGarbageCollector(buffer_bytes >= critical_memory);
            } else if ((vram_gc || is_low_ram) && (frame_tick % (is_low_ram ? 30 : 60)) == 0) {
                RunGarbageCollector(false, is_low_ram ? 300ULL : 3600ULL);
            }
#else
            const u64 gc_threshold = vram_gc ? minimum_memory : critical_memory;
            if (buffer_bytes >= gc_threshold ||
                (total_used_memory >= critical_memory && buffer_bytes >= minimum_memory)) {
                RunGarbageCollector(total_used_memory >= critical_memory);
            } else if ((frame_tick % (is_low_ram ? 30 : 60)) == 0) {
                RunGarbageCollector(false, is_low_ram ? 300ULL : 3600ULL);
            }
#endif
        }
    }
    const u64 scratch_trim_cadence = is_low_ram ? 30ULL : 120ULL;
    if ((frame_tick % scratch_trim_cadence) == 0) {
        const size_t max_scratch = is_low_ram ? 2_MiB : 16_MiB;
        detail::ReleaseScratchBufferIfOversized(tmp_buffer, max_scratch);
        if (immediate_buffer_alloc.capacity() > max_scratch) {
            detail::ReleaseScratchBufferIfOversized(immediate_buffer_alloc, max_scratch);
            immediate_buffer_capacity = 0;
        }
    }
    ++frame_tick;
    delayed_destruction_ring.Tick();

    for (auto& buffer : async_buffers_death_ring) {
        runtime.FreeDeferredStagingBuffer(buffer);
    }
    async_buffers_death_ring.clear();
}

template <class P>
void BufferCache<P>::ForceFlushMemory() {
    RunGarbageCollector(true, 1);
    delayed_destruction_ring.ClearAll();
    for (auto& buffer : async_buffers_death_ring) {
        runtime.FreeDeferredStagingBuffer(buffer);
    }
    async_buffers_death_ring.clear();
    detail::ReleaseScratchBufferIfOversized(tmp_buffer, 0);
    detail::ReleaseScratchBufferIfOversized(immediate_buffer_alloc, 0);
    immediate_buffer_capacity = 0;
}

template <class P>
void BufferCache<P>::WriteMemory(DAddr device_addr, u64 size) {
    Nx2NoteListHostWrite(device_addr, size);
    if (IsRegionGpuModified(device_addr, size)) {
        ClearDownload(device_addr, size);
        gpu_modified_ranges.Subtract(device_addr, size);
    }
    const DAddr page_begin = Common::AlignDown(device_addr, DEVICE_PAGESIZE);
    const DAddr page_end = Common::AlignUp(device_addr + size, DEVICE_PAGESIZE);
    memory_tracker.MarkRegionAsCpuModified(
        device_addr, size,
        IsRegionGpuModified(page_begin, page_end - page_begin));
}

template <class P>
void BufferCache<P>::CachedWriteMemory(DAddr device_addr, u64 size) {
    Nx2NoteListHostWrite(device_addr, size);
    const bool is_dirty = IsRegionRegistered(device_addr, size);
    if (!is_dirty) {
        return;
    }
    DAddr aligned_start = Common::AlignDown(device_addr, DEVICE_PAGESIZE);
    DAddr aligned_end = Common::AlignUp(device_addr + size, DEVICE_PAGESIZE);
    if (!IsRegionGpuModified(aligned_start, aligned_end - aligned_start)) {
        WriteMemory(device_addr, size);
        return;
    }

    tmp_buffer.resize_destructive(size);
    device_memory.ReadBlockUnsafe(device_addr, tmp_buffer.data(), size);

    InlineMemoryImplementation(device_addr, size, tmp_buffer);
}

template <class P>
bool BufferCache<P>::OnCPUWrite(DAddr device_addr, u64 size) {
    const bool is_dirty = IsRegionRegistered(device_addr, size);
    if (!is_dirty) {
        return false;
    }
    const DAddr page_begin = Common::AlignDown(device_addr, DEVICE_PAGESIZE);
    const DAddr page_end = Common::AlignUp(device_addr + size, DEVICE_PAGESIZE);
    if (!VideoCore::Nx2IsActive() || Tegra::Nx2MayBeGpuWritten(page_begin, page_end - page_begin)) {
#ifdef __ANDROID__
        if (IsRegionGpuModified(page_begin, page_end - page_begin)) { return true; }
#else
        if (memory_tracker.IsRegionGpuModified(device_addr, size) ||
            IsRegionGpuModified(page_begin, page_end - page_begin)) { return true; }
#endif
    }
    WriteMemory(device_addr, size);
    return false;
}

template <class P>
std::optional<VideoCore::RasterizerDownloadArea> BufferCache<P>::GetFlushArea(DAddr device_addr,
                                                                              u64 size) {
    std::optional<VideoCore::RasterizerDownloadArea> area{};
    area.emplace();
    DAddr device_addr_start_aligned = Common::AlignDown(device_addr, Core::DEVICE_PAGESIZE);
    DAddr device_addr_end_aligned = Common::AlignUp(device_addr + size, Core::DEVICE_PAGESIZE);
    area->start_address = device_addr_start_aligned;
    area->end_address = device_addr_end_aligned;
    const u64 aligned_size = device_addr_end_aligned - device_addr_start_aligned;
    if ((VideoCore::Nx2IsActive() && !Tegra::Nx2MayBeGpuWritten(device_addr_start_aligned, aligned_size)) ||
        memory_tracker.IsRegionPreflushable(device_addr, size)) {
        area->preemtive = true;
        return area;
    }
    area->preemtive = !IsRegionGpuModified(device_addr_start_aligned, aligned_size);
    memory_tracker.MarkRegionAsPreflushable(device_addr_start_aligned,
                                            device_addr_end_aligned - device_addr_start_aligned);
    return area;
}

template <class P>
void BufferCache<P>::DownloadMemory(DAddr device_addr, u64 size) {
    if (VideoCore::Nx2IsActive()) {
        if (!Tegra::Nx2MayBeGpuWritten(device_addr, size)) { return; }
        const DAddr aligned = Common::AlignDown(device_addr, Core::DEVICE_PAGESIZE);
        memory_tracker.MarkRegionAsPreflushable(aligned, Common::AlignUp(device_addr + size, Core::DEVICE_PAGESIZE) - aligned);
    }
    ForEachBufferInRange(device_addr, size, [&](BufferId, Buffer& buffer) { DownloadBufferMemory(buffer, device_addr, size); });
}

template <class P>
void BufferCache<P>::DownloadAllGpuModified() {
    for (auto [buffer_id, buffer] : slot_buffers) {
        if (!buffer_id || buffer_id == NULL_BUFFER_ID || buffer->SizeBytes() == 0) {
            continue;
        }
        if (IsRegionGpuModified(buffer->CpuAddr(), buffer->SizeBytes())) {
            DownloadBufferMemory(*buffer);
        }
    }
}

template <class P>
void BufferCache<P>::InvalidateForLoadState(std::span<const std::pair<DAddr, std::size_t>> sequences) {
    static constexpr DAddr kMaxTrackableDAddr = 1ULL << 36;
    for (const auto& [addr, size] : sequences) {
        if (addr == 0 || size == 0 || addr >= kMaxTrackableDAddr) {
            continue;
        }
        const std::size_t safe_size = static_cast<std::size_t>(std::min<u64>(size, kMaxTrackableDAddr - addr));
        ClearDownload(addr, safe_size);
        gpu_modified_ranges.Subtract(addr, safe_size);
        WriteMemory(addr, safe_size);
    }
    for (auto [slot_id, buffer] : slot_buffers) {
        (void)slot_id;
        if (buffer && buffer->SizeBytes() > 0 && buffer->CpuAddr() != 0 &&
            buffer->CpuAddr() < kMaxTrackableDAddr) {
            const DAddr cpu_addr = buffer->CpuAddr();
            const std::size_t safe_size =
                static_cast<std::size_t>(std::min<u64>(buffer->SizeBytes(), kMaxTrackableDAddr - cpu_addr));
            ClearDownload(cpu_addr, safe_size);
            gpu_modified_ranges.Subtract(cpu_addr, safe_size);
            WriteMemory(cpu_addr, safe_size);
        }
    }
    for (auto& ch : channel_storage) {
        ch.dirty_uniform_buffers.fill(~u32{0});
        ch.fast_bound_uniform_buffers.fill(0);
        ch.uniform_buffer_binding_sizes.fill({});
    }
    enabled_vertex_buffers_mask = 0;
    v_buffer.fill({});
    ++vertex_buffers_serial;
}

template <class P>
void BufferCache<P>::ClearDownload(DAddr device_addr, u64 size) {
    async_downloads.DeleteAll(device_addr, size);
    uncommitted_gpu_modified_ranges.Subtract(device_addr, size);
    for (auto& interval_set : committed_gpu_modified_ranges) {
        interval_set.Subtract(device_addr, size);
    }
}

template <class P>
bool BufferCache<P>::DMACopy(GPUVAddr src_address, GPUVAddr dest_address, u64 amount) {
    const std::optional<DAddr> cpu_src_address = gpu_memory->GpuToCpuAddress(src_address);
    const std::optional<DAddr> cpu_dest_address = gpu_memory->GpuToCpuAddress(dest_address);
    if (!cpu_src_address || !cpu_dest_address) {
        return false;
    }
    const bool source_dirty = IsRegionRegistered(*cpu_src_address, amount);
    const bool dest_dirty = IsRegionRegistered(*cpu_dest_address, amount);
    if (!source_dirty && !dest_dirty) {
        return false;
    }

    ClearDownload(*cpu_dest_address, amount);

    BufferId buffer_a;
    BufferId buffer_b;
    do {
        channel_state->has_deleted_buffers = false;
        buffer_a = FindBuffer(*cpu_src_address, static_cast<u32>(amount));
        buffer_b = FindBuffer(*cpu_dest_address, static_cast<u32>(amount));
    } while (channel_state->has_deleted_buffers);
    auto& src_buffer = slot_buffers[buffer_a];
    auto& dest_buffer = slot_buffers[buffer_b];
    SynchronizeBuffer(src_buffer, *cpu_src_address, static_cast<u32>(amount));
    SynchronizeBuffer(dest_buffer, *cpu_dest_address, static_cast<u32>(amount));
    std::array copies{BufferCopy{
        .src_offset = src_buffer.Offset(*cpu_src_address),
        .dst_offset = dest_buffer.Offset(*cpu_dest_address),
        .size = amount,
    }};

    boost::container::small_vector<std::pair<DAddr, size_t>, 4> tmp_intervals;
    auto mirror = [&](DAddr base_address, DAddr base_address_end) {
        const u64 size = base_address_end - base_address;
        const DAddr diff = base_address - *cpu_src_address;
        const DAddr new_base_address = *cpu_dest_address + diff;
        tmp_intervals.push_back({new_base_address, size});
        if (AsyncBufferDownloads()) {
            uncommitted_gpu_modified_ranges.Add(new_base_address, size);
        }
    };
    gpu_modified_ranges.ForEachInRange(*cpu_src_address, amount, mirror);
    // This subtraction in this order is important for overlapping copies.
    gpu_modified_ranges.Subtract(*cpu_dest_address, amount);
    const bool has_new_downloads = tmp_intervals.size() != 0;
    for (const auto& pair : tmp_intervals) {
        gpu_modified_ranges.Add(pair.first, pair.second);
        if (VideoCore::Nx2IsActive()) {
            Tegra::Nx2MarkGpuWritten(pair.first, pair.second);
            Nx2NoteListWrite(buffer_b, pair.first, pair.second);
        }
    }
    const auto& copy = copies[0];
    src_buffer.MarkUsage(copy.src_offset, copy.size);
    dest_buffer.MarkUsage(copy.dst_offset, copy.size);
    runtime.CopyBuffer(dest_buffer, src_buffer, copies, true);
    if (has_new_downloads) {
        memory_tracker.MarkRegionAsGpuModified(*cpu_dest_address, amount);
        const bool should_sync = Settings::IsGPUFenceBehaviorBalanced() || Settings::IsGPUFenceBehaviorAccurate();
        if (should_sync) {
            runtime.Finish();
        }
    }

    if (!has_new_downloads) {
        Tegra::Memory::DeviceGuestMemoryScoped<u8, Tegra::Memory::GuestMemoryFlags::UnsafeReadWrite>
            tmp(device_memory, *cpu_src_address, amount, &tmp_buffer);
        tmp.SetAddressAndSize(*cpu_dest_address, amount);
    }
    return true;
}

template <class P>
bool BufferCache<P>::DMAClear(GPUVAddr dst_address, u64 amount, u32 value) {
    const std::optional<DAddr> cpu_dst_address = gpu_memory->GpuToCpuAddress(dst_address);
    if (!cpu_dst_address) {
        return false;
    }
    const size_t size = static_cast<size_t>(amount) * sizeof(u32);
    const bool dest_dirty = IsRegionRegistered(*cpu_dst_address, size);
    if (!dest_dirty) {
        return false;
    }
    if constexpr (requires { runtime.HasDeferredInlineOverlap(*cpu_dst_address, size); }) {
        if (runtime.HasDeferredInlineOverlap(*cpu_dst_address, size)) {
            runtime.FlushDeferredInlineCopies();
        }
    }
    ClearDownload(*cpu_dst_address, size);
    gpu_modified_ranges.Subtract(*cpu_dst_address, size);

    const BufferId buffer = FindBuffer(*cpu_dst_address, static_cast<u32>(size));
    Buffer& dest_buffer = slot_buffers[buffer];
    const u32 offset = dest_buffer.Offset(*cpu_dst_address);
    runtime.ClearBuffer(dest_buffer, offset, size, value);
    dest_buffer.MarkUsage(offset, size);
    if (VideoCore::Nx2IsActive()) {
        Tegra::Nx2MarkGpuWritten(*cpu_dst_address, size);
    }
    return true;
}

template <class P>
std::pair<typename P::Buffer*, u32> BufferCache<P>::ObtainBuffer(GPUVAddr gpu_addr, u32 size,
                                                                 ObtainBufferSynchronize sync_info,
                                                                 ObtainBufferOperation post_op) {
    const std::optional<DAddr> device_addr = gpu_memory->GpuToCpuAddress(gpu_addr);
    if (!device_addr) {
        return {&slot_buffers[NULL_BUFFER_ID], 0};
    }
    return ObtainCPUBuffer(*device_addr, size, sync_info, post_op);
}

template <class P>
std::pair<typename P::Buffer*, u32> BufferCache<P>::ObtainCPUBuffer(
    DAddr device_addr, u32 size, ObtainBufferSynchronize sync_info, ObtainBufferOperation post_op) {
    const BufferId buffer_id = FindBuffer(device_addr, size);
    Buffer& buffer = slot_buffers[buffer_id];

    // synchronize op
    switch (sync_info) {
    case ObtainBufferSynchronize::FullSynchronize:
        SynchronizeBuffer(buffer, device_addr, size);
        break;
    default:
        break;
    }

    switch (post_op) {
    case ObtainBufferOperation::MarkAsWritten:
        MarkWrittenBuffer(buffer_id, device_addr, size);
        break;
    case ObtainBufferOperation::DiscardWrite: {
        ClearDownload(device_addr, size);
        gpu_modified_ranges.Subtract(device_addr, size);
        break;
    }
    default:
        break;
    }

    const u32 offset = buffer.Offset(device_addr);
    buffer.MarkUsage(offset, size);
    return {&buffer, offset};
}

template <class P>
void BufferCache<P>::BindGraphicsUniformBuffer(size_t stage, u32 index, GPUVAddr gpu_addr,
                                               u32 size) {
    const std::optional<DAddr> device_addr = gpu_memory->GpuToCpuAddress(gpu_addr);
    if (!device_addr) {
        channel_state->uniform_buffers[stage][index] = NULL_BINDING;
        return;
    }
    const Binding binding{
        .device_addr = *device_addr,
        .size = size,
        .buffer_id = BufferId{},
    };
    channel_state->uniform_buffers[stage][index] = binding;
}

template <class P>
void BufferCache<P>::DisableGraphicsUniformBuffer(size_t stage, u32 index) {
    auto& current = channel_state->uniform_buffers[stage][index];
    if (current.device_addr == 0 && current.size == 0 && !current.buffer_id) [[likely]] {
        return;
    }
    current = NULL_BINDING;
}

template <class P>
void BufferCache<P>::UpdateGraphicsBuffers(bool is_indexed) {
    do {
        channel_state->has_deleted_buffers = false;
        DoUpdateGraphicsBuffers(is_indexed);
    } while (channel_state->has_deleted_buffers);
}

template <class P>
void BufferCache<P>::UpdateComputeBuffers() {
    do {
        channel_state->has_deleted_buffers = false;
        DoUpdateComputeBuffers();
    } while (channel_state->has_deleted_buffers);
}

template <class P>
void BufferCache<P>::BindHostGeometryBuffers(bool is_indexed) {
    if constexpr (requires { runtime.HasDeferredInlineCopies(); }) {
        if (runtime.HasDeferredInlineCopies()) {
            bool overlap = false;
            if (is_indexed) {
                const auto& ib = channel_state->index_buffer;
                if (ib.size > 0 && runtime.HasDeferredInlineOverlap(ib.device_addr, ib.size)) {
                    overlap = true;
                }
            }
            if (!overlap) {
                for (const auto& vb : channel_state->vertex_buffers) {
                    if (vb.size > 0 && runtime.HasDeferredInlineOverlap(vb.device_addr, vb.size)) {
                        overlap = true;
                        break;
                    }
                }
            }
            if (!overlap && current_draw_indirect) {
                const auto& cb = channel_state->count_buffer_binding;
                const auto& ib_ind = channel_state->indirect_buffer_binding;
                if ((cb.size > 0 && runtime.HasDeferredInlineOverlap(cb.device_addr, cb.size)) ||
                    (ib_ind.size > 0 && runtime.HasDeferredInlineOverlap(ib_ind.device_addr, ib_ind.size))) {
                    overlap = true;
                }
            }
            if (overlap) {
                runtime.FlushDeferredInlineCopies();
            }
        }
    }
    if (is_indexed) {
        BindHostIndexBuffer();
    } else if constexpr (!HAS_FULL_INDEX_AND_PRIMITIVE_SUPPORT) {
        const auto& draw_state = maxwell3d->draw_manager.draw_state;
        if (draw_state.topology == Maxwell::PrimitiveTopology::Quads ||
            draw_state.topology == Maxwell::PrimitiveTopology::QuadStrip) {
            runtime.BindQuadIndexBuffer(draw_state.topology, draw_state.vertex_buffer.first,
                                        draw_state.vertex_buffer.count);
        }
    }
    BindHostVertexBuffers();
    BindHostTransformFeedbackBuffers();
    if (current_draw_indirect) {
        BindHostDrawIndirectBuffers();
    }
}

template <class P>
void BufferCache<P>::BindHostStageBuffers(size_t stage) {
    BindHostGraphicsUniformBuffers(stage);
    if (channel_state->enabled_storage_buffers[stage] != 0) {
        BindHostGraphicsStorageBuffers(stage);
    }
    if (channel_state->enabled_texture_buffers[stage] != 0) {
        BindHostGraphicsTextureBuffers(stage);
    }
}

template <class P>
void BufferCache<P>::BindHostComputeBuffers() {
    if constexpr (requires { runtime.HasDeferredInlineCopies(); }) {
        if (runtime.HasDeferredInlineCopies()) {
            runtime.FlushDeferredInlineCopies();
        }
    }
    BindHostComputeUniformBuffers();
    if (channel_state->enabled_compute_storage_buffers != 0) {
        BindHostComputeStorageBuffers();
    }
    if (channel_state->enabled_compute_texture_buffers != 0) {
        BindHostComputeTextureBuffers();
    }
    if (any_buffer_uploaded) {
        runtime.PostCopyBarrier();
        any_buffer_uploaded = false;
    }
}

template <class P>
void BufferCache<P>::SetUniformBuffersState(const std::array<u32, NUM_STAGES>& mask,
                                            const UniformBufferSizes* sizes) {
    if (channel_state->enabled_uniform_buffer_masks != mask) {
        channel_state->fast_bound_uniform_buffers.fill(0);
        if constexpr (HAS_PERSISTENT_UNIFORM_BUFFER_BINDINGS) {
            channel_state->dirty_uniform_buffers.fill(~u32{0});
            channel_state->uniform_buffer_binding_sizes.fill({});
        }
    }
    channel_state->enabled_uniform_buffer_masks = mask;
    channel_state->uniform_buffer_sizes = sizes;
}

template <class P>
void BufferCache<P>::SetComputeUniformBufferState(u32 mask,
                                                  const ComputeUniformBufferSizes* sizes) {
    channel_state->enabled_compute_uniform_buffer_mask = mask;
    channel_state->compute_uniform_buffer_sizes = sizes;
}

template <class P>
void BufferCache<P>::UnbindGraphicsStorageBuffers(size_t stage) {
    if constexpr (requires { runtime.GetMaxStorageBuffers(); }) {
        const u32 count =
            static_cast<u32>(std::popcount(channel_state->enabled_storage_buffers[stage]));
        channel_state->total_graphics_storage_buffers =
            channel_state->total_graphics_storage_buffers >= count
                ? channel_state->total_graphics_storage_buffers - count
                : 0;
    }
    channel_state->enabled_storage_buffers[stage] = 0;
    channel_state->written_storage_buffers[stage] = 0;
    channel_state->scratch_storage_buffers[stage] = 0;
}

template <class P>
bool BufferCache<P>::BindGraphicsStorageBuffer(size_t stage, size_t ssbo_index, u32 cbuf_index,
                                               u32 cbuf_offset, bool is_written,
                                               u32 indirect_offset) {
    if (ssbo_index >= channel_state->storage_buffers[stage].size()) [[unlikely]] {
        static std::atomic<bool> logged_graphics_ssbo_oob{false};
        if (!logged_graphics_ssbo_oob.exchange(true, std::memory_order_relaxed)) {
            LOG_ERROR(HW_GPU,
                      "Graphics storage buffer index {} exceeds maximum storage buffer count {}",
                      ssbo_index, channel_state->storage_buffers[stage].size());
        }
        return false;
    }
    const bool already_enabled =
        ((channel_state->enabled_storage_buffers[stage] >> ssbo_index) & 1U) != 0;
    channel_state->enabled_storage_buffers[stage] |= 1U << ssbo_index;
    if constexpr (requires { runtime.GetMaxStorageBuffers(); }) {
        if (!already_enabled) {
            const u32 max_bindings = runtime.GetMaxStorageBuffers();
            const u32 current_total = channel_state->total_graphics_storage_buffers++;
            if (current_total >= max_bindings) [[unlikely]] {
                static std::atomic<bool> logged_graphics_ssbo_limit{false};
                if (!logged_graphics_ssbo_limit.exchange(true, std::memory_order_relaxed)) {
                    LOG_WARNING(HW_GPU,
                                "Graphics storage buffer count ({}) exceeds device "
                                "maxDescriptorSetStorageBuffers ({}); binding null descriptor to "
                                "preserve descriptor stream alignment",
                                current_total + 1, max_bindings);
                }
                channel_state->storage_buffers[stage][ssbo_index] = NULL_BINDING;
                return false;
            }
        }
    }
    channel_state->written_storage_buffers[stage] |= (is_written ? 1U : 0U) << ssbo_index;

    if (cbuf_index == Shader::GS_SCRATCH_CBUF_INDEX) {
        // Not guest memory: BindHostGraphicsStorageBuffers binds the host's scratch buffer.
        channel_state->scratch_storage_buffers[stage] |= 1U << ssbo_index;
        return true;
    }

    const auto& cbufs = maxwell3d->state.shader_stages[stage];
    GPUVAddr ssbo_addr = cbufs.const_buffers[cbuf_index].address + cbuf_offset;
    if (indirect_offset != ~0U) {
        const GPUVAddr holder = gpu_memory->Read<u64>(ssbo_addr);
        if (holder == 0) {
            channel_state->storage_buffers[stage][ssbo_index] = NULL_BINDING;
            return false;
        }
        ssbo_addr = holder + indirect_offset;
    }
    channel_state->storage_buffers[stage][ssbo_index] = StorageBufferBinding(
        ssbo_addr, cbuf_index, is_written,
        maxwell3d->GetNativeMacroEngine().native_turing || indirect_offset != ~0U);
    return (channel_state->storage_buffers[stage][ssbo_index].buffer_id != NULL_BUFFER_ID);
}

template <class P>
void BufferCache<P>::UnbindGraphicsTextureBuffers(size_t stage) {
    channel_state->enabled_texture_buffers[stage] = 0;
    channel_state->written_texture_buffers[stage] = 0;
    channel_state->image_texture_buffers[stage] = 0;
}

template <class P>
void BufferCache<P>::BindGraphicsTextureBuffer(size_t stage, size_t tbo_index, GPUVAddr gpu_addr,
                                               u32 size, PixelFormat format, bool is_written,
                                               bool is_image) {
    channel_state->enabled_texture_buffers[stage] |= 1U << tbo_index;
    channel_state->written_texture_buffers[stage] |= (is_written ? 1U : 0U) << tbo_index;
    if constexpr (SEPARATE_IMAGE_BUFFERS_BINDINGS) {
        channel_state->image_texture_buffers[stage] |= (is_image ? 1U : 0U) << tbo_index;
    }
    channel_state->texture_buffers[stage][tbo_index] =
        GetTextureBufferBinding(gpu_addr, size, format);
}

template <class P>
void BufferCache<P>::UnbindComputeStorageBuffers() {
    if constexpr (requires { runtime.GetMaxStorageBuffers(); }) {
        const u32 count =
            static_cast<u32>(std::popcount(channel_state->enabled_compute_storage_buffers));
        channel_state->total_compute_storage_buffers =
            channel_state->total_compute_storage_buffers >= count
                ? channel_state->total_compute_storage_buffers - count
                : 0;
    }
    channel_state->enabled_compute_storage_buffers = 0;
    channel_state->written_compute_storage_buffers = 0;
    channel_state->image_compute_texture_buffers = 0;
}

template <class P>
void BufferCache<P>::BindComputeStorageBuffer(size_t ssbo_index, u32 cbuf_index, u32 cbuf_offset,
                                              bool is_written, u32 indirect_offset) {
    if (ssbo_index >= channel_state->compute_storage_buffers.size()) [[unlikely]] {
        static std::atomic<bool> logged_compute_ssbo_oob{false};
        if (!logged_compute_ssbo_oob.exchange(true, std::memory_order_relaxed)) {
            LOG_ERROR(HW_GPU, "Storage buffer index {} exceeds maximum storage buffer count",
                      ssbo_index);
        }
        return;
    }
    const bool already_enabled =
        ((channel_state->enabled_compute_storage_buffers >> ssbo_index) & 1U) != 0;
    channel_state->enabled_compute_storage_buffers |= 1U << ssbo_index;
    if constexpr (requires { runtime.GetMaxStorageBuffers(); }) {
        if (!already_enabled) {
            const u32 max_bindings = runtime.GetMaxStorageBuffers();
            const u32 current_total = channel_state->total_compute_storage_buffers++;
            if (current_total >= max_bindings) [[unlikely]] {
                static std::atomic<bool> logged_compute_ssbo_limit{false};
                if (!logged_compute_ssbo_limit.exchange(true, std::memory_order_relaxed)) {
                    LOG_WARNING(HW_GPU,
                                "Compute storage buffer count ({}) exceeds device "
                                "maxDescriptorSetStorageBuffers ({}); binding null descriptor to "
                                "preserve descriptor stream alignment",
                                current_total + 1, max_bindings);
                }
                channel_state->compute_storage_buffers[ssbo_index] = NULL_BINDING;
                return;
            }
        }
    }
    const auto& launch_desc = kepler_compute->launch_description;
    if (cbuf_index >= launch_desc.const_buffer_config.size() ||
        ((launch_desc.const_buffer_enable_mask >> cbuf_index) & 1U) == 0) {
        // F-02: In NVN / QMD compute shaders with conditional branches, an unused cbuf bank may
        // legitimately remain disabled in const_buffer_enable_mask for a given dispatch.
        // Explicitly bind NULL_BINDING (never leaving a stale buffer from a prior dispatch) and
        // log once per cbuf index instead of spamming on every dispatch.
        channel_state->compute_storage_buffers[ssbo_index] = NULL_BINDING;
        channel_state->written_compute_storage_buffers &= ~(1U << ssbo_index);
        if (cbuf_index < 32U) {
            static std::atomic<u32> logged_disabled_cbuf_mask{0};
            const u32 bit = 1U << cbuf_index;
            if ((logged_disabled_cbuf_mask.fetch_or(bit, std::memory_order_relaxed) & bit) == 0) {
                LOG_WARNING(HW_GPU,
                            "Compute SSBO {} references disabled QMD cbuf {} (enable_mask={:#x}); "
                            "binding null buffer (logged once per cbuf index)",
                            ssbo_index, cbuf_index, launch_desc.const_buffer_enable_mask.Value());
            }
        } else {
            static std::atomic<bool> logged_oob_cbuf{false};
            if (!logged_oob_cbuf.exchange(true, std::memory_order_relaxed)) {
                LOG_WARNING(HW_GPU,
                            "Compute SSBO {} references out-of-range QMD cbuf {} (max {}); "
                            "binding null buffer",
                            ssbo_index, cbuf_index, launch_desc.const_buffer_config.size());
            }
        }
        return;
    }

    const auto& cbuf = launch_desc.const_buffer_config[cbuf_index];
    const GPUVAddr cbuf_base = kepler_compute->ConstBufferAddress(cbuf_index);
    if (cbuf_base == 0 || (cbuf.size > 0 && cbuf_offset >= cbuf.size)) {
        channel_state->compute_storage_buffers[ssbo_index] = NULL_BINDING;
        channel_state->written_compute_storage_buffers &= ~(1U << ssbo_index);
        return;
    }
    GPUVAddr ssbo_addr = cbuf_base + cbuf_offset;
    if (indirect_offset != ~0U) {
        const GPUVAddr holder = gpu_memory->Read<u64>(ssbo_addr);
        if (holder == 0) {
            channel_state->compute_storage_buffers[ssbo_index] = NULL_BINDING;
            channel_state->written_compute_storage_buffers &= ~(1U << ssbo_index);
            return;
        }
        ssbo_addr = holder + indirect_offset;
    }
    const Binding binding = StorageBufferBinding(
        ssbo_addr, cbuf_index, is_written,
        kepler_compute->IsNativeMode() || indirect_offset != ~0U);
    channel_state->compute_storage_buffers[ssbo_index] = binding;
    if (is_written && binding.buffer_id != NULL_BUFFER_ID) {
        channel_state->written_compute_storage_buffers |= 1U << ssbo_index;
    } else {
        channel_state->written_compute_storage_buffers &= ~(1U << ssbo_index);
    }
}

template <class P>
void BufferCache<P>::UnbindComputeTextureBuffers() {
    channel_state->enabled_compute_texture_buffers = 0;
    channel_state->written_compute_texture_buffers = 0;
    channel_state->image_compute_texture_buffers = 0;
}

template <class P>
void BufferCache<P>::BindComputeTextureBuffer(size_t tbo_index, GPUVAddr gpu_addr, u32 size,
                                              PixelFormat format, bool is_written, bool is_image) {
    if (tbo_index >= channel_state->compute_texture_buffers.size()) [[unlikely]] {
        LOG_ERROR(HW_GPU, "Texture buffer index {} exceeds maximum texture buffer count",
                  tbo_index);
        return;
    }
    channel_state->enabled_compute_texture_buffers |= 1U << tbo_index;
    channel_state->written_compute_texture_buffers |= (is_written ? 1U : 0U) << tbo_index;
    if constexpr (SEPARATE_IMAGE_BUFFERS_BINDINGS) {
        channel_state->image_compute_texture_buffers |= (is_image ? 1U : 0U) << tbo_index;
    }
    channel_state->compute_texture_buffers[tbo_index] =
        GetTextureBufferBinding(gpu_addr, size, format);
}

template <class P>
void BufferCache<P>::FlushCachedWrites() {
    memory_tracker.FlushCachedWrites();
}

template <class P>
bool BufferCache<P>::HasUncommittedFlushes() const noexcept {
    return !uncommitted_gpu_modified_ranges.Empty() || !committed_gpu_modified_ranges.empty();
}

template <class P>
void BufferCache<P>::AccumulateFlushes() {
    if (uncommitted_gpu_modified_ranges.Empty()) {
        return;
    }
    committed_gpu_modified_ranges.emplace_back(std::move(uncommitted_gpu_modified_ranges));
}

template <class P>
bool BufferCache<P>::ShouldWaitAsyncFlushes() const noexcept {
    return (!async_buffers.empty() && async_buffers.front().has_value());
}

template <class P>
void BufferCache<P>::CommitAsyncFlushesHigh() {
    AccumulateFlushes();

    if (committed_gpu_modified_ranges.empty()) {
        async_buffers.emplace_back(std::optional<Async_Buffer>{});
        return;
    }

    auto it = committed_gpu_modified_ranges.begin();
    while (it != committed_gpu_modified_ranges.end()) {
        auto& current_intervals = *it;
        auto next_it = std::next(it);
        while (next_it != committed_gpu_modified_ranges.end()) {
            next_it->ForEach([&current_intervals](DAddr start, DAddr end) {
                current_intervals.Subtract(start, end - start);
            });
            next_it++;
        }
        it++;
    }

    boost::container::small_vector<std::pair<BufferCopy, BufferId>, 16> downloads;
    u64 total_size_bytes = 0;
    u64 largest_copy = 0;
    for (const Common::RangeSet<DAddr>& range_set : committed_gpu_modified_ranges) {
        range_set.ForEach([&](DAddr interval_lower, DAddr interval_upper) {
            const std::size_t size = interval_upper - interval_lower;
            const DAddr device_addr = interval_lower;
            ForEachBufferInRange(device_addr, size, [&](BufferId buffer_id, Buffer& buffer) {
                const DAddr buffer_start = buffer.CpuAddr();
                const DAddr buffer_end = buffer_start + buffer.SizeBytes();
                const DAddr new_start = (std::max)(buffer_start, device_addr);
                const DAddr new_end = (std::min)(buffer_end, device_addr + size);
                memory_tracker.ForEachDownloadRange(
                    new_start, new_end - new_start, false,
                    [&](u64 device_addr_out, u64 range_size) {
                        const DAddr buffer_addr = buffer.CpuAddr();
                        const auto add_download = [&](DAddr start, DAddr end) {
                            const u64 new_offset = start - buffer_addr;
                            const u64 new_size = end - start;
                            downloads.push_back({
                                BufferCopy{
                                    .src_offset = new_offset,
                                    .dst_offset = total_size_bytes,
                                    .size = new_size,
                                },
                                buffer_id,
                            });
                            // Align up to avoid cache conflicts
                            constexpr u64 align = 64ULL;
                            constexpr u64 mask = ~(align - 1ULL);
                            total_size_bytes += (new_size + align - 1) & mask;
                            largest_copy = (std::max)(largest_copy, new_size);
                        };

                        gpu_modified_ranges.ForEachInRange(device_addr_out, range_size,
                                                           add_download);
                    });
            });
        });
    }
    committed_gpu_modified_ranges.clear();
    if (downloads.empty()) {
        async_buffers.emplace_back(std::optional<Async_Buffer>{});
        return;
    }
    if (!async_buffers_death_ring.empty()) {
        for (auto& buffer : async_buffers_death_ring) {
            runtime.FreeDeferredStagingBuffer(buffer);
        }
        async_buffers_death_ring.clear();
    }
    auto download_staging = runtime.DownloadStagingBuffer(total_size_bytes, true);
    if (download_staging.mapped_span.empty() || download_staging.mapped_span.data() == nullptr) {
        LOG_WARNING(HW_GPU, "Failed to allocate async download staging buffer ({} bytes)",
                    total_size_bytes);
        async_buffers.emplace_back(std::optional<Async_Buffer>{});
        return;
    }
    boost::container::small_vector<BufferCopy, 4> normalized_copies;
    runtime.PreCopyBarrier();
    for (auto& [copy, buffer_id] : downloads) {
        copy.dst_offset += download_staging.offset;
        const std::array copies{copy};
        BufferCopy second_copy{copy};
        Buffer& buffer = slot_buffers[buffer_id];
        second_copy.src_offset = static_cast<size_t>(buffer.CpuAddr()) + copy.src_offset;
        const DAddr orig_device_addr = static_cast<DAddr>(second_copy.src_offset);
        async_downloads.Add(orig_device_addr, copy.size);
        buffer.MarkUsage(copy.src_offset, copy.size);
        runtime.CopyBuffer(download_staging.buffer, buffer, copies, false);
        normalized_copies.push_back(second_copy);
    }
    runtime.PostCopyBarrier();
    pending_downloads.emplace_back(std::move(normalized_copies));
    async_buffers.emplace_back(download_staging);
}

template <class P>
void BufferCache<P>::CommitAsyncFlushes() {
    CommitAsyncFlushesHigh();
}

template <class P>
void BufferCache<P>::PopAsyncFlushes() {
    PopAsyncBuffers();
}

template <class P>
void BufferCache<P>::PopAsyncBuffers() {
    if (async_buffers.empty()) {
        return;
    }
    if (!async_buffers.front().has_value()) {
        async_buffers.pop_front();
        return;
    }
    auto& downloads = pending_downloads.front();
    auto& async_buffer = async_buffers.front();
    const auto subtract_gpu_modified = [&](DAddr start, DAddr end) {
        if (start >= end) {
            return;
        }
        boost::container::small_vector<std::pair<DAddr, DAddr>, 4> pending_writes;
        auto collect_pending = [&](const Common::RangeSet<DAddr>& ranges) {
            ranges.ForEachInRange(start, end - start, [&](DAddr ps, DAddr pe) {
                pending_writes.emplace_back((std::max)(start, ps), (std::min)(end, pe));
            });
        };
        collect_pending(uncommitted_gpu_modified_ranges);
        for (const auto& committed : committed_gpu_modified_ranges) {
            collect_pending(committed);
        }
        if (pending_writes.empty()) {
            gpu_modified_ranges.Subtract(start, end - start);
            return;
        }
        std::sort(pending_writes.begin(), pending_writes.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        DAddr cursor = start;
        for (const auto& [ps, pe] : pending_writes) {
            if (ps > cursor) {
                gpu_modified_ranges.Subtract(cursor, ps - cursor);
            }
            if (pe > cursor) {
                cursor = pe;
            }
        }
        if (cursor < end) {
            gpu_modified_ranges.Subtract(cursor, end - cursor);
        }
    };
    u8* base = async_buffer->mapped_span.data();
    if (base == nullptr || async_buffer->mapped_span.empty()) {
        LOG_WARNING(HW_GPU, "Skipping async download pop with empty staging buffer");
        for (const auto& copy : downloads) {
            const DAddr device_addr = static_cast<DAddr>(copy.src_offset);
            async_downloads.Subtract(device_addr, copy.size, subtract_gpu_modified);
        }
        async_buffers.pop_front();
        pending_downloads.pop_front();
        return;
    }
    const size_t base_offset = async_buffer->offset;
    for (const auto& copy : downloads) {
        const DAddr device_addr = static_cast<DAddr>(copy.src_offset);
        const u64 dst_offset = copy.dst_offset - base_offset;
        const u8* read_mapped_memory = base + dst_offset;
        async_downloads.ForEachInRange(device_addr, copy.size, [&](DAddr start, DAddr end, s32) {
            device_memory.WriteBlockUnsafe(start, &read_mapped_memory[start - device_addr],
                                           end - start);
        });
        async_downloads.Subtract(device_addr, copy.size, subtract_gpu_modified);
    }
    async_buffers_death_ring.emplace_back(*async_buffer);
    async_buffers.pop_front();
    pending_downloads.pop_front();
}

template <class P>
bool BufferCache<P>::IsRegionGpuModified(DAddr addr, size_t size) {
    bool is_dirty = false;
    gpu_modified_ranges.ForEachInRange(addr, size, [&](DAddr, DAddr) { is_dirty = true; });
    return is_dirty;
}

template <class P>
bool BufferCache<P>::IsRegionFullyGpuModified(DAddr addr, size_t size) {
    if (size == 0) {
        return true;
    }
    size_t covered = 0;
    gpu_modified_ranges.ForEachInRange(addr, size,
                                       [&](DAddr lower, DAddr upper) { covered += upper - lower; });
    return covered == size;
}

template <class P>
bool BufferCache<P>::ComputeWritesHoldGpuData() {
    bool holds = true;
    ForEachEnabledBit(channel_state->enabled_compute_storage_buffers &
                          channel_state->written_compute_storage_buffers,
                      [&](u32 index) {
                          const Binding& binding = channel_state->compute_storage_buffers[index];
                          holds &= IsRegionFullyGpuModified(binding.device_addr, binding.size);
                      });
    ForEachEnabledBit(channel_state->enabled_compute_texture_buffers &
                          channel_state->written_compute_texture_buffers,
                      [&](u32 index) {
                          const Binding& binding = channel_state->compute_texture_buffers[index];
                          holds &= IsRegionFullyGpuModified(binding.device_addr, binding.size);
                      });
    return holds;
}

template <class P>
bool BufferCache<P>::IsRegionRegistered(DAddr addr, size_t size) {
    const DAddr end_addr = addr + size;
    const u64 page_end = (std::min)(Common::DivCeil(end_addr, CACHING_PAGESIZE),
                                    static_cast<u64>(page_table.size()));
    for (u64 page = addr >> CACHING_PAGEBITS; page < page_end;) {
        const BufferId buffer_id = page_table[page];
        if (!buffer_id) {
            ++page;
            continue;
        }
        Buffer& buffer = slot_buffers[buffer_id];
        const DAddr buf_start_addr = buffer.CpuAddr();
        const DAddr buf_end_addr = buf_start_addr + buffer.SizeBytes();
        if (buf_start_addr < end_addr && addr < buf_end_addr) {
            return true;
        }
        page = Common::DivCeil(end_addr, CACHING_PAGESIZE);
    }
    return false;
}

template <class P>
bool BufferCache<P>::IsRegionCpuModified(DAddr addr, size_t size) {
    return memory_tracker.IsRegionCpuModified(addr, size);
}

template <class P>
void BufferCache<P>::BindHostIndexBuffer() {
    if (channel_state->index_buffer.buffer_id == NULL_BUFFER_ID || channel_state->index_buffer.size == 0) {
        return;
    }
    Buffer& buffer = slot_buffers[channel_state->index_buffer.buffer_id];
    TouchBuffer(buffer, channel_state->index_buffer.buffer_id);
    const u32 offset = buffer.Offset(channel_state->index_buffer.device_addr);
    const u32 size = channel_state->index_buffer.size;
    const auto& draw_state = maxwell3d->draw_manager.draw_state;
    if constexpr (!IS_OPENGL && !HAS_FULL_INDEX_AND_PRIMITIVE_SUPPORT &&
                  USE_MEMORY_MAPS_FOR_UPLOADS && requires { runtime.MaxStreamUploadSize(); }) {
        using PrimitiveTopology = Tegra::Engines::Maxwell3D::Regs::PrimitiveTopology;
        using IndexFormat = Tegra::Engines::Maxwell3D::Regs::IndexFormat;
        const bool prefer_cpu_expand =
            g_prefer_cpu_index_expansion.load(std::memory_order_relaxed) ||
            Core::PerfBottleneck::Instance().IsGpuBound();
        const u32 num_indices = draw_state.index_buffer.count;
        const bool is_quad = draw_state.topology == PrimitiveTopology::Quads;
        const bool is_quad_strip = draw_state.topology == PrimitiveTopology::QuadStrip;
        const bool needs_quad_expand = (is_quad || is_quad_strip) && num_indices >= 4U;
        const bool needs_u8_expand =
            !is_quad && !is_quad_strip &&
            draw_state.index_buffer.format == IndexFormat::UnsignedByte &&
            !g_host_supports_uint8_index.load(std::memory_order_relaxed);
        const bool has_inline = !draw_state.inline_index_draw_indexes.empty();
        if (prefer_cpu_expand && (needs_quad_expand || needs_u8_expand) && num_indices > 0U &&
            num_indices <= 16384U && draw_state.index_buffer.first == 0U &&
            (has_inline || !IsRegionGpuModified(channel_state->index_buffer.device_addr, size))) {
            const u32 elem_size = static_cast<u32>(draw_state.index_buffer.FormatSizeInBytes());
            const size_t src_needed = static_cast<size_t>(num_indices) * elem_size;
            const size_t avail_src = has_inline ? draw_state.inline_index_draw_indexes.size() : size;
            if (src_needed > 0 && src_needed <= avail_src) {
                const auto fetch_src = [&]() -> const u8* {
                    if (has_inline) {
                        return draw_state.inline_index_draw_indexes.data();
                    }
                    tmp_buffer.resize_destructive(src_needed);
                    device_memory.ReadBlockUnsafe(channel_state->index_buffer.device_addr,
                                                  tmp_buffer.data(), src_needed);
                    return tmp_buffer.data();
                };
                if (needs_quad_expand) {
                    const u32 num_prims =
                        is_quad_strip ? ((num_indices - 2U) / 2U) : (num_indices / 4U);
                    const u32 num_tri_indices = num_prims * 6U;
                    const size_t out_bytes = static_cast<size_t>(num_tri_indices) * sizeof(u32);
                    if (num_tri_indices > 0 && out_bytes <= runtime.MaxStreamUploadSize()) {
                        auto upload = runtime.UploadStagingBuffer(out_bytes);
                        if (upload.buffer != decltype(upload.buffer){} &&
                            upload.mapped_span.size() >= out_bytes) {
                            const u8* src_ptr = fetch_src();
                            detail::ExpandQuadIndicesToTrianglesU32(
                                src_ptr, reinterpret_cast<u32*>(upload.mapped_span.data()),
                                num_prims, elem_size, is_quad_strip);
                            runtime.BindIndexBuffer(PrimitiveTopology::Triangles,
                                                    IndexFormat::UnsignedInt, 0U, num_tri_indices,
                                                    upload.buffer, static_cast<u32>(upload.offset),
                                                    static_cast<u32>(out_bytes));
                            return;
                        }
                    }
                } else if (needs_u8_expand) {
                    const size_t out_bytes = static_cast<size_t>(num_indices) * sizeof(u16);
                    if (out_bytes <= runtime.MaxStreamUploadSize()) {
                        auto upload = runtime.UploadStagingBuffer(out_bytes);
                        if (upload.buffer != decltype(upload.buffer){} &&
                            upload.mapped_span.size() >= out_bytes) {
                            const u8* src_ptr = fetch_src();
                            detail::ExpandUint8IndicesToUint16(
                                src_ptr, reinterpret_cast<u16*>(upload.mapped_span.data()),
                                num_indices);
                            runtime.BindIndexBuffer(draw_state.topology,
                                                    IndexFormat::UnsignedShort, 0U, num_indices,
                                                    upload.buffer, static_cast<u32>(upload.offset),
                                                    static_cast<u32>(out_bytes));
                            return;
                        }
                    }
                }
            }
        }
    }
    if (draw_state.inline_index_draw_indexes.empty()) {
        SynchronizeBuffer(buffer, channel_state->index_buffer.device_addr, size);
    } else {
        if constexpr (USE_MEMORY_MAPS_FOR_UPLOADS) {
            auto upload_staging = runtime.UploadStagingBuffer(size);
            if (upload_staging.mapped_span.empty()) {
                runtime.Finish();
                upload_staging = runtime.UploadStagingBuffer(size);
            }
            if (!upload_staging.mapped_span.empty()) {
                std::array<BufferCopy, 1> copies{{BufferCopy{.src_offset = upload_staging.offset, .dst_offset = 0, .size = size}}};
                std::memcpy(upload_staging.mapped_span.data(), draw_state.inline_index_draw_indexes.data(), size);
                runtime.CopyBuffer(buffer, upload_staging.buffer, copies, true);
            } else if (!UploadSpanChunked(
                           buffer, 0,
                           std::span<const u8>{draw_state.inline_index_draw_indexes.data(), size})) {
                LOG_ERROR(HW_GPU,
                          "Failed to upload inline index buffer ({} bytes) even after GPU drain and chunking",
                          size);
                return;
            }
        } else {
            buffer.ImmediateUpload(0, draw_state.inline_index_draw_indexes);
        }
    }
    if constexpr (HAS_FULL_INDEX_AND_PRIMITIVE_SUPPORT) {
        const u32 new_offset = offset + draw_state.index_buffer.first * u32(draw_state.index_buffer.FormatSizeInBytes());
        runtime.BindIndexBuffer(buffer, new_offset, size);
    } else {
        buffer.MarkUsage(offset, size);
        runtime.BindIndexBuffer(draw_state.topology, draw_state.index_buffer.format, draw_state.index_buffer.first, draw_state.index_buffer.count, buffer, offset, size);
    }
}

template <class P>
void BufferCache<P>::BindHostVertexBuffer(u32 index, Buffer& buffer, u32 offset, u32 size,
                                          u32 stride) {
    if constexpr (IS_OPENGL) {
        runtime.BindVertexBuffer(index, buffer, offset, size, stride);
    } else {
        runtime.BindVertexBuffer(index, buffer.Handle(), offset, size, stride);
    }
}

template <class P>
Binding& BufferCache<P>::VertexBufferSlot(u32 index) {
    ASSERT(index < NUM_VERTEX_BUFFERS);
    return v_buffer[index];
}

template <class P>
const Binding& BufferCache<P>::VertexBufferSlot(u32 index) const {
    ASSERT(index < NUM_VERTEX_BUFFERS);
    return v_buffer[index];
}

template <class P>
void BufferCache<P>::UpdateVertexBufferSlot(u32 index, const Binding& binding) {
    Binding& slot = VertexBufferSlot(index);
    if (slot.device_addr != binding.device_addr || slot.size != binding.size) {
        ++vertex_buffers_serial;
    }
    slot = binding;
    if (binding.buffer_id != NULL_BUFFER_ID && binding.size != 0) {
        enabled_vertex_buffers_mask |= (1u << index);
    } else {
        enabled_vertex_buffers_mask &= ~(1u << index);
    }
}

template <class P>
void BufferCache<P>::BindHostVertexBuffers() {

// Using cached member use_optimized_vertex_buffers

    if (use_optimized_vertex_buffers) {
        auto& flags = maxwell3d->dirty.flags;
        u32 enabled_mask = enabled_vertex_buffers_mask;
        HostBindings<Buffer> bindings{};
        u32 last_index = (std::numeric_limits<u32>::max)();
        const auto flush_bindings = [&]() {
            if (bindings.buffers.empty()) {
                return;
            }
            bindings.max_index = bindings.min_index + static_cast<u32>(bindings.buffers.size());
            runtime.BindVertexBuffers(bindings);
            bindings = HostBindings<Buffer>{};
            last_index = (std::numeric_limits<u32>::max)();
        };
        while (enabled_mask != 0) {
            const u32 index = std::countr_zero(enabled_mask);
            enabled_mask &= (enabled_mask - 1);
            const Binding& binding = VertexBufferSlot(index);
            Buffer& buffer = slot_buffers[binding.buffer_id];
            TouchBufferOnce(vertex_touches[index], buffer, binding.buffer_id);
            SynchronizeBuffer(buffer, binding.device_addr, binding.size);
            const u32 offset = buffer.Offset(binding.device_addr);
            if (binding.size > 0) {
                buffer.MarkUsage(offset, binding.size);
            }
            if (!flags[Dirty::VertexBuffer0 + index]) {
                flush_bindings();
                continue;
            }
            flags[Dirty::VertexBuffer0 + index] = false;
            const u32 stride = maxwell3d->regs.vertex_streams[index].stride;
            if (!bindings.buffers.empty() && index != last_index + 1) {
                flush_bindings();
            }
            if (bindings.buffers.empty()) {
                bindings.min_index = index;
            }
            bindings.buffers.push_back(&buffer);
            bindings.offsets.push_back(offset);
            bindings.sizes.push_back(binding.size);
            bindings.strides.push_back(stride);
            last_index = index;
        }
        flush_bindings();
    } else {
        HostBindings<typename P::Buffer> host_bindings;
        bool any_valid{false};
        auto& flags = maxwell3d->dirty.flags;
        for (u32 index = 0; index < NUM_VERTEX_BUFFERS; ++index) {
            const Binding& binding = channel_state->vertex_buffers[index];
            Buffer& buffer = slot_buffers[binding.buffer_id];
            TouchBuffer(buffer, binding.buffer_id);
            SynchronizeBuffer(buffer, binding.device_addr, binding.size);
            if (binding.size > 0 && binding.buffer_id != NULL_BUFFER_ID) {
                buffer.MarkUsage(buffer.Offset(binding.device_addr), binding.size);
            }
            if (!flags[Dirty::VertexBuffer0 + index]) {
                continue;
            }
            flags[Dirty::VertexBuffer0 + index] = false;

            host_bindings.min_index = (std::min)(host_bindings.min_index, index);
            host_bindings.max_index = (std::max)(host_bindings.max_index, index);
            any_valid = true;
        }

        if (any_valid) {
            host_bindings.max_index++;
            for (u32 index = host_bindings.min_index; index < host_bindings.max_index; index++) {
                flags[Dirty::VertexBuffer0 + index] = false;

                const Binding& binding = channel_state->vertex_buffers[index];
                Buffer& buffer = slot_buffers[binding.buffer_id];

                const u32 stride = maxwell3d->regs.vertex_streams[index].stride;
                const u32 offset = buffer.Offset(binding.device_addr);
                buffer.MarkUsage(offset, binding.size);

                host_bindings.buffers.push_back(&buffer);
                host_bindings.offsets.push_back(offset);
                host_bindings.sizes.push_back(binding.size);
                host_bindings.strides.push_back(stride);
            }
            runtime.BindVertexBuffers(host_bindings);
        }
    }
}

template <class P>
void BufferCache<P>::BindHostDrawIndirectBuffers() {
    const auto bind_buffer = [this](const Binding& binding) {
        Buffer& buffer = slot_buffers[binding.buffer_id];
        TouchBuffer(buffer, binding.buffer_id);
        SynchronizeBuffer(buffer, binding.device_addr, binding.size);
        buffer.MarkUsage(buffer.Offset(binding.device_addr), binding.size);
    };
    if (current_draw_indirect->include_count) {
        bind_buffer(channel_state->count_buffer_binding);
    }
    bind_buffer(channel_state->indirect_buffer_binding);
}

template <class P>
void BufferCache<P>::BindHostGraphicsUniformBuffers(size_t stage) {
    u32 dirty = ~0U;
    if constexpr (HAS_PERSISTENT_UNIFORM_BUFFER_BINDINGS) {
        dirty = std::exchange(channel_state->dirty_uniform_buffers[stage], 0);
    }
    u32 binding_index = 0;
    ForEachEnabledBit(channel_state->enabled_uniform_buffer_masks[stage], [&](u32 index) {
        const bool needs_bind = ((dirty >> index) & 1) != 0;
        BindHostGraphicsUniformBuffer(stage, index, binding_index, needs_bind);
        if constexpr (NEEDS_BIND_UNIFORM_INDEX) {
            ++binding_index;
        }
    });
}

template <class P>
void BufferCache<P>::BindHostGraphicsUniformBuffer(size_t stage, u32 index, u32 binding_index, bool needs_bind) {
    ++channel_state->uniform_cache_shots[0];
    // Banks 24-31 (the root tables; NVN2 keeps push constants in table 0) are read from bank 17,
    // which such games do not bind: stream the tables' current words, one after another, as that
    // buffer.
    if (index == 17 && maxwell3d != nullptr && maxwell3d->root_tables.loaded && channel_state->uniform_buffers[stage][index].size == 0) {
        const auto& words = maxwell3d->root_tables.tables;
        static_assert(sizeof(words) == 8 * 256);
        const u32 size = (*channel_state->uniform_buffer_sizes)[stage][index];
        const u32 copied = (std::min)(size, static_cast<u32>(sizeof(words)));
        if constexpr (IS_OPENGL) {
            std::array<u8, sizeof(words)> data{};
            std::memcpy(data.data(), words.data(), copied);
            runtime.BindFastUniformBuffer(stage, binding_index, copied);
            runtime.PushFastUniformBuffer(stage, binding_index, std::span<const u8>(data.data(), copied));
        } else {
            const std::span<u8> span = runtime.BindMappedUniformBuffer(stage, binding_index, size);
            std::memset(span.data(), 0, span.size());
            std::memcpy(span.data(), words.data(), copied);
        }
        channel_state->fast_bound_uniform_buffers[stage] |= 1u << binding_index;
        channel_state->uniform_buffer_binding_sizes[stage][binding_index] = size;
        return;
    }
    const Binding& binding = channel_state->uniform_buffers[stage][index];
    const DAddr device_addr = binding.device_addr;
    const u32 size = (std::min)(binding.size, (*channel_state->uniform_buffer_sizes)[stage][index]);
    Buffer& buffer = slot_buffers[binding.buffer_id];
    TouchBufferOnce(uniform_touches[stage][index], buffer, binding.buffer_id);
    const bool has_host_buffer = binding.buffer_id != NULL_BUFFER_ID;
    const u32 offset = has_host_buffer ? buffer.Offset(device_addr) : 0;
    const bool needs_alignment_stream = [&]() {
        if constexpr (IS_OPENGL) {
            return false;
        } else {
            if (!has_host_buffer) {
                return false;
            }
            const u32 alignment = runtime.GetUniformBufferAlignment();
            return alignment > 1 && (offset % alignment) != 0;
        }
    }();
    bool has_deferred_inline = false;
    if constexpr (requires { runtime.HasDeferredInlineOverlap(device_addr, size); }) {
        if (runtime.HasDeferredInlineOverlap(device_addr, size)) {
            bool can_patch_full = has_host_buffer &&
                                  size <= channel_state->uniform_buffer_skip_cache_size &&
                                  !memory_tracker.IsRegionGpuModified(device_addr, size);
            if constexpr (requires { runtime.HasDeferredInlineFullCoverage(device_addr, size); }) {
                can_patch_full = can_patch_full &&
                                 runtime.HasDeferredInlineFullCoverage(device_addr, size);
            }
            if (can_patch_full) {
                has_deferred_inline = true;
            } else {
                runtime.FlushDeferredInlineCopies();
            }
        }
    }
    const bool use_fast_buffer = has_deferred_inline || needs_alignment_stream ||
        (has_host_buffer && size <= channel_state->uniform_buffer_skip_cache_size &&
         !memory_tracker.IsRegionGpuModified(device_addr, size));
    if (use_fast_buffer) {
        if constexpr (IS_OPENGL) {
            if (runtime.HasFastBufferSubData()) {
                // Fast path for Nvidia
                const bool should_fast_bind =
                    !HasFastUniformBufferBound(stage, binding_index) ||
                    channel_state->uniform_buffer_binding_sizes[stage][binding_index] != size;
                if (should_fast_bind) {
                    // We only have to bind when the currently bound buffer is not the fast version
                    channel_state->fast_bound_uniform_buffers[stage] |= 1u << binding_index;
                    channel_state->uniform_buffer_binding_sizes[stage][binding_index] = size;
                    runtime.BindFastUniformBuffer(stage, binding_index, size);
                }
                const auto span = ImmediateBufferWithData(device_addr, size);
                runtime.PushFastUniformBuffer(stage, binding_index, span);
                return;
            }
        }
        channel_state->fast_bound_uniform_buffers[stage] |= 1u << binding_index;
        channel_state->uniform_buffer_binding_sizes[stage][binding_index] = size;
        // Stream buffer path to avoid stalling on non-Nvidia drivers or Vulkan
        const std::span<u8> span = runtime.BindMappedUniformBuffer(stage, binding_index, size);
        device_memory.ReadBlockUnsafe(device_addr, span.data(), size);
        if constexpr (requires { runtime.PatchDeferredInlineBytes(device_addr, span); }) {
            if (has_deferred_inline) {
                runtime.PatchDeferredInlineBytes(device_addr, span);
            }
        }
        return;
    }
    // Classic cached path
    if (SynchronizeBuffer(buffer, device_addr, size)) {
        ++channel_state->uniform_cache_hits[0];
    }
    // Skip binding if it's not needed and if the bound buffer is not the fast version
    // This exists to avoid instances where the fast buffer is bound and a GPU write happens
    needs_bind |= HasFastUniformBufferBound(stage, binding_index);
    if constexpr (HAS_PERSISTENT_UNIFORM_BUFFER_BINDINGS) {
        needs_bind |= channel_state->uniform_buffer_binding_sizes[stage][binding_index] != size;
    }
    buffer.MarkUsage(offset, size);
    if (!needs_bind) {
        return;
    }
    if constexpr (IS_OPENGL) {
        // Mark the index as dirty if offset doesn't match
        const bool is_copy_bind = offset != 0 && !runtime.SupportsNonZeroUniformOffset();
        channel_state->dirty_uniform_buffers[stage] |= (is_copy_bind ? 1U : 0U) << index;
    }
    if constexpr (HAS_PERSISTENT_UNIFORM_BUFFER_BINDINGS) {
        channel_state->uniform_buffer_binding_sizes[stage][binding_index] = size;
    }
    if constexpr (NEEDS_BIND_UNIFORM_INDEX) {
        runtime.BindUniformBuffer(stage, binding_index, buffer, offset, size);
    } else {
        runtime.BindUniformBuffer(buffer, offset, size);
    }
    channel_state->fast_bound_uniform_buffers[stage] &= ~(1u << binding_index);
}

template <class P>
void BufferCache<P>::BindHostGraphicsStorageBuffers(size_t stage) {
    if constexpr (requires { runtime.HasDeferredInlineCopies(); }) {
        if (channel_state->enabled_storage_buffers[stage] != 0 && runtime.HasDeferredInlineCopies()) {
            bool overlap = false;
            ForEachEnabledBit(channel_state->enabled_storage_buffers[stage], [&](u32 index) {
                if (!overlap) {
                    const auto& sb = channel_state->storage_buffers[stage][index];
                    if (sb.size > 0 && runtime.HasDeferredInlineOverlap(sb.device_addr, sb.size)) {
                        overlap = true;
                    }
                }
            });
            if (overlap) {
                runtime.FlushDeferredInlineCopies();
            }
        }
    }
    u32 binding_index = 0;
    ForEachEnabledBit(channel_state->enabled_storage_buffers[stage], [&](u32 index) {
        if (((channel_state->scratch_storage_buffers[stage] >> index) & 1) != 0) {
            if constexpr (requires { runtime.BindGsScratchStorageBuffer(); }) {
                runtime.BindGsScratchStorageBuffer();
            }
            if constexpr (NEEDS_BIND_STORAGE_INDEX) {
                ++binding_index;
            }
            return;
        }
        const Binding& binding = channel_state->storage_buffers[stage][index];
        Buffer& buffer = slot_buffers[binding.buffer_id];
        TouchBuffer(buffer, binding.buffer_id);
        const u32 size = binding.size;
        SynchronizeBuffer(buffer, binding.device_addr, size);

        const u32 offset = buffer.Offset(binding.device_addr);
        buffer.MarkUsage(offset, size);
        const bool is_written = ((channel_state->written_storage_buffers[stage] >> index) & 1) != 0;

        if (is_written) {
            MarkWrittenBuffer(binding.buffer_id, binding.device_addr, size);
        }

        if constexpr (NEEDS_BIND_STORAGE_INDEX) {
            runtime.BindStorageBuffer(stage, binding_index, buffer, offset, size, is_written);
            ++binding_index;
        } else {
            runtime.BindStorageBuffer(buffer, offset, size, is_written);
        }
    });
}

template <class P>
void BufferCache<P>::BindHostGraphicsTextureBuffers(size_t stage) {
    if constexpr (requires { runtime.HasDeferredInlineCopies(); }) {
        if (channel_state->enabled_texture_buffers[stage] != 0 && runtime.HasDeferredInlineCopies()) {
            bool overlap = false;
            ForEachEnabledBit(channel_state->enabled_texture_buffers[stage], [&](u32 index) {
                const auto& tb = channel_state->texture_buffers[stage][index];
                overlap |= tb.size > 0 && runtime.HasDeferredInlineOverlap(tb.device_addr, tb.size);
            });
            if (overlap) { runtime.FlushDeferredInlineCopies(); }
        }
    }
    ForEachEnabledBit(channel_state->enabled_texture_buffers[stage], [&](u32 index) {
        const TextureBufferBinding& binding = channel_state->texture_buffers[stage][index];
        Buffer& buffer = slot_buffers[binding.buffer_id];
        const u32 size = binding.size;
        SynchronizeBuffer(buffer, binding.device_addr, size);

        const bool is_written = ((channel_state->written_texture_buffers[stage] >> index) & 1) != 0;
        if (is_written) {
            MarkWrittenBuffer(binding.buffer_id, binding.device_addr, size);
        }

        const u32 offset = buffer.Offset(binding.device_addr);
        const PixelFormat format = binding.format;
        buffer.MarkUsage(offset, size);
        if constexpr (SEPARATE_IMAGE_BUFFERS_BINDINGS) {
            if (((channel_state->image_texture_buffers[stage] >> index) & 1) != 0) {
                runtime.BindImageBuffer(buffer, offset, size, format);
            } else {
                runtime.BindTextureBuffer(buffer, offset, size, format);
            }
        } else {
            runtime.BindTextureBuffer(buffer, offset, size, format);
        }
    });
}

template <class P>
void BufferCache<P>::BindHostTransformFeedbackBuffers() {
    if (maxwell3d->regs.transform_feedback_enabled == 0) {
        return;
    }
    if constexpr (requires { runtime.HasDeferredInlineCopies(); }) {
        if (runtime.HasDeferredInlineCopies()) {
            runtime.FlushDeferredInlineCopies();
        }
    }
    HostBindings<typename P::Buffer> host_bindings;
    for (u32 index = 0; index < NUM_TRANSFORM_FEEDBACK_BUFFERS; ++index) {
        const Binding& binding = channel_state->transform_feedback_buffers[index];
        const auto& control = maxwell3d->regs.transform_feedback.controls[index];
        const bool has_layout = control.varying_count != 0 || control.stride != 0;

        Buffer* host_buffer = &slot_buffers[NULL_BUFFER_ID];
        u32 offset = 0;
        u32 size = 0;

        if (has_layout && binding.buffer_id != NULL_BUFFER_ID && binding.size != 0) {
            Buffer& buffer = slot_buffers[binding.buffer_id];
            TouchBuffer(buffer, binding.buffer_id);
            size = binding.size;
            SynchronizeBuffer(buffer, binding.device_addr, size);
            MarkWrittenBuffer(binding.buffer_id, binding.device_addr, size);
            offset = buffer.Offset(binding.device_addr);
            buffer.MarkUsage(offset, size);
            host_buffer = &buffer;
        }

        host_bindings.buffers.push_back(host_buffer);
        host_bindings.offsets.push_back(offset);
        host_bindings.sizes.push_back(size);
    }
    runtime.BindTransformFeedbackBuffers(host_bindings);
}

template <class P>
void BufferCache<P>::BindHostComputeUniformBuffers() {
    if constexpr (HAS_PERSISTENT_UNIFORM_BUFFER_BINDINGS) {
        // Mark all uniform buffers as dirty
        channel_state->dirty_uniform_buffers.fill(~u32{0});
        channel_state->fast_bound_uniform_buffers.fill(0);
    }
    u32 binding_index = 0;
    ForEachEnabledBit(channel_state->enabled_compute_uniform_buffer_mask, [&](u32 index) {
        const Binding& binding = channel_state->compute_uniform_buffers[index];
        Buffer& buffer = slot_buffers[binding.buffer_id];
        TouchBuffer(buffer, binding.buffer_id);
        const u32 size =
            (std::min)(binding.size, (*channel_state->compute_uniform_buffer_sizes)[index]);
        const bool has_host_buffer = binding.buffer_id != NULL_BUFFER_ID;
        const u32 offset = has_host_buffer ? buffer.Offset(binding.device_addr) : 0;
        const bool needs_alignment_stream = [&]() {
            if constexpr (IS_OPENGL) {
                return false;
            } else {
                if (!has_host_buffer) {
                    return false;
                }
                const u32 alignment = runtime.GetUniformBufferAlignment();
                return alignment > 1 && (offset % alignment) != 0;
            }
        }();
        if constexpr (!IS_OPENGL) {
            if (needs_alignment_stream) {
                const std::span<u8> span =
                    runtime.BindMappedUniformBuffer(0, binding_index, size);
                device_memory.ReadBlockUnsafe(binding.device_addr, span.data(), size);
                return;
            }
        }

        SynchronizeBuffer(buffer, binding.device_addr, size);

        buffer.MarkUsage(offset, size);
        if constexpr (NEEDS_BIND_UNIFORM_INDEX) {
            runtime.BindComputeUniformBuffer(binding_index, buffer, offset, size);
            ++binding_index;
        } else {
            runtime.BindUniformBuffer(buffer, offset, size);
        }
    });
}

template <class P>
void BufferCache<P>::BindHostComputeStorageBuffers() {
    u32 binding_index = 0;
    ForEachEnabledBit(channel_state->enabled_compute_storage_buffers, [&](u32 index) {
        const Binding& binding = channel_state->compute_storage_buffers[index];
        Buffer& buffer = slot_buffers[binding.buffer_id];
        TouchBuffer(buffer, binding.buffer_id);
        const u32 size = binding.size;
        SynchronizeBuffer(buffer, binding.device_addr, size);

        const u32 offset = buffer.Offset(binding.device_addr);
        buffer.MarkUsage(offset, size);
        const bool is_written =
            ((channel_state->written_compute_storage_buffers >> index) & 1) != 0;

        if (is_written) {
            MarkWrittenBuffer(binding.buffer_id, binding.device_addr, size, true);
        }

        if constexpr (NEEDS_BIND_STORAGE_INDEX) {
            runtime.BindComputeStorageBuffer(binding_index, buffer, offset, size, is_written);
            ++binding_index;
        } else {
            runtime.BindStorageBuffer(buffer, offset, size, is_written);
        }
    });
}

template <class P>
void BufferCache<P>::BindHostComputeTextureBuffers() {
    ForEachEnabledBit(channel_state->enabled_compute_texture_buffers, [&](u32 index) {
        const TextureBufferBinding& binding = channel_state->compute_texture_buffers[index];
        Buffer& buffer = slot_buffers[binding.buffer_id];
        const u32 size = binding.size;
        SynchronizeBuffer(buffer, binding.device_addr, size);

        const bool is_written =
            ((channel_state->written_compute_texture_buffers >> index) & 1) != 0;
        if (is_written) {
            MarkWrittenBuffer(binding.buffer_id, binding.device_addr, size);
        }

        const u32 offset = buffer.Offset(binding.device_addr);
        const PixelFormat format = binding.format;
        buffer.MarkUsage(offset, size);
        if constexpr (SEPARATE_IMAGE_BUFFERS_BINDINGS) {
            if (((channel_state->image_compute_texture_buffers >> index) & 1) != 0) {
                runtime.BindImageBuffer(buffer, offset, size, format);
            } else {
                runtime.BindTextureBuffer(buffer, offset, size, format);
            }
        } else {
            runtime.BindTextureBuffer(buffer, offset, size, format);
        }
    });
}

template <class P>
void BufferCache<P>::DoUpdateGraphicsBuffers(bool is_indexed) {
    BufferOperations([&]() {
        if (is_indexed) {
            UpdateIndexBuffer();
        }
        UpdateVertexBuffers();
        UpdateTransformFeedbackBuffers();
        for (size_t stage = 0; stage < NUM_STAGES; ++stage) {
            UpdateUniformBuffers(stage);
            UpdateStorageBuffers(stage);
            UpdateTextureBuffers(stage);
        }
        if (current_draw_indirect) {
            UpdateDrawIndirect();
        }
    });
}

template <class P>
void BufferCache<P>::DoUpdateComputeBuffers() {
    BufferOperations([&]() {
        UpdateComputeUniformBuffers();
        UpdateComputeStorageBuffers();
        UpdateComputeTextureBuffers();
    });
}

template <class P>
void BufferCache<P>::UpdateIndexBuffer() {
    // We have to check for the dirty flags and index count
    // The index count is currently changed without updating the dirty flags
    const auto& draw_state = maxwell3d->draw_manager.draw_state;
    const auto& index_buffer_ref = draw_state.index_buffer;
    auto& flags = maxwell3d->dirty.flags;
    if (!flags[Dirty::IndexBuffer]) {
        return;
    }
    flags[Dirty::IndexBuffer] = false;
    if (!draw_state.inline_index_draw_indexes.empty()) [[unlikely]] {
        auto inline_index_size = static_cast<u32>(draw_state.inline_index_draw_indexes.size());
        u32 buffer_size = Common::AlignUp(inline_index_size, CACHING_PAGESIZE);
        if (inline_buffer_id == NULL_BUFFER_ID) [[unlikely]] {
            inline_buffer_id = CreateBuffer(0, buffer_size);
        }
        if (slot_buffers[inline_buffer_id].SizeBytes() < buffer_size) [[unlikely]] {
            slot_buffers.erase(inline_buffer_id);
            inline_buffer_id = CreateBuffer(0, buffer_size);
        }
        channel_state->index_buffer = Binding{
            .device_addr = 0,
            .size = inline_index_size,
            .buffer_id = inline_buffer_id,
        };
        return;
    }

    const GPUVAddr gpu_addr_begin = index_buffer_ref.StartAddress();
    const GPUVAddr gpu_addr_end = index_buffer_ref.EndAddress();
    if (index_buffer_ref.count == 0) {
        channel_state->index_buffer = NULL_BINDING;
        return;
    }

    const std::optional<DAddr> device_addr = gpu_memory->GpuToCpuAddress(gpu_addr_begin);
    const bool has_valid_limit = gpu_addr_end > gpu_addr_begin;
    const u64 address_size = has_valid_limit ? (gpu_addr_end - gpu_addr_begin) : 0ULL;
    const u64 total_indices = static_cast<u64>(index_buffer_ref.count) + static_cast<u64>(index_buffer_ref.first);
    const u64 draw_size = total_indices * static_cast<u64>(index_buffer_ref.FormatSizeInBytes());
    u64 size = has_valid_limit ? (std::min)(address_size, draw_size) : draw_size;

    constexpr u64 MAX_INDEX_BUFFER_SIZE = 64_MiB;
    if ((has_valid_limit && !gpu_memory->IsWithinGPUAddressRange(gpu_addr_end)) || size >= MAX_INDEX_BUFFER_SIZE) {
        size = static_cast<u64>(gpu_memory->MaxContinuousRange(gpu_addr_begin, size));
    }
    size = (std::min)(size, MAX_INDEX_BUFFER_SIZE);

    if (size == 0 || !device_addr) {
        channel_state->index_buffer = NULL_BINDING;
        return;
    }
    const u32 clamped_size = static_cast<u32>(size);
    channel_state->index_buffer = Binding{
        .device_addr = *device_addr,
        .size = clamped_size,
        .buffer_id = FindBuffer(*device_addr, clamped_size),
    };
}

template <class P>
void BufferCache<P>::UpdateVertexBuffers() {
    auto& flags = maxwell3d->dirty.flags;
    if (!maxwell3d->dirty.flags[Dirty::VertexBuffers]) {
        return;
    }
    flags[Dirty::VertexBuffers] = false;

    for (u32 index = 0; index < NUM_VERTEX_BUFFERS; ++index) {
        UpdateVertexBuffer(index);
    }
}

template <class P>
void BufferCache<P>::UpdateVertexBuffer(u32 index) {
    if (!maxwell3d->dirty.flags[Dirty::VertexBuffer0 + index]) {
        return;
    }
    const auto& array = maxwell3d->regs.vertex_streams[index];
    const bool native = maxwell3d->GetNativeMacroEngine().native_turing;
    if (array.enable == 0 && native) {
        maxwell3d->dirty.flags[Dirty::VertexBuffer0 + index] = false;
        channel_state->vertex_buffers[index] = NULL_BINDING;
        UpdateVertexBufferSlot(index, NULL_BINDING);
        return;
    }
    const auto& limit = maxwell3d->regs.vertex_stream_limits[index];
    const GPUVAddr gpu_addr_begin = array.Address();
    u64 native_size = native ? maxwell3d->regs.NativeVertexStreamSize(index) : 0;
    if (native && array.enable != 0 && native_size > (std::numeric_limits<u32>::max)()) {
        static std::atomic<bool> logged_oversized_vb{false};
        if (!logged_oversized_vb.exchange(true, std::memory_order_relaxed)) {
            LOG_WARNING(HW_GPU, "Native vertex stream {} size ({:#x}) exceeds 32-bit limit; clamping", index, native_size);
        }
        native_size = (std::numeric_limits<u32>::max)();
    }
    const GPUVAddr gpu_addr_end = native ? gpu_addr_begin + native_size : limit.Address() + 1;
    const std::optional<DAddr> device_addr = gpu_memory->GpuToCpuAddress(gpu_addr_begin);
    const u32 address_size = static_cast<u32>(gpu_addr_end - gpu_addr_begin);
    u32 size = address_size; // TODO: Analyze stride and number of vertices
    if (array.enable == 0 || size == 0 || !device_addr) {
        channel_state->vertex_buffers[index] = NULL_BINDING;
        UpdateVertexBufferSlot(index, NULL_BINDING);
        return;
    }
    if (!gpu_memory->IsWithinGPUAddressRange(gpu_addr_end) || size >= 64_MiB) {
        size = static_cast<u32>(gpu_memory->MaxContinuousRange(gpu_addr_begin, size));
    }
    const BufferId buffer_id = FindBuffer(*device_addr, size);
    const Binding binding{
        .device_addr = *device_addr,
        .size = size,
        .buffer_id = buffer_id,
    };
    channel_state->vertex_buffers[index] = binding;
    UpdateVertexBufferSlot(index, binding);
}

template <class P>
void BufferCache<P>::UpdateDrawIndirect() {
    const auto update = [this](GPUVAddr gpu_addr, size_t size, Binding& binding) {
        const std::optional<DAddr> device_addr = gpu_memory->GpuToCpuAddress(gpu_addr);
        if (!device_addr) {
            binding = NULL_BINDING;
            return;
        }
        binding = Binding{
            .device_addr = *device_addr,
            .size = static_cast<u32>(size),
            .buffer_id = FindBuffer(*device_addr, static_cast<u32>(size)),
        };
    };
    if (current_draw_indirect->include_count) {
        update(current_draw_indirect->count_start_address, sizeof(u32),
               channel_state->count_buffer_binding);
    }
    update(current_draw_indirect->indirect_start_address, current_draw_indirect->buffer_size,
           channel_state->indirect_buffer_binding);
}

template <class P>
void BufferCache<P>::UpdateUniformBuffers(size_t stage) {
    if (channel_state->enabled_uniform_buffer_masks[stage] == 0) [[likely]] {
        return;
    }
    ForEachEnabledBit(channel_state->enabled_uniform_buffer_masks[stage], [&](u32 index) {
        Binding& binding = channel_state->uniform_buffers[stage][index];
        if (binding.buffer_id) {
            // Already updated
            return;
        }
        // Mark as dirty
        if constexpr (HAS_PERSISTENT_UNIFORM_BUFFER_BINDINGS) {
            channel_state->dirty_uniform_buffers[stage] |= 1U << index;
        }
        // Resolve buffer
        binding.buffer_id = FindBuffer(binding.device_addr, binding.size);
    });
}

template <class P>
void BufferCache<P>::UpdateStorageBuffers(size_t stage) {
    if (channel_state->enabled_storage_buffers[stage] == 0) [[likely]] {
        return;
    }
    ForEachEnabledBit(channel_state->enabled_storage_buffers[stage], [&](u32 index) {
        // Resolve buffer
        Binding& binding = channel_state->storage_buffers[stage][index];
        const BufferId buffer_id = FindBuffer(binding.device_addr, binding.size);
        binding.buffer_id = buffer_id;
    });
}

template <class P>
void BufferCache<P>::UpdateTextureBuffers(size_t stage) {
    if (channel_state->enabled_texture_buffers[stage] == 0) [[likely]] {
        return;
    }
    ForEachEnabledBit(channel_state->enabled_texture_buffers[stage], [&](u32 index) {
        Binding& binding = channel_state->texture_buffers[stage][index];
        binding.buffer_id = FindBuffer(binding.device_addr, binding.size);
    });
}

template <class P>
void BufferCache<P>::UpdateTransformFeedbackBuffers() {
    if (maxwell3d->regs.transform_feedback_enabled == 0) {
        return;
    }
    for (u32 index = 0; index < NUM_TRANSFORM_FEEDBACK_BUFFERS; ++index) {
        UpdateTransformFeedbackBuffer(index);
    }
}

template <class P>
void BufferCache<P>::UpdateTransformFeedbackBuffer(u32 index) {
    const auto& binding = maxwell3d->regs.transform_feedback.buffers[index];
    const GPUVAddr gpu_addr = binding.Address() + binding.start_offset;
    const std::optional<DAddr> device_addr = gpu_memory->GpuToCpuAddress(gpu_addr);
    if (binding.enable == 0 || binding.size == 0 || !device_addr) {
        channel_state->transform_feedback_buffers[index] = NULL_BINDING;
        return;
    }
    const u32 size = static_cast<u32>(gpu_memory->MaxContinuousRange(gpu_addr, binding.size));
    if (size == 0) {
        channel_state->transform_feedback_buffers[index] = NULL_BINDING;
        return;
    }
    const BufferId buffer_id = FindBuffer(*device_addr, size);
    channel_state->transform_feedback_buffers[index] = Binding{
        .device_addr = *device_addr,
        .size = size,
        .buffer_id = buffer_id,
    };
}

template <class P>
void BufferCache<P>::UpdateComputeUniformBuffers() {
    ForEachEnabledBit(channel_state->enabled_compute_uniform_buffer_mask, [&](u32 index) {
        Binding& binding = channel_state->compute_uniform_buffers[index];
        binding = NULL_BINDING;
        const auto& launch_desc = kepler_compute->launch_description;
        if (((launch_desc.const_buffer_enable_mask >> index) & 1) != 0) {
            const auto& cbuf = launch_desc.const_buffer_config[index];
            const std::optional<DAddr> device_addr =
                gpu_memory->GpuToCpuAddress(kepler_compute->ConstBufferAddress(index));
            if (device_addr) {
                binding.device_addr = *device_addr;
                binding.size = cbuf.size;
            }
        }
        binding.buffer_id = FindBuffer(binding.device_addr, binding.size);
    });
}

template <class P>
void BufferCache<P>::UpdateComputeStorageBuffers() {
    ForEachEnabledBit(channel_state->enabled_compute_storage_buffers, [&](u32 index) {
        // Resolve buffer
        Binding& binding = channel_state->compute_storage_buffers[index];
        binding.buffer_id = FindBuffer(binding.device_addr, binding.size);
    });
}

template <class P>
void BufferCache<P>::UpdateComputeTextureBuffers() {
    ForEachEnabledBit(channel_state->enabled_compute_texture_buffers, [&](u32 index) {
        Binding& binding = channel_state->compute_texture_buffers[index];
        binding.buffer_id = FindBuffer(binding.device_addr, binding.size);
    });
}

template <class P>
void BufferCache<P>::MarkWrittenBuffer(BufferId buffer_id, DAddr device_addr, u32 size, bool needs_sync) {
    if constexpr (!IS_OPENGL) {
        if (needs_sync) {
            Buffer& buffer = slot_buffers[buffer_id];
            buffer.setWriteTick(runtime.CurrentTick());
        }
    }
    memory_tracker.MarkRegionAsGpuModified(device_addr, size);
    gpu_modified_ranges.Add(device_addr, size);
    if (AsyncBufferDownloads()) {
        uncommitted_gpu_modified_ranges.Add(device_addr, size);
        async_downloads.DeleteAll(device_addr, size);
    }
    if (VideoCore::Nx2IsActive()) {
        Tegra::Nx2MarkGpuWritten(device_addr, size);
        Nx2NoteListWrite(buffer_id, device_addr, size);
    }
}

template <class P>
BufferId BufferCache<P>::FindBuffer(DAddr device_addr, u32 size) {
    const u64 page = device_addr >> CACHING_PAGEBITS;
    if (device_addr == 0 || page >= page_table.size()) {
        return NULL_BUFFER_ID;
    }
    const bool should_sync = Settings::IsGPUFenceBehaviorAccurate();
    const bool use_find_memo = VideoCore::Nx2IsActive() && !should_sync;
    const DAddr end = device_addr + size;
    FindMemo& memo = find_memos[page % find_memos.size()];
    if (use_find_memo && memo.page == page && memo.deletions == buffer_deletions &&
        memo.buffer_id && device_addr >= memo.begin && end <= memo.end) {
        return memo.buffer_id;
    }
    const BufferId buffer_id = page_table[page];
    if (buffer_id) {
        Buffer& buffer = slot_buffers[buffer_id];
        if (buffer.IsInBounds(device_addr, size)) {
            if (should_sync) {
                SynchronizeBufferWrites(buffer);
            } else if (use_find_memo) {
                const DAddr buf_begin = buffer.CpuAddr();
                memo = {page, buffer_deletions, buf_begin, buf_begin + buffer.SizeBytes(),
                        buffer_id};
            }
            return buffer_id;
        }
    }
    return CreateBuffer(device_addr, size);
}

template <class P>
void BufferCache<P>::SynchronizeBufferWrites(Buffer& buffer) {
    if constexpr (!IS_OPENGL) {
        const u64 buffer_tick = buffer.getWriteTick();
        if (!runtime.IsFree(buffer_tick)) {
            runtime.Wait(buffer_tick);
        }
    }
}

template <class P>
typename BufferCache<P>::OverlapResult BufferCache<P>::ResolveOverlaps(DAddr device_addr,
                                                                       u32 wanted_size) {
    static constexpr int STREAM_LEAP_THRESHOLD = 16;
    boost::container::small_vector<BufferId, 16> overlap_ids;
    DAddr begin = device_addr;
    DAddr end = device_addr + wanted_size;
    int stream_score = 0;
    bool has_stream_leap = false;
    auto expand_begin = [&](DAddr add_value) {
        static constexpr DAddr min_page = CACHING_PAGESIZE + Core::DEVICE_PAGESIZE;
        if (add_value > begin - min_page) {
            begin = min_page;
            device_addr = Core::DEVICE_PAGESIZE;
            return;
        }
        begin -= add_value;
        device_addr = begin - CACHING_PAGESIZE;
    };
    auto expand_end = [&](DAddr add_value) {
        static constexpr DAddr max_page = 1ULL << Tegra::MaxwellDeviceMemoryManager::AS_BITS;
        if (add_value > max_page - end) {
            end = max_page;
            return;
        }
        end += add_value;
    };
    if (begin == 0) {
        return OverlapResult{
            .ids = std::move(overlap_ids),
            .begin = begin,
            .end = end,
            .has_stream_leap = has_stream_leap,
        };
    }
    for (;
         device_addr >> CACHING_PAGEBITS <
         (std::min)(Common::DivCeil(end, CACHING_PAGESIZE), static_cast<u64>(page_table.size()));
         device_addr += CACHING_PAGESIZE) {
        const BufferId overlap_id = page_table[device_addr >> CACHING_PAGEBITS];
        if (!overlap_id) {
            continue;
        }
        Buffer& overlap = slot_buffers[overlap_id];
        if (overlap.IsPicked()) {
            continue;
        }
        overlap_ids.push_back(overlap_id);
        overlap.Pick();
        const DAddr overlap_device_addr = overlap.CpuAddr();
        const bool expands_left = overlap_device_addr < begin;
        if (expands_left) {
            begin = overlap_device_addr;
        }
        const DAddr overlap_end = overlap_device_addr + overlap.SizeBytes();
        const bool expands_right = overlap_end > end;
        if (overlap_end > end) {
            end = overlap_end;
        }
        stream_score += overlap.StreamScore();
        if (stream_score > STREAM_LEAP_THRESHOLD && !has_stream_leap) {
            // When this memory region has been joined a bunch of times, we assume it's being used
            // as a stream buffer. Increase the size to skip constantly recreating buffers.
            has_stream_leap = true;
#ifdef __ANDROID__
            constexpr u64 leap_pages = 128ULL;
#else
            constexpr u64 leap_pages = 256ULL;
#endif
            if (expands_right) {
                expand_begin(CACHING_PAGESIZE * leap_pages);
            }
            if (expands_left) {
                expand_end(CACHING_PAGESIZE * leap_pages);
            }
        }
    }
    return OverlapResult{
        .ids = std::move(overlap_ids),
        .begin = begin,
        .end = end,
        .has_stream_leap = has_stream_leap,
    };
}

template <class P>
void BufferCache<P>::JoinOverlap(BufferId new_buffer_id, BufferId overlap_id,
                                 bool accumulate_stream_score) {
    Buffer& new_buffer = slot_buffers[new_buffer_id];
    Buffer& overlap = slot_buffers[overlap_id];
    if (accumulate_stream_score) {
        new_buffer.IncreaseStreamScore(overlap.StreamScore() + 1);
    }
    boost::container::small_vector<BufferCopy, 10> copies;
    const size_t dst_base_offset = overlap.CpuAddr() - new_buffer.CpuAddr();
    copies.push_back(BufferCopy{
        .src_offset = 0,
        .dst_offset = dst_base_offset,
        .size = overlap.SizeBytes(),
    });
    new_buffer.MarkUsage(copies[0].dst_offset, copies[0].size);
    runtime.CopyBuffer(new_buffer, overlap, FixSmallVectorADL(copies), true);
    if (immediately_free) {
        runtime.Finish();
    }
    DeleteBuffer(overlap_id, true);
}

template <class P>
BufferId BufferCache<P>::CreateBuffer(DAddr device_addr, u32 wanted_size) {
    DAddr device_addr_end = Common::AlignUp(device_addr + wanted_size, CACHING_PAGESIZE);
    device_addr = Common::AlignDown(device_addr, CACHING_PAGESIZE);
    wanted_size = static_cast<u32>(device_addr_end - device_addr);
    const OverlapResult overlap = ResolveOverlaps(device_addr, wanted_size);
    const u32 size = static_cast<u32>(overlap.end - overlap.begin);
    const BufferId new_buffer_id = slot_buffers.insert(runtime, overlap.begin, size);
    auto& new_buffer = slot_buffers[new_buffer_id];
    const size_t size_bytes = new_buffer.SizeBytes();
    bool fully_covered_by_overlap = false;
    if (overlap.ids.size() == 1) {
        const Buffer& ov = slot_buffers[overlap.ids.front()];
        fully_covered_by_overlap =
            ov.CpuAddr() == new_buffer.CpuAddr() && ov.SizeBytes() >= size_bytes;
    }
    if (!fully_covered_by_overlap) {
        runtime.ClearBuffer(new_buffer, 0, size_bytes, 0);
    }
    new_buffer.MarkUsage(0, size_bytes);
    for (const BufferId overlap_id : overlap.ids) {
        JoinOverlap(new_buffer_id, overlap_id, !overlap.has_stream_leap);
    }
    Register(new_buffer_id);
    TouchBuffer(new_buffer, new_buffer_id);
    return new_buffer_id;
}

template <class P>
void BufferCache<P>::Register(BufferId buffer_id) {
    ChangeRegister<true>(buffer_id);
}

template <class P>
void BufferCache<P>::Unregister(BufferId buffer_id) {
    ChangeRegister<false>(buffer_id);
}

template <class P>
template <bool insert>
void BufferCache<P>::ChangeRegister(BufferId buffer_id) {
    Buffer& buffer = slot_buffers[buffer_id];
    const auto size = buffer.SizeBytes();
    if (insert) {
        buffer_bytes += Common::AlignUp(size, 1024);
        total_used_memory += Common::AlignUp(size, 1024);
        buffer.setLRUID(lru_cache.Insert(buffer_id, frame_tick));
    } else {
        buffer_bytes -= Common::AlignUp(size, 1024);
        total_used_memory -= Common::AlignUp(size, 1024);
        lru_cache.Free(buffer.getLRUID());
    }
    const DAddr device_addr_begin = buffer.CpuAddr();
    const DAddr device_addr_end = device_addr_begin + size;
    const u64 max_pages = static_cast<u64>(page_table.size());
    const u64 page_begin = (std::min)(device_addr_begin / CACHING_PAGESIZE, max_pages);
    const u64 page_end = (std::min)(Common::DivCeil(device_addr_end, CACHING_PAGESIZE), max_pages);
    for (u64 page = page_begin; page < page_end; ++page) {
        if constexpr (insert) {
            page_table[page] = buffer_id;
        } else {
            page_table[page] = BufferId{};
        }
    }
}

template <class P>
void BufferCache<P>::TouchBuffer(Buffer& buffer, BufferId buffer_id) noexcept {
    if (buffer_id != NULL_BUFFER_ID && Settings::values.use_lru_cache.GetValue()) {
        lru_cache.Touch(buffer.getLRUID(), frame_tick);
    }
}

template <class P>
void BufferCache<P>::TouchBufferOnce(TouchMemo& memo, Buffer& buffer, BufferId buffer_id) noexcept {
    if (buffer_id == NULL_BUFFER_ID || !Settings::values.use_lru_cache.GetValue()) {
        return;
    }
    if (memo.frame == frame_tick && memo.buffer_id == buffer_id &&
        memo.deletions == buffer_deletions) {
        return;
    }
    memo = {frame_tick, buffer_id, buffer_deletions};
    lru_cache.Touch(buffer.getLRUID(), frame_tick);
}

template <class P>
bool BufferCache<P>::SynchronizeBuffer(Buffer& buffer, DAddr device_addr, u32 size) {
    if (size == 0) {
        return true;
    }
    const DAddr range_end = device_addr + size;
    if (buffer.IsRangeClean(memory_tracker.CpuModifiedEpoch(), device_addr, range_end)) {
        return true;
    }
    upload_copies.clear();
    u64 total_size_bytes = 0;
    u64 largest_copy = 0;
    const DAddr buffer_start = buffer.cpu_addr_cached;
    const auto add_upload = [&](DAddr start, DAddr end) {
        if (start == end) return;
        const u64 range_size = end - start;
        upload_copies.push_back(BufferCopy{
            .src_offset = total_size_bytes,
            .dst_offset = start - buffer_start,
            .size = range_size,
        });
        total_size_bytes += range_size;
        largest_copy = (std::max)(largest_copy, range_size);
    };
    memory_tracker.ForEachUploadRange(device_addr, size, [&](u64 device_addr_out, u64 range_size) {
        DAddr upload_start = device_addr_out;
        gpu_modified_ranges.ForEachInRange(device_addr_out, range_size, [&](DAddr gpu_start, DAddr gpu_end) {
            add_upload(upload_start, gpu_start);
            upload_start = gpu_end;
        });
        add_upload(upload_start, device_addr_out + range_size);
    });
    if (total_size_bytes == 0) {
        buffer.MarkRangeClean(memory_tracker.CpuModifiedEpoch(), device_addr, range_end);
        return true;
    }
    const std::span<BufferCopy> copies_span(upload_copies.data(), upload_copies.size());
    UploadMemory(buffer, total_size_bytes, largest_copy, copies_span);
    any_buffer_uploaded = true;
    buffer.MarkRangeClean(memory_tracker.CpuModifiedEpoch(), device_addr, range_end);
    return false;
}

template <class P>
void BufferCache<P>::UploadMemory(Buffer& buffer, u64 total_size_bytes, u64 largest_copy,
                                  std::span<BufferCopy> copies) {
    if constexpr (USE_MEMORY_MAPS_FOR_UPLOADS) {
        MappedUploadMemory(buffer, total_size_bytes, copies);
    } else {
        ImmediateUploadMemory(buffer, largest_copy, copies);
    }
}

template <class P>
void BufferCache<P>::ImmediateUploadMemory([[maybe_unused]] Buffer& buffer,
                                           [[maybe_unused]] u64 largest_copy,
                                           [[maybe_unused]] std::span<const BufferCopy> copies) {
    if constexpr (!USE_MEMORY_MAPS_FOR_UPLOADS) {
        std::span<u8> immediate_buffer;
        for (const BufferCopy& copy : copies) {
            std::span<const u8> upload_span;
            const DAddr device_addr = buffer.CpuAddr() + copy.dst_offset;
            if (IsRangeGranular(device_addr, copy.size)) {
                auto* const ptr = device_memory.GetPointer<u8>(device_addr);
                if (ptr != nullptr) {
                    upload_span = std::span(ptr, copy.size);
                }
            } else {
                if (immediate_buffer.empty()) {
                    immediate_buffer = ImmediateBuffer(largest_copy);
                }
                if (!Settings::IsCurrentProgramSwitch2() &&
                    Settings::values.enable_gpu_buffer_readback.GetValue() &&
                    IsRegionGpuModified(device_addr, copy.size)) {
                    DownloadBufferMemory(buffer, device_addr, copy.size);
                }
                device_memory.ReadBlockUnsafe(device_addr, immediate_buffer.data(), copy.size);
                upload_span = immediate_buffer.subspan(0, copy.size);
            }
            buffer.ImmediateUpload(copy.dst_offset, upload_span);
        }
    }
}

template <class P>
size_t BufferCache<P>::MaxUploadChunkBytes() const noexcept {
    constexpr size_t MIN_CHUNK = 256_KiB;
    constexpr size_t DEFAULT_CHUNK = 4_MiB;
    if constexpr (requires { runtime.MaxStreamUploadSize(); }) {
        const size_t stream_max = runtime.MaxStreamUploadSize();
        if (stream_max > 0) {
            return (std::max)(MIN_CHUNK, (std::min)(stream_max, DEFAULT_CHUNK));
        }
    }
    return DEFAULT_CHUNK;
}

template <class P>
bool BufferCache<P>::UploadSpanChunked(Buffer& buffer, u64 dst_offset, std::span<const u8> data) {
    if (data.empty()) {
        return true;
    }
    if constexpr (USE_MEMORY_MAPS_FOR_UPLOADS) {
        const size_t chunk_budget = MaxUploadChunkBytes();
        size_t uploaded = 0;
        while (uploaded < data.size()) {
            const size_t chunk_size = (std::min)(chunk_budget, data.size() - uploaded);
            auto staging = runtime.UploadStagingBuffer(chunk_size);
            if (staging.mapped_span.empty()) {
                runtime.Finish();
                staging = runtime.UploadStagingBuffer(chunk_size);
            }
            if (staging.mapped_span.empty()) {
                return false;
            }
            std::memcpy(staging.mapped_span.data(), data.data() + uploaded, chunk_size);
            std::array<BufferCopy, 1> copy{{BufferCopy{
                .src_offset = staging.offset,
                .dst_offset = dst_offset + uploaded,
                .size = chunk_size,
            }}};
            const bool can_reorder = runtime.CanReorderUpload(buffer, copy);
            runtime.CopyBuffer(buffer, staging.buffer, copy, true, can_reorder);
            buffer.MarkUsage(copy[0].dst_offset, copy[0].size);
            uploaded += chunk_size;
        }
        return true;
    } else {
        buffer.ImmediateUpload(dst_offset, data);
        return true;
    }
}

template <class P>
void BufferCache<P>::MappedUploadMemory([[maybe_unused]] Buffer& buffer,
                                        [[maybe_unused]] u64 total_size_bytes,
                                        [[maybe_unused]] std::span<BufferCopy> copies) {
    if constexpr (USE_MEMORY_MAPS) {
        auto upload_staging = runtime.UploadStagingBuffer(total_size_bytes);
        if (upload_staging.mapped_span.empty()) {
            runtime.Finish();
            upload_staging = runtime.UploadStagingBuffer(total_size_bytes);
        }
        const std::span<u8> staging_pointer = upload_staging.mapped_span;
        if (!staging_pointer.empty()) {
            for (BufferCopy& copy : copies) {
                u8* const src_pointer = staging_pointer.data() + copy.src_offset;
                const DAddr device_addr = buffer.CpuAddr() + copy.dst_offset;
                if (!Settings::IsCurrentProgramSwitch2() &&
                    Settings::values.enable_gpu_buffer_readback.GetValue() &&
                    IsRegionGpuModified(device_addr, copy.size)) {
                    DownloadBufferMemory(buffer, device_addr, copy.size);
                }
                device_memory.ReadBlockUnsafe(device_addr, src_pointer, copy.size);
                // Apply the staging offset
                copy.src_offset += upload_staging.offset;
            }
            const bool can_reorder = runtime.CanReorderUpload(buffer, copies);
            runtime.CopyBuffer(buffer, upload_staging.buffer, copies, true, can_reorder);
            for (const BufferCopy& copy : copies) {
                buffer.MarkUsage(copy.dst_offset, copy.size);
            }
            return;
        }
        // F-03: Single contiguous staging buffer could not be allocated (e.g. giant vertex/buffer
        // burst under VRAM pressure). Split each copy into stream-sized chunks so geometry/buffers
        // are NEVER left stale on the GPU.
        const size_t chunk_budget = MaxUploadChunkBytes();
        static std::atomic<u32> chunked_warn_count{0};
        const u32 n = chunked_warn_count.fetch_add(1, std::memory_order_relaxed) + 1;
        if (n <= 4 || (n & (n - 1)) == 0) {
            LOG_WARNING(HW_GPU,
                        "Contiguous staging allocation of {} bytes failed; falling back to "
                        "{}-byte chunked upload (count={})",
                        total_size_bytes, chunk_budget, n);
        }
        for (const BufferCopy& copy : copies) {
            u64 uploaded = 0;
            while (uploaded < copy.size) {
                const u64 sub_size =
                    (std::min)(static_cast<u64>(chunk_budget), copy.size - uploaded);
                auto sub_staging = runtime.UploadStagingBuffer(static_cast<size_t>(sub_size));
                if (sub_staging.mapped_span.empty()) {
                    runtime.Finish();
                    sub_staging = runtime.UploadStagingBuffer(static_cast<size_t>(sub_size));
                }
                if (sub_staging.mapped_span.empty()) {
                    LOG_ERROR(HW_GPU,
                              "Failed to allocate {}-byte staging chunk for buffer upload ({} bytes total)",
                              sub_size, total_size_bytes);
                    return;
                }
                const u64 sub_dst_offset = copy.dst_offset + uploaded;
                const DAddr sub_device_addr = buffer.CpuAddr() + sub_dst_offset;
                if (!Settings::IsCurrentProgramSwitch2() &&
                    Settings::values.enable_gpu_buffer_readback.GetValue() &&
                    IsRegionGpuModified(sub_device_addr, sub_size)) {
                    DownloadBufferMemory(buffer, sub_device_addr, sub_size);
                }
                device_memory.ReadBlockUnsafe(sub_device_addr, sub_staging.mapped_span.data(),
                                              sub_size);
                std::array<BufferCopy, 1> sub_copy{{BufferCopy{
                    .src_offset = sub_staging.offset,
                    .dst_offset = sub_dst_offset,
                    .size = sub_size,
                }}};
                const bool can_reorder = runtime.CanReorderUpload(buffer, sub_copy);
                runtime.CopyBuffer(buffer, sub_staging.buffer, sub_copy, true, can_reorder);
                buffer.MarkUsage(sub_dst_offset, sub_size);
                uploaded += sub_size;
            }
        }
    }
}

template <class P>
bool BufferCache<P>::InlineMemory(DAddr dest_address, size_t copy_size,
                                  std::span<const u8> inlined_buffer) {
    const bool is_dirty = IsRegionRegistered(dest_address, copy_size);
    if (!is_dirty) {
        return false;
    }
    DAddr aligned_start = Common::AlignDown(dest_address, DEVICE_PAGESIZE);
    DAddr aligned_end = Common::AlignUp(dest_address + copy_size, DEVICE_PAGESIZE);
    if (!IsRegionGpuModified(aligned_start, aligned_end - aligned_start)) {
        return false;
    }

    InlineMemoryImplementation(dest_address, copy_size, inlined_buffer);

    return true;
}

template <class P>
void BufferCache<P>::InlineMemoryImplementation(DAddr dest_address, size_t copy_size,
                                                std::span<const u8> inlined_buffer) {
    ClearDownload(dest_address, copy_size);
    gpu_modified_ranges.Subtract(dest_address, copy_size);

    BufferId buffer_id = FindBuffer(dest_address, static_cast<u32>(copy_size));
    auto& buffer = slot_buffers[buffer_id];
    SynchronizeBuffer(buffer, dest_address, static_cast<u32>(copy_size));

    if constexpr (USE_MEMORY_MAPS_FOR_UPLOADS) {
        auto upload_staging = runtime.UploadStagingBuffer(copy_size);
        if (upload_staging.mapped_span.empty()) {
            runtime.Finish();
            upload_staging = runtime.UploadStagingBuffer(copy_size);
        }
        if (upload_staging.mapped_span.empty()) {
            if (!UploadSpanChunked(buffer, buffer.Offset(dest_address),
                                   inlined_buffer.first(copy_size))) {
                LOG_ERROR(HW_GPU,
                          "Failed to upload inline buffer ({} bytes) even after GPU drain and chunking",
                          copy_size);
            }
            return;
        }
        std::array copies{BufferCopy{
            .src_offset = upload_staging.offset,
            .dst_offset = buffer.Offset(dest_address),
            .size = copy_size,
        }};
        u8* const src_pointer = upload_staging.mapped_span.data();
        std::memcpy(src_pointer, inlined_buffer.data(), copy_size);
        const bool can_reorder = runtime.CanReorderUpload(buffer, copies);
        if constexpr (requires {
                          runtime.TryDeferInlineCopy(dest_address, copy_size, buffer.Handle(),
                                                     buffer.Offset(dest_address),
                                                     upload_staging.buffer, upload_staging.offset,
                                                     inlined_buffer);
                      }) {
            // Defer inline UBO updates only on non-Switch-2 titles (Switch 2 shaders read buffers
            // via 64-bit BDA LoadGlobal which bypasses UBO descriptors) and only when every
            // overlapping bound UBO is completely covered by this write (so fast-buffer patching
            // overwrites 100% of the UBO without ever exposing stale device_memory bytes).
            if (!can_reorder && copy_size <= 4096 && !Settings::IsCurrentProgramSwitch2()) {
                const DAddr write_end = dest_address + copy_size;
                bool hits_bound_ubo = false;
                bool partial_ubo_overlap = false;
                for (size_t st = 0; st < NUM_STAGES; ++st) {
                    const u32 mask = channel_state->enabled_uniform_buffer_masks[st];
                    if (mask == 0) {
                        continue;
                    }
                    ForEachEnabledBit(mask, [&](u32 idx) {
                        const auto& ub = channel_state->uniform_buffers[st][idx];
                        if (ub.size > 0 && ub.device_addr < write_end &&
                            dest_address < ub.device_addr + ub.size) {
                            hits_bound_ubo = true;
                            if (dest_address > ub.device_addr ||
                                write_end < ub.device_addr + ub.size) {
                                partial_ubo_overlap = true;
                            }
                        }
                    });
                }
                if (hits_bound_ubo && !partial_ubo_overlap &&
                    runtime.TryDeferInlineCopy(dest_address, copy_size, buffer.Handle(),
                                               buffer.Offset(dest_address), upload_staging.buffer,
                                               upload_staging.offset, inlined_buffer)) {
                    for (size_t st = 0; st < NUM_STAGES; ++st) {
                        const u32 mask = channel_state->enabled_uniform_buffer_masks[st];
                        if (mask == 0) {
                            continue;
                        }
                        ForEachEnabledBit(mask, [&](u32 idx) {
                            const auto& ub = channel_state->uniform_buffers[st][idx];
                            if (ub.size > 0 && ub.device_addr < write_end &&
                                dest_address < ub.device_addr + ub.size) {
                                channel_state->dirty_uniform_buffers[st] |= 1u << idx;
                            }
                        });
                    }
                    buffer.MarkUsage(buffer.Offset(dest_address), copy_size);
                    return;
                }
            }
        }
        runtime.CopyBuffer(buffer, upload_staging.buffer, copies, true, can_reorder);
        buffer.MarkUsage(copies[0].dst_offset, copies[0].size);
    } else {
        buffer.ImmediateUpload(buffer.Offset(dest_address), inlined_buffer.first(copy_size));
    }
}

template <class P>
void BufferCache<P>::DownloadBufferMemory(Buffer& buffer) {
    DownloadBufferMemory(buffer, buffer.CpuAddr(), buffer.SizeBytes());
}

template <class P>
void BufferCache<P>::DownloadBuffersMemory(std::span<const BufferId> buffer_ids) {
    if constexpr (requires { runtime.FlushDeferredInlineCopies(); }) {
        if (runtime.HasDeferredInlineCopies()) {
            runtime.FlushDeferredInlineCopies();
        }
    }
    struct Download {
        BufferId buffer_id;
        BufferCopy copy;
    };
    boost::container::small_vector<Download, 16> downloads;
    u64 total_size_bytes = 0;
    for (const BufferId buffer_id : buffer_ids) {
        Buffer& buffer = slot_buffers[buffer_id];
        const DAddr buffer_addr = buffer.CpuAddr();
        memory_tracker.ForEachDownloadRangeAndClear(
            buffer_addr, buffer.SizeBytes(), [&](u64 device_addr_out, u64 range_size) {
                gpu_modified_ranges.ForEachInRange(device_addr_out, range_size,
                                                   [&](DAddr start, DAddr end) {
                    downloads.push_back({buffer_id, BufferCopy{
                                                        .src_offset = start - buffer_addr,
                                                        .dst_offset = total_size_bytes,
                                                        .size = end - start,
                                                    }});
                    total_size_bytes += Common::AlignUp(end - start, 64);
                });
                ClearDownload(device_addr_out, range_size);
                gpu_modified_ranges.Subtract(device_addr_out, range_size);
            });
    }
    if (total_size_bytes == 0) {
        return;
    }
    auto download_staging = runtime.DownloadStagingBuffer(total_size_bytes);
    if (download_staging.mapped_span.empty() || download_staging.mapped_span.data() == nullptr) {
        LOG_WARNING(HW_GPU, "Failed to allocate download staging buffer ({} bytes)",
                    total_size_bytes);
        return;
    }
    for (Download& download : downloads) {
        download.copy.dst_offset += download_staging.offset;
        Buffer& buffer = slot_buffers[download.buffer_id];
        buffer.MarkUsage(download.copy.src_offset, download.copy.size);
        runtime.CopyBuffer(download_staging.buffer, buffer, std::span{&download.copy, 1}, true);
    }
    runtime.Finish();
    const u8* const mapped_memory = download_staging.mapped_span.data();
    for (const Download& download : downloads) {
        const DAddr device_addr = slot_buffers[download.buffer_id].CpuAddr() + download.copy.src_offset;
        device_memory.WriteBlockUnsafe(
            device_addr, mapped_memory + (download.copy.dst_offset - download_staging.offset),
            download.copy.size);
    }
}

template <class P>
void BufferCache<P>::DownloadBufferMemory(Buffer& buffer, DAddr device_addr, u64 size) {
    if constexpr (requires { runtime.FlushDeferredInlineCopies(); }) {
        if (runtime.HasDeferredInlineCopies()) {
            runtime.FlushDeferredInlineCopies();
        }
    }
    boost::container::small_vector<BufferCopy, 1> copies;
    u64 total_size_bytes = 0;
    u64 largest_copy = 0;
    memory_tracker.ForEachDownloadRangeAndClear(
        device_addr, size, [&](u64 device_addr_out, u64 range_size) {
            const DAddr buffer_addr = buffer.CpuAddr();
            const auto add_download = [&](DAddr start, DAddr end) {
                const u64 new_offset = start - buffer_addr;
                const u64 new_size = end - start;
                copies.push_back(BufferCopy{
                    .src_offset = new_offset,
                    .dst_offset = total_size_bytes,
                    .size = new_size,
                });
                // Align up to avoid cache conflicts
                constexpr u64 align = 64ULL;
                constexpr u64 mask = ~(align - 1ULL);
                total_size_bytes += (new_size + align - 1) & mask;
                largest_copy = (std::max)(largest_copy, new_size);
            };

            gpu_modified_ranges.ForEachInRange(device_addr_out, range_size, add_download);
            ClearDownload(device_addr_out, range_size);
            gpu_modified_ranges.Subtract(device_addr_out, range_size);
        });
    if (total_size_bytes == 0) {
        return;
    }

    if constexpr (USE_MEMORY_MAPS) {
        auto download_staging = runtime.DownloadStagingBuffer(total_size_bytes);
        const u8* const mapped_memory = download_staging.mapped_span.data();
        if (mapped_memory == nullptr || download_staging.mapped_span.empty()) {
            LOG_WARNING(HW_GPU, "Failed to allocate buffer download staging ({} bytes)",
                        total_size_bytes);
            return;
        }
        const std::span<BufferCopy> copies_span(copies.data(), copies.data() + copies.size());
        for (BufferCopy& copy : copies) {
            // Modify copies to have the staging offset in mind
            copy.dst_offset += download_staging.offset;
            buffer.MarkUsage(copy.src_offset, copy.size);
        }
        runtime.CopyBuffer(download_staging.buffer, buffer, copies_span, true);
        runtime.Finish();
        for (const BufferCopy& copy : copies) {
            const DAddr copy_device_addr = buffer.CpuAddr() + copy.src_offset;
            // Undo the modified offset
            const u64 dst_offset = copy.dst_offset - download_staging.offset;
            const u8* copy_mapped_memory = mapped_memory + dst_offset;
            device_memory.WriteBlockUnsafe(copy_device_addr, copy_mapped_memory, copy.size);
        }
    } else {
        const std::span<u8> immediate_buffer = ImmediateBuffer(largest_copy);
        for (const BufferCopy& copy : copies) {
            buffer.ImmediateDownload(copy.src_offset, immediate_buffer.subspan(0, copy.size));
            const DAddr copy_device_addr = buffer.CpuAddr() + copy.src_offset;
            device_memory.WriteBlockUnsafe(copy_device_addr, immediate_buffer.data(), copy.size);
        }
    }
}

template <class P>
void BufferCache<P>::DeleteBuffer(BufferId buffer_id, bool do_not_mark) {
    if constexpr (requires { runtime.FlushDeferredInlineCopies(); }) {
        if (runtime.HasDeferredInlineCopies()) {
            runtime.FlushDeferredInlineCopies();
        }
    }
    bool dirty_index{false};
    boost::container::small_vector<u64, NUM_VERTEX_BUFFERS> dirty_vertex_buffers;
    const auto scalar_replace = [buffer_id](Binding& binding) {
        if (binding.buffer_id == buffer_id) {
            binding.buffer_id = BufferId{};
        }
    };
    const auto replace = [scalar_replace](std::span<Binding> bindings) {
        std::ranges::for_each(bindings, scalar_replace);
    };

    if (channel_state->index_buffer.buffer_id == buffer_id) {
        channel_state->index_buffer.buffer_id = BufferId{};
        dirty_index = true;
    }

    for (u32 index = 0; index < channel_state->vertex_buffers.size(); index++) {
        auto& binding = channel_state->vertex_buffers[index];
        if (binding.buffer_id == buffer_id) {
            binding.buffer_id = BufferId{};
            UpdateVertexBufferSlot(index, binding);
            dirty_vertex_buffers.push_back(index);
        }
    }
    std::ranges::for_each(channel_state->uniform_buffers, replace);
    std::ranges::for_each(channel_state->storage_buffers, replace);
    replace(channel_state->transform_feedback_buffers);
    replace(channel_state->compute_uniform_buffers);
    replace(channel_state->compute_storage_buffers);

    // Mark the whole buffer as CPU written to stop tracking CPU writes
    if (!do_not_mark) {
        Buffer& buffer = slot_buffers[buffer_id];
        memory_tracker.MarkRegionAsCpuModified(buffer.CpuAddr(), buffer.SizeBytes());
    }

    ++buffer_deletions;
    Unregister(buffer_id);

    if (!do_not_mark || !immediately_free) {
        delayed_destruction_ring.Push(std::move(slot_buffers[buffer_id]));
    }

    slot_buffers.erase(buffer_id);
    if constexpr (requires { runtime.InvalidateBoundBufferCache(); }) {
        runtime.InvalidateBoundBufferCache();
    }

    if constexpr (HAS_PERSISTENT_UNIFORM_BUFFER_BINDINGS) {
        channel_state->dirty_uniform_buffers.fill(~u32{0});
        channel_state->uniform_buffer_binding_sizes.fill({});
    }

    auto& flags = maxwell3d->dirty.flags;
    if (dirty_index) {
        flags[Dirty::IndexBuffer] = true;
    }

    if (dirty_vertex_buffers.size() > 0) {
        flags[Dirty::VertexBuffers] = true;
        for (auto index : dirty_vertex_buffers) {
            flags[Dirty::VertexBuffer0 + index] = true;
        }
    }
    channel_state->has_deleted_buffers = true;
}

template <class P>
Binding BufferCache<P>::StorageBufferBinding(GPUVAddr ssbo_addr, u32 cbuf_index,
                                             bool is_written, bool native_pointer) const {
    const GPUVAddr gpu_addr = gpu_memory->Read<u64>(ssbo_addr);

    if (gpu_addr == 0) {
        return NULL_BINDING;
    }

    u32 size = [&]() {
        const u32 memory_layout_size =
            static_cast<u32>(gpu_memory->GetMemoryLayoutSize(gpu_addr));
        // A native (Switch 2) compute program's pointer is bare: the word after it is another
        // parameter (a dimension, stride or texture handle), not an NVN buffer size.
        if (native_pointer) {
            return (std::min)(memory_layout_size, static_cast<u32>(8_MiB));
        }
        const u64 next_qword = gpu_memory->Read<u64>(ssbo_addr + 8);
        const u32 packed_size = static_cast<u32>(next_qword);
        const bool next_qword_is_size = static_cast<u32>(next_qword >> 32) == 0 &&
                                        packed_size != 0 &&
                                        packed_size <= memory_layout_size;
        if (next_qword_is_size) {
            return packed_size;
        }
        return (std::min)(memory_layout_size, static_cast<u32>(8_MiB));
    }();
    if (native_pointer && size != 0 && !gpu_memory->IsFullyMappedRange(gpu_addr, size)) {
        // Stop where the mapping does.
        u32 mapped_prefix = 0;
        for (const auto& [address, length] : gpu_memory->GetSubmappedRange(gpu_addr, size)) {
            if (address != gpu_addr + mapped_prefix) {
                break;
            }
            mapped_prefix += static_cast<u32>(length);
        }
        size = mapped_prefix;
    }

    // Alignment only applies to the offset of the buffer
    const u32 alignment = runtime.GetStorageBufferAlignment();
    const GPUVAddr aligned_gpu_addr = Common::AlignDown(gpu_addr, alignment);
    const u32 aligned_size = static_cast<u32>(gpu_addr - aligned_gpu_addr) + size;

    const std::optional<DAddr> aligned_device_addr = gpu_memory->GpuToCpuAddress(aligned_gpu_addr);
    if (!aligned_device_addr || size == 0) {
        LOG_DEBUG(HW_GPU, "Failed to find storage buffer for cbuf index {}", cbuf_index);
        return NULL_BINDING;
    }
    const std::optional<DAddr> device_addr =
        ((gpu_addr >> 12) == (aligned_gpu_addr >> 12))
            ? std::optional<DAddr>{*aligned_device_addr + (gpu_addr - aligned_gpu_addr)}
            : gpu_memory->GpuToCpuAddress(gpu_addr);
    if (!device_addr) {
        LOG_DEBUG(HW_GPU, "Failed to find unaligned storage buffer for cbuf index {}", cbuf_index);
        return NULL_BINDING;
    }
    // The end address used for size calculation does not need to be aligned
    const DAddr cpu_end = Common::AlignUp(*device_addr + size, Core::DEVICE_PAGESIZE);

    const Binding binding{
        .device_addr = *aligned_device_addr,
        .size = is_written ? aligned_size : static_cast<u32>(cpu_end - *aligned_device_addr),
        .buffer_id = BufferId{},
    };
    return binding;
}

template <class P>
TextureBufferBinding BufferCache<P>::GetTextureBufferBinding(GPUVAddr gpu_addr, u32 size,
                                                             PixelFormat format) {
    const std::optional<DAddr> device_addr = gpu_memory->GpuToCpuAddress(gpu_addr);
    TextureBufferBinding binding;
    if (!device_addr || size == 0) {
        binding.device_addr = 0;
        binding.size = 0;
        binding.buffer_id = NULL_BUFFER_ID;
        binding.format = PixelFormat::Invalid;
    } else {
        binding.device_addr = *device_addr;
        binding.size = size;
        binding.buffer_id = BufferId{};
        binding.format = format;
    }
    return binding;
}

template <class P>
std::span<const u8> BufferCache<P>::ImmediateBufferWithData(DAddr device_addr, size_t size) {
    u8* const base_pointer = device_memory.GetPointer<u8>(device_addr);
    if (IsRangeGranular(device_addr, size) ||
        base_pointer + size == device_memory.GetPointer<u8>(device_addr + size)) {
        return std::span(base_pointer, size);
    } else {
        const std::span<u8> span = ImmediateBuffer(size);
        device_memory.ReadBlockUnsafe(device_addr, span.data(), size);
        return span;
    }
}

template <class P>
std::span<u8> BufferCache<P>::ImmediateBuffer(size_t wanted_capacity) {
    immediate_buffer_alloc.resize_destructive(wanted_capacity);
    return std::span<u8>(immediate_buffer_alloc.data(), wanted_capacity);
}

template <class P>
bool BufferCache<P>::HasFastUniformBufferBound(size_t stage, u32 binding_index) const noexcept {
    return ((channel_state->fast_bound_uniform_buffers[stage] >> binding_index) & 1u) != 0;
}

template <class P>
std::pair<typename BufferCache<P>::Buffer*, u32> BufferCache<P>::GetDrawIndirectCount() {
    auto& buffer = slot_buffers[channel_state->count_buffer_binding.buffer_id];
    return std::make_pair(&buffer, buffer.Offset(channel_state->count_buffer_binding.device_addr));
}

template <class P>
std::pair<typename BufferCache<P>::Buffer*, u32> BufferCache<P>::GetDrawIndirectBuffer() {
    auto& buffer = slot_buffers[channel_state->indirect_buffer_binding.buffer_id];
    return std::make_pair(&buffer,
                          buffer.Offset(channel_state->indirect_buffer_binding.device_addr));
}

template <class P>
void BufferCache<P>::Nx2NoteListWrite(BufferId buffer_id, DAddr device_addr, u64 size) {
    if constexpr (!IS_OPENGL) {
        if (size == 0 || !Tegra::g_nx2_has_command_list_pages.load(std::memory_order_relaxed)) {
            return;
        }
        constexpr u64 page_bits = Tegra::Nx2WrittenPageBits;
        const u64 last = (std::min<u64>)((device_addr + size - 1) >> page_bits,
                                         Tegra::g_nx2_command_list_pages.size() * 64 - 1);
        for (u64 page = device_addr >> page_bits; page <= last;) {
            // Storage buffers can be large: skip 64 pages at a time where none is a list page.
            const u64 word =
                Tegra::g_nx2_command_list_pages[page / 64].load(std::memory_order_relaxed) >>
                (page % 64);
            if (word == 0) {
                page = (page / 64 + 1) * 64;
                continue;
            }
            if (word & 1) {
                const DAddr page_addr = page << page_bits;
                {
                    std::scoped_lock lock{nx2_list_mutex};
                    Nx2ListPage& entry = nx2_list_pages[page_addr];
                    ++entry.writes;
                    if (!nx2_collect_list_copies && !entry.draw_written) {
                        entry.draw_written = true;
                        LOG_INFO(HW_GPU, "Command list page {:#x} is written by draws too: its "
                                         "lists drain the split",
                                 page_addr);
                    }
                }
                if (nx2_collect_list_copies) {
                    nx2_list_copy_requests.emplace_back(buffer_id, page_addr);
                }
            }
            ++page;
        }
    }
}

template <class P>
bool BufferCache<P>::Nx2CopyListPages(u64 tick) {
    if constexpr (IS_OPENGL) {
        return false;
    } else {
        if (nx2_list_copy_requests.empty()) {
            return false;
        }
        std::ranges::sort(nx2_list_copy_requests, {}, &std::pair<BufferId, DAddr>::second);
        constexpr DAddr page_size = DAddr{1} << Tegra::Nx2WrittenPageBits;
        bool recorded = false;
        for (size_t i = 0; i < nx2_list_copy_requests.size(); ++i) {
            const auto [buffer_id, page] = nx2_list_copy_requests[i];
            if (i + 1 < nx2_list_copy_requests.size() &&
                nx2_list_copy_requests[i + 1].second == page) {
                continue;
            }
            Buffer& buffer = slot_buffers[buffer_id];
            const DAddr begin = (std::max<DAddr>)(page, buffer.CpuAddr());
            const DAddr end =
                (std::min<DAddr>)(page + page_size, buffer.CpuAddr() + buffer.SizeBytes());
            if (begin >= end) {
                continue;
            }
            Nx2Staging staging = runtime.DownloadStagingBuffer(page_size, true);
            if (staging.mapped_span.empty() || staging.mapped_span.data() == nullptr) {
                LOG_WARNING(HW_GPU, "Failed to allocate NX2 list copy staging buffer ({} bytes)",
                            page_size);
                continue;
            }
            const BufferCopy copy{
                .src_offset = buffer.Offset(begin),
                .dst_offset = staging.offset + (begin - page),
                .size = end - begin,
            };
            buffer.MarkUsage(copy.src_offset, copy.size);
            runtime.CopyBuffer(staging.buffer, buffer, std::span{&copy, 1}, true);
            recorded = true;
            std::scoped_lock lock{nx2_list_mutex};
            Nx2ListPage& entry = nx2_list_pages[page];
            if (entry.copy) {
                nx2_retired_list_copies.emplace_back(entry.copy_tick, std::move(*entry.copy));
            }
            entry.copy = staging;
            entry.copy_writes = entry.writes;
            entry.copy_tick = tick;
            entry.copy_begin = static_cast<u32>(begin - page);
            entry.copy_end = static_cast<u32>(end - page);
        }
        nx2_list_copy_requests.clear();
        std::erase_if(nx2_retired_list_copies, [this](auto& retired) {
            if (!runtime.IsFree(retired.first)) {
                return false;
            }
            runtime.FreeDeferredStagingBuffer(retired.second);
            return true;
        });
        return recorded;
    }
}

template <class P>
auto BufferCache<P>::Nx2ReadListCopy(DAddr device_addr, std::span<u8> out) -> Nx2ListRead {
    if constexpr (IS_OPENGL) {
        return Nx2ListRead::Unknown;
    } else {
        constexpr DAddr page_size = DAddr{1} << Tegra::Nx2WrittenPageBits;
        const DAddr page = device_addr & ~(page_size - 1);
        const u64 offset = device_addr - page;
        if (offset + out.size() > page_size) {
            return Nx2ListRead::Unknown;
        }
        const auto current = [&](const Nx2ListPage& entry) {
            return entry.copy && entry.copy->mapped_span.data() != nullptr &&
                   offset + out.size() <= entry.copy->mapped_span.size() &&
                   !entry.draw_written && entry.copy_writes == entry.writes &&
                   offset >= entry.copy_begin && offset + out.size() <= entry.copy_end;
        };
        u64 tick{};
        u64 writes{};
        {
            std::scoped_lock lock{nx2_list_mutex};
            const auto it = nx2_list_pages.find(page);
            if (it == nx2_list_pages.end()) {
                return Nx2ListRead::Unknown;
            }
            const Nx2ListPage& entry = it->second;
            // Pages the CPU writes the lists of (GPU-written once, long before) stay synced.
            if (!entry.draw_written && entry.synced_writes == entry.writes) {
                return Nx2ListRead::Synced;
            }
            if (!current(entry)) {
                return Nx2ListRead::Unknown;
            }
            // The lists after the first of a batch find the copy done: read it at once.
            if (runtime.IsFree(entry.copy_tick)) {
                std::memcpy(out.data(), entry.copy->mapped_span.data() + offset, out.size());
                return Nx2ListRead::Copied;
            }
            tick = entry.copy_tick;
            writes = entry.copy_writes;
        }
        // Submitted with the work that wrote the page (Nx2CopyListPages's caller flushes).
        runtime.WaitSubmittedTick(tick);
        std::scoped_lock lock{nx2_list_mutex};
        const auto it = nx2_list_pages.find(page);
        if (it == nx2_list_pages.end() || !current(it->second) || it->second.copy_tick != tick ||
            it->second.copy_writes != writes) {
            return Nx2ListRead::Unknown;
        }
        std::memcpy(out.data(), it->second.copy->mapped_span.data() + offset, out.size());
        return Nx2ListRead::Copied;
    }
}

template <class P>
void BufferCache<P>::Nx2NoteListSynced(DAddr page) {
    if constexpr (!IS_OPENGL) {
        std::scoped_lock lock{nx2_list_mutex};
        Nx2ListPage& entry = nx2_list_pages[page];
        entry.synced_writes = entry.writes;
    }
}

template <class P>
void BufferCache<P>::Nx2NoteListHostWrite(DAddr device_addr, u64 size) {
    if constexpr (!IS_OPENGL) {
        if (size == 0 || !Tegra::g_nx2_has_command_list_pages.load(std::memory_order_relaxed)) {
            return;
        }
        constexpr u64 page_bits = Tegra::Nx2WrittenPageBits;
        const u64 last = (std::min<u64>)((device_addr + size - 1) >> page_bits,
                                         Tegra::g_nx2_command_list_pages.size() * 64 - 1);
        for (u64 page = device_addr >> page_bits; page <= last; ++page) {
            if (!((Tegra::g_nx2_command_list_pages[page / 64].load(std::memory_order_relaxed) >>
                   (page % 64)) &
                  1)) {
                continue;
            }
            std::scoped_lock lock{nx2_list_mutex};
            const auto it = nx2_list_pages.find(page << page_bits);
            if (it == nx2_list_pages.end()) {
                continue;
            }
            Nx2ListPage& entry = it->second;
            const bool synced = entry.synced_writes == entry.writes;
            ++entry.writes;
            if (synced) {
                entry.synced_writes = entry.writes;
            }
        }
    }
}

} // namespace VideoCommon
