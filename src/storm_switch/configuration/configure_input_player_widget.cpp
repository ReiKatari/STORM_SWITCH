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

PlayerControlPreview::PlayerControlPreview(QWidget* parent) : QFrame(parent) {
    is_controller_set = false;
    setCursor(Qt::OpenHandCursor);
    update_timer = new QTimer(this);
    connect(update_timer, &QTimer::timeout, this, QOverload<>::of(&PlayerControlPreview::UpdateInput));
}

void PlayerControlPreview::showEvent(QShowEvent* event) {
    QFrame::showEvent(event);
    if (update_timer && !update_timer->isActive()) {
        update_timer->start(16);
    }
}

void PlayerControlPreview::hideEvent(QHideEvent* event) {
    if (update_timer && update_timer->isActive()) {
        update_timer->stop();
    }
    QFrame::hideEvent(event);
}

PlayerControlPreview::~PlayerControlPreview() {
    UnloadController();
};

void PlayerControlPreview::SetController(Core::HID::EmulatedController* controller_) {
    UnloadController();
    is_controller_set = true;
    controller = controller_;
    Core::HID::ControllerUpdateCallback engine_callback{
        .on_change = [this](Core::HID::ControllerTriggerType type) { ControllerUpdate(type); },
        .is_npad_service = false,
    };
    callback_key = controller->SetCallback(engine_callback);
    ControllerUpdate(Core::HID::ControllerTriggerType::All);
}

void PlayerControlPreview::UnloadController() {
    if (is_controller_set) {
        controller->DeleteCallback(callback_key);
        is_controller_set = false;
    }
}

void PlayerControlPreview::BeginMappingButton(std::size_t button_id) {
    button_mapping_index = button_id;
    mapping_active = true;
}

void PlayerControlPreview::BeginMappingAnalog(std::size_t stick_id) {
    button_mapping_index = Settings::NativeButton::LStick + stick_id;
    analog_mapping_index = stick_id;
    mapping_active = true;
}

void PlayerControlPreview::EndMapping() {
    button_mapping_index = Settings::NativeButton::BUTTON_NS_END;
    analog_mapping_index = Settings::NativeAnalog::NumAnalogs;
    mapping_active = false;
    blink_counter = 0;
    ResetInputs();
}

