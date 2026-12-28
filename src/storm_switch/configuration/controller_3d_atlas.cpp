// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/configuration/controller_3d_atlas.h"

#include <algorithm>
#include <array>
#include <cmath>

#include <QFont>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>

namespace Storm3D {

namespace {

constexpr float kPi = 3.14159265358979323846f;

QColor ToQColor(const Vec3& lin, int alpha = 255) {
    auto enc = [](float v) -> int {
        const float c = std::clamp(v, 0.0f, 1.0f);
        return std::clamp(static_cast<int>(std::pow(c, 1.0f / 2.2f) * 255.0f + 0.5f), 0, 255);
    };
    return QColor(enc(lin.x), enc(lin.y), enc(lin.z), alpha);
}

QRect TileToRect(const AtlasTileUV& t, int pad = 0) {
    const int s = AtlasLayout::kSize;
    const int x0 = static_cast<int>(std::floor(t.u0 * s)) - pad;
    const int y0 = static_cast<int>(std::floor(t.v0 * s)) - pad;
    const int x1 = static_cast<int>(std::ceil(t.u1 * s)) + pad;
    const int y1 = static_cast<int>(std::ceil(t.v1 * s)) + pad;
    return QRect(x0, y0, x1 - x0, y1 - y0);
}

inline float HashNoise(int x, int y, u32 seed) {
    u32 n = static_cast<u32>(x * 374761393 + y * 668265263) ^ (seed * 1442695041u);
    n = (n ^ (n >> 13)) * 1274126177u;
    n = n ^ (n >> 16);
    return static_cast<float>(n & 0xFFFFu) / 65535.0f;
}

void DrawInkSplash(QPainter& p, QPointF center, float radius, int lobes, float rot_rad,
                   const QColor& col) {
    QPainterPath path;
    const int steps = lobes * 12;
    for (int i = 0; i <= steps; ++i) {
        const float a = rot_rad + (static_cast<float>(i) / static_cast<float>(steps)) * 2.0f * kPi;
        const float w1 = 0.68f + 0.32f * std::sin(a * lobes + 0.4f);
        const float w2 = 0.14f * std::cos(a * (lobes * 2 - 1) - 1.1f);
        const float r = radius * (w1 + w2);
        const QPointF pt(center.x() + std::cos(a) * r, center.y() + std::sin(a) * r);
        if (i == 0) {
            path.moveTo(pt);
        } else {
            path.lineTo(pt);
        }
    }
    path.closeSubpath();
    p.setPen(Qt::NoPen);
    p.setBrush(col);
    p.drawPath(path);
}

void PaintFrontEditionArtwork(QPainter& p, const QRect& rc, ControllerEdition ed,
                              const EditionPalette& pal) {
    const QColor shell_c = ToQColor(pal.shell);
    const QColor acc1 = ToQColor(pal.accent_primary);
    const QColor acc2 = ToQColor(pal.accent_secondary);

    p.save();
    p.setClipRect(rc);
    p.fillRect(rc, shell_c);

    // Subtle studio center highlight gradient on faceplate
    QRadialGradient face_grad(rc.center(), rc.width() * 0.52f);
    face_grad.setColorAt(0.0, shell_c.lighter(112));
    face_grad.setColorAt(1.0, shell_c.darker(108));
    p.fillRect(rc, face_grad);

    const float cx = rc.center().x();
    const float cy = rc.center().y();
    const float w = static_cast<float>(rc.width());
    const float h = static_cast<float>(rc.height());

    switch (ed) {
    case ControllerEdition::Splatoon2: {
        // Sleek smoked shell with crisp subtle vector ink droplets & splats
        DrawInkSplash(p, QPointF(cx - w * 0.25f, cy + h * 0.12f), w * 0.13f, 6, 0.3f,
                      QColor(acc1.red(), acc1.green(), acc1.blue(), 195));
        DrawInkSplash(p, QPointF(cx - w * 0.34f, cy - h * 0.18f), w * 0.06f, 5, 1.1f,
                      QColor(acc1.red(), acc1.green(), acc1.blue(), 175));
        DrawInkSplash(p, QPointF(cx + w * 0.26f, cy - h * 0.10f), w * 0.12f, 7, 0.8f,
                      QColor(acc2.red(), acc2.green(), acc2.blue(), 195));
        DrawInkSplash(p, QPointF(cx + w * 0.35f, cy + h * 0.19f), w * 0.055f, 5, 2.0f,
                      QColor(acc2.red(), acc2.green(), acc2.blue(), 175));
        p.setBrush(QColor(acc1.red(), acc1.green(), acc1.blue(), 150));
        p.drawEllipse(QPointF(cx - w * 0.14f, cy - h * 0.06f), 6, 6);
        p.setBrush(QColor(acc2.red(), acc2.green(), acc2.blue(), 150));
        p.drawEllipse(QPointF(cx + w * 0.13f, cy + h * 0.14f), 5, 5);
        break;
    }
    case ControllerEdition::Splatoon3: {
        // Electric blue/yellow gradient wash + crisp ink swooshes
        QLinearGradient sg(rc.topLeft(), rc.bottomRight());
        sg.setColorAt(0.0, QColor(acc1.red(), acc1.green(), acc1.blue(), 75));
        sg.setColorAt(0.5, QColor(0, 0, 0, 0));
        sg.setColorAt(1.0, QColor(acc2.red(), acc2.green(), acc2.blue(), 85));
        p.fillRect(rc, sg);
        DrawInkSplash(p, QPointF(cx - w * 0.22f, cy - h * 0.08f), w * 0.12f, 6, 0.5f,
                      QColor(acc1.red(), acc1.green(), acc1.blue(), 200));
        DrawInkSplash(p, QPointF(cx + w * 0.22f, cy + h * 0.08f), w * 0.12f, 6, 1.9f,
                      QColor(acc2.red(), acc2.green(), acc2.blue(), 205));
        // Crisp stylized Splatoon 3 tri-chevron mark
        p.setPen(QPen(acc2, 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawLine(QPointF(cx - 18, cy + 28), QPointF(cx, cy + 12));
        p.drawLine(QPointF(cx, cy + 12), QPointF(cx + 18, cy + 28));
        break;
    }
    case ControllerEdition::Xenoblade2: {
        // Pyra crimson/gold wing filigree + glowing emerald Aegis core crystal
        p.setPen(QPen(QColor(acc2.red(), acc2.green(), acc2.blue(), 215), 4.0,
                      Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        QPainterPath wing;
        wing.moveTo(cx - w * 0.32f, cy - h * 0.12f);
        wing.quadTo(cx - w * 0.16f, cy - h * 0.02f, cx, cy + h * 0.04f);
        wing.quadTo(cx + w * 0.16f, cy - h * 0.02f, cx + w * 0.32f, cy - h * 0.12f);
        p.drawPath(wing);
        p.setPen(QPen(QColor(acc2.red(), acc2.green(), acc2.blue(), 145), 2.2));
        p.drawLine(QPointF(cx - w * 0.24f, cy + h * 0.02f), QPointF(cx - w * 0.06f, cy + h * 0.10f));
        p.drawLine(QPointF(cx + w * 0.24f, cy + h * 0.02f), QPointF(cx + w * 0.06f, cy + h * 0.10f));

        // Emerald Aegis Core Crystal X-emblem
        QPainterPath crystal;
        crystal.moveTo(cx, cy - h * 0.09f);
        crystal.lineTo(cx + w * 0.055f, cy);
        crystal.lineTo(cx, cy + h * 0.11f);
        crystal.lineTo(cx - w * 0.055f, cy);
        crystal.closeSubpath();
        QLinearGradient cg(QPointF(cx, cy - h * 0.09f), QPointF(cx, cy + h * 0.11f));
        cg.setColorAt(0.0, QColor(90, 255, 215));
        cg.setColorAt(0.5, acc1);
        cg.setColorAt(1.0, QColor(12, 140, 105));
        p.setPen(QPen(acc2, 2.5));
        p.setBrush(cg);
        p.drawPath(crystal);
        break;
    }
    case ControllerEdition::SmashBrosUltimate: {
        // Sharp off-center Super Smash Bros. ball emblem
        const QPointF sc(cx - w * 0.07f, cy + h * 0.02f);
        const float r = w * 0.23f;
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(242, 245, 250, 235));
        p.drawEllipse(sc, r, r);
        // Cutaway cross bars in dark shell color
        p.setBrush(shell_c);
        p.drawRect(QRectF(sc.x() - r * 0.36f, sc.y() - r - 2.0f, w * 0.052f, r * 2.0f + 4.0f));
        p.drawRect(QRectF(sc.x() - r - 2.0f, sc.y() + r * 0.18f, r * 2.0f + 4.0f, h * 0.038f));
        break;
    }
    case ControllerEdition::ZeldaTotk: {
        // White/obsidian geometric split + crisp gold & mint Zonai concentric rings
        p.setBrush(QColor(236, 234, 228));
        p.setPen(Qt::NoPen);
        QPainterPath right_half;
        right_half.moveTo(cx + w * 0.02f, rc.top());
        right_half.lineTo(rc.right(), rc.top());
        right_half.lineTo(rc.right(), rc.bottom());
        right_half.lineTo(cx - w * 0.04f, rc.bottom());
        right_half.closeSubpath();
        p.drawPath(right_half);

        // Zonai concentric golden rings + emerald dragon swirl on left/center
        const QPointF zc(cx - w * 0.09f, cy + h * 0.02f);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(acc1, 3.0));
        p.drawEllipse(zc, w * 0.13f, w * 0.13f);
        p.setPen(QPen(acc2, 2.5));
        p.drawEllipse(zc, w * 0.09f, w * 0.09f);
        p.setPen(QPen(acc1, 2.0, Qt::DashLine));
        p.drawEllipse(zc, w * 0.165f, w * 0.165f);
        // Gold Triforce / wing crest accent
        p.setPen(QPen(acc1, 2.8));
        QPainterPath crest;
        crest.moveTo(cx + w * 0.12f, cy - h * 0.04f);
        crest.lineTo(cx + w * 0.18f, cy + h * 0.07f);
        crest.lineTo(cx + w * 0.06f, cy + h * 0.07f);
        crest.closeSubpath();
        p.drawPath(crest);
        break;
    }
    case ControllerEdition::ZeldaSkywardSword: {
        // Royal blue + golden Hylian Wingcrest
        p.setPen(QPen(acc1, 3.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        QPainterPath crest;
        crest.moveTo(cx, cy - h * 0.06f);
        crest.lineTo(cx + w * 0.04f, cy + h * 0.05f);
        crest.lineTo(cx - w * 0.04f, cy + h * 0.05f);
        crest.closeSubpath();
        p.drawPath(crest);
        p.drawArc(QRectF(cx - w * 0.22f, cy - h * 0.08f, w * 0.18f, h * 0.12f), 20 * 16, 140 * 16);
        p.drawArc(QRectF(cx + w * 0.04f, cy - h * 0.08f, w * 0.18f, h * 0.12f), 20 * 16, 140 * 16);
        break;
    }
    case ControllerEdition::MonsterHunterRise:
    case ControllerEdition::MonsterHunterSunbreak: {
        // Sharp Magnamalo / Malzeno gold & crimson crest filigree
        p.setPen(QPen(acc1, 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        for (int i = -1; i <= 1; ++i) {
            const float dy = static_cast<float>(i) * 14.0f;
            QPainterPath emblem;
            emblem.moveTo(cx - w * 0.24f, cy + dy + 10.0f);
            emblem.quadTo(cx - w * 0.10f, cy + dy - 16.0f, cx, cy + dy + 4.0f);
            emblem.quadTo(cx + w * 0.10f, cy + dy - 16.0f, cx + w * 0.24f, cy + dy + 10.0f);
            p.drawPath(emblem);
        }
        p.setPen(QPen(acc2, 2.5));
        p.drawEllipse(QPointF(cx, cy), w * 0.07f, w * 0.07f);
        break;
    }
    case ControllerEdition::PokemonScarletViolet: {
        // Clean diagonal crimson/violet split + Pokeball emblem
        QLinearGradient pg(rc.topLeft(), rc.bottomRight());
        pg.setColorAt(0.0, QColor(acc1.red(), acc1.green(), acc1.blue(), 110));
        pg.setColorAt(0.49, QColor(232, 230, 224, 240));
        pg.setColorAt(0.51, QColor(232, 230, 224, 240));
        pg.setColorAt(1.0, QColor(acc2.red(), acc2.green(), acc2.blue(), 110));
        p.fillRect(rc, pg);
        p.setPen(QPen(QColor(40, 42, 48), 3.0));
        p.setBrush(QColor(250, 250, 252));
        p.drawEllipse(QPointF(cx, cy + h * 0.04f), w * 0.075f, w * 0.075f);
        p.drawLine(QPointF(cx - w * 0.075f, cy + h * 0.04f),
                   QPointF(cx + w * 0.075f, cy + h * 0.04f));
        break;
    }
    case ControllerEdition::AnimalCrossing: {
        // Pastel cream with soft teal wave trim
        p.setPen(QPen(QColor(118, 212, 198, 175), 4.0, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        for (int row = 0; row < 3; ++row) {
            QPainterPath wave;
            const float y0 = cy + h * (0.08f + row * 0.06f);
            wave.moveTo(rc.left() + 18, y0);
            for (int k = 0; k < 5; ++k) {
                const float x0 = rc.left() + 18 + k * (w * 0.18f);
                wave.quadTo(x0 + w * 0.045f, y0 - 10, x0 + w * 0.09f, y0);
                wave.quadTo(x0 + w * 0.135f, y0 + 10, x0 + w * 0.18f, y0);
            }
            p.drawPath(wave);
        }
        break;
    }
    default:
        break;
    }
    p.restore();
}

void PaintButtonLegendGrid(QPainter& albedo, QPainter& material, const EditionPalette& pal,
                           bool is_gc) {
    struct CellSpec {
        const char* label;
        Vec3 color;
        float roughness;
        float clearcoat;
        int font_px;
        bool is_home;
        bool is_capture;
        bool is_dpad;
    };
    const std::array<CellSpec, 16> cells = {{
        {"A", pal.btn_a, 0.07f, 1.0f, 52, false, false, false},
        {"B", pal.btn_b, 0.07f, 1.0f, 52, false, false, false},
        {"X", pal.btn_x, 0.07f, 1.0f, 52, false, false, false},
        {"Y", pal.btn_y, 0.07f, 1.0f, 52, false, false, false},
        {"+", pal.btn_dark, 0.24f, 0.35f, 58, false, false, false},
        {"-", pal.btn_dark, 0.24f, 0.35f, 58, false, false, false},
        {"L", pal.trigger, 0.28f, 0.25f, 44, false, false, false},
        {is_gc ? "Z" : "R", is_gc ? pal.btn_z : pal.trigger, 0.28f, 0.25f, 44, false, false, false},
        {is_gc ? "L" : "ZL", pal.trigger, 0.26f, 0.30f, 40, false, false, false},
        {is_gc ? "R" : "ZR", pal.trigger, 0.26f, 0.30f, 40, false, false, false},
        {"C", pal.btn_dark, 0.22f, 0.45f, 48, false, false, false},
        {"GL", pal.btn_dark, 0.30f, 0.15f, 38, false, false, false},
        {"GR", pal.btn_dark, 0.30f, 0.15f, 38, false, false, false},
        {"", pal.btn_dark, 0.20f, 0.55f, 40, true, false, false},
        {"", pal.btn_dark, 0.20f, 0.55f, 40, false, true, false},
        {"", pal.dpad, 0.34f, 0.20f, 36, false, false, true},
    }};

    albedo.save();
    albedo.setRenderHint(QPainter::Antialiasing);
    albedo.setRenderHint(QPainter::TextAntialiasing);
    material.save();

    for (int idx = 0; idx < 16; ++idx) {
        const auto& sp = cells[idx];
        const int col = idx & 3;
        const int row = (idx >> 2) & 3;
        const QRect full_cell(col * 128, 512 + row * 128, 128, 128);
        const QColor base_c = ToQColor(sp.color);
        albedo.fillRect(full_cell, base_c);

        const int r_byte = std::clamp(static_cast<int>(sp.roughness * 255.0f), 0, 255);
        const int cc_byte = std::clamp(static_cast<int>(sp.clearcoat * 255.0f), 0, 255);
        material.fillRect(full_cell, QColor(r_byte, 10, cc_byte, 255));

        const int lum = (base_c.red() * 299 + base_c.green() * 587 + base_c.blue() * 114) / 1000;
        const QColor ink = (lum > 150) ? QColor(24, 28, 36, 235) : QColor(238, 242, 250, 235);
        const QPointF ctr(full_cell.center());

        if (sp.is_home) {
            // Crisp Nintendo Home house glyph
            albedo.setPen(QPen(ink, 4.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            albedo.setBrush(Qt::NoBrush);
            QPainterPath roof;
            roof.moveTo(ctr.x() - 22, ctr.y() - 2);
            roof.lineTo(ctr.x(), ctr.y() - 22);
            roof.lineTo(ctr.x() + 22, ctr.y() - 2);
            albedo.drawPath(roof);
            albedo.drawRect(QRectF(ctr.x() - 14, ctr.y() - 1, 28, 22));
        } else if (sp.is_capture) {
            // Crisp Nintendo Capture square with inner dark circle
            albedo.setPen(QPen(ink, 4.0));
            albedo.setBrush(Qt::NoBrush);
            albedo.drawRoundedRect(QRectF(ctr.x() - 20, ctr.y() - 20, 40, 40), 6, 6);
            albedo.setBrush(ink);
            albedo.drawEllipse(ctr, 10, 10);
        } else if (sp.is_dpad) {
            // Subtle molded concentric thumb dish on D-Pad center
            QRadialGradient dg(ctr, 42);
            dg.setColorAt(0.0, base_c.darker(120));
            dg.setColorAt(1.0, base_c);
            albedo.setPen(Qt::NoPen);
            albedo.setBrush(dg);
            albedo.drawEllipse(ctr, 42, 42);
        } else if (sp.label[0] != '\0') {
            QFont f(QStringLiteral("Century Gothic"));
            if (!QFontInfo(f).exactMatch()) {
                f = QFont(QStringLiteral("Segoe UI"));
            }
            f.setPixelSize(sp.font_px);
            f.setBold(true);
            albedo.setFont(f);
            albedo.setPen(ink);
            albedo.drawText(full_cell, Qt::AlignCenter, QLatin1String(sp.label));
        }
    }

    albedo.restore();
    material.restore();
}

void PaintInternalAndMiscTiles(QPainter& albedo, QPainter& material, const EditionPalette& pal) {
    // 1. Internal PCB [0.52..0.72, 0.52..0.72] -> pixel [532..737, 532..737]
    {
        const QRect pcb_rc(512, 512, 256, 256);
        albedo.save();
        albedo.setClipRect(pcb_rc);
        albedo.fillRect(pcb_rc, QColor(12, 62, 42));

        // Copper/gold traces
        albedo.setPen(QPen(QColor(186, 154, 72, 185), 1.5));
        for (int i = 0; i < 16; ++i) {
            const int x = 524 + i * 15;
            albedo.drawLine(x, 520, x, 758);
            const int y = 524 + i * 15;
            albedo.drawLine(520, y, 758, y);
        }
        // Main Broadcom/MCU SoC package + RAM/Flash chips
        albedo.setPen(QPen(QColor(180, 188, 196), 1.5));
        albedo.setBrush(QColor(22, 24, 30));
        albedo.drawRect(602, 598, 72, 68);
        albedo.drawRect(546, 558, 36, 48);
        albedo.drawRect(694, 558, 36, 48);
        albedo.setPen(QColor(225, 230, 238));
        QFont f(QStringLiteral("Consolas"));
        f.setPixelSize(11);
        f.setBold(true);
        albedo.setFont(f);
        albedo.drawText(QRect(524, 690, 232, 22), Qt::AlignCenter,
                        QStringLiteral("HAC-013  MAIN-PCB  04"));
        albedo.restore();
        material.fillRect(pcb_rc, QColor(95, 65, 90, 255));
    }

    // 2. Internal CTR-003 Battery [0.76..0.98, 0.52..0.63]
    {
        const QRect bat_rc(768, 512, 256, 140);
        albedo.fillRect(bat_rc, QColor(44, 48, 56));
        albedo.setPen(QPen(QColor(210, 214, 220), 1.5));
        albedo.drawRect(bat_rc.adjusted(18, 18, -18, -18));
        QFont f(QStringLiteral("Segoe UI"));
        f.setPixelSize(15);
        f.setBold(true);
        albedo.setFont(f);
        albedo.drawText(bat_rc, Qt::AlignCenter, QStringLiteral("CTR-003\n3.7V 1300mAh"));
        material.fillRect(bat_rc, QColor(110, 35, 30, 255));
    }

    // 3. OLED Screen Glass [0.76..0.98, 0.65..0.73]
    {
        const QRect scr_rc(768, 652, 256, 116);
        QLinearGradient sg(scr_rc.topLeft(), scr_rc.bottomRight());
        sg.setColorAt(0.0, QColor(10, 14, 22));
        sg.setColorAt(0.45, QColor(24, 34, 52));
        sg.setColorAt(0.55, QColor(42, 58, 86));
        sg.setColorAt(1.0, QColor(8, 12, 20));
        albedo.fillRect(scr_rc, sg);
        material.fillRect(scr_rc, QColor(16, 18, 255, 255)); // Mirror-like OLED glass + clearcoat
    }

    // 4. Thumbstick Cap [0.52..0.72, 0.76..0.96] -> center (635, 880)
    {
        const QRect st_rc(512, 768, 256, 256);
        const QColor cap_c = ToQColor(pal.stick_cap);
        albedo.fillRect(st_rc, cap_c);
        const QPointF sc(0.62f * 1024.0f, 0.86f * 1024.0f);
        albedo.save();
        albedo.setRenderHint(QPainter::Antialiasing);
        QRadialGradient rg(sc, 98.0f);
        rg.setColorAt(0.0, cap_c.darker(118));
        rg.setColorAt(0.75, cap_c);
        rg.setColorAt(0.92, cap_c.lighter(115));
        rg.setColorAt(1.0, cap_c.darker(112));
        albedo.setPen(Qt::NoPen);
        albedo.setBrush(rg);
        albedo.drawEllipse(sc, 98.0f, 98.0f);
        albedo.setPen(QPen(cap_c.darker(145), 3.0));
        albedo.setBrush(Qt::NoBrush);
        albedo.drawEllipse(sc, 76.0f, 76.0f);
        // 4 cardinal grip notches
        albedo.setPen(QPen(cap_c.darker(160), 4.0, Qt::SolidLine, Qt::RoundCap));
        albedo.drawLine(QPointF(sc.x(), sc.y() - 92), QPointF(sc.x(), sc.y() - 78));
        albedo.drawLine(QPointF(sc.x(), sc.y() + 78), QPointF(sc.x(), sc.y() + 92));
        albedo.drawLine(QPointF(sc.x() - 92, sc.y()), QPointF(sc.x() - 78, sc.y()));
        albedo.drawLine(QPointF(sc.x() + 78, sc.y()), QPointF(sc.x() + 92, sc.y()));
        albedo.restore();
        material.fillRect(st_rc, QColor(208, 0, 0, 255)); // Matte textured rubber
    }

    // 5. Stick rings, Z button, brushed metal
    {
        const QRect rl_rc = TileToRect(AtlasLayout::kStickRingL, 12);
        const QRect rr_rc = TileToRect(AtlasLayout::kStickRingR, 12);
        const QRect bz_rc = TileToRect(AtlasLayout::kButtonZ, 12);
        const QRect mt_rc = TileToRect(AtlasLayout::kMetalBrushed, 12);
        albedo.fillRect(rl_rc, ToQColor(pal.stick_ring_l));
        albedo.fillRect(rr_rc, ToQColor(pal.stick_ring_r));
        albedo.fillRect(bz_rc, ToQColor(pal.btn_z));
        QLinearGradient mg(mt_rc.topLeft(), mt_rc.bottomRight());
        mg.setColorAt(0.0, QColor(158, 166, 178));
        mg.setColorAt(0.5, QColor(206, 212, 222));
        mg.setColorAt(1.0, QColor(142, 148, 160));
        albedo.fillRect(mt_rc, mg);

        material.fillRect(rl_rc, QColor(42, 20, 220, 255));
        material.fillRect(rr_rc, QColor(42, 20, 220, 255));
        material.fillRect(bz_rc, QColor(24, 15, 240, 255));
        material.fillRect(mt_rc, QColor(56, 228, 100, 255)); // Anodized brushed metal
    }
}

void GenerateMicroStippleNormalMap(QImage& normal_img, u32 seed) {
    normal_img = QImage(AtlasLayout::kSize, AtlasLayout::kSize, QImage::Format_RGBA8888);
    const int s = AtlasLayout::kSize;
    for (int y = 0; y < s; ++y) {
        u8* row = normal_img.scanLine(y);
        for (int x = 0; x < s; ++x) {
            float strength = 0.03f; // Satin polycarbonate micro-grain
            if (x >= 512 && y < 256) {
                strength = 0.16f;   // Textured palm grips
            } else if (x >= 512 && x < 768 && y >= 768) {
                strength = 0.20f;   // Rubber thumbstick stipple
            } else if (x < 512 && y >= 512) {
                strength = 0.01f;   // Smooth molded button caps
            }
            const float n_x = (HashNoise(x, y, seed) - 0.5f) * strength;
            const float n_y = (HashNoise(x, y, seed + 17u) - 0.5f) * strength;
            const float inv = 1.0f / std::sqrt(n_x * n_x + n_y * n_y + 1.0f);
            const u8 rx = static_cast<u8>(std::clamp((n_x * inv * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            const u8 ry = static_cast<u8>(std::clamp((n_y * inv * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            const u8 rz = static_cast<u8>(std::clamp((inv * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            row[x * 4 + 0] = rx;
            row[x * 4 + 1] = ry;
            row[x * 4 + 2] = rz;
            row[x * 4 + 3] = 255;
        }
    }
}

} // namespace

Controller3DAtlasCache& Controller3DAtlasCache::Instance() {
    static Controller3DAtlasCache instance;
    return instance;
}

std::shared_ptr<const ControllerAtlas> Controller3DAtlasCache::GetOrBuild(
    ControllerEdition edition, Core::HID::NpadStyleIndex style) {
    const bool is_gc = style == Core::HID::NpadStyleIndex::GameCube ||
                       style == Core::HID::NpadStyleIndex::GameCube2;
    const bool is_s2 = Controller3DRenderer::IsSwitch2Style(style);
    const u64 key = (static_cast<u64>(edition) << 2) | (is_gc ? 1ULL : (is_s2 ? 2ULL : 0ULL));

    if (const auto it = cache_.find(key); it != cache_.end()) {
        return it->second;
    }

    if (cache_.size() >= 8) {
        cache_.clear();
    }

    const EditionPalette pal = Controller3DRenderer::GetPalette(edition, style);
    auto atlas = std::make_shared<ControllerAtlas>();
    atlas->albedo = QImage(AtlasLayout::kSize, AtlasLayout::kSize, QImage::Format_RGBA8888);
    atlas->material = QImage(AtlasLayout::kSize, AtlasLayout::kSize, QImage::Format_RGBA8888);
    atlas->albedo.fill(ToQColor(pal.shell));

    const int shell_rough = std::clamp(static_cast<int>(pal.shell_roughness * 255.0f), 0, 255);
    const int shell_metal = std::clamp(static_cast<int>(pal.shell_metallic * 255.0f), 0, 255);
    const int shell_cc = pal.glossy_body ? 235 : (pal.translucent_shell ? 175 : 40);
    atlas->material.fill(QColor(shell_rough, shell_metal, shell_cc, 255));

    QPainter ap(&atlas->albedo);
    ap.setRenderHint(QPainter::Antialiasing);
    ap.setRenderHint(QPainter::TextAntialiasing);
    QPainter mp(&atlas->material);

    // Quadrant 0: Front Shell Edition Artwork
    PaintFrontEditionArtwork(ap, QRect(0, 0, 512, 512), edition, pal);

    // Quadrant 1: Grips, Rear Shell, Top Bezel, Triggers, Dark Buttons, IR Window
    {
        const int grip_rough = std::clamp(static_cast<int>(pal.grip_roughness * 255.0f), 0, 255);
        const QRect lg_rc(512, 0, 256, 256);
        const QRect rg_rc(768, 0, 256, 256);
        const QRect rs_rc(512, 256, 256, 256);
        const QRect tb_rc = TileToRect(AtlasLayout::kTopBezel, 12);
        const QRect tr_rc = TileToRect(AtlasLayout::kTrigger, 12);
        const QRect bd_rc = TileToRect(AtlasLayout::kButtonDark, 12);
        const QRect ir_rc = TileToRect(AtlasLayout::kIrWindow, 12);

        ap.fillRect(lg_rc, ToQColor(pal.left_grip));
        ap.fillRect(rg_rc, ToQColor(pal.right_grip));
        ap.fillRect(rs_rc, ToQColor(pal.shell));
        ap.fillRect(tb_rc, ToQColor(pal.top_bezel));
        ap.fillRect(tr_rc, ToQColor(pal.trigger));
        ap.fillRect(bd_rc, ToQColor(pal.btn_dark));
        ap.fillRect(ir_rc, QColor(24, 12, 28));

        mp.fillRect(lg_rc, QColor(grip_rough, 5, pal.glossy_body ? 200 : 12, 255));
        mp.fillRect(rg_rc, QColor(grip_rough, 5, pal.glossy_body ? 200 : 12, 255));
        mp.fillRect(rs_rc, QColor(shell_rough, shell_metal, shell_cc, 255));
        mp.fillRect(tb_rc, QColor(52, 12, 195, 255));
        mp.fillRect(tr_rc, QColor(88, 10, 60, 255));
        mp.fillRect(bd_rc, QColor(78, 8, 70, 255));
        mp.fillRect(ir_rc, QColor(22, 10, 240, 255));
    }

    // Quadrant 2: Double-Shot Molded Button Legend 4x4 Grid
    PaintButtonLegendGrid(ap, mp, pal, is_gc);

    // Quadrant 3: Internal PCB, Battery, OLED Screen, Stick Cap, Rings, Metal
    PaintInternalAndMiscTiles(ap, mp, pal);

    ap.end();
    mp.end();

    GenerateMicroStippleNormalMap(atlas->normal, static_cast<u32>(edition) * 131u + 7u);
    atlas->revision = next_revision_++;
    cache_.emplace(key, atlas);
    return atlas;
}

} // namespace Storm3D
