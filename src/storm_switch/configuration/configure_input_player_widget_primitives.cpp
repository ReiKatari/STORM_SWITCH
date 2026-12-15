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

void PlayerControlPreview::DrawJoystick(QPainter& p, const QPointF center, float size,
                                        const Common::Input::ButtonStatus& pressed) {
    const float radius1 = 13.0f * size;
    const float radius2 = 9.0f * size;

    // Outer circle
    p.setPen(colors.outline);
    p.setBrush(pressed.value ? colors.highlight : colors.button);
    DrawCircle(p, center, radius1);

    // Cross
    p.drawLine(center - QPoint(radius1, 0), center + QPoint(radius1, 0));
    p.drawLine(center - QPoint(0, radius1), center + QPoint(0, radius1));

    // Inner circle
    p.setBrush(pressed.value ? colors.highlight2 : colors.button2);
    DrawCircle(p, center, radius2);
}

void PlayerControlPreview::DrawJoystickSideview(QPainter& p, const QPointF center, float angle,
                                                float size,
                                                const Common::Input::ButtonStatus& pressed) {
    QVector<QPointF> joystick;
    joystick.reserve(static_cast<int>(left_joystick_sideview.size() / 2));

    for (std::size_t point = 0; point < left_joystick_sideview.size() / 2; ++point) {
        joystick.append(QPointF(left_joystick_sideview[point * 2] * size + (pressed.value ? 1 : 0),
                                left_joystick_sideview[point * 2 + 1] * size - 1));
    }

    // Rotate joystick
    QTransform t;
    t.translate(center.x(), center.y());
    t.rotate(18 * angle);
    QPolygonF p2 = t.map(QPolygonF(joystick));

    // Draw joystick
    p.setPen(colors.outline);
    p.setBrush(pressed.value ? colors.highlight : colors.button);
    p.drawPolygon(p2);
    p.drawLine(p2.at(1), p2.at(30));
    p.drawLine(p2.at(32), p2.at(71));
}

void PlayerControlPreview::DrawProJoystick(QPainter& p, const QPointF center, const QPointF offset,
                                           float offset_scalar,
                                           const Common::Input::ButtonStatus& pressed) {
    const float radius1 = 24.0f;
    const float radius2 = 17.0f;

    const QPointF offset_center = center + offset * offset_scalar;

    const auto amplitude = static_cast<float>(
        1.0 - std::sqrt((offset.x() * offset.x()) + (offset.y() * offset.y())) * 0.1f);

    const float rotation =
        ((offset.x() == 0.f) ? std::atan(1.f) * 2.f : std::atan(offset.y() / offset.x())) *
        (180.f / (std::atan(1.f) * 4.f));

    // 1. Draw metallic stick neck/shaft when tilted
    if (offset.x() != 0.0f || offset.y() != 0.0f) {
        p.save();
        p.setPen(QPen(QColor(30, 32, 36), 1.0));
        QLinearGradient shaft_grad(center, offset_center);
        shaft_grad.setColorAt(0.0, QColor(70, 75, 85));
        shaft_grad.setColorAt(0.5, QColor(145, 150, 165));
        shaft_grad.setColorAt(1.0, QColor(60, 64, 72));
        p.setBrush(shaft_grad);
        const QPointF normal(-offset.y(), offset.x());
        const float len = std::max(0.001f, std::sqrt(float(normal.x() * normal.x() + normal.y() * normal.y())));
        const QPointF unit_norm = normal / len * 6.0f;
        const QPointF shaft_poly[] = {
            center - unit_norm,
            center + unit_norm,
            offset_center + unit_norm * 0.8f,
            offset_center - unit_norm * 0.8f
        };
        p.drawPolygon(shaft_poly, 4);
        p.restore();
    }

    p.save();
    p.translate(offset_center);
    p.rotate(rotation);

    // 2. Outer rubber thumb-pad with spherical lighting
    p.setPen(QPen(colors.outline, 1.2));
    if (pressed.value) {
        p.setBrush(colors.highlight);
    } else {
        QRadialGradient pad_grad(QPointF(-radius1 * 0.3f, -radius1 * 0.3f), radius1 * 1.3f);
        pad_grad.setColorAt(0.0, QColor(75, 80, 90));
        pad_grad.setColorAt(0.5, colors.button);
        pad_grad.setColorAt(1.0, colors.button.darker(130));
        p.setBrush(pad_grad);
    }
    p.drawEllipse(QPointF(0, 0), radius1 * amplitude, radius1);

    // 3. 4 Authentic Tactile Cardinal Notches on the outer rim of thumb-pad
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(18, 20, 24, 180));
    constexpr std::array<float, 4> notch_angles = {0.0f, float(PI_CONST * 0.5f), float(PI_CONST), float(PI_CONST * 1.5f)};
    for (float notch_rad : notch_angles) {
        const QPointF notch_pos(std::cos(notch_rad) * (radius1 - 2.0f) * amplitude,
                                std::sin(notch_rad) * (radius1 - 2.0f));
        p.drawEllipse(notch_pos, 1.6f * amplitude, 1.6f);
    }

    // 4. Inner concave thumb bowl
    const float inner_offset =
        (radius1 - radius2) * 0.4f * ((offset.x() == 0 && offset.y() < 0) ? -1.0f : 1.0f);
    const float offset_factor = (1.0f - amplitude) / 0.1f;
    const QPointF bowl_pos = QPointF((offset.x() < 0) ? -inner_offset : inner_offset, 0) * offset_factor;

    if (pressed.value) {
        p.setBrush(colors.highlight2);
    } else {
        QRadialGradient bowl_grad(bowl_pos, radius2);
        bowl_grad.setColorAt(0.0, colors.button2.darker(120));
        bowl_grad.setColorAt(0.7, colors.button2);
        bowl_grad.setColorAt(1.0, QColor(60, 65, 75));
        p.setBrush(bowl_grad);
    }
    p.setPen(QPen(QColor(15, 17, 20), 0.8));
    p.drawEllipse(bowl_pos, radius2 * amplitude, radius2);

    p.restore();
}

