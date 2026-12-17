// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <mutex>
#include <vector>

#include "common/common_types.h"
#include "common/vector_math.h"
#include "core/hle/result.h"
#include "hid_core/hid_types.h"
#include "hid_core/resources/ring_lifo.h"

namespace Core::HID {
class HIDCore;
struct MousePosition;
} // namespace Core::HID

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

struct JcmsDualMouseSharedMemoryFormat {
    Lifo<JcmsMouseState, 17> left_lifo{};
    Lifo<JcmsMouseState, 17> right_lifo{};
};
static_assert(sizeof(JcmsDualMouseSharedMemoryFormat) <= 0x1000,
              "JcmsDualMouseSharedMemoryFormat exceeds 4KB page size");

class JcmsMouseController final {
public:
    static constexpr u32 SOURCE_LEFT_JOYCON2 = 1U << 1;
    static constexpr u32 SOURCE_RIGHT_JOYCON2 = 1U << 2;
    static constexpr u32 SOURCE_BOTH_JOYCON2 = SOURCE_LEFT_JOYCON2 | SOURCE_RIGHT_JOYCON2;

    struct ImuSample {
        Common::Vec3f accel{};
        Common::Vec3f gyro{};
        std::array<Common::Vec3f, 3> orientation{};
        bool valid{};
    };

    static JcmsMouseController& Instance();

    void BindHidCore(Core::HID::HIDCore* hid_core_) noexcept;

    Result RegisterMemory(Kernel::KernelCore& kernel, u8 mode, u32 parameter0, u32 parameter1,
                          u32 parameter2, u64 aruid, u64 size, Kernel::KTransferMemory* memory);

    Result SetMergedSourceTypes(u64 aruid, u32 source_types);
    Result SetButtonConfiguration(u64 aruid, u64 configuration, size_t side);
    Result SetLibraryVersion(u64 aruid);

    void UpdateImuSample(size_t side, const ImuSample& sample, s64 timestamp_ns);

    void ReleaseAll(Kernel::KernelCore& kernel);

    [[nodiscard]] bool HasRegisteredMemories() const;

    void Update(const Core::Timing::CoreTiming& core_timing,
                const Core::HID::MousePosition& position, Core::HID::MouseButton button_state,
                s32 delta_x, s32 delta_y, s32 scroll_x, s32 scroll_y);

    void UpdateSide(size_t side, const Core::Timing::CoreTiming& core_timing,
                    const Core::HID::MousePosition& position, Core::HID::MouseButton button_state,
                    s32 delta_x, s32 delta_y, s32 scroll_x, s32 scroll_y);

private:
    JcmsMouseController() = default;

    struct ImuFusionState {
        f32 yaw_rad{};
        f32 pitch_rad{};
        f32 roll_rad{};
        s64 last_timestamp_ns{};
        bool active{};
    };

    struct Registration {
        Kernel::KTransferMemory* memory{};
        u64 aruid{};
        u64 size{};
        std::array<u32, 4> parameters{};
        u32 merged_source_types{};
        std::array<u64, 2> button_configurations{};
        bool library_version_set{};
        JcmsMouseSharedMemoryFormat shared_memory{};
        JcmsDualMouseSharedMemoryFormat dual_shared_memory{};
    };

    void PollControllerImuLocked(s64 timestamp_ns);
    void IntegrateImuLocked(size_t side, const ImuSample& sample, s64 timestamp_ns);
    void UpdateSidesLocked(u32 side_mask, const Core::Timing::CoreTiming& core_timing,
                           const Core::HID::MousePosition& position,
                           Core::HID::MouseButton button_state, s32 delta_x, s32 delta_y,
                           s32 scroll_x, s32 scroll_y);
    void WriteRegistrationMemoryLocked(Registration& reg) const;

    mutable std::mutex mutex;
    Core::HID::HIDCore* hid_core{};
    std::array<ImuFusionState, 2> imu_fusion{};
    std::vector<Registration> registrations;
};

} // namespace Service::HID