void PlayerControlPreview::UpdateColors() {
    const auto theme = QIcon::themeName();
    if (theme.contains(QStringLiteral("day"))) {
        colors.outline = QColor(0, 0, 0);
        colors.primary = QColor(225, 225, 225);
        colors.button = QColor(109, 111, 114);
        colors.button2 = QColor(77, 80, 84);
        colors.slider_arrow = QColor(65, 68, 73);
        colors.font2 = QColor(0, 0, 0);
        colors.indicator = QColor(37, 99, 235);
        colors.deadzone = QColor(170, 0, 0);
        colors.slider_button = QColor(153, 149, 149);
    } else {
        colors.primary = QColor(204, 204, 204);
        colors.button = QColor(35, 38, 41);
        colors.button2 = QColor(26, 27, 30);
        colors.slider_arrow = QColor(14, 15, 18);
        colors.font2 = QColor(255, 255, 255);
        colors.deadzone = QColor(204, 136, 136);
        colors.slider_button = colors.button;

        if (theme.contains(QStringLiteral("midnight"))) {
            colors.outline = QColor(145, 145, 175);
            colors.indicator = QColor(192, 132, 252);
        } else if (theme.contains(QStringLiteral("cyberpunk"))) {
            colors.outline = QColor(252, 238, 10);
            colors.indicator = QColor(252, 238, 10);
        } else if (theme.contains(QStringLiteral("gothic"))) {
            colors.outline = QColor(225, 29, 72);
            colors.indicator = QColor(255, 30, 86);
        } else {
            // storm_night (default)
            colors.outline = QColor(160, 160, 160);
            colors.indicator = QColor(0, 242, 254);
        }
    }

    // Constant colors
    colors.highlight = QColor(170, 0, 0);
    colors.highlight2 = QColor(119, 0, 0);
    colors.slider = QColor(103, 106, 110);
    colors.transparent = QColor(0, 0, 0, 0);
    colors.font = QColor(255, 255, 255);
    colors.led_on = QColor(255, 255, 0);
    colors.led_off = QColor(170, 238, 255);
    colors.indicator2 = QColor(59, 165, 93);
    colors.charging = QColor(250, 168, 26);
    colors.button_turbo = QColor(217, 158, 4);

    colors.left = colors.primary;
    colors.right = colors.primary;

    switch (current_skin) {
    case ControllerSkin::ClassicBlack:
    default:
        colors.primary = QColor(38, 42, 50, 232);
        colors.left = QColor(32, 35, 42);
        colors.right = QColor(32, 35, 42);
        colors.grip_left_highlight = QColor(68, 74, 86);
        colors.grip_right_highlight = QColor(68, 74, 86);
        colors.grip_left_shadow = QColor(16, 18, 22);
        colors.grip_right_shadow = QColor(16, 18, 22);
        colors.body_inner = QColor(22, 26, 32, 195);
        colors.body_rim = QColor(88, 96, 112);
        colors.emblem = QColor(205, 170, 82, 210);
        colors.emblem_secondary = QColor(18, 68, 52, 210);
        colors.home_led = QColor(0, 220, 255);
        break;

    case ControllerSkin::Xenoblade2:
        colors.primary = QColor(34, 37, 44, 242);
        colors.left = QColor(224, 34, 74);
        colors.right = QColor(224, 34, 74);
        colors.grip_left_highlight = QColor(255, 98, 134);
        colors.grip_right_highlight = QColor(255, 98, 134);
        colors.grip_left_shadow = QColor(132, 14, 40);
        colors.grip_right_shadow = QColor(132, 14, 40);
        colors.body_inner = QColor(26, 22, 30, 210);
        colors.body_rim = QColor(245, 68, 106);
        colors.emblem = QColor(0, 252, 196);
        colors.emblem_secondary = QColor(255, 218, 68);
        colors.home_led = QColor(0, 252, 196);
        break;

    case ControllerSkin::SmashBrosUltimate:
        colors.primary = QColor(30, 33, 38, 244);
        colors.left = QColor(242, 245, 250);
        colors.right = QColor(242, 245, 250);
        colors.grip_left_highlight = QColor(255, 255, 255);
        colors.grip_right_highlight = QColor(255, 255, 255);
        colors.grip_left_shadow = QColor(162, 168, 178);
        colors.grip_right_shadow = QColor(162, 168, 178);
        colors.body_inner = QColor(20, 22, 26, 210);
        colors.body_rim = QColor(215, 222, 235);
        colors.emblem = QColor(248, 250, 255, 240);
        colors.emblem_secondary = QColor(255, 195, 65, 220);
        colors.home_led = QColor(255, 220, 90);
        break;

    case ControllerSkin::ZeldaTotk:
        colors.primary = QColor(28, 32, 38, 245);
        colors.left = QColor(24, 27, 33);
        colors.right = QColor(246, 246, 242);
        colors.grip_left_highlight = QColor(58, 64, 75);
        colors.grip_right_highlight = QColor(255, 255, 255);
        colors.grip_left_shadow = QColor(12, 14, 18);
        colors.grip_right_shadow = QColor(182, 180, 172);
        colors.body_inner = QColor(18, 22, 26, 215);
        colors.body_rim = QColor(228, 180, 48);
        colors.emblem = QColor(52, 238, 184);
        colors.emblem_secondary = QColor(238, 192, 52);
        colors.home_led = QColor(52, 238, 184);
        break;

    case ControllerSkin::Splatoon3:
        colors.primary = QColor(32, 34, 42, 242);
        colors.left = QColor(222, 255, 28);
        colors.right = QColor(126, 36, 245);
        colors.grip_left_highlight = QColor(244, 255, 118);
        colors.grip_right_highlight = QColor(184, 102, 255);
        colors.grip_left_shadow = QColor(148, 178, 10);
        colors.grip_right_shadow = QColor(68, 14, 152);
        colors.body_inner = QColor(24, 22, 34, 210);
        colors.body_rim = QColor(222, 255, 28);
        colors.emblem = QColor(222, 255, 28, 235);
        colors.emblem_secondary = QColor(146, 52, 255, 235);
        colors.home_led = QColor(222, 255, 28);
        break;

    case ControllerSkin::MonsterHunterRise:
        colors.primary = QColor(34, 36, 42, 245);
        colors.left = QColor(44, 47, 54);
        colors.right = QColor(44, 47, 54);
        colors.grip_left_highlight = QColor(82, 86, 98);
        colors.grip_right_highlight = QColor(82, 86, 98);
        colors.grip_left_shadow = QColor(20, 22, 26);
        colors.grip_right_shadow = QColor(20, 22, 26);
        colors.body_inner = QColor(22, 24, 28, 215);
        colors.body_rim = QColor(232, 186, 68);
        colors.emblem = QColor(238, 192, 72);
        colors.emblem_secondary = QColor(186, 88, 255);
        colors.home_led = QColor(192, 118, 255);
        break;

    case ControllerSkin::PokemonScarletViolet:
        colors.primary = QColor(30, 32, 40, 244);
        colors.left = QColor(235, 42, 58);
        colors.right = QColor(82, 62, 228);
        colors.grip_left_highlight = QColor(255, 102, 118);
        colors.grip_right_highlight = QColor(138, 122, 255);
        colors.grip_left_shadow = QColor(145, 18, 30);
        colors.grip_right_shadow = QColor(38, 28, 142);
        colors.body_inner = QColor(22, 24, 32, 210);
        colors.body_rim = QColor(255, 192, 64);
        colors.emblem = QColor(255, 192, 56);
        colors.emblem_secondary = QColor(120, 235, 255);
        colors.home_led = QColor(255, 85, 95);
        break;

    case ControllerSkin::CyberStorm:
        // Official Nintendo Switch Pro Controller - Splatoon 2 Edition (Neon Green & Neon Pink)
        colors.primary = QColor(34, 37, 44, 242);
        colors.left = QColor(62, 214, 42);
        colors.right = QColor(238, 42, 108);
        colors.grip_left_highlight = QColor(126, 244, 104);
        colors.grip_right_highlight = QColor(255, 112, 162);
        colors.grip_left_shadow = QColor(24, 128, 18);
        colors.grip_right_shadow = QColor(144, 16, 62);
        colors.body_inner = QColor(22, 25, 31, 212);
        colors.body_rim = QColor(78, 84, 96);
        colors.emblem = QColor(62, 214, 42, 165);
        colors.emblem_secondary = QColor(238, 42, 108, 165);
        colors.home_led = QColor(62, 230, 100);
        break;
    }

    if (controller != nullptr) {
        const auto color_left = controller->GetColorsValues()[0].body;
        const auto color_right = controller->GetColorsValues()[1].body;
        if (color_left != 0 && color_right != 0 &&
            controller_type != Core::HID::NpadStyleIndex::Fullkey) {
            colors.left = QColor(color_left);
            colors.right = QColor(color_right);
        }
    }
}