void PlayerControlPreview::DrawGCJoystick(QPainter& p, const QPointF center,
                                          const Common::Input::ButtonStatus& pressed) {
    // Outer circle
    p.setPen(colors.outline);
    p.setBrush(pressed.value ? colors.highlight : colors.button);
    DrawCircle(p, center, 26.0f);

    // Inner circle
    p.setBrush(pressed.value ? colors.highlight2 : colors.button2);
    DrawCircle(p, center, 19.0f);
    p.setBrush(colors.transparent);
    DrawCircle(p, center, 13.5f);
    DrawCircle(p, center, 7.5f);
}

void PlayerControlPreview::DrawRawJoystick(QPainter& p, QPointF center_left, QPointF center_right) {
    using namespace Settings::NativeAnalog;
    if (center_right != QPointF(0, 0)) {
        DrawJoystickProperties(p, center_right, stick_values[RStick].x.properties);
        p.setPen(colors.indicator);
        p.setBrush(colors.indicator);
        DrawJoystickDot(p, center_right, stick_values[RStick], true);
        p.setPen(colors.indicator2);
        p.setBrush(colors.indicator2);
        DrawJoystickDot(p, center_right, stick_values[RStick], false);
    }

    if (center_left != QPointF(0, 0)) {
        DrawJoystickProperties(p, center_left, stick_values[LStick].x.properties);
        p.setPen(colors.indicator);
        p.setBrush(colors.indicator);
        DrawJoystickDot(p, center_left, stick_values[LStick], true);
        p.setPen(colors.indicator2);
        p.setBrush(colors.indicator2);
        DrawJoystickDot(p, center_left, stick_values[LStick], false);
    }
}

void PlayerControlPreview::DrawJoystickProperties(
    QPainter& p, const QPointF center, const Common::Input::AnalogProperties& properties) {
    constexpr float size = 45.0f;
    const float range = size * properties.range;
    const float deadzone = size * properties.deadzone;

    // Max range zone circle
    p.setPen(colors.outline);
    p.setBrush(colors.transparent);
    QPen pen = p.pen();
    pen.setStyle(Qt::DotLine);
    p.setPen(pen);
    DrawCircle(p, center, range);

    // Deadzone circle
    pen.setColor(colors.deadzone);
    p.setPen(pen);
    DrawCircle(p, center, deadzone);
}

