// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <variant>
#include <boost/container/static_vector.hpp>

#include "common/assert.h"
#include "common/logging.h"
#include "common/memory_detect.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_update_descriptor.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {

namespace {
[[nodiscard]] bool IsLowRamDescriptorHost(const Device& device) noexcept {
    if (device.IsLowRamAndroid()) {
        return true;
    }
    const u64 host_ram = Common::GetMemInfo().TotalPhysicalMemory;
    return host_ram > 0 && host_ram <= (4608ULL * 1024ULL * 1024ULL);
}
} // Anonymous namespace

size_t UpdateDescriptorQueue::GuestFramePayloadSize(const Device& device) noexcept {
    return IsLowRamDescriptorHost(device) ? LOW_RAM_GUEST_FRAME_PAYLOAD_SIZE
                                          : GUEST_FRAME_PAYLOAD_SIZE;
}

size_t UpdateDescriptorQueue::ComputeFramePayloadSize(const Device& device) noexcept {
    return IsLowRamDescriptorHost(device) ? LOW_RAM_COMPUTE_FRAME_PAYLOAD_SIZE
                                          : COMPUTE_FRAME_PAYLOAD_SIZE;
}

UpdateDescriptorQueue::UpdateDescriptorQueue(const Device& device_, size_t frame_payload_size_,
                                             bool supports_descriptor_buffer_)
    : device{device_}, frame_payload_size{frame_payload_size_},
      supports_descriptor_buffer{supports_descriptor_buffer_} {
    for (auto& slot : frame_slots) {
        slot.chunks.push_back(std::make_unique<DescriptorUpdateEntry[]>(frame_payload_size));
        slot.chunk_index = 0;
        slot.quiet_frames = 0;
    }
    payload_start = frame_slots[0].chunks[0].get();
    payload_cursor = payload_start;
}

UpdateDescriptorQueue::~UpdateDescriptorQueue() = default;

void UpdateDescriptorQueue::TickFrame() {
    const u32 trim_quiet_frames = IsLowRamDescriptorHost(device) ? 30U : 120U;
    auto& prev_slot = frame_slots[frame_index];
    if (prev_slot.chunk_index == 0 && prev_slot.chunks.size() > 1) {
        if (++prev_slot.quiet_frames >= trim_quiet_frames) {
            prev_slot.chunks.resize(1);
            prev_slot.quiet_frames = 0;
        }
    } else if (prev_slot.chunk_index > 0) {
        prev_slot.quiet_frames = 0;
    }
    if (++frame_index >= FRAMES_IN_FLIGHT) {
        frame_index = 0;
    }
    auto& slot = frame_slots[frame_index];
    slot.chunk_index = 0;
    payload_start = slot.chunks[0].get();
    payload_cursor = payload_start;
}

void UpdateDescriptorQueue::Acquire(Scheduler& scheduler, size_t required_entries,
                                    bool use_descriptor_buffer_) {
    use_descriptor_buffer = supports_descriptor_buffer && use_descriptor_buffer_;
    static constexpr size_t DEFAULT_REQUIRED_ENTRIES = 0x400;
    const size_t reserve = required_entries > 0 ? required_entries : DEFAULT_REQUIRED_ENTRIES;
    ASSERT_MSG(reserve < frame_payload_size, "Descriptor reservation {} >= frame capacity {}",
               reserve, frame_payload_size);
    const size_t used = static_cast<size_t>(std::distance(payload_start, payload_cursor));
    if (used + reserve >= frame_payload_size) {
        auto& slot = frame_slots[frame_index];
        if (slot.chunk_index + 1 < MAX_CHUNKS_PER_FRAME) {
            ++slot.chunk_index;
            if (slot.chunk_index >= slot.chunks.size()) {
                slot.chunks.push_back(
                    std::make_unique<DescriptorUpdateEntry[]>(frame_payload_size));
                LOG_DEBUG(Render_Vulkan,
                          "Expanded descriptor update slot {} to {} chunk(s) ({} entries each)",
                          frame_index, slot.chunks.size(), frame_payload_size);
            }
            slot.quiet_frames = 0;
            payload_start = slot.chunks[slot.chunk_index].get();
            payload_cursor = payload_start;
        } else {
            LOG_WARNING(Render_Vulkan,
                        "Payload overflow at max chunks (used={}, reserve={}, capacity={}, chunks={})",
                        used, reserve, frame_payload_size, slot.chunks.size());
            scheduler.WaitWorker();
            slot.chunk_index = 0;
            payload_start = slot.chunks[0].get();
            payload_cursor = payload_start;
        }
    }
    upload_start = payload_cursor;
    resource_signature = RESOURCE_SIGNATURE_SEED;
}

} // namespace Vulkan
