// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>

#include <QEvent>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QMetaObject>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPolygonF>
#include <QRadialGradient>
#include <QResizeEvent>
#include <QStringList>
#include <QTimer>
#include <QWheelEvent>

#include "hid_core/frontend/emulated_controller.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/configuration/configure_input_player_widget.h"
#include "storm_switch/configuration/controller_3d_gl_viewport.h"

namespace {

int BatteryLevelToPercent(Common::Input::BatteryLevel level, bool& is_charging) {
    is_charging = false;
    switch (level) {
    case Common::Input::BatteryLevel::Charging:
        is_charging = true;
        return 100;
    case Common::Input::BatteryLevel::Full:
        return 100;
    case Common::Input::BatteryLevel::Medium:
        return 65;
    case Common::Input::BatteryLevel::Low:
        return 30;
    case Common::Input::BatteryLevel::Critical:
        return 10;
    case Common::Input::BatteryLevel::Empty:
        return 0;
    case Common::Input::BatteryLevel::None:
    default:
        return -1;
    }
}

int NpadBatteryToPercent(Core::HID::NpadBatteryLevel level) {
    switch (level) {
    case Core::HID::NpadBatteryLevel::Full: return 100;
    case Core::HID::NpadBatteryLevel::High: return 75;
    case Core::HID::NpadBatteryLevel::Low: return 35;
    case Core::HID::NpadBatteryLevel::Critical: return 10;
    case Core::HID::NpadBatteryLevel::Empty: return 0;
    default: return 100;
    }
}

constexpr float kRadToDeg = 180.0f / 3.14159265358979323846f;

} // namespace

PlayerControlPreview::PlayerControlPreview(QWidget* parent)
    : QFrame(parent), renderer_3d_(std::make_unique<Storm3D::Controller3DRenderer>()) {
    is_controller_set = false;
    rot_x = -6.0f;
    rot_y = 0.0f;
    target_rot_x_ = -6.0f;
    target_rot_y_ = 0.0f;
    setCursor(Qt::OpenHandCursor);
    setMouseTracking(true);

    gl_viewport_ = new Storm3D::Controller3DGLViewport(this);
    connect(gl_viewport_, &Storm3D::Controller3DGLViewport::glUnavailable, this, [this] {
        use_gl_ = false;
        if (gl_viewport_) {
            gl_viewport_->hide();
        }
        needs_redraw = true;
        update();
    });

    hud_overlay_ = new QWidget(this);
    hud_overlay_->setAttribute(Qt::WA_TransparentForMouseEvents);
    hud_overlay_->setAttribute(Qt::WA_TranslucentBackground);
    hud_overlay_->installEventFilter(this);
    hud_overlay_->raise();

    update_timer = new QTimer(this);
    connect(update_timer, &QTimer::timeout, this,
            QOverload<>::of(&PlayerControlPreview::UpdateInput));
}

PlayerControlPreview::~PlayerControlPreview() {
    if (update_timer && update_timer->isActive()) {
        update_timer->stop();
    }
    UnloadController();
}

void PlayerControlPreview::showEvent(QShowEvent* event) {
    QFrame::showEvent(event);
    needs_redraw = true;
    hid_dirty_.store(true, std::memory_order_release);
    UpdateInput();
    SyncViewport(true);
}

void PlayerControlPreview::hideEvent(QHideEvent* event) {
    if (update_timer && update_timer->isActive()) {
        update_timer->stop();
    }
    QFrame::hideEvent(event);
}

void PlayerControlPreview::resizeEvent(QResizeEvent* event) {
    QFrame::resizeEvent(event);
    const QRect r = rect().adjusted(2, 2, -2, -2);
    gyro_hit_rect_ = ComputeGyroCardRect(r);
    if (gl_viewport_) {
        gl_viewport_->setGeometry(r);
    }
    if (hud_overlay_) {
        hud_overlay_->setGeometry(r);
        hud_overlay_->raise();
        hud_overlay_->update();
    }
}

bool PlayerControlPreview::eventFilter(QObject* object, QEvent* event) {
    if (object == hud_overlay_ && event && event->type() == QEvent::Paint) {
        QPainter p(hud_overlay_);
        p.setRenderHint(QPainter::Antialiasing);
        PaintHudOverlay(p, hud_overlay_->rect());
        return true;
    }
    return QFrame::eventFilter(object, event);
}

void PlayerControlPreview::SetController(Core::HID::EmulatedController* controller_) {
    UnloadController();
    if (!controller_) {
        return;
    }
    {
        std::scoped_lock lock{state_mutex_};
        is_controller_set = true;
        controller = controller_;
    }
    Core::HID::ControllerUpdateCallback engine_callback{
        .on_change = [this](Core::HID::ControllerTriggerType type) { ControllerUpdate(type); },
        .is_npad_service = false,
    };
    const int new_key = controller_->SetCallback(engine_callback);
    {
        std::scoped_lock lock{state_mutex_};
        callback_key = new_key;
    }
    ControllerUpdate(Core::HID::ControllerTriggerType::All);
}

void PlayerControlPreview::UnloadController() {
    Core::HID::EmulatedController* old_ctrl = nullptr;
    int old_key = 0;
    {
        std::scoped_lock lock{state_mutex_};
        if (!is_controller_set || controller == nullptr) {
            return;
        }
        old_ctrl = controller;
        old_key = callback_key;
        is_controller_set = false;
    }
    // DeleteCallback outside state_mutex_ to guarantee zero lock-order inversion
    old_ctrl->DeleteCallback(old_key);
    {
        std::scoped_lock lock{state_mutex_};
        controller = nullptr;
    }
}

void PlayerControlPreview::BeginMappingButton(std::size_t button_id) {
    button_mapping_index = button_id;
    mapping_active = true;
    needs_redraw = true;
    StartAnimationTimerIfNeeded();
}

void PlayerControlPreview::BeginMappingAnalog(std::size_t stick_id) {
    button_mapping_index = Settings::NativeButton::LStick + stick_id;
    analog_mapping_index = stick_id;
    mapping_active = true;
    needs_redraw = true;
    StartAnimationTimerIfNeeded();
}

void PlayerControlPreview::EndMapping() {
    button_mapping_index = Settings::NativeButton::BUTTON_NS_END;
    analog_mapping_index = Settings::NativeAnalog::NumAnalogs;
    mapping_active = false;
    blink_counter = 0;
    ResetInputs();
    StartAnimationTimerIfNeeded();
}

void PlayerControlPreview::ResetInputs() {
    {
        std::scoped_lock lock{state_mutex_};
        button_values.fill({.value = false});
        stick_values.fill({
            .x = {.value = 0, .properties = {0, 1, 0}},
            .y = {.value = 0, .properties = {0, 1, 0}},
        });
        trigger_values.fill({
            .analog = {.value = 0, .properties = {0, 1, 0}},
            .pressed = {.value = false},
        });
    }
    needs_redraw = true;
    hid_dirty_.store(true, std::memory_order_release);
    UpdateInput();
}

