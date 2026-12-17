// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstring>
#include "audio_core/audio_core.h"
#include "common/assert.h"
#include "common/logging.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/hle/service/nvdrv/core/container.h"
#include "core/hle/service/nvdrv/devices/ioctl_serialization.h"
#include "core/hle/service/nvdrv/devices/nvhost_nvdec.h"
#include "core/hle/service/nvdrv/devices/nx2_stub_device.h"
#include "video_core/host1x/host1x.h"
#include "video_core/renderer_base.h"

namespace Service::Nvidia::Devices {

nvhost_nvdec::nvhost_nvdec(Core::System& system_, NvCore::Container& core_)
    : nvhost_nvdec_common{system_, core_, NvCore::ChannelType::NvDec} {}
nvhost_nvdec::~nvhost_nvdec() = default;

NvResult nvhost_nvdec::Ioctl1(DeviceFD fd, Ioctl command, std::span<const u8> input,
                              std::span<u8> output) {
    switch (command.group) {
    case 0x0:
        switch (command.cmd) {
        case 0x01:
            return WrapFixedVariable(this, &nvhost_nvdec::Submit, input, output, fd);
        case 0x02:
            return WrapFixed(this, &nvhost_nvdec::GetSyncpoint, input, output);
        case 0x03:
            return WrapFixed(this, &nvhost_nvdec::GetWaitbase, input, output);
        case 0x07:
            return WrapFixed(this, &nvhost_nvdec::SetSubmitTimeout, input, output);
        case 0x09:
            return MapBufferDispatch(input, output, {}, fd);
        case 0x0a:
            return UnmapBufferDispatch(input, output);
        case 0x14:
        case 0x1a:
            std::fill(output.begin(), output.end(), u8{0});
            std::copy_n(input.begin(), (std::min)(input.size(), output.size()), output.begin());
            return NvResult::Success;
        case 0x23:
            return WrapFixed(this, &nvhost_nvdec::GetClkRate, input, output);
        default:
            if (g_nx2_driver || Settings::IsCurrentProgramSwitch2()) {
                return Nx2UnknownIoctl("nvhost-nvdec", command, input, output);
            }
            LOG_WARNING(Service_NVDRV, "Stubbed nvhost_nvdec ioctl1 group 0x0 cmd={:02X}", command.cmd);
            return NvResult::Success;
        }
    case 'H':
        switch (command.cmd) {
        case 0x1:
            return WrapFixed(this, &nvhost_nvdec::SetNVMAPfd, input, output);
        case 0x3:
            return WrapFixed(this, &nvhost_nvdec::SetSubmitTimeout, input, output);
        default:
            if (g_nx2_driver || Settings::IsCurrentProgramSwitch2()) {
                return Nx2UnknownIoctl("nvhost-nvdec", command, input, output);
            }
            LOG_WARNING(Service_NVDRV, "Stubbed nvhost_nvdec ioctl1 group 'H' cmd={:02X}", command.cmd);
            return NvResult::Success;
        }
    default:
        if (g_nx2_driver || Settings::IsCurrentProgramSwitch2()) {
            return Nx2UnknownIoctl("nvhost-nvdec", command, input, output);
        }
        LOG_WARNING(Service_NVDRV, "Stubbed nvhost_nvdec ioctl1 raw={:08X}", command.raw);
        return NvResult::Success;
    }
}

NvResult nvhost_nvdec::Ioctl2(DeviceFD fd, Ioctl command, std::span<const u8> input,
                              std::span<const u8> inline_input, std::span<u8> output) {
    if (command.group == 0x0 && command.cmd == 0x01) {
        return SubmitEx(input, inline_input, output, fd);
    }
    if (command.group == 'H' && command.cmd == 0x01) {
        return WrapFixed(this, &nvhost_nvdec::SetNVMAPfd, input, output);
    }
    if (g_nx2_driver || Settings::IsCurrentProgramSwitch2()) {
        return Nx2UnknownIoctl("nvhost-nvdec", command, input, output);
    }
    LOG_WARNING(Service_NVDRV, "Stubbed nvhost_nvdec ioctl2 raw={:08X}", command.raw);
    return NvResult::Success;
}

NvResult nvhost_nvdec::Ioctl3(DeviceFD fd, Ioctl command, std::span<const u8> input,
                              std::span<u8> output, std::span<u8> inline_output) {
    if (command.group == 0x0) {
        switch (command.cmd) {
        case 0x02: {
            const auto res = WrapFixed(this, &nvhost_nvdec::GetSyncpoint, input, output);
            if (res == NvResult::Success && inline_output.size() >= sizeof(u32_le) &&
                output.size() >= sizeof(IoctlGetSyncpoint)) {
                std::memcpy(inline_output.data(), output.data() + sizeof(u32_le), sizeof(u32_le));
            }
            return res;
        }
        case 0x03:
            return WrapFixed(this, &nvhost_nvdec::GetWaitbase, input, output);
        case 0x09:
            return MapBufferDispatch(input, output, inline_output, fd);
        case 0x23: {
            const auto res = WrapFixed(this, &nvhost_nvdec::GetClkRate, input, output);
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
        return Nx2UnknownIoctl("nvhost-nvdec", command, input, output);
    }
    LOG_WARNING(Service_NVDRV, "Stubbed nvhost_nvdec ioctl3 raw={:08X}", command.raw);
    return NvResult::Success;
}

void nvhost_nvdec::OnOpen(NvCore::SessionId session_id, DeviceFD fd) {
    LOG_INFO(Service_NVDRV, "NVDEC video stream started (fd={})", fd);
    system.SetNVDECActive(true);
    sessions[fd] = session_id;
    host1x.StartDevice(fd, Tegra::Host1x::ChannelType::NvDec, channel_syncpoint);
}

void nvhost_nvdec::OnClose(DeviceFD fd) {
    LOG_INFO(Service_NVDRV, "NVDEC video stream ended (fd={})", fd);
    host1x.StopDevice(fd, Tegra::Host1x::ChannelType::NvDec);
    syncpoint_manager.FlushSyncpoint(channel_syncpoint);
    if (const auto it = sessions.find(fd); it != sessions.end()) {
        sessions.erase(it);
    }
    if (sessions.empty()) {
        system.SetNVDECActive(false);
    }
}

} // namespace Service::Nvidia::Devices