void PlayerControlPreview::DrawJoystickDot(QPainter& p, const QPointF center,
                                           const Common::Input::StickStatus& stick, bool raw) {
    constexpr float size = 45.0f;
    const float range = size * stick.x.properties.range;

    if (raw) {
        const QPointF value = QPointF(stick.x.raw_value, stick.y.raw_value) * size;
        DrawCircle(p, center + value, 2);
        return;
    }

    const QPointF value = QPointF(stick.x.value, stick.y.value) * range;
    DrawCircle(p, center + value, 2);
}

void PlayerControlPreview::DrawRoundButton(QPainter& p, QPointF center,
                                           const Common::Input::ButtonStatus& pressed, float width,
                                           float height, Direction direction, float radius) {
    if (pressed.value) {
        switch (direction) {
        case Direction::Left:
            center.setX(center.x() - 1);
            break;
        case Direction::Right:
            center.setX(center.x() + 1);
            break;
        case Direction::Down:
            center.setY(center.y() + 1);
            break;
        case Direction::Up:
            center.setY(center.y() - 1);
            break;
        case Direction::None:
            break;
        }
    }
    QRectF rect = {center.x() - width, center.y() - height, width * 2.0f, height * 2.0f};
    p.setBrush(GetButtonColor(button_color, pressed.value, pressed.turbo));
    p.drawRoundedRect(rect, radius, radius);
}
void PlayerControlPreview::DrawMinusButton(QPainter& p, const QPointF center,
                                           const Common::Input::ButtonStatus& pressed,
                                           int button_size) {
    p.setPen(colors.outline);
    p.setBrush(GetButtonColor(colors.button, pressed.value, pressed.turbo));
    DrawRectangle(p, center, button_size, button_size / 3.0f);
}
void PlayerControlPreview::DrawPlusButton(QPainter& p, const QPointF center,
                                          const Common::Input::ButtonStatus& pressed,
                                          int button_size) {
    // Draw outer line
    p.setPen(colors.outline);
    p.setBrush(GetButtonColor(colors.button, pressed.value, pressed.turbo));
    DrawRectangle(p, center, button_size, button_size / 3.0f);
    DrawRectangle(p, center, button_size / 3.0f, button_size);

    // Scale down size
    button_size *= 0.88f;

    // Draw inner color
    p.setPen(colors.transparent);
    DrawRectangle(p, center, button_size, button_size / 3.0f);
    DrawRectangle(p, center, button_size / 3.0f, button_size);
}

void PlayerControlPreview::DrawGCButtonX(QPainter& p, const QPointF center,
                                         const Common::Input::ButtonStatus& pressed) {
    std::array<QPointF, gc_button_x.size() / 2> button_x;

    for (std::size_t point = 0; point < gc_button_x.size() / 2; ++point) {
        button_x[point] = center + QPointF(gc_button_x[point * 2], gc_button_x[point * 2 + 1]);
    }

    p.setPen(colors.outline);
    p.setBrush(GetButtonColor(colors.button, pressed.value, pressed.turbo));
    DrawPolygon(p, button_x);
}

void PlayerControlPreview::DrawGCButtonY(QPainter& p, const QPointF center,
                                         const Common::Input::ButtonStatus& pressed) {
    std::array<QPointF, gc_button_y.size() / 2> button_x;

    for (std::size_t point = 0; point < gc_button_y.size() / 2; ++point) {
        button_x[point] = center + QPointF(gc_button_y[point * 2], gc_button_y[point * 2 + 1]);
    }

    p.setPen(colors.outline);
    p.setBrush(GetButtonColor(colors.button, pressed.value, pressed.turbo));
    DrawPolygon(p, button_x);
}

void PlayerControlPreview::DrawGCButtonZ(QPainter& p, const QPointF center,
                                         const Common::Input::ButtonStatus& pressed) {
    std::array<QPointF, gc_button_z.size() / 2> button_x;

    for (std::size_t point = 0; point < gc_button_z.size() / 2; ++point) {
        button_x[point] = center + QPointF(gc_button_z[point * 2],
                                           gc_button_z[point * 2 + 1] + (pressed.value ? 1 : 0));
    }

    p.setPen(colors.outline);
    p.setBrush(GetButtonColor(colors.button2, pressed.value, pressed.turbo));
    DrawPolygon(p, button_x);
}