void PlayerControlPreview::ControllerUpdate(Core::HID::ControllerTriggerType type) {
    Core::HID::EmulatedController* ctrl = nullptr;
    {
        std::scoped_lock lock{state_mutex_};
        if (!is_controller_set || controller == nullptr) {
            return;
        }
        ctrl = controller;
    }

    if (type == Core::HID::ControllerTriggerType::All) {
        const bool conn = ctrl->IsConnected(true);
        const auto leds = ctrl->GetLedPattern();
        const auto style = ctrl->GetNpadStyleIndex(true);
        const auto btns = ctrl->GetButtonsValues();
        auto sticks = ctrl->GetSticksValues();
        using namespace Settings::NativeAnalog;
        sticks[LStick].y.value = -sticks[LStick].y.value;
        sticks[LStick].y.raw_value = -sticks[LStick].y.raw_value;
        sticks[RStick].y.value = -sticks[RStick].y.value;
        sticks[RStick].y.raw_value = -sticks[RStick].y.raw_value;
        const auto trigs = ctrl->GetTriggersValues();
        const auto bats = ctrl->GetBatteryValues();
        const auto mots = ctrl->GetMotions();
        {
            std::scoped_lock lock{state_mutex_};
            is_connected = conn;
            led_pattern = conn ? leds : Core::HID::LedPattern{0, 0, 0, 0};
            controller_type = style;
            button_values = btns;
            stick_values = sticks;
            trigger_values = trigs;
            battery_values = bats;
            motion_values = mots;
            last_motion_wake_ = std::chrono::steady_clock::now();
        }
    } else {
        switch (type) {
        case Core::HID::ControllerTriggerType::Connected: {
            const auto leds = ctrl->GetLedPattern();
            std::scoped_lock lock{state_mutex_};
            is_connected = true;
            led_pattern = leds;
            break;
        }
        case Core::HID::ControllerTriggerType::Disconnected: {
            std::scoped_lock lock{state_mutex_};
            is_connected = false;
            led_pattern.raw = 0;
            break;
        }
        case Core::HID::ControllerTriggerType::Type: {
            const auto style = ctrl->GetNpadStyleIndex(true);
            std::scoped_lock lock{state_mutex_};
            controller_type = style;
            break;
        }
        case Core::HID::ControllerTriggerType::Color:
            break;
        case Core::HID::ControllerTriggerType::Button: {
            const auto btns = ctrl->GetButtonsValues();
            std::scoped_lock lock{state_mutex_};
            button_values = btns;
            break;
        }
        case Core::HID::ControllerTriggerType::Stick: {
            using namespace Settings::NativeAnalog;
            auto sticks = ctrl->GetSticksValues();
            sticks[LStick].y.value = -sticks[LStick].y.value;
            sticks[LStick].y.raw_value = -sticks[LStick].y.raw_value;
            sticks[RStick].y.value = -sticks[RStick].y.value;
            sticks[RStick].y.raw_value = -sticks[RStick].y.raw_value;
            std::scoped_lock lock{state_mutex_};
            stick_values = sticks;
            break;
        }
        case Core::HID::ControllerTriggerType::Trigger: {
            const auto trigs = ctrl->GetTriggersValues();
            std::scoped_lock lock{state_mutex_};
            trigger_values = trigs;
            break;
        }
        case Core::HID::ControllerTriggerType::Battery: {
            const auto bats = ctrl->GetBatteryValues();
            std::scoped_lock lock{state_mutex_};
            battery_values = bats;
            break;
        }
        case Core::HID::ControllerTriggerType::Motion: {
            // Always-live gyro telemetry with strict deadband + micro-jitter throttling (0% idle CPU)
            const auto mots = ctrl->GetMotions();
            std::scoped_lock lock{state_mutex_};
            const auto& ne = mots[Settings::NativeMotion::MotionLeft].euler;
            const auto& oe = motion_values[Settings::NativeMotion::MotionLeft].euler;
            const float delta = std::max({std::fabs(ne.x - oe.x),
                                          std::fabs(ne.y - oe.y),
                                          std::fabs(ne.z - oe.z)});
            if (delta <= 0.005f) {
                return;
            }
            const auto now = std::chrono::steady_clock::now();
            const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                now - last_motion_wake_).count();
            const int min_interval_ms =
                (delta < 0.03f || !apply_gyro_tilt_.load(std::memory_order_relaxed)) ? 30 : 16;
            if (elapsed_ms < min_interval_ms) {
                return;
            }
            last_motion_wake_ = now;
            motion_values = mots;
            break;
        }
        case Core::HID::ControllerTriggerType::Vibration:
            break;
        default:
            return;
        }
    }

    // Coalesced single Qt::QueuedConnection wake to GUI thread
    hid_dirty_.store(true, std::memory_order_release);
    if (!wake_posted_.exchange(true, std::memory_order_acq_rel)) {
        QMetaObject::invokeMethod(this, &PlayerControlPreview::WakeAnimationLoop,
                                  Qt::QueuedConnection);
    }
}

void PlayerControlPreview::WakeAnimationLoop() {
    wake_posted_.store(false, std::memory_order_release);
    if (!isVisible()) {
        return;
    }
    UpdateInput();
}

void PlayerControlPreview::StartAnimationTimerIfNeeded() {
    if (update_timer && isVisible() && !update_timer->isActive()) {
        update_timer->start(16);
    }
}

u32 PlayerControlPreview::ComputeActiveButtonMask() const {
    u32 mask = 0;
    auto bit = [&](float v, int idx) {
        if (v > 0.25f) mask |= (1u << idx);
    };
    bit(anim_state_.a, 0);
    bit(anim_state_.b, 1);
    bit(anim_state_.x, 2);
    bit(anim_state_.y, 3);
    bit(anim_state_.l, 4);
    bit(anim_state_.r, 5);
    bit(anim_state_.zl, 6);
    bit(anim_state_.zr, 7);
    bit(anim_state_.minus, 8);
    bit(anim_state_.plus, 9);
    bit(anim_state_.home, 10);
    bit(anim_state_.capture, 11);
    bit(anim_state_.c_btn, 12);
    bit(anim_state_.gl, 13);
    bit(anim_state_.gr, 14);
    bit(anim_state_.sl, 15);
    bit(anim_state_.sr, 16);
    bit(anim_state_.d_up, 17);
    bit(anim_state_.d_down, 18);
    bit(anim_state_.d_left, 19);
    bit(anim_state_.d_right, 20);
    bit(anim_state_.l_stick_click, 21);
    bit(anim_state_.r_stick_click, 22);
    if (anim_state_.rumble_left > 0.08f || anim_state_.rumble_right > 0.08f) {
        mask |= (1u << 23);
    }
    return mask;
}

