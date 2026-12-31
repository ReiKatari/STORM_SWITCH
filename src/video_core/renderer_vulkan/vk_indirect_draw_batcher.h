// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <vector>

#include "common/common_types.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {

class Device;
class GraphicsPipeline;
class Scheduler;
class StagingBufferPool;

/// Host-side draw batcher that merges consecutive compatible draw calls into a single
/// vkCmdDrawIndexedIndirectCount / vkCmdDrawIndirectCount / vkCmdDrawMeshTasksIndirectEXT.
class IndirectDrawBatcher {
public:
    static constexpr size_t MAX_BATCH_DRAWS = 256U;

    bool TryEnqueueIndexed(GraphicsPipeline* pipeline, u64 descriptor_epoch, u64 rp_tick,
                           const VkDrawIndexedIndirectCommand& cmd, Scheduler& scheduler,
                           StagingBufferPool& staging_pool, const Device& device);

    bool TryEnqueueNonIndexed(GraphicsPipeline* pipeline, u64 descriptor_epoch, u64 rp_tick,
                              const VkDrawIndirectCommand& cmd, Scheduler& scheduler,
                              StagingBufferPool& staging_pool, const Device& device);

    bool TryEnqueueMesh(GraphicsPipeline* pipeline, u64 descriptor_epoch, u64 rp_tick,
                        const VkDrawMeshTasksIndirectCommandEXT& cmd, Scheduler& scheduler,
                        StagingBufferPool& staging_pool, const Device& device);

    void Flush(Scheduler& scheduler, StagingBufferPool& staging_pool, const Device& device);

    [[nodiscard]] bool Empty() const noexcept { return mode == BatchMode::None; }
    [[nodiscard]] u64 MergedDrawCount() const noexcept {
        return merged_draws.load(std::memory_order_relaxed);
    }
    [[nodiscard]] u64 SubmittedBatchCount() const noexcept {
        return submitted_batches.load(std::memory_order_relaxed);
    }

private:
    enum class BatchMode : u8 { None = 0, Indexed = 1, NonIndexed = 2, Mesh = 3 };

    bool Matches(BatchMode target_mode, GraphicsPipeline* pipeline, u64 descriptor_epoch,
                 u64 rp_tick) const noexcept {
        return mode == target_mode && cur_pipeline == pipeline &&
               cur_descriptor_epoch == descriptor_epoch && cur_rp_tick == rp_tick;
    }

    BatchMode mode{BatchMode::None};
    GraphicsPipeline* cur_pipeline{};
    u64 cur_descriptor_epoch{};
    u64 cur_rp_tick{};
    std::vector<VkDrawIndexedIndirectCommand> indexed_cmds;
    std::vector<VkDrawIndirectCommand> non_indexed_cmds;
    std::vector<VkDrawMeshTasksIndirectCommandEXT> mesh_cmds;
    std::atomic<u64> merged_draws{0};
    std::atomic<u64> submitted_batches{0};
};

} // namespace Vulkan
