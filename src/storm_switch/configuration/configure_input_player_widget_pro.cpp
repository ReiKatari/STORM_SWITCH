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

void PlayerControlPreview::DrawProController(QPainter& p, const QPointF center) {
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);

    struct ProjectedPt {
        QPointF pt;
        float scale;
    };

    // Parallax tilt angles (subtle 3D perspective without polygon tearing)
    const float rad_y = rot_y * PI_CONST / 180.0f;
    const float rad_x = rot_x * PI_CONST / 180.0f;
    const float cos_y = std::cos(rad_y);
    const float sin_y = std::sin(rad_y);
    const float cos_x = std::cos(rad_x);
    const float sin_x = std::sin(rad_x);

    // Responsive scaling so 3D controller and side HUD cards never overlap at any window size
    const float hud_w = static_cast<float>(rect().width());
    const float hud_h = static_cast<float>(rect().height());
    const float avail_ctrl_w = std::max(190.0f, hud_w - 150.0f);
    const float avail_ctrl_h = std::max(160.0f, hud_h - 32.0f);
    const float base_scale = std::clamp(std::min(avail_ctrl_w / 348.0f, avail_ctrl_h / 290.0f), 0.62f, 1.12f);
    const QPointF controller_center(hud_w * 0.5f, hud_h * 0.5f + 6.0f * base_scale);

    auto Project = [&](float x, float y, float z = 0.0f) -> ProjectedPt {
        const float x1 = x * cos_y + z * sin_y;
        const float y1 = y;
        const float z1 = -x * sin_y + z * cos_y;

        const float x2 = x1;
        const float y2 = y1 * cos_x - z1 * sin_x;
        const float z2 = y1 * sin_x + z1 * cos_x;

        constexpr float camera_dist = 900.0f;
        const float persp = (camera_dist / std::max(100.0f, camera_dist - z2)) * zoom * base_scale;

        return {
            controller_center + QPointF(x2 * persp, y2 * persp),
            persp
        };
    };

    using namespace Settings::NativeButton;
    using namespace Settings::NativeAnalog;

    const float zl_analog = std::clamp(
        std::max(trigger_values[Settings::NativeTrigger::LTrigger].analog.value,
                 button_values[ZL].value ? 1.0f : 0.0f),
        0.0f, 1.0f);
    const float zr_analog = std::clamp(
        std::max(trigger_values[Settings::NativeTrigger::RTrigger].analog.value,
                 button_values[ZR].value ? 1.0f : 0.0f),
        0.0f, 1.0f);

    // =========================================================================
    // HUD COMPONENT 1: High-Tech Battery Card (Top-Left, Clear of Controller)
    // =========================================================================
    auto DrawPhotorealisticBattery = [&](const QPointF bat_pos) {
        const auto bat_status = battery_values[Core::HID::EmulatedDeviceIndex::LeftIndex];
        int pct = 100;
        bool is_charging = false;
        QColor bar_color = QColor(0, 230, 118); // Neon Green

        switch (bat_status) {
        case Common::Input::BatteryLevel::Charging:
            pct = 100;
            is_charging = true;
            bar_color = QColor(0, 229, 255); // Cyan charging
            break;
        case Common::Input::BatteryLevel::Full:
            pct = 100;
            bar_color = QColor(0, 230, 118); // Bright green
            break;
        case Common::Input::BatteryLevel::Medium:
            pct = 75;
            bar_color = QColor(174, 234, 0); // Lime/Amber
            break;
        case Common::Input::BatteryLevel::Low:
            pct = 40;
            bar_color = QColor(255, 171, 0); // Amber/Orange
            break;
        case Common::Input::BatteryLevel::Critical:
            pct = 15;
            bar_color = QColor(255, 23, 68); // Red
            break;
        case Common::Input::BatteryLevel::Empty:
            pct = 5;
            bar_color = QColor(213, 0, 0); // Deep red
            break;
        default:
            pct = 100;
            break;
        }

        // Outer Card Container (Anchored away from controller)
        const float card_w = 126.0f;
        const float card_h = 44.0f;
        const QRectF card_rect(bat_pos.x(), bat_pos.y(), card_w, card_h);
        p.setPen(QPen(QColor(45, 52, 66), 1.2f));
        p.setBrush(QColor(12, 15, 22, 230));
        p.drawRoundedRect(card_rect, 8.0f, 8.0f);

        // Battery Shell
        const QRectF b_shell(bat_pos.x() + 8.0f, bat_pos.y() + 13.0f, 38.0f, 18.0f);
        p.setPen(QPen(QColor(70, 75, 88), 1.5f));
        p.setBrush(QColor(8, 10, 14));
        p.drawRoundedRect(b_shell, 3.5f, 3.5f);

        // Positive Terminal Pip
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(90, 96, 110));
        p.drawRoundedRect(QRectF(b_shell.right() + 1.0f, b_shell.top() + 4.5f, 3.5f, 9.0f), 1.5f, 1.5f);

        // Inner Charge Level Fill
        const float max_fill_w = b_shell.width() - 4.0f;
        const float fill_w = std::max(2.0f, max_fill_w * (pct / 100.0f));
        const QRectF fill_rect(b_shell.left() + 2.0f, b_shell.top() + 2.0f, fill_w, b_shell.height() - 4.0f);

        QLinearGradient fill_grad(fill_rect.topLeft(), fill_rect.bottomLeft());
        fill_grad.setColorAt(0.0, bar_color.lighter(135));
        fill_grad.setColorAt(0.5, bar_color);
        fill_grad.setColorAt(1.0, bar_color.darker(120));
        p.setBrush(fill_grad);
        p.drawRoundedRect(fill_rect, 2.0f, 2.0f);

        // If charging, draw a bright charging bolt icon
        if (is_charging) {
            p.setPen(QColor(255, 235, 59));
            p.setBrush(QColor(255, 235, 59));
            QPolygonF bolt;
            const float bx = b_shell.left() + b_shell.width() * 0.5f;
            const float by = b_shell.top() + b_shell.height() * 0.5f;
            bolt << QPointF(bx + 1.5f, by - 6.0f)
                 << QPointF(bx - 3.5f, by)
                 << QPointF(bx - 0.5f, by)
                 << QPointF(bx - 2.5f, by + 6.0f)
                 << QPointF(bx + 3.5f, by - 1.0f)
                 << QPointF(bx + 0.5f, by - 1.0f);
            p.drawPolygon(bolt);
        }

        // Percentage Text (Clean, crisp, bold 10pt)
        QFont font_pct(QStringLiteral("Segoe UI"), 10, QFont::Bold);
        p.setFont(font_pct);
        p.setPen(is_charging ? QColor(0, 240, 255) : QColor(245, 248, 255));
        const QString pct_str = is_charging ? QStringLiteral("⚡ %1%").arg(pct) : QStringLiteral("%1%").arg(pct);
        const QRectF pct_rect(bat_pos.x() + 52.0f, bat_pos.y() + 6.0f, 68.0f, 18.0f);
        p.drawText(pct_rect, Qt::AlignVCenter | Qt::AlignLeft, pct_str);

        // Subtext "Battery" / "Charging" (Clean 8pt, localized)
        QFont font_sub(QStringLiteral("Segoe UI"), 8, QFont::Normal);
        p.setFont(font_sub);
        p.setPen(QColor(150, 160, 175));
        const QRectF sub_rect(bat_pos.x() + 52.0f, bat_pos.y() + 24.0f, 68.0f, 15.0f);
        p.drawText(sub_rect, Qt::AlignVCenter | Qt::AlignLeft,
                   is_charging ? StormLang(QStringLiteral("Зарядка"), QStringLiteral("Charging")) : StormLang(QStringLiteral("Батарея"), QStringLiteral("Battery")));
    };

    // =========================================================================
    // HUD COMPONENT 2: Colorful 3D Gyroscope (Top-Right, Clear of Controller)
    // =========================================================================
    auto DrawColorfulGyroscope = [&](const QPointF gyro_c, const Common::Vec3f& euler, float size) {
        // Instrument Backdrop Dial
        p.setPen(QPen(QColor(0, 229, 255, 90), 1.2f));
        p.setBrush(QColor(12, 15, 22, 220));
        p.drawEllipse(gyro_c, 36.0f, 36.0f);

        // Compass / Attitude Ring Ticks
        p.setPen(QPen(QColor(255, 255, 255, 40), 1.0f));
        for (int k = 0; k < 8; ++k) {
            const float ang = k * PI_CONST / 4.0f;
            const QPointF p1 = gyro_c + QPointF(std::cos(ang) * 31.0f, std::sin(ang) * 31.0f);
            const QPointF p2 = gyro_c + QPointF(std::cos(ang) * 35.0f, std::sin(ang) * 35.0f);
            p.drawLine(p1, p2);
        }

        // 8 Cube Vertices in local 3D space
        std::array<Common::Vec3f, 8> v = {
            Common::Vec3f{-0.85f, -0.85f, -0.85f}, // 0
            Common::Vec3f{ 0.85f, -0.85f, -0.85f}, // 1
            Common::Vec3f{ 0.85f,  0.85f, -0.85f}, // 2
            Common::Vec3f{-0.85f,  0.85f, -0.85f}, // 3
            Common::Vec3f{-0.85f, -0.85f,  0.85f}, // 4
            Common::Vec3f{ 0.85f, -0.85f,  0.85f}, // 5
            Common::Vec3f{ 0.85f,  0.85f,  0.85f}, // 6
            Common::Vec3f{-0.85f,  0.85f,  0.85f}, // 7
        };

        for (auto& pt : v) {
            pt.RotateFromOrigin(euler.x, euler.y, euler.z);
            pt *= size;
        }

        // 6 Colored Faces with distinct cyber/flight colors
        struct GyroFace {
            std::array<int, 4> idx;
            QColor color;
            float depth;
        };

        std::array<GyroFace, 6> faces = {
            GyroFace{{4, 5, 6, 7}, QColor(0, 229, 255, 205), (v[4].z + v[5].z + v[6].z + v[7].z) * 0.25f}, // Top (+Z, Cyan)
            GyroFace{{0, 3, 2, 1}, QColor(26, 35, 126, 185), (v[0].z + v[3].z + v[2].z + v[1].z) * 0.25f}, // Bottom (-Z, Blue)
            GyroFace{{3, 2, 6, 7}, QColor(0, 230, 118, 205), (v[3].z + v[2].z + v[6].z + v[7].z) * 0.25f}, // Front (+Y, Green)
            GyroFace{{0, 1, 5, 4}, QColor(0, 105, 92,  185), (v[0].z + v[1].z + v[5].z + v[4].z) * 0.25f}, // Back (-Y, Teal)
            GyroFace{{1, 2, 6, 5}, QColor(255, 23, 68, 205), (v[1].z + v[2].z + v[6].z + v[5].z) * 0.25f}, // Right (+X, Red/Magenta)
            GyroFace{{0, 4, 7, 3}, QColor(255, 145, 0, 205), (v[0].z + v[4].z + v[7].z + v[3].z) * 0.25f}, // Left (-X, Gold/Amber)
        };

        // Sort faces back to front (Painter's algorithm on the 3D gyro)
        std::sort(faces.begin(), faces.end(), [](const GyroFace& a, const GyroFace& b) {
            return a.depth < b.depth;
        });

        for (const auto& f : faces) {
            const QPointF p0 = gyro_c + QPointF(v[f.idx[0]].x, v[f.idx[0]].y);
            const QPointF p1 = gyro_c + QPointF(v[f.idx[1]].x, v[f.idx[1]].y);
            const QPointF p2 = gyro_c + QPointF(v[f.idx[2]].x, v[f.idx[2]].y);
            const float cross = (p1.x() - p0.x()) * (p2.y() - p0.y()) - (p1.y() - p0.y()) * (p2.x() - p0.x());
            if (cross > 0.0f) {
                QPolygonF poly;
                poly << p0 << p1 << p2 << (gyro_c + QPointF(v[f.idx[3]].x, v[f.idx[3]].y));
                p.setPen(QPen(f.color.lighter(130), 1.2f));
                p.setBrush(f.color);
                p.drawPolygon(poly);
            }
        }

        // Projecting 3D Coordinate Arrows
        auto DrawAxis = [&](Common::Vec3f dir, const QColor& col) {
            dir.RotateFromOrigin(euler.x, euler.y, euler.z);
            const QPointF end_pt = gyro_c + QPointF(dir.x * size * 1.55f, dir.y * size * 1.55f);
            p.setPen(QPen(col, 1.8f));
            p.drawLine(gyro_c, end_pt);
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            p.drawEllipse(end_pt, 2.5f, 2.5f);
        };
        DrawAxis(Common::Vec3f{1, 0, 0}, QColor(255, 23, 68));  // X = Red
        DrawAxis(Common::Vec3f{0, 1, 0}, QColor(0, 230, 118));  // Y = Green
        DrawAxis(Common::Vec3f{0, 0, 1}, QColor(0, 229, 255));  // Z = Cyan

        // Header label
        QFont font_hdr(QStringLiteral("Segoe UI"), 8, QFont::Bold);
        p.setFont(font_hdr);
        p.setPen(colors.indicator);
        const QRectF hdr_rect(gyro_c.x() - 50.0f, gyro_c.y() - 54.0f, 100.0f, 16.0f);
        p.drawText(hdr_rect, Qt::AlignCenter, StormLang(QStringLiteral("ГИРОСКОП"), QStringLiteral("GYROSCOPE")));

        // Angles text badge with clear, visible degree values
        const float pitch_deg = euler.x * 180.0f / PI_CONST;
        const float roll_deg  = euler.z * 180.0f / PI_CONST;
        const QString angles_str = QStringLiteral("P: %1°  R: %2°")
                                      .arg(int(std::round(pitch_deg)))
                                      .arg(int(std::round(roll_deg)));
        const QRectF badge_r(gyro_c.x() - 54.0f, gyro_c.y() + 42.0f, 108.0f, 20.0f);
        p.setPen(QPen(QColor(40, 48, 64), 1.2f));
        p.setBrush(QColor(12, 16, 24, 230));
        p.drawRoundedRect(badge_r, 5.0f, 5.0f);

        QFont font_angles(QStringLiteral("Segoe UI"), 8, QFont::Bold);
        p.setFont(font_angles);
        p.setPen(QColor(230, 240, 255));
        p.drawText(badge_r, Qt::AlignCenter, angles_str);
    };

    // =========================================================================
    // HUD COMPONENT 3: Precision Stick Radars (Under Controller, Centered L/R)
    // =========================================================================
    auto DrawModernStickRadar = [&](bool is_left, const QPointF radar_c) {
        const auto stick_id = is_left ? Settings::NativeAnalog::LStick : Settings::NativeAnalog::RStick;
        const auto button_id = is_left ? Settings::NativeButton::LStick : Settings::NativeButton::RStick;
        const auto& stick = stick_values[stick_id];
        const bool is_clicked = button_values[button_id].value;

        const float sx = std::clamp(stick.x.value, -1.0f, 1.0f);
        const float sy = std::clamp(stick.y.value, -1.0f, 1.0f);

        constexpr float radar_r = 38.0f;

        // Dark Radar Glass Plate with subtle radial gradient
        QRadialGradient plate_grad(radar_c, radar_r * 1.2f);
        plate_grad.setColorAt(0.0, QColor(16, 20, 28, 220));
        plate_grad.setColorAt(0.7, QColor(10, 12, 18, 235));
        plate_grad.setColorAt(1.0, QColor(6, 8, 12, 245));
        p.setPen(QPen(is_clicked ? colors.indicator : QColor(40, 46, 58), 1.4f));
        p.setBrush(plate_grad);
        p.drawEllipse(radar_c, radar_r, radar_r);

        // Outer 100% Boundary Ring (dashed)
        p.setPen(QPen(QColor(0, 240, 255, 90), 1.0f, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(radar_c, radar_r * 0.90f, radar_r * 0.90f);

        // 50% Mid-Range Guide Ring
        p.setPen(QPen(QColor(255, 255, 255, 25), 0.8f));
        p.drawEllipse(radar_c, radar_r * 0.45f, radar_r * 0.45f);

        // Crosshair Lines
        p.setPen(QPen(QColor(255, 255, 255, 30), 0.8f));
        p.drawLine(QPointF(radar_c.x() - radar_r * 0.85f, radar_c.y()), QPointF(radar_c.x() + radar_r * 0.85f, radar_c.y()));
        p.drawLine(QPointF(radar_c.x(), radar_c.y() - radar_r * 0.85f), QPointF(radar_c.x(), radar_c.y() + radar_r * 0.85f));

        // Deadzone Circle (Amber/Red glow)
        const float deadzone_r = radar_r * 0.90f * std::clamp(stick.x.properties.deadzone, 0.05f, 0.45f);
        p.setPen(QPen(colors.deadzone, 0.9f, Qt::DotLine));
        p.setBrush(QColor(colors.deadzone.red(), colors.deadzone.green(), colors.deadzone.blue(), 25));
        p.drawEllipse(radar_c, deadzone_r, deadzone_r);

        // Deflection Vector Line from center to target
        const QPointF target_pt = radar_c + QPointF(sx * radar_r * 0.90f, sy * radar_r * 0.90f);
        p.setPen(QPen(colors.indicator, 1.8f));
        p.drawLine(radar_c, target_pt);

        // Stick Target Dot with Multi-Layer Glow
        QRadialGradient dot_glow(target_pt, 9.0f);
        dot_glow.setColorAt(0.0, colors.indicator);
        dot_glow.setColorAt(0.4, QColor(colors.indicator.red(), colors.indicator.green(), colors.indicator.blue(), 120));
        dot_glow.setColorAt(1.0, QColor(colors.indicator.red(), colors.indicator.green(), colors.indicator.blue(), 0));
        p.setPen(Qt::NoPen);
        p.setBrush(dot_glow);
        p.drawEllipse(target_pt, 9.0f, 9.0f);

        p.setBrush(QColor(255, 255, 255));
        p.drawEllipse(target_pt, 3.5f, 3.5f);

        // Stick Click Badge (L3 / R3)
        if (is_clicked) {
            const QRectF click_rect(radar_c.x() - 18.0f, radar_c.y() - 10.0f, 36.0f, 20.0f);
            p.setPen(QPen(colors.indicator, 1.2f));
            p.setBrush(colors.highlight);
            p.drawRoundedRect(click_rect, 4.0f, 4.0f);
            QFont font_click(QStringLiteral("Segoe UI"), 8, QFont::Bold);
            p.setFont(font_click);
            p.setPen(QColor(255, 255, 255));
            p.drawText(click_rect, Qt::AlignCenter, is_left ? QStringLiteral("L3") : QStringLiteral("R3"));
        }

        // Coordinate text badge below radar with clear visible numbers
        const QString coord_str = QStringLiteral("%1: X[%2] Y[%3]")
                                      .arg(is_left ? QStringLiteral("L") : QStringLiteral("R"))
                                      .arg(sx, 5, 'f', 2, QLatin1Char(' '))
                                      .arg(sy, 5, 'f', 2, QLatin1Char(' '));
        const QRectF badge_rect(radar_c.x() - 62.0f, radar_c.y() + radar_r + 6.0f, 124.0f, 20.0f);
        p.setPen(QPen(QColor(40, 48, 64), 1.2f));
        p.setBrush(QColor(12, 16, 24, 230));
        p.drawRoundedRect(badge_rect, 5.0f, 5.0f);

        QFont font_coord(QStringLiteral("Segoe UI"), 8, QFont::Bold);
        p.setFont(font_coord);
        p.setPen(QColor(0, 240, 255));
        p.drawText(badge_rect, Qt::AlignCenter, coord_str);
    };

    // Calculate non-overlapping HUD positions in dedicated Left / Right HUD columns
    const QPointF bat_pos(10.0f, 10.0f);
    const QPointF gyro_pos(std::max(180.0f, hud_w - 66.0f), 56.0f);
    const float radar_y = std::clamp(hud_h - 68.0f, 118.0f, std::max(118.0f, hud_h - 30.0f));
    const QPointF left_radar(72.0f, radar_y);
    const QPointF right_radar(std::max(210.0f, hud_w - 72.0f), radar_y);

    const bool front_facing = (cos_y >= 0.0f);
    constexpr float Z_FRONT = 13.0f;
    constexpr float Z_REAR  = -13.0f;
    constexpr float Z_GRIP_FRONT = 15.0f;
    constexpr float Z_GRIP_REAR  = -15.0f;

    // 1. Studio Floor Shadow & Contact Shadows
    {
        const auto sp = Project(0.0f, 122.0f, -18.0f);
        const float s_rx = 255.0f * sp.scale;
        const float s_ry = 86.0f * sp.scale;
        QRadialGradient floor_shadow(sp.pt, s_rx);
        floor_shadow.setColorAt(0.0, QColor(0, 0, 0, 175));
        floor_shadow.setColorAt(0.38, QColor(0, 0, 0, 105));
        floor_shadow.setColorAt(0.72, QColor(0, 0, 0, 38));
        floor_shadow.setColorAt(1.0, QColor(0, 0, 0, 0));
        p.setPen(Qt::NoPen);
        p.setBrush(floor_shadow);
        p.drawEllipse(sp.pt, s_rx, s_ry);
    }

    auto BuildBodyPolygon = [&](float z_plane, float xy_scale = 1.0f) -> QPolygonF {
        QPolygonF poly;
        poly.reserve(static_cast<int>(pro_body.size()));
        for (std::size_t i = 0; i < pro_body.size() / 2; ++i) {
            poly << Project(pro_body[i * 2 + 0] * xy_scale, pro_body[i * 2 + 1] * xy_scale, z_plane).pt;
        }
        for (int i = static_cast<int>(pro_body.size() / 2) - 1; i >= 0; --i) {
            poly << Project(-pro_body[i * 2 + 0] * xy_scale, pro_body[i * 2 + 1] * xy_scale, z_plane).pt;
        }
        return poly;
    };

    auto BuildHandlePolygon = [&](bool is_left, float z_plane, float xy_scale = 1.0f) -> QPolygonF {
        const float sgn = is_left ? -1.0f : 1.0f;
        QPolygonF poly;
        poly.reserve(static_cast<int>(pro_left_handle.size() / 2));
        for (std::size_t i = 0; i < pro_left_handle.size() / 2; ++i) {
            const float hx = sgn * pro_left_handle[i * 2 + 0] * xy_scale;
            const float hy = pro_left_handle[i * 2 + 1] * xy_scale;
            poly << Project(hx, hy, z_plane).pt;
        }
        return poly;
    };

    auto DrawVolumetricMidsection3D = [&](bool step_rear_to_front) {
        constexpr int SLICES = 16;
        const float z_start = step_rear_to_front ? Z_REAR : Z_FRONT;
        const float z_end   = step_rear_to_front ? Z_FRONT : Z_REAR;
        const float hg_start = step_rear_to_front ? Z_GRIP_REAR : Z_GRIP_FRONT;
        const float hg_end   = step_rear_to_front ? Z_GRIP_FRONT : Z_GRIP_REAR;

        for (int s = 1; s < SLICES; ++s) {
            const float t = static_cast<float>(s) / static_cast<float>(SLICES);
            const float z_cur = z_start + t * (z_end - z_start);
            const float hg_cur = hg_start + t * (hg_end - hg_start);
            const float bevel = 0.968f + 0.032f * std::sin(t * PI_CONST);
            const bool is_seam = (s == SLICES / 2);

            const int shade_factor = 148 - static_cast<int>(28.0f * std::sin(t * PI_CONST));
            QColor wall_col = colors.primary.darker(shade_factor);
            wall_col.setAlpha(255);

            p.setPen(is_seam ? QPen(QColor(8, 10, 14, 240), 1.8f * zoom)
                             : QPen(colors.body_rim.darker(155), 1.0f));
            p.setBrush(wall_col);
            p.drawPolygon(BuildBodyPolygon(z_cur, bevel));

            auto draw_handle_slice = [&](bool is_left) {
                const QColor g_col = (is_left ? colors.left : colors.right).darker(shade_factor - 8);
                p.setPen(is_seam ? QPen(QColor(8, 10, 14, 235), 1.6f * zoom)
                                 : QPen(g_col.darker(135), 1.0f));
                p.setBrush(g_col);
                p.drawPolygon(BuildHandlePolygon(is_left, hg_cur, bevel));
            };
            if (sin_y >= 0.0f) {
                draw_handle_slice(true);
                draw_handle_slice(false);
            } else {
                draw_handle_slice(false);
                draw_handle_slice(true);
            }
        }

        // 3D Top Expansion / USB-C / Sync Housing Wall
        {
            QPolygonF top_wall;
            top_wall << Project(-52.0f, -130.0f, -9.0f).pt
                     << Project( 52.0f, -130.0f, -9.0f).pt
                     << Project( 52.0f, -130.0f,  9.0f).pt
                     << Project(-52.0f, -130.0f,  9.0f).pt;
            p.setPen(QPen(QColor(45, 50, 62), 1.2f));
            p.setBrush(QColor(20, 23, 29));
            p.drawPolygon(top_wall);

            const auto usbc_pos = Project(0.0f, -131.0f, 0.0f);
            const float port_w = 9.5f * usbc_pos.scale;
            const float port_h = 4.2f * usbc_pos.scale;
            p.setPen(QPen(QColor(82, 90, 106), 1.2f));
            p.setBrush(QColor(8, 10, 14));
            p.drawRoundedRect(QRectF(usbc_pos.pt.x() - port_w, usbc_pos.pt.y() - port_h,
                                     port_w * 2.0f, port_h * 2.0f), 3.0f, 2.0f);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(185, 192, 206));
            p.drawRoundedRect(QRectF(usbc_pos.pt.x() - port_w * 0.62f, usbc_pos.pt.y() - port_h * 0.30f,
                                     port_w * 1.24f, port_h * 0.60f), 1.0f, 1.0f);

            const auto sync_pos = Project(24.0f, -131.0f, 0.0f);
            p.setPen(QPen(QColor(65, 72, 85), 0.9f));
            p.setBrush(QColor(34, 38, 46));
            p.drawEllipse(sync_pos.pt, 3.2f * sync_pos.scale, 3.2f * sync_pos.scale);

            const auto led_pos = Project(-24.0f, -131.0f, 0.0f);
            p.setPen(Qt::NoPen);
            p.setBrush(is_connected ? QColor(0, 248, 148) : QColor(42, 48, 56));
            p.drawEllipse(led_pos.pt, 2.3f * led_pos.scale, 2.3f * led_pos.scale);
        }

        auto DrawVolumetricTrigger3D = [&](bool is_left, float analog, bool pressed, const QString& label) {
            const float sgn = is_left ? -1.0f : 1.0f;
            const bool is_active = (analog > 0.05f || pressed);
            const float dy = analog * 7.5f;
            const float dz = -analog * 3.5f;

            for (int ts = 0; ts < 5; ++ts) {
                const float z_t = -17.0f + dz + ts * 2.4f;
                const auto p_t_in  = Project(sgn * 58.0f,  -168.0f + dy, z_t);
                const auto p_t_out = Project(sgn * 126.0f, -159.0f + dy, z_t);
                const auto p_b_out = Project(sgn * 128.0f, -141.0f + dy, z_t);
                const auto p_b_in  = Project(sgn * 56.0f,  -146.0f + dy, z_t);

                QPolygonF trig_poly;
                trig_poly << p_t_in.pt << p_t_out.pt << p_b_out.pt << p_b_in.pt;

                QLinearGradient tg(p_t_in.pt, p_b_in.pt);
                if (is_active) {
                    tg.setColorAt(0.0, colors.indicator.lighter(135));
                    tg.setColorAt(0.5, colors.indicator);
                    tg.setColorAt(1.0, colors.indicator.darker(125));
                } else {
                    tg.setColorAt(0.0, QColor(74, 82, 98));
                    tg.setColorAt(0.4, QColor(48, 54, 66));
                    tg.setColorAt(1.0, QColor(24, 28, 35));
                }
                p.setPen(QPen(is_active ? colors.indicator.lighter(135) : QColor(62, 70, 86), 1.4f));
                p.setBrush(tg);
                p.drawPolygon(trig_poly);
            }

            const float z_lbl = front_facing ? (-7.0f + dz) : (-17.5f + dz);
            const auto lbl_pos = Project(sgn * 92.0f, -154.0f + dy, z_lbl);
            const float lbl_w = 42.0f * lbl_pos.scale;
            const float lbl_h = 20.0f * lbl_pos.scale;
            QFont font_lbl(QStringLiteral("Segoe UI"), 10, QFont::Bold);
            p.setFont(font_lbl);
            p.setPen(is_active ? QColor(255, 255, 255) : QColor(225, 235, 250));
            p.drawText(QRectF(lbl_pos.pt.x() - lbl_w * 0.5f, lbl_pos.pt.y() - lbl_h * 0.5f, lbl_w, lbl_h),
                       Qt::AlignCenter, label);
        };

        auto DrawVolumetricBumper3D = [&](bool is_left, bool pressed, const QString& label) {
            const float sgn = is_left ? -1.0f : 1.0f;
            const float dy = pressed ? 3.8f : 0.0f;

            for (int bs = 0; bs < 5; ++bs) {
                const float z_b = 1.5f + bs * 2.2f;
                const auto p_t_in  = Project(sgn * 55.0f,  -142.0f + dy, z_b);
                const auto p_t_out = Project(sgn * 122.0f, -135.0f + dy, z_b);
                const auto p_b_out = Project(sgn * 124.0f, -121.0f + dy, z_b);
                const auto p_b_in  = Project(sgn * 53.0f,  -125.0f + dy, z_b);

                QPolygonF bump_poly;
                bump_poly << p_t_in.pt << p_t_out.pt << p_b_out.pt << p_b_in.pt;

                QLinearGradient bg(p_t_in.pt, p_b_in.pt);
                if (pressed) {
                    bg.setColorAt(0.0, colors.highlight.lighter(135));
                    bg.setColorAt(0.5, colors.highlight);
                    bg.setColorAt(1.0, colors.highlight.darker(125));
                } else {
                    bg.setColorAt(0.0, QColor(86, 94, 110));
                    bg.setColorAt(0.4, colors.button);
                    bg.setColorAt(1.0, colors.button.darker(130));
                }
                p.setPen(QPen(pressed ? colors.indicator : QColor(70, 78, 95), 1.4f));
                p.setBrush(bg);
                p.drawPolygon(bump_poly);
            }

            const float z_lbl = front_facing ? 10.8f : 1.2f;
            const auto lbl_pos = Project(sgn * 88.0f, -132.0f + dy, z_lbl);
            const float lbl_w = 36.0f * lbl_pos.scale;
            const float lbl_h = 18.0f * lbl_pos.scale;
            QFont font_lbl(QStringLiteral("Segoe UI"), 10, QFont::Bold);
            p.setFont(font_lbl);
            p.setPen(pressed ? QColor(255, 255, 255) : QColor(235, 242, 255));
            p.drawText(QRectF(lbl_pos.pt.x() - lbl_w * 0.5f, lbl_pos.pt.y() - lbl_h * 0.5f, lbl_w, lbl_h),
                       Qt::AlignCenter, label);
        };

        if (step_rear_to_front) {
            DrawVolumetricTrigger3D(true, zl_analog, button_values[ZL].value, QStringLiteral("ZL"));
            DrawVolumetricTrigger3D(false, zr_analog, button_values[ZR].value, QStringLiteral("ZR"));
            DrawVolumetricBumper3D(true, button_values[L].value, QStringLiteral("L"));
            DrawVolumetricBumper3D(false, button_values[R].value, QStringLiteral("R"));
        } else {
            DrawVolumetricBumper3D(true, button_values[L].value, QStringLiteral("L"));
            DrawVolumetricBumper3D(false, button_values[R].value, QStringLiteral("R"));
            DrawVolumetricTrigger3D(true, zl_analog, button_values[ZL].value, QStringLiteral("ZL"));
            DrawVolumetricTrigger3D(false, zr_analog, button_values[ZR].value, QStringLiteral("ZR"));
        }
    };

    auto DrawRearShell3D = [&]() {
        {
            const QPolygonF rear_body = BuildBodyPolygon(Z_REAR, 0.985f);
            const auto rt = Project(0.0f, -95.0f, Z_REAR);
            const auto rb = Project(0.0f,  60.0f, Z_REAR);
            QLinearGradient rear_grad(rt.pt, rb.pt);
            rear_grad.setColorAt(0.0, colors.primary.darker(118));
            rear_grad.setColorAt(0.3, colors.primary.darker(132));
            rear_grad.setColorAt(0.7, colors.primary.darker(145));
            rear_grad.setColorAt(1.0, colors.primary.darker(162));

            p.setPen(QPen(colors.body_rim.darker(130), 1.3f));
            p.setBrush(rear_grad);
            p.drawPolygon(rear_body);
        }

        auto DrawRearGrip3D = [&](bool is_left) {
            const float sgn = is_left ? -1.0f : 1.0f;
            const QColor main_col = is_left ? colors.left : colors.right;
            const QColor hi_col   = is_left ? colors.grip_left_highlight : colors.grip_right_highlight;
            const QColor sh_col   = is_left ? colors.grip_left_shadow : colors.grip_right_shadow;

            const QPolygonF rear_handle = BuildHandlePolygon(is_left, Z_GRIP_REAR, 0.985f);
            const auto h_outer = Project(sgn * 190.0f, 10.0f, Z_GRIP_REAR);
            const auto h_inner = Project(sgn * 100.0f, 10.0f, Z_GRIP_REAR);
            QLinearGradient h_grad(h_outer.pt, h_inner.pt);
            h_grad.setColorAt(0.0, hi_col.darker(108));
            h_grad.setColorAt(0.35, main_col.darker(115));
            h_grad.setColorAt(0.75, main_col.darker(132));
            h_grad.setColorAt(1.0, sh_col.darker(120));

            p.setPen(QPen(QColor(16, 18, 24, 210), 1.2f));
            p.setBrush(h_grad);
            p.drawPolygon(rear_handle);

            p.setPen(Qt::NoPen);
            const int start_x = is_left ? -182 : 130;
            const int end_x   = is_left ? -130 : 182;
            for (int dy = -15; dy <= 95; dy += 11) {
                for (int dx = start_x; dx <= end_x; dx += 11) {
                    const int offset = ((dy / 11) % 2 == 0) ? 5 : 0;
                    const auto dot = Project(static_cast<float>(dx + offset), static_cast<float>(dy), Z_GRIP_REAR - 0.2f);
                    const float ds = 1.9f * dot.scale;
                    QPolygonF diamond;
                    diamond << QPointF(dot.pt.x(), dot.pt.y() - ds)
                            << QPointF(dot.pt.x() + ds * 0.68f, dot.pt.y())
                            << QPointF(dot.pt.x(), dot.pt.y() + ds)
                            << QPointF(dot.pt.x() - ds * 0.68f, dot.pt.y());
                    p.setBrush(QColor(255, 255, 255, 18));
                    p.drawPolygon(diamond);
                }
            }
        };
        DrawRearGrip3D(true);
        DrawRearGrip3D(false);

        {
            const float z_hatch = Z_REAR - 0.4f;
            QPolygonF batt_hatch;
            batt_hatch << Project(-48.0f, -44.0f, z_hatch).pt
                       << Project( 48.0f, -44.0f, z_hatch).pt
                       << Project( 45.0f,  32.0f, z_hatch).pt
                       << Project(-45.0f,  32.0f, z_hatch).pt;

            const auto bht = Project(0.0f, -44.0f, z_hatch);
            const auto bhb = Project(0.0f,  32.0f, z_hatch);
            QLinearGradient bh_grad(bht.pt, bhb.pt);
            bh_grad.setColorAt(0.0, colors.primary.darker(152));
            bh_grad.setColorAt(0.5, colors.primary.darker(168));
            bh_grad.setColorAt(1.0, colors.primary.darker(158));

            p.setPen(QPen(colors.body_rim.darker(135), 1.2f));
            p.setBrush(bh_grad);
            p.drawPolygon(batt_hatch);

            if (current_skin == ControllerSkin::ClassicBlack) {
                p.setPen(QPen(QColor(195, 165, 78, 120), 1.1f));
                p.drawLine(Project(-38.0f, -32.0f, z_hatch - 0.1f).pt, Project(38.0f, -32.0f, z_hatch - 0.1f).pt);
                p.drawLine(Project(-28.0f,  18.0f, z_hatch - 0.1f).pt, Project(28.0f,  18.0f, z_hatch - 0.1f).pt);
            } else if (current_skin == ControllerSkin::CyberStorm) {
                p.setPen(QPen(QColor(0, 245, 255, 180), 1.5f * zoom));
                p.drawLine(Project(-42.0f, -38.0f, z_hatch - 0.1f).pt, Project(-18.0f, -38.0f, z_hatch - 0.1f).pt);
                p.drawLine(Project( 18.0f, -38.0f, z_hatch - 0.1f).pt, Project( 42.0f, -38.0f, z_hatch - 0.1f).pt);
                p.setPen(QPen(QColor(255, 28, 118, 180), 1.5f * zoom));
                p.drawLine(Project(-38.0f,  26.0f, z_hatch - 0.1f).pt, Project( 38.0f,  26.0f, z_hatch - 0.1f).pt);
            } else {
                p.setPen(QPen(QColor(colors.emblem.red(), colors.emblem.green(), colors.emblem.blue(), 130), 1.3f * zoom));
                p.setBrush(Qt::NoBrush);
                const auto emb_c = Project(0.0f, -14.0f, z_hatch - 0.1f);
                p.drawEllipse(emb_c.pt, 22.0f * emb_c.scale, 22.0f * emb_c.scale);
            }

            const auto logo_pos = Project(0.0f, -15.0f, z_hatch - 0.2f);
            const float lw = 13.5f * logo_pos.scale;
            const float lh = 17.5f * logo_pos.scale;
            p.setPen(QPen(QColor(175, 182, 196, 155), 1.1f));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(logo_pos.pt.x() - lw, logo_pos.pt.y() - lh * 0.5f, lw * 2.0f, lh), 3.0f, 3.0f);
            p.drawLine(QPointF(logo_pos.pt.x(), logo_pos.pt.y() - lh * 0.5f),
                       QPointF(logo_pos.pt.x(), logo_pos.pt.y() + lh * 0.5f));

            p.setPen(QColor(150, 158, 172, 145));
            SetTextFont(p, 0.58f * logo_pos.scale);
            DrawText(p, Project(0.0f, 12.0f, z_hatch - 0.2f).pt, 0.58f * logo_pos.scale,
                     current_skin == ControllerSkin::CyberStorm
                         ? QStringLiteral("STORM PRO 3D // HAC-013")
                         : QStringLiteral("MOD. HAC-013  5V=500mA"));

            auto DrawScrew = [&](float sx, float sy) {
                const auto sp = Project(sx, sy, z_hatch - 0.2f);
                const float sr = 3.2f * sp.scale;
                QRadialGradient screw_grad(sp.pt - QPointF(sr * 0.2f, sr * 0.2f), sr * 1.2f);
                screw_grad.setColorAt(0.0, QColor(145, 152, 168));
                screw_grad.setColorAt(0.5, QColor(88, 94, 106));
                screw_grad.setColorAt(1.0, QColor(28, 30, 36));
                p.setPen(QPen(QColor(18, 20, 26), 0.8f));
                p.setBrush(screw_grad);
                p.drawEllipse(sp.pt, sr, sr);
                p.setPen(QPen(QColor(32, 35, 42), 0.9f));
                p.drawLine(QPointF(sp.pt.x() - sr * 0.52f, sp.pt.y()), QPointF(sp.pt.x() + sr * 0.52f, sp.pt.y()));
                p.drawLine(QPointF(sp.pt.x(), sp.pt.y() - sr * 0.52f), QPointF(sp.pt.x(), sp.pt.y() + sr * 0.52f));
            };
            DrawScrew(-52.0f, -26.0f);
            DrawScrew( 52.0f, -26.0f);
            DrawScrew(-49.0f,  36.0f);
            DrawScrew( 49.0f,  36.0f);
        }
    };

    const Pro3DView pro_view{cos_y, sin_y, cos_x, sin_x, zoom, base_scale, controller_center};

    // =========================================================================
    // EXECUTE 3D VOLUMETRIC DEPTH-SORTED PASSES (360° ORBIT & PITCH)
    // =========================================================================
    if (front_facing) {
        DrawRearShell3D();
        DrawVolumetricMidsection3D(true);
        DrawProFrontShellAndControls3D(p, pro_view);
    } else {
        DrawProFrontShellAndControls3D(p, pro_view);
        DrawVolumetricMidsection3D(false);
        DrawRearShell3D();
    }

    // -------------------------------------------------------------------------
    // LAYER 13: HUD Overlays (Non-Overlapping, Beautifully Positioned)
    // -------------------------------------------------------------------------
    DrawPhotorealisticBattery(bat_pos);
    DrawColorfulGyroscope(gyro_pos, smooth_euler, 16.0f);
    DrawModernStickRadar(true, left_radar);
    DrawModernStickRadar(false, right_radar);

    // Active Pressed Buttons Ribbon (Centered below stick radars, only when active)
    {
        struct ActiveBadge {
            QString name{};
            bool active{false};
        };
        const std::array<ActiveBadge, 14> active_badges = {
            ActiveBadge{QStringLiteral("A"), button_values[A].value},
            ActiveBadge{QStringLiteral("B"), button_values[B].value},
            ActiveBadge{QStringLiteral("X"), button_values[X].value},
            ActiveBadge{QStringLiteral("Y"), button_values[Y].value},
            ActiveBadge{QStringLiteral("L"), button_values[L].value},
            ActiveBadge{QStringLiteral("R"), button_values[R].value},
            ActiveBadge{QStringLiteral("ZL"), zl_analog > 0.15f || button_values[ZL].value},
            ActiveBadge{QStringLiteral("ZR"), zr_analog > 0.15f || button_values[ZR].value},
            ActiveBadge{QStringLiteral("L3"), button_values[Settings::NativeButton::LStick].value},
            ActiveBadge{QStringLiteral("R3"), button_values[Settings::NativeButton::RStick].value},
            ActiveBadge{QStringLiteral("\u25B2"), button_values[DUp].value},
            ActiveBadge{QStringLiteral("\u25BC"), button_values[DDown].value},
            ActiveBadge{QStringLiteral("\u25C0"), button_values[DLeft].value},
            ActiveBadge{QStringLiteral("\u25B6"), button_values[DRight].value},
        };

        std::vector<QString> pressed_names;
        for (const auto& b : active_badges) {
            if (b.active) {
                pressed_names.push_back(b.name);
            }
        }

        if (!pressed_names.empty()) {
            const float badge_w = 26.0f;
            const float badge_h = 18.0f;
            const float spacing = 6.0f;
            const float total_w = pressed_names.size() * badge_w + (pressed_names.size() - 1) * spacing;
            float start_x = center.x() - total_w * 0.5f;
            const float badge_y = std::max(36.0f, hud_h - 14.0f);

            for (const auto& name : pressed_names) {
                QRectF b_rect(start_x, badge_y - badge_h * 0.5f, badge_w, badge_h);
                p.setPen(QPen(colors.indicator.lighter(130), 1.2f));
                QLinearGradient b_grad(b_rect.topLeft(), b_rect.bottomLeft());
                b_grad.setColorAt(0.0, colors.indicator.darker(110));
                b_grad.setColorAt(1.0, colors.indicator.darker(160));
                p.setBrush(b_grad);
                p.drawRoundedRect(b_rect, 4.0f, 4.0f);

                QFont font_badge(QStringLiteral("Segoe UI"), 8, QFont::Bold);
                p.setFont(font_badge);
                p.setPen(QColor(255, 255, 255));
                p.drawText(b_rect, Qt::AlignCenter, name);
                start_x += badge_w + spacing;
            }
        }
    }
}

