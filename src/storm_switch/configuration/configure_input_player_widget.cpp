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

PlayerControlPreview::PlayerControlPreview(QWidget* parent)
    : QFrame(parent), renderer_3d_(std::make_unique<Storm3D::Controller3DRenderer>()) {
    is_controller_set = false;
    rot_x = -14.0f;
    rot_y = 18.0f;
    target_rot_x_ = -14.0f;
    target_rot_y_ = 18.0f;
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

    case ControllerSkin::Splatoon2:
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

    // Smooth camera preset easing + live physics animation interpolation (60 FPS)
    const float kBtnRate = 0.34f;
    const float kStickRate = 0.38f;
    auto smooth_f = [](float cur, float target, float rate) {
        const float next = cur + (target - cur) * rate;
        return (std::fabs(target - next) < 0.002f) ? target : next;
    };

    if (smooth_camera_active_ && !is_mouse_dragging) {
        rot_x = smooth_f(rot_x, target_rot_x_, 0.22f);
        float dy = target_rot_y_ - rot_y;
        while (dy > 180.0f) dy -= 360.0f;
        while (dy < -180.0f) dy += 360.0f;
        rot_y += dy * 0.22f;
        zoom = smooth_f(zoom, target_zoom_, 0.22f);
        if (std::fabs(dy) < 0.2f && std::fabs(rot_x - target_rot_x_) < 0.2f &&
            std::fabs(zoom - target_zoom_) < 0.005f) {
            rot_x = target_rot_x_;
            rot_y = target_rot_y_;
            zoom = target_zoom_;
            smooth_camera_active_ = false;
        }
        is_rear_view = (std::abs(rot_y) > 90.0f);
        needs_redraw = true;
    }

    auto btn_val = [&](size_t idx) -> float {
        return (idx < button_values.size() && button_values[idx].value) ? 1.0f : 0.0f;
    };
    const float prev_sum = anim_state_.a + anim_state_.b + anim_state_.x + anim_state_.y +
                           anim_state_.l + anim_state_.r + anim_state_.zl + anim_state_.zr +
                           anim_state_.d_up + anim_state_.d_down + anim_state_.d_left + anim_state_.d_right +
                           std::fabs(anim_state_.l_stick_x) + std::fabs(anim_state_.l_stick_y) +
                           std::fabs(anim_state_.r_stick_x) + std::fabs(anim_state_.r_stick_y) +
                           anim_state_.rumble_left + anim_state_.rumble_right;

    anim_state_.a = smooth_f(anim_state_.a, btn_val(Settings::NativeButton::A), kBtnRate);
    anim_state_.b = smooth_f(anim_state_.b, btn_val(Settings::NativeButton::B), kBtnRate);
    anim_state_.x = smooth_f(anim_state_.x, btn_val(Settings::NativeButton::X), kBtnRate);
    anim_state_.y = smooth_f(anim_state_.y, btn_val(Settings::NativeButton::Y), kBtnRate);
    anim_state_.l = smooth_f(anim_state_.l, btn_val(Settings::NativeButton::L), kBtnRate);
    anim_state_.r = smooth_f(anim_state_.r, btn_val(Settings::NativeButton::R), kBtnRate);
    const float zl_ana = (Settings::NativeTrigger::LTrigger < trigger_values.size())
                             ? std::clamp(trigger_values[Settings::NativeTrigger::LTrigger].analog.value, 0.0f, 1.0f)
                             : 0.0f;
    const float zr_ana = (Settings::NativeTrigger::RTrigger < trigger_values.size())
                             ? std::clamp(trigger_values[Settings::NativeTrigger::RTrigger].analog.value, 0.0f, 1.0f)
                             : 0.0f;
    anim_state_.zl = smooth_f(anim_state_.zl, std::max(btn_val(Settings::NativeButton::ZL), zl_ana), kBtnRate);
    anim_state_.zr = smooth_f(anim_state_.zr, std::max(btn_val(Settings::NativeButton::ZR), zr_ana), kBtnRate);
    anim_state_.plus = smooth_f(anim_state_.plus, btn_val(Settings::NativeButton::Plus), kBtnRate);
    anim_state_.minus = smooth_f(anim_state_.minus, btn_val(Settings::NativeButton::Minus), kBtnRate);
    anim_state_.home = smooth_f(anim_state_.home, btn_val(Settings::NativeButton::Home), kBtnRate);
    anim_state_.capture = smooth_f(anim_state_.capture, btn_val(Settings::NativeButton::Screenshot), kBtnRate);
    anim_state_.sl = smooth_f(anim_state_.sl,
                              std::max(btn_val(Settings::NativeButton::SLLeft),
                                       btn_val(Settings::NativeButton::SLRight)),
                              kBtnRate);
    anim_state_.sr = smooth_f(anim_state_.sr,
                              std::max(btn_val(Settings::NativeButton::SRLeft),
                                       btn_val(Settings::NativeButton::SRRight)),
                              kBtnRate);
    anim_state_.c_btn = smooth_f(anim_state_.c_btn, btn_val(Settings::NativeButton::C), kBtnRate);
    anim_state_.gl = smooth_f(anim_state_.gl, btn_val(Settings::NativeButton::GL), kBtnRate);
    anim_state_.gr = smooth_f(anim_state_.gr, btn_val(Settings::NativeButton::GR), kBtnRate);
    anim_state_.d_up = smooth_f(anim_state_.d_up, btn_val(Settings::NativeButton::DUp), kBtnRate);
    anim_state_.d_down = smooth_f(anim_state_.d_down, btn_val(Settings::NativeButton::DDown), kBtnRate);
    anim_state_.d_left = smooth_f(anim_state_.d_left, btn_val(Settings::NativeButton::DLeft), kBtnRate);
    anim_state_.d_right = smooth_f(anim_state_.d_right, btn_val(Settings::NativeButton::DRight), kBtnRate);
    anim_state_.l_stick_click = smooth_f(anim_state_.l_stick_click, btn_val(Settings::NativeButton::LStick), kBtnRate);
    anim_state_.r_stick_click = smooth_f(anim_state_.r_stick_click, btn_val(Settings::NativeButton::RStick), kBtnRate);

    anim_state_.l_stick_x = smooth_f(anim_state_.l_stick_x, stick_values[Settings::NativeAnalog::LStick].x.value, kStickRate);
    anim_state_.l_stick_y = smooth_f(anim_state_.l_stick_y, -stick_values[Settings::NativeAnalog::LStick].y.value, kStickRate);
    anim_state_.r_stick_x = smooth_f(anim_state_.r_stick_x, stick_values[Settings::NativeAnalog::RStick].x.value, kStickRate);
    anim_state_.r_stick_y = smooth_f(anim_state_.r_stick_y, -stick_values[Settings::NativeAnalog::RStick].y.value, kStickRate);

    if (is_controller_set && controller != nullptr) {
        const auto vib_l = controller->GetActualVibrationValue(Core::HID::DeviceIndex::Left);
        const auto vib_r = controller->GetActualVibrationValue(Core::HID::DeviceIndex::Right);
        const float amp_l = std::clamp(std::max(vib_l.low_amplitude, vib_l.high_amplitude), 0.0f, 1.0f);
        const float amp_r = std::clamp(std::max(vib_r.low_amplitude, vib_r.high_amplitude), 0.0f, 1.0f);
        anim_state_.rumble_left = smooth_f(anim_state_.rumble_left, amp_l, 0.45f);
        anim_state_.rumble_right = smooth_f(anim_state_.rumble_right, amp_r, 0.45f);
        const auto leds = controller->GetLedPattern();
        anim_state_.player_led_mask = static_cast<u8>((leds.position1 ? 1 : 0) | (leds.position2 ? 2 : 0) |
                                                      (leds.position3 ? 4 : 0) | (leds.position4 ? 8 : 0));
        if (anim_state_.player_led_mask == 0 && is_connected) {
            anim_state_.player_led_mask = static_cast<u8>(1u << (player_index & 3));
        }
    }
    if (anim_state_.rumble_left > 0.02f || anim_state_.rumble_right > 0.02f) {
        rumble_phase_ += 0.016f;
        anim_state_.rumble_phase = rumble_phase_;
        needs_redraw = true;
    }

    anim_state_.mapping_highlight_button = mapping_active ? static_cast<int>(button_mapping_index) : -1;
    anim_state_.mapping_highlight_stick = mapping_active ? static_cast<int>(analog_mapping_index) : -1;
    anim_state_.mapping_pulse = 0.5f + 0.5f * std::sin(static_cast<float>(blink_counter) * 0.25f);
    anim_state_.is_connected = is_connected;
    anim_state_.gyro_euler = smooth_euler;

    const float new_sum = anim_state_.a + anim_state_.b + anim_state_.x + anim_state_.y +
                          anim_state_.l + anim_state_.r + anim_state_.zl + anim_state_.zr +
                          anim_state_.d_up + anim_state_.d_down + anim_state_.d_left + anim_state_.d_right +
                          std::fabs(anim_state_.l_stick_x) + std::fabs(anim_state_.l_stick_y) +
                          std::fabs(anim_state_.r_stick_x) + std::fabs(anim_state_.r_stick_y) +
                          anim_state_.rumble_left + anim_state_.rumble_right;
    if (std::fabs(new_sum - prev_sum) > 0.001f || mapping_active || needs_redraw) {
        needs_redraw = false;
        update();
    }
}