void PlayerControlPreview::ResetInputs() {
    button_values.fill({
        .value = false,
    });
    stick_values.fill({
        .x = {.value = 0, .properties = {0, 1, 0}},
        .y = {.value = 0, .properties = {0, 1, 0}},
    });
    trigger_values.fill({
        .analog = {.value = 0, .properties = {0, 1, 0}},
        .pressed = {.value = false},
    });
    update();
}

void PlayerControlPreview::ControllerUpdate(Core::HID::ControllerTriggerType type) {
    if (type == Core::HID::ControllerTriggerType::All) {
        ControllerUpdate(Core::HID::ControllerTriggerType::Color);
        ControllerUpdate(Core::HID::ControllerTriggerType::Type);
        ControllerUpdate(Core::HID::ControllerTriggerType::Connected);
        ControllerUpdate(Core::HID::ControllerTriggerType::Button);
        ControllerUpdate(Core::HID::ControllerTriggerType::Stick);
        ControllerUpdate(Core::HID::ControllerTriggerType::Trigger);
        ControllerUpdate(Core::HID::ControllerTriggerType::Battery);
        ControllerUpdate(Core::HID::ControllerTriggerType::Motion);
        return;
    }


    switch (type) {
    case Core::HID::ControllerTriggerType::Connected:
        is_connected = true;
        led_pattern = controller->GetLedPattern();
        needs_redraw = true;
        break;
    case Core::HID::ControllerTriggerType::Disconnected:
        is_connected = false;
        led_pattern.raw = 0;
        needs_redraw = true;
        break;
    case Core::HID::ControllerTriggerType::Type:
        controller_type = controller->GetNpadStyleIndex(true);
        needs_redraw = true;
        break;
    case Core::HID::ControllerTriggerType::Color:
        UpdateColors();
        needs_redraw = true;
        break;
    case Core::HID::ControllerTriggerType::Button:
        button_values = controller->GetButtonsValues();
        needs_redraw = true;
        break;
    case Core::HID::ControllerTriggerType::Stick:
        using namespace Settings::NativeAnalog;
        stick_values = controller->GetSticksValues();
        // Y axis is inverted
        stick_values[LStick].y.value = -stick_values[LStick].y.value;
        stick_values[LStick].y.raw_value = -stick_values[LStick].y.raw_value;
        stick_values[RStick].y.value = -stick_values[RStick].y.value;
        stick_values[RStick].y.raw_value = -stick_values[RStick].y.raw_value;
        needs_redraw = true;
        break;
    case Core::HID::ControllerTriggerType::Trigger:
        trigger_values = controller->GetTriggersValues();
        needs_redraw = true;
        break;
    case Core::HID::ControllerTriggerType::Battery:
        battery_values = controller->GetBatteryValues();
        needs_redraw = true;
        break;
    case Core::HID::ControllerTriggerType::Motion:
        motion_values = controller->GetMotions();
        needs_redraw = true;
        break;
    default:
        break;
    }
}

