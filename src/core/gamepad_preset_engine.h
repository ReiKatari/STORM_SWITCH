// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "common/common_types.h"

namespace Core {

enum class GamepadFamily : u32 {
    Unknown = 0,
    Xbox = 1,
    DualSense = 2,
    DualShock4 = 3,
    SwitchPro = 4,
    EightBitDo = 5,
    Flydigi = 6,
    Bebocool = 7,
    GenericHid = 8,
};

enum class QuickInputLayout : u32 {
    Gamepad = 0,
    KeyboardMouseFps = 1,
    Touch = 2,
};

struct GamepadPresetSpec {
    GamepadFamily family{GamepadFamily::Unknown};
    const char* display_name{"Generic HID"};
    const char* button_label_style{"Switch"};
    bool swap_ab_xy{false};
    bool enable_gyro{true};
    bool enable_adaptive_rumble{true};
    u32 deadzone_percent{10};
    u32 range_percent{95};
};

class GamepadPresetEngine {
public:
    [[nodiscard]] static GamepadFamily DetectGamepadFamily(u16 vid, u16 pid,
                                                           std::string_view name) noexcept;
    [[nodiscard]] static GamepadPresetSpec GetPresetSpec(GamepadFamily family) noexcept;
    static bool ApplyPresetToPlayer(size_t player_index, const GamepadPresetSpec& spec);

    [[nodiscard]] static const char* LayoutDisplayName(QuickInputLayout layout) noexcept;
    [[nodiscard]] static QuickInputLayout GetPerGameLayout(u64 title_id);
    static void SetPerGameLayout(u64 title_id, QuickInputLayout layout);

    [[nodiscard]] static bool GetAutoSwitchOnConnect();
    static void SetAutoSwitchOnConnect(bool enabled);

    static void ApplyQuickInputLayout(QuickInputLayout layout, size_t player_index = 0);
    static bool OnPhysicalGamepadConnected(u16 vid, u16 pid, std::string_view name,
                                           size_t player_index = 0);
};

} // namespace Core
