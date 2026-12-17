// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstring>

#include "common/assert.h"
#include "common/common_types.h"
#include <limits>
#include "common/logging.h"
#include "common/settings.h"
#include "core/hle/service/nvdrv/devices/ioctl_serialization.h"
#include "core/hle/service/nvdrv/devices/nx2_stub_device.h"
#include "core/core.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/service/nvdrv/core/container.h"
#include "core/hle/service/nvdrv/core/nvmap.h"
#include "core/hle/service/nvdrv/core/syncpoint_manager.h"
#include "core/hle/service/nvdrv/devices/nvhost_nvdec_common.h"
#include "core/memory.h"
#include "video_core/host1x/host1x.h"
#include "video_core/memory_manager.h"
#include "video_core/renderer_base.h"

namespace Service::Nvidia::Devices {

namespace {
// Copies count amount of type T from the input vector into the dst vector.
// Returns the number of bytes written into dst.
template <typename T>
std::size_t SliceVectors(std::span<const u8> input, std::vector<T>& dst, std::size_t count,
                         std::size_t offset) {
    if (dst.empty()) {
        return 0;
    }
    const size_t bytes_copied = count * sizeof(T);
    if (input.size() < offset + bytes_copied) {
        return 0;
    }
    std::memcpy(dst.data(), input.data() + offset, bytes_copied);
    return bytes_copied;
}

// Writes the data in src to an offset into the dst vector. The offset is specified in bytes
// Returns the number of bytes written into dst.
template <typename T>
std::size_t WriteVectors(std::span<u8> dst, const std::vector<T>& src, std::size_t offset) {
    if (src.empty()) {
        return 0;
    }
    const size_t bytes_copied = src.size() * sizeof(T);
    if (dst.size() < offset + bytes_copied) {
        return 0;
    }
    std::memcpy(dst.data() + offset, src.data(), bytes_copied);
    return bytes_copied;
}
} // Anonymous namespace

nvhost_nvdec_common::nvhost_nvdec_common(Core::System& system_, NvCore::Container& core_,
                                         NvCore::ChannelType channel_type_)
    : nvdevice{system_}, host1x{system_.Host1x()}, core{core_},
      syncpoint_manager{core.GetSyncpointManager()}, nvmap{core.GetNvMapFile()},
      channel_type{channel_type_} {
    auto& syncpts_accumulated = core.Host1xDeviceFile().syncpts_accumulated;
    if (syncpts_accumulated.empty()) {
        channel_syncpoint = syncpoint_manager.AllocateSyncpoint(false);
    } else {
        channel_syncpoint = syncpts_accumulated.front();
        syncpts_accumulated.pop_front();
    }
}

nvhost_nvdec_common::~nvhost_nvdec_common() {
    core.Host1xDeviceFile().syncpts_accumulated.push_back(channel_syncpoint);
}

NvResult nvhost_nvdec_common::SetNVMAPfd(IoctlSetNvmapFD& params) {
    LOG_DEBUG(Service_NVDRV, "called, fd={}", params.nvmap_fd);

    nvmap_fd = params.nvmap_fd;
    return NvResult::Success;
}

NvResult nvhost_nvdec_common::Submit(IoctlSubmit& params, std::span<u8> data, DeviceFD fd) {
    LOG_DEBUG(Service_NVDRV, "called NVDEC Submit, cmd_buffer_count={}", params.cmd_buffer_count);
    if (!host1x.ValidFd(fd)) {
        LOG_ERROR(Service_NVDRV, "No host1x device for fd {}: submit refused", fd);
        return NvResult::BadParameter;
    }

    // Instantiate param buffers
    std::vector<CommandBuffer> command_buffers(params.cmd_buffer_count);
    std::vector<Reloc> relocs(params.relocation_count);
    std::vector<u32> reloc_shifts(params.relocation_count);
    std::vector<SyncptIncr> syncpt_increments(params.syncpoint_count);
    std::vector<u32> fence_thresholds(params.fence_count);

    // Slice input into their respective buffers
    std::size_t offset = 0;
    offset += SliceVectors(data, command_buffers, params.cmd_buffer_count, offset);
    offset += SliceVectors(data, relocs, params.relocation_count, offset);
    offset += SliceVectors(data, reloc_shifts, params.relocation_count, offset);
    offset += SliceVectors(data, syncpt_increments, params.syncpoint_count, offset);
    offset += SliceVectors(data, fence_thresholds, params.fence_count, offset);

    auto* session = core.GetSession(sessions[fd]);

    for (const SyncptIncr& syncpt_incr : syncpt_increments) {
        if (syncpt_incr.id >= MaxSyncPoints) {
            LOG_ERROR(Service_NVDRV, "Submit refused: syncpoint {} past max syncpoints", syncpt_incr.id);
            return NvResult::BadParameter;
        }
    }

    for (std::size_t i = 0; i < syncpt_increments.size(); i++) {
        const SyncptIncr& syncpt_incr = syncpt_increments[i];
        const u32 threshold =
            syncpoint_manager.IncrementSyncpointMaxExt(syncpt_incr.id, syncpt_incr.increments);
        if (i < fence_thresholds.size()) {
            fence_thresholds[i] = threshold;
        }
    }

    const bool is_nx2 = g_nx2_driver || Settings::IsCurrentProgramSwitch2();
    for (const auto& cmd_buffer : command_buffers) {
        if (cmd_buffer.memory_id == 0 || cmd_buffer.word_count <= 0) {
            continue;
        }
        const auto object = nvmap.GetHandle(cmd_buffer.memory_id);
        if (!object || !session || !session->process) {
            LOG_ERROR(Service_NVDRV, "Submit failed: invalid nvmap handle {} or session",
                      cmd_buffer.memory_id);
            return NvResult::InvalidState;
        }
        Core::Memory::CpuGuestMemory<Tegra::ChCommandHeader,
                                     Core::Memory::GuestMemoryFlags::SafeRead>
            cmdlist(session->process->GetMemory(), object->address + cmd_buffer.offset,
                    cmd_buffer.word_count);
        if (is_nx2 && channel_type == NvCore::ChannelType::NvDec) {
            // Inspect Switch 2 NVDEC streams for HEVC/AV1 codec selection diagnostics.
            for (const auto& hdr : cmdlist) {
                if (hdr.submission_mode.Value() == Tegra::ChSubmissionMode::Immediate &&
                    hdr.method_offset == 0x80) {
                    const u32 codec_id = hdr.value & 0xfff;
                    if (codec_id == 0x7 || codec_id == 0xb) {
                        LOG_DEBUG(Service_NVDRV,
                                  "Routing Switch 2 NVDEC codec {:#x} submission to Host1x",
                                  codec_id);
                    }
                    break;
                }
            }
        }
        host1x.PushEntries(fd, std::move(cmdlist));
    }
    if (is_nx2 && command_buffers.empty() && !syncpt_increments.empty()) {
        auto& host1x_sp = host1x.GetSyncpointManager();
        for (size_t i = 0; i < syncpt_increments.size(); ++i) {
            const u32 threshold = i < fence_thresholds.size()
                                      ? fence_thresholds[i]
                                      : syncpoint_manager.GetSyncpointFence(syncpt_increments[i].id).value;
            host1x_sp.AdvanceTo(syncpt_increments[i].id, threshold);
            syncpoint_manager.UpdateMin(syncpt_increments[i].id);
        }
    }

    // Some games expect command_buffers to be written back
    offset = 0;
    offset += WriteVectors(data, command_buffers, offset);
    offset += WriteVectors(data, relocs, offset);
    offset += WriteVectors(data, reloc_shifts, offset);
    offset += WriteVectors(data, syncpt_increments, offset);
    offset += WriteVectors(data, fence_thresholds, offset);

    return NvResult::Success;
}

NvResult nvhost_nvdec_common::GetSyncpoint(IoctlGetSyncpoint& params) {
    LOG_DEBUG(Service_NVDRV, "called GetSyncpoint, id={}", params.param);
    params.value = channel_syncpoint;
    return NvResult::Success;
}

NvResult nvhost_nvdec_common::GetWaitbase(IoctlGetWaitbase& params) {
    LOG_DEBUG(Service_NVDRV, "called WAITBASE");
    params.value = 0;
    return NvResult::Success;
}

NvResult nvhost_nvdec_common::MapBuffer(IoctlMapBuffer& params, std::span<MapBufferEntry> entries,
                                        DeviceFD fd) {
    const size_t num_entries = (std::min)(params.num_entries, static_cast<u32>(entries.size()));
    for (size_t i = 0; i < num_entries; i++) {
        const DAddr pin_address = nvmap.PinHandle(entries[i].map_handle, true);
        if (pin_address > (std::numeric_limits<u32>::max)()) {
            LOG_ERROR(Service_NVDRV, "MapBuffer 32-bit entry overflows for address {:#x}",
                      pin_address);
        }
        entries[i].map_address = static_cast<u32>(pin_address);
    }

    return NvResult::Success;
}

NvResult nvhost_nvdec_common::MapBuffer64(IoctlMapBuffer& params,
                                          std::span<MapBufferEntry64> entries, DeviceFD fd) {
    const size_t num_entries = (std::min)(params.num_entries, static_cast<u32>(entries.size()));
    for (size_t i = 0; i < num_entries; i++) {
        const DAddr pin_address = nvmap.PinHandle(entries[i].map_handle, false);
        entries[i].map_address = static_cast<u64>(pin_address);
    }

    return NvResult::Success;
}

NvResult nvhost_nvdec_common::UnmapBuffer(IoctlMapBuffer& params,
                                          std::span<MapBufferEntry> entries) {
    const size_t num_entries = (std::min)(params.num_entries, static_cast<u32>(entries.size()));
    for (size_t i = 0; i < num_entries; i++) {
        if (entries[i].map_handle != 0) {
            nvmap.UnpinHandle(entries[i].map_handle);
        }
        entries[i] = {};
    }

    params = {};
    return NvResult::Success;
}

NvResult nvhost_nvdec_common::UnmapBuffer64(IoctlMapBuffer& params,
                                            std::span<MapBufferEntry64> entries) {
    const size_t num_entries = (std::min)(params.num_entries, static_cast<u32>(entries.size()));
    for (size_t i = 0; i < num_entries; i++) {
        if (entries[i].map_handle != 0) {
            nvmap.UnpinHandle(entries[i].map_handle);
        }
        entries[i] = {};
    }

    params = {};
    return NvResult::Success;
}

NvResult nvhost_nvdec_common::MapBufferDispatch(std::span<const u8> input, std::span<u8> output,
                                                std::span<u8> inline_output, DeviceFD fd) {
    if (input.size() < sizeof(IoctlMapBuffer)) {
        return NvResult::BadParameter;
    }
    IoctlMapBuffer hdr{};
    std::memcpy(&hdr, input.data(), sizeof(hdr));
    const size_t rem = input.size() - sizeof(IoctlMapBuffer);
    const bool is_64 =
        hdr.num_entries > 0 &&
        (rem == static_cast<size_t>(hdr.num_entries) * sizeof(MapBufferEntry64) ||
         inline_output.size() == static_cast<size_t>(hdr.num_entries) * sizeof(MapBufferEntry64));

    if (!is_64 && inline_output.empty()) {
        return WrapFixedVariable(this, &nvhost_nvdec_common::MapBuffer, input, output, fd);
    }

    if (is_64) {
        const size_t n =
            (std::min)(static_cast<size_t>(hdr.num_entries), rem / sizeof(MapBufferEntry64));
        std::vector<MapBufferEntry64> entries(n);
        if (n > 0) {
            std::memcpy(entries.data(), input.data() + sizeof(IoctlMapBuffer),
                        n * sizeof(MapBufferEntry64));
        }
        const auto res = MapBuffer64(hdr, entries, fd);
        if (output.size() >= sizeof(IoctlMapBuffer)) {
            std::memcpy(output.data(), &hdr, sizeof(IoctlMapBuffer));
            const size_t out_bytes =
                (std::min)(output.size() - sizeof(IoctlMapBuffer), n * sizeof(MapBufferEntry64));
            if (out_bytes > 0) {
                std::memcpy(output.data() + sizeof(IoctlMapBuffer), entries.data(), out_bytes);
            }
        }
        if (!inline_output.empty()) {
            const size_t bytes = (std::min)(inline_output.size(), n * sizeof(MapBufferEntry64));
            std::memcpy(inline_output.data(), entries.data(), bytes);
        }
        return res;
    }

    const size_t n =
        (std::min)(static_cast<size_t>(hdr.num_entries), rem / sizeof(MapBufferEntry));
    std::vector<MapBufferEntry> entries(n);
    if (n > 0) {
        std::memcpy(entries.data(), input.data() + sizeof(IoctlMapBuffer),
                    n * sizeof(MapBufferEntry));
    }
    const auto res = MapBuffer(hdr, entries, fd);
    if (output.size() >= sizeof(IoctlMapBuffer)) {
        std::memcpy(output.data(), &hdr, sizeof(IoctlMapBuffer));
        const size_t out_bytes =
            (std::min)(output.size() - sizeof(IoctlMapBuffer), n * sizeof(MapBufferEntry));
        if (out_bytes > 0) {
            std::memcpy(output.data() + sizeof(IoctlMapBuffer), entries.data(), out_bytes);
        }
    }
    if (!inline_output.empty()) {
        const size_t bytes = (std::min)(inline_output.size(), n * sizeof(MapBufferEntry));
        std::memcpy(inline_output.data(), entries.data(), bytes);
    }
    return res;
}

NvResult nvhost_nvdec_common::UnmapBufferDispatch(std::span<const u8> input,
                                                  std::span<u8> output) {
    if (input.size() < sizeof(IoctlMapBuffer)) {
        return NvResult::BadParameter;
    }
    IoctlMapBuffer hdr{};
    std::memcpy(&hdr, input.data(), sizeof(hdr));
    const size_t rem = input.size() - sizeof(IoctlMapBuffer);
    if (hdr.num_entries > 0 &&
        rem == static_cast<size_t>(hdr.num_entries) * sizeof(MapBufferEntry64)) {
        return WrapFixedVariable(this, &nvhost_nvdec_common::UnmapBuffer64, input, output);
    }
    return WrapFixedVariable(this, &nvhost_nvdec_common::UnmapBuffer, input, output);
}

NvResult nvhost_nvdec_common::SubmitEx(std::span<const u8> input,
                                       std::span<const u8> inline_input, std::span<u8> output,
                                       DeviceFD fd) {
    if (input.size() < sizeof(IoctlSubmit)) {
        return NvResult::BadParameter;
    }
    IoctlSubmit params{};
    std::memcpy(&params, input.data(), sizeof(params));
    std::vector<u8> payload(inline_input.begin(), inline_input.end());
    if (payload.empty() && input.size() > sizeof(IoctlSubmit)) {
        payload.assign(input.begin() + sizeof(IoctlSubmit), input.end());
    }
    const auto res = Submit(params, payload, fd);
    if (output.size() >= sizeof(IoctlSubmit)) {
        std::memcpy(output.data(), &params, sizeof(params));
        const size_t out_bytes = (std::min)(output.size() - sizeof(IoctlSubmit), payload.size());
        if (out_bytes > 0) {
            std::memcpy(output.data() + sizeof(IoctlSubmit), payload.data(), out_bytes);
        }
    }
    return res;
}

NvResult nvhost_nvdec_common::SetSubmitTimeout(u32 timeout) {
    LOG_DEBUG(Service_NVDRV, "called, timeout={}", timeout);
    submit_timeout = timeout;
    return NvResult::Success;
}

NvResult nvhost_nvdec_common::GetClkRate(IoctlGetClkRate& params) {
    LOG_WARNING(Service_NVDRV, "(STUBBED) called");
    params.clk_rate = 614400000;
    params.module_id = 0;
    return NvResult::Success;
}

Kernel::KEvent* nvhost_nvdec_common::QueryEvent(u32 event_id) {
    LOG_CRITICAL(Service_NVDRV, "Unknown HOSTX1 Event {}", event_id);
    return nullptr;
}

} // namespace Service::Nvidia::Devices
