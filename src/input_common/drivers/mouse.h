// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

#include "common/polyfill_thread.h"
#include "common/vector_math.h"
#include "input_common/input_engine.h"

namespace InputCommon {

enum class MouseButton {
    Left,
    Right,
    Wheel,
    Backward,
    Forward,
    Task,
    Extra,
    Undefined,
};

/**
 * A button device factory representing a keyboard. It receives keyboard events and forward them
 * to all button devices it created.
 */
class Mouse final : public InputEngine {
public:
    explicit Mouse(std::string input_engine_);

    /**
     * Signals that mouse has moved.
     * @param x the x-coordinate of the cursor
     * @param y the y-coordinate of the cursor
     * @param center_x the x-coordinate of the middle of the screen
     * @param center_y the y-coordinate of the middle of the screen
     */
    void Move(int x, int y, int center_x, int center_y);

    /**
     * Signals that real mouse has moved.
     * @param x the absolute position on the touchscreen of the cursor
     * @param y the absolute position on the touchscreen of the cursor
     */
    void MouseMove(f32 touch_x, f32 touch_y);

    /**
     * Signals that touch finger has moved.
     * @param x the absolute position on the touchscreen of the cursor
     * @param y the absolute position on the touchscreen of the cursor
     */
    void TouchMove(f32 touch_x, f32 touch_y);

    /**
     * Signals unclipped relative mouse motion for hid:mouse, JCMS, and panning.
     * @param dx horizontal delta in pixels/counts
     * @param dy vertical delta in pixels/counts
     */
    void RawMove(s32 dx, s32 dy);

    /**
     * Atomically consumes accumulated raw mouse deltas.
     */
    [[nodiscard]] std::pair<s32, s32> ConsumeRawDelta();

    /**
     * Atomically consumes accumulated mouse wheel deltas.
     */
    [[nodiscard]] std::pair<s32, s32> ConsumeWheelDelta();

    /**
     * Sets the status of a button to pressed
     * @param x the x-coordinate of the cursor
     * @param y the y-coordinate of the cursor
     * @param button the id of the button to press
     */
    void PressButton(int x, int y, MouseButton button);

    /**
     * Sets the status of a mouse button to pressed
     * @param button the id of the button to press
     */
    void PressMouseButton(MouseButton button);

    /**
     * Sets the status of a mouse button to released without touching panning or touch channels
     * @param button the id of the button to release
     */
    void ReleaseMouseButton(MouseButton button);

    /**
     * Sets the status of touch finger to pressed
     * @param x the absolute position on the touchscreen of the cursor
     * @param y the absolute position on the touchscreen of the cursor
     * @param button the id of the button to press
     */
    void PressTouchButton(f32 touch_x, f32 touch_y, MouseButton button);

    /**
     * Sets the status of touch finger to released without touching mouse or panning channels
     * @param button the id of the button to release
     */
    void ReleaseTouchButton(MouseButton button);

    /**
     * Sets the status of all buttons bound with the key to released
     * @param key_code the code of the key to release
     */
    void ReleaseButton(MouseButton button);

    /**
     * Sets the status of the mouse wheel
     * @param x delta movement in the x direction
     * @param y delta movement in the y direction
     */
    void MouseWheelChange(int x, int y);

    void ReleaseAllButtons();

    /// Immediately zeroes stick/wheel/raw axes and panning drag state
    void ResetAllAxes();

    /// @brief Notifies we changed something about the mouse state and we must update
    void NotifyChanged();

    std::vector<Common::ParamPackage> GetInputDevices() const override;
    ButtonMapping GetButtonMappingForDevice(const Common::ParamPackage& params) override;
    AnalogMapping GetAnalogMappingForDevice(const Common::ParamPackage& params) override;
    Common::Input::ButtonNames GetUIName(const Common::ParamPackage& params) const override;

private:
    void UpdateStickInput();
    void UpdateMotionInput();
    void ApplyPanningDelta(f32 dx, f32 dy);
    bool IsMousePanningEnabled() const;

    Common::Input::ButtonNames GetUIButtonName(const Common::ParamPackage& params) const;

    Common::Vec2<int> mouse_origin;
    Common::Vec2<int> last_mouse_position;
    Common::Vec2<float> last_mouse_change;
    Common::Vec2<float> smoothed_mouse_stick{};
    Common::Vec3<float> last_motion_change;
    Common::Vec2<int> wheel_position;
    bool button_pressed = false;
    std::atomic<bool> stick_active_{false};
    std::atomic<bool> motion_active_{false};
    std::atomic<s32> raw_dx_{0};
    std::atomic<s32> raw_dy_{0};
    std::atomic<s32> raw_wheel_dx_{0};
    std::atomic<s32> raw_wheel_dy_{0};
    std::chrono::steady_clock::time_point last_mouse_move_time{};
    std::mutex mouse_mutex;
    std::mutex update_cv_mutex;
    std::condition_variable_any update_cv;
    std::jthread update_thread;
};

} // namespace InputCommon
