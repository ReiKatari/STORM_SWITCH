// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <thread>
#include <fmt/ranges.h>
#include <math.h>

#include "common/param_package.h"
#include "common/settings.h"
#include "common/thread.h"
#include "input_common/drivers/mouse.h"

namespace InputCommon {
constexpr int update_time = 4;
constexpr float default_panning_sensitivity = 0.0010f;
constexpr float default_stick_sensitivity = 0.0006f;
constexpr float default_deadzone_counterweight = 0.01f;
constexpr float default_motion_panning_sensitivity = 2.5f;
constexpr float default_motion_sensitivity = 0.416f;
constexpr float maximum_rotation_speed = 2.0f;
constexpr float maximum_stick_range = 1.5f;
constexpr int mouse_axis_x = 0;
constexpr int mouse_axis_y = 1;
constexpr int wheel_axis_x = 2;
constexpr int wheel_axis_y = 3;
constexpr int raw_axis_x = 4;
constexpr int raw_axis_y = 5;
constexpr PadIdentifier identifier = {
    .guid = Common::UUID{},
    .port = 0,
    .pad = 0,
};

constexpr PadIdentifier motion_identifier = {
    .guid = Common::UUID{},
    .port = 0,
    .pad = 1,
};

constexpr PadIdentifier real_mouse_identifier = {
    .guid = Common::UUID{},
    .port = 1,
    .pad = 0,
};

constexpr PadIdentifier touch_identifier = {
    .guid = Common::UUID{},
    .port = 2,
    .pad = 0,
};

Mouse::Mouse(std::string input_engine_) : InputEngine(std::move(input_engine_)) {
    PreSetController(identifier);
    PreSetController(real_mouse_identifier);
    PreSetController(touch_identifier);
    PreSetController(motion_identifier);
    PreSetMotion(motion_identifier, 0);

    // Initialize all mouse axis
    PreSetAxis(identifier, mouse_axis_x);
    PreSetAxis(identifier, mouse_axis_y);
    PreSetAxis(identifier, wheel_axis_x);
    PreSetAxis(identifier, wheel_axis_y);
    PreSetAxis(real_mouse_identifier, mouse_axis_x);
    PreSetAxis(real_mouse_identifier, mouse_axis_y);
    PreSetAxis(real_mouse_identifier, wheel_axis_x);
    PreSetAxis(real_mouse_identifier, wheel_axis_y);
    PreSetAxis(real_mouse_identifier, raw_axis_x);
    PreSetAxis(real_mouse_identifier, raw_axis_y);
    PreSetAxis(touch_identifier, mouse_axis_x);
    PreSetAxis(touch_identifier, mouse_axis_y);

    // Initialize variables
    mouse_origin = {};
    last_mouse_position = {};
    wheel_position = {};
    last_mouse_change = {};
    last_motion_change = {};
    last_mouse_move_time = std::chrono::steady_clock::now();

    update_thread = std::jthread([this](std::stop_token stop_token) {
        Common::SetCurrentThreadName("MouseUpdate");
        std::unique_lock lk{update_cv_mutex};
        while (!stop_token.stop_requested()) {
            const bool active = stick_active_.load(std::memory_order_acquire) ||
                                motion_active_.load(std::memory_order_acquire);
            if (!active) {
                // I-03: Sleep completely when mouse stick/motion is idle (0 wakeups/sec).
                update_cv.wait(lk, stop_token, [this] {
                    return stick_active_.load(std::memory_order_acquire) ||
                           motion_active_.load(std::memory_order_acquire);
                });
                if (stop_token.stop_requested()) {
                    break;
                }
            }
            lk.unlock();
            NotifyChanged();
            lk.lock();
            if (stick_active_.load(std::memory_order_acquire) ||
                motion_active_.load(std::memory_order_acquire)) {
                update_cv.wait_for(lk, stop_token, std::chrono::milliseconds(update_time),
                                   [] { return false; });
            }
        }
    });
}

void Mouse::UpdateStickInput() {
    const bool panning_setting_active =
        Settings::values.mouse_panning.GetValue() ||
        Settings::values.mouse_mode.GetValue() == Settings::MouseMode::MousePanning;
    if (!panning_setting_active || !IsMousePanningEnabled()) {
        const bool was_active = stick_active_.exchange(false, std::memory_order_acq_rel);
        bool should_zero = was_active;
        {
            std::scoped_lock lock{mouse_mutex};
            last_mouse_change = {};
            smoothed_mouse_stick = {};
            if (!button_pressed) {
                should_zero = true;
            }
        }
        if (should_zero) {
            SetAxis(identifier, mouse_axis_x, 0.0f);
            SetAxis(identifier, mouse_axis_y, 0.0f);
        }
        return;
    }
    if (!stick_active_.load(std::memory_order_relaxed)) {
        return;
    }

    std::scoped_lock lock{mouse_mutex};
    const auto now = std::chrono::steady_clock::now();
    const auto idle_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(now - last_mouse_move_time).count();
    const float deadzone_counterweight =
        Settings::values.mouse_panning_deadzone_counterweight.GetValue() *
        default_deadzone_counterweight;

    // Immediately snap right stick back to (0, 0) once when physical mouse movement stops,
    // eliminating continuous camera drift after stopping the mouse (Issue #23) without idle HID spam.
    if (idle_ms >= 25) {
        last_mouse_change = {};
        smoothed_mouse_stick = {};
        stick_active_.store(false, std::memory_order_relaxed);
        SetAxis(identifier, mouse_axis_x, 0.0f);
        SetAxis(identifier, mouse_axis_y, 0.0f);
        return;
    }

    const float length = last_mouse_change.Length();
    if (length <= deadzone_counterweight * 1.02f || length < 0.005f) {
        last_mouse_change = {};
        smoothed_mouse_stick = {};
        stick_active_.store(false, std::memory_order_relaxed);
        SetAxis(identifier, mouse_axis_x, 0.0f);
        SetAxis(identifier, mouse_axis_y, 0.0f);
        return;
    }

    // Prevent input from exceeding the max range (1.0f) too much,
    // but allow some room to make it easier to sustain
    if (length > maximum_stick_range) {
        last_mouse_change /= length;
        last_mouse_change *= maximum_stick_range;
    }

    const float smooth_factor =
        std::clamp(static_cast<float>(Settings::values.mouse_panning_smoothing.GetValue()) / 100.0f,
                   0.0f, 0.90f);
    smoothed_mouse_stick = smoothed_mouse_stick * smooth_factor +
                           last_mouse_change * (1.0f - smooth_factor);

    SetAxis(identifier, mouse_axis_x, smoothed_mouse_stick.x);
    SetAxis(identifier, mouse_axis_y, -smoothed_mouse_stick.y);

    // Decay input over time
    const float clamped_length = (std::min)(1.0f, length);
    const float decay_strength = Settings::values.mouse_panning_decay_strength.GetValue();
    const float decay = 1.0f - clamped_length * clamped_length * decay_strength * 0.01f;
    const float min_decay = Settings::values.mouse_panning_min_decay.GetValue();
    const float clamped_decay = (std::min)(1.0f - min_decay / 100.0f, decay);
    last_mouse_change *= clamped_decay;

    if (last_mouse_change.Length() <= deadzone_counterweight * 1.02f ||
        last_mouse_change.Length() < 0.005f) {
        last_mouse_change = {};
    }
}

void Mouse::UpdateMotionInput() {
    if (!motion_active_.load(std::memory_order_relaxed)) {
        return;
    }
    std::scoped_lock lock{mouse_mutex};
    if (last_motion_change.x == 0.0f && last_motion_change.y == 0.0f &&
        last_motion_change.z == 0.0f) {
        motion_active_.store(false, std::memory_order_relaxed);
        const BasicMotion zero_motion{.delta_timestamp = update_time * 1000};
        SetMotion(motion_identifier, 0, zero_motion);
        return;
    }
    const float sensitivity =
        IsMousePanningEnabled() ? default_motion_panning_sensitivity : default_motion_sensitivity;

    const float rotation_velocity = std::sqrt(last_motion_change.x * last_motion_change.x +
                                              last_motion_change.y * last_motion_change.y);

    // Clamp rotation speed
    if (rotation_velocity > maximum_rotation_speed / sensitivity) {
        const float multiplier = maximum_rotation_speed / rotation_velocity / sensitivity;
        last_motion_change.x = last_motion_change.x * multiplier;
        last_motion_change.y = last_motion_change.y * multiplier;
    }

    const BasicMotion motion_data{
        .gyro_x = last_motion_change.x * sensitivity,
        .gyro_y = last_motion_change.y * sensitivity,
        .gyro_z = last_motion_change.z * sensitivity,
        .accel_x = 0,
        .accel_y = 0,
        .accel_z = 0,
        .delta_timestamp = update_time * 1000,
    };

    if (IsMousePanningEnabled()) {
        last_motion_change.x = 0;
        last_motion_change.y = 0;
    }
    last_motion_change.z = 0;

    SetMotion(motion_identifier, 0, motion_data);
}

void Mouse::ApplyPanningDelta(f32 dx, f32 dy) {
    if (dx == 0.0f && dy == 0.0f) {
        return;
    }
    std::scoped_lock lock{mouse_mutex};
    last_mouse_move_time = std::chrono::steady_clock::now();
    const float x_sensitivity =
        Settings::values.mouse_panning_x_sensitivity.GetValue() * default_panning_sensitivity;
    const float y_sensitivity =
        Settings::values.mouse_panning_y_sensitivity.GetValue() * default_panning_sensitivity;
    const float deadzone_counterweight =
        Settings::values.mouse_panning_deadzone_counterweight.GetValue() *
        default_deadzone_counterweight;

    last_motion_change += {-dy * x_sensitivity, -dx * y_sensitivity, 0};
    last_mouse_change.x += dx * x_sensitivity;
    last_mouse_change.y += dy * y_sensitivity;
    stick_active_.store(true, std::memory_order_release);
    motion_active_.store(true, std::memory_order_release);

    // Bind the mouse change to [0 <= deadzone_counterweight <= 1.0]
    const float length = last_mouse_change.Length();
    if (length < deadzone_counterweight && length != 0.0f) {
        last_mouse_change /= length;
        last_mouse_change *= deadzone_counterweight;
    }
    update_cv.notify_one();
}

void Mouse::Move(int x, int y, int center_x, int center_y) {
    if (IsMousePanningEnabled()) {
        const auto mouse_change =
            (Common::MakeVec(x, y) - Common::MakeVec(center_x, center_y)).Cast<float>();
        ApplyPanningDelta(mouse_change.x, mouse_change.y);
        return;
    }

    if (button_pressed && Settings::IsAnyMouseModeActive()) {
        const auto mouse_move = Common::MakeVec<int>(x, y) - mouse_origin;
        const float x_sensitivity =
            Settings::values.mouse_panning_x_sensitivity.GetValue() * default_stick_sensitivity;
        const float y_sensitivity =
            Settings::values.mouse_panning_y_sensitivity.GetValue() * default_stick_sensitivity;
        SetAxis(identifier, mouse_axis_x, static_cast<float>(mouse_move.x) * x_sensitivity);
        SetAxis(identifier, mouse_axis_y, static_cast<float>(-mouse_move.y) * y_sensitivity);

        {
            std::scoped_lock lock{mouse_mutex};
            last_motion_change = {
                static_cast<float>(-mouse_move.y) * x_sensitivity,
                static_cast<float>(-mouse_move.x) * y_sensitivity,
                last_motion_change.z,
            };
        }
        motion_active_.store(true, std::memory_order_release);
        update_cv.notify_one();
    }
}

void Mouse::NotifyChanged() {
    UpdateStickInput();
    UpdateMotionInput();
}

void Mouse::RawMove(s32 dx, s32 dy) {
    if (dx == 0 && dy == 0) {
        return;
    }
    raw_dx_.fetch_add(dx, std::memory_order_relaxed);
    raw_dy_.fetch_add(dy, std::memory_order_relaxed);
    if (dx != 0) {
        SetAxis(real_mouse_identifier, raw_axis_x, static_cast<f32>(dx));
        SetAxis(real_mouse_identifier, raw_axis_x, 0.0f);
    }
    if (dy != 0) {
        SetAxis(real_mouse_identifier, raw_axis_y, static_cast<f32>(dy));
        SetAxis(real_mouse_identifier, raw_axis_y, 0.0f);
    }
    if (IsMousePanningEnabled()) {
        ApplyPanningDelta(static_cast<f32>(dx), static_cast<f32>(dy));
    }
}

std::pair<s32, s32> Mouse::ConsumeRawDelta() {
    return {
        raw_dx_.exchange(0, std::memory_order_acq_rel),
        raw_dy_.exchange(0, std::memory_order_acq_rel),
    };
}

std::pair<s32, s32> Mouse::ConsumeWheelDelta() {
    return {
        raw_wheel_dx_.exchange(0, std::memory_order_acq_rel),
        raw_wheel_dy_.exchange(0, std::memory_order_acq_rel),
    };
}

void Mouse::MouseMove(f32 touch_x, f32 touch_y) {
    SetAxis(real_mouse_identifier, mouse_axis_x, touch_x);
    SetAxis(real_mouse_identifier, mouse_axis_y, touch_y);
}

void Mouse::TouchMove(f32 touch_x, f32 touch_y) {
    SetAxis(touch_identifier, mouse_axis_x, touch_x);
    SetAxis(touch_identifier, mouse_axis_y, touch_y);
}

void Mouse::PressButton(int x, int y, MouseButton button) {
    SetButton(identifier, static_cast<int>(button), true);

    if (!IsMousePanningEnabled()) {
        // Set initial analog drag parameters only outside panning mode
        mouse_origin = {x, y};
        last_mouse_position = {x, y};
        button_pressed = true;
    }
}

void Mouse::PressMouseButton(MouseButton button) {
    SetButton(real_mouse_identifier, static_cast<int>(button), true);
}

void Mouse::ReleaseMouseButton(MouseButton button) {
    SetButton(real_mouse_identifier, static_cast<int>(button), false);
}

void Mouse::PressTouchButton(f32 touch_x, f32 touch_y, MouseButton button) {
    SetAxis(touch_identifier, mouse_axis_x, touch_x);
    SetAxis(touch_identifier, mouse_axis_y, touch_y);
    SetButton(touch_identifier, static_cast<int>(button), true);
}

void Mouse::ReleaseTouchButton(MouseButton button) {
    SetButton(touch_identifier, static_cast<int>(button), false);
}

void Mouse::ReleaseButton(MouseButton button) {
    SetButton(identifier, static_cast<int>(button), false);
    SetButton(real_mouse_identifier, static_cast<int>(button), false);
    SetButton(touch_identifier, static_cast<int>(button), false);

    if (!IsMousePanningEnabled()) {
        SetAxis(identifier, mouse_axis_x, 0);
        SetAxis(identifier, mouse_axis_y, 0);
    }

    last_motion_change.x = 0;
    last_motion_change.y = 0;

    button_pressed = false;
}

void Mouse::MouseWheelChange(int x, int y) {
    wheel_position.x += x;
    wheel_position.y += y;
    raw_wheel_dx_.fetch_add(x, std::memory_order_relaxed);
    raw_wheel_dy_.fetch_add(y, std::memory_order_relaxed);
    {
        std::scoped_lock lock{mouse_mutex};
        last_motion_change.z += static_cast<f32>(y);
    }
    motion_active_.store(true, std::memory_order_release);
    update_cv.notify_one();
    SetAxis(identifier, wheel_axis_x, static_cast<f32>(wheel_position.x));
    SetAxis(identifier, wheel_axis_y, static_cast<f32>(wheel_position.y));
    if (x != 0) {
        SetAxis(real_mouse_identifier, wheel_axis_x, static_cast<f32>(x));
        SetAxis(real_mouse_identifier, wheel_axis_x, 0.0f);
    }
    if (y != 0) {
        SetAxis(real_mouse_identifier, wheel_axis_y, static_cast<f32>(y));
        SetAxis(real_mouse_identifier, wheel_axis_y, 0.0f);
    }
}

void Mouse::ReleaseAllButtons() {
    ResetButtonState();
    {
        std::scoped_lock lock{mouse_mutex};
        last_mouse_change = {};
        last_motion_change = {};
    }
    SetAxis(identifier, mouse_axis_x, 0.0f);
    SetAxis(identifier, mouse_axis_y, 0.0f);
    button_pressed = false;
}

void Mouse::ResetAllAxes() {
    {
        std::scoped_lock lock{mouse_mutex};
        last_mouse_change = {};
        smoothed_mouse_stick = {};
        last_motion_change = {};
        wheel_position = {};
        button_pressed = false;
    }
    raw_dx_.store(0, std::memory_order_release);
    raw_dy_.store(0, std::memory_order_release);
    raw_wheel_dx_.store(0, std::memory_order_release);
    raw_wheel_dy_.store(0, std::memory_order_release);
    stick_active_.store(false, std::memory_order_release);
    motion_active_.store(false, std::memory_order_release);

    SetAxis(identifier, mouse_axis_x, 0.0f);
    SetAxis(identifier, mouse_axis_y, 0.0f);
    SetAxis(identifier, wheel_axis_x, 0.0f);
    SetAxis(identifier, wheel_axis_y, 0.0f);
    SetAxis(real_mouse_identifier, wheel_axis_x, 0.0f);
    SetAxis(real_mouse_identifier, wheel_axis_y, 0.0f);
    SetAxis(real_mouse_identifier, raw_axis_x, 0.0f);
    SetAxis(real_mouse_identifier, raw_axis_y, 0.0f);
    const BasicMotion zero_motion{.delta_timestamp = update_time * 1000};
    SetMotion(motion_identifier, 0, zero_motion);
}

bool Mouse::IsMousePanningEnabled() const {
    const auto mode = Settings::values.mouse_mode.GetValue();
    if (mode != Settings::MouseMode::Off) {
        return mode == Settings::MouseMode::MousePanning;
    }
    return Settings::values.mouse_panning.GetValue();
}

std::vector<Common::ParamPackage> Mouse::GetInputDevices() const {
    std::vector<Common::ParamPackage> devices;
    devices.emplace_back(Common::ParamPackage{
        {"engine", GetEngineName()},
        {"display", "Keyboard/Mouse"},
    });
    return devices;
}

ButtonMapping Mouse::GetButtonMappingForDevice(
    [[maybe_unused]] const Common::ParamPackage& params) {
    ButtonMapping mapping = {};
    auto make_btn = [&](MouseButton btn) {
        Common::ParamPackage pkg;
        pkg.Set("engine", GetEngineName());
        pkg.Set("button", static_cast<int>(btn));
        return pkg;
    };
    mapping.insert_or_assign(Settings::NativeButton::ZR, make_btn(MouseButton::Left));
    mapping.insert_or_assign(Settings::NativeButton::ZL, make_btn(MouseButton::Right));
    mapping.insert_or_assign(Settings::NativeButton::RStick, make_btn(MouseButton::Wheel));
    return mapping;
}

AnalogMapping Mouse::GetAnalogMappingForDevice(
    [[maybe_unused]] const Common::ParamPackage& params) {
    // Only overwrite different buttons from default
    AnalogMapping mapping = {};
    Common::ParamPackage right_analog_params;
    right_analog_params.Set("engine", GetEngineName());
    right_analog_params.Set("axis_x", 0);
    right_analog_params.Set("axis_y", 1);
    right_analog_params.Set("threshold", 0.5f);
    right_analog_params.Set("range", 1.0f);
    right_analog_params.Set("deadzone", 0.0f);
    mapping.insert_or_assign(Settings::NativeAnalog::RStick, std::move(right_analog_params));
    return mapping;
}

Common::Input::ButtonNames Mouse::GetUIButtonName(const Common::ParamPackage& params) const {
    const auto button = static_cast<MouseButton>(params.Get("button", 0));
    switch (button) {
    case MouseButton::Left:
        return Common::Input::ButtonNames::ButtonLeft;
    case MouseButton::Right:
        return Common::Input::ButtonNames::ButtonRight;
    case MouseButton::Wheel:
        return Common::Input::ButtonNames::ButtonMouseWheel;
    case MouseButton::Backward:
        return Common::Input::ButtonNames::ButtonBackward;
    case MouseButton::Forward:
        return Common::Input::ButtonNames::ButtonForward;
    case MouseButton::Task:
        return Common::Input::ButtonNames::ButtonTask;
    case MouseButton::Extra:
        return Common::Input::ButtonNames::ButtonExtra;
    case MouseButton::Undefined:
    default:
        return Common::Input::ButtonNames::Undefined;
    }
}

Common::Input::ButtonNames Mouse::GetUIName(const Common::ParamPackage& params) const {
    if (params.Has("button")) {
        return GetUIButtonName(params);
    }
    if (params.Has("axis")) {
        return Common::Input::ButtonNames::Value;
    }
    if (params.Has("axis_x") && params.Has("axis_y") && params.Has("axis_z")) {
        return Common::Input::ButtonNames::Engine;
    }
    if (params.Has("motion")) {
        return Common::Input::ButtonNames::Engine;
    }

    return Common::Input::ButtonNames::Invalid;
}

} // namespace InputCommon
