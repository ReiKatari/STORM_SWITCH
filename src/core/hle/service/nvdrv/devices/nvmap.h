// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>
#include <ankerl/unordered_dense.h>
#include <vector>
#include "common/common_funcs.h"
#include "common/common_types.h"
#include "common/swap.h"
#include "core/hle/service/nvdrv/core/nvmap.h"
#include "core/hle/service/nvdrv/devices/nvdevice.h"

namespace Service::Nvidia::NvCore {
class Container;
} // namespace Service::Nvidia::NvCore

namespace Service::Nvidia::Devices {

class nvmap final : public nvdevice {
public:
    explicit nvmap(Core::System& system_, NvCore::Container& container);
    ~nvmap() override;

    nvmap(const nvmap&) = delete;
    nvmap& operator=(const nvmap&) = delete;

    NvResult Ioctl1(DeviceFD fd, Ioctl command, std::span<const u8> input,
                    std::span<u8> output) override;
    NvResult Ioctl2(DeviceFD fd, Ioctl command, std::span<const u8> input,
                    std::span<const u8> inline_input, std::span<u8> output) override;
    NvResult Ioctl3(DeviceFD fd, Ioctl command, std::span<const u8> input, std::span<u8> output,
                    std::span<u8> inline_output) override;

    void OnOpen(NvCore::SessionId session_id, DeviceFD fd) override;
    void OnClose(DeviceFD fd) override;

    enum class HandleParameterType : u32_le {
        Size = 1,
        Alignment = 2,
        Base = 3,
        Heap = 4,
        Kind = 5,
        IsSharedMemMapped = 6
    };

    struct IocCreateParams {
        // Input
        u32_le size{};
        // Output
        u32_le handle{};
    };
    static_assert(sizeof(IocCreateParams) == 8, "IocCreateParams has wrong size");

    struct IocFromIdParams {
        // Input
        u32_le id{};
        // Output
        u32_le handle{};
    };
    static_assert(sizeof(IocFromIdParams) == 8, "IocFromIdParams has wrong size");

    struct IocAllocParams {
        // Input
        u32_le handle{};
        u32_le heap_mask{};
        NvCore::NvMap::Handle::Flags flags{};
        u32_le align{};
        u8 kind{};
        INSERT_PADDING_BYTES(7);
        u64_le address{};
    };
    static_assert(sizeof(IocAllocParams) == 32, "IocAllocParams has wrong size");

    struct IocFreeParams {
        u32_le handle{};
        INSERT_PADDING_BYTES(4);
        u64_le address{};
        u32_le size{};
        NvCore::NvMap::Handle::Flags flags{};
    };
    static_assert(sizeof(IocFreeParams) == 24, "IocFreeParams has wrong size");

    struct IocParamParams {
        // Input
        u32_le handle{};
        HandleParameterType param{};
        // Output
        u32_le result{};
    };
    static_assert(sizeof(IocParamParams) == 12, "IocParamParams has wrong size");

    struct IocGetIdParams {
        // Output
        u32_le id{};
        // Input
        u32_le handle{};
    };
    static_assert(sizeof(IocGetIdParams) == 8, "IocGetIdParams has wrong size");

    NvResult IocCreate(IocCreateParams& params);
    NvResult IocAlloc(IocAllocParams& params, DeviceFD fd);
    NvResult IocGetId(IocGetIdParams& params);
    NvResult IocFromId(IocFromIdParams& params);
    struct IocCreate64Params {
        u64_le size{};
        u32_le handle{};
        u32_le reserved{};
    };
    static_assert(sizeof(IocCreate64Params) == 16, "IocCreate64Params has wrong size");

    struct IocParam64Params {
        u32_le handle{};
        HandleParameterType param{};
        u64_le result{};
    };
    static_assert(sizeof(IocParam64Params) == 16, "IocParam64Params has wrong size");

    struct IocCacheParams {
        u64_le addr{};
        u32_le handle{};
        u32_le len{};
        s32_le op{};
        u32_le reserved{};
    };
    static_assert(sizeof(IocCacheParams) == 24, "IocCacheParams has wrong size");

    struct IocHandlePairParams {
        u32_le handle{};
        u32_le out_value{};
    };
    static_assert(sizeof(IocHandlePairParams) == 8, "IocHandlePairParams has wrong size");

    NvResult IocCreate64(IocCreate64Params& params);
    NvResult IocParam(IocParamParams& params);
    NvResult IocParam64(IocParam64Params& params);
    NvResult IocFree(IocFreeParams& params, DeviceFD fd);
    NvResult IocCache(IocCacheParams& params);
    NvResult IocGetFd(IocHandlePairParams& params);
    NvResult IocFromFd(IocHandlePairParams& params);
    NvResult IocDupHandle(IocHandlePairParams& params);
    NvResult IocPinMult(std::span<const u8> input, std::span<const u8> inline_input,
                        std::span<u8> output, bool pin);

private:
    /// Id to use for the next handle that is created.
    u32 next_handle = 0;

    /// Id to use for the next object that is created.
    u32 next_id = 0;

    NvCore::Container& container;
    NvCore::NvMap& file;
    ankerl::unordered_dense::map<DeviceFD, NvCore::SessionId> sessions;
};

} // namespace Service::Nvidia::Devices
