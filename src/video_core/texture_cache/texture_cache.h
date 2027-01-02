// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <ankerl/unordered_dense.h>
#include <boost/container/small_vector.hpp>
#include <fmt/format.h>

#if defined(__linux__) || defined(__ANDROID__)
#include <sys/mman.h>
#include <unistd.h>
#endif

#include "common/alignment.h"
#include "common/compat_registry.h"
#include "common/logging.h"
#include "common/memory_detect.h"
#include "common/settings.h"
#include "common/slot_vector.h"
#include "common/thermal_governor.h"
#include "video_core/memory_manager.h"
#include "video_core/nx2.h"
#include "video_core/control/channel_state.h"
#include "video_core/dirty_flags.h"
#include "video_core/engines/kepler_compute.h"
#include "video_core/guest_memory.h"
#include "video_core/host1x/gpu_device_memory_manager.h"
#include "video_core/texture_cache/image_view_base.h"
#include "video_core/texture_cache/samples_helper.h"
#include "video_core/texture_cache/texture_cache_base.h"
#include "video_core/texture_cache/memory_budget.h"
#include "video_core/texture_cache/storm_mvcc_radix.h"
#include "video_core/texture_cache/clear_targets.h"
#include "video_core/texture_cache/transcode_bcn_etc2.h"
#include "video_core/texture_cache/util.h"
#include "video_core/renderer_vulkan/vk_lowend_pass_guard.h"
#include "video_core/textures/decoders.h"
#include "video_core/textures/nx2_compression.h"

