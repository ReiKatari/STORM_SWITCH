// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>
#include <QLinearGradient>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QTimer>
#include <QWheelEvent>

#include "hid_core/frontend/emulated_controller.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/configuration/configure_input_player_widget.h"
#include "storm_switch/configuration/configure_input_player_widget_shapes.h"

void PlayerControlPreview::DrawLeftController(QPainter& p, const QPointF center) {
    {
        using namespace Settings::NativeButton;

        // Sideview left joystick
        DrawJoystickSideview(p, center + QPoint(142, -69),
                             -stick_values[Settings::NativeAnalog::LStick].y.value, 1.15f,
                             button_values[LStick]);

        // Topview D-pad buttons
        p.setPen(colors.outline);
        button_color = colors.button;
        DrawRoundButton(p, center + QPoint(-163, -21), button_values[DLeft], 11, 5, Direction::Up);
        DrawRoundButton(p, center + QPoint(-117, -21), button_values[DRight], 11, 5, Direction::Up);

        // Topview left joystick
        DrawJoystickSideview(p, center + QPointF(-140.5f, -28),
                             -stick_values[Settings::NativeAnalog::LStick].x.value + 15.0f, 1.15f,
                             button_values[LStick]);

        // Topview minus button
        p.setPen(colors.outline);
        button_color = colors.button;
        DrawRoundButton(p, center + QPoint(-111, -22), button_values[Minus], 8, 4, Direction::Up,
                        1);

        // Left trigger
        DrawLeftTriggers(p, center, button_values[L]);
        DrawRoundButton(p, center + QPoint(151, -146), button_values[L], 8, 4, Direction::Down);
        DrawLeftZTriggers(p, center, button_values[ZL]);

        // Sideview D-pad buttons
        DrawRoundButton(p, center + QPoint(135, 14), button_values[DLeft], 5, 11, Direction::Right);
        DrawRoundButton(p, center + QPoint(135, 36), button_values[DDown], 5, 11, Direction::Right);
        DrawRoundButton(p, center + QPoint(135, -10), button_values[DUp], 5, 11, Direction::Right);
        DrawRoundButton(p, center + QPoint(135, 14), button_values[DRight], 5, 11,
                        Direction::Right);
        DrawRoundButton(p, center + QPoint(135, 71), button_values[Screenshot], 3, 8,
                        Direction::Right, 1);

        // Sideview minus button
        DrawRoundButton(p, center + QPoint(135, -118), button_values[Minus], 4, 2.66f,
                        Direction::Right, 1);

        // Sideview SL and SR buttons
        button_color = colors.slider_button;
        DrawRoundButton(p, center + QPoint(59, 52), button_values[SRLeft], 5, 12, Direction::Left);
        DrawRoundButton(p, center + QPoint(59, -69), button_values[SLLeft], 5, 12, Direction::Left);

        DrawLeftBody(p, center);

        // Left trigger top view
        DrawLeftTriggersTopView(p, center, button_values[L]);
        DrawLeftZTriggersTopView(p, center, button_values[ZL]);
    }

    {
        // Draw joysticks
        using namespace Settings::NativeAnalog;
        DrawJoystick(p,
                     center + QPointF(9, -69) +
                         (QPointF(stick_values[LStick].x.value, stick_values[LStick].y.value) * 8),
                     1.8f, button_values[Settings::NativeButton::LStick]);
        DrawRawJoystick(p, center + QPointF(-140, 90), QPointF(0, 0));
    }

    {
        // Draw motion cubes
        using namespace Settings::NativeMotion;
        p.setPen(colors.outline);
        p.setBrush(colors.transparent);
        Draw3dCube(p, center + QPointF(-140, 90),
                   motion_values[Settings::NativeMotion::MotionLeft].euler, 20.0f);
    }

    using namespace Settings::NativeButton;

    // D-pad constants
    const QPointF dpad_center = center + QPoint(9, 14);
    constexpr int dpad_distance = 23;
    constexpr int dpad_radius = 11;
    constexpr float dpad_arrow_size = 1.2f;

    // D-pad buttons
    p.setPen(colors.outline);
    button_color = colors.button;
    DrawCircleButton(p, dpad_center + QPoint(dpad_distance, 0), button_values[DRight], dpad_radius);
    DrawCircleButton(p, dpad_center + QPoint(0, dpad_distance), button_values[DDown], dpad_radius);
    DrawCircleButton(p, dpad_center + QPoint(0, -dpad_distance), button_values[DUp], dpad_radius);
    DrawCircleButton(p, dpad_center + QPoint(-dpad_distance, 0), button_values[DLeft], dpad_radius);

    // D-pad arrows
    p.setPen(colors.font2);
    p.setBrush(colors.font2);
    DrawArrow(p, dpad_center + QPoint(dpad_distance, 0), Direction::Right, dpad_arrow_size);
    DrawArrow(p, dpad_center + QPoint(0, dpad_distance), Direction::Down, dpad_arrow_size);
    DrawArrow(p, dpad_center + QPoint(0, -dpad_distance), Direction::Up, dpad_arrow_size);
    DrawArrow(p, dpad_center + QPoint(-dpad_distance, 0), Direction::Left, dpad_arrow_size);

    // SR and SL buttons
    p.setPen(colors.outline);
    button_color = colors.slider_button;
    DrawRoundButton(p, center + QPoint(155, 52), button_values[SRLeft], 5.2f, 12, Direction::None,
                    4);
    DrawRoundButton(p, center + QPoint(155, -69), button_values[SLLeft], 5.2f, 12, Direction::None,
                    4);

    // SR and SL text
    p.setPen(colors.transparent);
    p.setBrush(colors.font2);
    DrawSymbol(p, center + QPointF(155, 52), Symbol::SR, 1.0f);
    DrawSymbol(p, center + QPointF(155, -69), Symbol::SL, 1.0f);

    // Minus button
    button_color = colors.button;
    DrawMinusButton(p, center + QPoint(39, -118), button_values[Minus], 16);

    // Screenshot button
    DrawRoundButton(p, center + QPoint(26, 71), button_values[Screenshot], 8, 8);
    p.setPen(colors.font2);
    p.setBrush(colors.font2);
    DrawCircle(p, center + QPoint(26, 71), 5);

    // Draw battery
    DrawBattery(p, center + QPoint(-160, -140),
                battery_values[Core::HID::EmulatedDeviceIndex::LeftIndex]);
}

