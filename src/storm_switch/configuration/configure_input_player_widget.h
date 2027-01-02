// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>

#include <QFrame>
#include <QImage>
#include <QRect>

#include "common/input.h"
#include "common/settings_input.h"
#include "common/vector_math.h"
#include "hid_core/frontend/emulated_controller.h"
#include "hid_core/hid_types.h"
#include "storm_switch/configuration/controller_3d_renderer.h"

class QTimer;
class QWidget;

namespace Storm3D {
class Controller3DGLViewport;
} // namespace Storm3D

using AnalogParam = std::array<Common::ParamPackage, Settings::NativeAnalog::NumAnalogs>;
using ButtonParam = std::array<Common::ParamPackage, Settings::NativeButton::NumButtons>;

// Widget for representing interactive 3D PBR controller animations
class PlayerControlPreview : public QFrame {
    Q_OBJECT

public:
    explicit PlayerControlPreview(QWidget* parent);
    ~PlayerControlPreview() override;

    // Sets the emulated controller to be displayed
    void SetController(Core::HID::EmulatedController* controller);

    // Disables events from the emulated controller
    void UnloadController();

    // Starts blinking animation at the button specified
    void BeginMappingButton(std::size_t button_id);

    // Starts moving animation at the stick specified
    void BeginMappingAnalog(std::size_t stick_id);

    // Stops any ongoing animation
    void EndMapping();

    // Handles emulated controller events (invoked on HID callback thread)
    void ControllerUpdate(Core::HID::ControllerTriggerType type);

    // Updates input on scheduled interval while active
    void UpdateInput();

    enum class ControllerSkin : u32 {
        ClassicBlack = 0,
        Splatoon2,
        Xenoblade2,
        SmashBrosUltimate,
        MonsterHunterRise,
        MonsterHunterSunbreak,
        Splatoon3,
        ZeldaTotk,
        JoyConNeonRedBlue,
        JoyConGray,
        OLEDWhite,
        AnimalCrossing,
        ZeldaSkywardSword,
        MarioRed,
        PokemonScarletViolet,
        NeonPurpleOrange,
        PastelPinkYellow,
        PastelPurpleGreen,
        FortniteWildcat,
        PikachuEevee,
        Switch2Official,
        GameCubeIndigo,
        GameCubeJetBlack,
        GameCubePlatinum,
        GameCubeSpiceOrange,
        GameCubeEmerald,
        Count
    };

    // Sets controller appearance skin edition
    void SetSkin(ControllerSkin skin);
    ControllerSkin GetSkin() const { return current_skin; }

    // Resets 3D perspective orientation and zoom
    void ResetView();
    float GetRotationX() const { return rot_x; }
    float GetRotationY() const { return rot_y; }
    float GetZoom() const { return zoom; }
    void SetRotation(float rx, float ry, float z = 1.0f);

    void ToggleRearView();
    bool IsRearView() const { return is_rear_view; }
    void SetRearView(bool rear);

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    bool eventFilter(QObject* object, QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private slots:
    void WakeAnimationLoop();

private:
    struct HudSignature {
        bool connected = false;
        bool charging = false;
        int battery_pct = -1;
        int rot_x_int = 0;
        int rot_y_int = 0;
        int gyro_pitch_deg = 0;
        int gyro_roll_deg = 0;
        bool apply_gyro_tilt = false;
        int lx_q = 0;
        int ly_q = 0;
        int rx_q = 0;
        int ry_q = 0;
        u32 active_btn_mask = 0;
        bool is_light_theme = false;

        bool operator==(const HudSignature& o) const = default;
    };

    void ResetInputs();
    void SyncViewport(bool force_hud = false);
    void StartAnimationTimerIfNeeded();
    u32 ComputeActiveButtonMask() const;
    QRect ComputeGyroCardRect(const QRect& r) const;
    void ResolveBatteryTelemetry(const Core::HID::BatteryValues& bats,
                                 Core::HID::EmulatedController* ctrl,
                                 int& out_pct, bool& out_charging) const;
    void PaintHudOverlay(QPainter& p, const QRect& r) const;

    // Shared HID state guarded by state_mutex_
    mutable std::mutex state_mutex_;
    bool is_controller_set{};
    bool is_connected{};
    Core::HID::NpadStyleIndex controller_type{Core::HID::NpadStyleIndex::Fullkey};
    Core::HID::LedPattern led_pattern{0, 0, 0, 0};
    Core::HID::EmulatedController* controller{nullptr};
    int callback_key{};
    Core::HID::ButtonValues button_values{};
    Core::HID::SticksValues stick_values{};
    Core::HID::TriggerValues trigger_values{};
    Core::HID::BatteryValues battery_values{};
    Core::HID::MotionState motion_values{};
    std::chrono::steady_clock::time_point last_motion_wake_{};
    std::chrono::steady_clock::time_point last_anim_step_{};
    float l_stick_vx_{0.0f}, l_stick_vy_{0.0f}, r_stick_vx_{0.0f}, r_stick_vy_{0.0f};

    // Lock-free wake coordination between HID thread and Qt GUI thread
    std::atomic<bool> hid_dirty_{false};
    std::atomic<bool> wake_posted_{false};
    std::atomic<bool> apply_gyro_tilt_{false};

    // GUI-thread-only preview & animation state
    bool needs_redraw{true};
    bool mapping_active{};
    int blink_counter{};
    std::size_t player_index{};
    std::size_t button_mapping_index{Settings::NativeButton::NumButtons};
    std::size_t analog_mapping_index{Settings::NativeAnalog::NumAnalogs};

    ControllerSkin current_skin{ControllerSkin::ClassicBlack};
    float rot_x{-6.0f};
    float rot_y{0.0f};
    float zoom{1.0f};
    bool is_mouse_dragging{false};
    bool is_gyro_dragging{false};
    bool is_rear_view{false};
    QPoint last_mouse_pos{};
    mutable QRect gyro_hit_rect_{};
    Common::Vec3f smooth_euler{};
    std::unique_ptr<Storm3D::Controller3DRenderer> renderer_3d_;
    Storm3D::Controller3DGLViewport* gl_viewport_{nullptr};
    QWidget* hud_overlay_{nullptr};
    bool use_gl_{true};
    Storm3D::ControllerAnimState anim_state_{};
    Core::HID::NpadStyleIndex ui_controller_type_{Core::HID::NpadStyleIndex::Fullkey};
    bool ui_connected_{false};
    int ui_battery_pct_{100};
    bool ui_charging_{false};
    HudSignature last_hud_sig_{};
    bool hud_sig_valid_{false};

    float target_rot_x_{-6.0f};
    float target_rot_y_{0.0f};
    float target_zoom_{1.0f};
    bool smooth_camera_active_{false};
    float rumble_phase_{0.0f};
    QImage render_buffer_3d_;
    QTimer* update_timer{nullptr};
};