void PlayerControlPreview::SetSkin(ControllerSkin skin) {
    current_skin = skin;
    UpdateColors();
    update();
}

void PlayerControlPreview::ResetView() {
    target_rot_x_ = -14.0f;
    target_rot_y_ = 18.0f;
    target_zoom_ = 1.0f;
    smooth_camera_active_ = true;
    is_rear_view = false;
    smooth_euler = {};
    motion_values[Settings::NativeMotion::MotionLeft].euler = {};
    update();
}

void PlayerControlPreview::SetRotation(float rx, float ry, float z) {
    target_rot_x_ = std::clamp(rx, -75.0f, 75.0f);
    target_rot_y_ = ry;
    while (target_rot_y_ > 180.0f) target_rot_y_ -= 360.0f;
    while (target_rot_y_ < -180.0f) target_rot_y_ += 360.0f;
    target_zoom_ = std::clamp(z, 0.65f, 1.80f);
    smooth_camera_active_ = true;
    is_rear_view = (std::abs(target_rot_y_) > 90.0f);
    update();
}

void PlayerControlPreview::ToggleRearView() {
    if (std::abs(rot_y) <= 90.0f) {
        SetRotation(-12.0f, 180.0f, target_zoom_);
    } else {
        SetRotation(-14.0f, 0.0f, target_zoom_);
    }
}