void PlayerControlPreview::ResolveBatteryTelemetry(const Core::HID::BatteryValues& bats,
                                                   Core::HID::EmulatedController* ctrl,
                                                   int& out_pct, bool& out_charging) const {
    out_pct = 100;
    out_charging = false;
    for (const auto& b : bats) {
        bool chg = false;
        const int pct = BatteryLevelToPercent(b, chg);
        if (pct >= 0) {
            out_pct = pct;
            out_charging = chg;
            return;
        }
    }
    if (ctrl != nullptr) {
        const auto bat_state = ctrl->GetBattery();
        const auto& info = (ui_controller_type_ == Core::HID::NpadStyleIndex::JoyconLeft ||
                            ui_controller_type_ == Core::HID::NpadStyleIndex::JoyconLeft2)
                               ? bat_state.left
                               : ((ui_controller_type_ == Core::HID::NpadStyleIndex::JoyconRight ||
                                   ui_controller_type_ == Core::HID::NpadStyleIndex::JoyconRight2)
                                      ? bat_state.right
                                      : bat_state.dual);
        out_pct = NpadBatteryToPercent(info.battery_level);
        out_charging = info.is_charging;
    }
}

QRect PlayerControlPreview::ComputeGyroCardRect(const QRect& r) const {
    if (r.width() < 160 || r.height() < 120) {
        return QRect();
    }
    const int card_w = (r.height() < 230) ? 98 : 108;
    const int card_h = (r.height() < 230) ? 104 : 114;
    return QRect(r.right() - card_w - 8, r.top() + 8, card_w, card_h);
}

void PlayerControlPreview::SyncViewport(bool force_hud) {
    const auto ed = static_cast<Storm3D::ControllerEdition>(
        std::min(static_cast<u32>(current_skin),
                 static_cast<u32>(Storm3D::ControllerEdition::Count) - 1));
    if (use_gl_ && gl_viewport_ && gl_viewport_->IsGLAvailable()) {
        if (!gl_viewport_->isVisible()) {
            gl_viewport_->show();
        }
        gl_viewport_->SetState(renderer_3d_.get(), ui_controller_type_, ed,
                               rot_x, rot_y, zoom, anim_state_);
    } else {
        update();
    }

    if (hud_overlay_) {
        const auto theme_pal = StormTheme::GetThemePalette();
        const int gyro_p = static_cast<int>(
            std::lround(std::clamp(smooth_euler.x * kRadToDeg, -90.0f, 90.0f)));
        const int gyro_r = static_cast<int>(
            std::lround(std::clamp(smooth_euler.z * kRadToDeg, -180.0f, 180.0f)));
        const HudSignature sig{
            ui_connected_,
            ui_charging_,
            ui_battery_pct_,
            static_cast<int>(std::lround(rot_x)),
            static_cast<int>(std::lround(rot_y)),
            gyro_p,
            gyro_r,
            anim_state_.apply_gyro_tilt,
            static_cast<int>(std::lround(anim_state_.l_stick_x * 100.0f)),
            static_cast<int>(std::lround(anim_state_.l_stick_y * 100.0f)),
            static_cast<int>(std::lround(anim_state_.r_stick_x * 100.0f)),
            static_cast<int>(std::lround(anim_state_.r_stick_y * 100.0f)),
            ComputeActiveButtonMask(),
            theme_pal.is_light,
        };
        if (force_hud || !hud_sig_valid_ || !(sig == last_hud_sig_)) {
            last_hud_sig_ = sig;
            hud_sig_valid_ = true;
            hud_overlay_->update();
        }
    }
}

