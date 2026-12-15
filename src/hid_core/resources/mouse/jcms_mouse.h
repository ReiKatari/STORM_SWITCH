// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <mutex>
#include <vector>

#include "common/common_types.h"
#include "core/hle/result.h"
#include "hid_core/hid_types.h"
#include "hid_core/resources/ring_lifo.h"

namespace Core::HID {
struct MousePosition;
}

namespace Core::Timing {
class CoreTiming;
}

namespace Kernel {
class KernelCore;
class KTransferMemory;
} // namespace Kernel

namespace Service::HID {

struct JcmsMouseState {
    s64 sampling_number{};
    s64 timestamp{};
    s32 x{};
    s32 y{};
    s32 delta_x{};
    s32 delta_y{};
    s32 scroll_x{};
    s32 scroll_y{};
    u64 buttons{};
    u32 is_connected{};
    u32 source_types{};
};
static_assert(sizeof(JcmsMouseState) == 0x38, "JcmsMouseState has unexpected size");

struct JcmsMouseSharedMemoryFormat {
    Lifo<JcmsMouseState, 17> lifo{};
};
static_assert(sizeof(JcmsMouseSharedMemoryFormat) <= 0x1000,
              "JcmsMouseSharedMemoryFormat exceeds 4KB page size");

class JcmsMouseController final {
public:
    static JcmsMouseController& Instance();

    Result RegisterMemory(Kernel::KernelCore& kernel, u8 mode, u32 parameter0, u32 parameter1,
                          u32 parameter2, u64 aruid, u64 size, Kernel::KTransferMemory* memory);

    Result SetMergedSourceTypes(u64 aruid, u32 source_types);
    Result SetButtonConfiguration(u64 aruid, u64 configuration, size_t side);
    Result SetLibraryVersion(u64 aruid);

    void ReleaseAll(Kernel::KernelCore& kernel);

    [[nodiscard]] bool HasRegisteredMemories() const;

    void Update(const Core::Timing::CoreTiming& core_timing,
                const Core::HID::MousePosition& position, Core::HID::MouseButton button_state,
                s32 delta_x, s32 delta_y, s32 scroll_x, s32 scroll_y);

private:
    JcmsMouseController() = default;

    struct Registration {
        Kernel::KTransferMemory* memory{};
        u64 aruid{};
        u64 size{};
        std::array<u32, 4> parameters{};
        u32 merged_source_types{};
        std::array<u64, 2> button_configurations{};
        bool library_version_set{};
        JcmsMouseSharedMemoryFormat shared_memory{};
    };

    Registration* FindRegistration(u64 aruid);

    mutable std::mutex mutex;
    std::vector<Registration> registrations;
};

} // namespace Service::HID
