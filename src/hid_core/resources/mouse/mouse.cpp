// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cmath>
#include <tuple>

#include "common/settings.h"
#include "core/core_timing.h"
#include "core/frontend/emu_window.h"
#include "core/frontend/framebuffer_layout.h"
#include "hid_core/frontend/emulated_devices.h"
#include "hid_core/hid_core.h"
#include "hid_core/resources/applet_resource.h"
#include "hid_core/resources/mouse/jcms_mouse.h"
#include "hid_core/resources/mouse/mouse.h"
#include "hid_core/resources/shared_memory_format.h"

namespace Service::HID {

namespace {
constexpr s32 MAX_WARP_DELTA = 300;
} // namespace

Mouse::Mouse(Core::HID::HIDCore& hid_core_) : ControllerBase{hid_core_} {
    emulated_devices = hid_core.GetEmulatedDevices();
}

Mouse::~Mouse() = default;

void Mouse::OnInit() {}
void Mouse::OnRelease() {}

void Mouse::OnUpdate(const Core::Timing::CoreTiming& core_timing) {
    const auto current_mouse_mode = Settings::values.mouse_mode.GetValue();
    const bool hid_mouse_active =
        current_mouse_mode == Settings::MouseMode::HidMouse ||
        (current_mouse_mode == Settings::MouseMode::Off &&
         Settings::values.mouse_enabled.GetValue() &&
         !Settings::values.mouse_panning.GetValue());
    auto& jcms = JcmsMouseController::Instance();
    const bool jcms_active = jcms.HasRegisteredMemories();

    Core::HID::MouseButton mouse_button_state{};
    Core::HID::MousePosition mouse_position_state{};
    Core::HID::AnalogStickState mouse_wheel_state{};
    s32 raw_dx = 0;
    s32 raw_dy = 0;

    if ((IsControllerActivated() && hid_mouse_active) || jcms_active) {
        mouse_button_state = emulated_devices->GetMouseButtons();
        mouse_position_state = emulated_devices->GetMousePosition();
        mouse_wheel_state = emulated_devices->GetMouseWheel();
        std::tie(raw_dx, raw_dy) = emulated_devices->ConsumeRawMouseDelta();
    }

    if (jcms_active) {
        jcms.Update(core_timing, mouse_position_state, mouse_button_state, raw_dx, raw_dy,
                    mouse_wheel_state.x, mouse_wheel_state.y);
    }

    std::scoped_lock shared_lock{*shared_mutex};
    const u64 aruid = applet_resource->GetActiveAruid();
    auto* data = applet_resource->GetAruidData(aruid);

    if (data == nullptr || !data->flag.is_assigned) {
        return;
    }

    MouseSharedMemoryFormat& shared_memory = data->shared_memory_format->mouse;

    if (!IsControllerActivated()) {
        shared_memory.mouse_lifo.buffer_count = 0;
        shared_memory.mouse_lifo.buffer_tail = 0;
        return;
    }

    next_state = {};

    const auto& last_entry = shared_memory.mouse_lifo.ReadCurrentEntry().state;
    next_state.sampling_number = last_entry.sampling_number + 1;

    if (hid_mouse_active) {
        const u32 screen_width =
            Settings::IsDockedMode() ? Layout::ScreenDocked::Width : Layout::ScreenUndocked::Width;
        const u32 screen_height = Settings::IsDockedMode() ? Layout::ScreenDocked::Height
                                                           : Layout::ScreenUndocked::Height;

        next_state.attribute.is_connected.Assign(1);
        next_state.x = static_cast<s32>(mouse_position_state.x * static_cast<f32>(screen_width));
        next_state.y = static_cast<s32>(mouse_position_state.y * static_cast<f32>(screen_height));

        if (last_entry.attribute.is_connected == 0) {
            next_state.delta_x = 0;
            next_state.delta_y = 0;
        } else if (raw_dx != 0 || raw_dy != 0) {
            next_state.delta_x = raw_dx;
            next_state.delta_y = raw_dy;
        } else {
            const s32 dx = next_state.x - last_entry.x;
            const s32 dy = next_state.y - last_entry.y;
            next_state.delta_x = (std::abs(dx) > MAX_WARP_DELTA) ? 0 : dx;
            next_state.delta_y = (std::abs(dy) > MAX_WARP_DELTA) ? 0 : dy;
        }

        next_state.delta_wheel_x = mouse_wheel_state.x;
        next_state.delta_wheel_y = mouse_wheel_state.y;
        next_state.button = mouse_button_state;
    }

    shared_memory.mouse_lifo.WriteNextEntry(next_state);
}

} // namespace Service::HID
