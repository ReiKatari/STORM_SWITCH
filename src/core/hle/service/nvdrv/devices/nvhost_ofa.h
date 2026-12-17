// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <cstring>
#include <vector>
#include <ankerl/unordered_dense.h>

#include "common/common_types.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/swap.h"
#include "core/core.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/service/nvdrv/core/container.h"
#include "core/hle/service/nvdrv/core/nvmap.h"
#include "core/hle/service/nvdrv/core/syncpoint_manager.h"
#include "core/hle/service/nvdrv/devices/ioctl_serialization.h"
#include "core/hle/service/nvdrv/devices/nvdevice.h"
#include "core/hle/service/nvdrv/devices/nx2_stub_device.h"
#include "video_core/host1x/host1x.h"

namespace Service::Nvidia::Devices {

class nvhost_ofa final : public nvdevice {
public:
    explicit nvhost_ofa(Core::System& system_, NvCore::Container& core_)
        : nvdevice{system_}, host1x{system_.Host1x()}, core{core_},
          syncpoint_manager{core_.GetSyncpointManager()}, nvmap{core_.GetNvMapFile()} {
        channel_syncpoint = syncpoint_manager.AllocateSyncpoint(false);
    }

    ~nvhost_ofa() override {
        syncpoint_manager.FlushSyncpoint(channel_syncpoint);
        syncpoint_manager.FreeSyncpoint(channel_syncpoint);
    }

    NvResult Ioctl1(DeviceFD fd, Ioctl command, std::span<const u8> input,
                    std::span<u8> output) override {
        switch (command.group) {
        case 0x0:
            switch (command.cmd) {
            case 0x01:
                return WrapFixedVariable(this, &nvhost_ofa::Submit, input, output, fd);
            case 0x02:
                return WrapFixed(this, &nvhost_ofa::GetSyncpoint, input, output);
            case 0x03:
                return WrapFixed(this, &nvhost_ofa::GetWaitbase, input, output);
            case 0x07:
                return WrapFixed(this, &nvhost_ofa::SetSubmitTimeout, input, output);
            case 0x09:
                return MapBufferDispatch(input, output, {}, fd);
            case 0x0a:
                return UnmapBufferDispatch(input, output, fd);
            case 0x23:
                return WrapFixed(this, &nvhost_ofa::GetClkRate, input, output);
            default:
                break;
            }
            break;
        case 'H':
            switch (command.cmd) {
            case 0x01:
                return WrapFixed(this, &nvhost_ofa::SetNVMAPfd, input, output);
            case 0x03:
                return WrapFixed(this, &nvhost_ofa::SetSubmitTimeout, input, output);
            default:
                break;
            }
            break;
        default:
            break;
        }
        if (g_nx2_driver || Settings::IsCurrentProgramSwitch2()) {
            return Nx2UnknownIoctl("nvhost-ofa", command, input, output);
        }
        LOG_WARNING(Service_NVDRV, "Unimplemented nvhost-ofa ioctl={:08X}", command.raw);
        return NvResult::NotImplemented;
    }

    NvResult Ioctl2(DeviceFD fd, Ioctl command, std::span<const u8> input,
                    std::span<const u8> inline_input, std::span<u8> output) override {
        if (command.group == 0x0 && command.cmd == 0x01) {
            return SubmitInline(input, inline_input, output, fd);
        }
        if (command.group == 'H' && command.cmd == 0x01) {
            return WrapFixed(this, &nvhost_ofa::SetNVMAPfd, input, output);
        }
        if (g_nx2_driver || Settings::IsCurrentProgramSwitch2()) {
            return Nx2UnknownIoctl("nvhost-ofa", command, input, output);
        }
        LOG_WARNING(Service_NVDRV, "Unimplemented nvhost-ofa ioctl2={:08X}", command.raw);
        return NvResult::NotImplemented;
    }