void PlayerControlPreview::DrawCircleButton(QPainter& p, const QPointF center,
                                            const Common::Input::ButtonStatus& pressed,
                                            float button_size) {

    p.setBrush(GetButtonColor(button_color, pressed.value, pressed.turbo));
    p.drawEllipse(center, button_size, button_size);
}

void PlayerControlPreview::DrawArrowButtonOutline(QPainter& p, const QPointF center, float size) {
    const std::size_t arrow_points = up_arrow_button.size() / 2;
    std::array<QPointF, (arrow_points - 1) * 4> arrow_button_outline;

    for (std::size_t point = 0; point < arrow_points - 1; ++point) {
        const float up_arrow_x = up_arrow_button[point * 2 + 0];
        const float up_arrow_y = up_arrow_button[point * 2 + 1];

        arrow_button_outline[point] = center + QPointF(up_arrow_x * size, up_arrow_y * size);
        arrow_button_outline[(arrow_points - 1) * 2 - point - 1] =
            center + QPointF(up_arrow_y * size, up_arrow_x * size);
        arrow_button_outline[(arrow_points - 1) * 2 + point] =
            center + QPointF(-up_arrow_x * size, -up_arrow_y * size);
        arrow_button_outline[(arrow_points - 1) * 4 - point - 1] =
            center + QPointF(-up_arrow_y * size, -up_arrow_x * size);
    }
    // Draw arrow button outline
    p.setPen(colors.outline);
    p.setBrush(colors.transparent);
    DrawPolygon(p, arrow_button_outline);
}

void PlayerControlPreview::DrawArrowButton(QPainter& p, const QPointF center,
                                           const Direction direction,
                                           const Common::Input::ButtonStatus& pressed, float size) {
    std::array<QPointF, up_arrow_button.size() / 2> arrow_button;
    QPoint offset;

    for (std::size_t point = 0; point < up_arrow_button.size() / 2; ++point) {
        const float up_arrow_x = up_arrow_button[point * 2 + 0];
        const float up_arrow_y = up_arrow_button[point * 2 + 1];

        switch (direction) {
        case Direction::Up:
            arrow_button[point] = center + QPointF(up_arrow_x * size, up_arrow_y * size);
            break;
        case Direction::Right:
            arrow_button[point] = center + QPointF(-up_arrow_y * size, up_arrow_x * size);
            break;
        case Direction::Down:
            arrow_button[point] = center + QPointF(up_arrow_x * size, -up_arrow_y * size);
            break;
        case Direction::Left:
            // Compiler doesn't optimize this correctly check why
            arrow_button[point] = center + QPointF(up_arrow_y * size, up_arrow_x * size);
            break;
        case Direction::None:
            break;
        }
    }

    // Draw arrow button
    p.setPen(pressed.value ? colors.highlight : colors.button);
    p.setBrush(GetButtonColor(colors.button, pressed.value, pressed.turbo));
    DrawPolygon(p, arrow_button);

    switch (direction) {
    case Direction::Up:
        offset = QPoint(0, -20 * size);
        break;
    case Direction::Right:
        offset = QPoint(20 * size, 0);
        break;
    case Direction::Down:
        offset = QPoint(0, 20 * size);
        break;
    case Direction::Left:
        offset = QPoint(-20 * size, 0);
        break;
    case Direction::None:
        offset = QPoint(0, 0);
        break;
    }

    // Draw arrow icon
    p.setPen(colors.font2);
    p.setBrush(colors.font2);
    DrawArrow(p, center + offset, direction, size);
}

void PlayerControlPreview::DrawTriggerButton(QPainter& p, const QPointF center,
                                             const Direction direction,
                                             const Common::Input::ButtonStatus& pressed) {
    std::array<QPointF, trigger_button.size() / 2> qtrigger_button;

    for (std::size_t point = 0; point < trigger_button.size() / 2; ++point) {
        const float trigger_button_x = trigger_button[point * 2 + 0];
        const float trigger_button_y = trigger_button[point * 2 + 1];

        switch (direction) {
        case Direction::Left:
            qtrigger_button[point] = center + QPointF(-trigger_button_x, trigger_button_y);
            break;
        case Direction::Right:
            qtrigger_button[point] = center + QPointF(trigger_button_x, trigger_button_y);
            break;
        case Direction::Up:
        case Direction::Down:
        case Direction::None:
            break;
        }
    }

    // Draw arrow button
    p.setPen(colors.outline);
    p.setBrush(GetButtonColor(colors.button, pressed.value, pressed.turbo));
    DrawPolygon(p, qtrigger_button);
}