void PlayerControlPreview::SetRearView(bool rear) {
    if (is_rear_view != rear) {
        SetRotation(-12.0f, rear ? 180.0f : 0.0f, target_zoom_);
    }
}

void PlayerControlPreview::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        is_mouse_dragging = true;
        smooth_camera_active_ = false;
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

    const QRect r = rect().adjusted(2, 2, -2, -2);
    if (r.width() < 20 || r.height() < 20) {
        return;
    }

    // Subtle volumetric studio backdrop radial vignette
    QRadialGradient bg(r.center(), std::max(r.width(), r.height()) * 0.56f);
    bg.setColorAt(0.0, QColor(42, 46, 68, 95));
    bg.setColorAt(0.65, QColor(18, 20, 32, 45));
    bg.setColorAt(1.0, QColor(0, 0, 0, 0));
    p.fillRect(r, bg);

    // True 3D Z-buffer PBR rasterization (all controller silhouettes & Switch 2 styles!)
    const int rw = std::clamp(r.width(), 180, 640);
    const int rh = std::clamp(r.height(), 140, 420);
    if (render_buffer_3d_.width() != rw || render_buffer_3d_.height() != rh) {
        render_buffer_3d_ = QImage(rw, rh, QImage::Format_ARGB32);
    }

    if (renderer_3d_) {
        const auto ed = static_cast<Storm3D::ControllerEdition>(
            std::min(static_cast<u32>(current_skin),
                     static_cast<u32>(Storm3D::ControllerEdition::Count) - 1));
        renderer_3d_->Render(render_buffer_3d_, controller_type, ed,
                             rot_x, rot_y, zoom, anim_state_);
        p.drawImage(r, render_buffer_3d_);
    }

    // Compact non-overlapping corner HUD pills: Battery, Gyroscope, Active Pressed Ribbon
    QFont hud_font = font();
    hud_font.setPixelSize(10);
    hud_font.setBold(true);
    p.setFont(hud_font);

    // Top-left battery & connection pill
    const QRect bat_rect(r.left() + 8, r.top() + 8, 96, 20);
    p.setPen(QPen(QColor(90, 120, 170, 120), 1));
    p.setBrush(QColor(16, 20, 32, 185));
    p.drawRoundedRect(bat_rect, 6, 6);
    p.setPen(is_connected ? QColor(56, 236, 176) : QColor(248, 113, 113));
    p.drawText(bat_rect.adjusted(6, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft,
               is_connected ? QStringLiteral("100%  READY") : QStringLiteral("OFFLINE"));

    // Top-right gyroscope angle pill
    const QRect gyro_rect(r.right() - 110, r.top() + 8, 102, 20);
    p.setPen(QPen(QColor(90, 120, 170, 120), 1));
    p.setBrush(QColor(16, 20, 32, 185));
    p.drawRoundedRect(gyro_rect, 6, 6);
    p.setPen(QColor(148, 226, 255));
    p.drawText(gyro_rect, Qt::AlignCenter,
               QStringLiteral("P:%1° Y:%2°").arg(static_cast<int>(rot_x)).arg(static_cast<int>(rot_y)));

    // Bottom active buttons ribbon (only when any input is active)
    QStringList active_labels;
    auto push_if = [&](float v, const char* lbl) {
        if (v > 0.25f) active_labels.push_back(QLatin1String(lbl));
    };
    push_if(anim_state_.a, "A");
    push_if(anim_state_.b, "B");
    push_if(anim_state_.x, "X");
    push_if(anim_state_.y, "Y");
    push_if(anim_state_.l, "L");
    push_if(anim_state_.r, "R");
    push_if(anim_state_.zl, "ZL");
    push_if(anim_state_.zr, "ZR");
    push_if(anim_state_.minus, "-");
    push_if(anim_state_.plus, "+");
    push_if(anim_state_.home, "HOME");
    push_if(anim_state_.capture, "CAP");
    push_if(anim_state_.c_btn, "C");
    push_if(anim_state_.gl, "GL");
    push_if(anim_state_.gr, "GR");
    push_if(anim_state_.sl, "SL");
    push_if(anim_state_.sr, "SR");
    push_if(anim_state_.d_up, "UP");
    push_if(anim_state_.d_down, "DOWN");
    push_if(anim_state_.d_left, "LEFT");
    push_if(anim_state_.d_right, "RIGHT");
    push_if(anim_state_.l_stick_click, "L3");
    push_if(anim_state_.r_stick_click, "R3");
    if (anim_state_.rumble_left > 0.08f || anim_state_.rumble_right > 0.08f) {
        active_labels.push_back(QStringLiteral("RUMBLE"));
    }
    if (!active_labels.isEmpty()) {
        const QString ribbon = active_labels.join(QStringLiteral("  "));
        const int rw_pill = std::min(r.width() - 24, 18 + static_cast<int>(ribbon.size()) * 7);
        const QRect pill(r.center().x() - rw_pill / 2, r.bottom() - 26, rw_pill, 20);
        p.setPen(QPen(QColor(0, 218, 255, 190), 1));
        p.setBrush(QColor(12, 22, 38, 210));
        p.drawRoundedRect(pill, 7, 7);
        p.setPen(QColor(210, 248, 255));
        p.drawText(pill, Qt::AlignCenter, ribbon);
    }
}

