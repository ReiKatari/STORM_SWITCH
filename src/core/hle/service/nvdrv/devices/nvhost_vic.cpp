// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstring>
#include "common/assert.h"
#include "common/logging.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/hle/service/nvdrv/core/container.h"
#include "core/hle/service/nvdrv/devices/ioctl_serialization.h"
#include "core/hle/service/nvdrv/devices/nvhost_vic.h"
#include "core/hle/service/nvdrv/devices/nx2_stub_device.h"
#include "video_core/host1x/host1x.h"
#include "video_core/renderer_base.h"

namespace Service::Nvidia::Devices {

nvhost_vic::nvhost_vic(Core::System& system_, NvCore::Container& core_)
    : nvhost_nvdec_common{system_, core_, NvCore::ChannelType::VIC} {}

nvhost_vic::~nvhost_vic() = default;

NvResult nvhost_vic::Ioctl1(DeviceFD fd, Ioctl command, std::span<const u8> input,
                            std::span<u8> output) {
    switch (command.group) {
    case 0x0:
        switch (command.cmd) {
        case 0x1:
            return WrapFixedVariable(this, &nvhost_vic::Submit, input, output, fd);
        case 0x2:
            return WrapFixed(this, &nvhost_vic::GetSyncpoint, input, output);
        case 0x3:
            return WrapFixed(this, &nvhost_vic::GetWaitbase, input, output);
        case 0x7:
            return WrapFixed(this, &nvhost_vic::SetSubmitTimeout, input, output);
        case 0x9:
            return MapBufferDispatch(input, output, {}, fd);
        case 0xa:
            return UnmapBufferDispatch(input, output);
        case 0x23:
            return WrapFixed(this, &nvhost_vic::GetClkRate, input, output);
        default:
            break;
        }
        break;
    case 'H':
        switch (command.cmd) {
        case 0x1:
            return WrapFixed(this, &nvhost_vic::SetNVMAPfd, input, output);
        case 0x3:
            return WrapFixed(this, &nvhost_vic::SetSubmitTimeout, input, output);
        default:
            break;
        }
        break;
    default:
        break;
    }

    if (g_nx2_driver || Settings::IsCurrentProgramSwitch2()) {
        // Switch 2 HDR / 10-bit surface passthrough parameters (group 0x0 extended cmds).
        if (command.group == 0x0 && (command.cmd == 0x24 || command.cmd == 0x25)) {
            if (input.size() >= sizeof(HdrSurfaceConfig)) {
                std::memcpy(&hdr_config, input.data(), sizeof(hdr_config));
            }
            std::fill(output.begin(), output.end(), u8{0});
            std::copy_n(input.begin(), (std::min)(input.size(), output.size()), output.begin());
            LOG_DEBUG(Service_NVDRV, "Switch 2 VIC HDR passthrough color_space={} bit_depth={}",
                      hdr_config.color_space, hdr_config.bit_depth);
            return NvResult::Success;
        }
        return Nx2UnknownIoctl("nvhost-vic", command, input, output);
    }
    LOG_WARNING(Service_NVDRV, "Unimplemented ioctl={:08X}", command.raw);
    return NvResult::NotImplemented;
}

NvResult nvhost_vic::Ioctl2(DeviceFD fd, Ioctl command, std::span<const u8> input,
                            std::span<const u8> inline_input, std::span<u8> output) {
    if (command.group == 0x0 && command.cmd == 0x01) {
        return SubmitEx(input, inline_input, output, fd);
    }
    if (command.group == 'H' && command.cmd == 0x01) {
        return WrapFixed(this, &nvhost_vic::SetNVMAPfd, input, output);
    }
    if (g_nx2_driver || Settings::IsCurrentProgramSwitch2()) {
        if (command.group == 0x0 && (command.cmd == 0x24 || command.cmd == 0x25)) {
            if (inline_input.size() >= sizeof(HdrSurfaceConfig)) {
                std::memcpy(&hdr_config, inline_input.data(), sizeof(hdr_config));
            }
            std::fill(output.begin(), output.end(), u8{0});
            std::copy_n(input.begin(), (std::min)(input.size(), output.size()), output.begin());
            return NvResult::Success;
        }
        return Nx2UnknownIoctl("nvhost-vic", command, input, output);
    }
    LOG_WARNING(Service_NVDRV, "Unimplemented ioctl={:08X}", command.raw);
    return NvResult::NotImplemented;
}

NvResult nvhost_vic::Ioctl3(DeviceFD fd, Ioctl command, std::span<const u8> input,
                            std::span<u8> output, std::span<u8> inline_output) {
    if (command.group == 0x0) {
        switch (command.cmd) {
        case 0x02: {
            const auto res = WrapFixed(this, &nvhost_vic::GetSyncpoint, input, output);
            if (res == NvResult::Success && inline_output.size() >= sizeof(u32_le) &&
                output.size() >= sizeof(IoctlGetSyncpoint)) {
                std::memcpy(inline_output.data(), output.data() + sizeof(u32_le), sizeof(u32_le));
            }
            return res;
        }
        case 0x03:
            return WrapFixed(this, &nvhost_vic::GetWaitbase, input, output);
        case 0x09:
            return MapBufferDispatch(input, output, inline_output, fd);
        case 0x23: {
            const auto res = WrapFixed(this, &nvhost_vic::GetClkRate, input, output);
            if (res == NvResult::Success && inline_output.size() >= sizeof(IoctlGetClkRate) &&
                output.size() >= sizeof(IoctlGetClkRate)) {
                std::memcpy(inline_output.data(), output.data(), sizeof(IoctlGetClkRate));
            }
            return res;
        }
        default:
            break;
        }
    }
    if (g_nx2_driver || Settings::IsCurrentProgramSwitch2()) {
        std::fill(inline_output.begin(), inline_output.end(), u8{0});
        return Nx2UnknownIoctl("nvhost-vic", command, input, output);
    }
    LOG_WARNING(Service_NVDRV, "Unimplemented ioctl={:08X}", command.raw);
    return NvResult::NotImplemented;
}

void nvhost_vic::OnOpen(NvCore::SessionId session_id, DeviceFD fd) {
    sessions[fd] = session_id;
    host1x.StartDevice(fd, Tegra::Host1x::ChannelType::VIC, channel_syncpoint);
}

void nvhost_vic::OnClose(DeviceFD fd) {
    host1x.StopDevice(fd, Tegra::Host1x::ChannelType::VIC);
    syncpoint_manager.FlushSyncpoint(channel_syncpoint);
    sessions.erase(fd);
}

} // namespace Service::Nvidia::Devices