void PlayerControlPreview::UpdateInput() {
    const bool had_hid_update = hid_dirty_.exchange(false, std::memory_order_acq_rel);

    Core::HID::ButtonValues snap_buttons{};
    Core::HID::SticksValues snap_sticks{};
    Core::HID::TriggerValues snap_triggers{};
    Core::HID::BatteryValues snap_batteries{};
    Core::HID::MotionState snap_motions{};
    Core::HID::LedPattern snap_leds{0, 0, 0, 0};
    Core::HID::EmulatedController* snap_ctrl = nullptr;
    bool snap_connected = false;
    Core::HID::NpadStyleIndex snap_type = Core::HID::NpadStyleIndex::Fullkey;

    {
        std::scoped_lock lock{state_mutex_};
        if (mapping_active) {
            for (std::size_t index = 0; index < button_values.size(); ++index) {
                bool blink = (index == button_mapping_index);
                if (analog_mapping_index == Settings::NativeAnalog::NumAnalogs) {
                    blink &= blink_counter > 25;
                }
                if (button_values[index].value != blink) {
                    needs_redraw = true;
                }
                button_values[index].value = blink;
            }
            for (std::size_t index = 0; index < stick_values.size(); ++index) {
                if (index == analog_mapping_index) {
                    needs_redraw = true;
                    stick_values[index].x.value = blink_counter < 25 ? -blink_counter / 25.0f : 0.0f;
                    stick_values[index].y.value =
                        blink_counter > 25 ? -(blink_counter - 25) / 25.0f : 0.0f;
                }
            }
        }
        snap_buttons = button_values;
        snap_sticks = stick_values;
        snap_triggers = trigger_values;
        snap_batteries = battery_values;
        snap_motions = motion_values;
        snap_leds = led_pattern;
        snap_ctrl = is_controller_set ? controller : nullptr;
        snap_connected = is_connected;
        snap_type = controller_type;
    }

    if (ui_connected_ != snap_connected || ui_controller_type_ != snap_type) {
        ui_connected_ = snap_connected;
        ui_controller_type_ = snap_type;
        needs_redraw = true;
    }

    int bat_pct = ui_battery_pct_;
    bool bat_chg = ui_charging_;
    if (had_hid_update || needs_redraw) {
        ResolveBatteryTelemetry(snap_batteries, snap_ctrl, bat_pct, bat_chg);
        if (bat_pct != ui_battery_pct_ || bat_chg != ui_charging_) {
            ui_battery_pct_ = bat_pct;
            ui_charging_ = bat_chg;
            needs_redraw = true;
        }
    }

    // True dt-independent timing (eliminates HID wake double-step jitter).
    const auto now_step = std::chrono::steady_clock::now();
    float dt = 0.016f;
    if (last_anim_step_.time_since_epoch().count() != 0) {
        dt = std::chrono::duration<float>(now_step - last_anim_step_).count();
        dt = std::clamp(dt, 0.001f, 0.050f);
    }
    last_anim_step_ = now_step;

    bool gyro_unconverged = false;
    {
        const auto& target_euler = snap_motions[Settings::NativeMotion::MotionLeft].euler;
        const float dx = target_euler.x - smooth_euler.x;
        const float dy = target_euler.y - smooth_euler.y;
        const float dz = target_euler.z - smooth_euler.z;
        const float gyro_alpha = 1.0f - std::exp(-20.0f * dt);
        if (std::fabs(dx) > 0.001f || std::fabs(dy) > 0.001f || std::fabs(dz) > 0.001f) {
            smooth_euler.x += dx * gyro_alpha;
            smooth_euler.y += dy * gyro_alpha;
            smooth_euler.z += dz * gyro_alpha;
            gyro_unconverged = true;
            needs_redraw = true;
        } else {
            smooth_euler = target_euler;
        }
    }

    if (mapping_active) {
        blink_counter = (blink_counter + 1) % 50;
    }

    const float kBtnRate = 1.0f - std::exp(-34.0f * dt);
    bool anim_changed = false;
    bool any_channel_unconverged = false;

    // 2nd-order critically-damped spring for ultra-smooth tactile stick tilt physics
    auto step_spring = [&](float& pos, float& vel, float target, float omega) {
        const float disp = pos - target;
        if (std::fabs(disp) < 0.001f && std::fabs(vel) < 0.005f) {
            if (pos != target) {
                pos = target;
                anim_changed = true;
            }
            vel = 0.0f;
            return;
        }
        const float zeta = 0.88f;
        const float acc = -omega * omega * disp - 2.0f * zeta * omega * vel;
        vel += acc * dt;
        pos += vel * dt;
        any_channel_unconverged = true;
        anim_changed = true;
    };

    auto step_channel = [&](float& cur, float target, float rate) {
        const float diff = target - cur;
        if (std::fabs(diff) < 0.001f) {
            if (cur != target) {
                cur = target;
                anim_changed = true;
            }
            return;
        }
        const float next = cur + diff * rate;
        if (std::fabs(target - next) < 0.001f) {
            cur = target;
        } else {
            cur = next;
            any_channel_unconverged = true;
        }
        anim_changed = true;
    };

    if (smooth_camera_active_ && !is_mouse_dragging) {
        auto step_cam = [](float cur, float target, float rate, float tol) {
            const float next = cur + (target - cur) * rate;
            return (std::fabs(target - next) < tol) ? target : next;
        };
        rot_x = step_cam(rot_x, target_rot_x_, 0.22f, 0.08f);
        float dy = target_rot_y_ - rot_y;
        while (dy > 180.0f) dy -= 360.0f;
        while (dy < -180.0f) dy += 360.0f;
        rot_y += dy * 0.22f;
        zoom = step_cam(zoom, target_zoom_, 0.24f, 0.002f);
        if (std::fabs(dy) < 0.15f && std::fabs(rot_x - target_rot_x_) < 0.15f &&
            std::fabs(zoom - target_zoom_) < 0.003f) {
            rot_x = target_rot_x_;
            rot_y = target_rot_y_;
            zoom = target_zoom_;
            smooth_camera_active_ = false;
        }
        is_rear_view = (std::fabs(rot_y) > 90.0f);
        anim_changed = true;
    }

    auto btn_val = [&](std::size_t idx) -> float {
        return (idx < snap_buttons.size() && snap_buttons[idx].value) ? 1.0f : 0.0f;
    };

    // Exact convergence tracking across ALL 24+ anim_state_ channels (zero cancellation!)
    step_channel(anim_state_.a, btn_val(Settings::NativeButton::A), kBtnRate);
    step_channel(anim_state_.b, btn_val(Settings::NativeButton::B), kBtnRate);
    step_channel(anim_state_.x, btn_val(Settings::NativeButton::X), kBtnRate);
    step_channel(anim_state_.y, btn_val(Settings::NativeButton::Y), kBtnRate);
    step_channel(anim_state_.l, btn_val(Settings::NativeButton::L), kBtnRate);
    step_channel(anim_state_.r, btn_val(Settings::NativeButton::R), kBtnRate);
    const float zl_ana = (Settings::NativeTrigger::LTrigger < snap_triggers.size())
                             ? std::clamp(snap_triggers[Settings::NativeTrigger::LTrigger].analog.value, 0.0f, 1.0f)
                             : 0.0f;
    const float zr_ana = (Settings::NativeTrigger::RTrigger < snap_triggers.size())
                             ? std::clamp(snap_triggers[Settings::NativeTrigger::RTrigger].analog.value, 0.0f, 1.0f)
                             : 0.0f;
    step_channel(anim_state_.zl, std::max(btn_val(Settings::NativeButton::ZL), zl_ana), kBtnRate);
    step_channel(anim_state_.zr, std::max(btn_val(Settings::NativeButton::ZR), zr_ana), kBtnRate);
    step_channel(anim_state_.plus, btn_val(Settings::NativeButton::Plus), kBtnRate);
    step_channel(anim_state_.minus, btn_val(Settings::NativeButton::Minus), kBtnRate);
    step_channel(anim_state_.home, btn_val(Settings::NativeButton::Home), kBtnRate);
    step_channel(anim_state_.capture, btn_val(Settings::NativeButton::Screenshot), kBtnRate);
    step_channel(anim_state_.sl,
                 std::max(btn_val(Settings::NativeButton::SLLeft),
                          btn_val(Settings::NativeButton::SLRight)),
                 kBtnRate);
    step_channel(anim_state_.sr,
                 std::max(btn_val(Settings::NativeButton::SRLeft),
                          btn_val(Settings::NativeButton::SRRight)),
                 kBtnRate);
    step_channel(anim_state_.c_btn, btn_val(Settings::NativeButton::C), kBtnRate);
    step_channel(anim_state_.gl, btn_val(Settings::NativeButton::GL), kBtnRate);
    step_channel(anim_state_.gr, btn_val(Settings::NativeButton::GR), kBtnRate);
    step_channel(anim_state_.d_up, btn_val(Settings::NativeButton::DUp), kBtnRate);
    step_channel(anim_state_.d_down, btn_val(Settings::NativeButton::DDown), kBtnRate);
    step_channel(anim_state_.d_left, btn_val(Settings::NativeButton::DLeft), kBtnRate);
    step_channel(anim_state_.d_right, btn_val(Settings::NativeButton::DRight), kBtnRate);
    step_channel(anim_state_.l_stick_click, btn_val(Settings::NativeButton::LStick), kBtnRate);
    step_channel(anim_state_.r_stick_click, btn_val(Settings::NativeButton::RStick), kBtnRate);

    step_spring(anim_state_.l_stick_x, l_stick_vx_, snap_sticks[Settings::NativeAnalog::LStick].x.value, 30.0f);
    step_spring(anim_state_.l_stick_y, l_stick_vy_, -snap_sticks[Settings::NativeAnalog::LStick].y.value, 30.0f);
    step_spring(anim_state_.r_stick_x, r_stick_vx_, snap_sticks[Settings::NativeAnalog::RStick].x.value, 30.0f);
    step_spring(anim_state_.r_stick_y, r_stick_vy_, -snap_sticks[Settings::NativeAnalog::RStick].y.value, 30.0f);

    float target_rumble_l = 0.0f;
    float target_rumble_r = 0.0f;
    if (snap_ctrl != nullptr && (had_hid_update || anim_state_.rumble_left > 0.001f || anim_state_.rumble_right > 0.001f)) {
        const auto vib_l = snap_ctrl->GetActualVibrationValue(Core::HID::DeviceIndex::Left);
        const auto vib_r = snap_ctrl->GetActualVibrationValue(Core::HID::DeviceIndex::Right);
        target_rumble_l = std::clamp(std::max(vib_l.low_amplitude, vib_l.high_amplitude), 0.0f, 1.0f);
        target_rumble_r = std::clamp(std::max(vib_r.low_amplitude, vib_r.high_amplitude), 0.0f, 1.0f);
    }
    step_channel(anim_state_.rumble_left, target_rumble_l, 0.45f);
    step_channel(anim_state_.rumble_right, target_rumble_r, 0.45f);

    u8 led_mask = static_cast<u8>((snap_leds.position1 ? 1 : 0) | (snap_leds.position2 ? 2 : 0) |
                                  (snap_leds.position3 ? 4 : 0) | (snap_leds.position4 ? 8 : 0));
    if (led_mask == 0 && ui_connected_) {
        led_mask = static_cast<u8>(1u << (player_index & 3));
    }
    if (anim_state_.player_led_mask != led_mask) {
        anim_state_.player_led_mask = led_mask;
        anim_changed = true;
    }

    const bool rumble_active = (anim_state_.rumble_left > 0.001f || anim_state_.rumble_right > 0.001f);
    if (rumble_active) {
        rumble_phase_ += dt;
        anim_state_.rumble_phase = rumble_phase_;
        anim_changed = true;
    }

    anim_state_.mapping_highlight_button = mapping_active ? static_cast<int>(button_mapping_index) : -1;
    anim_state_.mapping_highlight_stick = mapping_active ? static_cast<int>(analog_mapping_index) : -1;
    anim_state_.mapping_pulse = mapping_active
        ? (0.5f + 0.5f * std::sin(static_cast<float>(blink_counter) * 0.25f))
        : 0.0f;
    anim_state_.is_connected = ui_connected_;
    anim_state_.is_charging = ui_charging_;
    anim_state_.battery_level = static_cast<float>(ui_battery_pct_) * 0.01f;
    anim_state_.gyro_euler = smooth_euler;

    if (anim_changed || mapping_active || needs_redraw) {
        needs_redraw = false;
        SyncViewport();
    }

    // ZERO idle CPU/GPU load: stop update_timer immediately once every channel has converged!
    const bool keep_running = smooth_camera_active_ || mapping_active || is_mouse_dragging ||
                              is_gyro_dragging || rumble_active || any_channel_unconverged ||
                              gyro_unconverged || hid_dirty_.load(std::memory_order_acquire);
    if (update_timer) {
        if (keep_running && isVisible()) {
            if (!update_timer->isActive()) {
                update_timer->start(16);
            }
        } else if (update_timer->isActive()) {
            update_timer->stop();
        }
    }
}