namespace VideoCommon {

using Tegra::Texture::TICEntry;
using Tegra::Texture::TSCEntry;
using VideoCore::Surface::GetFormatType;
using VideoCore::Surface::PixelFormat;
using VideoCore::Surface::SurfaceType;
using namespace Common::Literals;

[[nodiscard]] constexpr bool HasGpuOwnedLayout(const ImageBase& image) noexcept {
    // GPU-rendered targets use the renderer's layout; avoid rejecting or overwriting them on
    // native_tiling mismatch when no CPU write is pending.
    return False(image.flags & ImageFlagBits::CpuModified) &&
           True(image.flags & (ImageFlagBits::GpuModified | ImageFlagBits::RenderTarget));
}

namespace detail {
struct FakeImageTracker {
    ankerl::unordered_dense::map<u32, std::pair<ImageId, u64>> images;
    u64 total_bytes{0};
    u64 insert_count{0};
};

inline ankerl::unordered_dense::map<const void*, std::unique_ptr<FakeImageTracker>>& FakeTrackerMap(
    std::mutex*& out_mutex) {
    static std::mutex map_mutex;
    static ankerl::unordered_dense::map<const void*, std::unique_ptr<FakeImageTracker>> trackers;
    out_mutex = &map_mutex;
    return trackers;
}

inline FakeImageTracker& GetFakeTracker(const void* cache) {
    std::mutex* map_mutex = nullptr;
    auto& trackers = FakeTrackerMap(map_mutex);
    std::scoped_lock lk{*map_mutex};
    auto& entry = trackers[cache];
    if (!entry) {
        entry = std::make_unique<FakeImageTracker>();
    }
    return *entry;
}

inline void RemoveFakeTracker(const void* cache) {
    std::mutex* map_mutex = nullptr;
    auto& trackers = FakeTrackerMap(map_mutex);
    std::scoped_lock lk{*map_mutex};
    trackers.erase(cache);
}

[[nodiscard]] inline bool IsLowRamTextureHost() noexcept {
    static const bool low_ram = [] {
        const u64 host_ram = Common::GetMemInfo().TotalPhysicalMemory;
        return host_ram > 0 && host_ram <= (4608ULL * 1024ULL * 1024ULL);
    }();
    return low_ram;
}

inline void ReleaseTextureScratchIfOversized(Common::ScratchBuffer<u8>& buf,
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
} // namespace detail

template <class P>
TextureCache<P>::TextureCache(Runtime& runtime_, Tegra::MaxwellDeviceMemoryManager& device_memory_)
    : runtime{runtime_}, device_memory{device_memory_} {
    // Configure null sampler
    TSCEntry sampler_descriptor{};
    sampler_descriptor.min_filter.Assign(Tegra::Texture::TextureFilter::Linear);
    sampler_descriptor.mag_filter.Assign(Tegra::Texture::TextureFilter::Linear);
    sampler_descriptor.mipmap_filter.Assign(Tegra::Texture::TextureMipmapFilter::Linear);
    sampler_descriptor.cubemap_anisotropy.Assign(1);

    // Keep initial scratch allocations modest on <= 4.5 GiB devices to preserve PSS headroom.
    const bool low_ram_init = detail::IsLowRamTextureHost();
    const size_t swizzle_init_cap = low_ram_init ? 2_MiB : 8_MiB;
    const size_t unswizzle_init_cap = low_ram_init ? 512_KiB : 1_MiB;
    swizzle_data_buffer.resize_destructive(swizzle_init_cap);
    unswizzle_data_buffer.resize_destructive(unswizzle_init_cap);

    // Make sure the first index is reserved for the null resources
    // This way the null resource becomes a compile time constant
    void(slot_images.insert(NullImageParams{}));
    void(slot_image_views.insert(runtime, NullImageViewParams{}));
    void(slot_samplers.insert(runtime, sampler_descriptor));

    if constexpr (HAS_DEVICE_MEMORY_INFO) {
        const s64 device_local_memory = static_cast<s64>(runtime.GetDeviceLocalMemory());
        device_local_memory_bytes = static_cast<u64>((std::max)(device_local_memory, s64{0}));
        const s64 min_spacing_expected = device_local_memory - 1_GiB;
        const s64 min_spacing_critical = device_local_memory - 512_MiB;
        const s64 mem_threshold = (std::min)(device_local_memory, TARGET_THRESHOLD);
        const s64 min_vacancy_expected = (6 * mem_threshold) / 10;
        const s64 min_vacancy_critical = (2 * mem_threshold) / 10;
        expected_memory = static_cast<u64>(
            (std::max)((std::min)(device_local_memory - min_vacancy_expected, min_spacing_expected),
                     DEFAULT_EXPECTED_MEMORY));
        critical_memory = static_cast<u64>(
            (std::max)((std::min)(device_local_memory - min_vacancy_critical, min_spacing_critical),
                     DEFAULT_CRITICAL_MEMORY));
        minimum_memory = static_cast<u64>(
            (std::max)((std::min)(device_local_memory - min_vacancy_expected, min_spacing_expected),
                     DEFAULT_EXPECTED_MEMORY));
#ifdef __ANDROID__
        if (Settings::IsCurrentProgramSwitch2() && device_local_memory_bytes >= 6_GiB) {
            const auto s2 = ComputeSwitch2TextureThresholds(device_local_memory_bytes, device_local_memory_bytes, true);
            expected_memory = s2.expected;
            critical_memory = s2.critical;
            minimum_memory = s2.minimum;
        } else {
            const u64 host_ram = Common::GetMemInfo().TotalPhysicalMemory;
            u64 cap_expected = 512_MiB;
            u64 cap_critical = 768_MiB;
            if (host_ram < (5500ULL * 1024ULL * 1024ULL)) {
                // Low-RAM Android (3-4 GB devices like SM-A075F): prevent LMKD OOM thrashing
                cap_expected = 256_MiB;
                cap_critical = 448_MiB;
            } else if (host_ram >= 12_GiB) {
                cap_expected = 2048_MiB;
                cap_critical = 3072_MiB;
            } else if (host_ram >= 8_GiB) {
                cap_expected = 1024_MiB;
                cap_critical = 1536_MiB;
            }
            expected_memory = (std::min)(expected_memory, cap_expected);
            critical_memory = (std::min)(critical_memory, cap_critical);
            minimum_memory = (std::min)(minimum_memory, expected_memory / 2);
        }
#endif
    } else {
        expected_memory = DEFAULT_EXPECTED_MEMORY + 256_MiB;
        critical_memory = DEFAULT_CRITICAL_MEMORY + 512_MiB;
        minimum_memory = 0;
#ifdef __ANDROID__
        const u64 host_ram_fb = Common::GetMemInfo().TotalPhysicalMemory;
        const u64 fb_expected = host_ram_fb < (5500ULL * 1024ULL * 1024ULL) ? 256_MiB : 512_MiB;
        const u64 fb_critical = host_ram_fb < (5500ULL * 1024ULL * 1024ULL) ? 448_MiB : 768_MiB;
        expected_memory = (std::min)(expected_memory, fb_expected);
        critical_memory = (std::min)(critical_memory, fb_critical);
#endif
    }

    has_barrier_feedback_loops = Settings::values.barrier_feedback_loops.GetValue();
    const bool gpu_unswizzle_enabled = Settings::values.gpu_unswizzle_enabled.GetValue();

    if (gpu_unswizzle_enabled) {
        static constexpr std::array<u64, 5> max_sizes{16_MiB, 32_MiB, 128_MiB, 256_MiB, 512_MiB};
        static constexpr std::array<u64, 5> stream_sizes{4_MiB, 8_MiB, 16_MiB, 32_MiB, 64_MiB};
        static constexpr std::array<u32, 5> chunk_sizes{32, 64, 128, 256, 512};
        const auto idx_or = [](auto val, size_t def_idx) -> size_t {
            const size_t idx = static_cast<size_t>(val);
            return idx < 5 ? idx : def_idx;
        };
        gpu_unswizzle_maxsize = max_sizes[idx_or(Settings::values.gpu_unswizzle_texture_size.GetValue(), 2)];
        swizzle_chunk_size = stream_sizes[idx_or(Settings::values.gpu_unswizzle_stream_size.GetValue(), 2)];
        swizzle_slices_per_batch = chunk_sizes[idx_or(Settings::values.gpu_unswizzle_chunk_size.GetValue(), 2)];
#ifdef __ANDROID__
        gpu_unswizzle_maxsize = (std::min)(gpu_unswizzle_maxsize, static_cast<u64>(64_MiB));
#endif
    } else {
        gpu_unswizzle_maxsize = 0;
        swizzle_chunk_size = 0;
        swizzle_slices_per_batch = 0;
    }
    if constexpr (requires { runtime.SetSparseOomGcCallback(std::function<void()>{}); }) {
        runtime.SetSparseOomGcCallback([this]() {
            RunGarbageCollector(true);
            sentenced_images.ClearAll();
            sentenced_framebuffers.ClearAll();
            sentenced_image_view.ClearAll();
        });
    }
}

template <class P>
void TextureCache<P>::SignalShutdownAsync() noexcept {
    shutting_down_async.store(true, std::memory_order_release);
}

template <class P>
void TextureCache<P>::CancelPendingAsyncWork() {
    shutting_down_async.store(true, std::memory_order_release);
    {
        std::scoped_lock lock{mutex};
        for (auto& decode : async_decodes) {
            if (decode) {
                decode->retry_needed.store(false, std::memory_order_release);
                decode->cancelled.store(true, std::memory_order_release);
            }
        }
        for (auto& sparse : sparse_upload_queue) {
            if (sparse.inflight_slice) {
                sparse.inflight_slice->cancelled.store(true, std::memory_order_release);
                sparse.inflight_slice.reset();
            }
        }
        sparse_upload_queue.clear();
    }
    texture_decode_worker.SetMaxActiveWorkers(texture_decode_worker.TotalWorkers());
    texture_decode_worker.WaitForRequests();
}

template <class P>
TextureCache<P>::~TextureCache() {
    CancelPendingAsyncWork();
    if constexpr (requires { runtime.SupportsDeferredUploadStaging(); }) {
        for (auto& decode : async_decodes) {
            if (decode && decode->preallocated_staging.has_value()) {
                runtime.FreeDeferredStagingBuffer(*decode->preallocated_staging);
                decode->preallocated_staging.reset();
            }
        }
    }
    async_decodes.clear();
    async_decode_pending_bytes = 0;
    detail::RemoveFakeTracker(this);
}

template <class P>
void TextureCache<P>::RunGarbageCollector(bool force_flush) {
    if (!force_flush && !Settings::values.use_lru_cache.GetValue()) {
        return;
    }
    host_oom_retry_frame = 0;
    const bool is_s2 = Settings::IsCurrentProgramSwitch2();
    if (is_s2) {
#ifdef __ANDROID__
        const auto limits = ComputeSwitch2TextureThresholds(device_local_memory_bytes, device_local_memory_bytes, true);
#else
        u64 budget = 0;
        if constexpr (requires { runtime.GetDeviceMemoryBudget(); }) {
            budget = runtime.GetDeviceMemoryBudget();
        }
        const auto limits = ComputeSwitch2TextureThresholds(budget, device_local_memory_bytes, false);
#endif
        expected_memory = limits.expected;
        critical_memory = limits.critical;
        minimum_memory = limits.minimum;
    }

    const bool vram_gc = Settings::values.vram_garbage_collection.GetValue();
    const bool is_low_ram = detail::IsLowRamTextureHost();
    bool high_priority_mode = false;
    bool aggressive_mode = false;
    u64 ticks_to_destroy = 0;
    size_t num_iterations = 0;
    size_t sync_downloads = 0;
    const auto EffectiveUsedMemory = [this]() -> u64 {
        u64 sparse_bytes = 0;
        if constexpr (requires { runtime.SparseCommittedMemoryBytes(); }) {
            sparse_bytes = runtime.SparseCommittedMemoryBytes();
        }
#ifdef __ANDROID__
        return (total_used_memory > expected_memory) ? total_used_memory
                                                     : (image_bytes + sparse_bytes);
#else
        if (runtime.CanReportMemoryUsage()) {
            return total_used_memory;
        }
        return total_used_memory + sparse_bytes;
#endif
    };
    const auto Configure = [&](bool allow_aggressive) {
        const bool budget_gov = Settings::values.vram_budget_governor.GetValue();
        const bool lowend_turbo = Settings::values.storm_lowend_turbo.GetValue();
        const size_t target_expected =
            (!is_s2 && budget_gov) ? (expected_memory * 85 / 100) : expected_memory;
        const size_t target_critical =
            (!is_s2 && budget_gov) ? (critical_memory * 90 / 100) : critical_memory;
        const u64 used_memory = EffectiveUsedMemory();
        high_priority_mode = force_flush || used_memory >= target_expected;
        aggressive_mode = force_flush || (allow_aggressive && (used_memory >= target_critical || lowend_turbo));
        if (force_flush) {
            ticks_to_destroy = 1ULL;
            num_iterations = 256;
        } else if (is_low_ram) {
            ticks_to_destroy = aggressive_mode ? 30ULL : (high_priority_mode ? 90ULL : 180ULL);
            num_iterations = aggressive_mode ? 48 : (high_priority_mode ? 24 : 16);
        } else {
            ticks_to_destroy = aggressive_mode ? 60ULL : (high_priority_mode ? 180ULL : 300ULL);
            num_iterations = aggressive_mode ? 30 : (high_priority_mode ? 15 : 10);
        }
    };
    const auto Cleanup = [this, &num_iterations, &high_priority_mode, &aggressive_mode,
                          &sync_downloads, vram_gc, is_s2, force_flush, is_low_ram,
                          &EffectiveUsedMemory](ImageId image_id) {
        if (num_iterations == 0) {
            return true;
        }
        --num_iterations;
        auto& image = slot_images[image_id];
        bool is_bound_rt = (image_id == rt_depth_image_id);
        if (!is_bound_rt) {
            for (const ImageId bound_rt : rt_image_id) {
                if (bound_rt == image_id) {
                    is_bound_rt = true;
                    break;
                }
            }
        }
        if (is_bound_rt) {
            lru_cache.Touch(image.lru_index, frame_tick);
            return false;
        }
        if (True(image.flags & ImageFlagBits::IsDecoding)) {
            lru_cache.Touch(image.lru_index, frame_tick);
            return false;
        }
        if (!force_flush) {
            const bool is_live_rt_or_gpu =
                True(image.flags & (ImageFlagBits::RenderTarget | ImageFlagBits::GpuModified));
            const u64 min_active_age =
                is_s2 ? (aggressive_mode ? (is_live_rt_or_gpu ? 60ULL : 32ULL) : 180ULL) : 32ULL;
            if (frame_tick < image.last_frame_tick + min_active_age) {
                lru_cache.Touch(image.lru_index, frame_tick);
                return false;
            }
            if (is_live_rt_or_gpu && image.guest_size_bytes > static_cast<u64>(16_MiB) &&
                frame_tick < image.last_frame_tick + 60ULL) {
                lru_cache.Touch(image.lru_index, frame_tick);
                return false;
            }
            // Generational VRAM Recycling: Active (0) -> Standby (1) -> Eviction Candidate (2)
            // Protect active recently-used 2D Color RTs / dynamic UI font atlases from premature GC eviction in D2R
            const bool is_color_2d = image.info.type == ImageType::e2D &&
                                     image.info.num_samples == 1 &&
                                     image.info.size.width <= 4096 &&
                                     image.info.size.height <= 4096 &&
                                     image.info.format < PixelFormat::MaxColorFormat;
            const bool protect_2d_rt_lru = Common::Compat::HasQuirk(
                Settings::GetCurrentProgramID(), Common::Compat::Quirk::Protect2DRenderTargetsFromLru);
            const u64 d2r_max_age = aggressive_mode ? 1800ULL : 3600ULL;
            if (protect_2d_rt_lru && is_color_2d &&
                image.guest_size_bytes <= static_cast<u64>(16_MiB) &&
                frame_tick < image.last_frame_tick + d2r_max_age &&
                True(image.flags & (ImageFlagBits::RenderTarget | ImageFlagBits::GpuModified | ImageFlagBits::CpuModified))) {
                lru_cache.Touch(image.lru_index, frame_tick);
                return false;
            }
            // Protect active recently-used 2D/3D RTs and CPU-uploaded dynamic UI/font atlases within protection window
            const u64 active_tick = (std::max)(image.last_frame_tick, image.modification_tick);
            const bool is_cpu_font_or_ui =
                True(image.flags & ImageFlagBits::CpuModified) &&
                False(image.flags & ImageFlagBits::GpuModified);
            const u64 effective_rt_window = is_low_ram ? 45ULL : RT_PROTECTION_WINDOW;
            const u64 protection_window =
                is_cpu_font_or_ui
                    ? (is_low_ram ? 300ULL
                                  : ((EffectiveUsedMemory() < critical_memory) ? 3600ULL : 600ULL))
                    : effective_rt_window;
            if ((image.info.type == ImageType::e2D || image.info.type == ImageType::e3D) &&
                (True(image.flags & ImageFlagBits::RenderTarget) ||
                 True(image.flags & ImageFlagBits::GpuModified) ||
                 True(image.flags & ImageFlagBits::CpuModified))) {
                if (frame_tick < active_tick + protection_window) {
                    lru_cache.Touch(image.lru_index, frame_tick);
                    return false;
                }
            }
            if (!aggressive_mode && image.generation < 2) {
                image.generation++;
                return false;
            }
        }
        const bool must_download = image.IsSafeDownload() && False(image.flags & ImageFlagBits::BadOverlap);
        if ((!aggressive_mode && True(image.flags & ImageFlagBits::CostlyLoad)) || (!high_priority_mode && must_download)) {
            lru_cache.Touch(image.lru_index, frame_tick);
            return false;
        }
        if (!must_download && True(image.flags & ImageFlagBits::GpuModified)) {
            if (!aggressive_mode) {
                lru_cache.Touch(image.lru_index, frame_tick);
                return false;
            }
        }
        if (must_download && !vram_gc) {
            lru_cache.Touch(image.lru_index, frame_tick);
            return false;
        }
        if (must_download) {
            const size_t max_sync_downloads = is_s2 ? (aggressive_mode ? 1 : 0) : 2;
            if (sync_downloads >= max_sync_downloads) {
                lru_cache.Touch(image.lru_index, frame_tick);
                return false;
            }
            ++sync_downloads;
            auto map = runtime.DownloadStagingBuffer(image.unswizzled_size_bytes);
            const auto copies = FixSmallVectorADL(FullDownloadCopies(image.info));
            image.DownloadMemory(map, copies);
            runtime.Finish();
            try {
                SwizzleImage(*gpu_memory, image.gpu_addr, image.info, copies, map.mapped_span, swizzle_data_buffer);
            } catch (const std::bad_alloc&) {
                // The image is gone already; SwizzleImage reserves its scratch before writing, so
                // the guest keeps its older bytes.
                NoteHostOutOfMemory("write back", image.gpu_addr, image.guest_size_bytes);
            }
        }
        if (True(image.flags & ImageFlagBits::Tracked)) {
            UntrackImage(image, image_id);
        }
        UnregisterImage(image_id);
        DeleteImage(image_id, image.scale_tick > frame_tick + 5);
        const u64 used_memory = EffectiveUsedMemory();
        if (aggressive_mode && used_memory < critical_memory) {
            num_iterations >>= 2;
            aggressive_mode = false;
        } else if (high_priority_mode && used_memory < expected_memory) {
            num_iterations >>= 1;
            high_priority_mode = false;
        }
        return false;
    };
    Configure(false);
    auto& fake_tracker = detail::GetFakeTracker(this);
    if (!fake_tracker.images.empty()) {
        boost::container::small_vector<ImageId, 32> stale_fake_ids;
        for (const auto& [idx, entry] : fake_tracker.images) {
            const ImageId id = entry.first;
            const auto& img = slot_images[id];
            if (True(img.flags & ImageFlagBits::IsDecoding) ||
                frame_tick < img.last_frame_tick + 2ULL) {
                continue;
            }
            bool is_bound_rt = (id == rt_depth_image_id);
            if (!is_bound_rt) {
                for (const ImageId rt_id : rt_image_id) {
                    if (rt_id == id) {
                        is_bound_rt = true;
                        break;
                    }
                }
            }
            if (!is_bound_rt) {
                stale_fake_ids.push_back(id);
                if (stale_fake_ids.size() >= 64) {
                    break;
                }
            }
        }
        for (const ImageId id : stale_fake_ids) {
            auto& img = slot_images[id];
            if (True(img.flags & ImageFlagBits::Tracked)) {
                UntrackImage(img, id);
            }
            UnregisterImage(id);
            DeleteImage(id, img.scale_tick > frame_tick + 5);
        }
    }
    bool pressure_triggered = false;
    if constexpr (requires { runtime.MemoryPressureEvents(); }) {
        const u32 pressure_events = runtime.MemoryPressureEvents();
        if (pressure_events != last_memory_pressure_events) {
            last_memory_pressure_events = pressure_events;
            pressure_triggered = true;
        }
    }
    if (is_s2 && !force_flush && !pressure_triggered && EffectiveUsedMemory() < expected_memory) {
#ifdef __ANDROID__
        constexpr u64 PERIODIC_SWEEP_THRESHOLD = 1536_MiB;
#else
        constexpr u64 PERIODIC_SWEEP_THRESHOLD = 4_GiB;
#endif
        if ((frame_tick % 60ULL) == 0 && frame_tick > 600ULL &&
            EffectiveUsedMemory() > PERIODIC_SWEEP_THRESHOLD) {
            size_t cold_budget = 8;
            const auto ColdSweep = [this, &cold_budget](ImageId image_id) {
                if (cold_budget == 0) {
                    return true;
                }
                --cold_budget;
                auto& img = slot_images[image_id];
                if (True(img.flags & (ImageFlagBits::IsDecoding | ImageFlagBits::RenderTarget |
                                      ImageFlagBits::GpuModified)) ||
                    frame_tick < img.last_frame_tick + 600ULL) {
                    return false;
                }
                bool is_bound_rt = (image_id == rt_depth_image_id);
                if (!is_bound_rt) {
                    for (const ImageId rt_id : rt_image_id) {
                        if (rt_id == image_id) {
                            is_bound_rt = true;
                            break;
                        }
                    }
                }
                if (is_bound_rt) {
                    return false;
                }
                if (True(img.flags & ImageFlagBits::Tracked)) {
                    UntrackImage(img, image_id);
                }
                UnregisterImage(image_id);
                DeleteImage(image_id, img.scale_tick > frame_tick + 5);
                return false;
            };
            lru_cache.ForEachItemBelow(frame_tick - 600ULL, ColdSweep);
        }
        return;
    }
    if (force_flush) {
        lru_cache.ForEachItemBelow(frame_tick, Cleanup);
    } else if (frame_tick > ticks_to_destroy) {
        lru_cache.ForEachItemBelow(frame_tick - ticks_to_destroy, Cleanup);
    }
    if (!force_flush && (pressure_triggered || EffectiveUsedMemory() >= critical_memory)) {
        Configure(true);
        if (frame_tick > ticks_to_destroy) {
            lru_cache.ForEachItemBelow(frame_tick - ticks_to_destroy, Cleanup);
        }
    }
}

template <class P>
void TextureCache<P>::HandleLiveResolutionChange() {
    const u32 new_up = Settings::values.resolution_info.up_scale;
    const u32 new_down = Settings::values.resolution_info.down_shift;
    if (new_up == last_res_up_scale && new_down == last_res_down_shift) {
        return;
    }
    LOG_INFO(HW_GPU, "Live resolution scale changed ({}/{} -> {}/{}); synchronizing texture cache",
             last_res_up_scale, 1U << last_res_down_shift, new_up, 1U << new_down);
    for (auto it = slot_images.begin(); it != slot_images.end(); ++it) {
        Image& image = *(*it).second;
        image.flags &= ~(ImageFlagBits::IsRescalable | ImageFlagBits::RescaleFailed);
        if (True(image.flags & ImageFlagBits::Rescaled)) {
            ScaleDown(image);
        }
    }
    runtime.Finish();
    for (auto it = slot_images.begin(); it != slot_images.end(); ++it) {
        Image& image = *(*it).second;
        if constexpr (requires { image.ReleaseScaledImage(); }) {
            if (image.HasScaled()) {
                const u64 scaled_bytes = GetScaledImageSizeBytes(image);
                total_used_memory -= (std::min)(total_used_memory, scaled_bytes);
                image_bytes -= (std::min)(image_bytes, scaled_bytes);
            }
            image.ReleaseScaledImage();
        }
    }
    if constexpr (requires { runtime.ClearResolveShadows(); }) {
        runtime.ClearResolveShadows();
    }
    for (const auto& [key, fb_id] : framebuffers) {
        sentenced_framebuffers.Push(std::move(slot_framebuffers[fb_id]));
        slot_framebuffers.erase(fb_id);
    }
    framebuffers.clear();
    last_framebuffer_id = {};
    last_framebuffer_serial = 0;
    render_targets = {};
    rt_active_mask = 0;
    rt_image_id = {};
    rt_depth_image_id = {};
    last_scene_depth_view_id = {};
    ++render_targets_serial;
    is_rescaling = false;
    for (size_t c : active_channel_ids) {
        auto& channel_info = channel_storage[c];
        if constexpr (ENABLE_VALIDATION) {
            std::ranges::fill(channel_info.graphics_image_view_ids, CORRUPT_ID);
            std::ranges::fill(channel_info.compute_image_view_ids, CORRUPT_ID);
        }
        channel_info.graphics_image_table.Invalidate();
        channel_info.compute_image_table.Invalidate();
    }
    if (maxwell3d) {
        maxwell3d->dirty.flags[Dirty::RenderTargets] = true;
        maxwell3d->dirty.flags[Dirty::RenderTargetControl] = true;
        maxwell3d->dirty.flags[Dirty::RescaleViewports] = true;
        maxwell3d->dirty.flags[Dirty::RescaleScissors] = true;
    }
    last_res_up_scale = new_up;
    last_res_down_shift = new_down;
}

template <class P>
void TextureCache<P>::TickFrame() {
    HandleLiveResolutionChange();
    // If we can obtain the memory info, use it instead of the estimate.
    if (runtime.CanReportMemoryUsage()) {
        total_used_memory = runtime.GetDeviceMemoryUsage();
    }
    u64 sparse_bytes = 0;
    if constexpr (requires { runtime.SparseCommittedMemoryBytes(); }) {
        sparse_bytes = runtime.SparseCommittedMemoryBytes();
    }
#ifdef __ANDROID__
    const u64 used_memory =
        (total_used_memory > expected_memory) ? total_used_memory : (image_bytes + sparse_bytes);
#else
    const u64 used_memory =
        runtime.CanReportMemoryUsage() ? total_used_memory : (total_used_memory + sparse_bytes);
#endif
    const bool use_lru = Settings::values.use_lru_cache.GetValue();
    const bool vram_gc = Settings::values.vram_garbage_collection.GetValue();
    const bool budget_gov = Settings::values.vram_budget_governor.GetValue();
    const bool is_low_ram = detail::IsLowRamTextureHost();
    const u64 gc_cadence = is_low_ram ? 15ULL : 60ULL;
    const auto& fake_tracker = detail::GetFakeTracker(this);
    if (use_lru) {
        if (used_memory > critical_memory) {
            RunGarbageCollector();
        } else if (!fake_tracker.images.empty() &&
                   (fake_tracker.images.size() > 32 || fake_tracker.total_bytes > 64_MiB ||
                    (frame_tick % 10 == 0))) {
            RunGarbageCollector();
        } else if ((budget_gov || vram_gc || is_low_ram) &&
                   used_memory > (is_low_ram ? (expected_memory * 3ULL / 4ULL) : expected_memory) &&
                   (frame_tick % gc_cadence == 0)) {
            RunGarbageCollector();
        }
    }
    sentenced_images.Tick();
    sentenced_framebuffers.Tick();
    sentenced_image_view.Tick();
    // On <= 4.5 GiB RAM, advance the 8-bucket destruction ring twice per frame (effective 3+ full
    // frames in flight before destruction) to halve stale sentenced texture residency.
    if constexpr (TICKS_TO_DESTROY >= 8) {
        if (is_low_ram) {
            sentenced_images.Tick();
            sentenced_framebuffers.Tick();
            sentenced_image_view.Tick();
        }
    }
    TickAsyncDecode();
    TickAsyncUnswizzle();
    TickAsyncSparseUpload();
    // Shrink oversized swizzle scratch buffers once idle (checking .capacity(), not .size()).
    const u64 scratch_trim_cadence = is_low_ram ? 30ULL : 120ULL;
    const size_t scratch_max_cap = is_low_ram ? 4_MiB : 32_MiB;
    if (async_decodes.empty() && sparse_upload_queue.empty() &&
        (frame_tick % scratch_trim_cadence == 0ULL)) {
        detail::ReleaseTextureScratchIfOversized(swizzle_data_buffer, scratch_max_cap);
        detail::ReleaseTextureScratchIfOversized(unswizzle_data_buffer, scratch_max_cap);
    }

    runtime.TickFrame();
    ++frame_tick;

    if constexpr (IMPLEMENTS_ASYNC_DOWNLOADS) {
        for (auto& buffer : async_buffers_death_ring) {
            runtime.FreeDeferredStagingBuffer(buffer);
        }
        async_buffers_death_ring.clear();
    }
}

template <class P>
void TextureCache<P>::ForceFlushMemory() {
    RunGarbageCollector(true);
    sentenced_images.ClearAll();
    sentenced_framebuffers.ClearAll();
    sentenced_image_view.ClearAll();
    if constexpr (requires { runtime.ClearResolveShadows(); }) {
        runtime.ClearResolveShadows();
    }
    if constexpr (IMPLEMENTS_ASYNC_DOWNLOADS) {
        for (auto& buffer : async_buffers_death_ring) {
            runtime.FreeDeferredStagingBuffer(buffer);
        }
        async_buffers_death_ring.clear();
    }
    detail::ReleaseTextureScratchIfOversized(swizzle_data_buffer, 0);
    detail::ReleaseTextureScratchIfOversized(unswizzle_data_buffer, 0);
}

template <class P>
const typename P::ImageView& TextureCache<P>::GetImageView(ImageViewId id) const noexcept {
    return slot_image_views[id];
}

template <class P>
typename P::ImageView& TextureCache<P>::GetImageView(ImageViewId id) noexcept {
    auto& view = slot_image_views[id];
    if constexpr (requires(typename P::Image& img) { view.SyncWithImage(img); }) {
        if (view.image_id && !view.IsBuffer() && slot_images.contains(view.image_id)) {
            view.SyncWithImage(slot_images[view.image_id]);
        }
    }
    return view;
}

template <class P>
typename P::ImageView& TextureCache<P>::GetImageView(u32 index) noexcept {
    // Not compute!
    const auto image_view_id = VisitImageView(index, false);
    return GetImageView(image_view_id);
}

template <class P>
void TextureCache<P>::MarkModification(ImageId id) noexcept {
    MarkModification(slot_images[id]);
}

template <class P>
bool TextureCache<P>::PublishComputeCollisionImage(u32 index) {
    const auto view_id = VisitImageView(index, true);
    if (!view_id || !slot_image_views[view_id].image_id) {
        return false;
    }
    const ImageId image_id = slot_image_views[view_id].image_id;
    Image& image = slot_images[image_id];
    const auto& info = image.info;
    // The title writes a CPU-readable 256x256 pitch-linear SNORM height map.
    if (info.type != ImageType::Linear || info.format != PixelFormat::R16G16B16A16_SNORM ||
        info.size.width != 256 || info.size.height != 256 || info.size.depth != 1 ||
        info.pitch != 2048 || info.resources.layers != 1 || info.resources.levels != 1 ||
        !image.IsSafeDownload() ||
        !gpu_memory->IsFullyMappedRange(image.gpu_addr, image.guest_size_bytes)) {
        return false;
    }
    // Downloaded with the next fence's flushes and written back once the GPU reaches that fence,
    // as a preemptively downloaded render target is, instead of waiting for the GPU here.
    uncommitted_downloads.emplace_back(PendingDownload{true, 0, image_id});
    return true;
}

template <class P>
void TextureCache<P>::MarkStorageWrite(ImageViewId id) noexcept {
    const ImageViewBase& view = slot_image_views[id];
    if (!view.image_id) {
        return;
    }
    ImageBase& image = slot_images[view.image_id];
    const u32 levels_before = image.storage_written_levels;
    MarkModification(image);
    NoteStorageWrite(image, levels_before, view.range);
}

template <class P>
bool TextureCache<P>::StorageViewHoldsShaderWrites(ImageViewId id) const noexcept {
    const ImageViewBase& view = slot_image_views[id];
    return !view.image_id || HoldsStorageWrites(slot_images[view.image_id], view.range);
}

template <class P>
void TextureCache<P>::FillImageViews(std::span<ImageViewInOut> views, bool compute, bool blacklist) {
    bool has_blacklisted = false;
    do {
        has_deleted_images = false;
        if (blacklist) {
            has_blacklisted = false;
        }
        for (ImageViewInOut& view : views) {
            view.id = VisitImageView(view.index, compute);
            if (blacklist) {
                if (view.blacklist && view.id != NULL_IMAGE_VIEW_ID) {
                    const ImageViewBase& image_view = slot_image_views[view.id];
                    if (image_view.image_id == NULL_IMAGE_ID) {
                        continue;
                    }
                    auto& image = slot_images[image_view.image_id];
                    has_blacklisted |= ScaleDown(image);
                    image.scale_rating = 0;
                    if (compute && False(image.flags & ImageFlagBits::ComputeStorageWritten)) {
                        image.flags |= ImageFlagBits::ComputeStorageWritten;
                        image.flags &= ~ImageFlagBits::IsRescalable;
                        for (const auto& alias : image.aliased_images) {
                            slot_images[alias.id].flags &= ~ImageFlagBits::IsRescalable;
                        }
                    }
                }
            }
        }
    } while (has_deleted_images || (blacklist && has_blacklisted));
}

template <class P>
void TextureCache<P>::CheckFeedbackLoop(std::span<const ImageViewInOut> views) {
    const bool barrier_feedback_loops = has_barrier_feedback_loops || Settings::values.barrier_feedback_loops.GetValue();
    if (!barrier_feedback_loops || rt_active_mask == 0 || views.empty()) {
        return;
    }

    const u32 depth_bit = 1u << NUM_RT;
    const bool depth_active = (rt_active_mask & depth_bit) != 0;
    const u32 color_mask = rt_active_mask & ((1u << NUM_RT) - 1);

    const bool requires_barrier = [&] {
        for (const auto& view : views) {
            if (!view.id) {
                continue;
            }

            for (u32 m = color_mask; m != 0; m &= m - 1) {
                const size_t i = static_cast<size_t>(std::countr_zero(m));
                if (render_targets.color_buffer_ids[i] &&
                    view.id == render_targets.color_buffer_ids[i]) {
                    return true;
                }
            }

            if (depth_active && render_targets.depth_buffer_id &&
                view.id == render_targets.depth_buffer_id) {
                return true;
            }

            const ImageId view_image_id = slot_image_views[view.id].image_id;
            for (u32 m = color_mask; m != 0; m &= m - 1) {
                const size_t i = static_cast<size_t>(std::countr_zero(m));
                if (rt_image_id[i] != ImageId{} && view_image_id == rt_image_id[i]) {
                    return true;
                }
            }

            if (depth_active && rt_depth_image_id != ImageId{} &&
                view_image_id == rt_depth_image_id) {
                return true;
            }
        }

        return false;
    }();

    if (requires_barrier) {
        runtime.BarrierFeedbackLoop();
    }
}

template <class P>
typename P::Sampler* TextureCache<P>::GetSampler(u32 index, bool compute) {
    return &slot_samplers[GetSamplerId(index, compute)];
}

template <class P>
SamplerId TextureCache<P>::GetSamplerId(u32 index, bool compute) {
    auto& table = compute ? channel_state->compute_sampler_table : channel_state->graphics_sampler_table;
    if (index > table.current_limit) {
        LOG_DEBUG(HW_GPU, "Invalid sampler index={}", index);
        return NULL_SAMPLER_ID;
    }
    auto& ids = compute ? channel_state->compute_sampler_ids : channel_state->graphics_sampler_ids;
    if (const auto* descriptor = table.ReadChanged(*gpu_memory, index); descriptor != nullptr) [[unlikely]] {
        auto const id = FindSampler(*descriptor, compute);
        if (index >= ids.size()) {
            ids.resize(static_cast<size_t>(table.current_limit) + 1, NULL_SAMPLER_ID);
        }
        ids[index] = id;
        return id;
    }
    return ids[index];
}

template <class P>
const typename P::Sampler& TextureCache<P>::GetSampler(SamplerId id) const noexcept {
    return slot_samplers[id];
}

template <class P>
typename P::Sampler& TextureCache<P>::GetSampler(SamplerId id) noexcept {
    return slot_samplers[id];
}

template <class P>
void TextureCache<P>::SynchronizeDescriptors(bool compute) {
    if (compute) {
        const bool linked_tsc = kepler_compute->launch_description.linked_tsc;
        const u32 tic_limit = kepler_compute->regs.tic.limit;
        const u32 tsc_limit = linked_tsc ? tic_limit : kepler_compute->regs.tsc.limit;
        bool bindings_changed = false;
        if (channel_state->compute_sampler_table.Synchronize(kepler_compute->regs.tsc.Address(), tsc_limit))
            bindings_changed = true;
        if (channel_state->compute_image_table.Synchronize(kepler_compute->regs.tic.Address(), tic_limit))
            bindings_changed = true;
        if (channel_state->compute_image_table.ClearRejectedIfTlbChanged(gpu_memory->TlbGeneration()))
            bindings_changed = true;
        if (bindings_changed) {
            ++texture_bindings_serial;
        }
    } else {
        const bool linked_tsc = maxwell3d->regs.sampler_binding == Tegra::Engines::Maxwell3D::Regs::SamplerBinding::ViaHeaderBinding;
        const u32 tic_limit = maxwell3d->regs.tex_header.limit;
        const u32 tsc_limit = linked_tsc ? tic_limit : maxwell3d->regs.tex_sampler.limit;
        bool bindings_changed = false;
        if (channel_state->graphics_sampler_table.Synchronize(maxwell3d->regs.tex_sampler.Address(), tsc_limit))
            bindings_changed = true;
        if (channel_state->graphics_image_table.Synchronize(maxwell3d->regs.tex_header.Address(), tic_limit))
            bindings_changed = true;
        if (channel_state->graphics_image_table.ClearRejectedIfTlbChanged(gpu_memory->TlbGeneration()))
            bindings_changed = true;
        if (bindings_changed) {
            ++texture_bindings_serial;
        }
    }
}

template <class P>
bool TextureCache<P>::RescaleRenderTargets() {
    auto& flags = maxwell3d->dirty.flags;
    u32 scale_rating = 0;
    bool rescaled = false;
    std::array<ImageId, NUM_RT> tmp_color_images{};
    ImageId tmp_depth_image{};
    const auto& clip = maxwell3d->regs.surface_clip;
    const bool clip_moved = UsePaddedTargetWidths() &&
                            render_target_clip.Update(clip.x.Value() + clip.width.Value());
    do {
        flags[Dirty::RenderTargets] = false;

        has_deleted_images = false;
        // Render target control is used on all render targets, so force look ups when this one is
        // up
        const bool force = flags[Dirty::RenderTargetControl];
        flags[Dirty::RenderTargetControl] = false;

        scale_rating = 0;
        bool any_rescaled = false;
        bool can_rescale = true;
        const auto check_rescale = [&](ImageViewId view_id, ImageId& id_save) {
            if (view_id != NULL_IMAGE_VIEW_ID && view_id != ImageViewId{} && slot_image_views.contains(view_id)) {
                const auto& view = slot_image_views[view_id];
                const auto image_id = view.image_id;
                id_save = image_id;
                if (image_id != CORRUPT_ID && slot_images.contains(image_id)) {
                    auto& image = slot_images[image_id];
                    can_rescale &= ImageCanRescale(image);
                    any_rescaled |= True(image.flags & ImageFlagBits::Rescaled) ||
                                    GetFormatType(image.info.format) != SurfaceType::ColorTexture;
                    scale_rating = std::max<u32>(scale_rating, image.scale_tick <= frame_tick
                                                                   ? image.scale_rating + 1U
                                                                   : image.scale_rating);
                } else {
                    id_save = CORRUPT_ID;
                }
            } else {
                id_save = CORRUPT_ID;
            }
        };
        for (size_t index = 0; index < NUM_RT; ++index) {
            ImageViewId& color_buffer_id = render_targets.color_buffer_ids[index];
            if (flags[Dirty::ColorBuffer0 + index] || force || clip_moved) {
                flags[Dirty::ColorBuffer0 + index] = false;
                BindRenderTarget(&color_buffer_id, FindColorBuffer(index));
            }
            check_rescale(color_buffer_id, tmp_color_images[index]);
        }
        // The surface clip, which a padded target's size depends on, has no flag of its own.
        if (flags[Dirty::ZetaBuffer] || force || clip_moved) {
            flags[Dirty::ZetaBuffer] = false;
            BindRenderTarget(&render_targets.depth_buffer_id, FindDepthBuffer());
        }
        check_rescale(render_targets.depth_buffer_id, tmp_depth_image);

        if (can_rescale) {
            rescaled = any_rescaled || scale_rating >= 2;
            bool all_scaled = true;
            const auto scale_up = [this, &all_scaled](ImageId image_id) {
                if (image_id != CORRUPT_ID && slot_images.contains(image_id)) {
                    Image& image = slot_images[image_id];
                    if (True(image.flags & ImageFlagBits::RescaleFailed)) {
                        all_scaled = false;
                        return;
                    }
                    if (False(image.flags & ImageFlagBits::Rescaled)) {
                        ScaleUp(image);
                    }
                    if (False(image.flags & ImageFlagBits::Rescaled)) {
                        image.flags |= ImageFlagBits::RescaleFailed;
                        all_scaled = false;
                    }
                }
            };
            if (rescaled) {
                for (size_t index = 0; index < NUM_RT; ++index) {
                    scale_up(tmp_color_images[index]);
                }
                scale_up(tmp_depth_image);
                if (!all_scaled) {
                    const auto rollback = [this](ImageId image_id) {
                        if (image_id != CORRUPT_ID && slot_images.contains(image_id)) {
                            ScaleDown(slot_images[image_id]);
                        }
                    };
                    for (size_t index = 0; index < NUM_RT; ++index) {
                        rollback(tmp_color_images[index]);
                    }
                    rollback(tmp_depth_image);
                    rescaled = false;
                } else {
                    scale_rating = 2;
                }
            }
        } else {
            rescaled = false;
            const auto scale_down = [this](ImageId image_id) {
                if (image_id != CORRUPT_ID && slot_images.contains(image_id)) {
                    Image& image = slot_images[image_id];
                    ScaleDown(image);
                }
            };
            for (size_t index = 0; index < NUM_RT; ++index) {
                scale_down(tmp_color_images[index]);
            }
            scale_down(tmp_depth_image);
            scale_rating = 1;
        }
    } while (has_deleted_images);
    const auto set_rating = [this, scale_rating](ImageId image_id) {
        if (image_id != CORRUPT_ID && slot_images.contains(image_id)) {
            Image& image = slot_images[image_id];
            image.scale_rating = scale_rating;
            if (image.scale_tick <= frame_tick) {
                image.scale_tick = frame_tick + 1;
            }
        }
    };
    for (size_t index = 0; index < NUM_RT; ++index) {
        set_rating(tmp_color_images[index]);
    }
    set_rating(tmp_depth_image);

    return rescaled;
}

template <class P>
void TextureCache<P>::UpdateRenderTargets(bool is_clear, u32 clear_layers) {
    using namespace VideoCommon::Dirty;
    clear_layer_count = clear_layers;
    auto& flags = maxwell3d->dirty.flags;
    const auto is_depth_stencil_writable = [&]() -> bool {
        const auto& regs = maxwell3d->regs;
        if (regs.depth_write_enabled != 0) {
            return true;
        }
        if (regs.stencil_enable == 0) {
            return false;
        }
        return regs.stencil_front_mask != 0 ||
               (regs.stencil_two_side_enable != 0 && regs.stencil_back_mask != 0);
    };
    const bool is_nx2 = VideoCore::Nx2IsActive();
    const auto& clear_surface = maxwell3d->regs.clear_surface;
    const bool clear_rgb = clear_surface.R && clear_surface.G && clear_surface.B;
    const u32 clear_rt_index = clear_surface.RT;
    const auto zeta_fmt = maxwell3d->regs.zeta.format;
    const bool zeta_has_stencil =
        zeta_fmt != Tegra::DepthFormat::Z32_FLOAT && zeta_fmt != Tegra::DepthFormat::Z16_UNORM &&
        zeta_fmt != Tegra::DepthFormat::X8Z24_UNORM;
    const bool clear_full_depth =
        clear_surface.Z && (!zeta_has_stencil || clear_surface.S);
    const auto color_invalidated = [&](size_t index, ImageViewId id) {
        if (!is_clear) {
            return false;
        }
        if (!is_nx2) {
            return IsFullClear(id, static_cast<u32>(index));
        }
        if (!id || !clear_rgb || index != clear_rt_index) {
            return false;
        }
        const auto raw_fmt = maxwell3d->regs.rt[index].format;
        if (raw_fmt == Tegra::RenderTargetFormat::NONE) {
            return false;
        }
        const auto rt_fmt = VideoCore::Surface::PixelFormatFromRenderTargetFormat(raw_fmt);
        const bool has_alpha = VideoCore::Surface::HasAlpha(rt_fmt);
        const bool inv = (!has_alpha || clear_surface.A) && IsFullClear(id, static_cast<u32>(index));
        if (inv) {
            Tegra::Texture::Nx2Compression::GlobalTracker().RecordColorClear(
                slot_image_views[id].gpu_addr, maxwell3d->regs.clear_color, frame_tick);
        }
        return inv;
    };
    const auto depth_invalidated = [&](ImageViewId id) {
        if (!is_clear) {
            return false;
        }
        if (!is_nx2) {
            return IsFullClear(id, ClearDepthSlot);
        }
        const bool inv = clear_full_depth && IsFullClear(id, ClearDepthSlot);
        if (inv && id) {
            Tegra::Texture::Nx2Compression::GlobalTracker().RecordDepthStencilClear(
                slot_image_views[id].gpu_addr, clear_surface.Z != 0, maxwell3d->regs.clear_depth,
                clear_surface.S != 0, static_cast<u32>(maxwell3d->regs.clear_stencil), frame_tick);
        }
        return inv;
    };
    if (!flags[Dirty::RenderTargets]) {
        for (u32 m = rt_active_mask & ((1u << NUM_RT) - 1); m != 0; m &= m - 1) {
            const size_t index = static_cast<size_t>(std::countr_zero(m));
            ImageViewId& color_buffer_id = render_targets.color_buffer_ids[index];
            PrepareImageView(color_buffer_id, true, color_invalidated(index, color_buffer_id));
        }
        if ((rt_active_mask & (1u << NUM_RT)) != 0) {
            const ImageViewId depth_buffer_id = render_targets.depth_buffer_id;
            PrepareImageView(depth_buffer_id, true, depth_invalidated(depth_buffer_id));
        }
        return;
    }

    const VideoCommon::RenderTargets previous_render_targets = render_targets;
    const bool rescaled = RescaleRenderTargets();
    if (is_rescaling != rescaled) {
        flags[Dirty::RescaleViewports] = true;
        flags[Dirty::RescaleScissors] = true;
        is_rescaling = rescaled;
    }

    for (size_t index = 0; index < NUM_RT; ++index) {
        ImageViewId& color_buffer_id = render_targets.color_buffer_ids[index];
        PrepareImageView(color_buffer_id, true, color_invalidated(index, color_buffer_id));
    }
    const ImageViewId depth_buffer_id = render_targets.depth_buffer_id;

    PrepareImageView(depth_buffer_id, true, depth_invalidated(depth_buffer_id));

    rt_active_mask = 0;
    rt_image_id = {};
    for (size_t i = 0; i < rt_image_id.size(); ++i) {
        if (ImageViewId const view = render_targets.color_buffer_ids[i]; view) {
            rt_active_mask |= 1u << i;
            rt_image_id[i] = slot_image_views[view].image_id;
        }
    }
    if (depth_buffer_id) {
        rt_active_mask |= (1u << NUM_RT);
        rt_depth_image_id = slot_image_views[depth_buffer_id].image_id;
        const bool need_scene_depth =
            Settings::values.depth_3d_mode.GetValue() != Settings::Depth3DMode::Off ||
            Settings::values.use_depth_motion_vectors.GetValue();
        if (!is_clear && need_scene_depth) {
            const ImageViewId color0_id = render_targets.color_buffer_ids[0];
            if (color0_id) {
                const auto& dview = slot_image_views[depth_buffer_id];
                const auto& cview = slot_image_views[color0_id];
                const auto& dimg = slot_images[dview.image_id];
                if (dimg.info.num_samples == 1 && dimg.info.type == ImageType::e2D &&
                    (dview.type == ImageViewType::e2D || dview.type == ImageViewType::e2DArray) &&
                    dview.size.width >= 480 && dview.size.height >= 270 &&
                    dview.size.width > dview.size.height &&
                    dview.size.width == cview.size.width && dview.size.height == cview.size.height) {
                    last_scene_depth_view_id = depth_buffer_id;
                }
            }
        }
    } else {
        rt_depth_image_id = ImageId{};
    }

    for (size_t index = 0; index < NUM_RT; ++index) {
        render_targets.draw_buffers[index] = static_cast<u8>(maxwell3d->regs.rt_control.Map(index));
    }
    u32 up_scale = 1;
    u32 down_shift = 0;
    if (is_rescaling) {
        up_scale = Settings::values.resolution_info.up_scale;
        down_shift = Settings::values.resolution_info.down_shift;
    }
    render_targets.size = Extent2D{
        (maxwell3d->regs.surface_clip.width * up_scale) >> down_shift,
        (maxwell3d->regs.surface_clip.height * up_scale) >> down_shift,
    };
    render_targets.is_rescaled = is_rescaling;

    if (render_targets != previous_render_targets) {
        ++render_targets_serial;
    }

    if (render_targets.depth_buffer_id != previous_render_targets.depth_buffer_id) {
        flags[Dirty::DepthBiasGlobal] = true;
    }
}

template <class P>
bool TextureCache<P>::ColorTargetWrittenBeforeThisFrame(u32 rt_index) const noexcept {
    if (rt_index >= NUM_RT) {
        return false;
    }
    const ImageViewId view_id = render_targets.color_buffer_ids[rt_index];
    if (!view_id) {
        return false;
    }
    const ImageId image_id = slot_image_views[view_id].image_id;
    if (!image_id) {
        return false;
    }
    const u64 first_written = slot_images[image_id].first_written_frame;
    return first_written != 0 && first_written < frame_tick;
}

template <class P>
typename P::Framebuffer* TextureCache<P>::GetFramebuffer() {
    if (last_framebuffer_id && last_framebuffer_serial == render_targets_serial) {
        return &slot_framebuffers[last_framebuffer_id];
    }
    const FramebufferId framebuffer_id = GetFramebufferId(render_targets);
    last_framebuffer_id = framebuffer_id;
    last_framebuffer_serial = render_targets_serial;
    return &slot_framebuffers[framebuffer_id];
}

template <class P>
ImageViewId TextureCache<P>::VisitImageView(u32 index, bool compute) {
    auto& table = compute ? channel_state->compute_image_table : channel_state->graphics_image_table;
    index = Tegra::Texture::TextureHeaderIndex(index, table.current_limit,
                                               gpu_memory->UsesNativeTiling());
    if (index > table.current_limit) {
        LOG_DEBUG(HW_GPU, "Invalid image view index={}", index);
        return NULL_IMAGE_VIEW_ID;
    }
    auto& ids = compute ? channel_state->compute_image_view_ids : channel_state->graphics_image_view_ids;
    // Is new (on the tegra engine side)?
    if (const auto* descriptor = table.ReadChanged(*gpu_memory, index); descriptor != nullptr) [[unlikely]] {
        if (index >= ids.size()) {
            ids.resize(static_cast<size_t>(table.current_limit) + 1, NULL_IMAGE_VIEW_ID);
        }
        const auto register_entry = [&](const auto& entry) -> ImageViewId {
            const auto [pair, is_new_tc] = channel_state->image_views.try_emplace(entry);
            if (is_new_tc) {
                pair->second = CreateImageView(entry);
            }
            PrepareImageView(pair->second, false, false);
            ids[index] = pair->second;
            return pair->second;
        };
        if (IsValidEntry(*gpu_memory, *descriptor)) {
            return register_entry(*descriptor);
        }
        if (gpu_memory->UsesNativeTiling() && index > 0 && (index % 32) == 0) {
            const u32 alt_index = index / 32;
            typename decltype(table.descriptors)::value_type alt_entry{};
            gpu_memory->ReadBlockUnsafe(
                table.current_gpu_addr + static_cast<GPUVAddr>(alt_index) * sizeof(alt_entry),
                std::addressof(alt_entry), sizeof(alt_entry));
            if (IsValidEntry(*gpu_memory, alt_entry)) {
                return register_entry(alt_entry);
            }
        }
        if (descriptor->Address() != 0) {
            table.MarkRejected(index, gpu_memory->TlbGeneration());
            static std::atomic<u32> reject_visit_diag{0};
            if (reject_visit_diag.fetch_add(1, std::memory_order_relaxed) < 32) {
                Common::Log::WriteGameDiag(
                    "TEX.REJECT",
                    fmt::format("stage=visit idx={} addr={:#x} raw_fmt={} type={} {}x{}x{} sparse={} hint={}",
                                index, descriptor->Address(), static_cast<u32>(descriptor->format.Value()),
                                static_cast<u32>(descriptor->texture_type.Value()), descriptor->Width(),
                                descriptor->Height(), descriptor->Depth(), descriptor->is_sparse.Value(),
                                descriptor->load_store_hint.Value()));
            }
        }
        ids[index] = NULL_IMAGE_VIEW_ID;
        return NULL_IMAGE_VIEW_ID;
    }
    if (index >= ids.size()) {
        return NULL_IMAGE_VIEW_ID;
    }
    const ImageViewId id = ids[index];
    if (id != NULL_IMAGE_VIEW_ID)
        PrepareImageView(id, false, false);
    return id;
}

template <class P>
FramebufferId TextureCache<P>::GetFramebufferId(const RenderTargets& key) {
    const auto [pair, is_new] = framebuffers.try_emplace(key);
    FramebufferId& framebuffer_id = pair->second;
    if (!is_new) {
        return framebuffer_id;
    }
    std::array<ImageView*, NUM_RT> color_buffers;
    std::ranges::transform(key.color_buffer_ids, color_buffers.begin(), [this](ImageViewId id) {
        return id ? &slot_image_views[id] : nullptr;
    });
    ImageView* const depth_buffer = key.depth_buffer_id ? &slot_image_views[key.depth_buffer_id] : nullptr;
    framebuffer_id = slot_framebuffers.insert(runtime, color_buffers, depth_buffer, key);
    return framebuffer_id;
}

template <class P>
void TextureCache<P>::WriteMemory(DAddr cpu_addr, size_t size) {
    ForEachImageInRegion(cpu_addr, size, [this](ImageId image_id, Image& image) {
        if (True(image.flags & ImageFlagBits::UnwrittenSparse)) {
            static std::atomic<u32> sparse_cpu_promote_diag{0};
            if (sparse_cpu_promote_diag.fetch_add(1, std::memory_order_relaxed) < 32) {
                Common::Log::WriteGameDiag(
                    "TEX.SPARSE",
                    fmt::format("op=promote_cpu_write addr={:#x} size={:#x} mode={}",
                                image.gpu_addr, image.guest_size_bytes,
                                static_cast<u32>(
                                    Settings::values.nx2_sparse_texture_mode.GetValue())));
            }
            Tegra::Nx2SparseMarkWritten(image.gpu_addr, image.guest_size_bytes);
            image.flags &= ~ImageFlagBits::UnwrittenSparse;
            image.flags |= ImageFlagBits::CpuModified | ImageFlagBits::Remapped;
            if (True(image.flags & ImageFlagBits::Tracked)) {
                UntrackImage(image, image_id);
            }
            return;
        }
        if (True(image.flags & ImageFlagBits::CpuModified)) {
            return;
        }
        image.flags |= ImageFlagBits::CpuModified;
        if (True(image.flags & ImageFlagBits::Tracked)) {
            UntrackImage(image, image_id);
        }
    });
}

template <class P>
void TextureCache<P>::DownloadMemory(DAddr cpu_addr, size_t size) {
    boost::container::small_vector<ImageId, 16> images;
    ForEachImageInRegion(cpu_addr, size, [&images](ImageId image_id, ImageBase& image) {
        if (!image.IsSafeDownload()) {
            return;
        }
        image.flags &= ~ImageFlagBits::GpuModified;
        images.push_back(image_id);
    });
    if (images.empty()) {
        return;
    }
    std::ranges::sort(images, [this](ImageId lhs, ImageId rhs) {
        return slot_images[lhs].modification_tick < slot_images[rhs].modification_tick;
    });
    struct PendingDownload {
        ImageId image_id;
        decltype(runtime.DownloadStagingBuffer(0)) map;
        decltype(FixSmallVectorADL(FullDownloadCopies(std::declval<ImageInfo>()))) copies;
    };
    constexpr size_t MAX_DOWNLOAD_BATCH_BYTES = 64_MiB;
    boost::container::small_vector<PendingDownload, 16> downloads;
    size_t batch_bytes = 0;
    const auto finish_batch = [&] {
        runtime.Finish();
        for (auto& download : downloads) {
            const Image& image = slot_images[download.image_id];
            SwizzleImage(*gpu_memory, image.gpu_addr, image.info, download.copies,
                         download.map.mapped_span, swizzle_data_buffer);
            if (gpu_memory->UsesNativeTiling()) {
                Tegra::Texture::Nx2Compression::GlobalTracker().MarkGuestDecompressed(image.gpu_addr);
            }
        }
        downloads.clear();
        batch_bytes = 0;
    };
    for (const ImageId image_id : images) {
        Image& image = slot_images[image_id];
        auto map = runtime.DownloadStagingBuffer(image.unswizzled_size_bytes);
        auto copies = FixSmallVectorADL(FullDownloadCopies(image.info));
        image.DownloadMemory(map, copies);
        downloads.push_back({image_id, std::move(map), std::move(copies)});
        batch_bytes += image.unswizzled_size_bytes;
        if (batch_bytes >= MAX_DOWNLOAD_BATCH_BYTES) {
            finish_batch();
        }
    }
    if (!downloads.empty()) {
        finish_batch();
    }
}

template <class P>
void TextureCache<P>::SnapshotGpuSurfaces(std::vector<std::pair<DAddr, std::size_t>>& out_ranges) {
    Tegra::MemoryManager* mem = gpu_memory;
    if (!mem && !active_channel_ids.empty()) {
        mem = &channel_storage[active_channel_ids.front()].gpu_memory;
    }
    if (!mem) {
        return;
    }

    std::vector<ImageId> to_download;
    std::vector<std::pair<DAddr, std::size_t>> raw_ranges;

    for (auto [image_id, image] : slot_images) {
        if (!image_id || image_id == NULL_IMAGE_ID || image_id == CORRUPT_ID) {
            continue;
        }
        if (False(image->flags & ImageFlagBits::Registered) ||
            True(image->flags & ImageFlagBits::Sparse) ||
            image->guest_size_bytes == 0 || image->cpu_addr == 0) {
            continue;
        }
        if (image->IsSafeDownload()) {
            to_download.push_back(image_id);
        }
        const bool is_persistent_rt =
            True(image->flags & (ImageFlagBits::GpuModified | ImageFlagBits::EverGpuModified)) &&
            image->info.num_samples == 1 &&
            GetFormatType(image->info.format) == SurfaceType::ColorTexture;
        const bool is_dynamic_color =
            !IsPixelFormatBCn(image->info.format) &&
            !IsPixelFormatASTC(image->info.format) &&
            image->info.num_samples == 1 &&
            GetFormatType(image->info.format) == SurfaceType::ColorTexture &&
            image->guest_size_bytes <= 16_MiB;
        if (is_persistent_rt || is_dynamic_color) {
            raw_ranges.emplace_back(image->cpu_addr, image->guest_size_bytes);
        }
    }

    std::ranges::sort(to_download, [this](ImageId lhs, ImageId rhs) {
        return slot_images[lhs].modification_tick < slot_images[rhs].modification_tick;
    });

    for (const ImageId image_id : to_download) {
        Image& image = slot_images[image_id];
        // Keep GpuModified & EverGpuModified set so consecutive Quick Saves continue capturing it
        auto map = runtime.DownloadStagingBuffer(image.unswizzled_size_bytes);
        const auto copies = FixSmallVectorADL(FullDownloadCopies(image.info));
        image.DownloadMemory(map, copies);
        runtime.Finish();
        SwizzleImage(*mem, image.gpu_addr, image.info, copies, map.mapped_span,
                     swizzle_data_buffer);
    }

    if (raw_ranges.empty()) {
        return;
    }
    std::ranges::sort(raw_ranges, [](const auto& a, const auto& b) {
        return a.first < b.first;
    });
    for (const auto& [addr, sz] : raw_ranges) {
        if (!out_ranges.empty() && addr <= out_ranges.back().first + out_ranges.back().second) {
            const DAddr new_end = (std::max)(out_ranges.back().first + out_ranges.back().second, addr + sz);
            out_ranges.back().second = static_cast<std::size_t>(new_end - out_ranges.back().first);
        } else {
            out_ranges.emplace_back(addr, sz);
        }
    }
}

template <class P>
void TextureCache<P>::InvalidateForLoadState(std::span<const std::pair<DAddr, std::size_t>> sequences) {
    static constexpr DAddr kMaxTrackableDAddr = 1ULL << 36;
    for (const auto& [cpu_addr, size] : sequences) {
        if (cpu_addr == 0 || size == 0 || cpu_addr >= kMaxTrackableDAddr) {
            continue;
        }
        const std::size_t safe_size = static_cast<std::size_t>(std::min<u64>(size, kMaxTrackableDAddr - cpu_addr));
        ForEachImageInRegion(cpu_addr, safe_size, [this](ImageId image_id, Image& image) {
            image.flags &= ~ImageFlagBits::GpuModified;
            image.flags |= ImageFlagBits::CpuModified;
            if (True(image.flags & ImageFlagBits::Tracked)) {
                UntrackImage(image, image_id);
            }
        });
    }
    for (auto [image_id, image] : slot_images) {
        if (!image_id || image_id == NULL_IMAGE_ID || image_id == CORRUPT_ID) {
            continue;
        }
        if (False(image->flags & ImageFlagBits::Registered) ||
            True(image->flags & ImageFlagBits::Sparse) ||
            image->guest_size_bytes == 0 || image->cpu_addr == 0) {
            continue;
        }
        bool overlaps_restored = false;
        for (const auto& [addr, sz] : sequences) {
            if (image->Overlaps(addr, sz)) {
                overlaps_restored = true;
                break;
            }
        }
        if (overlaps_restored) {
            image->flags &= ~ImageFlagBits::GpuModified;
            image->flags |= ImageFlagBits::CpuModified;
            if (True(image->flags & ImageFlagBits::Tracked)) {
                UntrackImage(*image, image_id);
            }
        }
    }
    for (auto& ch : channel_storage) {
        ch.graphics_image_table.Invalidate();
        ch.graphics_sampler_table.Invalidate();
        ch.compute_image_table.Invalidate();
        ch.compute_sampler_table.Invalidate();
        ch.maxwell3d.dirty.flags.set();
    }
    ++texture_bindings_serial;
    ++render_targets_serial;
}

template <class P>
std::optional<VideoCore::RasterizerDownloadArea> TextureCache<P>::GetFlushArea(DAddr cpu_addr,
                                                                               u64 size) {
    std::optional<VideoCore::RasterizerDownloadArea> area{};
    ForEachImageInRegion(cpu_addr, size, [&](ImageId, ImageBase& image) {
        if (False(image.flags & ImageFlagBits::GpuModified)) {
            return;
        }
        if (!area) {
            area.emplace();
            area->start_address = cpu_addr;
            area->end_address = cpu_addr + size;
            area->preemtive = true;
        }
        area->start_address = (std::min)(area->start_address, image.cpu_addr);
        area->end_address = (std::max)(area->end_address, image.cpu_addr_end);
        for (auto image_view_id : image.image_view_ids) {
            auto& image_view = slot_image_views[image_view_id];
            image_view.flags |= ImageViewFlagBits::PreemtiveDownload;
        }
        area->preemtive &= image.info.forced_flushed;
        image.info.forced_flushed = true;
    });
    return area;
}

template <class P>
void TextureCache<P>::UnmapMemory(DAddr cpu_addr, size_t size) {
    boost::container::small_vector<ImageId, 16> deleted_images;
    ForEachImageInRegion(cpu_addr, size, [&](ImageId id, Image&) { deleted_images.push_back(id); });
    for (const ImageId id : deleted_images) {
        Image& image = slot_images[id];
        if (True(image.flags & ImageFlagBits::Tracked)) {
            UntrackImage(image, id);
        }
        UnregisterImage(id);
        DeleteImage(id);
    }
}

template <class P>
void TextureCache<P>::UnmapGPUMemory(size_t as_id, GPUVAddr gpu_addr, size_t size) {
    boost::container::small_vector<ImageId, 16> deleted_images;
    ForEachImageInRegionGPU(as_id, gpu_addr, size,
                            [&](ImageId id, Image&) { deleted_images.push_back(id); });
    for (const ImageId id : deleted_images) {
        Image& image = slot_images[id];
        if (False(image.flags & ImageFlagBits::CpuModified)) {
            image.flags |= ImageFlagBits::CpuModified;
            if (True(image.flags & ImageFlagBits::Tracked)) {
                UntrackImage(image, id);
            }
        }
        if (True(image.flags & ImageFlagBits::Remapped)) {
            continue;
        }
        image.flags |= ImageFlagBits::Remapped;
    }
}

template <class P>
bool TextureCache<P>::BlitImage(const Tegra::Engines::Fermi2D::Surface& dst,
                                const Tegra::Engines::Fermi2D::Surface& src,
                                const Tegra::Engines::Fermi2D::Config& copy) {
    const auto result = GetBlitImages(dst, src, copy);
    if (!result) {
        return false;
    }
    const BlitImages images = *result;
    const ImageId dst_id = images.dst_id;
    const ImageId src_id = images.src_id;

    PrepareImage(src_id, false, false);
    PrepareImage(dst_id, true, false);

    Image& dst_image = slot_images[dst_id];
    Image& src_image = slot_images[src_id];
    bool is_src_rescaled = True(src_image.flags & ImageFlagBits::Rescaled);
    bool is_dst_rescaled = True(dst_image.flags & ImageFlagBits::Rescaled);

    const bool is_resolve = src_image.info.num_samples != 1 && dst_image.info.num_samples == 1;
    if (is_src_rescaled != is_dst_rescaled) {
        if (ImageCanRescale(src_image)) {
            ScaleUp(src_image);
            is_src_rescaled = True(src_image.flags & ImageFlagBits::Rescaled);
            if (is_resolve) {
                dst_image.info.rescaleable = true;
                for (const auto& alias : dst_image.aliased_images) {
                    Image& other_image = slot_images[alias.id];
                    other_image.info.rescaleable = true;
                }
            }
        }
        if (ImageCanRescale(dst_image)) {
            ScaleUp(dst_image);
            is_dst_rescaled = True(dst_image.flags & ImageFlagBits::Rescaled);
        }
    }
    if (is_resolve && (is_src_rescaled != is_dst_rescaled)) {
        // A resolve requires both images to be the same dimensions. Resize down if needed.
        ScaleDown(src_image);
        ScaleDown(dst_image);
        is_src_rescaled = True(src_image.flags & ImageFlagBits::Rescaled);
        is_dst_rescaled = True(dst_image.flags & ImageFlagBits::Rescaled);
    }
    const auto& resolution = Settings::values.resolution_info;
    const auto scale_region = [&](Region2D& region) {
        region.start.x = resolution.ScaleUp(region.start.x);
        region.start.y = resolution.ScaleUp(region.start.y);
        region.end.x = resolution.ScaleUp(region.end.x);
        region.end.y = resolution.ScaleUp(region.end.y);
    };

    // Multi-slice & array layer support for Fermi2D Blit without double-indexing offset addresses
    const std::optional src_base = src_image.TryFindBase(src.Address());
    const std::optional dst_base = dst_image.TryFindBase(dst.Address());
    if (!src_base || !dst_base) {
        return false;
    }
    SubresourceBase actual_src_base = *src_base;
    if (actual_src_base.layer == 0 && src.layer > 0) {
        actual_src_base.layer = static_cast<s32>(src.layer);
    }
    const s32 src_max_slices = src_image.info.type == ImageType::e3D
                                   ? static_cast<s32>(src_image.info.size.depth)
                                   : src_image.info.resources.layers;
    if (actual_src_base.layer >= src_max_slices) {
        return false;
    }
    const SubresourceRange src_range{.base = actual_src_base, .extent = {1, 1}};
    const ImageViewInfo src_view_info(ImageViewType::e2D, images.src_format, src_range);
    const auto [src_framebuffer_id, src_view_id] = RenderTargetFromImage(src_id, src_view_info);
    const auto [src_samples_x, src_samples_y] = SamplesLog2(src_image.info.num_samples);
    Region2D src_region{
        Offset2D{.x = copy.src_x0 >> src_samples_x, .y = copy.src_y0 >> src_samples_y},
        Offset2D{.x = copy.src_x1 >> src_samples_x, .y = copy.src_y1 >> src_samples_y},
    };
    if (is_src_rescaled) {
        scale_region(src_region);
    }

    SubresourceBase actual_dst_base = *dst_base;
    if (actual_dst_base.layer == 0 && dst.layer > 0) {
        actual_dst_base.layer = static_cast<s32>(dst.layer);
    }
    const s32 dst_max_slices = dst_image.info.type == ImageType::e3D
                                   ? static_cast<s32>(dst_image.info.size.depth)
                                   : dst_image.info.resources.layers;
    if (actual_dst_base.layer >= dst_max_slices) {
        return false;
    }
    const SubresourceRange dst_range{.base = actual_dst_base, .extent = {1, 1}};
    const ImageViewInfo dst_view_info(ImageViewType::e2D, images.dst_format, dst_range);
    const auto [dst_framebuffer_id, dst_view_id] = RenderTargetFromImage(dst_id, dst_view_info);
    const auto [dst_samples_x, dst_samples_y] = SamplesLog2(dst_image.info.num_samples);
    Region2D dst_region{
        Offset2D{.x = copy.dst_x0 >> dst_samples_x, .y = copy.dst_y0 >> dst_samples_y},
        Offset2D{.x = copy.dst_x1 >> dst_samples_x, .y = copy.dst_y1 >> dst_samples_y},
    };
    if (is_dst_rescaled) {
        scale_region(dst_region);
    }

    // Always call this after src_framebuffer_id was queried, as the address might be invalidated.
    Framebuffer* const dst_framebuffer = &slot_framebuffers[dst_framebuffer_id];
    if constexpr (FRAMEBUFFER_BLITS) {
        // OpenGL blits from framebuffers, not images
        Framebuffer* const src_framebuffer = &slot_framebuffers[src_framebuffer_id];
        runtime.BlitFramebuffer(dst_framebuffer, src_framebuffer, dst_region, src_region,
                                copy.filter, copy.operation);
    } else {
        // Vulkan can blit images, but it lacks format reinterpretations
        // Provide a framebuffer in case it's necessary
        ImageView& dst_view = slot_image_views[dst_view_id];
        ImageView& src_view = slot_image_views[src_view_id];
        runtime.BlitImage(dst_framebuffer, dst_view, src_view, dst_region, src_region, copy.filter,
                          copy.operation);
    }
    return true;
}

template <class P>
bool TextureCache<P>::TemporalUpscale(const Tegra::Engines::Fermi2D::Surface& dst,
                                      const Tegra::Engines::Fermi2D::Surface& src,
                                      const Tegra::Engines::Fermi2D::Surface& motion_vectors,
                                      std::array<f32, 2> jitter, std::array<f32, 2> motion_scale,
                                      bool use_history) {
    if constexpr (FRAMEBUFFER_BLITS) {
        return false;
    } else {
        const Tegra::Engines::Fermi2D::Config copy{
            .operation = Tegra::Engines::Fermi2D::Operation::SrcCopy,
            .filter = Tegra::Engines::Fermi2D::Filter::Bilinear,
            .must_accelerate = true,
            .dst_x0 = 0,
            .dst_y0 = 0,
            .dst_x1 = static_cast<s32>(dst.width),
            .dst_y1 = static_cast<s32>(dst.height),
            .src_x0 = 0,
            .src_y0 = 0,
            .src_x1 = static_cast<s32>(src.width),
            .src_y1 = static_cast<s32>(src.height),
        };
        const auto result = GetBlitImages(dst, src, copy);
        if (!result) {
            return false;
        }
        const ImageId dst_id = result->dst_id;
        const ImageId src_id = result->src_id;
        const ImageInfo motion_info(motion_vectors);
        ImageId motion_id = src_id;
        if (use_history || motion_vectors.Address() != src.Address()) {
            has_deleted_images = false;
            motion_id =
                FindOrInsertImage(motion_info, motion_vectors.Address(), RelaxedOptions{});
            if (has_deleted_images || !motion_id) {
                return false; // the colour and output ids may be stale; the caller blits instead
            }
        }
        PrepareImage(src_id, false, false);
        if (motion_id != src_id) {
            PrepareImage(motion_id, false, false);
        }
        PrepareImage(dst_id, true, false);
        for (const ImageId id : {src_id, motion_id, dst_id}) {
            if (slot_images[id].info.num_samples != 1) {
                return false;
            }
        }
        Image& src_image = slot_images[src_id];
        Image& dst_image = slot_images[dst_id];
        if (True(src_image.flags & ImageFlagBits::Rescaled)) {
            if (False(dst_image.flags & ImageFlagBits::Rescaled)) {
                if (!ImageCanRescale(dst_image) || !ScaleUp(dst_image)) {
                    return false;
                }
            }
            if (motion_id != src_id) {
                Image& motion_image = slot_images[motion_id];
                if (False(motion_image.flags & ImageFlagBits::Rescaled)) {
                    if (!ImageCanRescale(motion_image) || !ScaleUp(motion_image)) {
                        return false;
                    }
                }
            }
            const auto& resolution = Settings::values.resolution_info;
            const f32 scale = static_cast<f32>(resolution.up_scale) /
                              static_cast<f32>(1 << resolution.down_shift);
            jitter[0] *= scale;
            jitter[1] *= scale;
        } else if (True(dst_image.flags & ImageFlagBits::Rescaled) ||
                   (motion_id != src_id &&
                    True(slot_images[motion_id].flags & ImageFlagBits::Rescaled))) {
            return false;
        }
        const auto view = [&](ImageId id, const Tegra::Engines::Fermi2D::Surface& surface,
                              PixelFormat format) -> std::optional<std::pair<FramebufferId, ImageViewId>> {
            const std::optional base = slot_images[id].TryFindBase(surface.Address());
            if (!base) {
                return std::nullopt;
            }
            const SubresourceRange range{.base = *base, .extent = {1, 1}};
            return RenderTargetFromImage(id, ImageViewInfo(ImageViewType::e2D, format, range));
        };
        const auto src_view = view(src_id, src, result->src_format);
        const auto motion_view =
            motion_id == src_id ? src_view : view(motion_id, motion_vectors, motion_info.format);
        const auto dst_view = view(dst_id, dst, result->dst_format);
        if (!src_view || !motion_view || !dst_view) {
            return false;
        }
        // After the views: creating them may reallocate the framebuffer slots.
        Framebuffer* const dst_framebuffer = &slot_framebuffers[dst_view->first];
        return runtime.TemporalUpscale(dst_framebuffer, slot_image_views[dst_view->second],
                                       slot_image_views[src_view->second],
                                       slot_image_views[motion_view->second], jitter,
                                       motion_scale, use_history);
    }
}

template <class P>
typename P::ImageView* TextureCache<P>::TryFindSceneDepthImageView() {
    if (!last_scene_depth_view_id) {
        return nullptr;
    }
    ImageView& view = slot_image_views[last_scene_depth_view_id];
    if (!view.image_id) {
        last_scene_depth_view_id = {};
        return nullptr;
    }
    const ImageBase& img = slot_images[view.image_id];
    if (img.info.num_samples != 1 || img.info.type != ImageType::e2D) {
        return nullptr;
    }
    return &view;
}

template <class P>
std::pair<typename P::ImageView*, bool> TextureCache<P>::TryFindFramebufferImageView(
    const Tegra::FramebufferConfig& config, DAddr cpu_addr) {
    const size_t bytes_per_pixel = (config.pixel_format == Service::android::PixelFormat::Rgb565) ? 2 : 4;
    const size_t fb_size = static_cast<size_t>(config.stride > 0 ? config.stride : config.width) * config.height * bytes_per_pixel;

    // cpu_addr already includes config.offset (framebuffer.address + framebuffer.offset).
    // Always anchor page search at cpu_addr so games using large NVN swapchain offsets
    // (e.g. Xenoblade Chronicles 3 & X with 16+ MiB pool offsets) find their exact framebuffer.
    const DAddr search_base = (cpu_addr != 0) ? cpu_addr : config.address;
    const u64 start_page = search_base >> YUZU_PAGEBITS;
    const u64 end_page = (fb_size > 0) ? ((search_base + fb_size - 1) >> YUZU_PAGEBITS) : start_page;

    const auto view_format = [&]() {
        switch (config.pixel_format) {
        case Service::android::PixelFormat::Rgb565:
            return PixelFormat::R5G6B5_UNORM;
        case Service::android::PixelFormat::Bgra8888:
            return PixelFormat::B8G8R8A8_UNORM;
        default:
            return PixelFormat::A8B8G8R8_UNORM;
        }
    }();

    boost::container::small_vector<ImageId, 4> valid_image_ids;
    bool any_overlap_gpu_modified = false;

    const auto inspect_page = [&](u64 page) {
        const auto page_it = page_table.find(page);
        if (page_it == page_table.end()) {
            return;
        }
        for (const ImageMapId map_id : page_it->second) {
            const ImageMapView& map = slot_map_views[map_id];
            const ImageBase& image = slot_images[map.image_id];

            if (True(image.flags & ImageFlagBits::GpuModified)) {
                any_overlap_gpu_modified = true;
            }
            if (image.info.type != ImageType::e2D && image.info.type != ImageType::Linear) {
                continue;
            }
            if (GetFormatType(image.info.format) != SurfaceType::ColorTexture) {
                continue;
            }
            // Only GPU-modified framebuffers may shadow guest CPU memory; otherwise CPU/NVDEC/VIC
            // splash and video buffers would be eclipsed by an empty uninitialized GPU image.
            if (!True(image.flags & ImageFlagBits::GpuModified)) {
                continue;
            }
            if (image.image_view_ids.empty()) {
                continue;
            }
            if (!VideoCore::Surface::IsViewCompatible(image.info.format, view_format, false, true)) {
                continue;
            }

            const bool addr_match =
                (image.cpu_addr == search_base) ||
                (search_base >= image.cpu_addr && search_base < image.cpu_addr + image.guest_size_bytes) ||
                (map.cpu_addr <= search_base && search_base < map.cpu_addr + map.size);
            if (!addr_match) {
                continue;
            }

            if (std::find(valid_image_ids.begin(), valid_image_ids.end(), map.image_id) == valid_image_ids.end()) {
                valid_image_ids.push_back(map.image_id);
            }
        }
    };

    // Fast O(1) lookup at the exact framebuffer base page first.
    inspect_page(start_page);
    if (valid_image_ids.empty() && end_page > start_page) {
        for (u64 page = start_page + 1; page <= end_page; ++page) {
            inspect_page(page);
        }
    }

    const auto GetImageViewForFramebuffer = [&](ImageId image_id) {
        if (!config.native_tiling && True(slot_images[image_id].flags & ImageFlagBits::CpuModified)) {
            RefreshContents(slot_images[image_id], image_id);
            SynchronizeAliases(image_id);
        }
        ImageViewInfo info{ImageViewType::e2D, view_format};
        if (config.blending == Tegra::BlendMode::Opaque) {
            info.x_source = static_cast<u8>(SwizzleSource::R);
            info.y_source = static_cast<u8>(SwizzleSource::G);
            info.z_source = static_cast<u8>(SwizzleSource::B);
            info.w_source = static_cast<u8>(SwizzleSource::OneFloat);
        }
        return std::make_pair(&slot_image_views[FindOrEmplaceImageView(image_id, info)],
                              slot_images[image_id].IsRescaled());
    };

    if (valid_image_ids.size() == 1) [[likely]] {
        return GetImageViewForFramebuffer(valid_image_ids.front());
    }

    if (!valid_image_ids.empty()) [[unlikely]] {
        auto most_recent = std::ranges::max_element(valid_image_ids, [&](ImageId a, ImageId b) {
            const auto& img_a = slot_images[a];
            const auto& img_b = slot_images[b];
            const bool exact_addr_a = (img_a.cpu_addr == search_base);
            const bool exact_addr_b = (img_b.cpu_addr == search_base);
            if (exact_addr_a != exact_addr_b) {
                return !exact_addr_a && exact_addr_b;
            }
            const bool exact_a = (img_a.info.size.width == config.width && img_a.info.size.height == config.height);
            const bool exact_b = (img_b.info.size.width == config.width && img_b.info.size.height == config.height);
            if (exact_a != exact_b) {
                return !exact_a && exact_b;
            }
            return img_a.modification_tick < img_b.modification_tick;
        });
        return GetImageViewForFramebuffer(*most_recent);
    }

    if (any_overlap_gpu_modified && fb_size > 0) {
        DownloadMemory(search_base, fb_size);
    }

    return {};
}

template <class P>
bool TextureCache<P>::HasUncommittedFlushes() const noexcept {
    return !uncommitted_downloads.empty();
}

template <class P>
bool TextureCache<P>::ShouldWaitAsyncFlushes() const noexcept {
    return !committed_downloads.empty() && !committed_downloads.front().empty();
}

template <class P>
void TextureCache<P>::CommitAsyncFlushes() {
    // This is intentionally passing the value by copy
    if constexpr (IMPLEMENTS_ASYNC_DOWNLOADS) {
        auto& download_ids = uncommitted_downloads;
        if (download_ids.empty()) {
            committed_downloads.emplace_back(std::move(uncommitted_downloads));
            uncommitted_downloads.clear();
            async_buffers.emplace_back(std::move(uncommitted_async_buffers));
            uncommitted_async_buffers.clear();
            return;
        }
        size_t total_size_bytes = 0;
        size_t last_async_buffer_id = uncommitted_async_buffers.size();
        bool any_none_dma = false;
        for (PendingDownload& download_info : download_ids) {
            if (download_info.is_swizzle) {
                total_size_bytes +=
                    Common::AlignUp(slot_images[download_info.object_id].unswizzled_size_bytes, 64);
                any_none_dma = true;
                download_info.async_buffer_id = last_async_buffer_id;
            }
        }

        if (any_none_dma) {
            if (!async_buffers_death_ring.empty()) {
                for (auto& buffer : async_buffers_death_ring) {
                    runtime.FreeDeferredStagingBuffer(buffer);
                }
                async_buffers_death_ring.clear();
            }
            auto download_map = runtime.DownloadStagingBuffer(total_size_bytes, true);
            const bool batch_barriers = download_ids.size() > 1;
            constexpr bool has_batch_barriers = requires(Runtime& r) {
                r.BeginAsyncDownloadBatch();
                r.EndAsyncDownloadBatch();
            };
            if constexpr (has_batch_barriers) {
                if (batch_barriers) {
                    runtime.BeginAsyncDownloadBatch();
                }
            }
            for (const PendingDownload& download_info : download_ids) {
                if (download_info.is_swizzle) {
                    Image& image = slot_images[download_info.object_id];
                    const auto copies = FixSmallVectorADL(FullDownloadCopies(image.info));
                    image.DownloadMemory(download_map, copies);
                    download_map.offset += Common::AlignUp(image.unswizzled_size_bytes, 64);
                }
            }
            if constexpr (has_batch_barriers) {
                if (batch_barriers) {
                    runtime.EndAsyncDownloadBatch();
                }
            }
            uncommitted_async_buffers.emplace_back(download_map);
        }

        async_buffers.emplace_back(std::move(uncommitted_async_buffers));
        uncommitted_async_buffers.clear();
    }
    committed_downloads.emplace_back(std::move(uncommitted_downloads));
    uncommitted_downloads.clear();
}

template <class P>
void TextureCache<P>::PopAsyncFlushes() {
    if (committed_downloads.empty()) {
        return;
    }
    if constexpr (IMPLEMENTS_ASYNC_DOWNLOADS) {
        const auto& download_ids = committed_downloads.front();
        if (download_ids.empty()) {
            committed_downloads.pop_front();
            async_buffers.pop_front();
            return;
        }
        auto download_map = std::move(async_buffers.front());
        for (size_t i = download_ids.size(); i > 0; i--) {
            auto& download_info = download_ids[i - 1];
            auto& download_buffer = download_map[download_info.async_buffer_id];
            if (download_info.is_swizzle) {
                const ImageBase& image = slot_images[download_info.object_id];
                const auto copies = FixSmallVectorADL(FullDownloadCopies(image.info));
                download_buffer.offset -= Common::AlignUp(image.unswizzled_size_bytes, 64);
                std::span<u8> download_span =
                    download_buffer.mapped_span.subspan(download_buffer.offset);
                SwizzleImage(*gpu_memory, image.gpu_addr, image.info, copies, download_span, swizzle_data_buffer);
            } else {
                const BufferDownload& buffer_info = slot_buffer_downloads[download_info.object_id];
                std::span<u8> download_span =
                    download_buffer.mapped_span.subspan(download_buffer.offset);
                gpu_memory->WriteBlockUnsafe(buffer_info.address, download_span.data(),
                                             buffer_info.size);
                slot_buffer_downloads.erase(download_info.object_id);
            }
        }
        for (auto& download_buffer : download_map) {
            async_buffers_death_ring.emplace_back(download_buffer);
        }
        committed_downloads.pop_front();
        async_buffers.pop_front();
    } else {
        const auto& download_ids = committed_downloads.front();
        if (download_ids.empty()) {
            committed_downloads.pop_front();
            return;
        }
        size_t total_size_bytes = 0;
        for (const PendingDownload& download_info : download_ids) {
            if (download_info.is_swizzle) {
                total_size_bytes += slot_images[download_info.object_id].unswizzled_size_bytes;
            }
        }
        auto download_map = runtime.DownloadStagingBuffer(total_size_bytes);
        const size_t original_offset = download_map.offset;
        for (const PendingDownload& download_info : download_ids) {
            if (!download_info.is_swizzle) {
                continue;
            }
            Image& image = slot_images[download_info.object_id];
            const auto copies = FixSmallVectorADL(FullDownloadCopies(image.info));
            image.DownloadMemory(download_map, copies);
            download_map.offset += image.unswizzled_size_bytes;
        }
        // Wait for downloads to finish
        runtime.Finish();
        download_map.offset = original_offset;
        std::span<u8> download_span = download_map.mapped_span;
        for (const PendingDownload& download_info : download_ids) {
            if (!download_info.is_swizzle) {
                continue;
            }
            const ImageBase& image = slot_images[download_info.object_id];
            const auto copies = FixSmallVectorADL(FullDownloadCopies(image.info));
            SwizzleImage(*gpu_memory, image.gpu_addr, image.info, copies, download_span, swizzle_data_buffer);
            download_map.offset += image.unswizzled_size_bytes;
            download_span = download_span.subspan(image.unswizzled_size_bytes);
        }
        committed_downloads.pop_front();
    }
}

template <class P>
ImageId TextureCache<P>::DmaImageId(const Tegra::DMA::ImageOperand& operand, bool is_upload) {
    const ImageInfo dst_info(operand);
    const ImageId dst_id = FindDMAImage(dst_info, operand.address);
    if (!dst_id) {
        return NULL_IMAGE_ID;
    }
    auto& image = slot_images[dst_id];
    if (!is_upload && False(image.flags & ImageFlagBits::GpuModified)) {
        // No need to waste time on an image that's synced with guest
        return NULL_IMAGE_ID;
    }
    if (image.info.type == ImageType::e3D) {
        // Don't accelerate 3D images.
        return NULL_IMAGE_ID;
    }
    if (True(image.flags & ImageFlagBits::Converted) ||
        VideoCore::Surface::IsPixelFormatASTC(image.info.format) ||
        GetFormatType(image.info.format) != SurfaceType::ColorTexture) {
        return NULL_IMAGE_ID;
    }
    if (!is_upload && !image.info.dma_downloaded) {
        // Force a full sync.
        image.info.dma_downloaded = true;
        return NULL_IMAGE_ID;
    }
    const auto base = image.TryFindBase(operand.address);
    if (!base) {
        return NULL_IMAGE_ID;
    }
    return dst_id;
}

template <class P>
bool TextureCache<P>::IsRescaling() const noexcept {
    return is_rescaling;
}

template <class P>
bool TextureCache<P>::IsRescaling(const ImageViewBase& image_view) const noexcept {
    if (image_view.type == ImageViewType::Buffer) {
        return false;
    }
    const ImageBase& image = slot_images[image_view.image_id];
    return True(image.flags & ImageFlagBits::Rescaled);
}

template <class P>
bool TextureCache<P>::IsRegionGpuModified(DAddr addr, size_t size) {
    bool is_modified = false;
    ForEachImageInRegion(addr, size, [&is_modified](ImageId, ImageBase& image) {
        if (False(image.flags & ImageFlagBits::GpuModified)) {
            return false;
        }
        is_modified = true;
        return true;
    });
    return is_modified;
}

template <class P>
bool TextureCache<P>::CanDmaBufferImageCopy(const Tegra::DMA::ImageCopy& copy_info,
                                            const Tegra::DMA::BufferOperand& buffer_operand,
                                            const Tegra::DMA::ImageOperand& image_operand,
                                            ImageId image_id, size_t buffer_offset) const {
    if (image_id == NULL_IMAGE_ID) {
        return false;
    }
    const auto& image = slot_images[image_id];
    if (True(image.flags & ImageFlagBits::Converted) ||
        VideoCore::Surface::IsPixelFormatASTC(image.info.format) ||
        GetFormatType(image.info.format) != SurfaceType::ColorTexture) {
        return false;
    }
    const auto base = image.TryFindBase(image_operand.address);
    if (!base) {
        return false;
    }
    if (base->level < 0 || base->level >= image.info.resources.levels ||
        base->layer < 0 || base->layer >= image.info.resources.layers) {
        return false;
    }
    const u32 bpp = VideoCore::Surface::BytesPerBlock(image.info.format);
    const u32 old_bpp = image_operand.bytes_per_pixel;
    if (bpp == 0 || old_bpp == 0 || (buffer_offset % bpp) != 0) {
        return false;
    }
    const u64 byte_origin_x = static_cast<u64>(old_bpp) * image_operand.params.origin.x.Value();
    const u64 byte_length_x = static_cast<u64>(old_bpp) * copy_info.length_x;
    if ((byte_origin_x % bpp) != 0 || (byte_length_x % bpp) != 0 ||
        (buffer_operand.pitch % bpp) != 0) {
        return false;
    }
    const u64 block_base_x64 = byte_origin_x / bpp;
    const u64 block_length_x64 = byte_length_x / bpp;
    const u32 block_row_length = buffer_operand.pitch / bpp;
    const u32 block_base_y = image_operand.params.origin.y.Value();
    const u32 block_length_y = copy_info.length_y;
    if (block_length_x64 == 0 || block_length_y == 0 || block_row_length < block_length_x64 ||
        buffer_operand.height < block_length_y) {
        return false;
    }
    const u32 block_w = VideoCore::Surface::DefaultBlockWidth(image.info.format);
    const u32 block_h = VideoCore::Surface::DefaultBlockHeight(image.info.format);
    const Extent3D mip_size = MipSize(image.info.size, base->level);
    const u32 mip_blocks_x = Common::DivideUp(mip_size.width, block_w);
    const u32 mip_blocks_y = Common::DivideUp(mip_size.height, block_h);
    if (block_base_x64 > mip_blocks_x || block_length_x64 > mip_blocks_x - block_base_x64) {
        return false;
    }
    if (block_base_y > mip_blocks_y || block_length_y > mip_blocks_y - block_base_y) {
        return false;
    }
    const u64 texel_base_x = block_base_x64 * block_w;
    const u64 texel_base_y = static_cast<u64>(block_base_y) * block_h;
    return texel_base_x < mip_size.width && texel_base_y < mip_size.height;
}

template <class P>
std::pair<typename TextureCache<P>::Image*, BufferImageCopy> TextureCache<P>::DmaBufferImageCopy(
    const Tegra::DMA::ImageCopy& copy_info, const Tegra::DMA::BufferOperand& buffer_operand,
    const Tegra::DMA::ImageOperand& image_operand, ImageId image_id, bool modifies_image) {
    const auto [level, base] = PrepareDmaImage(image_id, image_operand.address, modifies_image);
    auto* image = &slot_images[image_id];
    const u32 buffer_size = static_cast<u32>(buffer_operand.pitch * buffer_operand.height);
    const u32 bpp = VideoCore::Surface::BytesPerBlock(image->info.format);
    const u32 old_bpp = image_operand.bytes_per_pixel;
    const u32 block_base_x = (old_bpp * image_operand.params.origin.x.Value()) / bpp;
    const u32 block_base_y = image_operand.params.origin.y.Value();
    const u32 block_length_x = (old_bpp * copy_info.length_x) / bpp;
    const u32 block_length_y = copy_info.length_y;
    const u32 block_row_length = buffer_operand.pitch / bpp;

    const u32 block_w = VideoCore::Surface::DefaultBlockWidth(image->info.format);
    const u32 block_h = VideoCore::Surface::DefaultBlockHeight(image->info.format);
    const Extent3D mip_size = MipSize(image->info.size, level);
    const u32 texel_base_x = block_base_x * block_w;
    const u32 texel_base_y = block_base_y * block_h;
    const u32 texel_extent_x = (std::min)(block_length_x * block_w, mip_size.width - texel_base_x);
    const u32 texel_extent_y = (std::min)(block_length_y * block_h, mip_size.height - texel_base_y);

    const BufferImageCopy copy{
        .buffer_offset = 0,
        .buffer_size = buffer_size,
        .buffer_row_length = block_row_length * block_w,
        .buffer_image_height = buffer_operand.height * block_h,
        .image_subresource =
            {
                .base_level = static_cast<s32>(level),
                .base_layer = static_cast<s32>(base),
                .num_layers = 1,
            },
        .image_offset =
            {
                .x = static_cast<s32>(texel_base_x),
                .y = static_cast<s32>(texel_base_y),
                .z = 0,
            },
        .image_extent =
            {
                .width = texel_extent_x,
                .height = texel_extent_y,
                .depth = 1,
            },
    };
    return {image, copy};
}

template <class P>
void TextureCache<P>::DownloadImageIntoBuffer(typename TextureCache<P>::Image* image,
                                              typename TextureCache<P>::BufferType buffer,
                                              size_t buffer_offset,
                                              std::span<const VideoCommon::BufferImageCopy> copies,
                                              GPUVAddr address, size_t size) {
    if constexpr (IMPLEMENTS_ASYNC_DOWNLOADS) {
        const BufferDownload new_buffer_download{address, size};
        auto slot = slot_buffer_downloads.insert(new_buffer_download);
        const PendingDownload new_download{false, uncommitted_async_buffers.size(), slot};
        uncommitted_downloads.emplace_back(new_download);
        auto download_map = runtime.DownloadStagingBuffer(size, true);
        uncommitted_async_buffers.emplace_back(download_map);
        std::array buffers{
            buffer,
            download_map.buffer,
        };
        std::array<size_t, 2> buffer_offsets{
            buffer_offset,
            download_map.offset,
        };
        image->DownloadMemory(buffers, buffer_offsets, copies);
    } else {
        image->DownloadMemory(buffer, buffer_offset, copies);
    }
}

template <class P>
void TextureCache<P>::NoteHostOutOfMemory(std::string_view operation, GPUVAddr gpu_addr,
                                          u64 size_bytes) {
    swizzle_data_buffer.release();
    unswizzle_data_buffer.release();
    host_oom_retry_frame = frame_tick + 60;
    ++host_oom_failures;
    // Proactively reclaim VRAM from cold rescaled render targets under host/device OOM pressure.
    if (IsRescaling() && frame_tick > 16) {
        u32 scaled_down = 0;
        lru_cache.ForEachItemBelow(frame_tick - 8ULL, [this, &scaled_down](ImageId image_id) {
            if (scaled_down >= 8) {
                return true;
            }
            Image& img = slot_images[image_id];
            if (True(img.flags & ImageFlagBits::Rescaled)) {
                if (img.ScaleDown(false)) {
                    ++scaled_down;
                }
            }
            return false;
        });
    }
    const auto now = std::chrono::steady_clock::now();
    if (host_oom_log_time == std::chrono::steady_clock::time_point{} ||
        now - host_oom_log_time >= std::chrono::seconds{10}) {
        LOG_ERROR(HW_GPU,
                  "No host memory to {} image {:#x} ({} MiB); kept for a later try ({} failures "
                  "since the last log)",
                  operation, gpu_addr, size_bytes >> 20, host_oom_failures);
        host_oom_failures = 0;
        host_oom_log_time = now;
    }
}

template <class P>
void TextureCache<P>::RefreshContents(Image& image, ImageId image_id) {
    if (False(image.flags & ImageFlagBits::CpuModified)) {
        // Only upload modified images
        return;
    }
    if (frame_tick < host_oom_retry_frame && image.guest_size_bytes >= 64_MiB) {
        runtime.TransitionImageLayout(image);
        return;
    }

    image.flags &= ~ImageFlagBits::CpuModified;

    TrackImage(image, image_id);

    if (True(image.flags & ImageFlagBits::UnwrittenSparse) &&
        Tegra::Nx2SparseUnwritten(image.gpu_addr, image.guest_size_bytes)) {
        static std::atomic<u32> sparse_skip_diag{0};
        if (sparse_skip_diag.fetch_add(1, std::memory_order_relaxed) < 32) {
            Common::Log::WriteGameDiag(
                "TEX.SPARSE",
                fmt::format("op=skip_unwritten addr={:#x} size={:#x} fmt={} {}x{}x{} layers={} mips={} unbacked={}",
                            image.gpu_addr, image.guest_size_bytes,
                            static_cast<u32>(image.info.format), image.info.size.width,
                            image.info.size.height, image.info.size.depth,
                            image.info.resources.layers, image.info.resources.levels,
                            True(image.flags & ImageFlagBits::Unbacked)));
        }
        runtime.TransitionImageLayout(image);
        return;
    }
    image.flags &= ~ImageFlagBits::UnwrittenSparse;

    if (image.info.num_samples > 1 && !runtime.CanUploadMSAA()) {
        LOG_WARNING(HW_GPU, "MSAA image uploads are not implemented");
        runtime.TransitionImageLayout(image);
        return;
    }
    if (True(image.flags & ImageFlagBits::Unbacked)) {
        if (image.info.type != ImageType::Buffer && image.info.type != ImageType::Linear) {
#ifndef __ANDROID__
            if (image.guest_size_bytes <= 16_MiB) {
                UploadLargeImage(image);
                return;
            }
#endif
            runtime.TransitionImageLayout(image);
            QueueAsyncSparseUpload(image, image_id);
        } else {
            runtime.TransitionImageLayout(image);
        }
        return;
    }
    if (False(image.flags & ImageFlagBits::AcceleratedUpload) &&
        MapSizeBytes(image) > 64_MiB &&
        image.info.type != ImageType::Buffer &&
        image.info.type != ImageType::Linear &&
        (True(image.flags & ImageFlagBits::Converted) ||
         image.info.resources.layers > 1 ||
         image.info.resources.levels > 1)) {
        UploadLargeImage(image);
        return;
    }
    if (True(image.flags & ImageFlagBits::AsynchronousDecode)) {
        QueueAsyncDecode(image, image_id);
        return;
    }

    const bool gpu_unswizzle_enabled = Settings::values.gpu_unswizzle_enabled.GetValue();

    if (gpu_unswizzle_enabled &&
        IsPixelFormatBCn(image.info.format) &&
        image.info.type == ImageType::e3D &&
        image.info.resources.levels == 1 &&
        image.info.resources.layers == 1 &&
        MapSizeBytes(image) >= gpu_unswizzle_maxsize &&
        False(image.flags & ImageFlagBits::GpuModified)) {

        QueueAsyncUnswizzle(image, image_id);
        return;
    }
    try {
        if (!UploadInChunks(image)) {
            const size_t map_bytes = MapSizeBytes(image);
            auto staging = runtime.UploadStagingBuffer(map_bytes);
            if (staging.mapped_span.empty() || staging.mapped_span.size() < map_bytes) {
                if (image.info.type != ImageType::Buffer && image.info.type != ImageType::Linear) {
                    UploadLargeImage(image);
                } else {
                    LOG_WARNING(HW_GPU, "UploadImageContents skipped: staging allocation failed for {} bytes",
                                map_bytes);
                    runtime.TransitionImageLayout(image);
                }
                return;
            }
            UploadImageContents(image, staging);
            runtime.InsertUploadMemoryBarrier();
        }
    } catch (const std::bad_alloc&) {
        // Uploaded again once there is memory: CPU-modified images are untracked.
        image.flags |= ImageFlagBits::CpuModified;
        if (True(image.flags & ImageFlagBits::Tracked)) {
            UntrackImage(image, image_id);
        }
        NoteHostOutOfMemory("upload", image.gpu_addr, image.guest_size_bytes);
        runtime.TransitionImageLayout(image);
        return;
    }
}

template <class P>
bool TextureCache<P>::UploadInChunks(Image& image) {
    constexpr u64 min_size = 64_MiB;
    constexpr u64 chunk_size = 32_MiB;
    constexpr ImageFlagBits excluded = ImageFlagBits::Sparse | ImageFlagBits::Converted |
                                       ImageFlagBits::AcceleratedUpload | ImageFlagBits::Unbacked |
                                       ImageFlagBits::UnwrittenSparse;
    if (True(image.flags & excluded) || image.info.type != ImageType::e2D ||
        MapSizeBytes(image) < min_size) {
        return false;
    }
    for (u64 offset = 0; offset < image.guest_size_bytes; offset += chunk_size) {
        const std::array range{
            std::pair<u64, u64>{offset, (std::min<u64>)(offset + chunk_size, image.guest_size_bytes)}};
        const auto plan = PlanUnswizzleImageRows(image.gpu_addr, image.info, range);
        if (!plan.layout_valid) {
            if (offset == 0) {
                return false;
            }
            continue;
        }
        if (plan.copies.empty()) {
            continue;
        }
        auto staging = runtime.UploadStagingBuffer(plan.total_host_bytes);
        if (staging.mapped_span.empty() || staging.mapped_span.size() < plan.total_host_bytes) {
            return false;
        }
        ExecuteUnswizzlePlan(*gpu_memory, plan, staging.mapped_span);
        image.UploadMemory(staging, plan.copies);
        if (offset + chunk_size < image.guest_size_bytes) {
            runtime.Finish();
        }
    }
    runtime.InsertUploadMemoryBarrier();
    return true;
}

template <class P>
template <typename StagingBuffer>
void TextureCache<P>::UploadImageContents(Image& image, StagingBuffer& staging) {
    const std::span<u8> mapped_span = staging.mapped_span;
    if (mapped_span.empty()) {
        return;
    }
    const GPUVAddr gpu_addr = image.gpu_addr;
    if (True(image.flags & ImageFlagBits::AcceleratedUpload)) {
        gpu_memory->ReadBlock(gpu_addr, mapped_span.data(), mapped_span.size_bytes(),
                              VideoCommon::CacheType::NoTextureCache);
        const auto uploads = FullUploadSwizzles(image.info);
        runtime.AccelerateImageUpload(image, staging, FixSmallVectorADL(uploads), 0, 0);
        return;
    }

    std::span<const u8> swizzle_data;
    if (const u8* direct = gpu_memory->GetSpan(gpu_addr, image.guest_size_bytes)) {
        swizzle_data = {direct, image.guest_size_bytes};
    } else {
        swizzle_data_buffer.resize_destructive(image.guest_size_bytes);
        gpu_memory->ReadBlockUnsafe(gpu_addr, swizzle_data_buffer.data(), image.guest_size_bytes);
        swizzle_data = {swizzle_data_buffer.data(), swizzle_data_buffer.size()};
    }
    if (True(image.flags & ImageFlagBits::Converted)) {
        const auto recompression = EffectiveAstcRecompression(image.info);
        unswizzle_data_buffer.resize_destructive(image.unswizzled_size_bytes);
        auto copies = FixSmallVectorADL(UnswizzleImage(*gpu_memory, gpu_addr, image.info, swizzle_data, unswizzle_data_buffer));
        if (ShouldTranscodeBcnToEtc2(image.info)) {
            TranscodeBcnToEtc2Image(unswizzle_data_buffer, image.info, mapped_span, copies);
        } else {
            ConvertImage(unswizzle_data_buffer, image.info, mapped_span, copies, recompression);
        }
        image.UploadMemory(staging, copies);
    } else {
        const auto copies = FixSmallVectorADL(UnswizzleImage(*gpu_memory, gpu_addr, image.info, swizzle_data, mapped_span));
        image.UploadMemory(staging, copies);
    }
}

template <class P>
void TextureCache<P>::UploadLargeImage(Image& image) {
    const ImageInfo& info = image.info;
    if (info.type == ImageType::Buffer || info.type == ImageType::Linear) {
        runtime.TransitionImageLayout(image);
        return;
    }
    const auto level_offsets = CalculateMipLevelOffsets(info);
    const auto level_sizes = CalculateMipLevelSizes(info);
    const u32 layer_stride = CalculateLayerStride(info);
    const bool is_converted = True(image.flags & ImageFlagBits::Converted);
    const bool is_astc = VideoCore::Surface::IsPixelFormatASTC(info.format);
    const bool is_etc2_bcn = is_converted && ShouldTranscodeBcnToEtc2(info);
    const s32 num_levels = (std::min)(info.resources.levels, static_cast<s32>(MAX_MIP_LEVELS));

    const auto recompression = EffectiveAstcRecompression(info);
    const bool align_bcn_row =
        is_etc2_bcn || (is_astc && recompression != Settings::AstcRecompression::Uncompressed);

    bool any_uploaded = false;
    u64 uploaded_since_flush = 0;
    u32 uploaded_slices = 0;
    u32 skipped_unwritten = 0;
    u32 skipped_zero = 0;

    for (s32 level = 0; level < num_levels; ++level) {
        if (shutting_down_async.load(std::memory_order_acquire)) {
            break;
        }
        const u64 guest_level_size = level_sizes[level];
        if (guest_level_size == 0) {
            continue;
        }
        const Extent3D level_size = MipSize(info.size, static_cast<u32>(level));
        const size_t host_bytes_per_layer =
            static_cast<size_t>(CalculateSliceUnswizzledSizeBytes(info, level));
        const size_t out_bytes_per_layer =
            (is_converted && !is_etc2_bcn)
                ? static_cast<size_t>(CalculateSliceConvertedSizeBytes(info, level, recompression))
                : host_bytes_per_layer;

        for (s32 layer = 0; layer < info.resources.layers; ++layer) {
            if (shutting_down_async.load(std::memory_order_acquire)) {
                break;
            }
            const GPUVAddr slice_gpu =
                image.gpu_addr + level_offsets[level] + u64{static_cast<u32>(layer)} * layer_stride;
            if (Tegra::Nx2SparseUnwritten(slice_gpu, guest_level_size) ||
                (True(image.flags & ImageFlagBits::Unbacked) &&
                 gpu_memory->GetSubmappedRange(slice_gpu, guest_level_size).empty())) {
                ++skipped_unwritten;
                continue;
            }

            Tegra::Memory::GpuGuestMemory<u8, Tegra::Memory::GuestMemoryFlags::UnsafeRead>
                slice_swizzle(*gpu_memory, slice_gpu, guest_level_size, &swizzle_data_buffer);

            bool all_zero = false;
            if (is_astc || !is_converted || True(image.flags & ImageFlagBits::Unbacked)) {
                const std::span<const u8> raw{slice_swizzle.data(), slice_swizzle.size()};
                all_zero = true;
                const size_t qwords = raw.size() / sizeof(u64);
                for (size_t q = 0; q < qwords; ++q) {
                    u64 val{};
                    std::memcpy(&val, raw.data() + q * sizeof(u64), sizeof(u64));
                    if (val != 0) {
                        all_zero = false;
                        break;
                    }
                }
                if (all_zero) {
                    for (size_t b = qwords * sizeof(u64); b < raw.size(); ++b) {
                        if (raw[b] != 0) {
                            all_zero = false;
                            break;
                        }
                    }
                }
            }
            bool sparse_strict = false;
            if constexpr (requires { runtime.IsSparseResidencyNonResidentStrict(); }) {
                sparse_strict = runtime.IsSparseResidencyNonResidentStrict();
            }
            if (all_zero && True(image.flags & ImageFlagBits::Unbacked) && sparse_strict) {
                ++skipped_zero;
                continue;
            }

            auto staging = runtime.UploadStagingBuffer(out_bytes_per_layer);
            if (staging.mapped_span.size() < out_bytes_per_layer) {
                LOG_WARNING(HW_GPU,
                            "StreamUpload staging failed ({} < {} bytes) at level={} layer={}",
                            staging.mapped_span.size(), out_bytes_per_layer, level, layer);
                continue;
            }
            const std::span<u8> dst_span = staging.mapped_span.subspan(0, out_bytes_per_layer);
            BufferImageCopy copy{};
            if (all_zero) {
                std::memset(dst_span.data(), 0, dst_span.size());
                copy = is_converted ? BufferImageCopy{
                                          .buffer_offset = 0,
                                          .buffer_size = out_bytes_per_layer,
                                          .buffer_row_length =
                                              align_bcn_row
                                                  ? Common::AlignUp(level_size.width, 4U)
                                                  : level_size.width,
                                          .buffer_image_height =
                                              align_bcn_row
                                                  ? Common::AlignUp(level_size.height, 4U)
                                                  : level_size.height,
                                          .image_subresource =
                                              {
                                                  .base_level = level,
                                                  .base_layer = layer,
                                                  .num_layers = 1,
                                              },
                                          .image_offset = {0, 0, 0},
                                          .image_extent = level_size,
                                      }
                                    : MakeUnswizzledSliceCopy(info, level, layer);
            } else if (is_converted) {
                unswizzle_data_buffer.resize_destructive(host_bytes_per_layer);
                copy = UnswizzleSlice(*gpu_memory, info, level, slice_swizzle, unswizzle_data_buffer);
                if (is_etc2_bcn) {
                    TranscodeBcnToEtc2Image(unswizzle_data_buffer, info, dst_span,
                                            std::span{&copy, 1});
                } else {
                    ConvertImage(unswizzle_data_buffer, info, dst_span, std::span{&copy, 1},
                                 recompression);
                }
                copy.image_subresource.base_layer = layer;
            } else {
                copy = UnswizzleSlice(*gpu_memory, info, level, slice_swizzle, dst_span);
                copy.image_subresource.base_layer = layer;
            }
            image.UploadMemory(staging, std::span{&copy, 1});
            any_uploaded = true;
            ++uploaded_slices;
            uploaded_since_flush += out_bytes_per_layer;

            if (uploaded_since_flush >= 32_MiB) {
                runtime.InsertUploadMemoryBarrier();
                runtime.Finish();
                uploaded_since_flush = 0;
            }
        }
    }

    if (skipped_unwritten > 0 || skipped_zero > 0 || True(image.flags & ImageFlagBits::Unbacked)) {
        static std::atomic<u32> large_diag_count{0};
        if (large_diag_count.fetch_add(1, std::memory_order_relaxed) < 32) {
            Common::Log::WriteGameDiag(
                "TEX.SPARSE",
                fmt::format("op=upload_large addr={:#x} size={:#x} fmt={} {}x{}x{} layers={} mips={} unbacked={} up={} skip_unw={} skip_z={}",
                            image.gpu_addr, image.guest_size_bytes,
                            static_cast<u32>(info.format), info.size.width, info.size.height,
                            info.size.depth, info.resources.layers, info.resources.levels,
                            True(image.flags & ImageFlagBits::Unbacked), uploaded_slices,
                            skipped_unwritten, skipped_zero));
        }
    }

    if (any_uploaded) {
        runtime.InsertUploadMemoryBarrier();
    } else {
        runtime.TransitionImageLayout(image);
    }
}

template <class P>
ImageViewId TextureCache<P>::CreateImageView(const TICEntry& raw_config) {
    const TICEntry config = TextureViewHeader(raw_config, gpu_memory->UsesNativeTiling());
    const ImageInfo info(config);
    if (info.format == PixelFormat::Invalid) {
        static std::atomic<u32> reject_create_diag{0};
        if (reject_create_diag.fetch_add(1, std::memory_order_relaxed) < 32) {
            Common::Log::WriteGameDiag(
                "TEX.REJECT",
                fmt::format("stage=create reason=invalid_format addr={:#x} raw_fmt={} type={} {}x{}x{} layers={} mips={} sparse={}",
                            config.Address(), static_cast<u32>(config.format.Value()),
                            static_cast<u32>(config.texture_type.Value()), config.Width(),
                            config.Height(), config.Depth(), info.resources.layers,
                            info.resources.levels, config.is_sparse.Value()));
        }
        return NULL_IMAGE_VIEW_ID;
    }
    if (info.type == ImageType::Buffer) {
        const ImageViewInfo view_info(config, 0);
        return slot_image_views.insert(runtime, info, view_info, config.Address());
    }
    const u32 layer_offset = config.BaseLayer() * info.layer_stride;
    const GPUVAddr image_gpu_addr = config.Address() - layer_offset;
    const ImageId image_id = FindOrInsertImage(info, image_gpu_addr);
    if (!image_id) {
        static std::atomic<u32> reject_create_diag{0};
        if (reject_create_diag.fetch_add(1, std::memory_order_relaxed) < 32) {
            Common::Log::WriteGameDiag(
                "TEX.REJECT",
                fmt::format("stage=create reason=no_image_id addr={:#x} raw_fmt={} type={} {}x{}x{} layers={} mips={} sparse={}",
                            config.Address(), static_cast<u32>(config.format.Value()),
                            static_cast<u32>(config.texture_type.Value()), config.Width(),
                            config.Height(), config.Depth(), info.resources.layers,
                            info.resources.levels, config.is_sparse.Value()));
        }
        return NULL_IMAGE_VIEW_ID;
    }
    ImageBase& image = slot_images[image_id];
    const std::optional<SubresourceBase> found_base = image.TryFindBase(config.Address());
    if (!found_base) {
        static std::atomic<u32> no_subresource_warns{0};
        if (no_subresource_warns.fetch_add(1, std::memory_order_relaxed) < 16) {
            LOG_WARNING(HW_GPU, "No subresource of image {:#x} at {:#x}, dropping the view",
                        image.gpu_addr, config.Address());
        }
        static std::atomic<u32> reject_create_diag{0};
        if (reject_create_diag.fetch_add(1, std::memory_order_relaxed) < 32) {
            Common::Log::WriteGameDiag(
                "TEX.REJECT",
                fmt::format("stage=create reason=no_subresource addr={:#x} raw_fmt={} type={} {}x{}x{} layers={} mips={} sparse={}",
                            config.Address(), static_cast<u32>(config.format.Value()),
                            static_cast<u32>(config.texture_type.Value()), config.Width(),
                            config.Height(), config.Depth(), info.resources.layers,
                            info.resources.levels, config.is_sparse.Value()));
        }
        return NULL_IMAGE_VIEW_ID;
    }
    const SubresourceBase base = *found_base;
    ASSERT(base.level == 0);
    const ImageViewInfo view_info(config, base.layer);
    const ImageViewId image_view_id = FindOrEmplaceImageView(image_id, view_info);
    ImageViewBase& image_view = slot_image_views[image_view_id];
    image_view.flags |= ImageViewFlagBits::Strong;
    image.flags |= ImageFlagBits::Strong;
    return image_view_id;
}

template <class P>
ImageId TextureCache<P>::FindOrInsertImage(const ImageInfo& info, GPUVAddr gpu_addr,
                                           RelaxedOptions options) {
    if (const ImageId image_id = FindImage(info, gpu_addr, options); image_id) {
        return image_id;
    }
    return InsertImage(info, gpu_addr, options);
}

template <class P>
ImageId TextureCache<P>::FindImage(const ImageInfo& info, GPUVAddr gpu_addr,
                                   RelaxedOptions options) {
    std::optional<DAddr> cpu_addr = gpu_memory->GpuToCpuAddress(gpu_addr);
    const size_t guest_size = cpu_addr ? 0 : CalculateGuestSizeInBytes(info);
    if (!cpu_addr) {
        cpu_addr = gpu_memory->GpuToCpuAddress(gpu_addr, guest_size);
    }
    const bool broken_views =
        runtime.HasBrokenTextureViewFormats() || True(options & RelaxedOptions::ForceBrokenViews);
    const bool native_bgr = runtime.HasNativeBgr();
    const bool native_tiling = gpu_memory->UsesNativeTiling() && !info.maxwell_gob_layout;
    const bool flexible_formats = True(options & RelaxedOptions::Format);
    ImageId image_id{};
    boost::container::small_vector<ImageId, 8> image_ids;
    const auto lambda = [&](ImageId existing_image_id, ImageBase& existing_image) {
        if (True(existing_image.flags & ImageFlagBits::Remapped)) {
            return false;
        }
        if (info.type == ImageType::Linear || existing_image.info.type == ImageType::Linear)
            [[unlikely]] {
            const bool strict_size = False(options & RelaxedOptions::Size) &&
                                     True(existing_image.flags & ImageFlagBits::Strong);
            const ImageInfo& existing = existing_image.info;
            if (existing_image.gpu_addr == gpu_addr && existing.type == info.type &&
                existing.pitch == info.pitch &&
                IsPitchLinearSameSize(existing, info, strict_size) &&
                IsViewCompatible(existing.format, info.format, broken_views, native_bgr)) {
                image_id = existing_image_id;
                image_ids.push_back(existing_image_id);
                return !flexible_formats && existing.format == info.format;
            }
        } else if ((existing_image.info.native_tiling == native_tiling ||
                    HasGpuOwnedLayout(existing_image)) &&
                   IsSubresource(info, existing_image, gpu_addr, options, broken_views,
                                 native_bgr)) {
            image_id = existing_image_id;
            image_ids.push_back(existing_image_id);
            return !flexible_formats && existing_image.info.format == info.format;
        }
        return false;
    };
    if (!cpu_addr) {
        if (guest_size > 0 && !detail::GetFakeTracker(this).images.empty()) {
            ForEachImageInRegionGPU(gpu_memory->GetID(), gpu_addr, guest_size,
                                    [&](ImageId existing_id, Image& existing) {
                                        if (existing.cpu_addr < ~(1ULL << 40ULL)) {
                                            return false;
                                        }
                                        return lambda(existing_id, existing);
                                    });
        }
    } else {
        ForEachImageInRegion(*cpu_addr, CalculateGuestSizeInBytes(info), lambda);
    }
    if (image_ids.size() <= 1) [[likely]] {
        return image_id;
    }
    auto image_ids_compare = [this](ImageId a, ImageId b) {
        auto& image_a = slot_images[a];
        auto& image_b = slot_images[b];
        return image_a.modification_tick < image_b.modification_tick;
    };
    return *std::ranges::max_element(image_ids, image_ids_compare);
}

template <class P>
bool TextureCache<P>::ImageCanRescale(ImageBase& image) {
    if (!image.info.rescaleable || True(image.flags & ImageFlagBits::ComputeStorageWritten)) return false;
    if constexpr (requires { runtime.device.IsMali(); runtime.device.IsLowRamAndroid(); }) {
        if (Vulkan::LowEndPassGuard::ShouldSuppressUpscale(image.info, runtime.device.IsMali(), runtime.device.IsLowRamAndroid())) return false;
    }
    if constexpr (requires { runtime.GetMaxScaledExtent(); }) {
        if (!ScaledImageFits(image.info, Settings::values.resolution_info, runtime.GetMaxScaledExtent())) return false;
    }
    if (image.info.num_samples > 1 && GetFormatType(image.info.format) != VideoCore::Surface::SurfaceType::ColorTexture) return false;
    if (Settings::values.resolution_info.downscale && !image.info.downscaleable) return false;
    if (Common::Compat::HasQuirk(Settings::GetCurrentProgramID(), Common::Compat::Quirk::OotNetworkBypassTarget)) {
        const u32 min_full_height = Settings::IsDockedMode() ? 720U : 512U;
        if (!image.info.downscaleable || image.info.size.height <= min_full_height) return false;
    }
    if (True(image.flags & (ImageFlagBits::Rescaled | ImageFlagBits::CheckingRescalable))) {
        return true;
    }
    if constexpr (requires {
                      runtime.CanScaleExtent(image.info.size.width, image.info.size.height,
                                             image.info.type == ImageType::e2D);
                  }) {
        if (!runtime.CanScaleExtent(image.info.size.width, image.info.size.height,
                                    image.info.type == ImageType::e2D)) {
            return false;
        }
    }
    if (True(image.flags & ImageFlagBits::IsRescalable)) {
        return true;
    }
    image.flags |= ImageFlagBits::CheckingRescalable;
    for (const auto& alias : image.aliased_images) {
        Image& other_image = slot_images[alias.id];
        if (!ImageCanRescale(other_image)) {
            image.flags &= ~ImageFlagBits::CheckingRescalable;
            return false;
        }
    }
    image.flags &= ~ImageFlagBits::CheckingRescalable;
    image.flags |= ImageFlagBits::IsRescalable;
    return true;
}

template <class P>
void TextureCache<P>::InvalidateScale(Image& image) {
    if (image.scale_tick <= frame_tick) {
        image.scale_tick = frame_tick + 1;
    }
    const std::span<const ImageViewId> image_view_ids = image.image_view_ids;
    auto& dirty = maxwell3d->dirty.flags;
    dirty[Dirty::RenderTargets] = true;
    dirty[Dirty::ZetaBuffer] = true;
    for (size_t rt = 0; rt < NUM_RT; ++rt) {
        dirty[Dirty::ColorBuffer0 + rt] = true;
    }
    for (const ImageViewId image_view_id : image_view_ids) {
        std::ranges::replace(render_targets.color_buffer_ids, image_view_id, ImageViewId{});
        if (render_targets.depth_buffer_id == image_view_id) {
            render_targets.depth_buffer_id = ImageViewId{};
        }
        if (last_scene_depth_view_id == image_view_id) {
            last_scene_depth_view_id = {};
        }
    }
    RemoveImageViewReferences(image_view_ids);
    RemoveFramebuffers(image_view_ids);
    for (const ImageViewId image_view_id : image_view_ids) {
        sentenced_image_view.Push(std::move(slot_image_views[image_view_id]));
        slot_image_views.erase(image_view_id);
    }
    image.image_view_ids.clear();
    image.image_view_infos.clear();
    for (size_t c : active_channel_ids) {
        auto& channel_info = channel_storage[c];

        if constexpr (ENABLE_VALIDATION) {
            std::ranges::fill(channel_info.graphics_image_view_ids, CORRUPT_ID);
            std::ranges::fill(channel_info.compute_image_view_ids, CORRUPT_ID);
        }
        channel_info.graphics_image_table.Invalidate();
        channel_info.compute_image_table.Invalidate();
    }
    has_deleted_images = true;
}

template <class P>
u64 TextureCache<P>::GetScaledImageSizeBytes(const ImageBase& image) {
    const u64 scale_up = static_cast<u64>(Settings::values.resolution_info.up_scale *
                                          Settings::values.resolution_info.up_scale);
    const u64 down_shift = static_cast<u64>(Settings::values.resolution_info.down_shift +
                                            Settings::values.resolution_info.down_shift);
    const u64 image_size_bytes =
        static_cast<u64>((std::max)(image.guest_size_bytes, image.unswizzled_size_bytes));
    const u64 tentative_size = (image_size_bytes * scale_up) >> down_shift;
    const u64 fitted_size = Common::AlignUp(tentative_size, 1024);
    return fitted_size;
}

template <class P>
void TextureCache<P>::QueueAsyncDecode(Image& image, ImageId image_id, u32 retry_count) {
    auto upload_sync = [this, &image](size_t bytes) {
        auto staging = runtime.UploadStagingBuffer(bytes);
        if (staging.mapped_span.size() < bytes && image.info.type != ImageType::Buffer &&
            image.info.type != ImageType::Linear) {
            UploadLargeImage(image);
            return;
        }
        UploadImageContents(image, staging);
        runtime.InsertUploadMemoryBarrier();
    };
    if (False(image.flags & ImageFlagBits::Converted)) {
        LOG_WARNING(HW_GPU, "Async decode called on unconverted image, falling back to synchronous upload");
        upload_sync(MapSizeBytes(image));
        return;
    }
    if (True(image.flags & ImageFlagBits::IsDecoding)) {
        return;
    }

    const size_t out_size = MapSizeBytes(image);
    const size_t est_bytes = static_cast<size_t>(image.unswizzled_size_bytes) + out_size;
    const bool is_low_ram = detail::IsLowRamTextureHost();
    const bool thermal_throttled =
        Common::ThermalGovernor::Instance().Level() >= Common::ThermalLevel::Moderate;
#ifdef __ANDROID__
    size_t max_async_decode_bytes = is_low_ram ? (48ULL * 1024 * 1024) : (256ULL * 1024 * 1024);
    size_t max_async_decode_count = is_low_ram ? 16ULL : 64ULL;
    constexpr size_t PREALLOC_STAGING_MIN_BYTES = 4ULL * 1024 * 1024;
    const size_t prealloc_staging_max_bytes =
        is_low_ram ? (8ULL * 1024 * 1024) : (32ULL * 1024 * 1024);
#else
    size_t max_async_decode_bytes = is_low_ram ? (48ULL * 1024 * 1024) : (512ULL * 1024 * 1024);
    size_t max_async_decode_count = is_low_ram ? 16ULL : 128ULL;
    constexpr size_t PREALLOC_STAGING_MIN_BYTES = 4ULL * 1024 * 1024;
    const size_t prealloc_staging_max_bytes =
        is_low_ram ? (8ULL * 1024 * 1024) : (64ULL * 1024 * 1024);
#endif
    if (thermal_throttled) {
        max_async_decode_bytes = (std::max<size_t>)(24ULL * 1024 * 1024, max_async_decode_bytes / 2);
        max_async_decode_count = (std::max<size_t>)(4ULL, max_async_decode_count / 2);
    }
    if (async_decode_pending_bytes + est_bytes > max_async_decode_bytes ||
        async_decodes.size() >= max_async_decode_count) {
        upload_sync(out_size);
        return;
    }

    LOG_DEBUG(HW_GPU, "Queuing async texture decode");

    image.flags |= ImageFlagBits::IsDecoding;
    auto decode = std::make_unique<AsyncDecodeContext<AsyncBuffer>>();
    auto* decode_ptr = decode.get();
    decode->image_id = image_id;
    decode->estimated_bytes = est_bytes;
    decode->retry_count = retry_count;

    // F-10: Pre-allocate deferred upload staging for large images so workers decode directly into
    // host-mapped staging without duplicate heap allocation or late UploadLargeImage stalls.
    std::span<u8> preallocated_span{};
    if constexpr (requires { runtime.SupportsDeferredUploadStaging(); }) {
        if (runtime.SupportsDeferredUploadStaging() && out_size >= PREALLOC_STAGING_MIN_BYTES &&
            out_size <= prealloc_staging_max_bytes) {
            auto staging = runtime.UploadStagingBuffer(out_size, true);
            if (!staging.mapped_span.empty() && staging.mapped_span.size() >= out_size) {
                preallocated_span = staging.mapped_span.subspan(0, out_size);
                decode->preallocated_staging.emplace(std::move(staging));
                decode->preallocated_size = out_size;
            }
        }
    }

    async_decode_pending_bytes += est_bytes;
    async_decodes.push_back(std::move(decode));

    std::vector<u8> local_unswizzle_data_buffer;
    try {
        local_unswizzle_data_buffer.assign(image.unswizzled_size_bytes, 0);
    } catch (const std::exception& e) {
        LOG_ERROR(HW_GPU, "Failed to allocate {} bytes for async decode ({}); scheduling retry",
                  image.unswizzled_size_bytes, e.what());
        decode_ptr->retry_needed.store(true, std::memory_order_release);
        decode_ptr->cancelled.store(true, std::memory_order_release);
        decode_ptr->complete.store(true, std::memory_order_release);
        return;
    }
    Tegra::Memory::GpuGuestMemory<u8, Tegra::Memory::GuestMemoryFlags::UnsafeRead> swizzle_data(*gpu_memory, image.gpu_addr, image.guest_size_bytes, &swizzle_data_buffer);
    auto copies = UnswizzleImage(*gpu_memory, image.gpu_addr, image.info, swizzle_data, local_unswizzle_data_buffer);

    const auto recompression = EffectiveAstcRecompression(image.info);
    const bool use_etc2_bcn = ShouldTranscodeBcnToEtc2(image.info);
    auto func = [out_size, copies, info = image.info, recompression, use_etc2_bcn,
                 input = std::move(local_unswizzle_data_buffer), preallocated_span,
                 async_decode = decode_ptr]() mutable {
        try {
            if (async_decode->cancelled.load(std::memory_order_acquire)) {
                input = {};
                std::unique_lock lock{async_decode->mutex};
                async_decode->complete = true;
                return;
            }
            std::span copies_span{copies.data(), copies.size()};
            if (!preallocated_span.empty()) {
                if (use_etc2_bcn) {
                    TranscodeBcnToEtc2Image(input, info, preallocated_span, copies_span);
                } else {
                    ConvertImage(input, info, preallocated_span, copies_span, recompression);
                }
            } else {
                async_decode->decoded_data.resize_destructive(out_size);
                if (use_etc2_bcn) {
                    TranscodeBcnToEtc2Image(input, info, async_decode->decoded_data, copies_span);
                } else {
                    ConvertImage(input, info, async_decode->decoded_data, copies_span,
                                 recompression);
                }
            }
            // Release intermediate unswizzle copy immediately once conversion completes
            input = {};

            std::unique_lock lock{async_decode->mutex};
            if (async_decode->cancelled.load(std::memory_order_acquire)) {
                async_decode->decoded_data = {};
                async_decode->complete = true;
                return;
            }
            async_decode->copies = std::move(copies);
            async_decode->complete = true;
        } catch (const std::exception& e) {
            LOG_ERROR(HW_GPU, "Async texture decode exception ({}): scheduling background retry",
                      e.what());
            input = {};
            async_decode->retry_needed.store(true, std::memory_order_release);
            async_decode->cancelled.store(true, std::memory_order_release);
            std::unique_lock lock{async_decode->mutex};
            async_decode->decoded_data = {};
            async_decode->complete = true;
        }
    };
    texture_decode_worker.QueueWork(std::move(func), Common::ThreadWorker::Priority::Background);
}

template <class P>
void TextureCache<P>::QueueAsyncUnswizzle(Image& image, ImageId image_id) {
    if (True(image.flags & ImageFlagBits::IsDecoding)) {
        return;
    }

    image.flags |= ImageFlagBits::IsDecoding;

    unswizzle_queue.push_back({
        .image_id = image_id,
        .info = image.info
    });
}

template <class P>
void TextureCache<P>::TickAsyncDecode() {
#ifdef __ANDROID__
    constexpr size_t MAX_UPLOAD_BYTES_PER_TICK = 16ULL * 1024 * 1024;
#else
    constexpr size_t MAX_UPLOAD_BYTES_PER_TICK = 32ULL * 1024 * 1024;
#endif
    constexpr u32 MAX_ASYNC_DECODE_RETRIES = 2;
    constexpr u32 MAX_STAGING_DEFER_TICKS = 4;

    size_t uploaded_bytes = 0;
    bool has_uploads{};
    boost::container::small_vector<std::pair<ImageId, u32>, 8> pending_retries;

    auto release_preallocated = [&](AsyncDecodeContext<AsyncBuffer>& ctx) {
        if constexpr (requires { runtime.SupportsDeferredUploadStaging(); }) {
            if (ctx.preallocated_staging.has_value()) {
                runtime.FreeDeferredStagingBuffer(*ctx.preallocated_staging);
                ctx.preallocated_staging.reset();
            }
        } else {
            (void)ctx;
        }
    };
    auto erase_decode = [this, &release_preallocated](auto it) {
        release_preallocated(**it);
        const size_t est = (*it)->estimated_bytes;
        async_decode_pending_bytes = (async_decode_pending_bytes > est)
                                         ? (async_decode_pending_bytes - est)
                                         : 0;
        return async_decodes.erase(it);
    };

    auto upload_decoded_per_copy = [this](Image& image,
                                          const Common::ScratchBuffer<u8>& decoded_data,
                                          const boost::container::small_vector<BufferImageCopy, 16>& copies) -> bool {
        if (copies.empty() || decoded_data.size() == 0) {
            return false;
        }
        const size_t total_size = decoded_data.size();
        for (size_t idx = 0; idx < copies.size(); ++idx) {
            BufferImageCopy single_copy = copies[idx];
            if (single_copy.buffer_offset >= total_size) {
                continue;
            }
            const size_t copy_end =
                (idx + 1 < copies.size() && copies[idx + 1].buffer_offset > single_copy.buffer_offset)
                    ? (std::min)(copies[idx + 1].buffer_offset, total_size)
                    : total_size;
            const size_t slice_bytes = (single_copy.buffer_size > 0 &&
                                        single_copy.buffer_offset + single_copy.buffer_size <= total_size)
                                           ? single_copy.buffer_size
                                           : (copy_end - single_copy.buffer_offset);
            if (slice_bytes == 0) {
                continue;
            }
            auto sub_staging = runtime.UploadStagingBuffer(slice_bytes);
            if (sub_staging.mapped_span.empty() || sub_staging.mapped_span.size() < slice_bytes) {
                return false;
            }
            std::memcpy(sub_staging.mapped_span.data(),
                        decoded_data.data() + single_copy.buffer_offset, slice_bytes);
            single_copy.buffer_offset = 0;
            single_copy.buffer_size = slice_bytes;
            image.UploadMemory(sub_staging, std::span{&single_copy, 1});
        }
        return true;
    };

    auto i = async_decodes.begin();
    while (i != async_decodes.end()) {
        auto* async_decode = i->get();
        std::unique_lock lock{async_decode->mutex};
        if (!async_decode->complete) {
            ++i;
            continue;
        }
        if (async_decode->cancelled.load(std::memory_order_acquire)) {
            const bool want_retry = async_decode->retry_needed.load(std::memory_order_acquire);
            const ImageId retry_image_id = async_decode->image_id;
            const u32 next_retry = async_decode->retry_count + 1;
            lock.unlock();
            i = erase_decode(i);
            if (want_retry) {
                Image& retry_image = slot_images[retry_image_id];
                if (True(retry_image.flags & ImageFlagBits::IsDecoding)) {
                    retry_image.flags &= ~ImageFlagBits::IsDecoding;
                    if (next_retry <= MAX_ASYNC_DECODE_RETRIES) {
                        pending_retries.emplace_back(retry_image_id, next_retry);
                    } else if (retry_image.info.type != ImageType::Buffer &&
                               retry_image.info.type != ImageType::Linear) {
                        LOG_WARNING(HW_GPU,
                                    "Async texture decode retries exhausted for {:#x}; falling back to UploadLargeImage",
                                    retry_image.gpu_addr);
                        UploadLargeImage(retry_image);
                        has_uploads = true;
                    }
                }
            }
            continue;
        }
        Image& image = slot_images[async_decode->image_id];
        if (False(image.flags & ImageFlagBits::IsDecoding)) {
            lock.unlock();
            i = erase_decode(i);
            continue;
        }
        if (has_uploads && uploaded_bytes >= MAX_UPLOAD_BYTES_PER_TICK) {
            ++i;
            continue;
        }
        if constexpr (requires { runtime.SupportsDeferredUploadStaging(); }) {
            if (async_decode->preallocated_staging.has_value()) {
                image.UploadMemory(*async_decode->preallocated_staging,
                                   FixSmallVectorADL(async_decode->copies));
                uploaded_bytes += async_decode->preallocated_size;
                image.flags &= ~ImageFlagBits::IsDecoding;
                has_uploads = true;
                lock.unlock();
                i = erase_decode(i);
                continue;
            }
        }
        auto staging = runtime.UploadStagingBuffer(MapSizeBytes(image));
        if (staging.mapped_span.empty() ||
            staging.mapped_span.size() < async_decode->decoded_data.size()) {
            if (has_uploads || async_decode->staging_defer_ticks < MAX_STAGING_DEFER_TICKS) {
                ++async_decode->staging_defer_ticks;
                ++i;
                continue;
            }
            // Try uploading already-decoded slices per copy without re-decoding on the GPU thread.
            if (upload_decoded_per_copy(image, async_decode->decoded_data, async_decode->copies)) {
                uploaded_bytes += async_decode->decoded_data.size();
                image.flags &= ~ImageFlagBits::IsDecoding;
                has_uploads = true;
                lock.unlock();
                i = erase_decode(i);
                continue;
            }
            LOG_WARNING(HW_GPU, "Async decode staging allocation insufficient ({} vs {} bytes); falling back to UploadLargeImage",
                        staging.mapped_span.size(), async_decode->decoded_data.size());
            image.flags &= ~ImageFlagBits::IsDecoding;
            lock.unlock();
            i = erase_decode(i);
            if (image.info.type != ImageType::Buffer && image.info.type != ImageType::Linear) {
                UploadLargeImage(image);
            }
            has_uploads = true;
            continue;
        }
        std::memcpy(staging.mapped_span.data(), async_decode->decoded_data.data(),
                    async_decode->decoded_data.size());
        uploaded_bytes += async_decode->decoded_data.size();
        image.UploadMemory(staging, FixSmallVectorADL(async_decode->copies));
        image.flags &= ~ImageFlagBits::IsDecoding;
        has_uploads = true;
        lock.unlock();
        i = erase_decode(i);
    }
    if (has_uploads) {
        runtime.InsertUploadMemoryBarrier();
    }
    // Re-queue transient decode failures in background after completed decodes freed heap/staging.
    for (const auto& [retry_image_id, next_retry] : pending_retries) {
        Image& retry_image = slot_images[retry_image_id];
        if (False(retry_image.flags & ImageFlagBits::IsDecoding) &&
            True(retry_image.flags & ImageFlagBits::Converted)) {
            QueueAsyncDecode(retry_image, retry_image_id, next_retry);
        }
    }
}

template <class P>
void TextureCache<P>::TickAsyncUnswizzle() {
    std::scoped_lock lock{mutex};
    if (unswizzle_queue.empty()) {
        return;
    }
    if (current_unswizzle_frame > 0) {
        current_unswizzle_frame--;
        return;
    }
    PendingUnswizzle& task = unswizzle_queue.front();
    if (!slot_images.contains(task.image_id)) {
        if (task.initialized && !task.staging_buffer.mapped_span.empty()) {
            runtime.FreeDeferredStagingBuffer(task.staging_buffer);
        }
        unswizzle_queue.pop_front();
        return;
    }
    Image& image = slot_images[task.image_id];
    if (!task.initialized) {
        task.total_size = MapSizeBytes(image);
        if (task.total_size == 0) {
            image.flags &= ~ImageFlagBits::IsDecoding;
            unswizzle_queue.pop_front();
            return;
        }
        task.staging_buffer = runtime.UploadStagingBuffer(task.total_size, true);
        const auto& info = image.info;
        const u32 stride = Common::DivCeil(info.size.width, 4u) * BytesPerBlock(info.format);
        task.bytes_per_slice = static_cast<size_t>(stride) * Common::DivCeil(info.size.height, 4u);
        task.last_submitted_offset = 0;
        task.initialized = true;
    }
    if (task.staging_buffer.mapped_span.empty() || task.staging_buffer.mapped_span.data() == nullptr ||
        task.staging_buffer.mapped_span.size() < task.total_size) {
        if (!task.staging_buffer.mapped_span.empty()) {
            runtime.FreeDeferredStagingBuffer(task.staging_buffer);
        }
        image.flags &= ~ImageFlagBits::IsDecoding;
        unswizzle_queue.pop_front();
        return;
    }
    // Read data
    if (task.current_offset < task.total_size) {
        const size_t remaining = task.total_size - task.current_offset;
        size_t copy_amount = (std::min)(swizzle_chunk_size, remaining);
        if (remaining > swizzle_chunk_size) {
            copy_amount = (copy_amount / task.bytes_per_slice) * task.bytes_per_slice;
            if (copy_amount == 0) copy_amount = task.bytes_per_slice;
        }
        gpu_memory->ReadBlock(image.gpu_addr + task.current_offset,
                              task.staging_buffer.mapped_span.data() + task.current_offset, copy_amount);
        task.current_offset += copy_amount;
    }
    const bool is_final_batch = task.current_offset >= task.total_size;
    const size_t bytes_ready = task.current_offset - task.last_submitted_offset;
    const u32 complete_slices = static_cast<u32>(bytes_ready / task.bytes_per_slice);
    if (complete_slices >= swizzle_slices_per_batch || (is_final_batch && complete_slices > 0)) {
        const u32 z_start = static_cast<u32>(task.last_submitted_offset / task.bytes_per_slice);
        const u32 slices_to_process = (std::min)(complete_slices, swizzle_slices_per_batch);
        const u32 z_count = (std::min)(slices_to_process, image.info.size.depth - z_start);
        if (z_count > 0) {
            const auto uploads = FullUploadSwizzles(task.info);
            runtime.AccelerateImageUpload(image, task.staging_buffer, FixSmallVectorADL(uploads), z_start, z_count);
            task.last_submitted_offset += (static_cast<size_t>(z_count) * task.bytes_per_slice);
        }
    }
    // Check if complete
    const u32 slices_submitted = static_cast<u32>(task.last_submitted_offset / task.bytes_per_slice);
    const bool all_slices_submitted = slices_submitted >= image.info.size.depth;
    if (is_final_batch && all_slices_submitted) {
        runtime.FreeDeferredStagingBuffer(task.staging_buffer);
        image.flags &= ~ImageFlagBits::IsDecoding;
        unswizzle_queue.pop_front();
        // Wait 4 frames to process the next entry
        current_unswizzle_frame = 4u;
    }
}

template <class P>
void TextureCache<P>::QueueAsyncSparseUpload(Image& image, ImageId image_id) {
    const ImageInfo& info = image.info;
    if (info.type == ImageType::Buffer || info.type == ImageType::Linear) {
        return;
    }
    for (auto& existing : sparse_upload_queue) {
        if (existing.image_id == image_id) {
            if (existing.inflight_slice) {
                existing.inflight_slice->cancelled.store(true, std::memory_order_release);
                existing.inflight_slice.reset();
            }
            existing.gpu_addr = image.gpu_addr;
            existing.allocation_tick = image.allocation_tick;
            existing.info = info;
            existing.level_offsets = CalculateMipLevelOffsets(info);
            existing.level_sizes = CalculateMipLevelSizes(info);
            existing.layer_stride = CalculateLayerStride(info);
            existing.next_level = 0;
            existing.next_layer = 0;
            existing.is_converted = True(image.flags & ImageFlagBits::Converted);
            existing.is_astc = VideoCore::Surface::IsPixelFormatASTC(info.format);
            return;
        }
    }
    PendingSparseUpload task{};
    task.image_id = image_id;
    task.gpu_addr = image.gpu_addr;
    task.allocation_tick = image.allocation_tick;
    task.info = info;
    task.level_offsets = CalculateMipLevelOffsets(info);
    task.level_sizes = CalculateMipLevelSizes(info);
    task.layer_stride = CalculateLayerStride(info);
    task.is_converted = True(image.flags & ImageFlagBits::Converted);
    task.is_astc = VideoCore::Surface::IsPixelFormatASTC(info.format);
    LOG_INFO(HW_GPU,
             "QueueAsyncSparseUpload: addr={:#x} {}x{}x{} fmt={} levels={} layers={} converted={}",
             image.gpu_addr, info.size.width, info.size.height, info.size.depth,
             static_cast<u32>(info.format), info.resources.levels, info.resources.layers,
             task.is_converted);
    static std::atomic<u32> queue_sparse_diag{0};
    if (queue_sparse_diag.fetch_add(1, std::memory_order_relaxed) < 32) {
        Common::Log::WriteGameDiag(
            "TEX.SPARSE",
            fmt::format("op=queue_async_sparse addr={:#x} size={:#x} fmt={} {}x{}x{} layers={} mips={} conv={}",
                        image.gpu_addr, image.guest_size_bytes, static_cast<u32>(info.format),
                        info.size.width, info.size.height, info.size.depth,
                        info.resources.layers, info.resources.levels, task.is_converted));
    }
    sparse_upload_queue.push_back(std::move(task));
}

template <class P>
void TextureCache<P>::TickAsyncSparseUpload() {
    std::scoped_lock lock{mutex};
    if (sparse_upload_queue.empty()) {
        return;
    }
#ifdef __ANDROID__
    static constexpr auto SLICE_BUDGET = std::chrono::milliseconds{4};
    static constexpr size_t MAX_SYNC_BYTES_PER_TICK = 16_MiB;
#else
    static constexpr auto SLICE_BUDGET = std::chrono::milliseconds{10};
    static constexpr size_t MAX_SYNC_BYTES_PER_TICK = 48_MiB;
#endif
    const auto start_time = std::chrono::steady_clock::now();
    size_t uploaded_bytes = 0;
    bool any_uploaded = false;
    u32 scan_steps = 0;

    while (!sparse_upload_queue.empty()) {
        if (shutting_down_async.load(std::memory_order_acquire)) {
            break;
        }
        PendingSparseUpload& task = sparse_upload_queue.front();
        if (!slot_images.contains(task.image_id)) {
            if (task.inflight_slice) {
                task.inflight_slice->cancelled.store(true, std::memory_order_release);
            }
            sparse_upload_queue.pop_front();
            continue;
        }
        Image& image = slot_images[task.image_id];
        if (image.gpu_addr != task.gpu_addr || image.allocation_tick != task.allocation_tick ||
            False(image.flags & ImageFlagBits::Unbacked)) {
            if (task.inflight_slice) {
                task.inflight_slice->cancelled.store(true, std::memory_order_release);
            }
            sparse_upload_queue.pop_front();
            continue;
        }

        const ImageInfo& info = task.info;
        const s32 num_levels = (std::min)(info.resources.levels, static_cast<s32>(MAX_MIP_LEVELS));

        if (task.inflight_slice) {
            if (!task.inflight_slice->complete.load(std::memory_order_acquire)) {
                break;
            }
            auto slice = std::move(task.inflight_slice);
            if (!slice->cancelled.load(std::memory_order_acquire) && slice->out_bytes > 0) {
                auto staging = runtime.UploadStagingBuffer(slice->out_bytes);
                if (staging.mapped_span.size() >= slice->out_bytes &&
                    slice->decoded_data.size() >= slice->out_bytes) {
                    std::memcpy(staging.mapped_span.data(), slice->decoded_data.data(),
                                slice->out_bytes);
                    image.UploadMemory(staging, std::span{&slice->copy, 1});
                    any_uploaded = true;
                    uploaded_bytes += slice->out_bytes;
                } else {
                    LOG_WARNING(HW_GPU,
                                "Async sparse slice staging insufficient ({} < {} bytes)",
                                staging.mapped_span.size(), slice->out_bytes);
                }
            }
            if (task.next_level >= num_levels) {
                sparse_upload_queue.pop_front();
                continue;
            }
            if (uploaded_bytes >= MAX_SYNC_BYTES_PER_TICK ||
                std::chrono::steady_clock::now() - start_time >= SLICE_BUDGET) {
                break;
            }
        }

        auto advance_slice = [&task, &info]() {
            ++task.next_layer;
            if (task.next_layer >= info.resources.layers) {
                task.next_layer = 0;
                ++task.next_level;
            }
        };

        bool yielded = false;
        while (task.next_level < num_levels) {
            if (shutting_down_async.load(std::memory_order_acquire)) {
                yielded = true;
                break;
            }
            const s32 level = task.next_level;
            const s32 layer = task.next_layer;
            const u64 guest_level_size = task.level_sizes[level];
            if (guest_level_size == 0) {
                advance_slice();
                continue;
            }
            const GPUVAddr slice_gpu = image.gpu_addr + task.level_offsets[level] +
                                       u64{static_cast<u32>(layer)} * task.layer_stride;
            if (Tegra::Nx2SparseUnwritten(slice_gpu, guest_level_size) ||
                gpu_memory->GetSubmappedRange(slice_gpu, guest_level_size).empty()) {
                advance_slice();
                if ((++scan_steps & 15U) == 0U &&
                    std::chrono::steady_clock::now() - start_time >= SLICE_BUDGET) {
                    yielded = true;
                    break;
                }
                continue;
            }

            Tegra::Memory::GpuGuestMemory<u8, Tegra::Memory::GuestMemoryFlags::UnsafeRead>
                slice_swizzle(*gpu_memory, slice_gpu, guest_level_size, &swizzle_data_buffer);

            bool all_zero = false;
            if (task.is_astc || !task.is_converted || True(image.flags & ImageFlagBits::Unbacked)) {
                const std::span<const u8> raw{slice_swizzle.data(), slice_swizzle.size()};
                all_zero = true;
                const size_t qwords = raw.size() / sizeof(u64);
                for (size_t q = 0; q < qwords; ++q) {
                    u64 val{};
                    std::memcpy(&val, raw.data() + q * sizeof(u64), sizeof(u64));
                    if (val != 0) {
                        all_zero = false;
                        break;
                    }
                }
                if (all_zero) {
                    for (size_t b = qwords * sizeof(u64); b < raw.size(); ++b) {
                        if (raw[b] != 0) {
                            all_zero = false;
                            break;
                        }
                    }
                }
            }
            bool sparse_strict = false;
            if constexpr (requires { runtime.IsSparseResidencyNonResidentStrict(); }) {
                sparse_strict = runtime.IsSparseResidencyNonResidentStrict();
            }
            if (all_zero && sparse_strict) {
                advance_slice();
                if (std::chrono::steady_clock::now() - start_time >= SLICE_BUDGET) {
                    yielded = true;
                    break;
                }
                continue;
            }

            const Extent3D level_size = MipSize(info.size, static_cast<u32>(level));
            const auto recompression = EffectiveAstcRecompression(info);
            const bool is_etc2_bcn = task.is_converted && ShouldTranscodeBcnToEtc2(info);
            const size_t host_bytes_per_layer =
                static_cast<size_t>(CalculateSliceUnswizzledSizeBytes(info, level));
            const size_t out_bytes_per_layer =
                (task.is_converted && !is_etc2_bcn)
                    ? static_cast<size_t>(
                          CalculateSliceConvertedSizeBytes(info, level, recompression))
                    : host_bytes_per_layer;

            if (task.is_converted && !all_zero) {
                auto slice = std::make_shared<PendingSparseSliceDecode>();
                try {
                    slice->unswizzled.resize(host_bytes_per_layer);
                } catch (const std::exception& e) {
                    LOG_WARNING(HW_GPU, "Async sparse slice buffer alloc failed ({} bytes): {}",
                                host_bytes_per_layer, e.what());
                    yielded = true;
                    break;
                }
                slice->copy = UnswizzleSlice(*gpu_memory, info, level, slice_swizzle, slice->unswizzled);
                slice->out_bytes = out_bytes_per_layer;
                task.inflight_slice = slice;
                advance_slice();
                texture_decode_worker.QueueWork(
                    [slice = std::move(slice), info, recompression, is_etc2_bcn, layer]() mutable {
                        try {
                            if (!slice->cancelled.load(std::memory_order_acquire)) {
                                slice->decoded_data.resize_destructive(slice->out_bytes);
                                if (is_etc2_bcn) {
                                    TranscodeBcnToEtc2Image(slice->unswizzled, info,
                                                            slice->decoded_data,
                                                            std::span{&slice->copy, 1});
                                } else {
                                    ConvertImage(slice->unswizzled, info,
                                                 slice->decoded_data, std::span{&slice->copy, 1},
                                                 recompression);
                                }
                                slice->copy.image_subresource.base_layer = layer;
                            }
                        } catch (const std::exception& e) {
                            LOG_ERROR(HW_GPU, "Async sparse slice decode exception: {}", e.what());
                            slice->cancelled.store(true, std::memory_order_release);
                        }
                        slice->unswizzled = {};
                        slice->complete.store(true, std::memory_order_release);
                    },
                    Common::ThreadWorker::Priority::Background);
                yielded = true;
                break;
            }

            auto staging = runtime.UploadStagingBuffer(out_bytes_per_layer);
            if (staging.mapped_span.size() < out_bytes_per_layer) {
                LOG_WARNING(HW_GPU,
                            "Async sparse staging failed ({} < {} bytes) at level={} layer={}",
                            staging.mapped_span.size(), out_bytes_per_layer, level, layer);
                yielded = true;
                break;
            }
            const std::span<u8> dst_span = staging.mapped_span.subspan(0, out_bytes_per_layer);
            BufferImageCopy copy{};
            if (all_zero) {
                std::memset(dst_span.data(), 0, dst_span.size());
                const bool align_bcn_row =
                    is_etc2_bcn ||
                    (task.is_astc && recompression != Settings::AstcRecompression::Uncompressed);
                copy = task.is_converted ? BufferImageCopy{
                                               .buffer_offset = 0,
                                               .buffer_size = out_bytes_per_layer,
                                               .buffer_row_length =
                                                   align_bcn_row
                                                       ? Common::AlignUp(level_size.width, 4U)
                                                       : level_size.width,
                                               .buffer_image_height =
                                                   align_bcn_row
                                                       ? Common::AlignUp(level_size.height, 4U)
                                                       : level_size.height,
                                               .image_subresource =
                                                   {
                                                       .base_level = level,
                                                       .base_layer = layer,
                                                       .num_layers = 1,
                                                   },
                                               .image_offset = {0, 0, 0},
                                               .image_extent = level_size,
                                           }
                                         : MakeUnswizzledSliceCopy(info, level, layer);
            } else {
                copy = UnswizzleSlice(*gpu_memory, info, level, slice_swizzle, dst_span);
                copy.image_subresource.base_layer = layer;
            }
            image.UploadMemory(staging, std::span{&copy, 1});
            any_uploaded = true;
            uploaded_bytes += out_bytes_per_layer;
            advance_slice();
            if (uploaded_bytes >= MAX_SYNC_BYTES_PER_TICK ||
                std::chrono::steady_clock::now() - start_time >= SLICE_BUDGET) {
                yielded = true;
                break;
            }
        }
        if (yielded) {
            break;
        }
        if (task.next_level >= num_levels && !task.inflight_slice) {
            sparse_upload_queue.pop_front();
        } else {
            break;
        }
    }
    if (any_uploaded) {
        runtime.InsertUploadMemoryBarrier();
    }
}

template <class P>
bool TextureCache<P>::ScaleUp(Image& image) {
    const bool has_copy = image.HasScaled();
    const bool rescaled = image.ScaleUp();
    if (!rescaled) {
        return false;
    }
    if (!has_copy) {
        const u64 scaled_bytes = GetScaledImageSizeBytes(image);
        total_used_memory += scaled_bytes;
        image_bytes += scaled_bytes;
    }
    InvalidateScale(image);
    return true;
}

template <class P>
bool TextureCache<P>::ScaleDown(Image& image) {
    const bool rescaled = image.ScaleDown();
    if (!rescaled) {
        return false;
    }
    InvalidateScale(image);
    return true;
}

template <class P>
ImageId TextureCache<P>::InsertImage(const ImageInfo& info, GPUVAddr gpu_addr,
                                     RelaxedOptions options) {
    std::optional<DAddr> cpu_addr = gpu_memory->GpuToCpuAddress(gpu_addr);
    if (!cpu_addr) {
        const auto size = CalculateGuestSizeInBytes(info);
        cpu_addr = gpu_memory->GpuToCpuAddress(gpu_addr, size);
        if (!cpu_addr) {
            auto& fake_tracker = detail::GetFakeTracker(this);
            std::optional<DAddr> reused_fake;
            if (!fake_tracker.images.empty()) {
                ForEachImageInRegionGPU(gpu_memory->GetID(), gpu_addr,
                                        (std::max<size_t>)(size, 1),
                                        [&](ImageId, Image& existing) {
                                            if (existing.cpu_addr >= ~(1ULL << 40ULL) &&
                                                existing.gpu_addr == gpu_addr) {
                                                reused_fake = existing.cpu_addr;
                                                return true;
                                            }
                                            return false;
                                        });
            }
            if (reused_fake) {
                cpu_addr = reused_fake;
            } else {
                if (fake_tracker.images.size() >= 32 || fake_tracker.total_bytes >= 128_MiB) {
                    boost::container::small_vector<std::pair<u64, ImageId>, 64> candidates;
                    for (const auto& [idx, entry] : fake_tracker.images) {
                        const ImageId id = entry.first;
                        const auto& img = slot_images[id];
                        if (img.gpu_addr == gpu_addr ||
                            True(img.flags & ImageFlagBits::IsDecoding)) {
                            continue;
                        }
                        bool is_bound_rt = (id == rt_depth_image_id);
                        if (!is_bound_rt) {
                            for (const ImageId rt_id : rt_image_id) {
                                if (rt_id == id) {
                                    is_bound_rt = true;
                                    break;
                                }
                            }
                        }
                        if (!is_bound_rt) {
                            candidates.emplace_back(img.last_frame_tick, id);
                        }
                    }
                    std::ranges::sort(candidates, [](const auto& a, const auto& b) {
                        return a.first < b.first;
                    });
                    for (const auto& [tick, evict_id] : candidates) {
                        if (fake_tracker.images.size() <= 16 && fake_tracker.total_bytes <= 64_MiB) {
                            break;
                        }
                        auto& img = slot_images[evict_id];
                        if (True(img.flags & ImageFlagBits::Tracked)) {
                            UntrackImage(img, evict_id);
                        }
                        UnregisterImage(evict_id);
                        DeleteImage(evict_id);
                    }
                }
                const u64 count = ++fake_tracker.insert_count;
                if (count <= 8 || (count % 256) == 0) {
                    LOG_WARNING(HW_GPU,
                                "TextureCache::InsertImage unmapped gpu_addr={:#x} size={:#x} "
                                "{}x{}x{} fmt={} (fake_count={}, fake_mib={}, total={})",
                                gpu_addr, size, info.size.width, info.size.height, info.size.depth,
                                static_cast<u32>(info.format), fake_tracker.images.size(),
                                fake_tracker.total_bytes >> 20, count);
                }
                const DAddr fake_addr = ~(1ULL << 40ULL) + virtual_invalid_space;
                virtual_invalid_space += Common::AlignUp(size, 32);
                cpu_addr = std::optional<DAddr>(fake_addr);
            }
        }
    }
    ASSERT_MSG(cpu_addr, "Tried to insert an image to an invalid gpu_addr={:#x}", gpu_addr);
    ImageInfo storage_info = info;
    storage_info.native_tiling = gpu_memory->UsesNativeTiling() && !info.maxwell_gob_layout;
    const ImageId image_id = JoinImages(storage_info, gpu_addr, *cpu_addr);
    const Image& image = slot_images[image_id];
    // Using "image.gpu_addr" instead of "gpu_addr" is important because it might be different
    const auto [it, is_new] = image_allocs_table.try_emplace(image.gpu_addr);
    if (is_new) {
        it->second = slot_image_allocs.insert();
    }
    slot_image_allocs[it->second].images.push_back(image_id);
    return image_id;
}

template <class P>
ImageId TextureCache<P>::JoinImages(const ImageInfo& info, GPUVAddr gpu_addr, DAddr cpu_addr) {
    ImageInfo new_info = info;
    const size_t size_bytes = CalculateGuestSizeInBytes(new_info);
    const bool broken_views = runtime.HasBrokenTextureViewFormats();
    const bool native_bgr = runtime.HasNativeBgr();
    join_overlap_ids.clear();
    join_overlaps_found.clear();
    join_left_aliased_ids.clear();
    join_right_aliased_ids.clear();
    join_ignore_textures.clear();
    join_bad_overlap_ids.clear();
    join_copies_to_do.clear();
    join_alias_indices.clear();
    const bool this_is_linear = info.type == ImageType::Linear;
    const auto region_check = [&](ImageId overlap_id, ImageBase& overlap) {
        if (True(overlap.flags & ImageFlagBits::Remapped)) {
            join_ignore_textures.insert(overlap_id);
            return;
        }
        const bool overlap_is_linear = overlap.info.type == ImageType::Linear;
        if (this_is_linear != overlap_is_linear) {
            return;
        }
        if (this_is_linear && overlap_is_linear) {
            if (info.pitch == overlap.info.pitch && gpu_addr == overlap.gpu_addr) {
                // Alias linear images with the same pitch
                join_left_aliased_ids.push_back(overlap_id);
            }
            return;
        }
        join_overlaps_found.insert(overlap_id);
        if (new_info.native_tiling != overlap.info.native_tiling && !HasGpuOwnedLayout(overlap)) {
            join_bad_overlap_ids.push_back(overlap_id);
            return;
        }
        constexpr bool strict_size = true;
        const std::optional<OverlapResult> solution = ResolveOverlap(
            new_info, gpu_addr, cpu_addr, overlap, strict_size, broken_views, native_bgr);
        if (solution) {
            gpu_addr = solution->gpu_addr;
            cpu_addr = solution->cpu_addr;
            new_info.resources = solution->resources;
            join_overlap_ids.push_back(overlap_id);
            join_copies_to_do.emplace_back(JoinCopy{false, overlap_id});
            return;
        }
        constexpr auto options = RelaxedOptions::Size | RelaxedOptions::Format;
        const ImageBase new_image_base(new_info, gpu_addr, cpu_addr);
        if (IsSubresource(new_info, overlap, gpu_addr, options, broken_views, native_bgr)) {
            join_left_aliased_ids.push_back(overlap_id);
            overlap.flags |= ImageFlagBits::Alias;
            join_copies_to_do.emplace_back(JoinCopy{true, overlap_id});
        } else if (IsSubresource(overlap.info, new_image_base, overlap.gpu_addr, options,
                                 broken_views, native_bgr)) {
            join_right_aliased_ids.push_back(overlap_id);
            overlap.flags |= ImageFlagBits::Alias;
            join_copies_to_do.emplace_back(JoinCopy{true, overlap_id});
        } else {
            join_bad_overlap_ids.push_back(overlap_id);
        }
    };
    ForEachImageInRegion(cpu_addr, size_bytes, region_check);
    const auto region_check_gpu = [&](ImageId overlap_id, ImageBase& overlap) {
        if (!join_overlaps_found.contains(overlap_id)) {
            if (True(overlap.flags & ImageFlagBits::Remapped)) {
                join_ignore_textures.insert(overlap_id);
            }
            if (overlap.gpu_addr == gpu_addr && overlap.guest_size_bytes == size_bytes &&
                new_info.native_tiling == overlap.info.native_tiling) {
                join_ignore_textures.insert(overlap_id);
            }
        }
    };
    ForEachSparseImageInRegion(channel_state->gpu_memory.GetID(), gpu_addr, size_bytes,
                               region_check_gpu);

    bool can_rescale = info.rescaleable;
    bool any_rescaled = false;
    for (const auto& copy : join_copies_to_do) {
        if (!can_rescale) {
            break;
        }
        Image& sibling = slot_images[copy.id];
        can_rescale &= ImageCanRescale(sibling);
        any_rescaled |= True(sibling.flags & ImageFlagBits::Rescaled);
    }

    can_rescale &= any_rescaled;

    if (can_rescale) {
        for (const auto& copy : join_copies_to_do) {
            Image& sibling = slot_images[copy.id];
            if (!ScaleUp(sibling)) {
                can_rescale = false;
                break;
            }
        }
    }
    if (!can_rescale) {
        for (const auto& copy : join_copies_to_do) {
            Image& sibling = slot_images[copy.id];
            ScaleDown(sibling);
        }
    }

    if constexpr (requires { runtime.UseOpaqueAstcFormat(); }) {
        constexpr size_t MaxScanBytes = 64_MiB;
        if (IsPixelFormatASTC(new_info.format) && runtime.UseOpaqueAstcFormat() &&
            EffectiveAstcRecompression(new_info) == Settings::AstcRecompression::Bc3) {
            const size_t scan_bytes = CalculateGuestSizeInBytes(new_info);
            const bool is_large_non_hud =
                scan_bytes >= 2_MiB &&
                (new_info.resources.layers >= 2 ||
                 (new_info.size.width >= 1024 && new_info.size.height >= 1024));
            if (is_large_non_hud && scan_bytes <= MaxScanBytes) {
                // Scanned where it is when it is in one piece; only copied (into the scratch
                // buffer) when the range is split.
                Tegra::Memory::GpuGuestMemory<u8, Tegra::Memory::GuestMemoryFlags::UnsafeRead>
                    scan_data(*gpu_memory, gpu_addr, scan_bytes, &astc_scan_buffer);
                new_info.astc_opaque =
                    AstcDataLooksOpaque(std::span<const u8>{scan_data.data(), scan_data.size()});
                ++(new_info.astc_opaque ? astc_opaque_images : astc_alpha_images);
            }
        }
    }

    const ImageId new_image_id = slot_images.insert(runtime, new_info, gpu_addr, cpu_addr);
    Image& new_image = slot_images[new_image_id];

    new_image.allocation_tick = frame_tick;

    if (!gpu_memory->IsContinuousRange(new_image.gpu_addr, new_image.guest_size_bytes) &&
        new_info.is_sparse) {
        new_image.flags |= ImageFlagBits::Sparse;
    }

    for (const ImageId overlap_id : join_ignore_textures) {
        Image& overlap = slot_images[overlap_id];
        if (True(overlap.flags & ImageFlagBits::GpuModified)) {
            overlap.flags &= ~ImageFlagBits::GpuModified;
        }
        if (True(overlap.flags & ImageFlagBits::Tracked)) {
            UntrackImage(overlap, overlap_id);
        }
        UnregisterImage(overlap_id);
        DeleteImage(overlap_id);
    }

    // TODO: Only upload what we need
    RefreshContents(new_image, new_image_id);

    if (can_rescale && !ScaleUp(new_image)) {
        for (const auto& copy : join_copies_to_do) {
            ScaleDown(slot_images[copy.id]);
        }
    } else if (!can_rescale) {
        ScaleDown(new_image);
    }

    std::ranges::sort(join_copies_to_do, [this](const JoinCopy& lhs, const JoinCopy& rhs) {
        const ImageBase& lhs_image = slot_images[lhs.id];
        const ImageBase& rhs_image = slot_images[rhs.id];
        return lhs_image.modification_tick < rhs_image.modification_tick;
    });

    ImageBase& new_image_base = new_image;
    for (const ImageId aliased_id : join_right_aliased_ids) {
        ImageBase& aliased = slot_images[aliased_id];
        size_t alias_index = new_image_base.aliased_images.size();
        if (!AddImageAlias(new_image_base, aliased, new_image_id, aliased_id)) {
            continue;
        }
        join_alias_indices.emplace(aliased_id, alias_index);
        new_image.flags |= ImageFlagBits::Alias;
    }
    for (const ImageId aliased_id : join_left_aliased_ids) {
        ImageBase& aliased = slot_images[aliased_id];
        size_t alias_index = new_image_base.aliased_images.size();
        if (!AddImageAlias(aliased, new_image_base, aliased_id, new_image_id)) {
            continue;
        }
        join_alias_indices.emplace(aliased_id, alias_index);
        new_image.flags |= ImageFlagBits::Alias;
    }
    for (const ImageId aliased_id : join_bad_overlap_ids) {
        ImageBase& aliased = slot_images[aliased_id];
        aliased.overlapping_images.push_back(new_image_id);
        new_image.overlapping_images.push_back(aliased_id);
        if (aliased.info.resources.levels == 1 && aliased.info.block.depth == 0 &&
            aliased.overlapping_images.size() > 1) {
            aliased.flags |= ImageFlagBits::BadOverlap;
        }
        if (new_image.info.resources.levels == 1 && new_image.info.block.depth == 0 &&
            new_image.overlapping_images.size() > 1) {
            new_image.flags |= ImageFlagBits::BadOverlap;
        }
    }

    for (const auto& copy_object : join_copies_to_do) {
        Image& overlap = slot_images[copy_object.id];
        if (copy_object.is_alias) {
            if (!overlap.IsSafeDownload()) {
                continue;
            }
            const auto alias_pointer = join_alias_indices.find(copy_object.id);
            if (alias_pointer == join_alias_indices.end()) {
                continue;
            }
            const AliasedImage& aliased = new_image.aliased_images[alias_pointer->second];
            CopyImage(new_image_id, aliased.id, aliased.copies);
            new_image.modification_tick = overlap.modification_tick;
            continue;
        }
        if (True(overlap.flags & ImageFlagBits::GpuModified)) {
            new_image.flags |= ImageFlagBits::GpuModified;
            const auto& resolution = Settings::values.resolution_info;
            const SubresourceBase base = new_image.TryFindBase(overlap.gpu_addr).value();
            const u32 up_scale = can_rescale ? resolution.up_scale : 1;
            const u32 down_shift = can_rescale ? resolution.down_shift : 0;
            auto copies = MakeShrinkImageCopies(new_info, overlap.info, base, up_scale, down_shift);
            if (overlap.info.num_samples != new_image.info.num_samples) {
                runtime.CopyImageMSAA(new_image, overlap, FixSmallVectorADL(copies));
            } else {
                runtime.CopyImage(new_image, overlap, FixSmallVectorADL(copies));
            }
            new_image.modification_tick = overlap.modification_tick;
        }
        if (True(overlap.flags & ImageFlagBits::Tracked)) {
            UntrackImage(overlap, copy_object.id);
        }
        UnregisterImage(copy_object.id);
        DeleteImage(copy_object.id);
    }

    RegisterImage(new_image_id);
    return new_image_id;
}

template <class P>
std::optional<typename TextureCache<P>::BlitImages> TextureCache<P>::GetBlitImages(
    const Tegra::Engines::Fermi2D::Surface& dst, const Tegra::Engines::Fermi2D::Surface& src,
    const Tegra::Engines::Fermi2D::Config& copy) {

    constexpr auto FIND_OPTIONS = RelaxedOptions::Samples;
    const GPUVAddr dst_addr = dst.Address();
    const GPUVAddr src_addr = src.Address();
    ImageInfo dst_info(dst);
    ImageInfo src_info(src);
    const bool can_be_depth_blit =
        dst_info.format == src_info.format && copy.filter == Tegra::Engines::Fermi2D::Filter::Point;
    ImageId dst_id;
    ImageId src_id;
    RelaxedOptions try_options = FIND_OPTIONS;
    if (can_be_depth_blit) {
        try_options |= RelaxedOptions::Format;
    }
    const bool try_padded = src_addr != dst_addr && UsePaddedTargetWidths();
    const auto find_image = [&](const ImageInfo& info, GPUVAddr addr, s32 x0, s32 x1) {
        const ImageId exact = FindImage(info, addr, try_options);
        if (exact || !try_padded || GetFormatType(info.format) != SurfaceType::ColorTexture) {
            return exact;
        }
        const u32 width = PaddedBlitWidth(info, x0, x1);
        if (width == info.size.width) {
            return ImageId{};
        }
        ImageInfo narrow = info;
        narrow.size.width = width;
        return FindImage(narrow, addr, RelaxedOptions::RequireBlockLayout);
    };
    do {
        has_deleted_images = false;
        src_id = find_image(src_info, src_addr, copy.src_x0, copy.src_x1);
        dst_id = find_image(dst_info, dst_addr, copy.dst_x0, copy.dst_x1);
        if (!copy.must_accelerate) {
            do {
                if (!src_id && !dst_id) {
                    return std::nullopt;
                }
                if (src_id && True(slot_images[src_id].flags & ImageFlagBits::GpuModified)) {
                    break;
                }
                if (dst_id && True(slot_images[dst_id].flags & ImageFlagBits::GpuModified)) {
                    break;
                }
                return std::nullopt;
            } while (false);
        }
        const ImageBase* const src_image = src_id ? &slot_images[src_id] : nullptr;
        if (src_image && src_image->info.num_samples > 1) {
            RelaxedOptions find_options{FIND_OPTIONS | RelaxedOptions::ForceBrokenViews};
            src_id = FindOrInsertImage(src_info, src_addr, find_options);
            dst_id = FindOrInsertImage(dst_info, dst_addr, find_options);
            if (has_deleted_images) {
                continue;
            }
            break;
        }
        if (can_be_depth_blit) {
            const ImageBase* const dst_image = dst_id ? &slot_images[dst_id] : nullptr;
            DeduceBlitImages(dst_info, src_info, dst_image, src_image);
            if (GetFormatType(dst_info.format) != GetFormatType(src_info.format)) {
                continue;
            }
        }
        if (!src_id) {
            src_id = InsertImage(src_info, src_addr, RelaxedOptions{});
        }
        if (!dst_id) {
            dst_id = InsertImage(dst_info, dst_addr, RelaxedOptions{});
        }
        const auto needs_slice_expansion = [](const ImageBase& img,
                                              const Tegra::Engines::Fermi2D::Surface& surf) {
            const s32 max_slices = img.info.type == ImageType::e3D
                                       ? static_cast<s32>(img.info.size.depth)
                                       : img.info.resources.layers;
            return static_cast<s32>(surf.layer) >= max_slices;
        };
        if (needs_slice_expansion(slot_images[src_id], src) ||
            needs_slice_expansion(slot_images[dst_id], dst)) {
            src_id = FindOrInsertImage(src_info, src_addr, RelaxedOptions{});
            dst_id = FindOrInsertImage(dst_info, dst_addr, RelaxedOptions{});
            if (has_deleted_images) {
                continue;
            }
        }
    } while (has_deleted_images);
    const ImageBase& src_image = slot_images[src_id];
    const ImageBase& dst_image = slot_images[dst_id];
    const bool native_bgr = runtime.HasNativeBgr();
    if (GetFormatType(dst_info.format) != GetFormatType(dst_image.info.format) ||
        GetFormatType(src_info.format) != GetFormatType(src_image.info.format) ||
        !VideoCore::Surface::IsViewCompatible(dst_info.format, dst_image.info.format, false,
                                              native_bgr) ||
        !VideoCore::Surface::IsViewCompatible(src_info.format, src_image.info.format, false,
                                              native_bgr)) {
        // Make sure the images match the expected format.
        do {
            has_deleted_images = false;
            src_id = FindOrInsertImage(src_info, src_addr, RelaxedOptions{});
            dst_id = FindOrInsertImage(dst_info, dst_addr, RelaxedOptions{});
        } while (has_deleted_images);
    }
    return {BlitImages{
        .dst_id = dst_id,
        .src_id = src_id,
        .dst_format = dst_info.format,
        .src_format = src_info.format,
    }};
}

template <class P>
ImageId TextureCache<P>::FindDMAImage(const ImageInfo& info, GPUVAddr gpu_addr) {
    std::optional<DAddr> cpu_addr = gpu_memory->GpuToCpuAddress(gpu_addr);
    if (!cpu_addr) {
        cpu_addr = gpu_memory->GpuToCpuAddress(gpu_addr, CalculateGuestSizeInBytes(info));
        if (!cpu_addr) {
            return ImageId{};
        }
    }
    ImageId image_id{};
    boost::container::small_vector<ImageId, 8> image_ids;
    const auto lambda = [&](ImageId existing_image_id, ImageBase& existing_image) {
        if (True(existing_image.flags & ImageFlagBits::Remapped)) {
            return false;
        }
        if (info.type == ImageType::Linear || existing_image.info.type == ImageType::Linear)
            [[unlikely]] {
            const bool strict_size = True(existing_image.flags & ImageFlagBits::Strong);
            const ImageInfo& existing = existing_image.info;
            if (existing_image.gpu_addr == gpu_addr && existing.type == info.type &&
                existing.pitch == info.pitch &&
                IsPitchLinearSameSize(existing, info, strict_size) &&
                IsViewCompatible(existing.format, info.format,
                                 runtime.HasBrokenTextureViewFormats(),
                                 runtime.HasNativeBgr())) {
                image_id = existing_image_id;
                image_ids.push_back(existing_image_id);
                return true;
            }
        } else if (IsSubCopy(info, existing_image, gpu_addr)) {
            image_id = existing_image_id;
            image_ids.push_back(existing_image_id);
            return true;
        }
        return false;
    };
    ForEachImageInRegion(*cpu_addr, CalculateGuestSizeInBytes(info), lambda);
    if (image_ids.size() <= 1) [[likely]] {
        return image_id;
    }
    auto image_ids_compare = [this](ImageId a, ImageId b) {
        auto& image_a = slot_images[a];
        auto& image_b = slot_images[b];
        return image_a.modification_tick < image_b.modification_tick;
    };
    return *std::ranges::max_element(image_ids, image_ids_compare);
}

template <class P>
std::pair<u32, u32> TextureCache<P>::PrepareDmaImage(ImageId dst_id, GPUVAddr base_addr,
                                                     bool mark_as_modified) {
    const auto& image = slot_images[dst_id];
    const auto base = image.TryFindBase(base_addr);
    PrepareImage(dst_id, mark_as_modified, false);
    const auto& new_image = slot_images[dst_id];
    if (Settings::values.use_lru_cache.GetValue()) {
        lru_cache.Touch(new_image.lru_index, frame_tick);
    }
    return std::make_pair(base->level, base->layer);
}

template <class P>
SamplerId TextureCache<P>::FindSampler(const TSCEntry& config, bool compute) {
    if (std::ranges::all_of(config.raw, [](u64 value) { return value == 0; })) {
        return NULL_SAMPLER_ID;
    }
    const auto [pair, is_new] = channel_state->samplers.try_emplace(config);
    if (is_new) {
        pair->second = slot_samplers.insert(runtime, config);
    }
    return pair->second;
}

template <class P>
ImageViewId TextureCache<P>::FindColorBuffer(size_t index) {
    const auto& regs = maxwell3d->regs;
    if (index >= regs.rt_control.count) {
        return ImageViewId{};
    }
    const auto& rt = regs.rt[index];
    const GPUVAddr gpu_addr = rt.Address();
    if (gpu_addr == 0) {
        return ImageViewId{};
    }
    if (rt.format == Tegra::RenderTargetFormat::NONE) {
        return ImageViewId{};
    }
    ImageInfo info(regs.rt[index], regs.anti_alias_samples_mode);
    ClipPaddedTarget(info);
    if (gpu_memory->UsesNativeTiling()) {
        Tegra::Texture::Nx2Compression::GlobalTracker().TrackRenderTarget(
            gpu_addr, gpu_memory->GetPageKind(gpu_addr), regs.color_compression_enable[index] != 0, false);
    }
    return FindRenderTargetView(info, gpu_addr);
}

template <class P>
bool TextureCache<P>::UsePaddedTargetWidths() const {
    return gpu_memory->UsesNativeTiling() &&
           Common::Compat::HasQuirk(Settings::GetCurrentProgramID(),
                                    Common::Compat::Quirk::UsePaddedTargetWidths);
}

template <class P>
void TextureCache<P>::ClipPaddedTarget(ImageInfo& info) const {
    if (!UsePaddedTargetWidths()) {
        return;
    }
    const auto& clip = maxwell3d->regs.surface_clip;
    info.size.width = PaddedTargetWidth(info, clip.x.Value() + clip.width.Value());
}

template <class P>
ImageViewId TextureCache<P>::FindDepthBuffer() {
    const auto& regs = maxwell3d->regs;
    if (!regs.zeta_enable) {
        return ImageViewId{};
    }
    const GPUVAddr gpu_addr = regs.zeta.Address();
    if (gpu_addr == 0) {
        return ImageViewId{};
    }
    ImageInfo info(regs.zeta, regs.zeta_size, regs.anti_alias_samples_mode);
    ClipPaddedTarget(info);
    if (gpu_memory->UsesNativeTiling()) {
        Tegra::Texture::Nx2Compression::GlobalTracker().TrackRenderTarget(
            gpu_addr, gpu_memory->GetPageKind(gpu_addr), regs.z_compression_enable != 0, true);
    }
    return FindRenderTargetView(info, gpu_addr);
}

template <class P>
ImageViewId TextureCache<P>::FindRenderTargetView(const ImageInfo& info, GPUVAddr gpu_addr) {
    ImageId image_id{};
    bool delete_state = has_deleted_images;
    do {
        has_deleted_images = false;
        image_id = FindOrInsertImage(info, gpu_addr);
        delete_state |= has_deleted_images;
    } while (has_deleted_images);
    has_deleted_images = delete_state;
    if (!image_id) {
        return NULL_IMAGE_VIEW_ID;
    }
    Image& image = slot_images[image_id];
    image.flags |= ImageFlagBits::RenderTarget;
    const ImageViewType view_type = RenderTargetImageViewType(info);
    SubresourceBase base;
    if (image.info.type == ImageType::Linear) {
        base = SubresourceBase{.level = 0, .layer = 0};
    } else {
        base = image.TryFindBase(gpu_addr).value();
    }
    const s32 layers = image.info.type == ImageType::e3D ? info.size.depth : info.resources.layers;
    const SubresourceRange range{
        .base = base,
        .extent = {.levels = 1, .layers = layers},
    };
    return FindOrEmplaceImageView(image_id, ImageViewInfo(view_type, info.format, range));
}

template <class P>
template <typename Func>
void TextureCache<P>::ForEachImageInRegion(DAddr cpu_addr, size_t size, Func&& func) {
    if (size == 0) {
        return;
    }
    using FuncReturn = typename std::invoke_result<Func, ImageId, Image&>::type;
    constexpr bool BOOL_BREAK = std::is_same_v<FuncReturn, bool>;
    boost::container::small_vector<ImageId, 32> images;
    boost::container::small_vector<ImageMapId, 32> maps;
    ForEachCPUPage(cpu_addr, size, [this, &images, &maps, cpu_addr, size, func](u64 page) {
        const auto it = page_table.find(page);
        if (it == page_table.end()) {
            if constexpr (BOOL_BREAK) {
                return false;
            } else {
                return;
            }
        }
        for (const ImageMapId map_id : it->second) {
            ImageMapView& map = slot_map_views[map_id];
            if (map.picked) {
                continue;
            }
            if (!map.Overlaps(cpu_addr, size)) {
                continue;
            }
            map.picked = true;
            maps.push_back(map_id);
            Image& image = slot_images[map.image_id];
            if (True(image.flags & ImageFlagBits::Picked)) {
                continue;
            }
            image.flags |= ImageFlagBits::Picked;
            images.push_back(map.image_id);
            if constexpr (BOOL_BREAK) {
                if (func(map.image_id, image)) {
                    return true;
                }
            } else {
                func(map.image_id, image);
            }
        }
        if constexpr (BOOL_BREAK) {
            return false;
        }
    });
    for (const ImageId image_id : images) {
        slot_images[image_id].flags &= ~ImageFlagBits::Picked;
    }
    for (const ImageMapId map_id : maps) {
        slot_map_views[map_id].picked = false;
    }
}

template <class P>
template <typename Func>
void TextureCache<P>::ForEachImageInRegionGPU(size_t as_id, GPUVAddr gpu_addr, size_t size,
                                              Func&& func) {
    using FuncReturn = typename std::invoke_result<Func, ImageId, Image&>::type;
    constexpr bool BOOL_BREAK = std::is_same_v<FuncReturn, bool>;
    boost::container::small_vector<ImageId, 8> images;
    auto storage_id = getStorageID(as_id);
    if (!storage_id) {
        return;
    }
    auto& gpu_page_table = gpu_page_table_storage[*storage_id * 2];
    ForEachGPUPage(gpu_addr, size,
                   [this, &gpu_page_table, &images, gpu_addr, size, func](u64 page) {
                       const auto it = gpu_page_table.find(page);
                       if (it == gpu_page_table.end()) {
                           if constexpr (BOOL_BREAK) {
                               return false;
                           } else {
                               return;
                           }
                       }
                       for (const ImageId image_id : it->second) {
                           Image& image = slot_images[image_id];
                           if (True(image.flags & ImageFlagBits::Picked)) {
                               continue;
                           }
                           if (!image.OverlapsGPU(gpu_addr, size)) {
                               continue;
                           }
                           image.flags |= ImageFlagBits::Picked;
                           images.push_back(image_id);
                           if constexpr (BOOL_BREAK) {
                               if (func(image_id, image)) {
                                   return true;
                               }
                           } else {
                               func(image_id, image);
                           }
                       }
                       if constexpr (BOOL_BREAK) {
                           return false;
                       }
                   });
    for (const ImageId image_id : images) {
        slot_images[image_id].flags &= ~ImageFlagBits::Picked;
    }
}

template <class P>
template <typename Func>
void TextureCache<P>::ForEachSparseImageInRegion(size_t as_id, GPUVAddr gpu_addr, size_t size,
                                                 Func&& func) {
    using FuncReturn = typename std::invoke_result<Func, ImageId, Image&>::type;
    constexpr bool BOOL_BREAK = std::is_same_v<FuncReturn, bool>;
    boost::container::small_vector<ImageId, 8> images;
    auto storage_id = getStorageID(as_id);
    if (!storage_id) {
        return;
    }
    auto& sparse_page_table = gpu_page_table_storage[*storage_id * 2 + 1];
    ForEachGPUPage(gpu_addr, size,
                   [this, &sparse_page_table, &images, gpu_addr, size, func](u64 page) {
                       const auto it = sparse_page_table.find(page);
                       if (it == sparse_page_table.end()) {
                           if constexpr (BOOL_BREAK) {
                               return false;
                           } else {
                               return;
                           }
                       }
                       for (const ImageId image_id : it->second) {
                           Image& image = slot_images[image_id];
                           if (True(image.flags & ImageFlagBits::Picked)) {
                               continue;
                           }
                           if (!image.OverlapsGPU(gpu_addr, size)) {
                               continue;
                           }
                           image.flags |= ImageFlagBits::Picked;
                           images.push_back(image_id);
                           if constexpr (BOOL_BREAK) {
                               if (func(image_id, image)) {
                                   return true;
                               }
                           } else {
                               func(image_id, image);
                           }
                       }
                       if constexpr (BOOL_BREAK) {
                           return false;
                       }
                   });
    for (const ImageId image_id : images) {
        slot_images[image_id].flags &= ~ImageFlagBits::Picked;
    }
}

template <class P>
template <typename Func>
void TextureCache<P>::ForEachSparseSegment(ImageBase& image, Func&& func) {
    using FuncReturn = typename std::invoke_result<Func, GPUVAddr, DAddr, size_t>::type;
    constexpr bool RETURNS_BOOL = std::is_same_v<FuncReturn, bool>;
    const auto segments = gpu_memory->GetSubmappedRange(image.gpu_addr, image.guest_size_bytes);
    for (const auto& [gpu_addr, size] : segments) {
        const std::optional<DAddr> cpu_addr = gpu_memory->GpuToCpuAddress(gpu_addr);
        if (!cpu_addr) {
            static std::atomic<u32> sparse_skip_logged{};
            if (sparse_skip_logged.fetch_add(1, std::memory_order_relaxed) < 8) {
                LOG_WARNING(HW_GPU, "Skipping sparse texture segment {:#x}+{:#x}: no device address",
                            gpu_addr, size);
                Common::Log::WriteGameDiag(
                    "TEX.SPARSE",
                    fmt::format("op=skip_unmapped_segment img={:#x} seg={:#x}+{:#x} mode={}",
                                image.gpu_addr, gpu_addr, size,
                                static_cast<u32>(
                                    Settings::values.nx2_sparse_texture_mode.GetValue())));
            }
            continue;
        }
        if constexpr (RETURNS_BOOL) {
            if (func(gpu_addr, *cpu_addr, size)) {
                break;
            }
        } else {
            func(gpu_addr, *cpu_addr, size);
        }
    }
}

template <class P>
ImageViewId TextureCache<P>::FindOrEmplaceImageView(ImageId image_id, const ImageViewInfo& info) {
    Image& image = slot_images[image_id];
    if (const ImageViewId image_view_id = image.FindView(info); image_view_id) {
        if constexpr (requires(typename P::ImageView& v, Image& img) { v.SyncWithImage(img); }) {
            slot_image_views[image_view_id].SyncWithImage(image);
        }
        return image_view_id;
    }
    const ImageViewId image_view_id = slot_image_views.insert(runtime, info, image_id, image, slot_images);
    image.InsertView(info, image_view_id);
    return image_view_id;
}

template <class P>
u64 TextureCache<P>::ImageMemoryBytes(const ImageBase& image) const {
    if (True(image.flags & ImageFlagBits::Unbacked)) {
        if constexpr (requires { static_cast<const typename P::Image&>(image).SparseCommittedBytes(); }) {
            return static_cast<const typename P::Image&>(image).SparseCommittedBytes();
        }
        return 0;
    }
    u64 tentative_size = (std::max)(image.guest_size_bytes, image.unswizzled_size_bytes);
    if ((IsPixelFormatASTC(image.info.format) &&
         True(image.flags & ImageFlagBits::AcceleratedUpload)) ||
        True(image.flags & ImageFlagBits::Converted)) {
        tentative_size = TranscodedAstcSize(tentative_size, image.info.format);
    }
    return Common::AlignUp(tentative_size, 1024);
}

template <class P>
void TextureCache<P>::RegisterImage(ImageId image_id) {
    ImageBase& image = slot_images[image_id];
    ASSERT_MSG(False(image.flags & ImageFlagBits::Registered),
               "Trying to register an already registered image");
    image.flags |= ImageFlagBits::Registered;
    const u64 mem_bytes = ImageMemoryBytes(image);
    image.registered_memory_bytes = mem_bytes;
    total_used_memory += mem_bytes;
    image_bytes += mem_bytes;
    if (image.cpu_addr >= ~(1ULL << 40ULL)) {
        auto& fake_tracker = detail::GetFakeTracker(this);
        fake_tracker.images.insert_or_assign(image_id.index, std::pair{image_id, mem_bytes});
        fake_tracker.total_bytes += mem_bytes;
    }
    image.lru_index = lru_cache.Insert(image_id, frame_tick);
    image.last_frame_tick = frame_tick;

    ForEachGPUPage(image.gpu_addr, image.guest_size_bytes, [this, image_id](u64 page) {
        (*channel_state->gpu_page_table)[page].push_back(image_id);
    });
    if (False(image.flags & ImageFlagBits::Sparse)) {
        auto map_id =
            slot_map_views.insert(image.gpu_addr, image.cpu_addr, image.guest_size_bytes, image_id);
        ForEachCPUPage(image.cpu_addr, image.guest_size_bytes,
                       [this, map_id](u64 page) { page_table[page].push_back(map_id); });
        image.map_view_id = map_id;
        return;
    }
    boost::container::small_vector<ImageViewId, 16> sparse_maps;
    ForEachSparseSegment(
        image, [this, image_id, &sparse_maps](GPUVAddr gpu_addr, DAddr cpu_addr, size_t size) {
            auto map_id = slot_map_views.insert(gpu_addr, cpu_addr, size, image_id);
            ForEachCPUPage(cpu_addr, size,
                           [this, map_id](u64 page) { page_table[page].push_back(map_id); });
            sparse_maps.push_back(map_id);
        });
    sparse_views.emplace(image_id, std::move(sparse_maps));
    ForEachGPUPage(image.gpu_addr, image.guest_size_bytes, [this, image_id](u64 page) {
        (*channel_state->sparse_page_table)[page].push_back(image_id);
    });
}

template <class P>
void TextureCache<P>::UnregisterImage(ImageId image_id) {
    Image& image = slot_images[image_id];
    ASSERT_MSG(True(image.flags & ImageFlagBits::Registered),
               "Trying to unregister an already registered image");
    image.flags &= ~ImageFlagBits::Registered;
    image.flags &= ~ImageFlagBits::BadOverlap;
    if (image.cpu_addr >= ~(1ULL << 40ULL)) {
        auto& fake_tracker = detail::GetFakeTracker(this);
        if (const auto it = fake_tracker.images.find(image_id.index); it != fake_tracker.images.end()) {
            const u64 tracked_bytes = it->second.second;
            fake_tracker.total_bytes = (fake_tracker.total_bytes > tracked_bytes)
                                           ? (fake_tracker.total_bytes - tracked_bytes)
                                           : 0ULL;
            fake_tracker.images.erase(it);
        }
    }
    lru_cache.Free(image.lru_index);
    const auto& clear_page_table =
        [image_id](u64 page, ankerl::unordered_dense::map<u64, std::vector<ImageId>, Common::IdentityHash<u64>>& selected_page_table) {
            const auto page_it = selected_page_table.find(page);
            if (page_it == selected_page_table.end()) {
                ASSERT_MSG(false, "Unregistering unregistered page={:#x}", page << YUZU_PAGEBITS);
                return;
            }
            std::vector<ImageId>& image_ids = page_it->second;
            const auto vector_it = std::ranges::find(image_ids, image_id);
            if (vector_it == image_ids.end()) {
                ASSERT_MSG(false, "Unregistering unregistered image in page={:#x}",
                           page << YUZU_PAGEBITS);
                return;
            }
            *vector_it = image_ids.back();
            image_ids.pop_back();
        };
    ForEachGPUPage(image.gpu_addr, image.guest_size_bytes, [this, &clear_page_table](u64 page) {
        clear_page_table(page, (*channel_state->gpu_page_table));
    });
    if (False(image.flags & ImageFlagBits::Sparse)) {
        const auto map_id = image.map_view_id;
        ForEachCPUPage(image.cpu_addr, image.guest_size_bytes, [this, map_id](u64 page) {
            const auto page_it = page_table.find(page);
            if (page_it == page_table.end()) {
                ASSERT_MSG(false, "Unregistering unregistered page={:#x}", page << YUZU_PAGEBITS);
                return;
            }
            std::vector<ImageMapId>& image_map_ids = page_it->second;
            const auto vector_it = std::ranges::find(image_map_ids, map_id);
            if (vector_it == image_map_ids.end()) {
                ASSERT_MSG(false, "Unregistering unregistered image in page={:#x}",
                           page << YUZU_PAGEBITS);
                return;
            }
            *vector_it = image_map_ids.back();
            image_map_ids.pop_back();
        });
        slot_map_views.erase(map_id);
        return;
    }
    ForEachGPUPage(image.gpu_addr, image.guest_size_bytes, [this, &clear_page_table](u64 page) {
        clear_page_table(page, (*channel_state->sparse_page_table));
    });
    auto it = sparse_views.find(image_id);
    ASSERT(it != sparse_views.end());
    auto& sparse_maps = it->second;
    for (auto& map_view_id : sparse_maps) {
        const auto& map_range = slot_map_views[map_view_id];
        const DAddr cpu_addr = map_range.cpu_addr;
        const std::size_t size = map_range.size;
        ForEachCPUPage(cpu_addr, size, [this, image_id](u64 page) {
            const auto page_it = page_table.find(page);
            if (page_it == page_table.end()) {
                ASSERT_MSG(false, "Unregistering unregistered page={:#x}", page << YUZU_PAGEBITS);
                return;
            }
            std::vector<ImageMapId>& image_map_ids = page_it->second;
            size_t idx = 0;
            while (idx < image_map_ids.size()) {
                ImageMapView& map = slot_map_views[image_map_ids[idx]];
                if (map.image_id != image_id) {
                    ++idx;
                    continue;
                }
                if (!map.picked) {
                    map.picked = true;
                }
                image_map_ids[idx] = image_map_ids.back();
                image_map_ids.pop_back();
            }
        });
        slot_map_views.erase(map_view_id);
    }
    sparse_views.erase(it);
}

template <class P>
void TextureCache<P>::TrackImage(ImageBase& image, ImageId image_id) {
    ASSERT(False(image.flags & ImageFlagBits::Tracked));
    image.flags |= ImageFlagBits::Tracked;
    if (False(image.flags & ImageFlagBits::Sparse)) {
        if (image.cpu_addr < ~(1ULL << 40)) {
            device_memory.UpdatePagesCachedCount(image.cpu_addr, image.guest_size_bytes, 1);
        }
        return;
    }
    if (True(image.flags & ImageFlagBits::Registered)) {
        auto it = sparse_views.find(image_id);
        ASSERT(it != sparse_views.end());
        auto& sparse_maps = it->second;
        for (auto& map_view_id : sparse_maps) {
            const auto& map = slot_map_views[map_view_id];
            const DAddr cpu_addr = map.cpu_addr;
            const std::size_t size = map.size;
            device_memory.UpdatePagesCachedCount(cpu_addr, size, 1);
        }
        return;
    }
    ForEachSparseSegment(image,
                         [this]([[maybe_unused]] GPUVAddr gpu_addr, DAddr cpu_addr, size_t size) {
                             device_memory.UpdatePagesCachedCount(cpu_addr, size, 1);
                         });
}

template <class P>
void TextureCache<P>::UntrackImage(ImageBase& image, ImageId image_id) {
    ASSERT(True(image.flags & ImageFlagBits::Tracked));
    image.flags &= ~ImageFlagBits::Tracked;
    if (False(image.flags & ImageFlagBits::Sparse)) {
        if (image.cpu_addr < ~(1ULL << 40)) {
            device_memory.UpdatePagesCachedCount(image.cpu_addr, image.guest_size_bytes, -1);
        }
        return;
    }
    ASSERT(True(image.flags & ImageFlagBits::Registered));
    auto it = sparse_views.find(image_id);
    ASSERT(it != sparse_views.end());
    auto& sparse_maps = it->second;
    for (auto& map_view_id : sparse_maps) {
        const auto& map = slot_map_views[map_view_id];
        const DAddr cpu_addr = map.cpu_addr;
        const std::size_t size = map.size;
        device_memory.UpdatePagesCachedCount(cpu_addr, size, -1);
    }
}

template <class P>
void TextureCache<P>::DeleteImage(ImageId image_id, bool immediate_delete) {
    ImageBase& image = slot_images[image_id];
    if (True(image.flags & ImageFlagBits::IsDecoding)) {
        for (auto& decode : async_decodes) {
            if (decode && decode->image_id == image_id) {
                decode->retry_needed.store(false, std::memory_order_release);
                decode->cancelled.store(true, std::memory_order_release);
            }
        }
        image.flags &= ~ImageFlagBits::IsDecoding;
    }
    {
        std::scoped_lock lock{mutex};
        std::erase_if(unswizzle_queue, [this, image_id](PendingUnswizzle& task) {
            if (task.image_id != image_id) return false;
            if (task.initialized && !task.staging_buffer.mapped_span.empty()) {
                runtime.FreeDeferredStagingBuffer(task.staging_buffer);
            }
            return true;
        });
    }
    const auto sub_sat = [](u64& value, u64 delta) { value = (value > delta) ? (value - delta) : 0ULL; };
    if (image.HasScaled()) {
        const u64 scaled_bytes = GetScaledImageSizeBytes(image);
        sub_sat(total_used_memory, scaled_bytes);
        sub_sat(image_bytes, scaled_bytes);
    }
    const u64 mem_bytes = image.registered_memory_bytes;
    sub_sat(total_used_memory, mem_bytes);
    sub_sat(image_bytes, mem_bytes);
    const GPUVAddr gpu_addr = image.gpu_addr;
    if (gpu_memory != nullptr && gpu_memory->UsesNativeTiling()) {
        Tegra::Texture::Nx2Compression::GlobalTracker().Erase(gpu_addr);
    }
    const auto alloc_it = image_allocs_table.find(gpu_addr);
    if (alloc_it == image_allocs_table.end()) {
        ASSERT_MSG(false, "Trying to delete an image alloc that does not exist in address {:#x}", gpu_addr);
        return;
    }
    const ImageAllocId alloc_id = alloc_it->second;
    std::vector<ImageId>& alloc_images = slot_image_allocs[alloc_id].images;
    const auto alloc_image_it = std::ranges::find(alloc_images, image_id);
    if (alloc_image_it == alloc_images.end()) {
        ASSERT_MSG(false, "Trying to delete an image that does not exist"); return;
    }
    ASSERT_MSG(False(image.flags & ImageFlagBits::Tracked), "Image was not untracked");
    ASSERT_MSG(False(image.flags & ImageFlagBits::Registered), "Image was not unregistered");
    // Mark render targets as dirty
    auto& dirty = maxwell3d->dirty.flags;
    dirty[Dirty::RenderTargets] = true;
    dirty[Dirty::ZetaBuffer] = true;
    for (size_t rt = 0; rt < NUM_RT; ++rt) { dirty[Dirty::ColorBuffer0 + rt] = true; }
    const std::span<const ImageViewId> image_view_ids = image.image_view_ids;
    for (const ImageViewId image_view_id : image_view_ids) {
        std::ranges::replace(render_targets.color_buffer_ids, image_view_id, ImageViewId{});
        if (render_targets.depth_buffer_id == image_view_id) render_targets.depth_buffer_id = ImageViewId{};
        if (last_scene_depth_view_id == image_view_id) last_scene_depth_view_id = {};
    }
    RemoveImageViewReferences(image_view_ids);
    RemoveFramebuffers(image_view_ids);
    for (const AliasedImage& alias : image.aliased_images) {
        ImageBase& other_image = slot_images[alias.id];
        [[maybe_unused]] const size_t num_removed_aliases = std::erase_if(
            other_image.aliased_images, [image_id](const AliasedImage& other_alias) { return other_alias.id == image_id; });
        other_image.CheckAliasState();
        ASSERT_MSG(num_removed_aliases == 1, "Invalid number of removed aliases: {}", num_removed_aliases);
    }
    for (const ImageId overlap_id : image.overlapping_images) {
        ImageBase& other_image = slot_images[overlap_id];
        [[maybe_unused]] const size_t num_removed_overlaps = std::erase_if(
            other_image.overlapping_images, [image_id](const ImageId other_overlap_id) { return other_overlap_id == image_id; });
        other_image.CheckBadOverlapState();
        ASSERT_MSG(num_removed_overlaps == 1, "Invalid number of removed overlapps: {}", num_removed_overlaps);
    }
    for (const ImageViewId image_view_id : image_view_ids) {
        if (!immediate_delete) {
            sentenced_image_view.Push(std::move(slot_image_views[image_view_id]));
        }
        slot_image_views.erase(image_view_id);
    }
    if (!immediate_delete) {
        sentenced_images.Push(std::move(slot_images[image_id]));
    }
    slot_images.erase(image_id);

    alloc_images.erase(alloc_image_it);
    if (alloc_images.empty()) {
        image_allocs_table.erase(alloc_it);
    }
    for (size_t c : active_channel_ids) {
        auto& channel_info = channel_storage[c];
        if constexpr (ENABLE_VALIDATION) {
            std::ranges::fill(channel_info.graphics_image_view_ids, CORRUPT_ID);
            std::ranges::fill(channel_info.compute_image_view_ids, CORRUPT_ID);
        }
        channel_info.graphics_image_table.Invalidate();
        channel_info.compute_image_table.Invalidate();
    }
    has_deleted_images = true;
}

template <class P>
void TextureCache<P>::RemoveImageViewReferences(std::span<const ImageViewId> removed_views) {
    if (last_scene_depth_view_id &&
        std::ranges::find(removed_views, last_scene_depth_view_id) != removed_views.end()) {
        last_scene_depth_view_id = {};
    }
    for (size_t c : active_channel_ids) {
        auto& channel_info = channel_storage[c];
        auto it = channel_info.image_views.begin();
        while (it != channel_info.image_views.end()) {
            const auto found = std::ranges::find(removed_views, it->second);
            if (found != removed_views.end()) {
                it = channel_info.image_views.erase(it);
            } else {
                ++it;
            }
        }
    }
}

template <class P>
void TextureCache<P>::RemoveFramebuffers(std::span<const ImageViewId> removed_views) {
    auto it = framebuffers.begin();
    while (it != framebuffers.end()) {
        if (it->first.Contains(removed_views)) {
            auto framebuffer_id = it->second;
            ASSERT(framebuffer_id);
            if (framebuffer_id == last_framebuffer_id) {
                last_framebuffer_id = {};
                last_framebuffer_serial = 0;
            }
            sentenced_framebuffers.Push(std::move(slot_framebuffers[framebuffer_id]));
            it = framebuffers.erase(it);
        } else {
            ++it;
        }
    }
}

template <class P>
void TextureCache<P>::MarkModification(ImageBase& image) noexcept {
    const bool first_modification = False(image.flags & ImageFlagBits::EverGpuModified);
    image.flags |= ImageFlagBits::GpuModified | ImageFlagBits::EverGpuModified;
    image.storage_written_levels = 0;
    image.modification_tick = ++modification_tick;
    if (image.first_written_frame == 0) {
        image.first_written_frame = frame_tick > 0 ? frame_tick : 1;
    }
    if (first_modification && VideoCore::Nx2IsActive()) [[unlikely]] {
        if (image.cpu_addr != 0) {
            Tegra::Nx2MarkGpuWritten(image.cpu_addr, image.guest_size_bytes);
        }
        Tegra::Nx2SparseMarkWritten(image.gpu_addr, image.guest_size_bytes);
    }
}

template <class P>
void TextureCache<P>::SynchronizeAliases(ImageId image_id) {
    boost::container::small_vector<const AliasedImage*, 8> aliased_images;
    Image& image = slot_images[image_id];
    bool any_rescaled = True(image.flags & ImageFlagBits::Rescaled);
    bool any_modified = True(image.flags & ImageFlagBits::GpuModified);
    u64 most_recent_tick = image.modification_tick;
    for (const AliasedImage& aliased : image.aliased_images) {
        ImageBase& aliased_image = slot_images[aliased.id];
        if (image.modification_tick < aliased_image.modification_tick) {
            most_recent_tick = (std::max)(most_recent_tick, aliased_image.modification_tick);
            aliased_images.push_back(&aliased);
            any_rescaled |= True(aliased_image.flags & ImageFlagBits::Rescaled);
            any_modified |= True(aliased_image.flags & ImageFlagBits::GpuModified);
        }
    }
    if (aliased_images.empty()) {
        return;
    }
    bool can_rescale = ImageCanRescale(image);
    if (any_rescaled) {
        if (can_rescale) {
            can_rescale = ScaleUp(image);
        } else {
            ScaleDown(image);
        }
    }
    image.modification_tick = most_recent_tick;
    if (any_modified) {
        const bool first_mod = False(image.flags & ImageFlagBits::EverGpuModified);
        image.flags |= ImageFlagBits::GpuModified | ImageFlagBits::EverGpuModified;
        if (first_mod && VideoCore::Nx2IsActive()) [[unlikely]] {
            if (image.cpu_addr != 0) {
                Tegra::Nx2MarkGpuWritten(image.cpu_addr, image.guest_size_bytes);
            }
            Tegra::Nx2SparseMarkWritten(image.gpu_addr, image.guest_size_bytes);
        }
    }
    std::ranges::sort(aliased_images, [this](const AliasedImage* lhs, const AliasedImage* rhs) {
        const ImageBase& lhs_image = slot_images[lhs->id];
        const ImageBase& rhs_image = slot_images[rhs->id];
        return lhs_image.modification_tick < rhs_image.modification_tick;
    });
    const auto& resolution = Settings::values.resolution_info;
    for (const AliasedImage* const aliased : aliased_images) {
        if (!resolution.active || !any_rescaled) {
            CopyImage(image_id, aliased->id, aliased->copies);
            continue;
        }
        Image& aliased_image = slot_images[aliased->id];
        if (!can_rescale) {
            ScaleDown(aliased_image);
            CopyImage(image_id, aliased->id, aliased->copies);
            continue;
        }
        if (!ScaleUp(aliased_image)) {
            ScaleDown(image);
            can_rescale = false;
        }
        CopyImage(image_id, aliased->id, aliased->copies);
    }
}

template <class P>
void TextureCache<P>::PrepareImage(ImageId image_id, bool is_modification, bool invalidate) {
    Image& image = slot_images[image_id];
    if (!invalidate && !is_modification && False(image.flags & ImageFlagBits::CpuModified) &&
        True(image.flags & ImageFlagBits::Tracked) && image.aliased_images.empty() &&
        image.last_frame_tick == frame_tick) [[likely]] {
        return;
    }
    if (invalidate) {
        image.flags &= ~(ImageFlagBits::CpuModified | ImageFlagBits::GpuModified);
        if (False(image.flags & ImageFlagBits::Tracked)) {
            TrackImage(image, image_id);
        }
    } else {
        RefreshContents(image, image_id);
        if constexpr (requires(typename P::ImageView& v, Image& img) { v.SyncWithImage(img); }) {
            for (const ImageViewId view_id : image.image_view_ids) {
                slot_image_views[view_id].SyncWithImage(image);
            }
        }
        if (!image.aliased_images.empty()) {
            SynchronizeAliases(image_id);
        }
    }
    if (is_modification) {
        if (True(image.flags & ImageFlagBits::UnwrittenSparse) &&
            False(image.flags & ImageFlagBits::Remapped)) {
            LOG_WARNING(HW_GPU, "GPU write into unwritten sparse image {:#x}; replacing it",
                        image.gpu_addr);
            Common::Log::WriteGameDiag(
                "TEX.SPARSE",
                fmt::format("op=promote_gpu_write addr={:#x} size={:#x} mode={}",
                            image.gpu_addr, image.guest_size_bytes,
                            static_cast<u32>(Settings::values.nx2_sparse_texture_mode.GetValue())));
            Tegra::Nx2SparseMarkWritten(image.gpu_addr, image.guest_size_bytes);
            image.flags &= ~ImageFlagBits::UnwrittenSparse;
            image.flags |= ImageFlagBits::CpuModified | ImageFlagBits::Remapped;
        }
        MarkModification(image);
    }
    if (image.last_frame_tick != frame_tick) [[unlikely]] {
        if (Settings::values.use_lru_cache.GetValue()) {
            lru_cache.Touch(image.lru_index, frame_tick);
        }
        image.generation = 0; // Promoted to Generation 0 (Active)
        image.last_frame_tick = frame_tick;
    }
}

template <class P>
void TextureCache<P>::PrepareImageView(ImageViewId image_view_id, bool is_modification,
                                       bool invalidate) {
    if (!image_view_id) {
        return;
    }
    const ImageViewBase& image_view = slot_image_views[image_view_id];
    if (image_view.IsBuffer()) {
        return;
    }
    PrepareImage(image_view.image_id, is_modification, invalidate);
}

template <class P>
void TextureCache<P>::CopyImage(ImageId dst_id, ImageId src_id, std::vector<ImageCopy> copies) {
    Image& dst = slot_images[dst_id];
    Image& src = slot_images[src_id];
    bool src_rescaled = True(src.flags & ImageFlagBits::Rescaled);
    bool dst_rescaled = True(dst.flags & ImageFlagBits::Rescaled);
    if (src_rescaled && !dst_rescaled) {
        if (ImageCanRescale(dst) && ScaleUp(dst)) {
            dst_rescaled = True(dst.flags & ImageFlagBits::Rescaled);
        }
        if (!dst_rescaled) {
            ScaleDown(src);
            src_rescaled = false;
        }
    } else if (!src_rescaled && dst_rescaled) {
        if (ImageCanRescale(src) && ScaleUp(src)) {
            src_rescaled = True(src.flags & ImageFlagBits::Rescaled);
        }
        if (!src_rescaled) {
            ScaleDown(dst);
            dst_rescaled = false;
        }
    }
    const bool is_rescaled = src_rescaled && dst_rescaled;
    if (is_rescaled) {
        const bool both_2d{src.info.type == ImageType::e2D && dst.info.type == ImageType::e2D};
        const auto& resolution = Settings::values.resolution_info;
        for (auto& copy : copies) {
            copy.src_offset.x = resolution.ScaleUp(copy.src_offset.x);
            copy.dst_offset.x = resolution.ScaleUp(copy.dst_offset.x);
            copy.extent.width = resolution.ScaleUp(copy.extent.width);
            if (both_2d) {
                copy.src_offset.y = resolution.ScaleUp(copy.src_offset.y);
                copy.dst_offset.y = resolution.ScaleUp(copy.dst_offset.y);
                copy.extent.height = resolution.ScaleUp(copy.extent.height);
            }
        }
    }
    const auto dst_format_type = GetFormatType(dst.info.format);
    const auto src_format_type = GetFormatType(src.info.format);
    if (src_format_type == dst_format_type) {
        if constexpr (HAS_EMULATED_COPIES) {
            if (!runtime.CanImageBeCopied(dst, src)) {
                return runtime.EmulateCopyImage(dst, src, copies);
            }
        }
        return runtime.CopyImage(dst, src, copies);
    }
    if (dst.info.type == ImageType::Buffer || src.info.type == ImageType::Buffer) {
        static std::atomic<u32> logged_buffer_pairs{0};
        const u32 pair_bit = 1U << ((static_cast<u32>(dst.info.type) * 5U +
                                     static_cast<u32>(src.info.type)) &
                                    31U);
        if ((logged_buffer_pairs.fetch_or(pair_bit, std::memory_order_relaxed) & pair_bit) == 0) {
            LOG_WARNING(HW_GPU, "Unimplemented buffer image conversion: dst={} src={}",
                        static_cast<int>(dst.info.type), static_cast<int>(src.info.type));
        }
        return;
    }
    const bool both_2d_like =
        (dst.info.type == ImageType::e2D || dst.info.type == ImageType::Linear) &&
        (src.info.type == ImageType::e2D || src.info.type == ImageType::Linear);
    if (!both_2d_like || runtime.ShouldReinterpret(dst, src)) {
        return runtime.ReinterpretImage(dst, src, copies);
    }
    for (const ImageCopy& copy : copies) {
        if (copy.dst_subresource.num_layers != 1 || copy.src_subresource.num_layers != 1 ||
            copy.src_offset != Offset3D{} || copy.dst_offset != Offset3D{}) {
            static std::atomic<u32> copy_subresource_warns{0};
            if (copy_subresource_warns.fetch_add(1, std::memory_order_relaxed) < 16) {
                LOG_WARNING(HW_GPU, "Unsupported copy subresource or offset in conversion");
            }
        }

        const SubresourceBase dst_base{
            .level = copy.dst_subresource.base_level,
            .layer = copy.dst_subresource.base_layer,
        };
        const SubresourceBase src_base{
            .level = copy.src_subresource.base_level,
            .layer = copy.src_subresource.base_layer,
        };
        const SubresourceExtent dst_extent{.levels = 1, .layers = 1};
        const SubresourceExtent src_extent{.levels = 1, .layers = 1};
        const SubresourceRange dst_range{.base = dst_base, .extent = dst_extent};
        const SubresourceRange src_range{.base = src_base, .extent = src_extent};
        PixelFormat dst_format = dst.info.format;
        if (GetFormatType(src.info.format) == SurfaceType::DepthStencil &&
            GetFormatType(dst_format) == SurfaceType::ColorTexture &&
            BytesPerBlock(dst_format) == 4) {
            dst_format = PixelFormat::A8B8G8R8_UNORM;
        }
        const ImageViewInfo dst_view_info(ImageViewType::e2D, dst_format, dst_range);
        const ImageViewInfo src_view_info(ImageViewType::e2D, src.info.format, src_range);
        const auto [dst_framebuffer_id, dst_view_id] = RenderTargetFromImage(dst_id, dst_view_info);
        Framebuffer* const dst_framebuffer = &slot_framebuffers[dst_framebuffer_id];
        const ImageViewId src_view_id = FindOrEmplaceImageView(src_id, src_view_info);
        ImageView& dst_view = slot_image_views[dst_view_id];
        ImageView& src_view = slot_image_views[src_view_id];
        [[maybe_unused]] const Extent3D expected_size{
            .width = (std::min)(dst_view.size.width, src_view.size.width),
            .height = (std::min)(dst_view.size.height, src_view.size.height),
            .depth = (std::min)(dst_view.size.depth, src_view.size.depth),
        };
        const Extent3D scaled_extent = [is_rescaled, expected_size]() {
            if (!is_rescaled) {
                return expected_size;
            }
            const auto& resolution = Settings::values.resolution_info;
            return Extent3D{
                .width = resolution.ScaleUp(expected_size.width),
                .height = resolution.ScaleUp(expected_size.height),
                .depth = expected_size.depth,
            };
        }();
        if (copy.extent != scaled_extent) {
            LOG_WARNING(HW_GPU, "Mismatch copy extent vs scaled extent in conversion");
        }

        runtime.ConvertImage(dst_framebuffer, dst_view, src_view);
    }
}

template <class P>
void TextureCache<P>::BindRenderTarget(ImageViewId* old_id, ImageViewId new_id) {
    if (*old_id == new_id) {
        return;
    }
    if (new_id) {
        const ImageViewBase& old_view = slot_image_views[new_id];
        if (True(old_view.flags & ImageViewFlagBits::PreemtiveDownload)) {
            const PendingDownload new_download{true, 0, old_view.image_id};
            uncommitted_downloads.emplace_back(new_download);
        }
    }
    *old_id = new_id;
}

template <class P>
std::pair<FramebufferId, ImageViewId> TextureCache<P>::RenderTargetFromImage(
    ImageId image_id, const ImageViewInfo& view_info) {
    const ImageViewId view_id = FindOrEmplaceImageView(image_id, view_info);
    const ImageBase& image = slot_images[image_id];
    const bool is_rescaled = True(image.flags & ImageFlagBits::Rescaled);
    const bool is_color = GetFormatType(image.info.format) == SurfaceType::ColorTexture;
    const ImageViewId color_view_id = is_color ? view_id : ImageViewId{};
    const ImageViewId depth_view_id = is_color ? ImageViewId{} : view_id;
    Extent3D extent = MipSize(image.info.size, view_info.range.base.level);
    if (is_rescaled) {
        const auto& resolution = Settings::values.resolution_info;
        extent.width = resolution.ScaleUp(extent.width);
        if (image.info.type == ImageType::e2D) {
            extent.height = resolution.ScaleUp(extent.height);
        }
    }
    const u32 num_samples = image.info.num_samples;
    const auto [samples_x, samples_y] = SamplesLog2(num_samples);
    const FramebufferId framebuffer_id = GetFramebufferId(RenderTargets{
        .color_buffer_ids = {color_view_id},
        .depth_buffer_id = depth_view_id,
        .size = {extent.width >> samples_x, extent.height >> samples_y},
        .is_rescaled = is_rescaled,
    });
    return {framebuffer_id, view_id};
}

template <class P>
bool TextureCache<P>::IsFullClear(ImageViewId id, u32 slot) {
    if (!id) {
        return true;
    }
    const ImageViewBase& image_view = slot_image_views[id];
    const ImageBase& image = slot_images[image_view.image_id];
    const Extent3D size = image_view.size;
    const auto& regs = maxwell3d->regs;
    const auto& scissor = regs.scissor_test[0];
    if (image.info.resources.levels > 1 || image.info.resources.layers > 1 ||
        image.info.type == ImageType::e3D) {
        return false;
    }
    if (VideoCore::Nx2IsActive() &&
        (!ClearWritesFirstLayer(regs, clear_layer_count) ||
         !ClearWritesTarget(regs, image.info.format, image_view.gpu_addr, slot))) {
        return false;
    }
    if (regs.clear_control.use_scissor == 0) {
        return true;
    }
    return scissor.min_x == 0 && scissor.min_y == 0 && scissor.max_x >= size.width &&
           scissor.max_y >= size.height;
}

template <class P>
void TextureCache<P>::CreateChannel(struct Tegra::Control::ChannelState& channel) {
    VideoCommon::ChannelSetupCaches<TextureCacheChannelInfo>::CreateChannel(channel);
    const auto it = channel_map.find(channel.bind_id);
    auto* this_state = &channel_storage[it->second];
    const auto& this_as_ref = address_spaces[channel.memory_manager->GetID()];
    this_state->gpu_page_table = &gpu_page_table_storage[this_as_ref.storage_id * 2];
    this_state->sparse_page_table = &gpu_page_table_storage[this_as_ref.storage_id * 2 + 1];
}

/// Bind a channel for execution.
template <class P>
void TextureCache<P>::OnGPUASRegister([[maybe_unused]] size_t map_id) {
    gpu_page_table_storage.emplace_back();
    gpu_page_table_storage.emplace_back();
}

template <class P>
void TextureCache<P>::DiscardGpuModifiedImages() {
    std::scoped_lock lock{mutex};
    for (auto [image_id, image] : slot_images) {
        if (!image_id || image_id == NULL_IMAGE_ID || image_id == CORRUPT_ID) {
            continue;
        }
        if (True(image->flags & ImageFlagBits::GpuModified)) {
            image->flags &= ~ImageFlagBits::GpuModified;
            image->flags |= ImageFlagBits::CpuModified;
        }
    }
}

} // namespace VideoCommon