    NvResult Ioctl3(DeviceFD fd, Ioctl command, std::span<const u8> input, std::span<u8> output,
                    std::span<u8> inline_output) override {
        if (command.group == 0x0) {
            switch (command.cmd) {
            case 0x02: {
                const auto res = WrapFixed(this, &nvhost_ofa::GetSyncpoint, input, output);
                if (res == NvResult::Success && inline_output.size() >= sizeof(u32_le) &&
                    output.size() >= sizeof(IoctlGetSyncpoint)) {
                    std::memcpy(inline_output.data(), output.data() + sizeof(u32_le), sizeof(u32_le));
                }
                return res;
            }
            case 0x03:
                return WrapFixed(this, &nvhost_ofa::GetWaitbase, input, output);
            case 0x09:
                return MapBufferDispatch(input, output, inline_output, fd);
            case 0x23:
                return WrapFixed(this, &nvhost_ofa::GetClkRate, input, output);
            default:
                break;
            }
        }
        if (g_nx2_driver || Settings::IsCurrentProgramSwitch2()) {
            std::fill(inline_output.begin(), inline_output.end(), u8{0});
            return Nx2UnknownIoctl("nvhost-ofa", command, input, output);
        }
        LOG_WARNING(Service_NVDRV, "Unimplemented nvhost-ofa ioctl3={:08X}", command.raw);
        return NvResult::NotImplemented;
    }

    void OnOpen(NvCore::SessionId session_id, DeviceFD fd) override {
        sessions[fd] = session_id;
    }

    void OnClose(DeviceFD fd) override {
        syncpoint_manager.FlushSyncpoint(channel_syncpoint);
        if (const auto it = pinned_handles.find(fd); it != pinned_handles.end()) {
            for (const u32 handle : it->second) {
                nvmap.UnpinHandle(handle);
            }
            pinned_handles.erase(it);
        }
        sessions.erase(fd);
    }

private:
    struct IoctlSetNvmapFD { s32_le nvmap_fd{}; };
    struct IoctlSubmit {
        u32_le cmd_buffer_count{};
        u32_le relocation_count{};
        u32_le syncpoint_count{};
        u32_le fence_count{};
    };
    struct CommandBuffer { s32 memory_id{}; u32 offset{}; s32 word_count{}; };
    struct Reloc { s32 cmdbuffer_memory{}; s32 cmdbuffer_offset{}; s32 target{}; s32 target_offset{}; };
    struct SyncptIncr { u32 id{}; u32 increments{}; u32 unk0{}; u32 unk1{}; u32 unk2{}; };
    struct IoctlGetSyncpoint { u32_le param{}; u32_le value{}; };
    struct IoctlGetWaitbase { u32_le unknown{}; u32_le value{}; };
    struct IoctlMapBuffer { u32_le num_entries{}; u32_le data_address{}; u32_le attach_host_ch_das{}; };
    struct MapBufferEntry32 { u32_le map_handle{}; u32_le map_address{}; };
    struct MapBufferEntry64 { u32_le map_handle{}; u32_le reserved{}; u64_le map_address{}; };
    struct IoctlGetClkRate { u32_le clk_rate{}; u32_le module_id{}; };

    NvResult SetNVMAPfd(IoctlSetNvmapFD& params) { nvmap_fd = params.nvmap_fd; return NvResult::Success; }
    NvResult GetSyncpoint(IoctlGetSyncpoint& params) { params.value = channel_syncpoint; return NvResult::Success; }
    NvResult GetWaitbase(IoctlGetWaitbase& params) { params.value = 0; return NvResult::Success; }
    NvResult SetSubmitTimeout(u32 timeout) { submit_timeout = timeout; return NvResult::Success; }
    NvResult GetClkRate(IoctlGetClkRate& params) { params.clk_rate = 614400000; params.module_id = 0; return NvResult::Success; }