void PlayerControlPreview::SetSkin(ControllerSkin skin) {
    current_skin = skin;
    needs_redraw = true;
    SyncViewport();
}

void PlayerControlPreview::ResetView() {
    target_rot_x_ = -6.0f;
    target_rot_y_ = 0.0f;
    target_zoom_ = 1.0f;
    smooth_camera_active_ = true;
    is_rear_view = false;
    smooth_euler = {};
    anim_state_.apply_gyro_tilt = false;
    apply_gyro_tilt_.store(false, std::memory_order_relaxed);
    {
        std::scoped_lock lock{state_mutex_};
        motion_values[Settings::NativeMotion::MotionLeft].euler = {};
    }
    needs_redraw = true;
    SyncViewport(true);
    StartAnimationTimerIfNeeded();
}

void PlayerControlPreview::SetRotation(float rx, float ry, float z) {
    target_rot_x_ = std::clamp(rx, -75.0f, 75.0f);
    target_rot_y_ = ry;
    while (target_rot_y_ > 180.0f) target_rot_y_ -= 360.0f;
    while (target_rot_y_ < -180.0f) target_rot_y_ += 360.0f;
    target_zoom_ = std::clamp(z, 0.65f, 1.80f);
    smooth_camera_active_ = true;
    is_rear_view = (std::fabs(target_rot_y_) > 90.0f);
    needs_redraw = true;
    SyncViewport();
    StartAnimationTimerIfNeeded();
}

void PlayerControlPreview::ToggleRearView() {
    if (std::fabs(rot_y) <= 90.0f) {
        SetRotation(-8.0f, 180.0f, target_zoom_);
    } else {
        SetRotation(-6.0f, 0.0f, target_zoom_);
    }
}

void PlayerControlPreview::SetRearView(bool rear) {
    if (is_rear_view != rear) {
        SetRotation(rear ? -8.0f : -6.0f, rear ? 180.0f : 0.0f, target_zoom_);
    }
}

void PlayerControlPreview::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        const QRect gyro_rc = ComputeGyroCardRect(rect().adjusted(2, 2, -2, -2));
        if (gyro_rc.isValid() && gyro_rc.contains(event->pos())) {
            const bool next = !anim_state_.apply_gyro_tilt;
            anim_state_.apply_gyro_tilt = next;
            apply_gyro_tilt_.store(next, std::memory_order_relaxed);
            needs_redraw = true;
            SyncViewport(true);
            StartAnimationTimerIfNeeded();
            event->accept();
            return;
        }
        is_mouse_dragging = true;
        smooth_camera_active_ = false;
        last_mouse_pos = event->pos();
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    if (event->button() == Qt::RightButton) {
        is_gyro_dragging = true;
        anim_state_.apply_gyro_tilt = true;
        apply_gyro_tilt_.store(true, std::memory_order_relaxed);
        last_mouse_pos = event->pos();
        StartAnimationTimerIfNeeded();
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
        while (rot_y > 180.0f) rot_y -= 360.0f;
        while (rot_y < -180.0f) rot_y += 360.0f;
        rot_x = std::clamp(rot_x - static_cast<float>(delta.y()) * 0.45f, -75.0f, 75.0f);
        target_rot_x_ = rot_x;
        target_rot_y_ = rot_y;
        is_rear_view = (std::fabs(rot_y) > 90.0f);
        SyncViewport();
        event->accept();
        return;
    }
    if (is_gyro_dragging) {
        const QPoint delta = event->pos() - last_mouse_pos;
        last_mouse_pos = event->pos();
        {
            std::scoped_lock lock{state_mutex_};
            motion_values[Settings::NativeMotion::MotionLeft].euler.x += static_cast<float>(delta.y()) * 0.02f;
            motion_values[Settings::NativeMotion::MotionLeft].euler.z += static_cast<float>(delta.x()) * 0.02f;
        }
        needs_redraw = true;
        UpdateInput();
        event->accept();
        return;
    }
    const QRect gyro_rc = ComputeGyroCardRect(rect().adjusted(2, 2, -2, -2));
    setCursor((gyro_rc.isValid() && gyro_rc.contains(event->pos()))
                  ? Qt::PointingHandCursor
                  : Qt::OpenHandCursor);
    QFrame::mouseMoveEvent(event);
}