void PlayerControlPreview::UpdateInput() {
    if (mapping_active) {
        for (std::size_t index = 0; index < button_values.size(); ++index) {
            bool blink = index == button_mapping_index;
            if (analog_mapping_index == Settings::NativeAnalog::NumAnalogs) {
                blink &= blink_counter > 25;
            }
            if (button_values[index].value != blink) {
                needs_redraw = true;
            }
            button_values[index].value = blink;
        }

        for (std::size_t index = 0; index < stick_values.size(); ++index) {
            const bool blink_analog = index == analog_mapping_index;
            if (blink_analog) {
                needs_redraw = true;
                stick_values[index].x.value = blink_counter < 25 ? -blink_counter / 25.0f : 0;
                stick_values[index].y.value =
                    blink_counter > 25 ? -(blink_counter - 25) / 25.0f : 0;
            }
        }
    } else if (is_controller_set && controller != nullptr) {
        // Continuous direct hardware polling from physical gamepad
        const auto new_buttons = controller->GetButtonsValues();
        for (std::size_t i = 0; i < new_buttons.size() && i < button_values.size(); ++i) {
            if (new_buttons[i].value != button_values[i].value) {
                button_values[i] = new_buttons[i];
                needs_redraw = true;
            }
        }

        using namespace Settings::NativeAnalog;
        auto new_sticks = controller->GetSticksValues();
        new_sticks[LStick].y.value = -new_sticks[LStick].y.value;
        new_sticks[LStick].y.raw_value = -new_sticks[LStick].y.raw_value;
        new_sticks[RStick].y.value = -new_sticks[RStick].y.value;
        new_sticks[RStick].y.raw_value = -new_sticks[RStick].y.raw_value;
        for (std::size_t s = 0; s < new_sticks.size() && s < stick_values.size(); ++s) {
            if (std::abs(new_sticks[s].x.value - stick_values[s].x.value) > 0.005f ||
                std::abs(new_sticks[s].y.value - stick_values[s].y.value) > 0.005f) {
                stick_values[s] = new_sticks[s];
                needs_redraw = true;
            }
        }

        const auto new_triggers = controller->GetTriggersValues();
        for (std::size_t t = 0; t < new_triggers.size() && t < trigger_values.size(); ++t) {
            if (new_triggers[t].pressed.value != trigger_values[t].pressed.value ||
                std::abs(new_triggers[t].analog.value - trigger_values[t].analog.value) > 0.005f) {
                trigger_values[t] = new_triggers[t];
                needs_redraw = true;
            }
        }

        // Direct hardware polling of Motion / Gyroscope
        if (!is_gyro_dragging) {
            const auto new_motions = controller->GetMotions();
            for (std::size_t m = 0; m < new_motions.size() && m < motion_values.size(); ++m) {
                if (std::abs(new_motions[m].euler.x - motion_values[m].euler.x) > 0.001f ||
                    std::abs(new_motions[m].euler.y - motion_values[m].euler.y) > 0.001f ||
                    std::abs(new_motions[m].euler.z - motion_values[m].euler.z) > 0.001f) {
                    motion_values[m] = new_motions[m];
                    needs_redraw = true;
                }
            }
        }

        // Direct hardware polling of Battery
        const auto new_batteries = controller->GetBatteryValues();
        for (std::size_t b = 0; b < new_batteries.size() && b < battery_values.size(); ++b) {
            if (new_batteries[b] != battery_values[b]) {
                battery_values[b] = new_batteries[b];
                needs_redraw = true;
            }
        }
    }

    // Smooth gyro animation interpolation towards target euler angles
    {
        const auto& target_euler = motion_values[Settings::NativeMotion::MotionLeft].euler;
        const float dx = target_euler.x - smooth_euler.x;
        const float dy = target_euler.y - smooth_euler.y;
        const float dz = target_euler.z - smooth_euler.z;
        if (std::abs(dx) > 0.0005f || std::abs(dy) > 0.0005f || std::abs(dz) > 0.0005f) {
            smooth_euler.x += dx * 0.35f;
            smooth_euler.y += dy * 0.35f;
            smooth_euler.z += dz * 0.35f;
            needs_redraw = true;
        }
    }

    if (needs_redraw) {
        needs_redraw = false;
        update();
    }

    if (mapping_active) {
        blink_counter = (blink_counter + 1) % 50;
    }
}

