// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "video_core/renderer_vulkan/vk_indirect_draw_batcher.h"

#include <cstring>

#include "common/settings.h"
#include "video_core/renderer_vulkan/vk_graphics_pipeline.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_staging_buffer_pool.h"
#include "video_core/vulkan_common/vulkan_device.h"

namespace Vulkan {

bool IndirectDrawBatcher::TryEnqueueIndexed(GraphicsPipeline* pipeline, u64 descriptor_epoch,
                                            u64 rp_tick, const VkDrawIndexedIndirectCommand& cmd,
                                            Scheduler& scheduler, StagingBufferPool& staging_pool,
                                            const Device& device) {
    if (!Settings::values.use_indirect_draw_batching.GetValue() || pipeline == nullptr) {
        Flush(scheduler, staging_pool, device);
        return false;
    }
    if (!Matches(BatchMode::Indexed, pipeline, descriptor_epoch, rp_tick) ||
        indexed_cmds.size() >= MAX_BATCH_DRAWS) {
        Flush(scheduler, staging_pool, device);
        mode = BatchMode::Indexed;
        cur_pipeline = pipeline;
        cur_descriptor_epoch = descriptor_epoch;
        cur_rp_tick = rp_tick;
    }
    indexed_cmds.push_back(cmd);
    return true;
}

bool IndirectDrawBatcher::TryEnqueueNonIndexed(GraphicsPipeline* pipeline, u64 descriptor_epoch,
                                               u64 rp_tick, const VkDrawIndirectCommand& cmd,
                                               Scheduler& scheduler,
                                               StagingBufferPool& staging_pool,
                                               const Device& device) {
    if (!Settings::values.use_indirect_draw_batching.GetValue() || pipeline == nullptr) {
        Flush(scheduler, staging_pool, device);
        return false;
    }
    if (!Matches(BatchMode::NonIndexed, pipeline, descriptor_epoch, rp_tick) ||
        non_indexed_cmds.size() >= MAX_BATCH_DRAWS) {
        Flush(scheduler, staging_pool, device);
        mode = BatchMode::NonIndexed;
        cur_pipeline = pipeline;
        cur_descriptor_epoch = descriptor_epoch;
        cur_rp_tick = rp_tick;
    }
    non_indexed_cmds.push_back(cmd);
    return true;
}

bool IndirectDrawBatcher::TryEnqueueMesh(GraphicsPipeline* pipeline, u64 descriptor_epoch,
                                         u64 rp_tick,
                                         const VkDrawMeshTasksIndirectCommandEXT& cmd,
                                         Scheduler& scheduler, StagingBufferPool& staging_pool,
                                         const Device& device) {
    if (!Settings::values.use_indirect_draw_batching.GetValue() || pipeline == nullptr ||
        !device.IsExtMeshShaderSupported()) {
        Flush(scheduler, staging_pool, device);
        return false;
    }
    if (!Matches(BatchMode::Mesh, pipeline, descriptor_epoch, rp_tick) ||
        mesh_cmds.size() >= MAX_BATCH_DRAWS) {
        Flush(scheduler, staging_pool, device);
        mode = BatchMode::Mesh;
        cur_pipeline = pipeline;
        cur_descriptor_epoch = descriptor_epoch;
        cur_rp_tick = rp_tick;
    }
    mesh_cmds.push_back(cmd);
    return true;
}

void IndirectDrawBatcher::Flush(Scheduler& scheduler, StagingBufferPool& staging_pool,
                                const Device& device) {
    if (mode == BatchMode::None) {
        return;
    }
    const BatchMode active_mode = mode;
    GraphicsPipeline* const pipeline = cur_pipeline;
    mode = BatchMode::None;
    cur_pipeline = nullptr;

    if (active_mode == BatchMode::Indexed) {
        const u32 count = static_cast<u32>(indexed_cmds.size());
        if (count == 0) {
            return;
        }
        if (count == 1) {
            const auto cmd = indexed_cmds.front();
            indexed_cmds.clear();
            scheduler.Record([pipeline, cmd](vk::CommandBuffer cmdbuf) {
                if (pipeline && pipeline->IsBound()) {
                    cmdbuf.DrawIndexed(cmd.indexCount, cmd.instanceCount, cmd.firstIndex,
                                       cmd.vertexOffset, cmd.firstInstance);
                }
            });
            return;
        }
        const size_t data_bytes = indexed_cmds.size() * sizeof(VkDrawIndexedIndirectCommand);
        const size_t total_bytes = 16U + data_bytes;
        const auto staging = staging_pool.TryRequestFastUpload(total_bytes);
        if (!staging || staging->buffer == VK_NULL_HANDLE ||
            staging->mapped_span.size() < total_bytes) {
            std::vector<VkDrawIndexedIndirectCommand> fallback_cmds;
            fallback_cmds.swap(indexed_cmds);
            scheduler.Record([pipeline, cmds = std::move(fallback_cmds)](vk::CommandBuffer cmdbuf) {
                if (!pipeline || !pipeline->IsBound()) {
                    return;
                }
                for (const auto& cmd : cmds) {
                    cmdbuf.DrawIndexed(cmd.indexCount, cmd.instanceCount, cmd.firstIndex,
                                       cmd.vertexOffset, cmd.firstInstance);
                }
            });
            return;
        }
        std::memcpy(staging->mapped_span.data(), &count, sizeof(u32));
        std::memcpy(staging->mapped_span.data() + 16U, indexed_cmds.data(), data_bytes);
        indexed_cmds.clear();
        merged_draws.fetch_add(count, std::memory_order_relaxed);
        submitted_batches.fetch_add(1U, std::memory_order_relaxed);
        scheduler.Record([pipeline, buf = staging->buffer, off = staging->offset,
                          count](vk::CommandBuffer cmdbuf) {
            if (!pipeline || !pipeline->IsBound()) {
                return;
            }
            if (cmdbuf.HasDrawIndirectCount()) {
                cmdbuf.DrawIndexedIndirectCount(buf, off + 16U, buf, off, count,
                                                sizeof(VkDrawIndexedIndirectCommand));
            } else {
                cmdbuf.DrawIndexedIndirect(buf, off + 16U, count,
                                           sizeof(VkDrawIndexedIndirectCommand));
            }
        });
        return;
    }

    if (active_mode == BatchMode::NonIndexed) {
        const u32 count = static_cast<u32>(non_indexed_cmds.size());
        if (count == 0) {
            return;
        }
        if (count == 1) {
            const auto cmd = non_indexed_cmds.front();
            non_indexed_cmds.clear();
            scheduler.Record([pipeline, cmd](vk::CommandBuffer cmdbuf) {
                if (pipeline && pipeline->IsBound()) {
                    cmdbuf.Draw(cmd.vertexCount, cmd.instanceCount, cmd.firstVertex,
                                cmd.firstInstance);
                }
            });
            return;
        }
        const size_t data_bytes = non_indexed_cmds.size() * sizeof(VkDrawIndirectCommand);
        const size_t total_bytes = 16U + data_bytes;
        const auto staging = staging_pool.TryRequestFastUpload(total_bytes);
        if (!staging || staging->buffer == VK_NULL_HANDLE ||
            staging->mapped_span.size() < total_bytes) {
            std::vector<VkDrawIndirectCommand> fallback_cmds;
            fallback_cmds.swap(non_indexed_cmds);
            scheduler.Record([pipeline, cmds = std::move(fallback_cmds)](vk::CommandBuffer cmdbuf) {
                if (!pipeline || !pipeline->IsBound()) {
                    return;
                }
                for (const auto& cmd : cmds) {
                    cmdbuf.Draw(cmd.vertexCount, cmd.instanceCount, cmd.firstVertex,
                                cmd.firstInstance);
                }
            });
            return;
        }
        std::memcpy(staging->mapped_span.data(), &count, sizeof(u32));
        std::memcpy(staging->mapped_span.data() + 16U, non_indexed_cmds.data(), data_bytes);
        non_indexed_cmds.clear();
        merged_draws.fetch_add(count, std::memory_order_relaxed);
        submitted_batches.fetch_add(1U, std::memory_order_relaxed);
        scheduler.Record([pipeline, buf = staging->buffer, off = staging->offset,
                          count](vk::CommandBuffer cmdbuf) {
            if (!pipeline || !pipeline->IsBound()) {
                return;
            }
            if (cmdbuf.HasDrawIndirectCount()) {
                cmdbuf.DrawIndirectCount(buf, off + 16U, buf, off, count,
                                         sizeof(VkDrawIndirectCommand));
            } else {
                cmdbuf.DrawIndirect(buf, off + 16U, count, sizeof(VkDrawIndirectCommand));
            }
        });
        return;
    }

    if (active_mode == BatchMode::Mesh) {
        const u32 count = static_cast<u32>(mesh_cmds.size());
        if (count == 0) {
            return;
        }
        if (count == 1) {
            const auto cmd = mesh_cmds.front();
            mesh_cmds.clear();
            scheduler.Record([pipeline, cmd](vk::CommandBuffer cmdbuf) {
                if (pipeline && pipeline->IsBound()) {
                    cmdbuf.DrawMeshTasksEXT(cmd.groupCountX, cmd.groupCountY, cmd.groupCountZ);
                }
            });
            return;
        }
        const size_t data_bytes = mesh_cmds.size() * sizeof(VkDrawMeshTasksIndirectCommandEXT);
        const size_t total_bytes = 16U + data_bytes;
        const auto staging = staging_pool.TryRequestFastUpload(total_bytes);
        std::vector<VkDrawMeshTasksIndirectCommandEXT> fallback_cmds;
        fallback_cmds.swap(mesh_cmds);
        if (!staging || staging->buffer == VK_NULL_HANDLE ||
            staging->mapped_span.size() < total_bytes) {
            scheduler.Record([pipeline, cmds = std::move(fallback_cmds)](vk::CommandBuffer cmdbuf) {
                if (!pipeline || !pipeline->IsBound()) {
                    return;
                }
                for (const auto& cmd : cmds) {
                    cmdbuf.DrawMeshTasksEXT(cmd.groupCountX, cmd.groupCountY, cmd.groupCountZ);
                }
            });
            return;
        }
        std::memcpy(staging->mapped_span.data(), &count, sizeof(u32));
        std::memcpy(staging->mapped_span.data() + 16U, fallback_cmds.data(), data_bytes);
        merged_draws.fetch_add(count, std::memory_order_relaxed);
        submitted_batches.fetch_add(1U, std::memory_order_relaxed);
        scheduler.Record([pipeline, buf = staging->buffer, off = staging->offset, count,
                          fallback_cmds = std::move(fallback_cmds)](vk::CommandBuffer cmdbuf) {
            if (!pipeline || !pipeline->IsBound()) {
                return;
            }
            if (cmdbuf.HasDrawMeshTasksIndirectCount()) {
                cmdbuf.DrawMeshTasksIndirectCountEXT(buf, off + 16U, buf, off, count,
                                                     sizeof(VkDrawMeshTasksIndirectCommandEXT));
            } else if (cmdbuf.HasDrawMeshTasksIndirect()) {
                cmdbuf.DrawMeshTasksIndirectEXT(buf, off + 16U, count,
                                                sizeof(VkDrawMeshTasksIndirectCommandEXT));
            } else {
                for (const auto& cmd : fallback_cmds) {
                    cmdbuf.DrawMeshTasksEXT(cmd.groupCountX, cmd.groupCountY, cmd.groupCountZ);
                }
            }
        });
    }
}

} // namespace Vulkan