    template <typename T>
    static size_t SliceVec(std::span<const u8> in, std::vector<T>& dst, size_t count, size_t off) {
        const size_t bytes = count * sizeof(T);
        if (dst.empty() || in.size() < off + bytes) { return 0; }
        std::memcpy(dst.data(), in.data() + off, bytes);
        return bytes;
    }

    template <typename T>
    static size_t WriteVec(std::span<u8> dst, const std::vector<T>& src, size_t off) {
        const size_t bytes = src.size() * sizeof(T);
        if (src.empty() || dst.size() < off + bytes) { return 0; }
        std::memcpy(dst.data() + off, src.data(), bytes);
        return bytes;
    }

    NvResult Submit(IoctlSubmit& params, std::span<u8> data, DeviceFD fd) {
        std::vector<CommandBuffer> cmds(params.cmd_buffer_count);
        std::vector<Reloc> relocs(params.relocation_count);
        std::vector<u32> shifts(params.relocation_count);
        std::vector<SyncptIncr> incrs(params.syncpoint_count);
        std::vector<u32> fences(params.fence_count);

        size_t off = 0;
        off += SliceVec(data, cmds, params.cmd_buffer_count, off);
        off += SliceVec(data, relocs, params.relocation_count, off);
        off += SliceVec(data, shifts, params.relocation_count, off);
        off += SliceVec(data, incrs, params.syncpoint_count, off);
        off += SliceVec(data, fences, params.fence_count, off);

        for (const SyncptIncr& incr : incrs) {
            if (incr.id >= MaxSyncPoints) { return NvResult::BadParameter; }
        }

        auto& host1x_sp = host1x.GetSyncpointManager();
        for (size_t i = 0; i < incrs.size(); ++i) {
            const u32 thresh = syncpoint_manager.IncrementSyncpointMaxExt(incrs[i].id, incrs[i].increments);
            if (i < fences.size()) { fences[i] = thresh; }
            host1x_sp.AdvanceTo(incrs[i].id, thresh);
            syncpoint_manager.UpdateMin(incrs[i].id);
        }
        if (incrs.empty() && params.fence_count > 0) {
            const u32 thresh = syncpoint_manager.IncrementSyncpointMaxExt(channel_syncpoint, 1);
            fences[0] = thresh;
            host1x_sp.AdvanceTo(channel_syncpoint, thresh);
            syncpoint_manager.UpdateMin(channel_syncpoint);
        }

        off = 0;
        off += WriteVec(data, cmds, off);
        off += WriteVec(data, relocs, off);
        off += WriteVec(data, shifts, off);
        off += WriteVec(data, incrs, off);
        off += WriteVec(data, fences, off);
        return NvResult::Success;
    }

    NvResult SubmitInline(std::span<const u8> input, std::span<const u8> inline_input,
                          std::span<u8> output, DeviceFD fd) {
        if (input.size() < sizeof(IoctlSubmit)) { return NvResult::BadParameter; }
        IoctlSubmit params{};
        std::memcpy(&params, input.data(), sizeof(params));
        std::vector<u8> payload(inline_input.begin(), inline_input.end());
        const auto res = Submit(params, payload, fd);
        if (output.size() >= sizeof(IoctlSubmit)) {
            std::memcpy(output.data(), &params, sizeof(params));
        }
        return res;
    }

    template <typename Entry, bool LowPin>
    NvResult MapEntries(const IoctlMapBuffer& params, std::span<const u8> in_entries,
                        std::span<u8> output, std::span<u8> inline_output, DeviceFD fd) {
        const size_t n = (std::min)(static_cast<size_t>(params.num_entries), in_entries.size() / sizeof(Entry));
        std::vector<Entry> entries(n);
        if (n > 0) { std::memcpy(entries.data(), in_entries.data(), n * sizeof(Entry)); }
        for (auto& e : entries) {
            const DAddr pin_addr = nvmap.PinHandle(e.map_handle, LowPin);
            e.map_address = static_cast<decltype(Entry::map_address)>(pin_addr);
            if (e.map_handle != 0) { pinned_handles[fd].push_back(e.map_handle); }
        }
        if (output.size() >= sizeof(IoctlMapBuffer)) {
            std::memcpy(output.data(), &params, sizeof(IoctlMapBuffer));
            const size_t bytes = (std::min)(output.size() - sizeof(IoctlMapBuffer), n * sizeof(Entry));
            if (bytes > 0) { std::memcpy(output.data() + sizeof(IoctlMapBuffer), entries.data(), bytes); }
        }
        if (!inline_output.empty()) {
            const size_t bytes = (std::min)(inline_output.size(), n * sizeof(Entry));
            std::memcpy(inline_output.data(), entries.data(), bytes);
        }
        return NvResult::Success;
    }