QColor PlayerControlPreview::GetButtonColor(QColor default_color, bool is_pressed, bool turbo) {
    if (is_pressed && turbo) {
        return colors.button_turbo;
    }
    if (is_pressed) {
        return colors.highlight;
    }
    return default_color;
}

void PlayerControlPreview::DrawBattery(QPainter& p, QPointF center,
                                       Common::Input::BatteryLevel battery) {
    if (battery == Common::Input::BatteryLevel::None) {
        return;
    }
    // Draw outline
    p.setPen(QPen(colors.button, 5));
    p.setBrush(colors.transparent);
    p.drawRoundedRect(center.x(), center.y(), 34, 16, 2, 2);

    p.setPen(QPen(colors.button, 3));
    p.drawRect(center.x() + 35, center.y() + 4.5f, 4, 7);

    // Draw Battery shape
    p.setPen(QPen(colors.indicator2, 3));
    p.setBrush(colors.transparent);
    p.drawRoundedRect(center.x(), center.y(), 34, 16, 2, 2);

    p.setPen(QPen(colors.indicator2, 1));
    p.setBrush(colors.indicator2);
    p.drawRect(center.x() + 35, center.y() + 4.5f, 4, 7);
    switch (battery) {
    case Common::Input::BatteryLevel::Charging:
        p.drawRect(center.x(), center.y(), 34, 16);
        p.setPen(colors.slider);
        p.setBrush(colors.charging);
        DrawSymbol(p, center + QPointF(17.0f, 8.0f), Symbol::Charging, 2.1f);
        break;
    case Common::Input::BatteryLevel::Full:
        p.drawRect(center.x(), center.y(), 34, 16);
        break;
    case Common::Input::BatteryLevel::Medium:
        p.drawRect(center.x(), center.y(), 25, 16);
        break;
    case Common::Input::BatteryLevel::Low:
        p.drawRect(center.x(), center.y(), 17, 16);
        break;
    case Common::Input::BatteryLevel::Critical:
        p.drawRect(center.x(), center.y(), 6, 16);
        break;
    case Common::Input::BatteryLevel::Empty:
        p.drawRect(center.x(), center.y(), 3, 16);
        break;
    default:
        break;
    }
}