void PlayerControlPreview::DrawRightController(QPainter& p, const QPointF center) {
    {
        using namespace Settings::NativeButton;

        // Sideview right joystick
        DrawJoystickSideview(p, center + QPoint(173 - 315, 11),
                             stick_values[Settings::NativeAnalog::RStick].y.value + 10.0f, 1.15f,
                             button_values[Settings::NativeButton::RStick]);

        // Topview right joystick
        DrawJoystickSideview(p, center + QPointF(140, -28),
                             -stick_values[Settings::NativeAnalog::RStick].x.value + 15.0f, 1.15f,
                             button_values[RStick]);

        // Topview face buttons
        p.setPen(colors.outline);
        button_color = colors.button;
        DrawRoundButton(p, center + QPoint(163, -21), button_values[A], 11, 5, Direction::Up);
        DrawRoundButton(p, center + QPoint(140, -21), button_values[B], 11, 5, Direction::Up);
        DrawRoundButton(p, center + QPoint(140, -21), button_values[X], 11, 5, Direction::Up);
        DrawRoundButton(p, center + QPoint(117, -21), button_values[Y], 11, 5, Direction::Up);

        // Topview plus button
        p.setPen(colors.outline);
        button_color = colors.button;
        DrawRoundButton(p, center + QPoint(111, -22), button_values[Plus], 8, 4, Direction::Up, 1);
        DrawRoundButton(p, center + QPoint(111, -22), button_values[Plus], 2.66f, 4, Direction::Up,
                        1);

        // Right trigger
        p.setPen(colors.outline);
        button_color = colors.button;
        DrawRightTriggers(p, center, button_values[R]);
        DrawRoundButton(p, center + QPoint(-151, -146), button_values[R], 8, 4, Direction::Down);
        DrawRightZTriggers(p, center, button_values[ZR]);

        // Sideview face buttons
        DrawRoundButton(p, center + QPoint(-135, -73), button_values[A], 5, 11, Direction::Left);
        DrawRoundButton(p, center + QPoint(-135, -50), button_values[B], 5, 11, Direction::Left);
        DrawRoundButton(p, center + QPoint(-135, -95), button_values[X], 5, 11, Direction::Left);
        DrawRoundButton(p, center + QPoint(-135, -73), button_values[Y], 5, 11, Direction::Left);

        // Sideview home and plus button
        DrawRoundButton(p, center + QPoint(-135, 66), button_values[Home], 3, 12, Direction::Left);
        DrawRoundButton(p, center + QPoint(-135, -118), button_values[Plus], 4, 8, Direction::Left,
                        1);
        DrawRoundButton(p, center + QPoint(-135, -118), button_values[Plus], 4, 2.66f,
                        Direction::Left, 1);

        // Sideview SL and SR buttons
        button_color = colors.slider_button;
        DrawRoundButton(p, center + QPoint(-59, 52), button_values[SLRight], 5, 11,
                        Direction::Right);
        DrawRoundButton(p, center + QPoint(-59, -69), button_values[SRRight], 5, 11,
                        Direction::Right);

        DrawRightBody(p, center);

        // Right trigger top view
        DrawRightTriggersTopView(p, center, button_values[R]);
        DrawRightZTriggersTopView(p, center, button_values[ZR]);
    }

    {
        // Draw joysticks
        using namespace Settings::NativeAnalog;
        DrawJoystick(p,
                     center + QPointF(-9, 11) +
                         (QPointF(stick_values[RStick].x.value, stick_values[RStick].y.value) * 8),
                     1.8f, button_values[Settings::NativeButton::RStick]);
        DrawRawJoystick(p, QPointF(0, 0), center + QPointF(140, 90));
    }

    {
        // Draw motion cubes
        using namespace Settings::NativeMotion;
        p.setPen(colors.outline);
        p.setBrush(colors.transparent);
        Draw3dCube(p, center + QPointF(140, 90),
                   motion_values[Settings::NativeMotion::MotionRight].euler, 20.0f);
    }

    using namespace Settings::NativeButton;

    // Face buttons constants
    const QPointF face_center = center + QPoint(-9, -73);
    constexpr int face_distance = 23;
    constexpr int face_radius = 11;
    constexpr float text_size = 1.1f;

    // Face buttons
    p.setPen(colors.outline);
    button_color = colors.button;
    DrawCircleButton(p, face_center + QPoint(face_distance, 0), button_values[A], face_radius);
    DrawCircleButton(p, face_center + QPoint(0, face_distance), button_values[B], face_radius);
    DrawCircleButton(p, face_center + QPoint(0, -face_distance), button_values[X], face_radius);
    DrawCircleButton(p, face_center + QPoint(-face_distance, 0), button_values[Y], face_radius);

    // Face buttons text
    p.setPen(colors.transparent);
    p.setBrush(colors.font);
    DrawSymbol(p, face_center + QPoint(face_distance, 0), Symbol::A, text_size);
    DrawSymbol(p, face_center + QPoint(0, face_distance), Symbol::B, text_size);
    DrawSymbol(p, face_center + QPoint(0, -face_distance), Symbol::X, text_size);
    DrawSymbol(p, face_center + QPoint(-face_distance, 1), Symbol::Y, text_size);

    // SR and SL buttons
    p.setPen(colors.outline);
    button_color = colors.slider_button;
    DrawRoundButton(p, center + QPoint(-155, 52), button_values[SLRight], 5, 12, Direction::None,
                    4.0f);
    DrawRoundButton(p, center + QPoint(-155, -69), button_values[SRRight], 5, 12, Direction::None,
                    4.0f);

    // SR and SL text
    p.setPen(colors.transparent);
    p.setBrush(colors.font2);
    p.rotate(-180);
    DrawSymbol(p, QPointF(-center.x(), -center.y()) + QPointF(155, 69), Symbol::SR, 1.0f);
    DrawSymbol(p, QPointF(-center.x(), -center.y()) + QPointF(155, -52), Symbol::SL, 1.0f);
    p.rotate(180);

    // Plus Button
    DrawPlusButton(p, center + QPoint(-40, -118), button_values[Plus], 16);

    // Home Button
    p.setPen(colors.outline);
    button_color = colors.slider_button;
    DrawCircleButton(p, center + QPoint(-26, 66), button_values[Home], 12);
    button_color = colors.button;
    DrawCircleButton(p, center + QPoint(-26, 66), button_values[Home], 9);
    p.setPen(colors.transparent);
    p.setBrush(colors.font2);
    DrawSymbol(p, center + QPoint(-26, 66), Symbol::House, 5);

    // Draw battery
    DrawBattery(p, center + QPoint(120, -140),
                battery_values[Core::HID::EmulatedDeviceIndex::RightIndex]);
}

