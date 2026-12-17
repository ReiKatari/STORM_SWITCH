// SPDX-FileCopyrightText: Copyright 2024 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <mutex>
#include <span>

#include "common/common_types.h"
#include "core/hle/result.h"
#include "hid_core/hid_types.h"
#include "hid_core/resources/npad/npad_types.h"
#include "hid_core/resources/vibration/vibration_base.h"

namespace Core::HID {
enum class DeviceIndex : u8;
}

namespace Service::HID {
class NpadVibration;

/// Handles Npad request from HID interfaces
class NpadVibrationDevice final : public NpadVibrationBase {
public:
    explicit NpadVibrationDevice();

    Result Activate();
    Result Deactivate();

    Result Mount(IAbstractedPad& abstracted_pad, Core::HID::DeviceIndex index,
                 NpadVibration* handler);
    Result Unmount();

    Result SendVibrationValue(const Core::HID::VibrationValue& value);
    Result SendVibrationNotificationPattern(u32 pattern);

    Result GetActualVibrationValue(Core::HID::VibrationValue& out_value) const;

    // Switch 2 HD Rumble 2 (wideband LRA / extended envelope & sub-frame packets)
    Result SendVibrationValueV2(const Core::HID::VibrationValueV2& value);
    Result SendVibrationPacketV2(std::span<const u8> packet, u32 mode = 0);
    Result GetActualVibrationValueV2(Core::HID::VibrationValueV2& out_value) const;
    [[nodiscard]] bool IsHdRumble2Active() const noexcept;

    static Core::HID::VibrationValue DownmixV2ToV1(const Core::HID::VibrationValueV2& value);
    static bool DecodeVibrationPacketV2(std::span<const u8> packet, u32 mode,
                                        Core::HID::VibrationValueV2& out_value);

private:
    Core::HID::DeviceIndex device_index{};
    Core::HID::VibrationValueV2 last_v2_value{Core::HID::DEFAULT_VIBRATION_VALUE_V2};
    bool hd_rumble_v2_active{};
};

} // namespace Service::HID