void PlayerControlPreview::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        is_mouse_dragging = false;
        setCursor(Qt::OpenHandCursor);
        UpdateInput();
        event->accept();
        return;
    }
    if (event->button() == Qt::RightButton) {
        is_gyro_dragging = false;
        UpdateInput();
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
        {
            std::scoped_lock lock{state_mutex_};
            motion_values[Settings::NativeMotion::MotionLeft].euler = {};
        }
        smooth_euler = {};
        anim_state_.gyro_euler = {};
        anim_state_.apply_gyro_tilt = false;
        apply_gyro_tilt_.store(false, std::memory_order_relaxed);
        needs_redraw = true;
        SyncViewport();
        event->accept();
        return;
    }
    QFrame::mouseDoubleClickEvent(event);
}

void PlayerControlPreview::wheelEvent(QWheelEvent* event) {
    const float numDegrees = static_cast<float>(event->angleDelta().y()) / 8.0f;
    const float numSteps = numDegrees / 15.0f;
    target_zoom_ = std::clamp(target_zoom_ + numSteps * 0.08f, 0.70f, 1.65f);
    target_rot_x_ = rot_x;
    target_rot_y_ = rot_y;
    smooth_camera_active_ = true;
    needs_redraw = true;
    SyncViewport();
    StartAnimationTimerIfNeeded();
    event->accept();
}

void PlayerControlPreview::paintEvent(QPaintEvent* event) {
    QFrame::paintEvent(event);
    if (use_gl_ && gl_viewport_ && gl_viewport_->IsGLAvailable()) {
        return;
    }

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);

    const QRect r = rect().adjusted(2, 2, -2, -2);
    if (r.width() < 20 || r.height() < 20) {
        return;
    }

    QRadialGradient bg(r.center(), std::max(r.width(), r.height()) * 0.56f);
    bg.setColorAt(0.0, QColor(36, 42, 64, 210));
    bg.setColorAt(0.7, QColor(16, 20, 34, 225));
    bg.setColorAt(1.0, QColor(10, 12, 22, 235));
    p.fillRect(r, bg);

    const qreal dpr = devicePixelRatioF();
    const int rw = std::clamp(static_cast<int>(std::round(r.width() * dpr)), 240, 1280);
    const int rh = std::clamp(static_cast<int>(std::round(r.height() * dpr)), 180, 960);
    if (render_buffer_3d_.width() != rw || render_buffer_3d_.height() != rh) {
        render_buffer_3d_ = QImage(rw, rh, QImage::Format_ARGB32);
    }

    if (renderer_3d_) {
        const auto ed = static_cast<Storm3D::ControllerEdition>(
            std::min(static_cast<u32>(current_skin),
                     static_cast<u32>(Storm3D::ControllerEdition::Count) - 1));
        renderer_3d_->Render(render_buffer_3d_, ui_controller_type_, ed,
                             rot_x, rot_y, zoom, anim_state_);
        p.drawImage(r, render_buffer_3d_);
    }
}