void PlayerControlPreview::DrawDualController(QPainter& p, const QPointF center) {
    {
        using namespace Settings::NativeButton;

        // Left/Right trigger
        DrawDualTriggers(p, center, button_values[L], button_values[R]);

        // Topview right joystick
        DrawJoystickSideview(p, center + QPointF(180, -78),
                             -stick_values[Settings::NativeAnalog::RStick].x.value + 15.0f, 1,
                             button_values[RStick]);

        // Topview face buttons
        p.setPen(colors.outline);
        button_color = colors.button;
        DrawRoundButton(p, center + QPoint(200, -71), button_values[A], 10, 5, Direction::Up);
        DrawRoundButton(p, center + QPoint(180, -71), button_values[B], 10, 5, Direction::Up);
        DrawRoundButton(p, center + QPoint(180, -71), button_values[X], 10, 5, Direction::Up);
        DrawRoundButton(p, center + QPoint(160, -71), button_values[Y], 10, 5, Direction::Up);

        // Topview plus button
        p.setPen(colors.outline);
        button_color = colors.button;
        DrawRoundButton(p, center + QPoint(154, -72), button_values[Plus], 7, 4, Direction::Up, 1);
        DrawRoundButton(p, center + QPoint(154, -72), button_values[Plus], 2.33f, 4, Direction::Up,
                        1);

        // Topview D-pad buttons
        p.setPen(colors.outline);
        button_color = colors.button;
        DrawRoundButton(p, center + QPoint(-200, -71), button_values[DLeft], 10, 5, Direction::Up);
        DrawRoundButton(p, center + QPoint(-160, -71), button_values[DRight], 10, 5, Direction::Up);

        // Topview left joystick
        DrawJoystickSideview(p, center + QPointF(-180.5f, -78),
                             -stick_values[Settings::NativeAnalog::LStick].x.value + 15.0f, 1,
                             button_values[LStick]);

        // Topview minus button
        p.setPen(colors.outline);
        button_color = colors.button;
        DrawRoundButton(p, center + QPoint(-154, -72), button_values[Minus], 7, 4, Direction::Up,
                        1);

        // Left SR and SL sideview buttons
        button_color = colors.slider_button;
        DrawRoundButton(p, center + QPoint(-20, -62), button_values[SLLeft], 4, 11,
                        Direction::Left);
        DrawRoundButton(p, center + QPoint(-20, 47), button_values[SRLeft], 4, 11, Direction::Left);

        // Right SR and SL sideview buttons
        button_color = colors.slider_button;
        DrawRoundButton(p, center + QPoint(20, 47), button_values[SLRight], 4, 11,
                        Direction::Right);
        DrawRoundButton(p, center + QPoint(20, -62), button_values[SRRight], 4, 11,
                        Direction::Right);

        DrawDualBody(p, center);

        // Right trigger top view
        DrawDualTriggersTopView(p, center, button_values[L], button_values[R]);
        DrawDualZTriggersTopView(p, center, button_values[ZL], button_values[ZR]);
    }

    {
        // Draw joysticks
        using namespace Settings::NativeAnalog;
        const auto l_stick = QPointF(stick_values[LStick].x.value, stick_values[LStick].y.value);
        const auto l_button = button_values[Settings::NativeButton::LStick];
        const auto r_stick = QPointF(stick_values[RStick].x.value, stick_values[RStick].y.value);
        const auto r_button = button_values[Settings::NativeButton::RStick];

        DrawJoystick(p, center + QPointF(-65, -65) + (l_stick * 7), 1.62f, l_button);
        DrawJoystick(p, center + QPointF(65, 12) + (r_stick * 7), 1.62f, r_button);
        DrawRawJoystick(p, center + QPointF(-180, 90), center + QPointF(180, 90));
    }

    {
        // Draw motion cubes
        using namespace Settings::NativeMotion;
        p.setPen(colors.outline);
        p.setBrush(colors.transparent);
        Draw3dCube(p, center + QPointF(-180, 90),
                   motion_values[Settings::NativeMotion::MotionLeft].euler, 20.0f);
        Draw3dCube(p, center + QPointF(180, 90),
                   motion_values[Settings::NativeMotion::MotionRight].euler, 20.0f);
    }

    using namespace Settings::NativeButton;

    // Face buttons constants
    const QPointF face_center = center + QPoint(65, -65);
    constexpr int face_distance = 20;
    constexpr int face_radius = 10;
    constexpr float text_size = 1.0f;

    // Face buttons
    p.setPen(colors.outline);
    button_color = colors.button;
    DrawCircleButton(p, face_center + QPoint(face_distance, 0), button_values[A], face_radius);
    DrawCircleButton(p, face_center + QPoint(0, face_distance), button_values[B], face_radius);
    DrawCircleButton(p, face_center + QPoint(0, -face_distance), button_values[X], face_radius);
    DrawCircleButton(p, face_center + QPoint(-face_distance, 0), button_values[Y], face_radius);

    // Face buttons text
    p.setPen(colors.transparent);
    p.setBrush(colors.font);
    DrawSymbol(p, face_center + QPoint(face_distance, 0), Symbol::A, text_size);
    DrawSymbol(p, face_center + QPoint(0, face_distance), Symbol::B, text_size);
    DrawSymbol(p, face_center + QPoint(0, -face_distance), Symbol::X, text_size);
    DrawSymbol(p, face_center + QPoint(-face_distance, 1), Symbol::Y, text_size);

    // D-pad constants
    const QPointF dpad_center = center + QPoint(-65, 12);
    constexpr int dpad_distance = 20;
    constexpr int dpad_radius = 10;
    constexpr float dpad_arrow_size = 1.1f;

    // D-pad buttons
    p.setPen(colors.outline);
    button_color = colors.button;
    DrawCircleButton(p, dpad_center + QPoint(dpad_distance, 0), button_values[DRight], dpad_radius);
    DrawCircleButton(p, dpad_center + QPoint(0, dpad_distance), button_values[DDown], dpad_radius);
    DrawCircleButton(p, dpad_center + QPoint(0, -dpad_distance), button_values[DUp], dpad_radius);
    DrawCircleButton(p, dpad_center + QPoint(-dpad_distance, 0), button_values[DLeft], dpad_radius);

    // D-pad arrows
    p.setPen(colors.font2);
    p.setBrush(colors.font2);
    DrawArrow(p, dpad_center + QPoint(dpad_distance, 0), Direction::Right, dpad_arrow_size);
    DrawArrow(p, dpad_center + QPoint(0, dpad_distance), Direction::Down, dpad_arrow_size);
    DrawArrow(p, dpad_center + QPoint(0, -dpad_distance), Direction::Up, dpad_arrow_size);
    DrawArrow(p, dpad_center + QPoint(-dpad_distance, 0), Direction::Left, dpad_arrow_size);

    // Minus and Plus button
    button_color = colors.button;
    DrawMinusButton(p, center + QPoint(-39, -106), button_values[Minus], 14);
    DrawPlusButton(p, center + QPoint(39, -106), button_values[Plus], 14);

    // Screenshot button
    p.setPen(colors.outline);
    DrawRoundButton(p, center + QPoint(-52, 63), button_values[Screenshot], 8, 8);
    p.setPen(colors.font2);
    p.setBrush(colors.font2);
    DrawCircle(p, center + QPoint(-52, 63), 5);

    // Home Button
    p.setPen(colors.outline);
    button_color = colors.slider_button;
    DrawCircleButton(p, center + QPoint(50, 60), button_values[Home], 11);
    button_color = colors.button;
    DrawCircleButton(p, center + QPoint(50, 60), button_values[Home], 8.5f);
    p.setPen(colors.transparent);
    p.setBrush(colors.font2);
    DrawSymbol(p, center + QPoint(50, 60), Symbol::House, 4.2f);

    // Draw battery
    DrawBattery(p, center + QPoint(-200, -10),
                battery_values[Core::HID::EmulatedDeviceIndex::LeftIndex]);
    DrawBattery(p, center + QPoint(160, -10),
                battery_values[Core::HID::EmulatedDeviceIndex::RightIndex]);
}

void PlayerControlPreview::DrawHandheldController(QPainter& p, const QPointF center) {
    DrawHandheldTriggers(p, center, button_values[Settings::NativeButton::L],
                         button_values[Settings::NativeButton::R]);
    DrawHandheldBody(p, center);
    {
        // Draw joysticks
        using namespace Settings::NativeAnalog;
        const auto& l_stick = QPointF(stick_values[LStick].x.value, stick_values[LStick].y.value);
        const auto& l_button = button_values[Settings::NativeButton::LStick];
        const auto& r_stick = QPointF(stick_values[RStick].x.value, stick_values[RStick].y.value);
        const auto& r_button = button_values[Settings::NativeButton::RStick];

        DrawJoystick(p, center + QPointF(-171, -41) + (l_stick * 4), 1.0f, l_button);
        DrawJoystick(p, center + QPointF(171, 8) + (r_stick * 4), 1.0f, r_button);
        DrawRawJoystick(p, center + QPointF(-50, 0), center + QPointF(50, 0));
    }

    {
        // Draw motion cubes
        using namespace Settings::NativeMotion;
        p.setPen(colors.outline);
        p.setBrush(colors.transparent);
        Draw3dCube(p, center + QPointF(0, -115),
                   motion_values[Settings::NativeMotion::MotionLeft].euler, 15.0f);
    }

    using namespace Settings::NativeButton;

    // Face buttons constants
    const QPointF face_center = center + QPoint(171, -41);
    constexpr float face_distance = 12.8f;
    constexpr float face_radius = 6.4f;
    constexpr float text_size = 0.6f;

    // Face buttons
    p.setPen(colors.outline);
    button_color = colors.button;
    DrawCircleButton(p, face_center + QPointF(face_distance, 0), button_values[A], face_radius);
    DrawCircleButton(p, face_center + QPointF(0, face_distance), button_values[B], face_radius);
    DrawCircleButton(p, face_center + QPointF(0, -face_distance), button_values[X], face_radius);
    DrawCircleButton(p, face_center + QPointF(-face_distance, 0), button_values[Y], face_radius);

    // Face buttons text
    p.setPen(colors.transparent);
    p.setBrush(colors.font);
    DrawSymbol(p, face_center + QPointF(face_distance, 0), Symbol::A, text_size);
    DrawSymbol(p, face_center + QPointF(0, face_distance), Symbol::B, text_size);
    DrawSymbol(p, face_center + QPointF(0, -face_distance), Symbol::X, text_size);
    DrawSymbol(p, face_center + QPointF(-face_distance, 1), Symbol::Y, text_size);

    // D-pad constants
    const QPointF dpad_center = center + QPoint(-171, 8);
    constexpr float dpad_distance = 12.8f;
    constexpr float dpad_radius = 6.4f;
    constexpr float dpad_arrow_size = 0.68f;

    // D-pad buttons
    p.setPen(colors.outline);
    button_color = colors.button;
    DrawCircleButton(p, dpad_center + QPointF(dpad_distance, 0), button_values[DRight],
                     dpad_radius);
    DrawCircleButton(p, dpad_center + QPointF(0, dpad_distance), button_values[DDown], dpad_radius);
    DrawCircleButton(p, dpad_center + QPointF(0, -dpad_distance), button_values[DUp], dpad_radius);
    DrawCircleButton(p, dpad_center + QPointF(-dpad_distance, 0), button_values[DLeft],
                     dpad_radius);

    // D-pad arrows
    p.setPen(colors.font2);
    p.setBrush(colors.font2);
    DrawArrow(p, dpad_center + QPointF(dpad_distance, 0), Direction::Right, dpad_arrow_size);
    DrawArrow(p, dpad_center + QPointF(0, dpad_distance), Direction::Down, dpad_arrow_size);
    DrawArrow(p, dpad_center + QPointF(0, -dpad_distance), Direction::Up, dpad_arrow_size);
    DrawArrow(p, dpad_center + QPointF(-dpad_distance, 0), Direction::Left, dpad_arrow_size);

    // ZL and ZR buttons
    p.setPen(colors.outline);
    DrawTriggerButton(p, center + QPoint(-210, -120), Direction::Left, button_values[ZL]);
    DrawTriggerButton(p, center + QPoint(210, -120), Direction::Right, button_values[ZR]);
    p.setPen(colors.transparent);
    p.setBrush(colors.font);
    DrawSymbol(p, center + QPoint(-210, -120), Symbol::ZL, 1.5f);
    DrawSymbol(p, center + QPoint(210, -120), Symbol::ZR, 1.5f);

    // Minus and Plus button
    p.setPen(colors.outline);
    button_color = colors.button;
    DrawMinusButton(p, center + QPoint(-155, -67), button_values[Minus], 8);
    DrawPlusButton(p, center + QPoint(155, -67), button_values[Plus], 8);

    // Screenshot button
    p.setPen(colors.outline);
    DrawRoundButton(p, center + QPoint(-162, 39), button_values[Screenshot], 5, 5);
    p.setPen(colors.font2);
    p.setBrush(colors.font2);
    DrawCircle(p, center + QPoint(-162, 39), 3);

    // Home Button
    p.setPen(colors.outline);
    button_color = colors.slider_button;
    DrawCircleButton(p, center + QPoint(161, 37), button_values[Home], 7);
    button_color = colors.button;
    DrawCircleButton(p, center + QPoint(161, 37), button_values[Home], 5);
    p.setPen(colors.transparent);
    p.setBrush(colors.font2);
    DrawSymbol(p, center + QPoint(161, 37), Symbol::House, 2.75f);

    // Draw battery
    DrawBattery(p, center + QPoint(-188, 95),
                battery_values[Core::HID::EmulatedDeviceIndex::LeftIndex]);
    DrawBattery(p, center + QPoint(150, 95),
                battery_values[Core::HID::EmulatedDeviceIndex::RightIndex]);
}


