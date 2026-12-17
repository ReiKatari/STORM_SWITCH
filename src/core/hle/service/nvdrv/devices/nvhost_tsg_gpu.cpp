// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include "common/logging.h"
#include "core/core.h"
#include "video_core/macro.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/service/nvdrv/nvdrv.h"
#include "core/hle/service/nvdrv/devices/nvhost_gpu.h"
#include "core/hle/service/nvdrv/devices/nvhost_tsg_gpu.h"
#include "core/hle/service/nvdrv/devices/nx2_stub_device.h"

namespace Service::Nvidia::Devices {

nvhost_tsg_gpu::nvhost_tsg_gpu(Core::System& system_, Module& module_, NvCore::Container& core_)
    : nvdevice{system_, Type::GpuTsg},
      native_macros{std::make_shared<Tegra::NativeMacroContext>()},
      module{module_},
      core{core_} {
    native_macros->engine.native_turing = true;
    native_macros->compute_engine.native_turing = true;
}

nvhost_tsg_gpu::~nvhost_tsg_gpu() {
    OnClose(0);
}

void nvhost_tsg_gpu::OnOpen(NvCore::SessionId id, DeviceFD fd) {
    group_fd = fd;
    if (const auto* session = core.GetSession(id)) {
        process = session->process;
        if (process) {
            process->Open(system.Kernel());
        }
    }
}

void nvhost_tsg_gpu::OnClose(DeviceFD fd) {
    for (const auto& [channel_fd, channel] : channels) {
        channel->UnbindFromTsg(group_fd);
    }
    channels.clear();
    subcontext_macros.clear();
    active_veids = 1ULL;
    scheduling_domain_id = 0;
    if (process) {
        process->Close(system.Kernel());
        process = nullptr;
    }
}

u32 nvhost_tsg_gpu::AllocateVeid() {
    const int bit = std::countr_one(active_veids);
    if (bit <= 0 || bit >= 64) {
        return 0;
    }
    active_veids |= (1ULL << bit);
    return static_cast<u32>(bit);
}

void nvhost_tsg_gpu::FreeVeid(u32 veid) {
    if (veid >= 1 && veid < 64) {
        active_veids &= ~(1ULL << veid);
        subcontext_macros.erase(veid);
    }
}

NvResult nvhost_tsg_gpu::Ioctl1(DeviceFD fd, Ioctl command, std::span<const u8> input,
                                std::span<u8> output) {
    std::array<u32, 8> words{};
    if (!input.empty()) {
        std::memcpy(words.data(), input.data(), (std::min)(input.size(), sizeof(words)));
    }
    LOG_DEBUG(Service_NVDRV,
              "native TSG ioctl={:#x} (group={:#x}, cmd={:#x}), input={}, output={}, words={:#x},{:#x},{:#x},{:#x}",
              command.raw, command.group.Value(), command.cmd.Value(), input.size(), output.size(),
              words[0], words[1], words[2], words[3]);

    if (command.group == 'T') {
        // 0x01 = NVGPU_TSG_IOCTL_BIND_CHANNEL ({s32 channel_fd})
        // 0x0b = NVGPU_TSG_IOCTL_BIND_CHANNEL_EX ({s32 channel_fd, u32 subcontext_id, ...})
        if (command.cmd == 0x01 || command.cmd == 0x0b) {
            if (!process || input.size() < sizeof(s32)) {
                return NvResult::BadParameter;
            }
            const DeviceFD channel_fd = static_cast<s32>(words[0]);
            if (!channels.contains(channel_fd)) {
                if (channels.size() >= 64) {
                    return NvResult::InsufficientMemory;
                }
                const auto device = module.GetDevice<nvdevice>(channel_fd);
                if (!device || device->GetType() != Type::GpuChannel) {
                    return NvResult::BadParameter;
                }
                const auto channel = std::static_pointer_cast<nvhost_gpu>(device);
                std::shared_ptr<Tegra::NativeMacroContext> macros_for_channel = native_macros;
                if (command.cmd == 0x0b) {
                    const u32 subcontext_id = input.size() >= 8 ? words[1] : 0U;
                    if (subcontext_id >= 1 && subcontext_id < 64) {
                        active_veids |= (1ULL << subcontext_id);
                    }
                    const u32 key = subcontext_id != 0U
                                        ? subcontext_id
                                        : (0x80000000U | static_cast<u32>(channel_fd));
                    auto& slot = subcontext_macros[key];
                    if (!slot) {
                        slot = std::make_shared<Tegra::NativeMacroContext>();
                        slot->engine.native_turing = true;
                        slot->compute_engine.native_turing = true;
                    }
                    macros_for_channel = slot;
                }
                const auto result = channel->BindToTsg(fd, process, macros_for_channel);
                if (result != NvResult::Success && result != NvResult::Busy) {
                    return result;
                }
                channels.emplace(channel_fd, channel);
            }
            if (!output.empty()) {
                std::fill(output.begin(), output.end(), u8{0});
                std::copy_n(input.begin(), (std::min)(input.size(), output.size()), output.begin());
            }
            return NvResult::Success;
        }
        // 0x02 = NVGPU_TSG_IOCTL_UNBIND_CHANNEL, 0x0c = UNBIND_CHANNEL_EX
        if (command.cmd == 0x02 || (command.cmd == 0x0c && input.size() >= sizeof(s32))) {
            if (input.size() < sizeof(s32)) {
                return NvResult::BadParameter;
            }
            const DeviceFD channel_fd = static_cast<s32>(words[0]);
            if (const auto it = channels.find(channel_fd); it != channels.end()) {
                it->second->UnbindFromTsg(fd);
                channels.erase(it);
            }
            if (!output.empty()) {
                std::fill(output.begin(), output.end(), u8{0});
                std::copy_n(input.begin(), (std::min)(input.size(), output.size()), output.begin());
            }
            return NvResult::Success;
        }
        // 0x0d = NVGPU_TSG_IOCTL_BIND_SCHEDULING_DOMAIN
        if (command.cmd == 0x0d) {
            if (input.size() >= sizeof(u64)) {
                std::memcpy(&scheduling_domain_id, input.data(), sizeof(u64));
            }
            if (!output.empty()) {
                std::fill(output.begin(), output.end(), u8{0});
                std::copy_n(input.begin(), (std::min)(input.size(), output.size()), output.begin());
            }
            return NvResult::Success;
        }
        // 0x0e = NVGPU_TSG_IOCTL_UNBIND_SCHEDULING_DOMAIN
        if (command.cmd == 0x0e) {
            scheduling_domain_id = 0;
            if (!output.empty()) {
                std::fill(output.begin(), output.end(), u8{0});
                std::copy_n(input.begin(), (std::min)(input.size(), output.size()), output.begin());
            }
            return NvResult::Success;
        }
        // 0x0f = NVGPU_TSG_IOCTL_CREATE_SUBCONTEXT ({u32 type, s32 as_fd, u32 veid_out, u32 reserved})
        if (command.cmd == 0x0f) {
            const u32 veid = AllocateVeid();
            if (veid == 0) {
                return NvResult::InsufficientMemory;
            }
            auto& slot = subcontext_macros[veid];
            if (!slot) {
                slot = std::make_shared<Tegra::NativeMacroContext>();
                slot->engine.native_turing = true;
                slot->compute_engine.native_turing = true;
            }
            std::fill(output.begin(), output.end(), u8{0});
            std::copy_n(input.begin(), (std::min)(input.size(), output.size()), output.begin());
            if (output.size() >= 12) {
                std::memcpy(output.data() + 8, &veid, sizeof(veid));
            }
            return NvResult::Success;
        }
        // 0x10 = NVGPU_TSG_IOCTL_DELETE_SUBCONTEXT ({u32 veid, ...})
        if (command.cmd == 0x10) {
            if (input.size() < sizeof(u32)) {
                return NvResult::BadParameter;
            }
            FreeVeid(words[0]);
            if (!output.empty()) {
                std::fill(output.begin(), output.end(), u8{0});
                std::copy_n(input.begin(), (std::min)(input.size(), output.size()), output.begin());
            }
            return NvResult::Success;
        }
        // 0x03..0x0a, 0x11..0x15: TSG scheduling, timeslice, interleave, policy, partition mode
        if ((command.cmd >= 0x03 && command.cmd <= 0x0a) ||
            (command.cmd >= 0x11 && command.cmd <= 0x15)) {
            if (!output.empty()) {
                std::fill(output.begin(), output.end(), u8{0});
                if (!input.empty()) {
                    std::copy_n(input.begin(), (std::min)(input.size(), output.size()), output.begin());
                }
            }
            return NvResult::Success;
        }
    }

    return Nx2UnknownIoctl("nvhost-tsg-gpu", command, input, output);
}

NvResult nvhost_tsg_gpu::Ioctl2(DeviceFD fd, Ioctl command, std::span<const u8> input,
                                std::span<const u8> inline_input, std::span<u8> output) {
    if (command.group == 'T') {
        return Ioctl1(fd, command, input.empty() ? inline_input : input, output);
    }
    return Nx2UnknownIoctl("nvhost-tsg-gpu", command, input, output);
}

NvResult nvhost_tsg_gpu::Ioctl3(DeviceFD fd, Ioctl command, std::span<const u8> input,
                                std::span<u8> output, std::span<u8> inline_output) {
    std::fill(inline_output.begin(), inline_output.end(), u8{0});
    if (command.group == 'T') {
        const auto res = Ioctl1(fd, command, input, output);
        if (!inline_output.empty()) {
            std::copy_n(output.begin(), (std::min)(output.size(), inline_output.size()),
                        inline_output.begin());
        }
        return res;
    }
    return Nx2UnknownIoctl("nvhost-tsg-gpu", command, input, output);
}

} // namespace Service::Nvidia::Devices