void PlayerControlPreview::DrawSymbol(QPainter& p, const QPointF center, Symbol symbol,
                                      float icon_size) {
    std::array<QPointF, house.size() / 2> house_icon;
    std::array<QPointF, symbol_a.size() / 2> a_icon;
    std::array<QPointF, symbol_b.size() / 2> b_icon;
    std::array<QPointF, symbol_x.size() / 2> x_icon;
    std::array<QPointF, symbol_y.size() / 2> y_icon;
    std::array<QPointF, symbol_l.size() / 2> l_icon;
    std::array<QPointF, symbol_r.size() / 2> r_icon;
    std::array<QPointF, symbol_c.size() / 2> c_icon;
    std::array<QPointF, symbol_zl.size() / 2> zl_icon;
    std::array<QPointF, symbol_sl.size() / 2> sl_icon;
    std::array<QPointF, symbol_zr.size() / 2> zr_icon;
    std::array<QPointF, symbol_sr.size() / 2> sr_icon;
    std::array<QPointF, symbol_charging.size() / 2> charging_icon;
    switch (symbol) {
    case Symbol::House:
        for (std::size_t point = 0; point < house.size() / 2; ++point) {
            house_icon[point] = center + QPointF(house[point * 2] * icon_size,
                                                 (house[point * 2 + 1] - 0.025f) * icon_size);
        }
        p.drawPolygon(house_icon.data(), static_cast<int>(house_icon.size()));
        break;
    case Symbol::A:
        for (std::size_t point = 0; point < symbol_a.size() / 2; ++point) {
            a_icon[point] = center + QPointF(symbol_a[point * 2] * icon_size,
                                             symbol_a[point * 2 + 1] * icon_size);
        }
        p.drawPolygon(a_icon.data(), static_cast<int>(a_icon.size()));
        break;
    case Symbol::B:
        for (std::size_t point = 0; point < symbol_b.size() / 2; ++point) {
            b_icon[point] = center + QPointF(symbol_b[point * 2] * icon_size,
                                             symbol_b[point * 2 + 1] * icon_size);
        }
        p.drawPolygon(b_icon.data(), static_cast<int>(b_icon.size()));
        break;
    case Symbol::X:
        for (std::size_t point = 0; point < symbol_x.size() / 2; ++point) {
            x_icon[point] = center + QPointF(symbol_x[point * 2] * icon_size,
                                             symbol_x[point * 2 + 1] * icon_size);
        }
        p.drawPolygon(x_icon.data(), static_cast<int>(x_icon.size()));
        break;
    case Symbol::Y:
        for (std::size_t point = 0; point < symbol_y.size() / 2; ++point) {
            y_icon[point] = center + QPointF(symbol_y[point * 2] * icon_size,
                                             (symbol_y[point * 2 + 1] - 1.0f) * icon_size);
        }
        p.drawPolygon(y_icon.data(), static_cast<int>(y_icon.size()));
        break;
    case Symbol::L:
        for (std::size_t point = 0; point < symbol_l.size() / 2; ++point) {
            l_icon[point] = center + QPointF(symbol_l[point * 2] * icon_size,
                                             (symbol_l[point * 2 + 1] - 1.0f) * icon_size);
        }
        p.drawPolygon(l_icon.data(), static_cast<int>(l_icon.size()));
        break;
    case Symbol::R:
        for (std::size_t point = 0; point < symbol_r.size() / 2; ++point) {
            r_icon[point] = center + QPointF(symbol_r[point * 2] * icon_size,
                                             (symbol_r[point * 2 + 1] - 1.0f) * icon_size);
        }
        p.drawPolygon(r_icon.data(), static_cast<int>(r_icon.size()));
        break;
    case Symbol::C:
        for (std::size_t point = 0; point < symbol_c.size() / 2; ++point) {
            c_icon[point] = center + QPointF(symbol_c[point * 2] * icon_size,
                                             (symbol_c[point * 2 + 1] - 1.0f) * icon_size);
        }
        p.drawPolygon(c_icon.data(), static_cast<int>(c_icon.size()));
        break;
    case Symbol::ZL:
        for (std::size_t point = 0; point < symbol_zl.size() / 2; ++point) {
            zl_icon[point] = center + QPointF(symbol_zl[point * 2] * icon_size,
                                              symbol_zl[point * 2 + 1] * icon_size);
        }
        p.drawPolygon(zl_icon.data(), static_cast<int>(zl_icon.size()));
        break;
    case Symbol::SL:
        for (std::size_t point = 0; point < symbol_sl.size() / 2; ++point) {
            sl_icon[point] = center + QPointF(symbol_sl[point * 2] * icon_size,
                                              symbol_sl[point * 2 + 1] * icon_size);
        }
        p.drawPolygon(sl_icon.data(), static_cast<int>(sl_icon.size()));
        break;
    case Symbol::ZR:
        for (std::size_t point = 0; point < symbol_zr.size() / 2; ++point) {
            zr_icon[point] = center + QPointF(symbol_zr[point * 2] * icon_size,
                                              symbol_zr[point * 2 + 1] * icon_size);
        }
        p.drawPolygon(zr_icon.data(), static_cast<int>(zr_icon.size()));
        break;
    case Symbol::SR:
        for (std::size_t point = 0; point < symbol_sr.size() / 2; ++point) {
            sr_icon[point] = center + QPointF(symbol_sr[point * 2] * icon_size,
                                              symbol_sr[point * 2 + 1] * icon_size);
        }
        p.drawPolygon(sr_icon.data(), static_cast<int>(sr_icon.size()));
        break;
    case Symbol::Charging:
        for (std::size_t point = 0; point < symbol_charging.size() / 2; ++point) {
            charging_icon[point] = center + QPointF(symbol_charging[point * 2] * icon_size,
                                                    symbol_charging[point * 2 + 1] * icon_size);
        }
        p.drawPolygon(charging_icon.data(), static_cast<int>(charging_icon.size()));
        break;
    }
}