void PlayerControlPreview::DrawGCController(QPainter& p, const QPointF center) {
    DrawGCTriggers(p, center, trigger_values[0], trigger_values[1]);
    DrawGCButtonZ(p, center, button_values[Settings::NativeButton::R]);
    DrawGCBody(p, center);
    {
        // Draw joysticks
        using namespace Settings::NativeAnalog;
        const auto l_stick = QPointF(stick_values[LStick].x.value, stick_values[LStick].y.value);
        const auto r_stick = QPointF(stick_values[RStick].x.value, stick_values[RStick].y.value);
        DrawGCJoystick(p, center + QPointF(-111, -44) + (l_stick * 10), {});
        button_color = colors.button2;
        DrawCircleButton(p, center + QPointF(61, 37) + (r_stick * 9.5f), {}, 15);
        p.setPen(colors.transparent);
        p.setBrush(colors.font);
        DrawSymbol(p, center + QPointF(61, 37) + (r_stick * 9.5f), Symbol::C, 1.0f);
        DrawRawJoystick(p, center + QPointF(-198, -125), center + QPointF(198, -125));
    }

    using namespace Settings::NativeButton;

    // Face buttons constants
    constexpr float text_size = 1.1f;

    // Face buttons
    p.setPen(colors.outline);
    button_color = colors.button;
    DrawCircleButton(p, center + QPoint(111, -44), button_values[A], 21);
    DrawCircleButton(p, center + QPoint(70, -23), button_values[B], 13);
    DrawGCButtonX(p, center, button_values[Settings::NativeButton::X]);
    DrawGCButtonY(p, center, button_values[Settings::NativeButton::Y]);

    // Face buttons text
    p.setPen(colors.transparent);
    p.setBrush(colors.font);
    DrawSymbol(p, center + QPoint(111, -44), Symbol::A, 1.5f);
    DrawSymbol(p, center + QPoint(70, -23), Symbol::B, text_size);
    DrawSymbol(p, center + QPoint(151, -53), Symbol::X, text_size);
    DrawSymbol(p, center + QPoint(100, -83), Symbol::Y, text_size);

    // D-pad buttons
    const QPointF dpad_position = center + QPoint(-61, 37);
    const float dpad_size = 0.8f;
    DrawArrowButton(p, dpad_position, Direction::Up, button_values[DUp], dpad_size);
    DrawArrowButton(p, dpad_position, Direction::Left, button_values[DLeft], dpad_size);
    DrawArrowButton(p, dpad_position, Direction::Right, button_values[DRight], dpad_size);
    DrawArrowButton(p, dpad_position, Direction::Down, button_values[DDown], dpad_size);
    DrawArrowButtonOutline(p, dpad_position, dpad_size);

    // Minus and Plus buttons
    p.setPen(colors.outline);
    DrawCircleButton(p, center + QPoint(0, -44), button_values[Plus], 8);

    // Draw battery
    DrawBattery(p, center + QPoint(-20, 110),
                battery_values[Core::HID::EmulatedDeviceIndex::LeftIndex]);
}

void PlayerControlPreview::DrawGCBody(QPainter& p, const QPointF center) {
    std::array<QPointF, gc_left_body.size() / 2> qleft_handle;
    std::array<QPointF, gc_left_body.size() / 2> qright_handle;
    std::array<QPointF, gc_body.size()> qbody;
    std::array<QPointF, 8> left_hex;
    std::array<QPointF, 8> right_hex;
    constexpr float angle = 2.f * float(M_PI) / 8.f;

    for (std::size_t point = 0; point < gc_left_body.size() / 2; ++point) {
        const float body_x = gc_left_body[point * 2 + 0];
        const float body_y = gc_left_body[point * 2 + 1];

        qleft_handle[point] = center + QPointF(body_x, body_y);
        qright_handle[point] = center + QPointF(-body_x, body_y);
    }
    for (std::size_t point = 0; point < gc_body.size() / 2; ++point) {
        const float body_x = gc_body[point * 2 + 0];
        const float body_y = gc_body[point * 2 + 1];

        qbody[point] = center + QPointF(body_x, body_y);
        qbody[gc_body.size() - 1 - point] = center + QPointF(-body_x, body_y);
    }
    for (std::size_t point = 0; point < 8; ++point) {
        const float point_cos = std::cos(point * angle);
        const float point_sin = std::sin(point * angle);

        left_hex[point] = center + QPointF(34 * point_cos - 111, 34 * point_sin - 44);
        right_hex[point] = center + QPointF(26 * point_cos + 61, 26 * point_sin + 37);
    }

    // Draw body
    p.setPen(colors.outline);
    p.setBrush(colors.primary);
    DrawPolygon(p, qbody);

    // Draw left handle body
    p.setBrush(colors.left);
    DrawPolygon(p, qleft_handle);

    // Draw right handle body
    p.setBrush(colors.right);
    DrawPolygon(p, qright_handle);

    DrawText(p, center + QPoint(0, -58), 4.7f, tr("START/PAUSE"));

    // Draw right joystick body
    p.setBrush(colors.button);
    DrawCircle(p, center + QPointF(61, 37), 23.5f);

    // Draw joystick details
    p.setBrush(colors.transparent);
    DrawPolygon(p, left_hex);
    DrawPolygon(p, right_hex);
}

