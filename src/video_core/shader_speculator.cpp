// SPDX-FileCopyrightText: Copyright 2026 STORM EDEN Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include "common/logging.h"
#include "common/scope_exit.h"
#include "video_core/shader_speculator.h"
#include "video_core/textures/workers.h"

namespace VideoCore {

ShaderSpeculator::ShaderSpeculator() = default;

ShaderSpeculator::~ShaderSpeculator() {
    Shutdown();
}

void ShaderSpeculator::Initialize(u64 title_id) {
    Shutdown();
    std::unique_lock lock(mutex);
    current_title_id = title_id;
    is_running.store(true, std::memory_order_release);
    profile_map.clear();
    compiled_hashes.clear();
    building_hashes.clear();
    compilation_queue.clear();
    compiler_callback = {};
    precompiled_counter = 0;

    // G-04: Share the unified background worker pool instead of spawning a dedicated thread pool.
    LOG_INFO(Render_Vulkan, "ShaderSpeculator: Initialized for Title ID {:016X} (unified background pool)",
             title_id);
}

void ShaderSpeculator::Shutdown() {
    {
        std::unique_lock lock(mutex);
        if (!is_running.load(std::memory_order_acquire) &&
            in_flight_tasks.load(std::memory_order_acquire) == 0) {
            return;
        }
        is_running.store(false, std::memory_order_release);
        compilation_queue.clear();
        building_hashes.clear();
        done_cv.wait(lock, [this] {
            return in_flight_tasks.load(std::memory_order_acquire) == 0;
        });
        compiler_callback = {};
    }
}

void ShaderSpeculator::RecordShaderExecution(u64 shader_hash, u32 stage_mask, bool is_compute) {
    if (shader_hash == 0) {
        return;
    }
    std::unique_lock lock(mutex);
    auto& record = profile_map[shader_hash];
    record.shader_hash = shader_hash;
    record.stage_mask = stage_mask;
    record.is_compute = is_compute;
    record.execution_count++;
}

void ShaderSpeculator::LaunchSpeculativePrecompilation(
    const std::function<void(u64, u32, bool)>& compile_callback) {
    size_t queued_now = 0;
    {
        std::unique_lock lock(mutex);
        if (!is_running.load(std::memory_order_acquire)) {
            return;
        }
        compiler_callback = compile_callback;

        // Sort recorded permutations by execution frequency
        std::vector<ShaderPermutationRecord> sorted_records;
        sorted_records.reserve(profile_map.size());
        for (const auto& [hash, record] : profile_map) {
            if (compiled_hashes.find(hash) == compiled_hashes.end() &&
                building_hashes.find(hash) == building_hashes.end()) {
                sorted_records.push_back(record);
            }
        }

        std::sort(sorted_records.begin(), sorted_records.end(),
                  [](const ShaderPermutationRecord& a, const ShaderPermutationRecord& b) {
                      return a.execution_count > b.execution_count;
                  });

        for (const auto& record : sorted_records) {
            compilation_queue.push_back(record);
            building_hashes.insert(record.shader_hash);
            ++queued_now;
        }

        LOG_INFO(Render_Vulkan, "ShaderSpeculator: Queued {} speculative shaders on unified background pool",
                 compilation_queue.size());
    }

    if (queued_now == 0) {
        return;
    }

    auto& shared_workers = Tegra::Texture::GetThreadWorkers();
    in_flight_tasks.fetch_add(static_cast<u32>(queued_now), std::memory_order_acq_rel);
    for (size_t i = 0; i < queued_now; ++i) {
        shared_workers.QueueWork([this] { ProcessNextPendingTask(); },
                                 Common::ThreadWorker::Priority::Background);
    }
}

bool ShaderSpeculator::ShouldUseFallbackPipeline(u64 shader_hash) const {
    std::unique_lock lock(mutex);
    return compiled_hashes.find(shader_hash) == compiled_hashes.end();
}

void ShaderSpeculator::MarkCompilationComplete(u64 shader_hash) {
    std::unique_lock lock(mutex);
    compiled_hashes.insert(shader_hash);
    building_hashes.erase(shader_hash);
    precompiled_counter++;
}

size_t ShaderSpeculator::GetTrackedShaderCount() const {
    std::unique_lock lock(mutex);
    return profile_map.size();
}

size_t ShaderSpeculator::GetPrecompiledCount() const {
    return precompiled_counter.load();
}

size_t ShaderSpeculator::GetPendingQueueSize() const {
    std::unique_lock lock(mutex);
    return compilation_queue.size();
}

void ShaderSpeculator::ProcessNextPendingTask() {
    SCOPE_EXIT {
        if (in_flight_tasks.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            std::scoped_lock lock(mutex);
            done_cv.notify_all();
        }
    };

    ShaderPermutationRecord item{};
    std::function<void(u64, u32, bool)> callback;
    {
        std::unique_lock lock(mutex);
        if (!is_running.load(std::memory_order_acquire) || compilation_queue.empty()) {
            return;
        }
        item = compilation_queue.front();
        compilation_queue.pop_front();
        callback = compiler_callback;
    }

    if (callback) {
        try {
            callback(item.shader_hash, item.stage_mask, item.is_compute);
        } catch (const std::exception& e) {
            LOG_ERROR(Render_Vulkan,
                      "ShaderSpeculator: Exception during speculative compilation of hash {:016X}: {}",
                      item.shader_hash, e.what());
        } catch (...) {
            LOG_ERROR(Render_Vulkan, "ShaderSpeculator: Exception occurred during speculative compilation of hash {:016X}",
                      item.shader_hash);
        }
    }

    MarkCompilationComplete(item.shader_hash);
}

} // namespace VideoCore
