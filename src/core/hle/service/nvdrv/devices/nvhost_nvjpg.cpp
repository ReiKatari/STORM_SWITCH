// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstring>

#include "common/assert.h"
#include "common/logging.h"
#include "common/settings.h"
#include "core/hle/service/nvdrv/core/container.h"
#include "core/hle/service/nvdrv/devices/ioctl_serialization.h"
#include "core/hle/service/nvdrv/devices/nvhost_nvjpg.h"
#include "core/hle/service/nvdrv/devices/nx2_stub_device.h"
#include "video_core/host1x/host1x.h"

namespace Service::Nvidia::Devices {

nvhost_nvjpg::nvhost_nvjpg(Core::System& system_, NvCore::Container& core_)
    : nvhost_nvdec_common{system_, core_, NvCore::ChannelType::NvJpg} {}
nvhost_nvjpg::~nvhost_nvjpg() = default;

void nvhost_nvjpg::AdvanceSyncpoints(std::span<const u8> data, const IoctlSubmit& params) {
    const size_t syncpt_offset =
        static_cast<size_t>(params.cmd_buffer_count) * sizeof(CommandBuffer) +
        static_cast<size_t>(params.relocation_count) * (sizeof(Reloc) + sizeof(u32));
    const size_t syncpt_bytes = static_cast<size_t>(params.syncpoint_count) * sizeof(SyncptIncr);
    auto& host1x_sp = host1x.GetSyncpointManager();
    if (params.syncpoint_count > 0 && data.size() >= syncpt_offset + syncpt_bytes) {
        std::vector<SyncptIncr> incrs(params.syncpoint_count);
        std::memcpy(incrs.data(), data.data() + syncpt_offset, syncpt_bytes);
        for (const auto& incr : incrs) {
            if (incr.id < MaxSyncPoints) {
                const u32 target = syncpoint_manager.GetSyncpointFence(incr.id).value;
                host1x_sp.AdvanceTo(incr.id, target);
                syncpoint_manager.UpdateMin(incr.id);
            }
        }
    } else if (params.fence_count > 0) {
        const u32 target = syncpoint_manager.IncrementSyncpointMaxExt(channel_syncpoint, 1);
        host1x_sp.AdvanceTo(channel_syncpoint, target);
        syncpoint_manager.UpdateMin(channel_syncpoint);
    }
}

NvResult nvhost_nvjpg::SubmitNvJpg(IoctlSubmit& params, std::span<u8> data, DeviceFD fd) {
    const auto res = Submit(params, data, fd);
    if (res == NvResult::Success) {
        AdvanceSyncpoints(data, params);
    }
    return res;
}

NvResult nvhost_nvjpg::Ioctl1(DeviceFD fd, Ioctl command, std::span<const u8> input,
                              std::span<u8> output) {
    switch (command.group) {
    case 0x0:
        switch (command.cmd) {
        case 0x01:
            return WrapFixedVariable(this, &nvhost_nvjpg::SubmitNvJpg, input, output, fd);
        case 0x02:
            return WrapFixed(this, &nvhost_nvjpg::GetSyncpoint, input, output);
        case 0x03:
            return WrapFixed(this, &nvhost_nvjpg::GetWaitbase, input, output);
        case 0x07:
            return WrapFixed(this, &nvhost_nvjpg::SetSubmitTimeout, input, output);
        case 0x09:
            return MapBufferDispatch(input, output, {}, fd);
        case 0x0a:
            return UnmapBufferDispatch(input, output);
        case 0x23:
            return WrapFixed(this, &nvhost_nvjpg::GetClkRate, input, output);
        default:
            break;
        }
        break;
    case 'H':
        switch (command.cmd) {
        case 0x1:
            return WrapFixed(this, &nvhost_nvjpg::SetNVMAPfd, input, output);
        case 0x3:
            return WrapFixed(this, &nvhost_nvjpg::SetSubmitTimeout, input, output);
        default:
            break;
        }
        break;
    default:
        break;
    }

    if (g_nx2_driver || Settings::IsCurrentProgramSwitch2()) {
        return Nx2UnknownIoctl("nvhost-nvjpg", command, input, output);
    }
    LOG_WARNING(Service_NVDRV, "Unimplemented nvhost-nvjpg ioctl={:08X}", command.raw);
    return NvResult::NotImplemented;
}

NvResult nvhost_nvjpg::Ioctl2(DeviceFD fd, Ioctl command, std::span<const u8> input,
                              std::span<const u8> inline_input, std::span<u8> output) {
    if (command.group == 0x0 && command.cmd == 0x01) {
        const auto res = SubmitEx(input, inline_input, output, fd);
        if (res == NvResult::Success && input.size() >= sizeof(IoctlSubmit)) {
            IoctlSubmit params{};
            std::memcpy(&params, input.data(), sizeof(params));
            AdvanceSyncpoints(inline_input, params);
        }
        return res;
    }
    if (command.group == 'H' && command.cmd == 0x01) {
        return WrapFixed(this, &nvhost_nvjpg::SetNVMAPfd, input, output);
    }
    if (g_nx2_driver || Settings::IsCurrentProgramSwitch2()) {
        return Nx2UnknownIoctl("nvhost-nvjpg", command, input, output);
    }
    LOG_WARNING(Service_NVDRV, "Unimplemented nvhost-nvjpg ioctl2={:08X}", command.raw);
    return NvResult::NotImplemented;
}

NvResult nvhost_nvjpg::Ioctl3(DeviceFD fd, Ioctl command, std::span<const u8> input,
                              std::span<u8> output, std::span<u8> inline_output) {
    if (command.group == 0x0) {
        switch (command.cmd) {
        case 0x02: {
            const auto res = WrapFixed(this, &nvhost_nvjpg::GetSyncpoint, input, output);
            if (res == NvResult::Success && inline_output.size() >= sizeof(u32_le) &&
                output.size() >= sizeof(IoctlGetSyncpoint)) {
                std::memcpy(inline_output.data(), output.data() + sizeof(u32_le), sizeof(u32_le));
            }
            return res;
        }
        case 0x03:
            return WrapFixed(this, &nvhost_nvjpg::GetWaitbase, input, output);
        case 0x09:
            return MapBufferDispatch(input, output, inline_output, fd);
        case 0x23:
            return WrapFixed(this, &nvhost_nvjpg::GetClkRate, input, output);
        default:
            break;
        }
    }
    if (g_nx2_driver || Settings::IsCurrentProgramSwitch2()) {
        std::fill(inline_output.begin(), inline_output.end(), u8{0});
        return Nx2UnknownIoctl("nvhost-nvjpg", command, input, output);
    }
    LOG_WARNING(Service_NVDRV, "Unimplemented nvhost-nvjpg ioctl3={:08X}", command.raw);
    return NvResult::NotImplemented;
}

void nvhost_nvjpg::OnOpen(NvCore::SessionId session_id, DeviceFD fd) {
    sessions[fd] = session_id;
}

void nvhost_nvjpg::OnClose(DeviceFD fd) {
    syncpoint_manager.FlushSyncpoint(channel_syncpoint);
    sessions.erase(fd);
}

} // namespace Service::Nvidia::Devices