void PlayerControlPreview::DrawHandheldBody(QPainter& p, const QPointF center) {
    const std::size_t body_outline_end = handheld_body.size() / 2 - 6;
    const std::size_t bezel_outline_end = handheld_bezel.size() / 2 - 6;
    const std::size_t bezel_inline_size = 4;
    const std::size_t bezel_inline_start = 35;
    std::array<QPointF, left_joycon_body.size() / 2> left_joycon;
    std::array<QPointF, left_joycon_body.size() / 2> right_joycon;
    std::array<QPointF, handheld_body.size() / 2> qhandheld_body;
    std::array<QPointF, body_outline_end> qhandheld_body_outline;
    std::array<QPointF, handheld_bezel.size() / 2> qhandheld_bezel;
    std::array<QPointF, bezel_inline_size> qhandheld_bezel_inline;
    std::array<QPointF, bezel_outline_end> qhandheld_bezel_outline;
    std::array<QPointF, handheld_buttons.size() / 2> qhandheld_buttons;

    for (std::size_t point = 0; point < left_joycon_body.size() / 2; ++point) {
        left_joycon[point] =
            center + QPointF(left_joycon_body[point * 2], left_joycon_body[point * 2 + 1]);
        right_joycon[point] =
            center + QPointF(-left_joycon_body[point * 2], left_joycon_body[point * 2 + 1]);
    }
    for (std::size_t point = 0; point < body_outline_end; ++point) {
        qhandheld_body_outline[point] =
            center + QPointF(handheld_body[point * 2], handheld_body[point * 2 + 1]);
    }
    for (std::size_t point = 0; point < handheld_body.size() / 2; ++point) {
        qhandheld_body[point] =
            center + QPointF(handheld_body[point * 2], handheld_body[point * 2 + 1]);
    }
    for (std::size_t point = 0; point < handheld_bezel.size() / 2; ++point) {
        qhandheld_bezel[point] =
            center + QPointF(handheld_bezel[point * 2], handheld_bezel[point * 2 + 1]);
    }
    for (std::size_t point = 0; point < bezel_outline_end; ++point) {
        qhandheld_bezel_outline[point] =
            center + QPointF(handheld_bezel[point * 2], handheld_bezel[point * 2 + 1]);
    }
    for (std::size_t point = 0; point < bezel_inline_size; ++point) {
        qhandheld_bezel_inline[point] =
            center + QPointF(handheld_bezel[(point + bezel_inline_start) * 2],
                             handheld_bezel[(point + bezel_inline_start) * 2 + 1]);
    }
    for (std::size_t point = 0; point < handheld_buttons.size() / 2; ++point) {
        qhandheld_buttons[point] =
            center + QPointF(handheld_buttons[point * 2], handheld_buttons[point * 2 + 1]);
    }

    // Draw left joycon
    p.setPen(colors.outline);
    p.setBrush(colors.left);
    DrawPolygon(p, left_joycon);

    // Draw right joycon
    p.setPen(colors.outline);
    p.setBrush(colors.right);
    DrawPolygon(p, right_joycon);

    // Draw Handheld buttons
    p.setPen(colors.outline);
    p.setBrush(colors.button);
    DrawPolygon(p, qhandheld_buttons);

    // Draw handheld body
    p.setPen(colors.transparent);
    p.setBrush(colors.primary);
    DrawPolygon(p, qhandheld_body);
    p.setPen(colors.outline);
    p.setBrush(colors.transparent);
    DrawPolygon(p, qhandheld_body_outline);

    // Draw Handheld bezel
    p.setPen(colors.transparent);
    p.setBrush(colors.button);
    DrawPolygon(p, qhandheld_bezel);
    p.setPen(colors.outline);
    p.setBrush(colors.transparent);
    DrawPolygon(p, qhandheld_bezel_outline);
    DrawPolygon(p, qhandheld_bezel_inline);
}

void PlayerControlPreview::DrawDualBody(QPainter& p, const QPointF center) {
    std::array<QPointF, left_joycon_body.size() / 2> left_joycon;
    std::array<QPointF, left_joycon_body.size() / 2> right_joycon;
    std::array<QPointF, left_joycon_slider.size() / 2> qleft_joycon_slider;
    std::array<QPointF, left_joycon_slider.size() / 2> qright_joycon_slider;
    std::array<QPointF, left_joycon_slider_topview.size() / 2> qleft_joycon_slider_topview;
    std::array<QPointF, left_joycon_slider_topview.size() / 2> qright_joycon_slider_topview;
    std::array<QPointF, left_joycon_topview.size() / 2> qleft_joycon_topview;
    std::array<QPointF, left_joycon_topview.size() / 2> qright_joycon_topview;
    constexpr float size = 1.61f;
    constexpr float size2 = 0.9f;
    constexpr float offset = 209.3f;

    for (std::size_t point = 0; point < left_joycon_body.size() / 2; ++point) {
        const float body_x = left_joycon_body[point * 2 + 0];
        const float body_y = left_joycon_body[point * 2 + 1];

        left_joycon[point] = center + QPointF(body_x * size + offset, body_y * size - 1);
        right_joycon[point] = center + QPointF(-body_x * size - offset, body_y * size - 1);
    }
    for (std::size_t point = 0; point < left_joycon_slider.size() / 2; ++point) {
        const float slider_x = left_joycon_slider[point * 2 + 0];
        const float slider_y = left_joycon_slider[point * 2 + 1];

        qleft_joycon_slider[point] = center + QPointF(slider_x, slider_y);
        qright_joycon_slider[point] = center + QPointF(-slider_x, slider_y);
    }
    for (std::size_t point = 0; point < left_joycon_topview.size() / 2; ++point) {
        const float top_view_x = left_joycon_topview[point * 2 + 0];
        const float top_view_y = left_joycon_topview[point * 2 + 1];

        qleft_joycon_topview[point] =
            center + QPointF(top_view_x * size2 - 52, top_view_y * size2 - 52);
        qright_joycon_topview[point] =
            center + QPointF(-top_view_x * size2 + 52, top_view_y * size2 - 52);
    }
    for (std::size_t point = 0; point < left_joycon_slider_topview.size() / 2; ++point) {
        const float top_view_x = left_joycon_slider_topview[point * 2 + 0];
        const float top_view_y = left_joycon_slider_topview[point * 2 + 1];

        qleft_joycon_slider_topview[point] =
            center + QPointF(top_view_x * size2 - 52, top_view_y * size2 - 52);
        qright_joycon_slider_topview[point] =
            center + QPointF(-top_view_x * size2 + 52, top_view_y * size2 - 52);
    }

    // right joycon body
    p.setPen(colors.outline);
    p.setBrush(colors.right);
    DrawPolygon(p, right_joycon);

    // Left joycon body
    p.setPen(colors.outline);
    p.setBrush(colors.left);
    DrawPolygon(p, left_joycon);

    // Slider release button top view
    p.setBrush(colors.button);
    DrawRoundRectangle(p, center + QPoint(-149, -108), 12, 11, 2);
    DrawRoundRectangle(p, center + QPoint(149, -108), 12, 11, 2);

    // Joycon slider top view
    p.setBrush(colors.slider);
    DrawPolygon(p, qleft_joycon_slider_topview);
    p.drawLine(center + QPointF(-133.8f, -99.0f), center + QPointF(-133.8f, -78.5f));
    DrawPolygon(p, qright_joycon_slider_topview);
    p.drawLine(center + QPointF(133.8f, -99.0f), center + QPointF(133.8f, -78.5f));

    // Joycon body top view
    p.setBrush(colors.left);
    DrawPolygon(p, qleft_joycon_topview);
    p.setBrush(colors.right);
    DrawPolygon(p, qright_joycon_topview);

    // Right Sideview body
    p.setBrush(colors.slider);
    DrawPolygon(p, qright_joycon_slider);

    // Left Sideview body
    p.setBrush(colors.slider);
    DrawPolygon(p, qleft_joycon_slider);
}

