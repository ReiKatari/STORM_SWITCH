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

void PlayerControlPreview::DrawProFrontShellAndControls3D(QPainter& p, const Pro3DView& view) {
    using namespace Settings::NativeButton;
    using namespace Settings::NativeAnalog;
    constexpr float Z_FRONT = Pro3DView::Z_FRONT;
    constexpr float Z_GRIP_FRONT = Pro3DView::Z_GRIP_FRONT;
    auto Project = [&](float x, float y, float z = 0.0f) { return view.Project(x, y, z); };
    auto BuildBodyPolygon = [&](float z_plane, float xy_scale = 1.0f) {
        return view.BuildBodyPolygon(z_plane, xy_scale);
    };
    auto BuildHandlePolygon = [&](bool is_left, float z_plane, float xy_scale = 1.0f) {
        return view.BuildHandlePolygon(is_left, z_plane, xy_scale);
    };
    auto DrawErgonomicHandle = [&](bool is_left) {
        const float sgn = is_left ? -1.0f : 1.0f;
        const QColor main_col = is_left ? colors.left : colors.right;
        const QColor hi_col   = is_left ? colors.grip_left_highlight : colors.grip_right_highlight;
        const QColor sh_col   = is_left ? colors.grip_left_shadow : colors.grip_right_shadow;

        const QPolygonF handle_poly = BuildHandlePolygon(is_left, Z_GRIP_FRONT, 1.0f);

        const auto p_outer = Project(sgn * 192.0f, 10.0f, Z_GRIP_FRONT);
        const auto p_inner = Project(sgn * 100.0f, 10.0f, Z_GRIP_FRONT);
        QLinearGradient h_grad(p_outer.pt, p_inner.pt);
        h_grad.setColorAt(0.0,  hi_col.lighter(124));
        h_grad.setColorAt(0.14, hi_col);
        h_grad.setColorAt(0.38, main_col.lighter(110));
        h_grad.setColorAt(0.60, main_col);
        h_grad.setColorAt(0.82, main_col.darker(115));
        h_grad.setColorAt(1.0,  sh_col);

        p.setPen(QPen(QColor(16, 18, 24, 200), 1.3f));
        p.setBrush(h_grad);
        p.drawPolygon(handle_poly);

        {
            const auto sp = Project(sgn * 174.0f, -8.0f, Z_GRIP_FRONT + 0.3f);
            QRadialGradient sg(sp.pt, 54.0f * sp.scale);
            sg.setColorAt(0.0, QColor(255, 255, 255, 52));
            sg.setColorAt(0.5, QColor(255, 255, 255, 16));
            sg.setColorAt(1.0, QColor(255, 255, 255, 0));
            p.setPen(Qt::NoPen);
            p.setBrush(sg);
            p.drawEllipse(sp.pt, 10.0f * sp.scale, 54.0f * sp.scale);
        }

        p.setPen(Qt::NoPen);
        const int start_x = is_left ? -182 : 130;
        const int end_x   = is_left ? -130 : 182;
        for (int dy = -20; dy <= 95; dy += 11) {
            for (int dx = start_x; dx <= end_x; dx += 11) {
                const int offset = ((dy / 11) % 2 == 0) ? 5 : 0;
                const auto dot = Project(static_cast<float>(dx + offset), static_cast<float>(dy), Z_GRIP_FRONT + 0.2f);
                const float ds = 1.9f * dot.scale;
                QPolygonF diamond;
                diamond << QPointF(dot.pt.x(), dot.pt.y() - ds)
                        << QPointF(dot.pt.x() + ds * 0.68f, dot.pt.y())
                        << QPointF(dot.pt.x(), dot.pt.y() + ds)
                        << QPointF(dot.pt.x() - ds * 0.68f, dot.pt.y());
                p.setBrush(QColor(255, 255, 255, 22));
                p.drawPolygon(diamond);
            }
        }

        if (current_skin == ControllerSkin::ZeldaTotk) {
            if (!is_left) {
                QPolygonF gold_tip;
                gold_tip << Project(134.0f, 84.0f, Z_GRIP_FRONT + 0.25f).pt
                         << Project(181.0f, 79.0f, Z_GRIP_FRONT + 0.25f).pt
                         << Project(160.0f, 138.0f, Z_GRIP_FRONT + 0.25f).pt
                         << Project(134.0f, 120.0f, Z_GRIP_FRONT + 0.25f).pt;
                QLinearGradient gold_grad(Project(134.0f, 84.0f, Z_GRIP_FRONT + 0.25f).pt,
                                          Project(160.0f, 138.0f, Z_GRIP_FRONT + 0.25f).pt);
                gold_grad.setColorAt(0.0, QColor(255, 240, 145));
                gold_grad.setColorAt(0.4, QColor(235, 188, 48));
                gold_grad.setColorAt(1.0, QColor(150, 108, 18));
                p.setPen(QPen(QColor(165, 122, 22), 1.1f));
                p.setBrush(gold_grad);
                p.drawPolygon(gold_tip);

                p.setPen(QPen(QColor(228, 180, 48, 235), 2.3f * zoom, Qt::SolidLine, Qt::RoundCap));
                p.setBrush(Qt::NoBrush);
                p.drawLine(Project(124.0f, -12.0f, Z_GRIP_FRONT + 0.3f).pt, Project(150.0f, 16.0f, Z_GRIP_FRONT + 0.3f).pt);
                p.drawLine(Project(150.0f, 16.0f, Z_GRIP_FRONT + 0.3f).pt, Project(138.0f, 44.0f, Z_GRIP_FRONT + 0.3f).pt);
                p.drawLine(Project(138.0f, 44.0f, Z_GRIP_FRONT + 0.3f).pt, Project(160.0f, 72.0f, Z_GRIP_FRONT + 0.3f).pt);
            } else {
                p.setPen(QPen(QColor(52, 238, 184, 185), 1.8f * zoom, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(Project(-126.0f, -8.0f, Z_GRIP_FRONT + 0.3f).pt, Project(-152.0f, 22.0f, Z_GRIP_FRONT + 0.3f).pt);
                p.drawLine(Project(-152.0f, 22.0f, Z_GRIP_FRONT + 0.3f).pt, Project(-140.0f, 56.0f, Z_GRIP_FRONT + 0.3f).pt);
            }
        } else if (current_skin == ControllerSkin::Xenoblade2) {
            p.setPen(QPen(QColor(255, 218, 68, 210), 1.8f * zoom));
            p.drawLine(Project(sgn * 124.0f, -14.0f, Z_GRIP_FRONT + 0.3f).pt, Project(sgn * 162.0f, 24.0f, Z_GRIP_FRONT + 0.3f).pt);
            p.drawLine(Project(sgn * 162.0f, 24.0f, Z_GRIP_FRONT + 0.3f).pt, Project(sgn * 145.0f, 78.0f, Z_GRIP_FRONT + 0.3f).pt);
        } else if (current_skin == ControllerSkin::CyberStorm) {
            const QColor neon_c = is_left ? QColor(0, 248, 255, 220) : QColor(255, 28, 118, 220);
            p.setPen(QPen(neon_c, 2.2f * zoom));
            p.drawLine(Project(sgn * 116.0f, -24.0f, Z_GRIP_FRONT + 0.3f).pt, Project(sgn * 142.0f, 28.0f, Z_GRIP_FRONT + 0.3f).pt);
            p.drawLine(Project(sgn * 142.0f, 28.0f, Z_GRIP_FRONT + 0.3f).pt, Project(sgn * 134.0f, 88.0f, Z_GRIP_FRONT + 0.3f).pt);
        } else if (current_skin == ControllerSkin::MonsterHunterRise) {
            p.setPen(QPen(QColor(238, 192, 72, 200), 2.2f * zoom, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(Project(sgn * 128.0f, 0.0f, Z_GRIP_FRONT + 0.3f).pt, Project(sgn * 164.0f, 45.0f, Z_GRIP_FRONT + 0.3f).pt);
            p.drawLine(Project(sgn * 136.0f, 28.0f, Z_GRIP_FRONT + 0.3f).pt, Project(sgn * 168.0f, 75.0f, Z_GRIP_FRONT + 0.3f).pt);
        }
    };

    DrawErgonomicHandle(true);
    DrawErgonomicHandle(false);

    auto DrawHandleSeam = [&](bool is_left) {
        const float sgn = is_left ? -1.0f : 1.0f;
        const QColor seam_glow = (current_skin == ControllerSkin::CyberStorm)
                                     ? (is_left ? QColor(0, 248, 255, 190) : QColor(255, 28, 118, 190))
                                     : QColor(255, 255, 255, 38);
        p.setPen(QPen(QColor(8, 10, 14, 220), 1.8f));
        p.drawLine(Project(sgn * 98.0f, -35.0f, Z_FRONT + 0.5f).pt, Project(sgn * 98.0f, 55.0f, Z_FRONT + 0.5f).pt);
        p.setPen(QPen(seam_glow, 1.1f));
        p.drawLine(Project(sgn * 99.5f, -34.0f, Z_FRONT + 0.6f).pt, Project(sgn * 99.5f, 54.0f, Z_FRONT + 0.6f).pt);
    };
    DrawHandleSeam(true);
    DrawHandleSeam(false);

    {
        const QPolygonF front_body = BuildBodyPolygon(Z_FRONT, 1.0f);

        const auto p_top = Project(0.0f, -95.0f, Z_FRONT);
        const auto p_bot = Project(0.0f,  60.0f, Z_FRONT);
        QLinearGradient body_grad(p_top.pt, p_bot.pt);
        body_grad.setColorAt(0.0,  colors.primary.lighter(135));
        body_grad.setColorAt(0.10, colors.primary.lighter(120));
        body_grad.setColorAt(0.28, colors.primary.lighter(108));
        body_grad.setColorAt(0.50, colors.primary);
        body_grad.setColorAt(0.75, colors.primary.darker(110));
        body_grad.setColorAt(1.0,  colors.primary.darker(128));

        p.setPen(QPen(colors.body_rim, 1.4f));
        p.setBrush(body_grad);
        p.drawPolygon(front_body);

        {
            const auto sp = Project(-14.0f, -64.0f, Z_FRONT + 0.3f);
            QRadialGradient sg(sp.pt, 54.0f * sp.scale);
            sg.setColorAt(0.0, QColor(255, 255, 255, 48));
            sg.setColorAt(0.45, QColor(255, 255, 255, 16));
            sg.setColorAt(1.0, QColor(255, 255, 255, 0));
            p.setPen(Qt::NoPen);
            p.setBrush(sg);
            p.drawEllipse(sp.pt, 54.0f * sp.scale, 23.0f * sp.scale);
        }

        auto DrawAntiFrictionRing = [&](float cx, float cy, bool is_left_well) {
            const auto ring_p = Project(cx, cy, Z_FRONT + 0.15f);
            QColor ring_col = QColor(255, 255, 255, 32);
            if (current_skin == ControllerSkin::Splatoon3) {
                ring_col = is_left_well ? QColor(222, 255, 28, 210) : QColor(146, 52, 255, 210);
            } else if (current_skin == ControllerSkin::CyberStorm) {
                ring_col = is_left_well ? QColor(0, 248, 255, 220) : QColor(255, 28, 118, 220);
            } else if (current_skin == ControllerSkin::ZeldaTotk || current_skin == ControllerSkin::MonsterHunterRise) {
                ring_col = QColor(238, 192, 52, 210);
            } else if (current_skin == ControllerSkin::Xenoblade2) {
                ring_col = QColor(0, 252, 196, 195);
            } else if (current_skin == ControllerSkin::PokemonScarletViolet) {
                ring_col = is_left_well ? QColor(255, 95, 110, 210) : QColor(138, 122, 255, 210);
            }
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(ring_col, 1.8f * ring_p.scale));
            p.drawEllipse(ring_p.pt, 30.8f * ring_p.scale, 30.8f * ring_p.scale);
            p.setPen(QPen(QColor(10, 12, 16, 95), 1.0f * ring_p.scale));
            p.drawEllipse(ring_p.pt, 32.2f * ring_p.scale, 32.2f * ring_p.scale);
        };
        DrawAntiFrictionRing(-78.0f, -38.0f, true);
        DrawAntiFrictionRing( 48.0f,  24.0f, false);

        if (current_skin == ControllerSkin::ClassicBlack) {
            QPolygonF pcb;
            pcb << Project(-68.0f, -64.0f, Z_FRONT + 0.1f).pt
                << Project( 68.0f, -64.0f, Z_FRONT + 0.1f).pt
                << Project( 64.0f,  48.0f, Z_FRONT + 0.1f).pt
                << Project(-64.0f,  48.0f, Z_FRONT + 0.1f).pt;
            p.setPen(QPen(QColor(22, 68, 52, 195), 1.2f));
            p.setBrush(QColor(12, 42, 32, 185));
            p.drawPolygon(pcb);

            QPolygonF ic_chip;
            ic_chip << Project(-14.0f, -24.0f, Z_FRONT + 0.14f).pt
                    << Project( 14.0f, -24.0f, Z_FRONT + 0.14f).pt
                    << Project( 14.0f,   2.0f, Z_FRONT + 0.14f).pt
                    << Project(-14.0f,   2.0f, Z_FRONT + 0.14f).pt;
            p.setPen(QPen(QColor(195, 165, 78, 175), 1.0f));
            p.setBrush(QColor(16, 18, 22, 220));
            p.drawPolygon(ic_chip);

            p.setPen(QPen(QColor(212, 178, 84, 165), 1.15f * zoom));
            p.drawLine(Project(-58.0f, -42.0f, Z_FRONT + 0.15f).pt, Project(-26.0f, -42.0f, Z_FRONT + 0.15f).pt);
            p.drawLine(Project(-26.0f, -42.0f, Z_FRONT + 0.15f).pt, Project(-14.0f, -20.0f, Z_FRONT + 0.15f).pt);
            p.drawLine(Project( 14.0f, -20.0f, Z_FRONT + 0.15f).pt, Project( 26.0f, -42.0f, Z_FRONT + 0.15f).pt);
            p.drawLine(Project( 26.0f, -42.0f, Z_FRONT + 0.15f).pt, Project( 58.0f, -42.0f, Z_FRONT + 0.15f).pt);
            p.drawLine(Project(-42.0f,   8.0f, Z_FRONT + 0.15f).pt, Project(-14.0f,  -6.0f, Z_FRONT + 0.15f).pt);
            p.drawLine(Project( 14.0f,  -6.0f, Z_FRONT + 0.15f).pt, Project( 42.0f,  -6.0f, Z_FRONT + 0.15f).pt);

            const auto ee_pos = Project(48.0f, -8.0f, Z_FRONT + 0.18f);
            p.setPen(QColor(225, 192, 92, 195));
            SetTextFont(p, 0.56f * ee_pos.scale);
            DrawText(p, ee_pos.pt, 0.56f * ee_pos.scale, QStringLiteral("thnx2 allgamefans!"));
        }
    }

    // -------------------------------------------------------------------------
    // LAYER 6: Authentic Limited Edition Factory Artwork (All 8 Skins in 3D)
    // -------------------------------------------------------------------------
    const float Z_ART = Z_FRONT + 0.25f;
    switch (current_skin) {
    case ControllerSkin::ZeldaTotk: {
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        const auto c_proj = Project(0.0f, -8.0f, Z_ART);
        {
            QRadialGradient eye_glow(c_proj.pt, 40.0f * c_proj.scale);
            eye_glow.setColorAt(0.0, QColor(56, 225, 176, 45));
            eye_glow.setColorAt(0.55, QColor(238, 192, 52, 40));
            eye_glow.setColorAt(0.85, QColor(238, 192, 52, 65));
            eye_glow.setColorAt(1.0, QColor(238, 192, 52, 0));
            p.setPen(Qt::NoPen);
            p.setBrush(eye_glow);
            p.drawEllipse(c_proj.pt, 40.0f * c_proj.scale, 40.0f * c_proj.scale);
        }
        // Concentric Zonai gold & luminous dragon rings
        p.setPen(QPen(QColor(238, 192, 52, 250), 3.0f * zoom, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c_proj.pt, 30.0f * c_proj.scale, 30.0f * c_proj.scale);
        p.setPen(QPen(QColor(238, 192, 52, 165), 1.3f * zoom, Qt::DashLine));
        p.drawEllipse(c_proj.pt, 24.5f * c_proj.scale, 24.5f * c_proj.scale);
        p.setPen(QPen(QColor(46, 238, 186, 235), 2.2f * zoom));
        p.drawEllipse(c_proj.pt, 18.5f * c_proj.scale, 18.5f * c_proj.scale);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(46, 238, 186, 235));
        p.drawEllipse(c_proj.pt, 4.8f * c_proj.scale, 4.8f * c_proj.scale);

        // Sacred Tear of the Kingdom Crest
        {
            const auto tear_bot = Project(0.0f, 7.0f, Z_ART + 0.04f);
            QPainterPath tear_path;
            tear_path.moveTo(Project(0.0f, -19.0f, Z_ART + 0.04f).pt);
            tear_path.cubicTo(Project(8.5f, -8.0f, Z_ART + 0.04f).pt,
                              Project(6.5f, 2.5f, Z_ART + 0.04f).pt,
                              tear_bot.pt);
            tear_path.cubicTo(Project(-6.5f, 2.5f, Z_ART + 0.04f).pt,
                              Project(-8.5f, -8.0f, Z_ART + 0.04f).pt,
                              Project(0.0f, -19.0f, Z_ART + 0.04f).pt);
            p.setPen(QPen(QColor(238, 192, 52, 230), 1.7f * zoom));
            p.setBrush(QColor(238, 192, 52, 65));
            p.drawPath(tear_path);
        }
        // Zonai Golden Circuit Spirals across chassis
        p.setPen(QPen(QColor(238, 192, 52, 210), 1.6f * zoom));
        p.setBrush(Qt::NoBrush);
        p.drawLine(Project(28.0f, -30.0f, Z_ART).pt, Project(52.0f, -20.0f, Z_ART).pt);
        p.drawLine(Project(52.0f, -20.0f, Z_ART).pt, Project(46.0f, -6.0f, Z_ART).pt);
        p.drawLine(Project(46.0f, -6.0f, Z_ART).pt, Project(66.0f, 8.0f, Z_ART).pt);
        p.drawLine(Project(-28.0f, -30.0f, Z_ART).pt, Project(-52.0f, -20.0f, Z_ART).pt);
        p.drawLine(Project(-52.0f, -20.0f, Z_ART).pt, Project(-46.0f, -6.0f, Z_ART).pt);
        p.drawLine(Project(-46.0f, -6.0f, Z_ART).pt, Project(-66.0f, 8.0f, Z_ART).pt);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(46, 238, 186, 220));
        for (auto& ep : {std::pair{52.0f, -20.0f}, std::pair{46.0f, -6.0f},
                         std::pair{-52.0f, -20.0f}, std::pair{-46.0f, -6.0f},
                         std::pair{66.0f, 8.0f}, std::pair{-66.0f, 8.0f}}) {
            const auto dp = Project(ep.first, ep.second, Z_ART + 0.05f);
            p.drawEllipse(dp.pt, 2.5f * dp.scale, 2.5f * dp.scale);
        }
        p.restore();
        break;
    }

    case ControllerSkin::CyberStorm: {
        // Official Splatoon 2 Edition subtle matte ink-splatter finish on smoked polycarbonate shell
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        auto DrawSplatter = [&](float sx, float sy, float sr, const QColor& col) {
            const auto sp = Project(sx, sy, Z_ART + 0.04f);
            QRadialGradient sg(sp.pt, sr * sp.scale);
            sg.setColorAt(0.0, QColor(col.red(), col.green(), col.blue(), 110));
            sg.setColorAt(0.7, QColor(col.red(), col.green(), col.blue(), 70));
            sg.setColorAt(1.0, QColor(col.red(), col.green(), col.blue(), 0));
            p.setBrush(sg);
            p.drawEllipse(sp.pt, sr * sp.scale, sr * sp.scale);
        };
        DrawSplatter(-54.0f, -18.0f, 15.0f, QColor(62, 214, 42));
        DrawSplatter(-36.0f, -34.0f, 8.5f,  QColor(62, 214, 42));
        DrawSplatter(-42.0f,  14.0f, 10.0f, QColor(62, 214, 42));
        DrawSplatter( 50.0f, -16.0f, 16.0f, QColor(238, 42, 108));
        DrawSplatter( 34.0f,  12.0f, 11.0f, QColor(238, 42, 108));
        DrawSplatter( 18.0f, -38.0f, 7.5f,  QColor(238, 42, 108));
        p.restore();
        break;
    }

    case ControllerSkin::SmashBrosUltimate: {
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        const auto p1 = Project(-16.0f, -80.0f, Z_ART);
        const auto p2 = Project(-5.0f,   55.0f, Z_ART);
        QLinearGradient cross_v_grad(p1.pt, p2.pt);
        cross_v_grad.setColorAt(0.0,  QColor(255, 255, 255, 250));
        cross_v_grad.setColorAt(0.18, QColor(232, 236, 245, 245));
        cross_v_grad.setColorAt(0.45, QColor(205, 212, 224, 240));
        cross_v_grad.setColorAt(0.75, QColor(168, 175, 188, 235));
        cross_v_grad.setColorAt(1.0,  QColor(240, 245, 255, 245));

        QPolygonF bar_v;
        bar_v << Project(-18.5f, -76.0f, Z_ART).pt
              << Project( -5.5f, -76.0f, Z_ART).pt
              << Project( -5.5f,  55.0f, Z_ART).pt
              << Project(-18.5f,  55.0f, Z_ART).pt;
        p.setPen(QPen(QColor(42, 46, 54, 210), 1.2f));
        p.setBrush(cross_v_grad);
        p.drawPolygon(bar_v);

        const auto p3 = Project(-112.0f, -28.0f, Z_ART);
        const auto p4 = Project( 112.0f, -16.0f, Z_ART);
        QLinearGradient cross_h_grad(p3.pt, p4.pt);
        cross_h_grad.setColorAt(0.0,  QColor(255, 255, 255, 250));
        cross_h_grad.setColorAt(0.25, QColor(230, 235, 245, 245));
        cross_h_grad.setColorAt(0.55, QColor(195, 202, 215, 238));
        cross_h_grad.setColorAt(0.85, QColor(162, 168, 182, 235));
        cross_h_grad.setColorAt(1.0,  QColor(238, 242, 252, 245));

        QPolygonF bar_h;
        bar_h << Project(-112.0f, -28.5f, Z_ART).pt
              << Project( 112.0f, -28.5f, Z_ART).pt
              << Project( 112.0f, -15.5f, Z_ART).pt
              << Project(-112.0f, -15.5f, Z_ART).pt;
        p.setPen(QPen(QColor(42, 46, 54, 210), 1.2f));
        p.setBrush(cross_h_grad);
        p.drawPolygon(bar_h);

        {
            const auto cross_c = Project(-12.0f, -22.0f, Z_ART + 0.06f);
            QRadialGradient flare(cross_c.pt, 18.0f * cross_c.scale);
            flare.setColorAt(0.0, QColor(255, 255, 255, 135));
            flare.setColorAt(0.45, QColor(255, 215, 90, 55));
            flare.setColorAt(1.0, QColor(255, 215, 90, 0));
            p.setPen(Qt::NoPen);
            p.setBrush(flare);
            p.drawEllipse(cross_c.pt, 18.0f * cross_c.scale, 18.0f * cross_c.scale);
        }
        p.restore();
        break;
    }

    case ControllerSkin::Xenoblade2: {
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        // Diagonal Pyra/Mythra Crimson & Emerald Trim Stripes
        p.setPen(QPen(QColor(225, 42, 78, 185), 2.0f * zoom));
        p.drawLine(Project(-68.0f, 18.0f, Z_ART).pt, Project(-26.0f, -12.0f, Z_ART).pt);
        p.drawLine(Project( 68.0f, 18.0f, Z_ART).pt, Project( 26.0f, -12.0f, Z_ART).pt);

        const auto crystal_center = Project(0.0f, -16.0f, Z_ART);
        {
            QRadialGradient crystal_glow(crystal_center.pt, 32.0f * crystal_center.scale);
            crystal_glow.setColorAt(0.0, QColor(0, 252, 196, 110));
            crystal_glow.setColorAt(0.5, QColor(0, 252, 196, 40));
            crystal_glow.setColorAt(1.0, QColor(0, 252, 196, 0));
            p.setPen(Qt::NoPen);
            p.setBrush(crystal_glow);
            p.drawEllipse(crystal_center.pt, 32.0f * crystal_center.scale, 32.0f * crystal_center.scale);
        }
        // Aegis Zohar Core Crystal
        QPolygonF crystal;
        crystal << Project(  0.0f, -34.0f, Z_ART + 0.04f).pt
                << Project( 14.5f, -16.0f, Z_ART + 0.04f).pt
                << Project(  0.0f,   2.0f, Z_ART + 0.04f).pt
                << Project(-14.5f, -16.0f, Z_ART + 0.04f).pt;
        QLinearGradient crystal_grad(Project(0.0f, -34.0f, Z_ART).pt, Project(0.0f, 2.0f, Z_ART).pt);
        crystal_grad.setColorAt(0.0, QColor(160, 255, 230));
        crystal_grad.setColorAt(0.4, colors.emblem.lighter(125));
        crystal_grad.setColorAt(0.7, colors.emblem);
        crystal_grad.setColorAt(1.0, colors.emblem.darker(130));
        p.setPen(QPen(QColor(255, 235, 145, 240), 1.6f));
        p.setBrush(crystal_grad);
        p.drawPolygon(crystal);

        p.setPen(QPen(QColor(255, 255, 255, 185), 1.1f));
        p.drawLine(Project(0.0f, -34.0f, Z_ART + 0.05f).pt, Project(0.0f, 2.0f, Z_ART + 0.05f).pt);
        p.drawLine(Project(-14.5f, -16.0f, Z_ART + 0.05f).pt, Project(14.5f, -16.0f, Z_ART + 0.05f).pt);

        p.setPen(QPen(colors.emblem_secondary, 2.2f * zoom));
        p.setBrush(QColor(colors.emblem_secondary.red(), colors.emblem_secondary.green(), colors.emblem_secondary.blue(), 105));
        QPolygonF wing_l;
        wing_l << Project(-18.0f, -14.0f, Z_ART).pt << Project(-42.0f, -26.0f, Z_ART).pt
               << Project(-34.0f,  -9.0f, Z_ART).pt << Project(-18.0f,  -4.0f, Z_ART).pt;
        QPolygonF wing_r;
        wing_r << Project( 18.0f, -14.0f, Z_ART).pt << Project( 42.0f, -26.0f, Z_ART).pt
               << Project( 34.0f,  -9.0f, Z_ART).pt << Project( 18.0f,  -4.0f, Z_ART).pt;
        p.drawPolygon(wing_l);
        p.drawPolygon(wing_r);
        p.restore();
        break;
    }

    case ControllerSkin::Splatoon3: {
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        // Acid Yellow Ink Splat Cluster
        {
            const auto sp1 = Project(-25.0f, -28.0f, Z_ART);
            QRadialGradient splat1(sp1.pt, 20.0f * sp1.scale);
            splat1.setColorAt(0.0, QColor(232, 255, 45, 248));
            splat1.setColorAt(0.65, QColor(212, 248, 22, 225));
            splat1.setColorAt(1.0, QColor(185, 225, 15, 140));
            p.setBrush(splat1);
            p.drawEllipse(sp1.pt, 19.0f * sp1.scale, 15.0f * sp1.scale);
            for (auto& drop : {std::tuple{-39.0f, -20.0f, 10.5f, 9.2f},
                               std::tuple{-17.0f, -39.0f, 7.5f, 6.5f},
                               std::tuple{-44.0f, -34.0f, 4.2f, 4.0f},
                               std::tuple{-10.0f, -18.0f, 5.0f, 4.5f}}) {
                const auto dp = Project(std::get<0>(drop), std::get<1>(drop), Z_ART);
                p.drawEllipse(dp.pt, std::get<2>(drop) * dp.scale, std::get<3>(drop) * dp.scale);
            }
            p.setBrush(QColor(255, 255, 255, 145));
            p.drawEllipse(Project(-27.0f, -30.0f, Z_ART + 0.04f).pt, 4.0f * sp1.scale, 2.8f * sp1.scale);
        }
        // Electric Violet Ink Splat Cluster
        {
            const auto sp2 = Project(22.0f, 10.0f, Z_ART);
            QRadialGradient splat2(sp2.pt, 18.0f * sp2.scale);
            splat2.setColorAt(0.0, QColor(158, 65, 255, 248));
            splat2.setColorAt(0.65, QColor(135, 42, 245, 225));
            splat2.setColorAt(1.0, QColor(108, 28, 218, 140));
            p.setBrush(splat2);
            p.drawEllipse(sp2.pt, 17.0f * sp2.scale, 14.0f * sp2.scale);
            for (auto& drop : {std::tuple{36.0f, 18.0f, 9.5f, 8.2f},
                               std::tuple{31.0f, -1.0f, 6.5f, 5.8f},
                               std::tuple{8.0f, 22.0f, 4.8f, 4.2f}}) {
                const auto dp = Project(std::get<0>(drop), std::get<1>(drop), Z_ART);
                p.drawEllipse(dp.pt, std::get<2>(drop) * dp.scale, std::get<3>(drop) * dp.scale);
            }
            p.setBrush(QColor(255, 255, 255, 130));
            p.drawEllipse(Project(20.0f, 8.0f, Z_ART + 0.04f).pt, 3.4f * sp2.scale, 2.2f * sp2.scale);
        }
        p.restore();
        break;
    }

    case ControllerSkin::MonsterHunterRise: {
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        const auto mc = Project(0.0f, -22.0f, Z_ART);
        {
            QRadialGradient mh_glow(mc.pt, 34.0f * mc.scale);
            mh_glow.setColorAt(0.0, QColor(238, 192, 68, 75));
            mh_glow.setColorAt(0.65, QColor(238, 192, 68, 22));
            mh_glow.setColorAt(1.0, QColor(238, 192, 68, 0));
            p.setPen(Qt::NoPen);
            p.setBrush(mh_glow);
            p.drawEllipse(mc.pt, 34.0f * mc.scale, 34.0f * mc.scale);
        }
        // Kamura / Magnamalo Golden Crest & Dual Wyvern Blades
        p.setPen(QPen(colors.emblem, 2.2f * zoom));
        p.setBrush(QColor(colors.emblem.red(), colors.emblem.green(), colors.emblem.blue(), 115));
        QPolygonF blade1;
        blade1 << Project(0.0f, -44.0f, Z_ART).pt << Project(16.0f, -22.0f, Z_ART).pt << Project(0.0f, -6.0f, Z_ART).pt;
        QPolygonF blade2;
        blade2 << Project(0.0f, -44.0f, Z_ART).pt << Project(-16.0f, -22.0f, Z_ART).pt << Project(0.0f, -6.0f, Z_ART).pt;
        p.drawPolygon(blade1);
        p.drawPolygon(blade2);

        // Fierce Magnamalo Horn Tusks
        p.setPen(QPen(colors.emblem.lighter(115), 1.8f * zoom));
        p.setBrush(Qt::NoBrush);
        p.drawLine(Project(-16.0f, -22.0f, Z_ART).pt, Project(-38.0f, -34.0f, Z_ART).pt);
        p.drawLine(Project(-38.0f, -34.0f, Z_ART).pt, Project(-28.0f, -12.0f, Z_ART).pt);
        p.drawLine(Project( 16.0f, -22.0f, Z_ART).pt, Project( 38.0f, -34.0f, Z_ART).pt);
        p.drawLine(Project( 38.0f, -34.0f, Z_ART).pt, Project( 28.0f, -12.0f, Z_ART).pt);
        p.drawLine(Project(0.0f, -44.0f, Z_ART + 0.04f).pt, Project(0.0f, -6.0f, Z_ART + 0.04f).pt);
        p.restore();
        break;
    }

    case ControllerSkin::PokemonScarletViolet: {
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        // Naranja & Uva Academy Golden Crest Shield
        QPolygonF shield;
        shield << Project(  0.0f, -38.0f, Z_ART).pt << Project( 20.0f, -31.0f, Z_ART).pt
               << Project( 19.0f,  -7.0f, Z_ART).pt << Project(  0.0f,  14.0f, Z_ART).pt
               << Project(-19.0f,  -7.0f, Z_ART).pt << Project(-20.0f, -31.0f, Z_ART).pt;
        QLinearGradient shield_grad(Project(-20.0f, -31.0f, Z_ART).pt, Project(20.0f, -7.0f, Z_ART).pt);
        shield_grad.setColorAt(0.0, QColor(238, 42, 58, 165));
        shield_grad.setColorAt(0.48, QColor(245, 200, 72, 130));
        shield_grad.setColorAt(0.52, QColor(245, 200, 72, 130));
        shield_grad.setColorAt(1.0, QColor(112, 48, 228, 165));
        p.setPen(QPen(colors.emblem, 2.2f * zoom));
        p.setBrush(shield_grad);
        p.drawPolygon(shield);
        p.setPen(QPen(colors.emblem, 1.4f * zoom));
        p.drawLine(Project(0.0f, -38.0f, Z_ART + 0.03f).pt, Project(0.0f, 14.0f, Z_ART + 0.03f).pt);

        // Terastal Pokeball Crown Jewels
        p.setPen(QPen(QColor(255, 235, 160, 200), 0.9f));
        p.setBrush(QColor(245, 52, 68, 230));
        p.drawEllipse(Project(-8.5f, -18.0f, Z_ART + 0.05f).pt, 4.8f * zoom, 4.8f * zoom);
        p.setBrush(QColor(118, 58, 242, 230));
        p.drawEllipse(Project(8.5f, -18.0f, Z_ART + 0.05f).pt, 4.8f * zoom, 4.8f * zoom);
        p.restore();
        break;
    }

    default:
        break;
    }

    // -------------------------------------------------------------------------
    // LAYER 7: Recessed Stick Sockets & Wells at Z_FRONT
    // -------------------------------------------------------------------------
    auto DrawStickSocket = [&](float well_x, float well_y) {
        constexpr int well_pts = 28;
        QPolygonF well_outer_poly;
        QPolygonF well_inner_poly;
        for (int k = 0; k < well_pts; ++k) {
            const float ang = 2.0f * PI_CONST * k / well_pts;
            const float cos_a = std::cos(ang);
            const float sin_a = std::sin(ang);
            well_outer_poly << Project(well_x + 30.0f * cos_a, well_y + 30.0f * sin_a, Z_FRONT + 0.2f).pt;
            well_inner_poly << Project(well_x + 24.0f * cos_a, well_y + 24.0f * sin_a, Z_FRONT - 4.0f).pt;
        }

        p.setPen(QPen(QColor(14, 16, 22), 1.2f));
        p.setBrush(QColor(18, 20, 26));
        p.drawPolygon(well_outer_poly);

        const auto sock_proj = Project(well_x, well_y, Z_FRONT - 4.0f);
        QRadialGradient socket_grad(sock_proj.pt, 28.0f * sock_proj.scale);
        socket_grad.setColorAt(0.0, QColor(5, 6, 9));
        socket_grad.setColorAt(0.45, QColor(10, 12, 16));
        socket_grad.setColorAt(0.75, QColor(18, 20, 26));
        socket_grad.setColorAt(1.0, QColor(40, 44, 54));
        p.setPen(Qt::NoPen);
        p.setBrush(socket_grad);
        p.drawPolygon(well_inner_poly);
    };

    DrawStickSocket(-78.0f, -38.0f);
    DrawStickSocket( 48.0f,  24.0f);

    // -------------------------------------------------------------------------
    // LAYER 8: 3D Volumetric Extruded D-Pad at (-48.0f, 24.0f)
    // -------------------------------------------------------------------------
    {
        const float cx = -48.0f;
        const float cy = 24.0f;
        const bool up    = button_values[DUp].value;
        const bool down  = button_values[DDown].value;
        const bool left  = button_values[DLeft].value;
        const bool right = button_values[DRight].value;

        constexpr float arm_len = 22.0f;
        constexpr float arm_w = 7.5f;

        const struct { float x; float y; } cross_pts[12] = {
            {-arm_w, -arm_len}, { arm_w, -arm_len}, { arm_w, -arm_w},
            { arm_len, -arm_w}, { arm_len,  arm_w}, { arm_w,  arm_w},
            { arm_w,  arm_len}, {-arm_w,  arm_len}, {-arm_w,  arm_w},
            {-arm_len, arm_w},  {-arm_len, -arm_w}, {-arm_w, -arm_w}
        };

        const float dpad_base_z = Z_FRONT + 0.3f;
        auto GetTopZ = [&](float x, float y) -> float {
            float z = Z_FRONT + 7.5f;
            if (up)    z += (y < -arm_w ? -3.8f : (y > arm_w ? +1.4f : -1.5f));
            if (down)  z += (y > arm_w ? -3.8f : (y < -arm_w ? +1.4f : -1.5f));
            if (left)  z += (x < -arm_w ? -3.8f : (x > arm_w ? +1.4f : -1.5f));
            if (right) z += (x > arm_w ? -3.8f : (x < -arm_w ? +1.4f : -1.5f));
            return z;
        };

        const QColor dpad_col = (current_skin == ControllerSkin::ZeldaTotk)
                                    ? QColor(225, 176, 42)
                                    : colors.button;

        std::array<QPointF, 12> base_proj;
        std::array<QPointF, 12> top_proj;
        for (int i = 0; i < 12; ++i) {
            base_proj[i] = Project(cx + cross_pts[i].x, cy + cross_pts[i].y, dpad_base_z).pt;
            top_proj[i]  = Project(cx + cross_pts[i].x, cy + cross_pts[i].y, GetTopZ(cross_pts[i].x, cross_pts[i].y)).pt;
        }

        // Draw 3D Extruded Side Walls of the D-Pad Cross
        p.setPen(QPen(QColor(14, 16, 20), 0.7f));
        for (int i = 0; i < 12; ++i) {
            const int nxt = (i + 1) % 12;
            QPolygonF wall;
            wall << base_proj[i] << base_proj[nxt] << top_proj[nxt] << top_proj[i];
            p.setBrush((i % 2 == 0) ? dpad_col.darker(150) : dpad_col.darker(175));
            p.drawPolygon(wall);
        }

        QPolygonF top_poly;
        for (int i = 0; i < 12; ++i) {
            top_poly << top_proj[i];
        }

        const auto dpad_c = Project(cx, cy, GetTopZ(0.0f, 0.0f));
        QRadialGradient dpad_grad(dpad_c.pt, 26.0f * dpad_c.scale);
        dpad_grad.setColorAt(0.0, dpad_col.lighter(118));
        dpad_grad.setColorAt(0.45, dpad_col);
        dpad_grad.setColorAt(0.85, dpad_col.darker(112));
        dpad_grad.setColorAt(1.0, dpad_col.darker(125));

        p.setPen(QPen(QColor(18, 20, 26), 1.2f));
        p.setBrush(dpad_grad);
        p.drawPolygon(top_poly);

        const auto center_proj = Project(cx, cy, GetTopZ(0.0f, 0.0f) - 1.0f);
        QRadialGradient hub_grad(center_proj.pt, 6.0f * center_proj.scale);
        hub_grad.setColorAt(0.0, dpad_col.darker(115));
        hub_grad.setColorAt(0.6, dpad_col.darker(132));
        hub_grad.setColorAt(1.0, dpad_col.darker(148));
        p.setPen(QPen(QColor(15, 17, 22), 0.8f));
        p.setBrush(hub_grad);
        p.drawEllipse(center_proj.pt, 5.5f * center_proj.scale, 5.5f * center_proj.scale);

        auto DrawDpadArm = [&](Direction dir, bool is_pressed, float ax, float ay) {
            const float top_z = GetTopZ(ax, ay);
            const auto arm_proj = Project(cx + ax, cy + ay, top_z + 0.15f);
            if (is_pressed) {
                const float gr = 14.0f * arm_proj.scale;
                QRadialGradient dglow(arm_proj.pt, gr);
                dglow.setColorAt(0.0, QColor(colors.indicator.red(), colors.indicator.green(), colors.indicator.blue(), 210));
                dglow.setColorAt(0.6, QColor(colors.indicator.red(), colors.indicator.green(), colors.indicator.blue(), 85));
                dglow.setColorAt(1.0, QColor(colors.indicator.red(), colors.indicator.green(), colors.indicator.blue(), 0));
                p.setPen(Qt::NoPen);
                p.setBrush(dglow);
                p.drawEllipse(arm_proj.pt, gr, gr);
            }
            const QColor arr_col = is_pressed ? QColor(255, 255, 255)
                                 : ((current_skin == ControllerSkin::ZeldaTotk) ? QColor(46, 238, 186) : colors.font2);
            p.setPen(arr_col);
            p.setBrush(arr_col);
            DrawArrow(p, arm_proj.pt, dir, 0.88f * arm_proj.scale);
        };
        DrawDpadArm(Direction::Up, up, 0.0f, -15.0f);
        DrawDpadArm(Direction::Down, down, 0.0f, 15.0f);
        DrawDpadArm(Direction::Left, left, -15.0f, 0.0f);
        DrawDpadArm(Direction::Right, right, 15.0f, 0.0f);
    }

    // -------------------------------------------------------------------------
    // LAYER 9: 3D Volumetric Cylindrical Face Buttons (ABXY)
    // -------------------------------------------------------------------------
    auto DrawPhotorealisticButton = [&](int btn_id, float bx, float by, Symbol sym) {
        const bool pressed = button_values[btn_id].value;
        const float base_z = Z_FRONT + 0.25f;
        const float top_z  = Z_FRONT + (pressed ? 3.8f : 9.8f);
        constexpr float r = 10.2f;

        // 1. Button Bezel Socket on Front Shell
        {
            const auto sock = Project(bx, by, base_z);
            p.setPen(QPen(QColor(10, 12, 16), 1.0f));
            p.setBrush(QColor(14, 16, 22));
            p.drawEllipse(sock.pt, (r + 1.8f) * sock.scale, (r + 1.8f) * sock.scale);
        }

        // 2. 3D Cylindrical Side Skirt Wall (from base_z to top_z)
        {
            constexpr int cyl_seg = 18;
            for (int k = 0; k < cyl_seg; ++k) {
                const float a0 = (2.0f * PI_CONST * k) / cyl_seg;
                const float a1 = (2.0f * PI_CONST * (k + 1)) / cyl_seg;
                const auto b0 = Project(bx + r * std::cos(a0), by + r * std::sin(a0), base_z).pt;
                const auto b1 = Project(bx + r * std::cos(a1), by + r * std::sin(a1), base_z).pt;
                const auto t1 = Project(bx + r * std::cos(a1), by + r * std::sin(a1), top_z).pt;
                const auto t0 = Project(bx + r * std::cos(a0), by + r * std::sin(a0), top_z).pt;
                QPolygonF seg_poly;
                seg_poly << b0 << b1 << t1 << t0;
                const float light = 0.5f + 0.5f * std::cos(a0 + 0.7f);
                const QColor wall_c = pressed
                    ? colors.indicator.darker(static_cast<int>(145 - light * 30))
                    : colors.button.darker(static_cast<int>(170 - light * 40));
                p.setPen(Qt::NoPen);
                p.setBrush(wall_c);
                p.drawPolygon(seg_poly);
            }
        }

        // 3. Acrylic Dome Cap at top_z + Radiant Press Glow Halo
        const auto b_center = Project(bx, by, top_z);
        if (pressed) {
            const float halo_r = (r + 11.0f) * b_center.scale;
            QRadialGradient halo(b_center.pt, halo_r);
            halo.setColorAt(0.0, QColor(colors.indicator.red(), colors.indicator.green(), colors.indicator.blue(), 195));
            halo.setColorAt(0.55, QColor(colors.indicator.red(), colors.indicator.green(), colors.indicator.blue(), 95));
            halo.setColorAt(1.0, QColor(colors.indicator.red(), colors.indicator.green(), colors.indicator.blue(), 0));
            p.setPen(Qt::NoPen);
            p.setBrush(halo);
            p.drawEllipse(b_center.pt, halo_r, halo_r);
        }
        const QColor rim_pen = pressed ? QColor(255, 255, 255, 240) : QColor(42, 46, 56, 210);
        p.setPen(QPen(rim_pen, pressed ? 1.8f : 1.15f));
        if (pressed) {
            QRadialGradient glow_grad(b_center.pt, r * b_center.scale);
            glow_grad.setColorAt(0.0, colors.indicator.lighter(145));
            glow_grad.setColorAt(0.35, colors.indicator.lighter(115));
            glow_grad.setColorAt(0.75, colors.indicator);
            glow_grad.setColorAt(1.0, colors.indicator.darker(120));
            p.setBrush(glow_grad);
        } else {
            QRadialGradient btn_grad(b_center.pt - QPointF(r * 0.35f * b_center.scale, r * 0.35f * b_center.scale),
                                     r * 1.4f * b_center.scale);
            btn_grad.setColorAt(0.0, colors.button.lighter(165));
            btn_grad.setColorAt(0.25, colors.button.lighter(130));
            btn_grad.setColorAt(0.55, colors.button);
            btn_grad.setColorAt(0.85, colors.button.darker(125));
            btn_grad.setColorAt(1.0, colors.button.darker(148));
            p.setBrush(btn_grad);
        }
        p.drawEllipse(b_center.pt, r * b_center.scale, r * b_center.scale);

        if (!pressed) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 255, 255, 65));
            const auto spec = Project(bx - 2.8f, by - 3.8f, top_z + 0.15f);
            p.drawEllipse(spec.pt, 5.2f * spec.scale, 3.0f * spec.scale);
        }

        p.setPen(colors.transparent);
        p.setBrush(pressed ? colors.font : colors.font2);
        DrawSymbol(p, b_center.pt, sym, 1.18f * b_center.scale);
    };

    DrawPhotorealisticButton(A, 98.0f, -38.0f, Symbol::A);
    DrawPhotorealisticButton(B, 78.0f, -18.0f, Symbol::B);
    DrawPhotorealisticButton(X, 78.0f, -58.0f, Symbol::X);
    DrawPhotorealisticButton(Y, 58.0f, -38.0f, Symbol::Y);

    // -------------------------------------------------------------------------
    // LAYER 10: 3D Volumetric Analog Thumbsticks (Ball-Joint + Steel Stem + Cap)
    // -------------------------------------------------------------------------
    auto DrawPhotorealisticStick = [&](bool is_left) {
        const auto stick_id = is_left ? Settings::NativeAnalog::LStick : Settings::NativeAnalog::RStick;
        const auto button_id = is_left ? Settings::NativeButton::LStick : Settings::NativeButton::RStick;

        const float sx = std::clamp(stick_values[stick_id].x.value, -1.0f, 1.0f);
        const float sy = std::clamp(stick_values[stick_id].y.value, -1.0f, 1.0f);
        const bool is_click_pressed = button_values[button_id].value;

        const float well_x = is_left ? -78.0f : 48.0f;
        const float well_y = is_left ? -38.0f : 24.0f;

        const float pad_x = well_x + sx * 13.5f;
        const float pad_y = well_y + sy * 13.5f;

        float pad_z = (Z_FRONT + 22.0f) - (sx * sx + sy * sy) * 2.8f;
        if (is_click_pressed) {
            pad_z -= 4.8f;
        }

        // 1. Spherical Pivot Ball-Joint Dome inside socket
        {
            const auto dome_p = Project(well_x + sx * 3.0f, well_y + sy * 3.0f, Z_FRONT - 1.5f);
            QRadialGradient dome_g(dome_p.pt - QPointF(3.0f * dome_p.scale, 3.0f * dome_p.scale), 16.0f * dome_p.scale);
            dome_g.setColorAt(0.0, colors.button.lighter(130));
            dome_g.setColorAt(0.5, colors.button);
            dome_g.setColorAt(1.0, QColor(12, 14, 18));
            p.setPen(QPen(QColor(10, 12, 16), 0.9f));
            p.setBrush(dome_g);
            p.drawEllipse(dome_p.pt, 15.0f * dome_p.scale, 15.0f * dome_p.scale);
        }

        // 2. Machined Anodized Steel Stem Shaft
        {
            const auto p_base = Project(well_x + sx * 2.5f, well_y + sy * 2.5f, Z_FRONT - 0.5f);
            const auto p_top  = Project(pad_x, pad_y, pad_z - 3.5f);

            const QPointF dir = p_top.pt - p_base.pt;
            const float len = std::max(0.001f, std::sqrt(float(dir.x() * dir.x() + dir.y() * dir.y())));
            const QPointF norm(-dir.y() / len, dir.x() / len);

            const float shaft_r = 5.2f * p_base.scale;
            const QPointF w = norm * shaft_r;

            QPolygonF shaft_poly;
            shaft_poly << (p_base.pt - w)
                       << (p_base.pt + w)
                       << (p_top.pt + w * 0.90f)
                       << (p_top.pt - w * 0.90f);

            QLinearGradient shaft_grad(p_base.pt - w, p_base.pt + w);
            shaft_grad.setColorAt(0.0, QColor(45, 50, 58));
            shaft_grad.setColorAt(0.25, QColor(110, 118, 132));
            shaft_grad.setColorAt(0.45, QColor(215, 222, 236));
            shaft_grad.setColorAt(0.55, QColor(235, 240, 250));
            shaft_grad.setColorAt(0.75, QColor(135, 142, 156));
            shaft_grad.setColorAt(1.0, QColor(36, 40, 48));

            p.setPen(QPen(QColor(22, 25, 30), 0.8f));
            p.setBrush(shaft_grad);
            p.drawPolygon(shaft_poly);
        }

        // 3. 3D Extruded Rubber Thumb-Pad Skirt & Concave Cap
        {
            constexpr float r_rim = 22.0f;
            constexpr float r_bowl = 15.5f;
            const float skirt_z = pad_z - 4.0f;

            // Cylindrical 3D skirt under thumb cap (visible when tilted/rotated)
            constexpr int cap_seg = 20;
            for (int k = 0; k < cap_seg; ++k) {
                const float a0 = (2.0f * PI_CONST * k) / cap_seg;
                const float a1 = (2.0f * PI_CONST * (k + 1)) / cap_seg;
                const auto b0 = Project(pad_x + (r_rim - 1.2f) * std::cos(a0), pad_y + (r_rim - 1.2f) * std::sin(a0), skirt_z).pt;
                const auto b1 = Project(pad_x + (r_rim - 1.2f) * std::cos(a1), pad_y + (r_rim - 1.2f) * std::sin(a1), skirt_z).pt;
                const auto t1 = Project(pad_x + r_rim * std::cos(a1), pad_y + r_rim * std::sin(a1), pad_z).pt;
                const auto t0 = Project(pad_x + r_rim * std::cos(a0), pad_y + r_rim * std::sin(a0), pad_z).pt;
                QPolygonF seg;
                seg << b0 << b1 << t1 << t0;
                p.setPen(Qt::NoPen);
                p.setBrush((k % 2 == 0) ? colors.button.darker(155) : colors.button.darker(175));
                p.drawPolygon(seg);
            }

            const auto cap_center = Project(pad_x, pad_y, pad_z);

            p.setPen(QPen(is_click_pressed ? colors.indicator : QColor(20, 22, 28), 1.3f));
            if (is_click_pressed) {
                p.setBrush(colors.highlight);
            } else {
                QRadialGradient pad_grad(cap_center.pt - QPointF(r_rim * 0.3f * cap_center.scale, r_rim * 0.3f * cap_center.scale),
                                         r_rim * 1.4f * cap_center.scale);
                pad_grad.setColorAt(0.0, colors.button.lighter(155));
                pad_grad.setColorAt(0.30, colors.button.lighter(120));
                pad_grad.setColorAt(0.60, colors.button);
                pad_grad.setColorAt(0.85, colors.button.darker(122));
                pad_grad.setColorAt(1.0, colors.button.darker(148));
                p.setBrush(pad_grad);
            }
            p.drawEllipse(cap_center.pt, r_rim * cap_center.scale, r_rim * cap_center.scale);

            // 8 Tactile Grip Notches around Outer Rim
            p.setPen(Qt::NoPen);
            p.setBrush(is_click_pressed ? colors.font : QColor(15, 17, 22, 215));
            for (int n = 0; n < 8; ++n) {
                const float n_ang = n * (PI_CONST * 0.25f);
                const auto notch_proj = Project(pad_x + std::cos(n_ang) * (r_rim - 2.6f),
                                                pad_y + std::sin(n_ang) * (r_rim - 2.6f),
                                                pad_z + 0.2f);
                const float nr = (n % 2 == 0 ? 2.1f : 1.4f) * notch_proj.scale;
                p.drawEllipse(notch_proj.pt, nr, nr);
            }

            // Concave Dish
            const auto bowl_center = Project(pad_x, pad_y, pad_z - 1.6f);
            p.setPen(QPen(QColor(12, 14, 18), 0.9f));
            if (is_click_pressed) {
                p.setBrush(colors.highlight2);
            } else {
                QRadialGradient bowl_grad(bowl_center.pt, r_bowl * bowl_center.scale);
                bowl_grad.setColorAt(0.0, colors.button2.darker(135));
                bowl_grad.setColorAt(0.35, colors.button2.darker(118));
                bowl_grad.setColorAt(0.65, colors.button2);
                bowl_grad.setColorAt(0.90, colors.button2.lighter(110));
                bowl_grad.setColorAt(1.0, QColor(68, 74, 86));
                p.setBrush(bowl_grad);
            }
            p.drawEllipse(bowl_center.pt, r_bowl * bowl_center.scale, r_bowl * bowl_center.scale);

            if (!is_click_pressed) {
                const auto spec = Project(pad_x - 4.0f, pad_y - 6.0f, pad_z + 0.3f);
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(255, 255, 255, 46));
                p.drawEllipse(spec.pt, 8.2f * spec.scale, 4.5f * spec.scale);
            }
        }
    };

    DrawPhotorealisticStick(true);
    DrawPhotorealisticStick(false);

    // -------------------------------------------------------------------------
    // LAYER 11: 3D Auxiliary Buttons (-, +, Screenshot, Home) with LED Halo
    // -------------------------------------------------------------------------
    // Minus (-)
    {
        const bool pressed = button_values[Minus].value;
        const float z = Z_FRONT + (pressed ? 2.2f : 5.5f);
        const auto base_p = Project(-24.0f, -58.0f, Z_FRONT + 0.2f);
        p.setPen(Qt::NoPen);
        p.setBrush(colors.button.darker(160));
        p.drawEllipse(base_p.pt, 7.3f * base_p.scale, 7.3f * base_p.scale);

        const auto proj = Project(-24.0f, -58.0f, z);
        QRadialGradient aux_grad(proj.pt, 7.5f * proj.scale);
        aux_grad.setColorAt(0.0, (pressed ? colors.indicator.lighter(120) : colors.button.lighter(135)));
        aux_grad.setColorAt(0.6, (pressed ? colors.indicator : colors.button));
        aux_grad.setColorAt(1.0, (pressed ? colors.indicator.darker(120) : colors.button.darker(135)));
        p.setPen(QPen(pressed ? colors.font : QColor(18, 20, 24), 1.0f));
        p.setBrush(aux_grad);
        p.drawEllipse(proj.pt, 7.0f * proj.scale, 7.0f * proj.scale);

        p.setPen(colors.font2);
        p.setBrush(colors.font2);
        const auto sym_proj = Project(-24.0f, -58.0f, z + 0.15f);
        p.drawRect(QRectF(sym_proj.pt.x() - 3.5f * sym_proj.scale, sym_proj.pt.y() - 0.7f * sym_proj.scale,
                          7.0f * sym_proj.scale, 1.4f * sym_proj.scale));
    }

    // Plus (+)
    {
        const bool pressed = button_values[Plus].value;
        const float z = Z_FRONT + (pressed ? 2.2f : 5.5f);
        const auto base_p = Project(24.0f, -58.0f, Z_FRONT + 0.2f);
        p.setPen(Qt::NoPen);
        p.setBrush(colors.button.darker(160));
        p.drawEllipse(base_p.pt, 7.3f * base_p.scale, 7.3f * base_p.scale);

        const auto proj = Project(24.0f, -58.0f, z);
        QRadialGradient aux_grad(proj.pt, 7.5f * proj.scale);
        aux_grad.setColorAt(0.0, (pressed ? colors.indicator.lighter(120) : colors.button.lighter(135)));
        aux_grad.setColorAt(0.6, (pressed ? colors.indicator : colors.button));
        aux_grad.setColorAt(1.0, (pressed ? colors.indicator.darker(120) : colors.button.darker(135)));
        p.setPen(QPen(pressed ? colors.font : QColor(18, 20, 24), 1.0f));
        p.setBrush(aux_grad);
        p.drawEllipse(proj.pt, 7.0f * proj.scale, 7.0f * proj.scale);

        p.setPen(colors.font2);
        p.setBrush(colors.font2);
        const auto sym_proj = Project(24.0f, -58.0f, z + 0.15f);
        p.drawRect(QRectF(sym_proj.pt.x() - 3.5f * sym_proj.scale, sym_proj.pt.y() - 0.7f * sym_proj.scale,
                          7.0f * sym_proj.scale, 1.4f * sym_proj.scale));
        p.drawRect(QRectF(sym_proj.pt.x() - 0.7f * sym_proj.scale, sym_proj.pt.y() - 3.5f * sym_proj.scale,
                          1.4f * sym_proj.scale, 7.0f * sym_proj.scale));
    }

    // Screenshot
    {
        const bool pressed = button_values[Screenshot].value;
        const float z = Z_FRONT + (pressed ? 2.0f : 4.8f);
        const auto proj = Project(-16.0f, -28.0f, z);
        p.setPen(QPen(pressed ? colors.font : QColor(18, 20, 24), 1.0f));
        QRadialGradient scr_grad(proj.pt, 6.0f * proj.scale);
        scr_grad.setColorAt(0.0, (pressed ? colors.indicator.lighter(115) : colors.button.lighter(130)));
        scr_grad.setColorAt(0.7, (pressed ? colors.indicator : colors.button));
        scr_grad.setColorAt(1.0, (pressed ? colors.indicator.darker(115) : colors.button.darker(125)));
        p.setBrush(scr_grad);
        const float sz = 5.5f * proj.scale;
        p.drawRoundedRect(QRectF(proj.pt.x() - sz, proj.pt.y() - sz, sz * 2.0f, sz * 2.0f), 2.0f, 2.0f);

        p.setPen(colors.font2);
        p.setBrush(colors.font2);
        p.drawEllipse(proj.pt, 3.0f * proj.scale, 3.0f * proj.scale);
    }

    // Home with glowing LED halo
    {
        const bool pressed = button_values[Home].value;
        const float z = Z_FRONT + (pressed ? 2.0f : 4.8f);

        const auto halo_proj = Project(16.0f, -28.0f, Z_FRONT + 0.4f);
        QRadialGradient led_grad(halo_proj.pt, 14.5f * halo_proj.scale);
        led_grad.setColorAt(0.0, colors.home_led);
        led_grad.setColorAt(0.45, QColor(colors.home_led.red(), colors.home_led.green(), colors.home_led.blue(), 95));
        QColor led_fade = colors.home_led;
        led_fade.setAlpha(0);
        led_grad.setColorAt(1.0, led_fade);
        p.setPen(Qt::NoPen);
        p.setBrush(led_grad);
        p.drawEllipse(halo_proj.pt, 14.5f * halo_proj.scale, 14.5f * halo_proj.scale);

        const auto proj = Project(16.0f, -28.0f, z);
        QRadialGradient home_grad(proj.pt - QPointF(2.0f * proj.scale, 2.0f * proj.scale), 8.0f * proj.scale);
        home_grad.setColorAt(0.0, colors.button.lighter(140));
        home_grad.setColorAt(0.4, (pressed ? colors.indicator : colors.button));
        home_grad.setColorAt(1.0, (pressed ? colors.indicator.darker(120) : colors.button.darker(135)));
        p.setPen(QPen(colors.home_led, 1.5f));
        p.setBrush(home_grad);
        p.drawEllipse(proj.pt, 7.0f * proj.scale, 7.0f * proj.scale);

        p.setPen(colors.transparent);
        p.setBrush(colors.font2);
        DrawSymbol(p, proj.pt, Symbol::House, 3.2f * proj.scale);
    }

    // -------------------------------------------------------------------------
    // LAYER 12: Player Indicator LEDs (Lower Chin at Z_FRONT + 0.35f)
    // -------------------------------------------------------------------------
    {
        constexpr std::array<float, 4> led_x = {-15.0f, -5.0f, 5.0f, 15.0f};
        const bool on[4] = {bool(led_pattern.position1), bool(led_pattern.position2),
                            bool(led_pattern.position3), bool(led_pattern.position4)};

        for (int i = 0; i < 4; ++i) {
            const auto proj = Project(led_x[i], 52.0f, Z_FRONT + 0.35f);
            p.setPen(Qt::NoPen);
            p.setBrush(on[i] ? colors.indicator : QColor(30, 35, 42));
            p.drawRoundedRect(QRectF(proj.pt.x() - 2.3f * proj.scale, proj.pt.y() - 1.2f * proj.scale,
                                     4.6f * proj.scale, 2.4f * proj.scale), 0.8f, 0.8f);
            if (on[i]) {
                QRadialGradient glow(proj.pt, 6.0f * proj.scale);
                glow.setColorAt(0.0, colors.indicator);
                QColor fade = colors.indicator;
                fade.setAlpha(0);
                glow.setColorAt(1.0, fade);
                p.setBrush(glow);
                p.drawEllipse(proj.pt, 6.0f * proj.scale, 6.0f * proj.scale);
            }
        }
    }
}