    template <typename Entry>
    NvResult UnmapEntries(const IoctlMapBuffer& params, std::span<const u8> in_entries,
                          std::span<u8> output, DeviceFD fd) {
        const size_t n = (std::min)(static_cast<size_t>(params.num_entries), in_entries.size() / sizeof(Entry));
        std::vector<Entry> entries(n);
        if (n > 0) { std::memcpy(entries.data(), in_entries.data(), n * sizeof(Entry)); }
        for (const auto& e : entries) {
            if (e.map_handle != 0) {
                nvmap.UnpinHandle(e.map_handle);
                RemovePinnedHandle(fd, e.map_handle);
            }
        }
        std::fill(output.begin(), output.end(), u8{0});
        return NvResult::Success;
    }

    NvResult MapBufferDispatch(std::span<const u8> input, std::span<u8> output,
                               std::span<u8> inline_output, DeviceFD fd) {
        if (input.size() < sizeof(IoctlMapBuffer)) { return NvResult::BadParameter; }
        IoctlMapBuffer params{};
        std::memcpy(&params, input.data(), sizeof(params));
        const auto rem = input.subspan(sizeof(IoctlMapBuffer));
        const bool is_64 = params.num_entries > 0 &&
            (rem.size() == static_cast<size_t>(params.num_entries) * sizeof(MapBufferEntry64) ||
             inline_output.size() == static_cast<size_t>(params.num_entries) * sizeof(MapBufferEntry64));
        return is_64 ? MapEntries<MapBufferEntry64, false>(params, rem, output, inline_output, fd)
                     : MapEntries<MapBufferEntry32, true>(params, rem, output, inline_output, fd);
    }

    NvResult UnmapBufferDispatch(std::span<const u8> input, std::span<u8> output, DeviceFD fd) {
        if (input.size() < sizeof(IoctlMapBuffer)) { return NvResult::BadParameter; }
        IoctlMapBuffer params{};
        std::memcpy(&params, input.data(), sizeof(params));
        const auto rem = input.subspan(sizeof(IoctlMapBuffer));
        const bool is_64 = params.num_entries > 0 &&
            rem.size() == static_cast<size_t>(params.num_entries) * sizeof(MapBufferEntry64);
        return is_64 ? UnmapEntries<MapBufferEntry64>(params, rem, output, fd)
                     : UnmapEntries<MapBufferEntry32>(params, rem, output, fd);
    }

    void RemovePinnedHandle(DeviceFD fd, u32 handle) {
        const auto it = pinned_handles.find(fd);
        if (it == pinned_handles.end()) { return; }
        if (const auto h = std::ranges::find(it->second, handle); h != it->second.end()) {
            it->second.erase(h);
        }
    }

    Tegra::Host1x::Host1x& host1x;
    NvCore::Container& core;
    NvCore::SyncpointManager& syncpoint_manager;
    NvCore::NvMap& nvmap;
    u32 channel_syncpoint{};
    s32_le nvmap_fd{};
    u32_le submit_timeout{};
    ankerl::unordered_dense::map<DeviceFD, NvCore::SessionId> sessions;
    ankerl::unordered_dense::map<DeviceFD, std::vector<u32>> pinned_handles;
};

} // namespace Service::Nvidia::Devices