void PlayerControlPreview::DrawLeftBody(QPainter& p, const QPointF center) {
    std::array<QPointF, left_joycon_body.size() / 2> left_joycon;
    std::array<QPointF, left_joycon_sideview.size() / 2> qleft_joycon_sideview;
    std::array<QPointF, left_joycon_body_trigger.size() / 2> qleft_joycon_trigger;
    std::array<QPointF, left_joycon_slider.size() / 2> qleft_joycon_slider;
    std::array<QPointF, left_joycon_slider_topview.size() / 2> qleft_joycon_slider_topview;
    std::array<QPointF, left_joycon_topview.size() / 2> qleft_joycon_topview;
    constexpr float size = 1.78f;
    constexpr float size2 = 1.1115f;
    constexpr float offset = 312.39f;
    constexpr float offset2 = 335;

    for (std::size_t point = 0; point < left_joycon_body.size() / 2; ++point) {
        left_joycon[point] = center + QPointF(left_joycon_body[point * 2] * size + offset,
                                              left_joycon_body[point * 2 + 1] * size - 1);
    }

    for (std::size_t point = 0; point < left_joycon_sideview.size() / 2; ++point) {
        qleft_joycon_sideview[point] =
            center + QPointF(left_joycon_sideview[point * 2] * size2 + offset2,
                             left_joycon_sideview[point * 2 + 1] * size2 + 2);
    }
    for (std::size_t point = 0; point < left_joycon_slider.size() / 2; ++point) {
        qleft_joycon_slider[point] = center + QPointF(left_joycon_slider[point * 2] * size2 + 81,
                                                      left_joycon_slider[point * 2 + 1] * size2);
    }
    for (std::size_t point = 0; point < left_joycon_body_trigger.size() / 2; ++point) {
        qleft_joycon_trigger[point] =
            center + QPointF(left_joycon_body_trigger[point * 2] * size2 + offset2,
                             left_joycon_body_trigger[point * 2 + 1] * size2 + 2);
    }
    for (std::size_t point = 0; point < left_joycon_topview.size() / 2; ++point) {
        qleft_joycon_topview[point] =
            center + QPointF(left_joycon_topview[point * 2], left_joycon_topview[point * 2 + 1]);
    }
    for (std::size_t point = 0; point < left_joycon_slider_topview.size() / 2; ++point) {
        qleft_joycon_slider_topview[point] =
            center + QPointF(left_joycon_slider_topview[point * 2],
                             left_joycon_slider_topview[point * 2 + 1]);
    }

    // Joycon body
    p.setPen(colors.outline);
    p.setBrush(colors.left);
    DrawPolygon(p, left_joycon);
    DrawPolygon(p, qleft_joycon_trigger);

    // Slider release button top view
    p.setBrush(colors.button);
    DrawRoundRectangle(p, center + QPoint(-107, -62), 14, 12, 2);

    // Joycon slider top view
    p.setBrush(colors.slider);
    DrawPolygon(p, qleft_joycon_slider_topview);
    p.drawLine(center + QPointF(-91.1f, -51.7f), center + QPointF(-91.1f, -26.5f));

    // Joycon body top view
    p.setBrush(colors.left);
    DrawPolygon(p, qleft_joycon_topview);

    // Slider release button
    p.setBrush(colors.button);
    DrawRoundRectangle(p, center + QPoint(175, -110), 12, 14, 2);

    // Sideview body
    p.setBrush(colors.left);
    DrawPolygon(p, qleft_joycon_sideview);
    p.setBrush(colors.slider);
    DrawPolygon(p, qleft_joycon_slider);

    const QPointF sideview_center = QPointF(155, 0) + center;

    // Sideview slider body
    p.setBrush(colors.slider);
    DrawRoundRectangle(p, sideview_center + QPointF(0, -5), 28, 253, 3);
    p.setBrush(colors.button2);
    DrawRoundRectangle(p, sideview_center + QPointF(0, 97), 22.44f, 44.66f, 3);

    // Slider decorations
    p.setPen(colors.outline);
    p.setBrush(colors.slider_arrow);
    DrawArrow(p, sideview_center + QPoint(0, 83), Direction::Down, 2.2f);
    DrawArrow(p, sideview_center + QPoint(0, 96), Direction::Down, 2.2f);
    DrawArrow(p, sideview_center + QPoint(0, 109), Direction::Down, 2.2f);
    DrawCircle(p, sideview_center + QPointF(0, 19), 4.44f);

    // LED indicators
    const float led_size = 5.0f;
    const QPointF led_position = sideview_center + QPointF(0, -36);
    int led_count = 0;
    p.setBrush(led_pattern.position1 ? colors.led_on : colors.led_off);
    DrawRectangle(p, led_position + QPointF(0, 12 * led_count++), led_size, led_size);
    p.setBrush(led_pattern.position2 ? colors.led_on : colors.led_off);
    DrawRectangle(p, led_position + QPointF(0, 12 * led_count++), led_size, led_size);
    p.setBrush(led_pattern.position3 ? colors.led_on : colors.led_off);
    DrawRectangle(p, led_position + QPointF(0, 12 * led_count++), led_size, led_size);
    p.setBrush(led_pattern.position4 ? colors.led_on : colors.led_off);
    DrawRectangle(p, led_position + QPointF(0, 12 * led_count++), led_size, led_size);
}

void PlayerControlPreview::DrawRightBody(QPainter& p, const QPointF center) {
    std::array<QPointF, left_joycon_body.size() / 2> right_joycon;
    std::array<QPointF, left_joycon_sideview.size() / 2> qright_joycon_sideview;
    std::array<QPointF, left_joycon_body_trigger.size() / 2> qright_joycon_trigger;
    std::array<QPointF, left_joycon_slider.size() / 2> qright_joycon_slider;
    std::array<QPointF, left_joycon_slider_topview.size() / 2> qright_joycon_slider_topview;
    std::array<QPointF, left_joycon_topview.size() / 2> qright_joycon_topview;
    constexpr float size = 1.78f;
    constexpr float size2 = 1.1115f;
    constexpr float offset = 312.39f;
    constexpr float offset2 = 335;

    for (std::size_t point = 0; point < left_joycon_body.size() / 2; ++point) {
        right_joycon[point] = center + QPointF(-left_joycon_body[point * 2] * size - offset,
                                               left_joycon_body[point * 2 + 1] * size - 1);
    }

    for (std::size_t point = 0; point < left_joycon_sideview.size() / 2; ++point) {
        qright_joycon_sideview[point] =
            center + QPointF(-left_joycon_sideview[point * 2] * size2 - offset2,
                             left_joycon_sideview[point * 2 + 1] * size2 + 2);
    }
    for (std::size_t point = 0; point < left_joycon_body_trigger.size() / 2; ++point) {
        qright_joycon_trigger[point] =
            center + QPointF(-left_joycon_body_trigger[point * 2] * size2 - offset2,
                             left_joycon_body_trigger[point * 2 + 1] * size2 + 2);
    }
    for (std::size_t point = 0; point < left_joycon_slider.size() / 2; ++point) {
        qright_joycon_slider[point] = center + QPointF(-left_joycon_slider[point * 2] * size2 - 81,
                                                       left_joycon_slider[point * 2 + 1] * size2);
    }
    for (std::size_t point = 0; point < left_joycon_topview.size() / 2; ++point) {
        qright_joycon_topview[point] =
            center + QPointF(-left_joycon_topview[point * 2], left_joycon_topview[point * 2 + 1]);
    }
    for (std::size_t point = 0; point < left_joycon_slider_topview.size() / 2; ++point) {
        qright_joycon_slider_topview[point] =
            center + QPointF(-left_joycon_slider_topview[point * 2],
                             left_joycon_slider_topview[point * 2 + 1]);
    }

    // Joycon body
    p.setPen(colors.outline);
    p.setBrush(colors.left);
    DrawPolygon(p, right_joycon);
    DrawPolygon(p, qright_joycon_trigger);

    // Slider release button top view
    p.setBrush(colors.button);
    DrawRoundRectangle(p, center + QPoint(107, -62), 14, 12, 2);

    // Joycon slider top view
    p.setBrush(colors.slider);
    DrawPolygon(p, qright_joycon_slider_topview);
    p.drawLine(center + QPointF(91.1f, -51.7f), center + QPointF(91.1f, -26.5f));

    // Joycon body top view
    p.setBrush(colors.left);
    DrawPolygon(p, qright_joycon_topview);

    // Slider release button
    p.setBrush(colors.button);
    DrawRoundRectangle(p, center + QPoint(-175, -110), 12, 14, 2);

    // Sideview body
    p.setBrush(colors.left);
    DrawPolygon(p, qright_joycon_sideview);
    p.setBrush(colors.slider);
    DrawPolygon(p, qright_joycon_slider);

    const QPointF sideview_center = QPointF(-155, 0) + center;

    // Sideview slider body
    p.setBrush(colors.slider);
    DrawRoundRectangle(p, sideview_center + QPointF(0, -5), 28, 253, 3);
    p.setBrush(colors.button2);
    DrawRoundRectangle(p, sideview_center + QPointF(0, 97), 22.44f, 44.66f, 3);

    // Slider decorations
    p.setPen(colors.outline);
    p.setBrush(colors.slider_arrow);
    DrawArrow(p, sideview_center + QPoint(0, 83), Direction::Down, 2.2f);
    DrawArrow(p, sideview_center + QPoint(0, 96), Direction::Down, 2.2f);
    DrawArrow(p, sideview_center + QPoint(0, 109), Direction::Down, 2.2f);
    DrawCircle(p, sideview_center + QPointF(0, 19), 4.44f);

    // LED indicators
    const float led_size = 5.0f;
    const QPointF led_position = sideview_center + QPointF(0, -36);
    int led_count = 0;
    p.setBrush(led_pattern.position1 ? colors.led_on : colors.led_off);
    DrawRectangle(p, led_position + QPointF(0, 12 * led_count++), led_size, led_size);
    p.setBrush(led_pattern.position2 ? colors.led_on : colors.led_off);
    DrawRectangle(p, led_position + QPointF(0, 12 * led_count++), led_size, led_size);
    p.setBrush(led_pattern.position3 ? colors.led_on : colors.led_off);
    DrawRectangle(p, led_position + QPointF(0, 12 * led_count++), led_size, led_size);
    p.setBrush(led_pattern.position4 ? colors.led_on : colors.led_off);
    DrawRectangle(p, led_position + QPointF(0, 12 * led_count++), led_size, led_size);
}


