// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/configuration/controller_3d_atlas.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include <QFont>
#include <QFontInfo>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QRadialGradient>

namespace Storm3D {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kScale = static_cast<float>(AtlasLayout::kSize) / 1024.0f;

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

struct DetRng {
    u32 state = 0x5A17C391u;
    float Next01() {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>((state >> 8) & 0x00FFFFFFu) / 16777216.0f;
    }
    float Range(float lo, float hi) { return lo + (hi - lo) * Next01(); }
};

void DrawInkSplash(QPainter& p, QPointF center, float radius, int lobes, float rot_rad,
                   const QColor& col, QPainter* mat_p = nullptr, const QColor& mat_col = QColor()) {
    QPainterPath path;
    const int steps = lobes * 14;
    for (int i = 0; i <= steps; ++i) {
        const float a = rot_rad + (static_cast<float>(i) / static_cast<float>(steps)) * 2.0f * kPi;
        const float w1 = 0.64f + 0.34f * std::sin(a * lobes + 0.45f);
        const float w2 = 0.16f * std::cos(a * (lobes * 2 - 1) - 1.15f);
        const float w3 = 0.06f * std::sin(a * (lobes * 3 + 1) + 0.7f);
        const float r = radius * std::max(0.28f, w1 + w2 + w3);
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
    if (mat_p && mat_col.isValid()) {
        mat_p->setPen(Qt::NoPen);
        mat_p->setBrush(mat_col);
        mat_p->drawPath(path);
    }
}

void DrawSplashStreak(QPainter& p, QPointF origin, float angle_rad, float len, float base_w,
                      const QColor& col) {
    const float ca = std::cos(angle_rad);
    const float sa = std::sin(angle_rad);
    const float px = -sa;
    const float py = ca;
    const QPointF tip(origin.x() + ca * len, origin.y() + sa * len);
    QPainterPath path;
    path.moveTo(origin.x() + px * base_w, origin.y() + py * base_w);
    path.quadTo(origin.x() + ca * (len * 0.55f) + px * (base_w * 0.32f),
                origin.y() + sa * (len * 0.55f) + py * (base_w * 0.32f),
                tip.x(), tip.y());
    path.quadTo(origin.x() + ca * (len * 0.55f) - px * (base_w * 0.32f),
                origin.y() + sa * (len * 0.55f) - py * (base_w * 0.32f),
                origin.x() - px * base_w, origin.y() - py * base_w);
    path.closeSubpath();
    p.setPen(Qt::NoPen);
    p.setBrush(col);
    p.drawPath(path);
    p.drawEllipse(tip, base_w * 0.62f, base_w * 0.62f);
}

void DrawSquidSilhouette(QPainter& p, QPointF center, float sz, float rot_deg,
                         const QColor& fill_col, const QColor& eye_col,
                         QPainter* mat_p = nullptr, const QColor& mat_col = QColor()) {
    auto build_squid = [sz]() {
        QPainterPath body;
        // Sleek stylized Inkling squid mantle + flared triangular fins + curved twin tentacles
        body.moveTo(0.0, -sz * 0.66);
        body.cubicTo(sz * 0.24, -sz * 0.44, sz * 0.54, -sz * 0.14, sz * 0.48, sz * 0.04);
        body.cubicTo(sz * 0.42, sz * 0.12, sz * 0.26, sz * 0.08, sz * 0.22, sz * 0.14);
        body.cubicTo(sz * 0.28, sz * 0.36, sz * 0.34, sz * 0.56, sz * 0.18, sz * 0.66);
        body.cubicTo(sz * 0.12, sz * 0.50, sz * 0.12, sz * 0.34, sz * 0.06, sz * 0.28);
        body.lineTo(0.0, sz * 0.44);
        body.lineTo(-sz * 0.06, sz * 0.28);
        body.cubicTo(-sz * 0.12, sz * 0.34, -sz * 0.12, sz * 0.50, -sz * 0.18, sz * 0.66);
        body.cubicTo(-sz * 0.34, sz * 0.56, -sz * 0.28, sz * 0.36, -sz * 0.22, sz * 0.14);
        body.cubicTo(-sz * 0.26, sz * 0.08, -sz * 0.42, sz * 0.12, -sz * 0.48, sz * 0.04);
        body.cubicTo(-sz * 0.54, -sz * 0.14, -sz * 0.24, -sz * 0.44, 0.0, -sz * 0.66);
        body.closeSubpath();
        return body;
    };

    const QPainterPath body = build_squid();
    p.save();
    p.translate(center);
    p.rotate(rot_deg);
    p.setPen(Qt::NoPen);
    p.setBrush(fill_col);
    p.drawPath(body);
    // Subtle stylized twin eyes
    p.setBrush(eye_col);
    p.drawEllipse(QPointF(-sz * 0.10, sz * 0.02), sz * 0.065, sz * 0.09);
    p.drawEllipse(QPointF(sz * 0.10, sz * 0.02), sz * 0.065, sz * 0.09);
    p.restore();

    if (mat_p && mat_col.isValid()) {
        mat_p->save();
        mat_p->translate(center);
        mat_p->rotate(rot_deg);
        mat_p->setPen(Qt::NoPen);
        mat_p->setBrush(mat_col);
        mat_p->drawPath(body);
        mat_p->restore();
    }
}

void DrawOctoSilhouette(QPainter& p, QPointF center, float sz, float rot_deg,
                        const QColor& fill_col, const QColor& eye_col) {
    p.save();
    p.translate(center);
    p.rotate(rot_deg);
    p.setPen(Qt::NoPen);
    p.setBrush(fill_col);
    // Rounded Octoling dome + 4 curled lower tentacles
    p.drawEllipse(QPointF(0.0, -sz * 0.16), sz * 0.36, sz * 0.34);
    for (int i = -1; i <= 1; i += 2) {
        QPainterPath t1;
        t1.moveTo(i * sz * 0.26, sz * 0.05);
        t1.cubicTo(i * sz * 0.46, sz * 0.22, i * sz * 0.48, sz * 0.50, i * sz * 0.24, sz * 0.54);
        t1.cubicTo(i * sz * 0.30, sz * 0.40, i * sz * 0.26, sz * 0.26, i * sz * 0.14, sz * 0.16);
        t1.closeSubpath();
        p.drawPath(t1);
        QPainterPath t2;
        t2.moveTo(i * sz * 0.14, sz * 0.10);
        t2.cubicTo(i * sz * 0.20, sz * 0.36, i * sz * 0.14, sz * 0.60, i * sz * 0.02, sz * 0.58);
        t2.cubicTo(i * sz * 0.06, sz * 0.42, i * sz * 0.06, sz * 0.28, i * sz * 0.02, sz * 0.14);
        t2.closeSubpath();
        p.drawPath(t2);
    }
    p.setBrush(eye_col);
    p.drawEllipse(QPointF(-sz * 0.12, -sz * 0.06), sz * 0.065, sz * 0.085);
    p.drawEllipse(QPointF(sz * 0.12, -sz * 0.06), sz * 0.065, sz * 0.085);
    p.restore();
}

void DrawTriforce(QPainter& p, QPointF center, float side, const QColor& fill_col,
                  const QColor& stroke_col, float stroke_w) {
    const float h = side * 0.866025f;
    auto tri = [](QPointF top, float s, float th) {
        QPainterPath path;
        path.moveTo(top);
        path.lineTo(top.x() + s * 0.5f, top.y() + th);
        path.lineTo(top.x() - s * 0.5f, top.y() + th);
        path.closeSubpath();
        return path;
    };
    const float hs = side * 0.5f;
    const float hh = h * 0.5f;
    p.setBrush(fill_col);
    p.setPen(QPen(stroke_col, stroke_w, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.drawPath(tri(QPointF(center.x(), center.y() - hh), hs, hh));
    p.drawPath(tri(QPointF(center.x() - hs * 0.5f, center.y()), hs, hh));
    p.drawPath(tri(QPointF(center.x() + hs * 0.5f, center.y()), hs, hh));
}

void PaintFrontEditionArtwork(QPainter& p, QPainter& mp, const QRect& rc, ControllerEdition ed,
                              const EditionPalette& pal) {
    const QColor shell_c = ToQColor(pal.shell);
    const QColor acc1 = ToQColor(pal.accent_primary);
    const QColor acc2 = ToQColor(pal.accent_secondary);

    p.save();
    p.setClipRect(rc);
    mp.save();
    mp.setClipRect(rc);

    p.fillRect(rc, shell_c);

    // Subtle radial finish gradient on faceplate
    QRadialGradient face_grad(rc.center(), rc.width() * 0.58f);
    face_grad.setColorAt(0.0, shell_c.lighter(110));
    face_grad.setColorAt(0.68, shell_c);
    face_grad.setColorAt(1.0, shell_c.darker(110));
    p.fillRect(rc, face_grad);

    const float cx = static_cast<float>(rc.center().x());
    const float cy = static_cast<float>(rc.center().y());
    const float w = static_cast<float>(rc.width());
    const float h = static_cast<float>(rc.height());

    switch (ed) {
    case ControllerEdition::Splatoon2: {
        // Authentic Nintendo Switch Pro Controller Splatoon 2 faceplate:
        // 1) Matte-black-on-smoked-charcoal Inkling squid silhouettes & organic ink splatters
        //    covering the entire faceplate with tactile matte-vs-satin finish contrast.
        const QColor ink_black(10, 11, 15, 215);
        const QColor ink_eye(30, 32, 40, 210);
        const QColor ink_mat(116, 4, 38, 255); // Matte ink over satin smoked polycarbonate

        DrawInkSplash(p, QPointF(cx - w * 0.04f, cy - h * 0.24f), w * 0.145f, 7, 0.22f,
                      ink_black, &mp, ink_mat);
        DrawInkSplash(p, QPointF(cx + w * 0.14f, cy + h * 0.20f), w * 0.135f, 6, 1.35f,
                      ink_black, &mp, ink_mat);
        DrawInkSplash(p, QPointF(cx - w * 0.22f, cy + h * 0.06f), w * 0.125f, 8, 2.10f,
                      ink_black, &mp, ink_mat);
        DrawInkSplash(p, QPointF(cx + w * 0.24f, cy - h * 0.18f), w * 0.115f, 6, 0.72f,
                      ink_black, &mp, ink_mat);
        DrawInkSplash(p, QPointF(cx - w * 0.02f, cy + h * 0.03f), w * 0.095f, 5, 1.85f,
                      ink_black, &mp, ink_mat);

        // Stylized Inkling squid silhouettes across the smoked faceplate
        DrawSquidSilhouette(p, QPointF(cx - w * 0.11f, cy - h * 0.12f), w * 0.115f, -24.0f,
                            ink_black, ink_eye, &mp, ink_mat);
        DrawSquidSilhouette(p, QPointF(cx + w * 0.10f, cy + h * 0.14f), w * 0.105f, 148.0f,
                            ink_black, ink_eye, &mp, ink_mat);
        DrawSquidSilhouette(p, QPointF(cx + w * 0.18f, cy - h * 0.28f), w * 0.082f, 34.0f,
                            ink_black, ink_eye, &mp, ink_mat);
        DrawSquidSilhouette(p, QPointF(cx - w * 0.20f, cy + h * 0.26f), w * 0.088f, -132.0f,
                            ink_black, ink_eye, &mp, ink_mat);

        // Fine radial black splash streaks & droplets across the deck
        DetRng rng{0x591A7002u};
        for (int i = 0; i < 12; ++i) {
            const float ox = cx + rng.Range(-0.34f, 0.34f) * w;
            const float oy = cy + rng.Range(-0.34f, 0.34f) * h;
            DrawSplashStreak(p, QPointF(ox, oy), rng.Range(0.0f, 2.0f * kPi),
                             rng.Range(0.035f, 0.085f) * w, rng.Range(0.004f, 0.011f) * w,
                             QColor(11, 12, 17, 195));
        }
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(10, 11, 16, 200));
        for (int i = 0; i < 28; ++i) {
            const float dx = cx + rng.Range(-0.42f, 0.42f) * w;
            const float dy = cy + rng.Range(-0.40f, 0.40f) * h;
            const float dr = rng.Range(0.004f, 0.018f) * w;
            p.drawEllipse(QPointF(dx, dy), dr, dr);
        }

        // 2) Rich layered Neon Green (left) & Neon Pink (right) multi-drop splatter accents
        //    sweeping cleanly from the grip borders onto the lower/mid faceplate flanks
        const QColor g_main(acc1.red(), acc1.green(), acc1.blue(), 225);
        const QColor g_mid(acc1.red(), acc1.green(), acc1.blue(), 195);
        const QColor p_main(acc2.red(), acc2.green(), acc2.blue(), 225);
        const QColor p_mid(acc2.red(), acc2.green(), acc2.blue(), 195);
        const QColor accent_mat(86, 6, 118, 255);

        DrawInkSplash(p, QPointF(cx - w * 0.35f, cy + h * 0.16f), w * 0.115f, 7, 0.35f,
                      g_main, &mp, accent_mat);
        DrawInkSplash(p, QPointF(cx - w * 0.28f, cy + h * 0.27f), w * 0.068f, 6, 1.25f,
                      g_mid, &mp, accent_mat);
        DrawInkSplash(p, QPointF(cx - w * 0.38f, cy - h * 0.16f), w * 0.062f, 5, 0.90f,
                      g_mid, &mp, accent_mat);
        DrawSplashStreak(p, QPointF(cx - w * 0.32f, cy + h * 0.14f), -0.35f, w * 0.11f, w * 0.012f, g_main);
        DrawSplashStreak(p, QPointF(cx - w * 0.30f, cy + h * 0.22f), 0.22f, w * 0.09f, w * 0.009f, g_mid);

        DrawInkSplash(p, QPointF(cx + w * 0.35f, cy + h * 0.14f), w * 0.118f, 7, 0.85f,
                      p_main, &mp, accent_mat);
        DrawInkSplash(p, QPointF(cx + w * 0.27f, cy + h * 0.27f), w * 0.066f, 6, 2.05f,
                      p_mid, &mp, accent_mat);
        DrawInkSplash(p, QPointF(cx + w * 0.37f, cy - h * 0.15f), w * 0.060f, 5, 1.60f,
                      p_mid, &mp, accent_mat);
        DrawSplashStreak(p, QPointF(cx + w * 0.32f, cy + h * 0.12f), kPi + 0.38f, w * 0.11f, w * 0.012f, p_main);
        DrawSplashStreak(p, QPointF(cx + w * 0.30f, cy + h * 0.20f), kPi - 0.24f, w * 0.09f, w * 0.009f, p_mid);

        // Tapered neon micro-droplets bridging inward cleanly
        p.setPen(Qt::NoPen);
        p.setBrush(g_mid);
        p.drawEllipse(QPointF(cx - w * 0.20f, cy + h * 0.11f), w * 0.011f, w * 0.011f);
        p.drawEllipse(QPointF(cx - w * 0.23f, cy + h * 0.21f), w * 0.008f, w * 0.008f);
        p.drawEllipse(QPointF(cx - w * 0.29f, cy - h * 0.08f), w * 0.009f, w * 0.009f);
        p.setBrush(p_mid);
        p.drawEllipse(QPointF(cx + w * 0.20f, cy + h * 0.09f), w * 0.011f, w * 0.011f);
        p.drawEllipse(QPointF(cx + w * 0.22f, cy + h * 0.21f), w * 0.008f, w * 0.008f);
        p.drawEllipse(QPointF(cx + w * 0.29f, cy - h * 0.07f), w * 0.009f, w * 0.009f);
        break;
    }
    case ControllerEdition::Splatoon3: {
        // Authentic Splatoon 3 Tri-Color layered blue, neon-yellow & matte-silver splatter
        QLinearGradient sg(rc.topLeft(), rc.bottomRight());
        sg.setColorAt(0.0, QColor(acc1.red(), acc1.green(), acc1.blue(), 64));
        sg.setColorAt(0.5, QColor(0, 0, 0, 0));
        sg.setColorAt(1.0, QColor(acc2.red(), acc2.green(), acc2.blue(), 72));
        p.fillRect(rc, sg);

        const QColor silver_ink(198, 206, 218, 130);
        const QColor blue_ink(acc1.red(), acc1.green(), acc1.blue(), 222);
        const QColor yel_ink(acc2.red(), acc2.green(), acc2.blue(), 226);
        const QColor eye_c(20, 22, 30, 230);
        const QColor ink_mat(92, 10, 112, 255);

        DrawInkSplash(p, QPointF(cx - w * 0.02f, cy - h * 0.16f), w * 0.125f, 7, 0.45f,
                      silver_ink, &mp, ink_mat);
        DrawInkSplash(p, QPointF(cx - w * 0.27f, cy - h * 0.10f), w * 0.145f, 7, 0.55f,
                      blue_ink, &mp, ink_mat);
        DrawInkSplash(p, QPointF(cx - w * 0.34f, cy + h * 0.18f), w * 0.088f, 6, 1.45f,
                      blue_ink, &mp, ink_mat);
        DrawInkSplash(p, QPointF(cx + w * 0.26f, cy + h * 0.12f), w * 0.148f, 7, 1.95f,
                      yel_ink, &mp, ink_mat);
        DrawInkSplash(p, QPointF(cx + w * 0.34f, cy - h * 0.16f), w * 0.082f, 6, 0.90f,
                      yel_ink, &mp, ink_mat);

        // Stylized Inkling squid & Octoling octopus silhouettes
        DrawSquidSilhouette(p, QPointF(cx - w * 0.15f, cy + h * 0.10f), w * 0.105f, -28.0f,
                            blue_ink, eye_c);
        DrawOctoSilhouette(p, QPointF(cx + w * 0.14f, cy - h * 0.12f), w * 0.102f, 22.0f,
                           yel_ink, eye_c);
        DrawSquidSilhouette(p, QPointF(cx + w * 0.02f, cy + h * 0.24f), w * 0.072f, 162.0f,
                            silver_ink, eye_c);

        // Dynamic splash streaks & micro-droplets
        DrawSplashStreak(p, QPointF(cx - w * 0.22f, cy - h * 0.08f), 0.32f, w * 0.13f, w * 0.011f, blue_ink);
        DrawSplashStreak(p, QPointF(cx + w * 0.22f, cy + h * 0.10f), kPi + 0.35f, w * 0.13f, w * 0.011f, yel_ink);
        DetRng rng{0x591A7003u};
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 24; ++i) {
            p.setBrush((i % 3 == 0) ? silver_ink : ((i % 2 == 0) ? blue_ink : yel_ink));
            const float dx = cx + rng.Range(-0.40f, 0.40f) * w;
            const float dy = cy + rng.Range(-0.38f, 0.38f) * h;
            const float dr = rng.Range(0.004f, 0.015f) * w;
            p.drawEllipse(QPointF(dx, dy), dr, dr);
        }
        break;
    }
    case ControllerEdition::Xenoblade2: {
        // Subtle dark brushed metallic sheen lines across obsidian-plum faceplate
        p.setPen(QPen(QColor(52, 42, 58, 95), 1.4f * kScale));
        for (int i = -6; i <= 6; ++i) {
            const float dy = static_cast<float>(i) * h * 0.055f;
            p.drawLine(QPointF(rc.left() + w * 0.06f, cy + dy - h * 0.05f),
                       QPointF(rc.right() - w * 0.06f, cy + dy + h * 0.05f));
        }

        // Brushed-gold Pyra/Aegis chamfered symmetrical geometric wing filigree
        QLinearGradient gold_grad(QPointF(cx - w * 0.36f, cy - h * 0.18f),
                                  QPointF(cx + w * 0.36f, cy + h * 0.18f));
        gold_grad.setColorAt(0.00, QColor(186, 146, 52, 235));
        gold_grad.setColorAt(0.35, QColor(246, 218, 118, 250));
        gold_grad.setColorAt(0.50, QColor(255, 234, 152, 255));
        gold_grad.setColorAt(0.65, QColor(232, 192, 86, 248));
        gold_grad.setColorAt(1.00, QColor(178, 138, 46, 235));

        const QPen gold_outer(gold_grad, 4.4f * kScale, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin);
        const QPen gold_inner(gold_grad, 2.4f * kScale, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin);
        const QColor gold_mat(62, 210, 145, 255);

        for (int side : {-1, 1}) {
            const float sx = static_cast<float>(side);
            QPainterPath wing_main;
            wing_main.moveTo(cx + sx * w * 0.055f, cy - h * 0.02f);
            wing_main.lineTo(cx + sx * w * 0.16f, cy - h * 0.075f);
            wing_main.lineTo(cx + sx * w * 0.34f, cy - h * 0.145f);
            wing_main.lineTo(cx + sx * w * 0.28f, cy - h * 0.045f);
            wing_main.lineTo(cx + sx * w * 0.13f, cy + h * 0.025f);
            p.setPen(gold_outer);
            p.setBrush(Qt::NoBrush);
            p.drawPath(wing_main);
            mp.setPen(QPen(gold_mat, 5.2f * kScale));
            mp.drawPath(wing_main);

            // Secondary lower swept filigree blade + crimson-gold accent bar
            QPainterPath wing_sub;
            wing_sub.moveTo(cx + sx * w * 0.07f, cy + h * 0.065f);
            wing_sub.lineTo(cx + sx * w * 0.22f, cy + h * 0.025f);
            wing_sub.lineTo(cx + sx * w * 0.32f, cy + h * 0.085f);
            p.setPen(gold_inner);
            p.drawPath(wing_sub);

            p.setPen(QPen(QColor(208, 36, 82, 185), 2.8f * kScale));
            p.drawLine(QPointF(cx + sx * w * 0.12f, cy + h * 0.115f),
                       QPointF(cx + sx * w * 0.26f, cy + h * 0.155f));
        }

        // Multi-faceted luminous turquoise-emerald Aegis Core Crystal centerpiece
        QRadialGradient aura(QPointF(cx, cy + h * 0.01f), w * 0.11f);
        aura.setColorAt(0.0, QColor(36, 255, 206, 115));
        aura.setColorAt(0.55, QColor(20, 212, 158, 42));
        aura.setColorAt(1.0, QColor(0, 0, 0, 0));
        p.setPen(Qt::NoPen);
        p.setBrush(aura);
        p.drawEllipse(QPointF(cx, cy + h * 0.01f), w * 0.11f, h * 0.13f);

        const QPointF top(cx, cy - h * 0.115f);
        const QPointF rgt(cx + w * 0.064f, cy - h * 0.005f);
        const QPointF bot(cx, cy + h * 0.125f);
        const QPointF lft(cx - w * 0.064f, cy - h * 0.005f);
        const QPointF mid(cx, cy - h * 0.012f);

        auto draw_facet = [&](QPointF a, QPointF b, QPointF c, const QColor& fc) {
            QPainterPath fp;
            fp.moveTo(a);
            fp.lineTo(b);
            fp.lineTo(c);
            fp.closeSubpath();
            p.setPen(Qt::NoPen);
            p.setBrush(fc);
            p.drawPath(fp);
        };
        draw_facet(top, rgt, mid, QColor(126, 255, 224));
        draw_facet(top, mid, lft, QColor(68, 242, 194));
        draw_facet(lft, mid, bot, QColor(16, 168, 130));
        draw_facet(mid, rgt, bot, QColor(28, 208, 162));

        // Inner bright specular core facet + crisp gold crystal bezel
        QPainterPath inner_core;
        inner_core.moveTo(cx, cy - h * 0.072f);
        inner_core.lineTo(cx + w * 0.032f, cy - h * 0.008f);
        inner_core.lineTo(cx, cy + h * 0.072f);
        inner_core.lineTo(cx - w * 0.032f, cy - h * 0.008f);
        inner_core.closeSubpath();
        p.setBrush(QColor(190, 255, 242, 140));
        p.drawPath(inner_core);

        QPainterPath crystal_outline;
        crystal_outline.moveTo(top);
        crystal_outline.lineTo(rgt);
        crystal_outline.lineTo(bot);
        crystal_outline.lineTo(lft);
        crystal_outline.closeSubpath();
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(gold_grad, 3.0f * kScale, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        p.drawPath(crystal_outline);
        mp.setPen(Qt::NoPen);
        mp.setBrush(QColor(22, 18, 255, 255));
        mp.drawPath(crystal_outline);
        break;
    }
    case ControllerEdition::SmashBrosUltimate: {
        // Authentic official Super Smash Bros. Ultimate Pro Controller faceplate:
        // Sweeping off-center satin brushed-silver Smash cross + circular arc on smoked obsidian.
        const float cross_x = rc.left() + w * 0.385f;
        const float cross_y = rc.top() + h * 0.625f;
        const float vert_w = w * 0.118f;
        const float horiz_h = h * 0.072f;

        QLinearGradient silver_v(QPointF(cross_x - vert_w * 0.5f, rc.top()),
                                 QPointF(cross_x + vert_w * 0.5f, rc.bottom()));
        silver_v.setColorAt(0.00, QColor(210, 216, 226, 246));
        silver_v.setColorAt(0.45, QColor(246, 249, 254, 254));
        silver_v.setColorAt(1.00, QColor(198, 205, 218, 244));

        QLinearGradient silver_h(QPointF(rc.left(), cross_y - horiz_h * 0.5f),
                                 QPointF(rc.right(), cross_y + horiz_h * 0.5f));
        silver_h.setColorAt(0.00, QColor(204, 210, 222, 246));
        silver_h.setColorAt(0.40, QColor(248, 250, 254, 254));
        silver_h.setColorAt(1.00, QColor(208, 215, 226, 246));

        const QColor silver_mat(68, 165, 160, 255);
        p.setPen(Qt::NoPen);
        mp.setPen(Qt::NoPen);

        QPainterPath v_bar;
        v_bar.moveTo(cross_x - vert_w * 0.52f, rc.top() - 4.0f);
        v_bar.lineTo(cross_x + vert_w * 0.48f, rc.top() - 4.0f);
        v_bar.lineTo(cross_x + vert_w * 0.52f, rc.bottom() + 4.0f);
        v_bar.lineTo(cross_x - vert_w * 0.48f, rc.bottom() + 4.0f);
        v_bar.closeSubpath();
        p.setBrush(silver_v);
        p.drawPath(v_bar);
        mp.setBrush(silver_mat);
        mp.drawPath(v_bar);

        QPainterPath h_bar;
        h_bar.moveTo(rc.left() - 4.0f, cross_y - horiz_h * 0.48f);
        h_bar.lineTo(rc.right() + 4.0f, cross_y - horiz_h * 0.52f);
        h_bar.lineTo(rc.right() + 4.0f, cross_y + horiz_h * 0.48f);
        h_bar.lineTo(rc.left() - 4.0f, cross_y + horiz_h * 0.52f);
        h_bar.closeSubpath();
        p.setBrush(silver_h);
        p.drawPath(h_bar);
        mp.setBrush(silver_mat);
        mp.drawPath(h_bar);

        // Sweeping satin circular Smash emblem arc
        const QPointF arc_c(cross_x + w * 0.08f, cross_y - h * 0.09f);
        const float arc_r = w * 0.43f;
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(234, 238, 246, 175), w * 0.016f, Qt::SolidLine, Qt::FlatCap));
        p.drawEllipse(arc_c, arc_r, arc_r);
        break;
    }
    case ControllerEdition::ZeldaTotk: {
        // Clean asymmetric diagonal matte obsidian / pearl ivory split
        QLinearGradient ivory_g(QPointF(cx, rc.top()), QPointF(rc.right(), rc.bottom()));
        ivory_g.setColorAt(0.0, QColor(242, 240, 234));
        ivory_g.setColorAt(1.0, QColor(224, 220, 212));
        p.setBrush(ivory_g);
        p.setPen(Qt::NoPen);
        QPainterPath right_half;
        right_half.moveTo(cx + w * 0.03f, rc.top());
        right_half.lineTo(rc.right(), rc.top());
        right_half.lineTo(rc.right(), rc.bottom());
        right_half.lineTo(cx - w * 0.05f, rc.bottom());
        right_half.closeSubpath();
        p.drawPath(right_half);

        // Crisp brushed-gold diagonal split pinstripe
        p.setPen(QPen(acc1, 3.0f * kScale));
        p.drawLine(QPointF(cx + w * 0.03f, rc.top()), QPointF(cx - w * 0.05f, rc.bottom()));

        // Intricate gold Zonai concentric rings + radial geometric runes
        const QPointF zc(cx - w * 0.10f, cy + h * 0.02f);
        const QColor gold_mat(64, 200, 140, 255);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(acc1, 3.6f * kScale));
        p.drawEllipse(zc, w * 0.145f, w * 0.145f);
        p.setPen(QPen(acc1, 2.2f * kScale));
        p.drawEllipse(zc, w * 0.118f, w * 0.118f);
        p.setPen(QPen(acc2, 2.8f * kScale));
        p.drawEllipse(zc, w * 0.088f, w * 0.088f);
        p.setPen(QPen(acc1, 2.0f * kScale, Qt::DashLine));
        p.drawEllipse(zc, w * 0.175f, w * 0.175f);

        // Radial Zonai geometric rune ticks around concentric rings
        p.setPen(QPen(acc1, 2.2f * kScale, Qt::SolidLine, Qt::FlatCap));
        for (int i = 0; i < 16; ++i) {
            const float ang = (static_cast<float>(i) / 16.0f) * 2.0f * kPi;
            const float r0 = (i % 2 == 0) ? w * 0.095f : w * 0.122f;
            const float r1 = (i % 2 == 0) ? w * 0.142f : w * 0.168f;
            p.drawLine(QPointF(zc.x() + std::cos(ang) * r0, zc.y() + std::sin(ang) * r0),
                       QPointF(zc.x() + std::cos(ang) * r1, zc.y() + std::sin(ang) * r1));
        }
        mp.setBrush(Qt::NoBrush);
        mp.setPen(QPen(gold_mat, 5.0f * kScale));
        mp.drawEllipse(zc, w * 0.145f, w * 0.145f);

        // Crisp golden Triforce crest on the ivory right flank
        DrawTriforce(p, QPointF(cx + w * 0.14f, cy + h * 0.02f), w * 0.115f,
                     QColor(acc1.red(), acc1.green(), acc1.blue(), 220),
                     QColor(168, 132, 42), 2.0f * kScale);
        break;
    }
    case ControllerEdition::ZeldaSkywardSword: {
        // Royal cobalt faceplate with golden Hylian Wingcrest + Triforce filigree
        QLinearGradient sg(rc.topLeft(), rc.bottomRight());
        sg.setColorAt(0.0, QColor(42, 92, 206, 85));
        sg.setColorAt(1.0, QColor(18, 38, 108, 110));
        p.fillRect(rc, sg);

        DrawTriforce(p, QPointF(cx, cy - h * 0.03f), w * 0.10f, acc1,
                     QColor(175, 138, 44), 2.0f * kScale);
        p.setPen(QPen(acc1, 3.4f * kScale, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        for (int side : {-1, 1}) {
            const float sx = static_cast<float>(side);
            for (int f = 0; f < 3; ++f) {
                const float dy = static_cast<float>(f) * h * 0.035f;
                QPainterPath feather;
                feather.moveTo(cx + sx * w * 0.06f, cy + dy);
                feather.quadTo(cx + sx * w * (0.16f + f * 0.03f), cy - h * 0.075f + dy,
                               cx + sx * w * (0.28f - f * 0.03f), cy - h * 0.02f + dy);
                p.drawPath(feather);
            }
        }
        break;
    }
    case ControllerEdition::MonsterHunterRise: {
        // Authentic Monster Hunter Rise Magnamalo gold-metallic crest across left/right wings
        // (framed cleanly around central +/-/Home/Capture cluster so nothing is occluded)
        const QColor gold_bright(236, 198, 108, 235);
        const QColor gold_deep(168, 128, 44, 210);
        const QColor ember(186, 98, 245, 115);
        const QColor gold_mat(52, 232, 168, 255);
        p.setBrush(Qt::NoBrush);

        for (int side : {-1, 1}) {
            const float sx = static_cast<float>(side);
            QRadialGradient hg(QPointF(cx + sx * w * 0.24f, cy - h * 0.02f), w * 0.22f);
            hg.setColorAt(0.0, QColor(gold_bright.red(), gold_bright.green(), gold_bright.blue(), 34));
            hg.setColorAt(0.55, QColor(ember.red(), ember.green(), ember.blue(), 18));
            hg.setColorAt(1.0, QColor(0, 0, 0, 0));
            p.fillRect(rc, hg);

            // Outer layered samurai armor crest arcs (Magnamalo shoulder blades)
            for (int plate = 0; plate < 4; ++plate) {
                const float pf = static_cast<float>(plate);
                const float y0 = cy - h * 0.14f + pf * h * 0.088f;
                const float span = w * (0.37f - pf * 0.032f);
                QPainterPath blade;
                blade.moveTo(cx + sx * w * 0.105f, y0 + h * 0.015f);
                blade.cubicTo(cx + sx * span * 0.52f, y0 - h * 0.068f,
                              cx + sx * span * 0.84f, y0 - h * 0.044f,
                              cx + sx * span, y0 + h * 0.022f);
                blade.cubicTo(cx + sx * span * 0.80f, y0 + h * 0.008f,
                              cx + sx * span * 0.56f, y0 - h * 0.012f,
                              cx + sx * w * 0.135f, y0 + h * 0.042f);
                blade.closeSubpath();
                QLinearGradient bg(QPointF(cx + sx * w * 0.11f, y0), QPointF(cx + sx * span, y0));
                bg.setColorAt(0.0, QColor(gold_deep.red(), gold_deep.green(), gold_deep.blue(), 220));
                bg.setColorAt(0.5, gold_bright);
                bg.setColorAt(1.0, QColor(gold_deep.red(), gold_deep.green(), gold_deep.blue(), 165));
                p.setPen(QPen(gold_bright, 1.3f * kScale));
                p.setBrush(bg);
                p.drawPath(blade);
                mp.setPen(Qt::NoPen);
                mp.setBrush(gold_mat);
                mp.drawPath(blade);
            }

            // Swept horned wyvern jaw/tusk filigree sweeping lower flank
            QPainterPath tusk;
            tusk.moveTo(cx + sx * w * 0.15f, cy + h * 0.18f);
            tusk.cubicTo(cx + sx * w * 0.25f, cy + h * 0.25f,
                         cx + sx * w * 0.34f, cy + h * 0.19f,
                         cx + sx * w * 0.38f, cy + h * 0.09f);
            tusk.cubicTo(cx + sx * w * 0.33f, cy + h * 0.15f,
                         cx + sx * w * 0.26f, cy + h * 0.19f,
                         cx + sx * w * 0.17f, cy + h * 0.14f);
            tusk.closeSubpath();
            p.setPen(QPen(gold_bright, 1.4f * kScale));
            p.setBrush(QColor(gold_deep.red(), gold_deep.green(), gold_deep.blue(), 205));
            p.drawPath(tusk);
            mp.setBrush(gold_mat);
            mp.drawPath(tusk);

            // Fine kamura knot / claw hatch strokes
            p.setPen(QPen(gold_bright, 1.6f * kScale, Qt::SolidLine, Qt::RoundCap));
            for (int k = 0; k < 5; ++k) {
                const float kf = static_cast<float>(k);
                p.drawLine(QPointF(cx + sx * w * (0.14f + kf * 0.036f), cy - h * 0.18f + kf * h * 0.012f),
                           QPointF(cx + sx * w * (0.17f + kf * 0.042f), cy - h * 0.12f + kf * h * 0.014f));
            }
        }
        // Subtle twin-horn framing crown strictly ABOVE the central button cluster
        QPainterPath crown;
        crown.moveTo(cx - w * 0.13f, cy - h * 0.16f);
        crown.lineTo(cx - w * 0.08f, cy - h * 0.25f);
        crown.lineTo(cx - w * 0.04f, cy - h * 0.17f);
        crown.lineTo(cx, cy - h * 0.21f);
        crown.lineTo(cx + w * 0.04f, cy - h * 0.17f);
        crown.lineTo(cx + w * 0.08f, cy - h * 0.25f);
        crown.lineTo(cx + w * 0.13f, cy - h * 0.16f);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(gold_bright, 2.8f * kScale, Qt::SolidLine, Qt::RoundCap, Qt::MiterJoin));
        p.drawPath(crown);
        mp.setBrush(Qt::NoBrush);
        mp.setPen(QPen(gold_mat, 3.6f * kScale));
        mp.drawPath(crown);
        break;
    }
    case ControllerEdition::MonsterHunterSunbreak: {
        // Authentic Monster Hunter Sunbreak Malzeno gothic silver-platinum & deep crimson winged crest
        // Placed in the unobstructed central deck & lower chin corridors with crisp high-contrast fills.
        const QColor silver(238, 242, 250, 255);
        const QColor silver_dk(142, 152, 174, 245);
        const QColor crimson(214, 34, 62, 250);
        const QColor crimson_dark(118, 14, 32, 230);
        const QColor metal_mat(46, 236, 178, 255);
        const QColor crimson_mat(62, 110, 140, 255);

        // Soft crimson aura behind the central crest
        QRadialGradient cg(QPointF(cx, cy - h * 0.02f), w * 0.24f);
        cg.setColorAt(0.0, QColor(crimson.red(), crimson.green(), crimson.blue(), 110));
        cg.setColorAt(0.65, QColor(crimson_dark.red(), crimson_dark.green(), crimson_dark.blue(), 42));
        cg.setColorAt(1.0, QColor(0, 0, 0, 0));
        p.fillRect(rc, cg);

        // Central gothic Malzeno diamond shield & spearhead crest (unobstructed center x in [-26,+26])
        QPainterPath crest;
        crest.moveTo(cx, cy - h * 0.23f);
        crest.lineTo(cx + w * 0.068f, cy - h * 0.06f);
        crest.lineTo(cx + w * 0.045f, cy + h * 0.14f);
        crest.lineTo(cx, cy + h * 0.24f);
        crest.lineTo(cx - w * 0.045f, cy + h * 0.14f);
        crest.lineTo(cx - w * 0.068f, cy - h * 0.06f);
        crest.closeSubpath();
        p.setPen(QPen(silver, 3.0f * kScale));
        p.setBrush(crimson_dark);
        p.drawPath(crest);
        mp.setPen(QPen(metal_mat, 3.6f * kScale));
        mp.setBrush(crimson_mat);
        mp.drawPath(crest);

        for (int side : {-1, 1}) {
            const float sx = static_cast<float>(side);
            // Bold swept bat-dragon wing blades framing the center (high-contrast silver + crimson)
            for (int rib = 0; rib < 3; ++rib) {
                const float rf = static_cast<float>(rib);
                QPainterPath wing;
                wing.moveTo(cx + sx * w * 0.055f, cy - h * 0.08f + rf * h * 0.07f);
                wing.cubicTo(cx + sx * w * (0.14f + rf * 0.015f), cy - h * 0.23f + rf * h * 0.09f,
                             cx + sx * w * (0.21f + rf * 0.01f), cy - h * 0.14f + rf * h * 0.08f,
                             cx + sx * w * (0.24f - rf * 0.025f), cy + h * 0.06f + rf * h * 0.06f);
                p.setPen(QPen(silver, (4.4f - rf * 0.65f) * kScale, Qt::SolidLine, Qt::RoundCap));
                p.setBrush(Qt::NoBrush);
                p.drawPath(wing);
                mp.setPen(QPen(metal_mat, (4.8f - rf * 0.65f) * kScale));
                mp.drawPath(wing);
            }
            // Crimson vein slash written to both albedo & material maps
            QPainterPath slash;
            slash.moveTo(cx + sx * w * 0.06f, cy + h * 0.11f);
            slash.lineTo(cx + sx * w * 0.19f, cy + h * 0.21f);
            p.setPen(QPen(crimson, 3.2f * kScale, Qt::SolidLine, Qt::RoundCap));
            p.drawPath(slash);
            mp.setPen(QPen(crimson_mat, 3.6f * kScale));
            mp.drawPath(slash);
            p.setPen(QPen(silver_dk, 2.0f * kScale));
            p.drawLine(QPointF(cx + sx * w * 0.08f, cy + h * 0.16f),
                       QPointF(cx + sx * w * 0.21f, cy + h * 0.25f));
            mp.setPen(QPen(metal_mat, 2.4f * kScale));
            mp.drawLine(QPointF(cx + sx * w * 0.08f, cy + h * 0.16f),
                        QPointF(cx + sx * w * 0.21f, cy + h * 0.25f));
        }
        QPainterPath arch;
        arch.moveTo(cx - w * 0.11f, cy - h * 0.15f);
        arch.quadTo(cx, cy - h * 0.30f, cx + w * 0.11f, cy - h * 0.15f);
        p.setPen(QPen(silver, 3.4f * kScale));
        p.setBrush(Qt::NoBrush);
        p.drawPath(arch);
        mp.setPen(QPen(metal_mat, 3.8f * kScale));
        mp.drawPath(arch);
        break;
    }
    case ControllerEdition::OLEDWhite: {
        QLinearGradient og(rc.topLeft(), rc.bottomRight());
        og.setColorAt(0.0, QColor(255, 255, 255, 62));
        og.setColorAt(0.5, QColor(235, 238, 244, 18));
        og.setColorAt(1.0, QColor(180, 188, 200, 38));
        p.fillRect(rc, og);
        p.setPen(QPen(QColor(28, 32, 40, 90), 1.6f * kScale));
        p.drawLine(QPointF(cx - w * 0.34f, cy - h * 0.22f), QPointF(cx - w * 0.18f, cy - h * 0.22f));
        p.drawLine(QPointF(cx + w * 0.18f, cy - h * 0.22f), QPointF(cx + w * 0.34f, cy - h * 0.22f));
        break;
    }
    case ControllerEdition::MarioRed: {
        QRadialGradient mg(QPointF(cx, cy - h * 0.08f), w * 0.44f);
        mg.setColorAt(0.0, QColor(255, 110, 98, 42));
        mg.setColorAt(1.0, QColor(110, 8, 18, 48));
        p.fillRect(rc, mg);
        QPainterPath m_emblem;
        m_emblem.moveTo(cx - w * 0.10f, cy - h * 0.16f);
        m_emblem.lineTo(cx - w * 0.06f, cy - h * 0.26f);
        m_emblem.lineTo(cx, cy - h * 0.20f);
        m_emblem.lineTo(cx + w * 0.06f, cy - h * 0.26f);
        m_emblem.lineTo(cx + w * 0.10f, cy - h * 0.16f);
        p.setPen(QPen(QColor(246, 206, 72, 165), 3.0f * kScale, Qt::SolidLine, Qt::RoundCap, Qt::MiterJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(m_emblem);
        break;
    }
    case ControllerEdition::FortniteWildcat: {
        for (int s = 0; s < 3; ++s) {
            const float off = static_cast<float>(s) * w * 0.06f;
            QPainterPath slash;
            slash.moveTo(rc.left() + off + w * 0.08f, rc.bottom());
            slash.lineTo(rc.left() + off + w * 0.22f, rc.top());
            slash.lineTo(rc.left() + off + w * 0.255f, rc.top());
            slash.lineTo(rc.left() + off + w * 0.115f, rc.bottom());
            slash.closeSubpath();
            p.setPen(Qt::NoPen);
            p.setBrush(s == 1 ? QColor(250, 204, 21, 185) : QColor(56, 189, 248, 120));
            p.drawPath(slash);
        }
        break;
    }
    case ControllerEdition::PikachuEevee: {
        QPainterPath bolt;
        bolt.moveTo(cx + w * 0.16f, cy - h * 0.22f);
        bolt.lineTo(cx + w * 0.28f, cy - h * 0.10f);
        bolt.lineTo(cx + w * 0.21f, cy - h * 0.06f);
        bolt.lineTo(cx + w * 0.34f, cy + h * 0.08f);
        bolt.lineTo(cx + w * 0.26f, cy + h * 0.10f);
        bolt.lineTo(cx + w * 0.16f, cy - h * 0.02f);
        bolt.lineTo(cx + w * 0.22f, cy - h * 0.06f);
        bolt.closeSubpath();
        p.setPen(QPen(QColor(118, 66, 22, 190), 2.0f * kScale));
        p.setBrush(QColor(250, 204, 21, 205));
        p.drawPath(bolt);
        break;
    }
    case ControllerEdition::GameCubeIndigo:
    case ControllerEdition::GameCubeJetBlack:
    case ControllerEdition::GameCubePlatinum:
    case ControllerEdition::GameCubeSpiceOrange:
    case ControllerEdition::GameCubeEmerald: {
        QLinearGradient gc(rc.topLeft(), rc.bottomRight());
        gc.setColorAt(0.0, QColor(255, 255, 255, 36));
        gc.setColorAt(0.45, QColor(255, 255, 255, 8));
        gc.setColorAt(1.0, QColor(0, 0, 0, 32));
        p.fillRect(rc, gc);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(255, 255, 255, 48), 2.0f * kScale));
        p.drawRoundedRect(rc.adjusted(26 * kScale, 26 * kScale, -26 * kScale, -26 * kScale),
                          32 * kScale, 32 * kScale);
        break;
    }
    case ControllerEdition::PokemonScarletViolet: {
        QLinearGradient pg(rc.topLeft(), rc.bottomRight());
        pg.setColorAt(0.00, QColor(acc1.red(), acc1.green(), acc1.blue(), 125));
        pg.setColorAt(0.46, QColor(236, 234, 228, 245));
        pg.setColorAt(0.54, QColor(236, 234, 228, 245));
        pg.setColorAt(1.00, QColor(acc2.red(), acc2.green(), acc2.blue(), 125));
        p.fillRect(rc, pg);
        // Subtle crystalline Terastal facet linework
        p.setPen(QPen(QColor(255, 255, 255, 110), 1.6f * kScale));
        p.drawLine(QPointF(cx - w * 0.36f, cy - h * 0.28f), QPointF(cx + w * 0.36f, cy + h * 0.28f));
        p.drawLine(QPointF(cx - w * 0.32f, cy + h * 0.24f), QPointF(cx + w * 0.32f, cy - h * 0.24f));
        // Metallic Pokeball centerpiece
        const QPointF pc(cx, cy + h * 0.03f);
        const float pr = w * 0.078f;
        p.setPen(QPen(QColor(34, 36, 44), 3.4f * kScale));
        p.setBrush(QColor(248, 248, 252));
        p.drawEllipse(pc, pr, pr);
        p.drawLine(QPointF(pc.x() - pr, pc.y()), QPointF(pc.x() + pr, pc.y()));
        p.drawEllipse(pc, pr * 0.30f, pr * 0.30f);
        break;
    }
    case ControllerEdition::AnimalCrossing: {
        p.setPen(QPen(QColor(118, 212, 198, 185), 4.2f * kScale, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        for (int row = 0; row < 4; ++row) {
            QPainterPath wave;
            const float y0 = cy + h * (0.04f + row * 0.065f);
            wave.moveTo(rc.left() + 18.0f * kScale, y0);
            for (int k = 0; k < 5; ++k) {
                const float x0 = rc.left() + 18.0f * kScale + k * (w * 0.18f);
                wave.quadTo(x0 + w * 0.045f, y0 - 11.0f * kScale, x0 + w * 0.09f, y0);
                wave.quadTo(x0 + w * 0.135f, y0 + 11.0f * kScale, x0 + w * 0.18f, y0);
            }
            p.drawPath(wave);
        }
        // Subtle Nook leaf silhouette
        QPainterPath leaf;
        leaf.moveTo(cx, cy - h * 0.12f);
        leaf.quadTo(cx + w * 0.055f, cy - h * 0.06f, cx, cy - h * 0.01f);
        leaf.quadTo(cx - w * 0.055f, cy - h * 0.06f, cx, cy - h * 0.12f);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(96, 198, 168, 165));
        p.drawPath(leaf);
        break;
    }
    case ControllerEdition::Switch2Official: {
        // Sleek brushed graphite satin finish with micro-chamfered center accent lines
        p.setPen(QPen(QColor(54, 58, 68, 62), 1.2f * kScale));
        for (int y = rc.top(); y < rc.bottom(); y += static_cast<int>(5 * kScale)) {
            p.drawLine(rc.left(), y, rc.right(), y);
        }
        // Subtle signature cyan (left) & coral (right) flank edge accents
        QLinearGradient l_acc(QPointF(rc.left(), cy), QPointF(rc.left() + w * 0.12f, cy));
        l_acc.setColorAt(0.0, QColor(acc1.red(), acc1.green(), acc1.blue(), 46));
        l_acc.setColorAt(1.0, QColor(0, 0, 0, 0));
        p.fillRect(QRectF(rc.left(), rc.top(), w * 0.12f, h), l_acc);

        QLinearGradient r_acc(QPointF(rc.right(), cy), QPointF(rc.right() - w * 0.12f, cy));
        r_acc.setColorAt(0.0, QColor(acc2.red(), acc2.green(), acc2.blue(), 46));
        r_acc.setColorAt(1.0, QColor(0, 0, 0, 0));
        p.fillRect(QRectF(rc.right() - w * 0.12f, rc.top(), w * 0.12f, h), r_acc);
        break;
    }
    default: {
        // Clean studio satin sheen & subtle tonal depth for Classic, Mario, OLED, Joy-Con, GameCube
        QLinearGradient sheen(rc.topLeft(), rc.bottomRight());
        sheen.setColorAt(0.0, QColor(255, 255, 255, pal.glossy_body ? 22 : 12));
        sheen.setColorAt(0.5, QColor(255, 255, 255, 0));
        sheen.setColorAt(1.0, QColor(0, 0, 0, 18));
        p.fillRect(rc, sheen);
        break;
    }
    }

    mp.restore();
    p.restore();
}

void PaintGripTexture(QPainter& ap, QPainter& mp, const QRect& rc, const Vec3& grip_lin,
                      const EditionPalette& pal, bool is_right) {
    const QColor base_c = ToQColor(grip_lin);
    const int grip_rough = std::clamp(static_cast<int>(pal.grip_roughness * 255.0f), 0, 255);

    ap.save();
    ap.setClipRect(rc);
    // Subtle palm-contour shading gradient so grips never look flat
    QLinearGradient gg(rc.topLeft(), rc.bottomRight());
    gg.setColorAt(0.00, base_c.lighter(105));
    gg.setColorAt(0.55, base_c);
    gg.setColorAt(1.00, base_c.darker(108));
    ap.fillRect(rc, gg);

    // Fine tactile elastomer micro-stipple variation (non-glossy editions)
    if (!pal.glossy_body) {
        DetRng rng{is_right ? 0x91E43A2Bu : 0x4B7C2D19u};
        ap.setPen(Qt::NoPen);
        const QColor stip_hi = base_c.lighter(112);
        const QColor stip_lo = base_c.darker(114);
        const QColor c_hi(stip_hi.red(), stip_hi.green(), stip_hi.blue(), 26);
        const QColor c_lo(stip_lo.red(), stip_lo.green(), stip_lo.blue(), 32);
        const int count = 900;
        for (int i = 0; i < count; ++i) {
            const float x = rc.left() + rng.Next01() * rc.width();
            const float y = rc.top() + rng.Next01() * rc.height();
            const float r = rng.Range(1.1f, 2.3f) * kScale;
            ap.setBrush((i & 1) ? c_hi : c_lo);
            ap.drawEllipse(QPointF(x, y), r, r);
        }
    }
    ap.restore();

    mp.fillRect(rc, QColor(grip_rough, 4, pal.glossy_body ? 205 : 10, 255));
}

void PaintRearShellTile(QPainter& ap, QPainter& mp, const QRect& full_rc,
                        const EditionPalette& pal, bool is_pro, bool is_s2) {
    const QColor shell_c = ToQColor(pal.shell);
    const int shell_rough = std::clamp(static_cast<int>(pal.shell_roughness * 255.0f), 0, 255);
    const int shell_metal = std::clamp(static_cast<int>(pal.shell_metallic * 255.0f), 0, 255);
    const int shell_cc = pal.glossy_body ? 238 : (pal.translucent_shell ? 142 : 48);

    ap.save();
    ap.setClipRect(full_rc);
    QRadialGradient rg(full_rc.center(), full_rc.width() * 0.58f);
    rg.setColorAt(0.0, shell_c.lighter(106));
    rg.setColorAt(1.0, shell_c.darker(108));
    ap.fillRect(full_rc, rg);

    if (is_pro) {
        const QRect uv_rc = TileToRect(AtlasLayout::kShellRear, 0);
        const int lum = (shell_c.red() * 299 + shell_c.green() * 587 + shell_c.blue() * 114) / 1000;
        const QColor recess_c = (lum > 128) ? QColor(shell_c.darker(126).red(), shell_c.darker(126).green(), shell_c.darker(126).blue(), 125)
                                            : QColor(8, 10, 14, 150);
        const QColor emboss_c = (lum > 128) ? QColor(shell_c.darker(132).red(), shell_c.darker(132).green(), shell_c.darker(132).blue(), 115)
                                            : QColor(shell_c.lighter(165).red(), shell_c.lighter(165).green(), shell_c.lighter(165).blue(), 95);

        // Subtle molded rear battery-compartment outline seam
        const QRectF door_rc(uv_rc.left() + uv_rc.width() * 0.24f,
                             uv_rc.top() + uv_rc.height() * 0.22f,
                             uv_rc.width() * 0.52f,
                             uv_rc.height() * 0.56f);
        ap.setBrush(Qt::NoBrush);
        ap.setPen(QPen(recess_c, 2.0f * kScale));
        ap.drawRoundedRect(door_rc, 14.0f * kScale, 14.0f * kScale);
        ap.setPen(QPen(emboss_c, 1.0f * kScale));
        ap.drawRoundedRect(door_rc.adjusted(2.0f * kScale, 2.0f * kScale, -2.0f * kScale, -2.0f * kScale),
                           12.0f * kScale, 12.0f * kScale);

        // Subtle low-contrast molded regulatory embossing
        QFont f(QStringLiteral("Segoe UI"));
        f.setBold(true);
        f.setPixelSize(static_cast<int>(12 * kScale));
        ap.setFont(f);
        ap.setPen(emboss_c);
        const QRectF top_txt(door_rc.left(), door_rc.top() + 10.0f * kScale,
                             door_rc.width(), 22.0f * kScale);
        ap.drawText(top_txt, Qt::AlignCenter,
                    is_s2 ? QStringLiteral("NINTENDO SWITCH 2") : QStringLiteral("NINTENDO SWITCH"));

        f.setBold(false);
        f.setPixelSize(static_cast<int>(9 * kScale));
        ap.setFont(f);
        const QRectF bot_txt(door_rc.left(), door_rc.bottom() - 36.0f * kScale,
                             door_rc.width(), 28.0f * kScale);
        ap.drawText(bot_txt, Qt::AlignCenter,
                    is_s2 ? QStringLiteral("MODEL NO. BEE-008\n5V === 500mA   MADE IN JAPAN")
                          : QStringLiteral("MODEL NO. HAC-013\n5V === 500mA   MADE IN JAPAN"));
    }
    ap.restore();
    mp.fillRect(full_rc, QColor(shell_rough, shell_metal, shell_cc, 255));
}

void PaintButtonLegendGrid(QPainter& albedo, QPainter& material, const EditionPalette& pal,
                           bool is_gc) {
    struct CellSpec {
        const char* label;
        Vec3 color;
        float roughness;
        float clearcoat;
        int font_px_1k;
        bool subtle_molded;
        bool is_home;
        bool is_capture;
        bool is_dpad;
    };
    // Refined authentic molded legends: L/R/ZL/ZR/GL/GR use ~0.68x font size + low-contrast slate ink
    const std::array<CellSpec, 16> cells = {{
        {"A", pal.btn_a, 0.04f, 1.00f, 54, false, false, false, false},
        {"B", pal.btn_b, 0.04f, 1.00f, 54, false, false, false, false},
        {"X", pal.btn_x, 0.04f, 1.00f, 54, false, false, false, false},
        {"Y", pal.btn_y, 0.04f, 1.00f, 54, false, false, false, false},
        {"+", pal.btn_dark, 0.28f, 0.25f, 54, false, false, false, false},
        {"-", pal.btn_dark, 0.28f, 0.25f, 54, false, false, false, false},
        {"L", pal.trigger, 0.30f, 0.20f, 30, true, false, false, false},
        {is_gc ? "Z" : "R", is_gc ? pal.btn_z : pal.trigger, 0.30f, 0.20f, 30, true, false, false, false},
        {is_gc ? "L" : "ZL", pal.trigger, 0.28f, 0.25f, 27, true, false, false, false},
        {is_gc ? "R" : "ZR", pal.trigger, 0.28f, 0.25f, 27, true, false, false, false},
        {"C", pal.btn_dark, 0.24f, 0.40f, 46, false, false, false, false},
        {"GL", pal.btn_dark, 0.34f, 0.12f, 26, true, false, false, false},
        {"GR", pal.btn_dark, 0.34f, 0.12f, 26, true, false, false, false},
        {"", pal.btn_dark, 0.20f, 0.55f, 40, false, true, false, false},
        {"", pal.btn_dark, 0.22f, 0.45f, 40, false, false, true, false},
        {"", pal.dpad, 0.36f, 0.18f, 36, false, false, false, true},
    }};

    const int half_sz = AtlasLayout::kSize / 2;
    const int cell_sz = AtlasLayout::kSize / 8;

    albedo.save();
    albedo.setRenderHint(QPainter::Antialiasing);
    albedo.setRenderHint(QPainter::TextAntialiasing);
    material.save();

    for (int idx = 0; idx < 16; ++idx) {
        const auto& sp = cells[idx];
        const int col = idx & 3;
        const int row = (idx >> 2) & 3;
        const QRect full_cell(col * cell_sz, half_sz + row * cell_sz, cell_sz, cell_sz);
        const QColor base_c = ToQColor(sp.color);
        albedo.fillRect(full_cell, base_c);

        const int r_byte = std::clamp(static_cast<int>(sp.roughness * 255.0f), 0, 255);
        const int cc_byte = std::clamp(static_cast<int>(sp.clearcoat * 255.0f), 0, 255);
        material.fillRect(full_cell, QColor(r_byte, 8, cc_byte, 255));

        const int lum = (base_c.red() * 299 + base_c.green() * 587 + base_c.blue() * 114) / 1000;
        QColor ink;
        if (sp.subtle_molded) {
            // Low-contrast authentic molded matte slate legend on bumpers/triggers/paddles
            ink = (lum > 150) ? QColor(68, 74, 86, 185) : QColor(142, 148, 160, 185);
        } else {
            ink = (lum > 150) ? QColor(20, 24, 32, 245) : QColor(242, 246, 254, 248);
        }
        const QPointF ctr(full_cell.center());

        if (sp.is_home) {
            albedo.setPen(QPen(ink, 4.6f * kScale, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            albedo.setBrush(Qt::NoBrush);
            QPainterPath roof;
            roof.moveTo(ctr.x() - 22.0f * kScale, ctr.y() - 2.0f * kScale);
            roof.lineTo(ctr.x(), ctr.y() - 22.0f * kScale);
            roof.lineTo(ctr.x() + 22.0f * kScale, ctr.y() - 2.0f * kScale);
            albedo.drawPath(roof);
            albedo.drawRect(QRectF(ctr.x() - 14.0f * kScale, ctr.y() - 1.0f * kScale,
                                   28.0f * kScale, 22.0f * kScale));
        } else if (sp.is_capture) {
            albedo.setPen(QPen(ink, 4.0f * kScale));
            albedo.setBrush(Qt::NoBrush);
            albedo.drawRoundedRect(QRectF(ctr.x() - 20.0f * kScale, ctr.y() - 20.0f * kScale,
                                          40.0f * kScale, 40.0f * kScale),
                                   6.0f * kScale, 6.0f * kScale);
            albedo.setBrush(ink);
            albedo.drawEllipse(ctr, 10.0f * kScale, 10.0f * kScale);
        } else if (sp.is_dpad) {
            QRadialGradient dg(ctr, 44.0f * kScale);
            dg.setColorAt(0.0, base_c.darker(116));
            dg.setColorAt(1.0, base_c);
            albedo.setPen(Qt::NoPen);
            albedo.setBrush(dg);
            albedo.drawEllipse(ctr, 44.0f * kScale, 44.0f * kScale);
        } else if (sp.label[0] != '\0') {
            QFont f(QStringLiteral("Century Gothic"));
            if (!QFontInfo(f).exactMatch()) {
                f = QFont(QStringLiteral("Segoe UI"));
            }
            f.setPixelSize(static_cast<int>(sp.font_px_1k * kScale));
            f.setBold(true);
            albedo.setFont(f);
            // Crisp double-shot encapsulated legend with subtle dark micro-halo on ABXY domes
            if (idx < 4 && lum <= 150) {
                albedo.setPen(QColor(8, 10, 14, 165));
                albedo.drawText(full_cell.translated(0, static_cast<int>(2 * kScale)),
                                Qt::AlignCenter, QLatin1String(sp.label));
            }
            albedo.setPen(ink);
            albedo.drawText(full_cell, Qt::AlignCenter, QLatin1String(sp.label));
        }
    }

    albedo.restore();
    material.restore();
}

void PaintInternalAndMiscTiles(QPainter& albedo, QPainter& material, const EditionPalette& pal) {
    const int half_sz = AtlasLayout::kSize / 2;
    const int q_sz = AtlasLayout::kSize / 4;
    const int pad = static_cast<int>(12 * kScale);

    // 1. Authentic Dark Matte HAC-013 Main PCB [0.52..0.72, 0.52..0.72]
    {
        const QRect pcb_full(half_sz, half_sz, q_sz, q_sz);
        const QRect uv_rc = TileToRect(AtlasLayout::kInternalPcb, 0);
        const float px = static_cast<float>(uv_rc.left());
        const float py = static_cast<float>(uv_rc.top());
        const float pw = static_cast<float>(uv_rc.width());
        const float ph = static_cast<float>(uv_rc.height());

        albedo.save();
        albedo.setClipRect(pcb_full);
        // Deep dark matte obsidian-slate solder mask (#0E1A17)
        QRadialGradient mask_g(uv_rc.center(), pw * 0.65f);
        mask_g.setColorAt(0.0, QColor(18, 32, 27));
        mask_g.setColorAt(1.0, QColor(12, 22, 19));
        albedo.fillRect(pcb_full, mask_g);
        material.fillRect(pcb_full, QColor(148, 22, 42, 255));

        // Realistic 45-degree routed dark-copper multi-lane bus traces
        const QPen bus_pen(QColor(54, 86, 70, 120), 1.6f * kScale, Qt::SolidLine, Qt::RoundCap, Qt::MiterJoin);
        const QPen fine_pen(QColor(42, 70, 58, 100), 1.1f * kScale, Qt::SolidLine, Qt::RoundCap, Qt::MiterJoin);
        albedo.setBrush(Qt::NoBrush);

        for (int i = 0; i < 7; ++i) {
            const float f = static_cast<float>(i);
            const float lane = f * 7.5f * kScale;
            // Left horizontal -> 45-deg dogleg -> central QFN bus
            QPainterPath b1;
            b1.moveTo(px + pw * 0.06f, py + ph * 0.24f + lane);
            b1.lineTo(px + pw * 0.24f - lane * 0.3f, py + ph * 0.24f + lane);
            b1.lineTo(px + pw * 0.35f, py + ph * 0.35f + lane * 0.6f);
            b1.lineTo(px + pw * 0.44f, py + ph * 0.35f + lane * 0.6f);
            albedo.setPen((i & 1) ? fine_pen : bus_pen);
            albedo.drawPath(b1);

            // Right horizontal -> 45-deg dogleg -> NFC/IMU & right stick bus
            QPainterPath b2;
            b2.moveTo(px + pw * 0.94f, py + ph * 0.32f + lane);
            b2.lineTo(px + pw * 0.78f + lane * 0.25f, py + ph * 0.32f + lane);
            b2.lineTo(px + pw * 0.66f, py + ph * 0.44f + lane * 0.6f);
            b2.lineTo(px + pw * 0.56f, py + ph * 0.44f + lane * 0.6f);
            albedo.drawPath(b2);

            // Vertical USB-C / upper FFC bus routing down to QFN SoC
            QPainterPath b3;
            b3.moveTo(px + pw * 0.38f + lane * 0.75f, py + ph * 0.08f);
            b3.lineTo(px + pw * 0.38f + lane * 0.75f, py + ph * 0.24f);
            b3.lineTo(px + pw * 0.43f + lane * 0.55f, py + ph * 0.31f);
            albedo.setPen(fine_pen);
            albedo.drawPath(b3);

            // Lower battery & LED ribbon routing
            QPainterPath b4;
            b4.moveTo(px + pw * 0.42f + lane * 0.7f, py + ph * 0.62f);
            b4.lineTo(px + pw * 0.42f + lane * 0.7f, py + ph * 0.76f);
            b4.lineTo(px + pw * 0.36f + lane * 0.7f, py + ph * 0.84f);
            albedo.drawPath(b4);
        }

        // Subtle gold circular via test points with dark drill centers
        const std::array<QPointF, 14> vias = {{
            {0.14f, 0.16f}, {0.22f, 0.16f}, {0.82f, 0.16f}, {0.88f, 0.22f},
            {0.14f, 0.68f}, {0.22f, 0.74f}, {0.78f, 0.72f}, {0.86f, 0.66f},
            {0.31f, 0.22f}, {0.69f, 0.24f}, {0.32f, 0.64f}, {0.68f, 0.66f},
            {0.18f, 0.48f}, {0.82f, 0.50f},
        }};
        for (const auto& vp : vias) {
            const QPointF pt(px + vp.x() * pw, py + vp.y() * ph);
            albedo.setPen(Qt::NoPen);
            albedo.setBrush(QColor(168, 138, 68, 165));
            albedo.drawEllipse(pt, 3.6f * kScale, 3.6f * kScale);
            albedo.setBrush(QColor(12, 16, 15));
            albedo.drawEllipse(pt, 1.6f * kScale, 1.6f * kScale);
        }

        // Matte-charcoal Broadcom QFN main SoC IC + metallic perimeter pins
        auto draw_qfn_ic = [&](const QRectF& ic_rc, int pins_per_side, const QString& mark) {
            albedo.setPen(Qt::NoPen);
            albedo.setBrush(QColor(138, 148, 162, 190));
            const float pin_w = 2.2f * kScale;
            const float pin_l = 4.2f * kScale;
            for (int k = 0; k < pins_per_side; ++k) {
                const float frac = (static_cast<float>(k) + 0.5f) / static_cast<float>(pins_per_side);
                const float hx = ic_rc.left() + frac * ic_rc.width();
                const float vy = ic_rc.top() + frac * ic_rc.height();
                albedo.drawRect(QRectF(hx - pin_w * 0.5f, ic_rc.top() - pin_l, pin_w, pin_l));
                albedo.drawRect(QRectF(hx - pin_w * 0.5f, ic_rc.bottom(), pin_w, pin_l));
                albedo.drawRect(QRectF(ic_rc.left() - pin_l, vy - pin_w * 0.5f, pin_l, pin_w));
                albedo.drawRect(QRectF(ic_rc.right(), vy - pin_w * 0.5f, pin_l, pin_w));
            }
            albedo.setBrush(QColor(24, 26, 32));
            albedo.setPen(QPen(QColor(58, 64, 74), 1.2f * kScale));
            albedo.drawRoundedRect(ic_rc, 2.0f * kScale, 2.0f * kScale);
            // Pin-1 alignment dot
            albedo.setPen(Qt::NoPen);
            albedo.setBrush(QColor(124, 132, 142, 160));
            albedo.drawEllipse(QPointF(ic_rc.left() + 6.0f * kScale, ic_rc.top() + 6.0f * kScale),
                               1.8f * kScale, 1.8f * kScale);
            QFont cf(QStringLiteral("Consolas"));
            cf.setPixelSize(static_cast<int>(7 * kScale));
            albedo.setFont(cf);
            albedo.setPen(QColor(126, 134, 144, 165));
            albedo.drawText(ic_rc, Qt::AlignCenter, mark);
        };

        draw_qfn_ic(QRectF(px + pw * 0.36f, py + ph * 0.33f, pw * 0.24f, ph * 0.24f),
                    10, QStringLiteral("BCM20734\nUA1KFFB3G"));
        draw_qfn_ic(QRectF(px + pw * 0.67f, py + ph * 0.22f, pw * 0.13f, ph * 0.14f),
                    6, QStringLiteral("NFC\n210"));
        draw_qfn_ic(QRectF(px + pw * 0.17f, py + ph * 0.38f, pw * 0.10f, ph * 0.12f),
                    5, QStringLiteral("IMU"));

        // Tiny SMD capacitor / resistor rows around the QFN SoC
        auto draw_smd_row = [&](float x0, float y0, int count, bool horiz) {
            for (int k = 0; k < count; ++k) {
                const float ox = horiz ? (x0 + k * 9.0f * kScale) : x0;
                const float oy = horiz ? y0 : (y0 + k * 9.0f * kScale);
                albedo.setPen(Qt::NoPen);
                albedo.setBrush(QColor(152, 160, 170, 185));
                albedo.drawRect(QRectF(ox, oy, 6.2f * kScale, 3.2f * kScale));
                albedo.setBrush(QColor(96, 72, 46));
                albedo.drawRect(QRectF(ox + 1.4f * kScale, oy + 0.3f * kScale,
                                       3.4f * kScale, 2.6f * kScale));
            }
        };
        draw_smd_row(px + pw * 0.34f, py + ph * 0.26f, 6, true);
        draw_smd_row(px + pw * 0.34f, py + ph * 0.61f, 6, true);
        draw_smd_row(px + pw * 0.29f, py + ph * 0.35f, 5, false);

        // Two dark FFC ribbon connectors (top & bottom edges)
        auto draw_ffc = [&](const QRectF& frc) {
            albedo.setBrush(QColor(22, 24, 29));
            albedo.setPen(QPen(QColor(90, 96, 108), 1.2f * kScale));
            albedo.drawRect(frc);
            albedo.setPen(Qt::NoPen);
            albedo.setBrush(QColor(168, 174, 184, 170));
            for (int k = 0; k < 12; ++k) {
                const float fx = frc.left() + (static_cast<float>(k) + 0.6f) / 12.2f * frc.width();
                albedo.drawRect(QRectF(fx, frc.bottom() - 2.6f * kScale, 1.8f * kScale, 3.2f * kScale));
            }
        };
        draw_ffc(QRectF(px + pw * 0.35f, py + ph * 0.05f, pw * 0.30f, ph * 0.065f));
        draw_ffc(QRectF(px + pw * 0.33f, py + ph * 0.87f, pw * 0.34f, ph * 0.065f));

        // Clean understated silver-grey silkscreen
        QFont f(QStringLiteral("Consolas"));
        f.setPixelSize(static_cast<int>(10 * kScale));
        f.setBold(true);
        albedo.setFont(f);
        albedo.setPen(QColor(156, 166, 174, 175));
        albedo.drawText(QRectF(px + pw * 0.08f, py + ph * 0.74f, pw * 0.84f, ph * 0.11f),
                        Qt::AlignCenter, QStringLiteral("HAC-013  MAIN-04"));
        albedo.restore();
    }

    // 2. Authentic Rear CTR-003 Battery Label [0.76..0.98, 0.52..0.63]
    {
        const QRect bat_bleed = TileToRect(AtlasLayout::kInternalBattery, pad);
        const QRect bat_uv = TileToRect(AtlasLayout::kInternalBattery, 0);
        albedo.save();
        albedo.setClipRect(bat_bleed);

        QLinearGradient bg(bat_bleed.topLeft(), bat_bleed.bottomLeft());
        bg.setColorAt(0.0, QColor(42, 46, 55));
        bg.setColorAt(0.5, QColor(34, 37, 44));
        bg.setColorAt(1.0, QColor(28, 31, 38));
        albedo.fillRect(bat_bleed, bg);

        // Recessed chamfered label frame centered strictly inside UV bounds
        const QRectF frame = QRectF(bat_uv).adjusted(
            bat_uv.width() * 0.06, bat_uv.height() * 0.10,
            -bat_uv.width() * 0.06, -bat_uv.height() * 0.10);
        albedo.setPen(QPen(QColor(72, 78, 92, 210), 1.6f * kScale));
        albedo.setBrush(QColor(30, 33, 40, 215));
        albedo.drawRoundedRect(frame, 6.0f * kScale, 6.0f * kScale);

        // Subtle satin diagonal sheen across battery wrap
        QLinearGradient sheen(frame.topLeft(), frame.bottomRight());
        sheen.setColorAt(0.0, QColor(255, 255, 255, 16));
        sheen.setColorAt(0.5, QColor(255, 255, 255, 0));
        sheen.setColorAt(1.0, QColor(0, 0, 0, 18));
        albedo.setPen(Qt::NoPen);
        albedo.setBrush(sheen);
        albedo.drawRoundedRect(frame, 6.0f * kScale, 6.0f * kScale);

        // Crisp understated silver-grey CTR-003 typography
        const QColor ink_main(194, 200, 210, 232);
        const QColor ink_sub(156, 164, 176, 215);
        QFont f_hdr(QStringLiteral("Segoe UI"));
        f_hdr.setPixelSize(static_cast<int>(15 * kScale));
        f_hdr.setBold(true);
        albedo.setFont(f_hdr);
        albedo.setPen(ink_main);
        albedo.drawText(QRectF(frame.left(), frame.top() + frame.height() * 0.08,
                               frame.width(), frame.height() * 0.34),
                        Qt::AlignCenter, QStringLiteral("CTR-003"));

        QFont f_spec(QStringLiteral("Segoe UI"));
        f_spec.setPixelSize(static_cast<int>(11 * kScale));
        f_spec.setBold(true);
        albedo.setFont(f_spec);
        albedo.setPen(ink_sub);
        albedo.drawText(QRectF(frame.left(), frame.top() + frame.height() * 0.41,
                               frame.width(), frame.height() * 0.28),
                        Qt::AlignCenter, QStringLiteral("3.7V  1300mAh  4.8Wh"));

        QFont f_foot(QStringLiteral("Segoe UI"));
        f_foot.setPixelSize(static_cast<int>(9 * kScale));
        albedo.setFont(f_foot);
        albedo.setPen(QColor(132, 138, 150, 195));
        albedo.drawText(QRectF(frame.left(), frame.top() + frame.height() * 0.69,
                               frame.width(), frame.height() * 0.24),
                        Qt::AlignCenter, QStringLiteral("Li-ion 00   NINTENDO"));

        albedo.restore();
        material.fillRect(bat_bleed, QColor(132, 14, 30, 255));
    }

    // 3. OLED Screen Glass [0.76..0.98, 0.65..0.73]
    {
        const QRect scr_rc = TileToRect(AtlasLayout::kScreenGlass, pad);
        QLinearGradient sg(scr_rc.topLeft(), scr_rc.bottomRight());
        sg.setColorAt(0.00, QColor(10, 14, 22));
        sg.setColorAt(0.45, QColor(24, 34, 52));
        sg.setColorAt(0.55, QColor(42, 58, 86));
        sg.setColorAt(1.00, QColor(8, 12, 20));
        albedo.fillRect(scr_rc, sg);
        material.fillRect(scr_rc, QColor(14, 16, 255, 255));
    }

    // 4. Thumbstick Cap [0.52..0.72, 0.76..0.96]
    {
        const QRect st_rc(half_sz, half_sz + q_sz, q_sz, q_sz);
        const QColor cap_c = ToQColor(pal.stick_cap);
        albedo.fillRect(st_rc, cap_c);
        const float sz_f = static_cast<float>(AtlasLayout::kSize);
        const QPointF sc(0.62f * sz_f, 0.86f * sz_f);
        albedo.save();
        albedo.setRenderHint(QPainter::Antialiasing);
        QRadialGradient rg(sc, 98.0f * kScale);
        rg.setColorAt(0.00, cap_c.darker(118));
        rg.setColorAt(0.74, cap_c);
        rg.setColorAt(0.92, cap_c.lighter(114));
        rg.setColorAt(1.00, cap_c.darker(112));
        albedo.setPen(Qt::NoPen);
        albedo.setBrush(rg);
        albedo.drawEllipse(sc, 98.0f * kScale, 98.0f * kScale);
        albedo.setPen(QPen(cap_c.darker(148), 3.0f * kScale));
        albedo.setBrush(Qt::NoBrush);
        albedo.drawEllipse(sc, 76.0f * kScale, 76.0f * kScale);
        // 4 subtle cardinal grip notches aligned with 3D rim notches
        albedo.setPen(QPen(cap_c.darker(165), 4.0f * kScale, Qt::SolidLine, Qt::RoundCap));
        albedo.drawLine(QPointF(sc.x(), sc.y() - 92.0f * kScale), QPointF(sc.x(), sc.y() - 78.0f * kScale));
        albedo.drawLine(QPointF(sc.x(), sc.y() + 78.0f * kScale), QPointF(sc.x(), sc.y() + 92.0f * kScale));
        albedo.drawLine(QPointF(sc.x() - 92.0f * kScale, sc.y()), QPointF(sc.x() - 78.0f * kScale, sc.y()));
        albedo.drawLine(QPointF(sc.x() + 78.0f * kScale, sc.y()), QPointF(sc.x() + 92.0f * kScale, sc.y()));
        albedo.restore();
        material.fillRect(st_rc, QColor(212, 0, 0, 255));
    }

    // 5. Stick rings, Z button, brushed metal
    {
        const QRect rl_rc = TileToRect(AtlasLayout::kStickRingL, pad);
        const QRect rr_rc = TileToRect(AtlasLayout::kStickRingR, pad);
        const QRect bz_rc = TileToRect(AtlasLayout::kButtonZ, pad);
        const QRect mt_rc = TileToRect(AtlasLayout::kMetalBrushed, pad);
        albedo.fillRect(rl_rc, ToQColor(pal.stick_ring_l));
        albedo.fillRect(rr_rc, ToQColor(pal.stick_ring_r));
        albedo.fillRect(bz_rc, ToQColor(pal.btn_z));
        QLinearGradient mg(mt_rc.topLeft(), mt_rc.bottomRight());
        mg.setColorAt(0.0, QColor(162, 170, 182));
        mg.setColorAt(0.5, QColor(214, 220, 230));
        mg.setColorAt(1.0, QColor(144, 150, 162));
        albedo.fillRect(mt_rc, mg);

        material.fillRect(rl_rc, QColor(36, 16, 200, 255));
        material.fillRect(rr_rc, QColor(36, 16, 200, 255));
        material.fillRect(bz_rc, QColor(14, 10, 255, 255));
        material.fillRect(mt_rc, QColor(64, 230, 80, 255));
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
    const bool is_pro = style == Core::HID::NpadStyleIndex::Fullkey ||
                        style == Core::HID::NpadStyleIndex::Fullkey2;
    const bool is_s2 = Controller3DRenderer::IsSwitch2Style(style);
    const u64 style_tag = (is_gc ? 1ULL : 0ULL) | (is_pro ? 2ULL : 0ULL) | (is_s2 ? 4ULL : 0ULL);
    const u64 key = (static_cast<u64>(edition) << 3) | style_tag;

    if (const auto it = cache_.find(key); it != cache_.end()) {
        // O(1) LRU touch: promote to most-recently-used front
        lru_order_.splice(lru_order_.begin(), lru_order_, it->second.lru_it);
        return it->second.atlas;
    }

    // Evict least-recently-used entry when 8-entry 2048px LRU cache is full
    while (cache_.size() >= kMaxCacheEntries && !lru_order_.empty()) {
        const u64 oldest_key = lru_order_.back();
        lru_order_.pop_back();
        cache_.erase(oldest_key);
    }

    const EditionPalette pal = Controller3DRenderer::GetPalette(edition, style);
    auto atlas = std::make_shared<ControllerAtlas>();
    atlas->albedo = QImage(AtlasLayout::kSize, AtlasLayout::kSize, QImage::Format_RGBA8888);
    atlas->material = QImage(AtlasLayout::kSize, AtlasLayout::kSize, QImage::Format_RGBA8888);
    atlas->albedo.fill(ToQColor(pal.shell));

    const int shell_rough = std::clamp(static_cast<int>(pal.shell_roughness * 255.0f), 0, 255);
    const int shell_metal = std::clamp(static_cast<int>(pal.shell_metallic * 255.0f), 0, 255);
    const int shell_cc = pal.glossy_body ? 238 : (pal.translucent_shell ? 142 : 48);
    atlas->material.fill(QColor(shell_rough, shell_metal, shell_cc, 255));

    QPainter ap(&atlas->albedo);
    ap.setRenderHint(QPainter::Antialiasing);
    ap.setRenderHint(QPainter::TextAntialiasing);
    QPainter mp(&atlas->material);
    mp.setRenderHint(QPainter::Antialiasing);

    const int half_sz = AtlasLayout::kSize / 2;
    const int q_sz = AtlasLayout::kSize / 4;
    const int pad = static_cast<int>(12 * kScale);

    // Quadrant 0: Front Shell 1024x1024 Edition Artwork
    PaintFrontEditionArtwork(ap, mp, QRect(0, 0, half_sz, half_sz), edition, pal);

    // Quadrant 1: Grips (with tactile micro-stipple), Rear Shell (with molded regulatory embossing),
    //             Top Bezel, Triggers, Dark Buttons, IR Window
    {
        const QRect lg_rc(half_sz, 0, q_sz, q_sz);
        const QRect rg_rc(half_sz + q_sz, 0, q_sz, q_sz);
        const QRect rs_rc(half_sz, q_sz, q_sz, q_sz);
        const QRect tb_rc = TileToRect(AtlasLayout::kTopBezel, pad);
        const QRect tr_rc = TileToRect(AtlasLayout::kTrigger, pad);
        const QRect bd_rc = TileToRect(AtlasLayout::kButtonDark, pad);
        const QRect ir_rc = TileToRect(AtlasLayout::kIrWindow, pad);

        PaintGripTexture(ap, mp, lg_rc, pal.left_grip, pal, false);
        PaintGripTexture(ap, mp, rg_rc, pal.right_grip, pal, true);
        PaintRearShellTile(ap, mp, rs_rc, pal, is_pro, is_s2);

        ap.fillRect(tb_rc, ToQColor(pal.top_bezel));
        ap.fillRect(tr_rc, ToQColor(pal.trigger));
        ap.fillRect(bd_rc, ToQColor(pal.btn_dark));
        ap.fillRect(ir_rc, QColor(24, 12, 28));

        mp.fillRect(tb_rc, QColor(42, 12, 210, 255));
        mp.fillRect(tr_rc, QColor(86, 8, 52, 255));
        mp.fillRect(bd_rc, QColor(82, 6, 56, 255));
        mp.fillRect(ir_rc, QColor(20, 10, 245, 255));
    }

    // Quadrant 2: Double-Shot Molded Button Legend 4x4 Grid (256x256 per cell)
    PaintButtonLegendGrid(ap, mp, pal, is_gc);

    // Quadrant 3: Authentic HAC-013 PCB, CTR-003 Battery, OLED Screen, Stick Cap, Rings, Metal
    PaintInternalAndMiscTiles(ap, mp, pal);

    ap.end();
    mp.end();

    // Lightweight 2x2 flat tangent normal (anti-aliased fwidth-clamped micro-grain runs in GLSL)
    atlas->normal = QImage(2, 2, QImage::Format_RGBA8888);
    atlas->normal.fill(QColor(128, 128, 255, 255));

    atlas->revision = next_revision_++;
    lru_order_.push_front(key);
    cache_.emplace(key, CacheEntry{atlas, lru_order_.begin()});
    return atlas;
}

} // namespace Storm3D