void PlayerControlPreview::SetSkin(ControllerSkin skin) {
    current_skin = skin;
    UpdateColors();
    update();
}

void PlayerControlPreview::ResetView() {
    rot_x = 0.0f;
    rot_y = 0.0f;
    zoom = 1.0f;
    is_rear_view = false;
    smooth_euler = {};
    motion_values[Settings::NativeMotion::MotionLeft].euler = {};
    update();
}


void PlayerControlPreview::SetRotation(float rx, float ry, float z) {
    rot_x = std::clamp(rx, -75.0f, 75.0f);
    rot_y = ry;
    while (rot_y > 180.0f) {
        rot_y -= 360.0f;
    }
    while (rot_y < -180.0f) {
        rot_y += 360.0f;
    }
    is_rear_view = (std::abs(rot_y) > 90.0f);
    zoom = std::clamp(z, 0.65f, 2.0f);
    update();
}

void PlayerControlPreview::ToggleRearView() {
    if (std::abs(rot_y) <= 90.0f) {
        rot_y = 180.0f;
        rot_x = 0.0f;
        is_rear_view = true;
    } else {
        rot_y = 0.0f;
        rot_x = 0.0f;
        is_rear_view = false;
    }
    update();
}

void PlayerControlPreview::SetRearView(bool rear) {
    if (is_rear_view != rear) {
        is_rear_view = rear;
        rot_x = 0.0f;
        rot_y = rear ? 180.0f : 0.0f;
        update();
    }
}

void PlayerControlPreview::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        is_mouse_dragging = true;
        last_mouse_pos = event->pos();
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    if (event->button() == Qt::RightButton) {
        is_gyro_dragging = true;
        last_mouse_pos = event->pos();
        event->accept();
        return;
    }
    QFrame::mousePressEvent(event);
}

void PlayerControlPreview::mouseMoveEvent(QMouseEvent* event) {
    if (is_mouse_dragging) {
        const QPoint delta = event->pos() - last_mouse_pos;
        last_mouse_pos = event->pos();
        rot_y += static_cast<float>(delta.x()) * 0.55f;
        while (rot_y > 180.0f) {
            rot_y -= 360.0f;
        }
        while (rot_y < -180.0f) {
            rot_y += 360.0f;
        }
        rot_x = std::clamp(rot_x - static_cast<float>(delta.y()) * 0.45f, -75.0f, 75.0f);
        is_rear_view = (std::abs(rot_y) > 90.0f);
        update();
        event->accept();
        return;
    }
    if (is_gyro_dragging) {
        const QPoint delta = event->pos() - last_mouse_pos;
        last_mouse_pos = event->pos();
        motion_values[Settings::NativeMotion::MotionLeft].euler.x += static_cast<float>(delta.y()) * 0.02f;
        motion_values[Settings::NativeMotion::MotionLeft].euler.z += static_cast<float>(delta.x()) * 0.02f;
        needs_redraw = true;
        update();
        event->accept();
        return;
    }
    QFrame::mouseMoveEvent(event);
}