void PlayerControlPreview::PaintHudOverlay(QPainter& p, const QRect& r) const {
    if (r.width() < 40 || r.height() < 40) {
        return;
    }

    const auto theme_pal = StormTheme::GetThemePalette();
    const bool light = theme_pal.is_light;

    QColor badge_bg = light ? QColor(255, 255, 255, 236) : QColor(theme_pal.card);
    if (!light) {
        badge_bg.setAlpha(216);
    }
    QColor badge_border = QColor(theme_pal.borderHover);
    badge_border.setAlpha(light ? 195 : 168);

    const QColor status_ok = light ? QColor(4, 120, 87) : QColor(52, 211, 153);
    const QColor status_warn = light ? QColor(180, 83, 9) : QColor(251, 191, 36);
    const QColor status_err = light ? QColor(185, 28, 28) : QColor(248, 113, 113);
    const QColor text_fg = light ? QColor(15, 23, 42) : QColor(248, 250, 252);
    const QColor muted_fg = light ? QColor(71, 85, 105) : QColor(186, 196, 214);
    const QColor accent_col = QColor(light ? theme_pal.accent : theme_pal.accentHover);

    QFont hud_font = font();
    hud_font.setPixelSize(10);
    hud_font.setBold(true);
    p.setFont(hud_font);
    const QFontMetrics fm(hud_font);

    // 1. Top-Left: Vector Battery Icon + Localized Status Badge (<= 6px pill radius)
    QString status_text;
    QColor status_fg = status_err;
    if (!ui_connected_) {
        status_text = StormLang(QStringLiteral("ОТКЛЮЧЁН"), QStringLiteral("OFFLINE"),
                                QStringLiteral("GETRENNT"), QStringLiteral("HORS LIGNE"),
                                QStringLiteral("已断开"), QStringLiteral("オフライン"));
        status_fg = status_err;
    } else if (ui_charging_) {
        const QString chg = StormLang(QStringLiteral("ЗАРЯД"), QStringLiteral("CHG"),
                                      QStringLiteral("LÄDT"), QStringLiteral("CHG"),
                                      QStringLiteral("充电"), QStringLiteral("充電"));
        status_text = QStringLiteral("%1% %2").arg(ui_battery_pct_).arg(chg);
        status_fg = status_ok;
    } else {
        const QString ready = StormLang(QStringLiteral("ГОТОВ"), QStringLiteral("READY"),
                                        QStringLiteral("BEREIT"), QStringLiteral("PRÊT"),
                                        QStringLiteral("就绪"), QStringLiteral("準備完了"));
        status_text = QStringLiteral("%1% %2").arg(ui_battery_pct_).arg(ready);
        status_fg = (ui_battery_pct_ <= 20) ? status_warn : status_ok;
    }

    const int icon_area_w = 24;
    const int bat_w = std::max(106, icon_area_w + fm.horizontalAdvance(status_text) + 16);
    const QRect bat_rect(r.left() + 8, r.top() + 8, std::min(bat_w, r.width() / 2 - 12), 22);
    p.setPen(QPen(badge_border, 1));
    p.setBrush(badge_bg);
    p.drawRoundedRect(bat_rect, 5, 5);

    // Crisp vector battery icon (outline + terminal nub + charge fill + optional charging bolt)
    {
        const QRectF body_rc(bat_rect.left() + 7.0, bat_rect.center().y() - 4.5, 16.0, 9.0);
        const QRectF tip_rc(body_rc.right() + 0.5, body_rc.center().y() - 2.0, 2.2, 4.0);
        p.setPen(QPen(status_fg, 1.3));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(body_rc, 1.8, 1.8);
        p.setPen(Qt::NoPen);
        p.setBrush(status_fg);
        p.drawRoundedRect(tip_rc, 0.8, 0.8);

        if (ui_connected_) {
            const float fill_frac = std::clamp(static_cast<float>(ui_battery_pct_) / 100.0f, 0.0f, 1.0f);
            const qreal max_fw = body_rc.width() - 3.6;
            const qreal fw = std::max(1.5, max_fw * fill_frac);
            p.setBrush(status_fg);
            p.drawRoundedRect(QRectF(body_rc.left() + 1.8, body_rc.top() + 1.8,
                                     fw, body_rc.height() - 3.6),
                              1.0, 1.0);
            if (ui_charging_) {
                const QPointF bc = body_rc.center();
                QPolygonF bolt;
                bolt << QPointF(bc.x() + 1.2, bc.y() - 4.2)
                     << QPointF(bc.x() - 2.4, bc.y() + 0.4)
                     << QPointF(bc.x() + 0.2, bc.y() + 0.4)
                     << QPointF(bc.x() - 1.2, bc.y() + 4.2)
                     << QPointF(bc.x() + 2.4, bc.y() - 0.4)
                     << QPointF(bc.x() - 0.2, bc.y() - 0.4);
                p.setPen(QPen(light ? QColor(255, 255, 255) : QColor(15, 23, 42), 0.7));
                p.setBrush(QColor(250, 204, 21));
                p.drawPolygon(bolt);
            }
        }
    }
    p.setPen(status_fg);
    p.drawText(bat_rect.adjusted(icon_area_w + 5, 0, -6, 0),
               Qt::AlignVCenter | Qt::AlignLeft, status_text);

    // 2. Top-Right: Clickable Live Artificial Horizon GYROSCOPE Card + Camera Angle Pill
    const QRect gyro_card = ComputeGyroCardRect(r);
    gyro_hit_rect_ = gyro_card.translated(2, 2);
    if (gyro_card.isValid()) {
        const bool tilt_on = anim_state_.apply_gyro_tilt;
        p.setPen(QPen(tilt_on ? accent_col : badge_border, tilt_on ? 1.8 : 1.0));
        p.setBrush(badge_bg);
        p.drawRoundedRect(gyro_card, 6, 6);

        // Active 3D gyro-follow status pip in top-right corner of card
        if (tilt_on) {
            p.setPen(Qt::NoPen);
            p.setBrush(accent_col);
            p.drawEllipse(QPointF(gyro_card.right() - 7.5, gyro_card.top() + 7.5), 2.8, 2.8);
        }

        // Header label (localized)
        QFont micro_font = hud_font;
        micro_font.setPixelSize(9);
        p.setFont(micro_font);
        const QString gyro_hdr = StormLang(QStringLiteral("ГИРОСКОП"), QStringLiteral("GYROSCOPE"),
                                           QStringLiteral("GYRO"), QStringLiteral("GYRO"),
                                           QStringLiteral("陀螺仪"), QStringLiteral("ジャイロ"));
        p.setPen(tilt_on ? accent_col : muted_fg);
        p.drawText(QRect(gyro_card.left() + 4, gyro_card.top() + 2, gyro_card.width() - 8, 13),
                   Qt::AlignCenter, gyro_hdr);

        // Live Artificial Horizon Sphere
        const float pitch_deg = std::clamp(smooth_euler.x * kRadToDeg, -90.0f, 90.0f);
        const float roll_deg = std::clamp(smooth_euler.z * kRadToDeg, -180.0f, 180.0f);
        const qreal dial_d = (gyro_card.height() <= 84) ? 44.0 : 48.0;
        const qreal dial_r = dial_d * 0.5;
        const QPointF dial_c(gyro_card.center().x() + 0.5, gyro_card.top() + 16.0 + dial_r);
        const QRectF dial_rc(dial_c.x() - dial_r, dial_c.y() - dial_r, dial_d, dial_d);

        p.save();
        QPainterPath clip_circle;
        clip_circle.addEllipse(dial_rc);
        p.setClipPath(clip_circle);

        p.save();
        p.translate(dial_c);
        p.rotate(-roll_deg);
        const qreal pitch_px =
            std::clamp(static_cast<qreal>(pitch_deg) / 45.0, -1.0, 1.0) * (dial_r * 0.72);

        // Sky half
        QLinearGradient sky_g(QPointF(0.0, -dial_r * 1.4), QPointF(0.0, pitch_px));
        sky_g.setColorAt(0.0, light ? QColor(29, 78, 216) : QColor(14, 74, 128));
        sky_g.setColorAt(1.0, light ? QColor(96, 165, 250) : QColor(56, 189, 248));
        p.setPen(Qt::NoPen);
        p.setBrush(sky_g);
        p.drawRect(QRectF(-dial_r * 1.6, -dial_r * 1.6, dial_r * 3.2, dial_r * 1.6 + pitch_px));

        // Ground half
        QLinearGradient gnd_g(QPointF(0.0, pitch_px), QPointF(0.0, dial_r * 1.4));
        gnd_g.setColorAt(0.0, light ? QColor(161, 98, 7) : QColor(124, 74, 33));
        gnd_g.setColorAt(1.0, light ? QColor(113, 63, 18) : QColor(52, 30, 18));
        p.setBrush(gnd_g);
        p.drawRect(QRectF(-dial_r * 1.6, pitch_px, dial_r * 3.2, dial_r * 2.0));

        // Horizon bar + subtle +/-15 deg pitch ladder ticks
        p.setPen(QPen(QColor(255, 255, 255, 230), 1.3));
        p.drawLine(QPointF(-dial_r * 1.4, pitch_px), QPointF(dial_r * 1.4, pitch_px));
        p.setPen(QPen(QColor(255, 255, 255, 135), 1.0));
        const qreal tick_dy = dial_r * 0.24;
        p.drawLine(QPointF(-6.0, pitch_px - tick_dy), QPointF(6.0, pitch_px - tick_dy));
        p.drawLine(QPointF(-6.0, pitch_px + tick_dy), QPointF(6.0, pitch_px + tick_dy));
        p.restore();

        // Fixed center aircraft crosshair reticle
        const QColor ret_c = QColor(250, 204, 21);
        p.setPen(QPen(ret_c, 1.5, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(dial_c.x() - 10.0, dial_c.y()), QPointF(dial_c.x() - 3.5, dial_c.y()));
        p.drawLine(QPointF(dial_c.x() + 3.5, dial_c.y()), QPointF(dial_c.x() + 10.0, dial_c.y()));
        p.setPen(Qt::NoPen);
        p.setBrush(ret_c);
        p.drawEllipse(dial_c, 1.8, 1.8);
        p.restore();

        // Crisp circular instrument bezel
        p.setPen(QPen(tilt_on ? accent_col : badge_border, 1.3));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(dial_rc);

        // Unified bottom numeric readouts (Pitch/Roll + Camera Yaw/Pitch inside ONE clean card)
        const QString gp_lbl = StormLang(QStringLiteral("Н"), QStringLiteral("P"),
                                         QStringLiteral("N"), QStringLiteral("T"),
                                         QStringLiteral("俯"), QStringLiteral("P"));
        const QString gr_lbl = StormLang(QStringLiteral("К"), QStringLiteral("R"),
                                         QStringLiteral("R"), QStringLiteral("R"),
                                         QStringLiteral("滚"), QStringLiteral("R"));
        const QString yaw_lbl = StormLang(QStringLiteral("П"), QStringLiteral("Y"),
                                          QStringLiteral("G"), QStringLiteral("L"),
                                          QStringLiteral("偏"), QStringLiteral("Y"));
        const QString gr_txt = QStringLiteral("%1:%2°  %3:%4°")
            .arg(gp_lbl).arg(static_cast<int>(std::lround(pitch_deg)))
            .arg(gr_lbl).arg(static_cast<int>(std::lround(roll_deg)));
        const QString angle_text = QStringLiteral("%1:%2°  %3:%4°")
            .arg(gp_lbl).arg(static_cast<int>(std::lround(rot_x)))
            .arg(yaw_lbl).arg(static_cast<int>(std::lround(rot_y)));
        p.setPen(text_fg);
        p.drawText(QRect(gyro_card.left() + 4, gyro_card.bottom() - 32, gyro_card.width() - 8, 14),
                   Qt::AlignCenter, gr_txt);
        p.setPen(muted_fg);
        p.drawText(QRect(gyro_card.left() + 4, gyro_card.bottom() - 17, gyro_card.width() - 8, 14),
                   Qt::AlignCenter, angle_text);
    }

    // 3. Bottom-Left & Bottom-Right: Compact Live Circular L / R Stick Axis Radars
    const bool show_sticks = (r.width() >= 248 && r.height() >= 180);
    const int stick_card_w = 90;
    const int stick_card_h = 74;
    if (show_sticks) {
        QFont stk_font = hud_font;
        stk_font.setPixelSize(9);
        p.setFont(stk_font);

        auto draw_stick_radar = [&](const QRect& card, const char* tag,
                                    float sx, float sy, float click) {
            const float cx_val = (std::fabs(sx) < 0.005f) ? 0.0f : std::clamp(sx, -1.0f, 1.0f);
            const float cy_val = (std::fabs(sy) < 0.005f) ? 0.0f : std::clamp(sy, -1.0f, 1.0f);
            const bool active = (std::hypot(cx_val, cy_val) > 0.04f) || (click > 0.25f);

            p.setPen(QPen(active ? accent_col : badge_border, active ? 1.4 : 1.0));
            p.setBrush(badge_bg);
            p.drawRoundedRect(card, 6, 6);

            const qreal rad = 23.0;
            const QPointF sc(card.center().x() + 0.5, card.top() + 5.0 + rad);
            const QRectF crc(sc.x() - rad, sc.y() - rad, rad * 2.0, rad * 2.0);

            // Recessed circular dial backing
            p.setPen(QPen(badge_border, 1.0));
            p.setBrush(light ? QColor(241, 245, 249, 230) : QColor(12, 16, 28, 215));
            p.drawEllipse(crc);

            // Faint deadzone ring + orthogonal crosshairs
            QColor grid_c = light ? QColor(148, 163, 184, 145) : QColor(100, 116, 139, 120);
            p.setPen(QPen(grid_c, 0.9));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(sc, rad * 0.24, rad * 0.24);
            p.drawLine(QPointF(sc.x() - rad + 2.0, sc.y()), QPointF(sc.x() + rad - 2.0, sc.y()));
            p.drawLine(QPointF(sc.x(), sc.y() - rad + 2.0), QPointF(sc.x(), sc.y() + rad - 2.0));

            // Live stick vector + glowing dot (clamped strictly inside circle)
            float vx = cx_val;
            float vy = cy_val;
            const float mag = std::hypot(vx, vy);
            if (mag > 1.0f) {
                vx /= mag;
                vy /= mag;
            }
            const QPointF dot_p(sc.x() + vx * (rad - 3.0), sc.y() - vy * (rad - 3.0));
            if (mag > 0.03f) {
                p.setPen(QPen(accent_col, 1.8, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(sc, dot_p);
            }
            const QColor dot_col = (click > 0.25f) ? QColor(56, 239, 255) : accent_col;
            if (active) {
                QColor glow = dot_col;
                glow.setAlpha(95);
                p.setPen(Qt::NoPen);
                p.setBrush(glow);
                p.drawEllipse(dot_p, (click > 0.25f) ? 6.5 : 5.5, (click > 0.25f) ? 6.5 : 5.5);
            }
            p.setPen(QPen(light ? QColor(255, 255, 255) : QColor(15, 23, 42), 0.9));
            p.setBrush(active ? dot_col : muted_fg);
            const qreal dr = (click > 0.25f) ? 4.2 : 3.4;
            p.drawEllipse(dot_p, dr, dr);

            // Crisp live numeric readout underneath
            const QString readout = QStringLiteral("%1: %2, %3")
                .arg(QLatin1String(tag))
                .arg(cx_val, 0, 'f', 2)
                .arg(cy_val, 0, 'f', 2);
            p.setPen(active ? text_fg : muted_fg);
            p.drawText(QRect(card.left() + 2, card.bottom() - 16, card.width() - 4, 14),
                       Qt::AlignCenter, readout);
        };

        const QRect left_card(r.left() + 8, r.bottom() - stick_card_h - 6,
                              stick_card_w, stick_card_h);
        const QRect right_card(r.right() - stick_card_w - 8, r.bottom() - stick_card_h - 6,
                               stick_card_w, stick_card_h);
        draw_stick_radar(left_card, "L", anim_state_.l_stick_x, anim_state_.l_stick_y,
                         anim_state_.l_stick_click);
        draw_stick_radar(right_card, "R", anim_state_.r_stick_x, anim_state_.r_stick_y,
                         anim_state_.r_stick_click);
    }

    // 4. Bottom-Center: Active input button / rumble ribbon (clamped between stick radars)
    p.setFont(hud_font);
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
        active_labels.push_back(StormLang(QStringLiteral("ВИБРАЦИЯ"), QStringLiteral("RUMBLE"),
                                          QStringLiteral("VIBRATION"), QStringLiteral("VIBRATION"),
                                          QStringLiteral("震动"), QStringLiteral("振動")));
    }
    if (!active_labels.isEmpty()) {
        const QString ribbon = active_labels.join(QStringLiteral("  "));
        const int max_pill_w = show_sticks
            ? std::max(60, r.width() - (stick_card_w + 14) * 2)
            : std::max(60, r.width() - 24);
        const int rw_pill = std::min(max_pill_w, std::max(60, fm.horizontalAdvance(ribbon) + 20));
        const QRect pill(r.center().x() - rw_pill / 2, r.bottom() - 26, rw_pill, 20);
        p.setPen(QPen(accent_col, 1));
        p.setBrush(badge_bg);
        p.drawRoundedRect(pill, 5, 5);
        p.setPen(text_fg);
        p.drawText(pill, Qt::AlignCenter, fm.elidedText(ribbon, Qt::ElideRight, pill.width() - 8));
    }
}