void PlayerControlPreview::DrawProBody(QPainter& p, const QPointF center) {
    std::array<QPointF, pro_left_handle.size() / 2> qleft_handle;
    std::array<QPointF, pro_left_handle.size() / 2> qright_handle;
    std::array<QPointF, pro_body.size()> qbody;
    constexpr int radius1 = 32;

    for (std::size_t point = 0; point < pro_left_handle.size() / 2; ++point) {
        const float left_x = pro_left_handle[point * 2 + 0];
        const float left_y = pro_left_handle[point * 2 + 1];

        qleft_handle[point] = center + QPointF(left_x, left_y);
        qright_handle[point] = center + QPointF(-left_x, left_y);
    }
    for (std::size_t point = 0; point < pro_body.size() / 2; ++point) {
        const float body_x = pro_body[point * 2 + 0];
        const float body_y = pro_body[point * 2 + 1];

        qbody[point] = center + QPointF(body_x, body_y);
        qbody[pro_body.size() - 1 - point] = center + QPointF(-body_x, body_y);
    }

    // 1. Photorealistic Volumetric Drop Shadow beneath controller
    {
        QRadialGradient shadow_grad(center.x(), center.y() + 50.0, 250.0);
        shadow_grad.setColorAt(0.0, QColor(0, 0, 0, 130));
        shadow_grad.setColorAt(0.55, QColor(0, 0, 0, 50));
        shadow_grad.setColorAt(0.95, QColor(0, 0, 0, 0));
        p.setPen(Qt::NoPen);
        p.setBrush(shadow_grad);
        p.drawEllipse(center + QPointF(0, 50), 245.0, 115.0);
    }

    // 2. Volumetric 3D Left Handle with ergonomic curvature shading
    {
        QLinearGradient left_grad(center.x() - 190.0, center.y(), center.x() - 100.0, center.y());
        left_grad.setColorAt(0.0, colors.grip_left_highlight);
        left_grad.setColorAt(0.35, colors.left);
        left_grad.setColorAt(0.85, colors.left.darker(115));
        left_grad.setColorAt(1.0, colors.grip_left_shadow);

        p.setPen(QPen(colors.outline, 1.2));
        p.setBrush(left_grad);
        DrawPolygon(p, qleft_handle);

        // Tactile micro-dot grip texture on left handle
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 22));
        for (int dy = -25; dy <= 95; dy += 12) {
            for (int dx = -180; dx <= -130; dx += 12) {
                const QPointF dot_pos = center + QPointF(dx + ((dy % 24 == 0) ? 6 : 0), dy);
                p.drawEllipse(dot_pos, 1.2, 1.2);
            }
        }
    }

    // 3. Volumetric 3D Right Handle with ergonomic curvature shading
    {
        QLinearGradient right_grad(center.x() + 190.0, center.y(), center.x() + 100.0, center.y());
        right_grad.setColorAt(0.0, colors.grip_right_highlight);
        right_grad.setColorAt(0.35, colors.right);
        right_grad.setColorAt(0.85, colors.right.darker(115));
        right_grad.setColorAt(1.0, colors.grip_right_shadow);

        p.setPen(QPen(colors.outline, 1.2));
        p.setBrush(right_grad);
        DrawPolygon(p, qright_handle);

        // Tactile micro-dot grip texture on right handle
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 22));
        for (int dy = -25; dy <= 95; dy += 12) {
            for (int dx = 130; dx <= 180; dx += 12) {
                const QPointF dot_pos = center + QPointF(dx + ((dy % 24 == 0) ? 6 : 0), dy);
                p.drawEllipse(dot_pos, 1.2, 1.2);
            }
        }
    }

    // 4. Main Body: Smoky Polycarbonate Chassis with Depth Shading
    {
        QLinearGradient body_grad(center.x(), center.y() - 90.0, center.x(), center.y() + 100.0);
        body_grad.setColorAt(0.0, colors.primary.lighter(125));
        body_grad.setColorAt(0.2, colors.primary);
        body_grad.setColorAt(0.8, colors.primary.darker(110));
        body_grad.setColorAt(1.0, colors.primary.darker(125));

        p.setPen(QPen(colors.outline, 1.2));
        p.setBrush(body_grad);
        DrawPolygon(p, qbody);

        // Subtle internal structural ribbing (visible through smoky translucent plastic)
        p.setPen(QPen(colors.body_inner, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(center.x() - 52, center.y() - 32, 104, 64), 10.0, 10.0);
        p.drawLine(center + QPointF(-40, 0), center + QPointF(40, 0));
        p.drawLine(center + QPointF(0, -32), center + QPointF(0, 32));

        // Polished top rim bevel highlight
        if (colors.body_rim.alpha() > 0) {
            p.setPen(QPen(colors.body_rim, 1.5));
            p.drawArc(QRectF(center.x() - 145, center.y() - 88, 290, 80), 30 * 16, 120 * 16);
        }
    }

    // 5. Authentic Edition Emblems & Signature Graphics
    switch (current_skin) {
    case ControllerSkin::Xenoblade2: {
        // Pyra / Aegis Emerald Core Crystal (Rhombus) + Golden Wings
        p.save();
        p.setPen(QPen(colors.emblem_secondary, 2.0));
        p.setBrush(QColor(colors.emblem_secondary.red(), colors.emblem_secondary.green(), colors.emblem_secondary.blue(), 60));
        const QPointF wing_left[] = {center + QPointF(-24, -18), center + QPointF(-48, -32), center + QPointF(-40, -14), center + QPointF(-24, -8)};
        const QPointF wing_right[] = {center + QPointF(24, -18), center + QPointF(48, -32), center + QPointF(40, -14), center + QPointF(24, -8)};
        p.drawPolygon(wing_left, 4);
        p.drawPolygon(wing_right, 4);

        const QPointF crystal[] = {center + QPointF(0, -34), center + QPointF(16, -16), center + QPointF(0, 2), center + QPointF(-16, -16)};
        p.setPen(QPen(QColor(255, 255, 255, 220), 1.5));
        p.setBrush(colors.emblem);
        p.drawPolygon(crystal, 4);
        p.setPen(QPen(QColor(255, 255, 255, 180), 1.0));
        p.drawLine(center + QPointF(0, -34), center + QPointF(0, 2));
        p.drawLine(center + QPointF(-16, -16), center + QPointF(16, -16));
        p.restore();
        break;
    }
    case ControllerSkin::SmashBrosUltimate: {
        // Super Smash Bros. Signature Off-Center Cross
        p.save();
        p.setPen(QPen(colors.emblem_secondary, 1.5));
        p.setBrush(colors.emblem);
        p.drawRect(QRectF(center.x() - 20, center.y() - 65, 13, 115));
        p.drawRect(QRectF(center.x() - 110, center.y() - 32, 215, 13));
        p.restore();
        break;
    }
    case ControllerSkin::ZeldaTotk: {
        // Zonai Sacred Swirl & Ancient Dragon Runes
        p.save();
        p.setPen(QPen(colors.emblem, 2.2, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawArc(QRectF(center.x() - 35, center.y() - 40, 70, 70), 45 * 16, 270 * 16);
        p.drawArc(QRectF(center.x() - 25, center.y() - 30, 50, 50), 180 * 16, 220 * 16);
        p.setPen(QPen(colors.emblem_secondary, 1.8));
        p.drawLine(center + QPointF(40, -45), center + QPointF(65, -30));
        p.drawLine(center + QPointF(65, -30), center + QPointF(55, -15));
        p.drawLine(center + QPointF(55, -15), center + QPointF(75, 5));
        p.restore();
        break;
    }
    case ControllerSkin::Splatoon3: {
        // Splatoon 3 Ink Splatters (Neon Yellow & Violet)
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(colors.emblem);
        p.drawEllipse(center + QPointF(-25, -28), 16.0, 13.0);
        p.drawEllipse(center + QPointF(-38, -20), 9.0, 8.0);
        p.drawEllipse(center + QPointF(-16, -42), 6.5, 6.0);
        p.drawEllipse(center + QPointF(-44, -36), 4.5, 4.5);
        p.setBrush(colors.emblem_secondary);
        p.drawEllipse(center + QPointF(22, 10), 14.0, 12.0);
        p.drawEllipse(center + QPointF(35, 18), 8.0, 7.5);
        p.drawEllipse(center + QPointF(12, 24), 6.0, 5.5);
        p.restore();
        break;
    }
    case ControllerSkin::MonsterHunterRise: {
        // Magnamalo Golden Dragon Armor & Flame Crest
        p.save();
        p.setPen(QPen(colors.emblem, 2.0));
        p.setBrush(QColor(colors.emblem.red(), colors.emblem.green(), colors.emblem.blue(), 50));
        const QPointF blade1[] = {center + QPointF(0, -45), center + QPointF(14, -25), center + QPointF(0, -10)};
        const QPointF blade2[] = {center + QPointF(0, -45), center + QPointF(-14, -25), center + QPointF(0, -10)};
        p.drawPolyline(blade1, 3);
        p.drawPolyline(blade2, 3);
        p.setPen(QPen(colors.emblem_secondary, 1.8));
        p.drawArc(QRectF(center.x() - 40, center.y() - 35, 80, 55), 20 * 16, 140 * 16);
        p.restore();
        break;
    }
    case ControllerSkin::PokemonScarletViolet: {
        // Naranja / Uva Academy Shield Crest
        p.save();
        p.setPen(QPen(colors.emblem, 1.8));
        p.setBrush(QColor(colors.emblem.red(), colors.emblem.green(), colors.emblem.blue(), 40));
        const QPointF shield[] = {
            center + QPointF(0, -38), center + QPointF(20, -32), center + QPointF(20, -10),
            center + QPointF(0, 10), center + QPointF(-20, -10), center + QPointF(-20, -32)
        };
        p.drawPolygon(shield, 6);
        p.setPen(QPen(colors.emblem_secondary, 1.5));
        p.drawLine(center + QPointF(0, -38), center + QPointF(0, 10));
        p.drawLine(center + QPointF(-20, -20), center + QPointF(20, -20));
        p.restore();
        break;
    }
    case ControllerSkin::CyberStorm: {
        // STORM Soft Cyberpunk Vector Grid & Lightning Trace
        p.save();
        p.setPen(QPen(colors.emblem, 1.6));
        p.drawLine(center + QPointF(-70, -25), center + QPointF(-35, -25));
        p.drawLine(center + QPointF(-35, -25), center + QPointF(-15, -45));
        p.drawLine(center + QPointF(-15, -45), center + QPointF(20, -45));
        p.drawLine(center + QPointF(20, -45), center + QPointF(40, -25));
        p.drawLine(center + QPointF(40, -25), center + QPointF(75, -25));
        p.setPen(Qt::NoPen);
        p.setBrush(colors.emblem);
        p.drawEllipse(center + QPointF(-35, -25), 3.0, 3.0);
        p.drawEllipse(center + QPointF(40, -25), 3.0, 3.0);
        p.setPen(QPen(colors.emblem_secondary, 2.0));
        const QPointF bolt[] = {center + QPointF(4, -30), center + QPointF(-4, -16), center + QPointF(2, -16), center + QPointF(-2, -4)};
        p.drawPolyline(bolt, 4);
        p.restore();
        break;
    }
    default:
        break;
    }

    // 6. Joy-Con Stick Wells with Chamfered Friction Ring and Inner Occlusion
    const QPointF left_well = center + QPoint(-111, -55);
    const QPointF right_well = center + QPoint(51, 0);

    for (const QPointF& well_center : {left_well, right_well}) {
        p.setPen(QPen(colors.outline, 1.4));
        QRadialGradient well_grad(well_center, radius1);
        well_grad.setColorAt(0.0, QColor(16, 18, 22));
        well_grad.setColorAt(0.7, QColor(28, 32, 38));
        well_grad.setColorAt(0.95, QColor(48, 52, 60));
        well_grad.setColorAt(1.0, colors.outline);
        p.setBrush(well_grad);
        p.drawEllipse(well_center, radius1, radius1);

        p.setPen(QPen(QColor(70, 75, 85, 120), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(well_center, radius1 - 3.0f, radius1 - 3.0f);
    }
}


void PlayerControlPreview::DrawProTriggers(QPainter& p, const QPointF center,
                                           const Common::Input::ButtonStatus& left_pressed,
                                           const Common::Input::ButtonStatus& right_pressed) {
    std::array<QPointF, pro_left_trigger.size() / 2> qleft_trigger;
    std::array<QPointF, pro_left_trigger.size() / 2> qright_trigger;
    std::array<QPointF, pro_body_top.size()> qbody_top;

    for (std::size_t point = 0; point < pro_left_trigger.size() / 2; ++point) {
        const float trigger_x = pro_left_trigger[point * 2 + 0];
        const float trigger_y = pro_left_trigger[point * 2 + 1];

        qleft_trigger[point] =
            center + QPointF(trigger_x, trigger_y + (left_pressed.value ? 2 : 0));
        qright_trigger[point] =
            center + QPointF(-trigger_x, trigger_y + (right_pressed.value ? 2 : 0));
    }

    for (std::size_t point = 0; point < pro_body_top.size() / 2; ++point) {
        const float top_x = pro_body_top[point * 2 + 0];
        const float top_y = pro_body_top[point * 2 + 1];

        qbody_top[pro_body_top.size() - 1 - point] = center + QPointF(-top_x, top_y);
        qbody_top[point] = center + QPointF(top_x, top_y);
    }

    // Pro body detail
    p.setPen(colors.outline);
    p.setBrush(colors.primary);
    DrawPolygon(p, qbody_top);

    // Left trigger
    p.setBrush(left_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qleft_trigger);

    // Right trigger
    p.setBrush(right_pressed.value ? colors.highlight : colors.button);
    DrawPolygon(p, qright_trigger);
}