void PlayerControlPreview::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        is_mouse_dragging = false;
        setCursor(Qt::OpenHandCursor);
        event->accept();
        return;
    }
    if (event->button() == Qt::RightButton) {
        is_gyro_dragging = false;
        event->accept();
        return;
    }
    QFrame::mouseReleaseEvent(event);
}

void PlayerControlPreview::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        ToggleRearView();
        event->accept();
        return;
    }
    if (event->button() == Qt::RightButton) {
        motion_values[Settings::NativeMotion::MotionLeft].euler = {};
        smooth_euler = {};
        update();
        event->accept();
        return;
    }
    QFrame::mouseDoubleClickEvent(event);
}


void PlayerControlPreview::wheelEvent(QWheelEvent* event) {
    const float numDegrees = static_cast<float>(event->angleDelta().y()) / 8.0f;
    const float numSteps = numDegrees / 15.0f;
    zoom = std::clamp(zoom + numSteps * 0.06f, 0.70f, 1.60f);
    update();
    event->accept();
}

void PlayerControlPreview::paintEvent(QPaintEvent* event) {
    QFrame::paintEvent(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QPointF center = rect().center();

    if (controller_type == Core::HID::NpadStyleIndex::Fullkey) {
        DrawProController(p, center);
        return;
    }

    auto draw_current_style = [&](QPainter& painter, QPointF c) {
        switch (controller_type) {
        case Core::HID::NpadStyleIndex::Handheld:
            DrawHandheldController(painter, c);
            break;
        case Core::HID::NpadStyleIndex::JoyconDual:
            DrawDualController(painter, c);
            break;
        case Core::HID::NpadStyleIndex::JoyconLeft:
            DrawLeftController(painter, c);
            break;
        case Core::HID::NpadStyleIndex::JoyconRight:
            DrawRightController(painter, c);
            break;
        case Core::HID::NpadStyleIndex::GameCube:
            DrawGCController(painter, c);
            break;
        default:
            DrawProController(painter, c);
            break;
        }
    };

    const float rad_y = rot_y * PI_CONST / 180.0f;
    const float rad_x = rot_x * PI_CONST / 180.0f;
    const float cos_y = std::cos(rad_y);
    const float sin_y = std::sin(rad_y);
    const float cos_x = std::cos(rad_x);
    const float sin_x = std::sin(rad_x);
    const float safe_cos_y = (cos_y >= 0.0f) ? std::max(0.18f, cos_y) : std::min(-0.18f, cos_y);
    const float safe_cos_x = std::max(0.22f, cos_x);

    // Volumetric 3D depth extrusion slices for Handheld / Joy-Con / GameCube styles when rotated
    if (std::abs(rot_x) > 1.0f || std::abs(rot_y) > 1.0f) {
        constexpr int depth_slices = 8;
        for (int s = depth_slices; s >= 1; --s) {
            p.save();
            const float z_off = static_cast<float>(s) * 2.2f * (cos_y >= 0.0f ? -1.0f : 1.0f);
            const float dx = z_off * sin_y * zoom;
            const float dy = -z_off * cos_y * sin_x * zoom;
            QTransform t;
            t.translate(center.x() + dx, center.y() + dy);
            t.scale(zoom * safe_cos_y, zoom * safe_cos_x);
            t.shear(-sin_y * sin_x * 0.28f, sin_y * 0.12f);
            t.translate(-center.x(), -center.y());
            p.setTransform(t, true);
            p.setOpacity(0.22);
            draw_current_style(p, center);
            p.restore();
        }
    }

    p.save();
    if (rot_x != 0.0f || rot_y != 0.0f || zoom != 1.0f) {
        QTransform t;
        t.translate(center.x(), center.y());
        t.scale(zoom * safe_cos_y, zoom * safe_cos_x);
        t.shear(-sin_y * sin_x * 0.28f, sin_y * 0.12f);
        t.translate(-center.x(), -center.y());
        p.setTransform(t, true);
    }
    p.setOpacity(1.0);
    draw_current_style(p, center);
    p.restore();
}