void PlayerControlPreview::DrawGCTriggers(QPainter& p, const QPointF center,
                                          Common::Input::TriggerStatus left_trigger,
                                          Common::Input::TriggerStatus right_trigger) {
    std::array<QPointF, left_gc_trigger.size() / 2> qleft_trigger;
    std::array<QPointF, left_gc_trigger.size() / 2> qright_trigger;

    for (std::size_t point = 0; point < left_gc_trigger.size() / 2; ++point) {
        const float trigger_x = left_gc_trigger[point * 2 + 0];
        const float trigger_y = left_gc_trigger[point * 2 + 1];

        qleft_trigger[point] =
            center + QPointF(trigger_x, trigger_y + (left_trigger.analog.value * 10.0f));
        qright_trigger[point] =
            center + QPointF(-trigger_x, trigger_y + (right_trigger.analog.value * 10.0f));
    }

    // Left trigger
    p.setPen(colors.outline);
    p.setBrush(left_trigger.pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qleft_trigger);

    // Right trigger
    p.setBrush(right_trigger.pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qright_trigger);

    // Draw L text
    p.setPen(colors.transparent);
    p.setBrush(colors.font);
    DrawSymbol(p, center + QPointF(-132, -119 + (left_trigger.analog.value * 10.0f)), Symbol::L,
               1.7f);

    // Draw R text
    p.setPen(colors.transparent);
    p.setBrush(colors.font);
    DrawSymbol(p, center + QPointF(121.5f, -119 + (right_trigger.analog.value * 10.0f)), Symbol::R,
               1.7f);
}

void PlayerControlPreview::DrawHandheldTriggers(QPainter& p, const QPointF center,
                                                const Common::Input::ButtonStatus& left_pressed,
                                                const Common::Input::ButtonStatus& right_pressed) {
    std::array<QPointF, left_joycon_trigger.size() / 2> qleft_trigger;
    std::array<QPointF, left_joycon_trigger.size() / 2> qright_trigger;

    for (std::size_t point = 0; point < left_joycon_trigger.size() / 2; ++point) {
        const float left_trigger_x = left_joycon_trigger[point * 2 + 0];
        const float left_trigger_y = left_joycon_trigger[point * 2 + 1];

        qleft_trigger[point] =
            center + QPointF(left_trigger_x, left_trigger_y + (left_pressed.value ? 0.5f : 0));
        qright_trigger[point] =
            center + QPointF(-left_trigger_x, left_trigger_y + (right_pressed.value ? 0.5f : 0));
    }

    // Left trigger
    p.setPen(colors.outline);
    p.setBrush(left_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qleft_trigger);

    // Right trigger
    p.setBrush(right_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qright_trigger);
}

void PlayerControlPreview::DrawDualTriggers(QPainter& p, const QPointF center,
                                            const Common::Input::ButtonStatus& left_pressed,
                                            const Common::Input::ButtonStatus& right_pressed) {
    std::array<QPointF, left_joycon_trigger.size() / 2> qleft_trigger;
    std::array<QPointF, left_joycon_trigger.size() / 2> qright_trigger;
    constexpr float size = 1.62f;
    constexpr float offset = 210.6f;
    for (std::size_t point = 0; point < left_joycon_trigger.size() / 2; ++point) {
        const float left_trigger_x = left_joycon_trigger[point * 2 + 0];
        const float left_trigger_y = left_joycon_trigger[point * 2 + 1];

        qleft_trigger[point] =
            center + QPointF(left_trigger_x * size + offset,
                             left_trigger_y * size + (left_pressed.value ? 0.5f : 0));
        qright_trigger[point] =
            center + QPointF(-left_trigger_x * size - offset,
                             left_trigger_y * size + (right_pressed.value ? 0.5f : 0));
    }

    // Left trigger
    p.setPen(colors.outline);
    p.setBrush(left_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qleft_trigger);

    // Right trigger
    p.setBrush(right_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qright_trigger);
}

void PlayerControlPreview::DrawDualTriggersTopView(
    QPainter& p, const QPointF center, const Common::Input::ButtonStatus& left_pressed,
    const Common::Input::ButtonStatus& right_pressed) {
    std::array<QPointF, left_joystick_L_topview.size() / 2> qleft_trigger;
    std::array<QPointF, left_joystick_L_topview.size() / 2> qright_trigger;
    constexpr float size = 0.9f;

    for (std::size_t point = 0; point < left_joystick_L_topview.size() / 2; ++point) {
        const float top_view_x = left_joystick_L_topview[point * 2 + 0];
        const float top_view_y = left_joystick_L_topview[point * 2 + 1];

        qleft_trigger[point] = center + QPointF(top_view_x * size - 50, top_view_y * size - 52);
    }
    for (std::size_t point = 0; point < left_joystick_L_topview.size() / 2; ++point) {
        const float top_view_x = left_joystick_L_topview[point * 2 + 0];
        const float top_view_y = left_joystick_L_topview[point * 2 + 1];

        qright_trigger[point] = center + QPointF(-top_view_x * size + 50, top_view_y * size - 52);
    }

    p.setPen(colors.outline);
    p.setBrush(left_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qleft_trigger);
    p.setBrush(right_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qright_trigger);

    // Draw L text
    p.setPen(colors.transparent);
    p.setBrush(colors.font2);
    DrawSymbol(p, center + QPointF(-183, -84), Symbol::L, 1.0f);

    // Draw R text
    p.setPen(colors.transparent);
    p.setBrush(colors.font2);
    DrawSymbol(p, center + QPointF(177, -84), Symbol::R, 1.0f);
}