void PlayerControlPreview::DrawArrow(QPainter& p, const QPointF center, const Direction direction,
                                     float size) {

    std::array<QPointF, up_arrow_symbol.size() / 2> arrow_symbol;

    for (std::size_t point = 0; point < up_arrow_symbol.size() / 2; ++point) {
        const float up_arrow_x = up_arrow_symbol[point * 2 + 0];
        const float up_arrow_y = up_arrow_symbol[point * 2 + 1];

        switch (direction) {
        case Direction::Up:
            arrow_symbol[point] = center + QPointF(up_arrow_x * size, up_arrow_y * size);
            break;
        case Direction::Left:
            arrow_symbol[point] = center + QPointF(up_arrow_y * size, up_arrow_x * size);
            break;
        case Direction::Right:
            arrow_symbol[point] = center + QPointF(-up_arrow_y * size, up_arrow_x * size);
            break;
        case Direction::Down:
            arrow_symbol[point] = center + QPointF(up_arrow_x * size, -up_arrow_y * size);
            break;
        case Direction::None:
            break;
        }
    }

    DrawPolygon(p, arrow_symbol);
}

// Draw motion functions
void PlayerControlPreview::Draw3dCube(QPainter& p, QPointF center, const Common::Vec3f& euler,
                                      float size) {
    std::array<Common::Vec3f, 8> cube{
        Common::Vec3f{-0.7f, -1, -0.5f},
        {-0.7f, 1, -0.5f},
        {0.7f, 1, -0.5f},
        {0.7f, -1, -0.5f},
        {-0.7f, -1, 0.5f},
        {-0.7f, 1, 0.5f},
        {0.7f, 1, 0.5f},
        {0.7f, -1, 0.5f},
    };

    for (Common::Vec3f& point : cube) {
        point.RotateFromOrigin(euler.x, euler.y, euler.z);
        point *= size;
    }

    const std::array<QPointF, 4> front_face{
        center + QPointF{cube[0].x, cube[0].y},
        center + QPointF{cube[1].x, cube[1].y},
        center + QPointF{cube[2].x, cube[2].y},
        center + QPointF{cube[3].x, cube[3].y},
    };
    const std::array<QPointF, 4> back_face{
        center + QPointF{cube[4].x, cube[4].y},
        center + QPointF{cube[5].x, cube[5].y},
        center + QPointF{cube[6].x, cube[6].y},
        center + QPointF{cube[7].x, cube[7].y},
    };

    DrawPolygon(p, front_face);
    DrawPolygon(p, back_face);
    p.drawLine(center + QPointF{cube[0].x, cube[0].y}, center + QPointF{cube[4].x, cube[4].y});
    p.drawLine(center + QPointF{cube[1].x, cube[1].y}, center + QPointF{cube[5].x, cube[5].y});
    p.drawLine(center + QPointF{cube[2].x, cube[2].y}, center + QPointF{cube[6].x, cube[6].y});
    p.drawLine(center + QPointF{cube[3].x, cube[3].y}, center + QPointF{cube[7].x, cube[7].y});
}

void PlayerControlPreview::DrawCircle(QPainter& p, const QPointF center, float size) {
    p.drawEllipse(center, size, size);
}

void PlayerControlPreview::DrawRectangle(QPainter& p, const QPointF center, float width,
                                         float height) {
    const QRectF rect = QRectF(center.x() - (width / 2), center.y() - (height / 2), width, height);
    p.drawRect(rect);
}
void PlayerControlPreview::DrawRoundRectangle(QPainter& p, const QPointF center, float width,
                                              float height, float round) {
    const QRectF rect = QRectF(center.x() - (width / 2), center.y() - (height / 2), width, height);
    p.drawRoundedRect(rect, round, round);
}

void PlayerControlPreview::DrawText(QPainter& p, const QPointF center, float text_size,
                                    const QString& text) {
    SetTextFont(p, text_size);
    const QFontMetrics fm(p.font());
    const QPointF offset = {fm.horizontalAdvance(text) / 2.0f, -text_size / 2.0f};
    p.drawText(center - offset, text);
}

void PlayerControlPreview::SetTextFont(QPainter& p, float text_size, const QString& font_family) {
    QFont font = p.font();
    font.setPointSizeF(text_size);
    font.setFamily(font_family);
    p.setFont(font);
}