void PlayerControlPreview::DrawDualZTriggersTopView(
    QPainter& p, const QPointF center, const Common::Input::ButtonStatus& left_pressed,
    const Common::Input::ButtonStatus& right_pressed) {
    std::array<QPointF, left_joystick_ZL_topview.size() / 2> qleft_trigger;
    std::array<QPointF, left_joystick_ZL_topview.size() / 2> qright_trigger;
    constexpr float size = 0.9f;

    for (std::size_t point = 0; point < left_joystick_ZL_topview.size() / 2; ++point) {
        qleft_trigger[point] =
            center + QPointF(left_joystick_ZL_topview[point * 2] * size - 52,
                             left_joystick_ZL_topview[point * 2 + 1] * size - 52);
    }
    for (std::size_t point = 0; point < left_joystick_ZL_topview.size() / 2; ++point) {
        qright_trigger[point] =
            center + QPointF(-left_joystick_ZL_topview[point * 2] * size + 52,
                             left_joystick_ZL_topview[point * 2 + 1] * size - 52);
    }

    p.setPen(colors.outline);
    p.setBrush(left_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qleft_trigger);
    p.setBrush(right_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qright_trigger);

    // Draw ZL text
    p.setPen(colors.transparent);
    p.setBrush(colors.font2);
    DrawSymbol(p, center + QPointF(-180, -113), Symbol::ZL, 1.0f);

    // Draw ZR text
    p.setPen(colors.transparent);
    p.setBrush(colors.font2);
    DrawSymbol(p, center + QPointF(180, -113), Symbol::ZR, 1.0f);
}

void PlayerControlPreview::DrawLeftTriggers(QPainter& p, const QPointF center,
                                            const Common::Input::ButtonStatus& left_pressed) {
    std::array<QPointF, left_joycon_trigger.size() / 2> qleft_trigger;
    constexpr float size = 1.78f;
    constexpr float offset = 311.5f;

    for (std::size_t point = 0; point < left_joycon_trigger.size() / 2; ++point) {
        qleft_trigger[point] = center + QPointF(left_joycon_trigger[point * 2] * size + offset,
                                                left_joycon_trigger[point * 2 + 1] * size -
                                                    (left_pressed.value ? 0.5f : 1.0f));
    }

    p.setPen(colors.outline);
    p.setBrush(left_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qleft_trigger);
}

void PlayerControlPreview::DrawLeftZTriggers(QPainter& p, const QPointF center,
                                             const Common::Input::ButtonStatus& left_pressed) {
    std::array<QPointF, left_joycon_sideview_zl.size() / 2> qleft_trigger;
    constexpr float size = 1.1115f;
    constexpr float offset2 = 335;

    for (std::size_t point = 0; point < left_joycon_sideview_zl.size() / 2; ++point) {
        qleft_trigger[point] = center + QPointF(left_joycon_sideview_zl[point * 2] * size + offset2,
                                                left_joycon_sideview_zl[point * 2 + 1] * size +
                                                    (left_pressed.value ? 1.5f : 1.0f));
    }

    p.setPen(colors.outline);
    p.setBrush(left_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qleft_trigger);
    p.drawArc(center.x() + 158, center.y() + (left_pressed.value ? -203.5f : -204.0f), 77, 77,
              225 * 16, 44 * 16);
}

void PlayerControlPreview::DrawLeftTriggersTopView(
    QPainter& p, const QPointF center, const Common::Input::ButtonStatus& left_pressed) {
    std::array<QPointF, left_joystick_L_topview.size() / 2> qleft_trigger;

    for (std::size_t point = 0; point < left_joystick_L_topview.size() / 2; ++point) {
        qleft_trigger[point] = center + QPointF(left_joystick_L_topview[point * 2],
                                                left_joystick_L_topview[point * 2 + 1]);
    }

    p.setPen(colors.outline);
    p.setBrush(left_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qleft_trigger);

    // Draw L text
    p.setPen(colors.transparent);
    p.setBrush(colors.font2);
    DrawSymbol(p, center + QPointF(-143, -36), Symbol::L, 1.0f);
}

void PlayerControlPreview::DrawLeftZTriggersTopView(
    QPainter& p, const QPointF center, const Common::Input::ButtonStatus& left_pressed) {
    std::array<QPointF, left_joystick_ZL_topview.size() / 2> qleft_trigger;

    for (std::size_t point = 0; point < left_joystick_ZL_topview.size() / 2; ++point) {
        qleft_trigger[point] = center + QPointF(left_joystick_ZL_topview[point * 2],
                                                left_joystick_ZL_topview[point * 2 + 1]);
    }

    p.setPen(colors.outline);
    p.setBrush(left_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qleft_trigger);

    // Draw ZL text
    p.setPen(colors.transparent);
    p.setBrush(colors.font2);
    DrawSymbol(p, center + QPointF(-140, -68), Symbol::ZL, 1.0f);
}

void PlayerControlPreview::DrawRightTriggers(QPainter& p, const QPointF center,
                                             const Common::Input::ButtonStatus& right_pressed) {
    std::array<QPointF, left_joycon_trigger.size() / 2> qright_trigger;
    constexpr float size = 1.78f;
    constexpr float offset = 311.5f;

    for (std::size_t point = 0; point < left_joycon_trigger.size() / 2; ++point) {
        qright_trigger[point] = center + QPointF(-left_joycon_trigger[point * 2] * size - offset,
                                                 left_joycon_trigger[point * 2 + 1] * size -
                                                     (right_pressed.value ? 0.5f : 1.0f));
    }

    p.setPen(colors.outline);
    p.setBrush(right_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qright_trigger);
}

void PlayerControlPreview::DrawRightZTriggers(QPainter& p, const QPointF center,
                                              const Common::Input::ButtonStatus& right_pressed) {
    std::array<QPointF, left_joycon_sideview_zl.size() / 2> qright_trigger;
    constexpr float size = 1.1115f;
    constexpr float offset2 = 335;

    for (std::size_t point = 0; point < left_joycon_sideview_zl.size() / 2; ++point) {
        qright_trigger[point] =
            center + QPointF(-left_joycon_sideview_zl[point * 2] * size - offset2,
                             left_joycon_sideview_zl[point * 2 + 1] * size +
                                 (right_pressed.value ? 0.5f : 0) + 1);
    }

    p.setPen(colors.outline);
    p.setBrush(right_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qright_trigger);
    p.drawArc(center.x() - 236, center.y() + (right_pressed.value ? -203.5f : -204.0f), 77, 77,
              271 * 16, 44 * 16);
}

void PlayerControlPreview::DrawRightTriggersTopView(
    QPainter& p, const QPointF center, const Common::Input::ButtonStatus& right_pressed) {
    std::array<QPointF, left_joystick_L_topview.size() / 2> qright_trigger;

    for (std::size_t point = 0; point < left_joystick_L_topview.size() / 2; ++point) {
        qright_trigger[point] = center + QPointF(-left_joystick_L_topview[point * 2],
                                                 left_joystick_L_topview[point * 2 + 1]);
    }

    p.setPen(colors.outline);
    p.setBrush(right_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qright_trigger);

    // Draw R text
    p.setPen(colors.transparent);
    p.setBrush(colors.font2);
    DrawSymbol(p, center + QPointF(137, -36), Symbol::R, 1.0f);
}

void PlayerControlPreview::DrawRightZTriggersTopView(
    QPainter& p, const QPointF center, const Common::Input::ButtonStatus& right_pressed) {
    std::array<QPointF, left_joystick_ZL_topview.size() / 2> qright_trigger;

    for (std::size_t point = 0; point < left_joystick_ZL_topview.size() / 2; ++point) {
        qright_trigger[point] = center + QPointF(-left_joystick_ZL_topview[point * 2],
                                                 left_joystick_ZL_topview[point * 2 + 1]);
    }

    p.setPen(colors.outline);
    p.setBrush(right_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qright_trigger);

    // Draw ZR text
    p.setPen(colors.transparent);
    p.setBrush(colors.font2);
    DrawSymbol(p, center + QPointF(140, -68), Symbol::ZR, 1.0f);
}

