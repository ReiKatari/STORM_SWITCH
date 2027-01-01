// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/common/storm_icons.h"
#include "qt_common/config/uisettings.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QIconEngine>
#include <QMutex>
#include <QMutexLocker>
#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>
#include <QScreen>
#include <QStandardPaths>
#include <QXmlStreamReader>

namespace StormIcons {

namespace {

constexpr double kPi = 3.14159265358979323846;

QMutex& CacheMutex() {
    static QMutex mtx;
    return mtx;
}

QHash<QString, QByteArray>& SvgSourceCache() {
    static QHash<QString, QByteArray> cache;
    return cache;
}

QHash<QString, QString>& ArrowPathCache() {
    static QHash<QString, QString> cache;
    return cache;
}

QByteArray LoadSvgBytes(const QString& key) {
    {
        QMutexLocker lock(&CacheMutex());
        if (auto it = SvgSourceCache().constFind(key); it != SvgSourceCache().constEnd()) {
            return it.value();
        }
    }
    QFile f(QStringLiteral(":/storm_icons/%1.svg").arg(key));
    QByteArray data;
    if (f.open(QIODevice::ReadOnly)) {
        data = f.readAll();
    }
    QMutexLocker lock(&CacheMutex());
    SvgSourceCache().insert(key, data);
    return data;
}

bool ParseNextNumber(const QString& s, int& pos, double& out) {
    const int n = static_cast<int>(s.size());
    while (pos < n) {
        const QChar c = s[pos];
        if (c == u' ' || c == u',' || c == u'\t' || c == u'\n' || c == u'\r') {
            ++pos;
        } else {
            break;
        }
    }
    if (pos >= n) {
        return false;
    }
    const int start = pos;
    if (s[pos] == u'+' || s[pos] == u'-') {
        ++pos;
    }
    bool has_digit = false;
    while (pos < n && s[pos].isDigit()) {
        has_digit = true;
        ++pos;
    }
    if (pos < n && s[pos] == u'.') {
        ++pos;
        while (pos < n && s[pos].isDigit()) {
            has_digit = true;
            ++pos;
        }
    }
    if (!has_digit) {
        pos = start;
        return false;
    }
    if (pos < n && (s[pos] == u'e' || s[pos] == u'E')) {
        const int exp_pos = pos++;
        if (pos < n && (s[pos] == u'+' || s[pos] == u'-')) {
            ++pos;
        }
        bool exp_digit = false;
        while (pos < n && s[pos].isDigit()) {
            exp_digit = true;
            ++pos;
        }
        if (!exp_digit) {
            pos = exp_pos;
        }
    }
    bool ok = false;
    out = QStringView(s).mid(start, pos - start).toDouble(&ok);
    return ok;
}

bool ParseFlag(const QString& s, int& pos, int& out) {
    const int n = static_cast<int>(s.size());
    while (pos < n && (s[pos] == u' ' || s[pos] == u',' || s[pos] == u'\t' || s[pos] == u'\n')) {
        ++pos;
    }
    if (pos >= n || (s[pos] != u'0' && s[pos] != u'1')) {
        return false;
    }
    out = (s[pos] == u'1') ? 1 : 0;
    ++pos;
    return true;
}

// W3C SVG 1.1 F.6.5 endpoint-to-center elliptical arc -> cubic Bezier segments
void AppendSvgArc(QPainterPath& path, double x1, double y1, double rx_in, double ry_in,
                  double x_rot_deg, int large_arc, int sweep, double x2, double y2) {
    if (std::abs(x1 - x2) < 1e-9 && std::abs(y1 - y2) < 1e-9) {
        return;
    }
    double rx = std::abs(rx_in);
    double ry = std::abs(ry_in);
    if (rx < 1e-9 || ry < 1e-9) {
        path.lineTo(x2, y2);
        return;
    }

    const double phi = x_rot_deg * kPi / 180.0;
    const double cos_phi = std::cos(phi);
    const double sin_phi = std::sin(phi);

    const double dx2 = (x1 - x2) * 0.5;
    const double dy2 = (y1 - y2) * 0.5;
    const double x1p = cos_phi * dx2 + sin_phi * dy2;
    const double y1p = -sin_phi * dx2 + cos_phi * dy2;

    double rx2 = rx * rx;
    double ry2 = ry * ry;
    const double x1p2 = x1p * x1p;
    const double y1p2 = y1p * y1p;

    const double lambda = x1p2 / rx2 + y1p2 / ry2;
    if (lambda > 1.0) {
        const double s = std::sqrt(lambda);
        rx *= s;
        ry *= s;
        rx2 = rx * rx;
        ry2 = ry * ry;
    }

    const double num = std::max(0.0, rx2 * ry2 - rx2 * y1p2 - ry2 * x1p2);
    const double den = rx2 * y1p2 + ry2 * x1p2;
    const double coef = (large_arc == sweep ? -1.0 : 1.0) * (den > 1e-12 ? std::sqrt(num / den) : 0.0);
    const double cxp = coef * (rx * y1p / ry);
    const double cyp = coef * -(ry * x1p / rx);

    const double cx = cos_phi * cxp - sin_phi * cyp + (x1 + x2) * 0.5;
    const double cy = sin_phi * cxp + cos_phi * cyp + (y1 + y2) * 0.5;

    auto angle = [](double ux, double uy, double vx, double vy) -> double {
        const double dot = ux * vx + uy * vy;
        const double mag = std::sqrt((ux * ux + uy * uy) * (vx * vx + vy * vy));
        const double c = (mag > 1e-12) ? std::clamp(dot / mag, -1.0, 1.0) : 1.0;
        const double a = std::acos(c);
        return (ux * vy - uy * vx < 0.0) ? -a : a;
    };

    const double vx1 = (x1p - cxp) / rx;
    const double vy1 = (y1p - cyp) / ry;
    const double vx2 = (-x1p - cxp) / rx;
    const double vy2 = (-y1p - cyp) / ry;

    const double theta1 = angle(1.0, 0.0, vx1, vy1);
    double dtheta = angle(vx1, vy1, vx2, vy2);
    if (!sweep && dtheta > 0.0) {
        dtheta -= 2.0 * kPi;
    } else if (sweep && dtheta < 0.0) {
        dtheta += 2.0 * kPi;
    }

    const int segs = std::max(1, static_cast<int>(std::ceil(std::abs(dtheta) / (kPi * 0.5))));
    const double delta = dtheta / segs;
    const double alpha = (4.0 / 3.0) * std::tan(delta * 0.25);

    double t1 = theta1;
    for (int i = 0; i < segs; ++i) {
        const double t2 = t1 + delta;
        const double cos1 = std::cos(t1), sin1 = std::sin(t1);
        const double cos2 = std::cos(t2), sin2 = std::sin(t2);

        const double p1x = cos1 - alpha * sin1;
        const double p1y = sin1 + alpha * cos1;
        const double p2x = cos2 + alpha * sin2;
        const double p2y = sin2 - alpha * cos2;

        auto map_pt = [&](double ux, double uy) -> QPointF {
            const double ex = rx * ux;
            const double ey = ry * uy;
            return QPointF(cos_phi * ex - sin_phi * ey + cx, sin_phi * ex + cos_phi * ey + cy);
        };

        path.cubicTo(map_pt(p1x, p1y), map_pt(p2x, p2y), map_pt(cos2, sin2));
        t1 = t2;
    }
}

QPainterPath ParseSvgPathData(const QString& d) {
    QPainterPath path;
    int pos = 0;
    const int n = static_cast<int>(d.size());
    char cmd = 0;
    double cx = 0.0, cy = 0.0;
    double sx = 0.0, sy = 0.0;
    double last_ctrl_x = 0.0, last_ctrl_y = 0.0;
    char prev_cmd = 0;

    while (pos < n) {
        while (pos < n && (d[pos] == u' ' || d[pos] == u',' || d[pos] == u'\t' || d[pos] == u'\n' || d[pos] == u'\r')) {
            ++pos;
        }
        if (pos >= n) {
            break;
        }
        if (d[pos].isLetter()) {
            cmd = d[pos].toLatin1();
            ++pos;
        }
        const bool rel = (cmd >= 'a' && cmd <= 'z');
        switch (cmd) {
        case 'M':
        case 'm': {
            double x = 0, y = 0;
            if (!ParseNextNumber(d, pos, x) || !ParseNextNumber(d, pos, y)) {
                return path;
            }
            if (rel) {
                x += cx;
                y += cy;
            }
            path.moveTo(x, y);
            cx = sx = x;
            cy = sy = y;
            cmd = rel ? 'l' : 'L';
            break;
        }
        case 'L':
        case 'l': {
            double x = 0, y = 0;
            if (!ParseNextNumber(d, pos, x) || !ParseNextNumber(d, pos, y)) {
                return path;
            }
            if (rel) {
                x += cx;
                y += cy;
            }
            path.lineTo(x, y);
            cx = x;
            cy = y;
            break;
        }
        case 'H':
        case 'h': {
            double x = 0;
            if (!ParseNextNumber(d, pos, x)) {
                return path;
            }
            cx = rel ? cx + x : x;
            path.lineTo(cx, cy);
            break;
        }
        case 'V':
        case 'v': {
            double y = 0;
            if (!ParseNextNumber(d, pos, y)) {
                return path;
            }
            cy = rel ? cy + y : y;
            path.lineTo(cx, cy);
            break;
        }
        case 'C':
        case 'c': {
            double x1 = 0, y1 = 0, x2 = 0, y2 = 0, x = 0, y = 0;
            if (!ParseNextNumber(d, pos, x1) || !ParseNextNumber(d, pos, y1) ||
                !ParseNextNumber(d, pos, x2) || !ParseNextNumber(d, pos, y2) ||
                !ParseNextNumber(d, pos, x) || !ParseNextNumber(d, pos, y)) {
                return path;
            }
            if (rel) {
                x1 += cx; y1 += cy;
                x2 += cx; y2 += cy;
                x += cx;  y += cy;
            }
            path.cubicTo(x1, y1, x2, y2, x, y);
            last_ctrl_x = x2;
            last_ctrl_y = y2;
            cx = x;
            cy = y;
            break;
        }
        case 'S':
        case 's': {
            double x2 = 0, y2 = 0, x = 0, y = 0;
            if (!ParseNextNumber(d, pos, x2) || !ParseNextNumber(d, pos, y2) ||
                !ParseNextNumber(d, pos, x) || !ParseNextNumber(d, pos, y)) {
                return path;
            }
            double x1 = cx, y1 = cy;
            if (prev_cmd == 'C' || prev_cmd == 'c' || prev_cmd == 'S' || prev_cmd == 's') {
                x1 = 2.0 * cx - last_ctrl_x;
                y1 = 2.0 * cy - last_ctrl_y;
            }
            if (rel) {
                x2 += cx; y2 += cy;
                x += cx;  y += cy;
            }
            path.cubicTo(x1, y1, x2, y2, x, y);
            last_ctrl_x = x2;
            last_ctrl_y = y2;
            cx = x;
            cy = y;
            break;
        }
        case 'Q':
        case 'q': {
            double x1 = 0, y1 = 0, x = 0, y = 0;
            if (!ParseNextNumber(d, pos, x1) || !ParseNextNumber(d, pos, y1) ||
                !ParseNextNumber(d, pos, x) || !ParseNextNumber(d, pos, y)) {
                return path;
            }
            if (rel) {
                x1 += cx; y1 += cy;
                x += cx;  y += cy;
            }
            path.quadTo(x1, y1, x, y);
            last_ctrl_x = x1;
            last_ctrl_y = y1;
            cx = x;
            cy = y;
            break;
        }
        case 'A':
        case 'a': {
            double rx = 0, ry = 0, rot = 0, x = 0, y = 0;
            int large_arc = 0, sweep = 0;
            if (!ParseNextNumber(d, pos, rx) || !ParseNextNumber(d, pos, ry) ||
                !ParseNextNumber(d, pos, rot) || !ParseFlag(d, pos, large_arc) ||
                !ParseFlag(d, pos, sweep) || !ParseNextNumber(d, pos, x) ||
                !ParseNextNumber(d, pos, y)) {
                return path;
            }
            if (rel) {
                x += cx;
                y += cy;
            }
            AppendSvgArc(path, cx, cy, rx, ry, rot, large_arc, sweep, x, y);
            cx = x;
            cy = y;
            break;
        }
        case 'Z':
        case 'z':
            path.closeSubpath();
            cx = sx;
            cy = sy;
            break;
        default:
            ++pos;
            break;
        }
        prev_cmd = cmd;
    }
    return path;
}

QPolygonF ParsePoints(const QString& pts) {
    QPolygonF poly;
    int pos = 0;
    double x = 0.0, y = 0.0;
    while (ParseNextNumber(pts, pos, x) && ParseNextNumber(pts, pos, y)) {
        poly.append(QPointF(x, y));
    }
    return poly;
}

void BuildStyle(const QXmlStreamAttributes& attrs, QBrush& brush, QPen& pen) {
    const QString fill_str = attrs.value(QStringLiteral("fill")).toString().trimmed();
    const QString stroke_str = attrs.value(QStringLiteral("stroke")).toString().trimmed();
    const double base_op = attrs.hasAttribute(QStringLiteral("opacity"))
                               ? attrs.value(QStringLiteral("opacity")).toDouble()
                               : 1.0;
    brush = QBrush(Qt::NoBrush);
    if (!fill_str.isEmpty() && fill_str.compare(QStringLiteral("none"), Qt::CaseInsensitive) != 0) {
        QColor fc(fill_str);
        if (fc.isValid()) {
            const double fo = attrs.hasAttribute(QStringLiteral("fill-opacity"))
                                  ? attrs.value(QStringLiteral("fill-opacity")).toDouble()
                                  : 1.0;
            fc.setAlphaF(static_cast<float>(std::clamp(fc.alphaF() * fo * base_op, 0.0, 1.0)));
            brush = QBrush(fc);
        }
    }
    pen = QPen(Qt::NoPen);
    if (!stroke_str.isEmpty() && stroke_str.compare(QStringLiteral("none"), Qt::CaseInsensitive) != 0) {
        QColor sc(stroke_str);
        if (sc.isValid()) {
            const double so = attrs.hasAttribute(QStringLiteral("stroke-opacity"))
                                  ? attrs.value(QStringLiteral("stroke-opacity")).toDouble()
                                  : 1.0;
            sc.setAlphaF(static_cast<float>(std::clamp(sc.alphaF() * so * base_op, 0.0, 1.0)));
            const double sw = attrs.hasAttribute(QStringLiteral("stroke-width"))
                                  ? attrs.value(QStringLiteral("stroke-width")).toDouble()
                                  : 1.5;
            pen = QPen(sc, sw);
            const QString cap = attrs.value(QStringLiteral("stroke-linecap")).toString();
            if (cap == QStringLiteral("round")) {
                pen.setCapStyle(Qt::RoundCap);
            } else if (cap == QStringLiteral("square")) {
                pen.setCapStyle(Qt::SquareCap);
            }
            const QString join = attrs.value(QStringLiteral("stroke-linejoin")).toString();
            if (join == QStringLiteral("round")) {
                pen.setJoinStyle(Qt::RoundJoin);
            } else if (join == QStringLiteral("bevel")) {
                pen.setJoinStyle(Qt::BevelJoin);
            }
        }
    }
}

struct ParsedShape {
    QPainterPath path;
    QBrush brush;
    QPen pen;
};

struct IconTriad {
    QColor c1;
    QColor c2;
    QColor c3;
};

QColor WithAlpha(const QColor& c, qreal a) {
    QColor out = c;
    out.setAlphaF(static_cast<float>(std::clamp(a, 0.0, 1.0)));
    return out;
}

bool IsFramelessChromeKey(const QString& key) {
    return key == QStringLiteral("arrow_up") || key == QStringLiteral("arrow_down") ||
           key == QStringLiteral("clear_close");
}

IconTriad ResolveIconPalette(const QString& key, const QColor& accent) {
    const QColor acc = accent.isValid() ? accent : QColor(QStringLiteral("#38BDF8"));
    if (key == QStringLiteral("folder") || key == QStringLiteral("plus_folder") ||
        key == QStringLiteral("cat_filesystem") || key == QStringLiteral("package_box")) {
        return {QColor(0xFB, 0xBF, 0x24), QColor(0xB4, 0x53, 0x09), QColor(0x38, 0xBD, 0xF8)};
    }
    if (key == QStringLiteral("cat_graphics") || key == QStringLiteral("tab_shaders") ||
        key == QStringLiteral("mods") || key == QStringLiteral("sec_addons") ||
        key == QStringLiteral("sec_graphics")) {
        return {QColor(0xA8, 0x55, 0xF7), QColor(0x4F, 0x46, 0xE5), QColor(0x34, 0xD3, 0x99)};
    }
    if (key == QStringLiteral("fps_meter") || key == QStringLiteral("frametime") ||
        key == QStringLiteral("speed_limit") || key == QStringLiteral("resolution_scale") ||
        key == QStringLiteral("sec_render")) {
        return {QColor(0x06, 0xB6, 0xD4), QColor(0x1D, 0x4E, 0xD8), QColor(0xFB, 0xBF, 0x24)};
    }
    if (key == QStringLiteral("shield_check") || key == QStringLiteral("checked") ||
        key == QStringLiteral("network_online") || key == QStringLiteral("cloud_sync")) {
        return {QColor(0x10, 0xB9, 0x81), QColor(0x04, 0x78, 0x57), QColor(0xFD, 0xE0, 0x47)};
    }
    if (key == QStringLiteral("cat_general") || key == QStringLiteral("customize_gear") ||
        key == QStringLiteral("sliders") || key == QStringLiteral("tab_ui")) {
        return {QColor(0x63, 0x66, 0xF1), QColor(0x47, 0x55, 0x69), QColor(0xFB, 0x71, 0x85)};
    }
    if (key == QStringLiteral("cat_cpu") || key == QStringLiteral("chip") ||
        key == QStringLiteral("ram_chip") || key == QStringLiteral("firmware") ||
        key == QStringLiteral("sec_system")) {
        return {QColor(0x84, 0xCC, 0x16), QColor(0x15, 0x80, 0x3D), QColor(0x38, 0xBD, 0xF8)};
    }
    if (key == QStringLiteral("lock") || key == QStringLiteral("key_lock") ||
        key == QStringLiteral("cat_debug") || key == QStringLiteral("warning_triangle")) {
        return {QColor(0xF5, 0x9E, 0x0B), QColor(0x1E, 0x3A, 0x8A), QColor(0xFD, 0xE0, 0x47)};
    }
    if (key == QStringLiteral("play") || key == QStringLiteral("cat_audio") ||
        key == QStringLiteral("volume_high") || key == QStringLiteral("volume_low")) {
        return {QColor(0xEC, 0x48, 0x99), QColor(0x7E, 0x22, 0xCE), QColor(0xFD, 0xE0, 0x47)};
    }
    if (key == QStringLiteral("failed") || key == QStringLiteral("trash_delete") ||
        key == QStringLiteral("stop") || key == QStringLiteral("volume_mute") ||
        key == QStringLiteral("vulkan")) {
        return {QColor(0xFB, 0x71, 0x85), QColor(0x47, 0x55, 0x69), QColor(0xDC, 0x26, 0x26)};
    }
    if (key == QStringLiteral("gamepad") || key == QStringLiteral("cat_controls") ||
        key == QStringLiteral("sec_controls") || key == QStringLiteral("sec_mode") ||
        key == QStringLiteral("docked") || key == QStringLiteral("handheld")) {
        return {QColor(0xA8, 0x55, 0xF7), QColor(0x33, 0x41, 0x55), QColor(0x38, 0xBD, 0xF8)};
    }
    if (key == QStringLiteral("terminal_log") || key == QStringLiteral("refresh") ||
        key == QStringLiteral("update_arrow") || key == QStringLiteral("download_arrow")) {
        return {QColor(0x22, 0xD3, 0xEE), QColor(0x05, 0x96, 0x69), QColor(0x38, 0xBD, 0xF8)};
    }
    if (key == QStringLiteral("cheats") || key == QStringLiteral("star_favorite") ||
        key == QStringLiteral("tab_amiibo") || key == QStringLiteral("upscale_filter")) {
        return {QColor(0xF4, 0x3F, 0x5E), QColor(0x7C, 0x3A, 0xED), QColor(0xFD, 0xE0, 0x47)};
    }
    if (key == QStringLiteral("cat_web") || key == QStringLiteral("translate_globe") ||
        key == QStringLiteral("search") || key == QStringLiteral("info_circle") ||
        key == QStringLiteral("sec_network")) {
        return {QColor(0x38, 0xBD, 0xF8), QColor(0x03, 0x69, 0xA1), QColor(0x34, 0xD3, 0x99)};
    }
    return {acc, QColor(0x1D, 0x4E, 0xD8), QColor(0xFB, 0xBF, 0x24)};
}

void DrawPrismPackShell(QPainter& p, int pack, const IconTriad& pal,
                        double& glyph_target_span, double& glyph_center_y) {
    glyph_target_span = 13.6;
    glyph_center_y = 12.0;
    const QColor& c1 = pal.c1;
    const QColor& c2 = pal.c2;
    const QColor& c3 = pal.c3;
    p.save();
    p.setPen(Qt::NoPen);

    if (pack == 1) { // isometric_diorama_3d
        glyph_target_span = 11.4;
        glyph_center_y = 9.8;
        p.setBrush(QColor(2, 6, 23, 140));
        p.drawPolygon(QPolygonF{{12, 17.2}, {22.4, 20.2}, {12, 23.2}, {1.6, 20.2}});
        QLinearGradient gt(1.6, 10.8, 22.4, 20.4);
        gt.setColorAt(0.0, QColor(0x33, 0x41, 0x55));
        gt.setColorAt(1.0, QColor(0x17, 0x20, 0x33));
        p.setBrush(gt);
        p.setPen(QPen(c1, 0.6));
        p.drawPolygon(QPolygonF{{12, 10.8}, {22.4, 15.6}, {12, 20.4}, {1.6, 15.6}});
        p.setPen(Qt::NoPen);
        QLinearGradient gl(1.6, 15.6, 1.6, 22.8);
        gl.setColorAt(0.0, c1);
        gl.setColorAt(1.0, c2);
        p.setBrush(gl);
        p.drawPolygon(QPolygonF{{1.6, 15.6}, {12, 20.4}, {12, 22.8}, {1.6, 18}});
        QLinearGradient gr(12, 15.6, 22.4, 22.8);
        gr.setColorAt(0.0, c2);
        gr.setColorAt(1.0, QColor(0x09, 0x0D, 0x16));
        p.setBrush(gr);
        p.drawPolygon(QPolygonF{{22.4, 15.6}, {12, 20.4}, {12, 22.8}, {22.4, 18}});
        p.setBrush(QColor(2, 6, 23, 118));
        p.drawEllipse(QPointF(12, 15.8), 6.2, 2.4);
        p.setBrush(QColor(9, 13, 28, 178));
        p.setPen(QPen(WithAlpha(c1, 0.55), 0.45));
        p.drawEllipse(QPointF(12, 9.8), 6.8, 6.8);
    } else if (pack == 2) { // candy_lacquer_studio
        glyph_target_span = 13.2;
        glyph_center_y = 11.2;
        p.setBrush(QColor(2, 6, 23, 148));
        p.drawRoundedRect(QRectF(1.5, 2.8, 21.0, 20.0), 4.8, 4.8);
        p.setBrush(c2);
        p.drawRoundedRect(QRectF(1.5, 2.2, 21.0, 20.0), 4.8, 4.8);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(1.5, 1.2, 21.0, 20.0), 4.8, 4.8);
        p.save();
        p.setClipPath(clip);
        QLinearGradient bg(12.0, 1.2, 12.0, 21.2);
        bg.setColorAt(0.0, c1);
        bg.setColorAt(1.0, c2);
        p.setBrush(bg);
        p.drawRect(QRectF(1.5, 1.2, 21.0, 20.0));
        p.setBrush(QColor(2, 6, 23, 72));
        p.drawRect(QRectF(1.5, 1.2, 21.0, 20.0));
        p.setBrush(WithAlpha(c3, 0.28));
        p.drawEllipse(QPointF(12.0, 20.2), 10.5, 5.0);
        p.setBrush(QColor(255, 255, 255, 76));
        p.drawEllipse(QPointF(12.0, 2.8), 10.5, 4.8);
        p.setBrush(QColor(2, 6, 23, 112));
        p.drawEllipse(QPointF(12.0, 11.2), 7.4, 7.4);
        p.restore();
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(255, 255, 255, 168), 0.72));
        p.drawRoundedRect(QRectF(1.7, 1.4, 20.6, 19.6), 4.6, 4.6);
    } else if (pack == 3) { // stained_glass_facets
        glyph_target_span = 13.0;
        glyph_center_y = 12.0;
        p.setBrush(QColor(0x0B, 0x10, 0x1E));
        p.setPen(QPen(QColor(0x64, 0x74, 0x8B), 0.8));
        p.drawRoundedRect(QRectF(1.25, 1.25, 21.5, 21.5), 4.2, 4.2);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(2.2, 2.2, 19.6, 19.6), 3.4, 3.4);
        p.save();
        p.setClipPath(clip);
        p.setPen(Qt::NoPen);
        // Strictly mirrored left/right and top/bottom crystal facets around (12, 12)
        p.setBrush(c1); p.drawPolygon(QPolygonF{{2,2},{12,2},{12,12},{2,12}});
        p.setBrush(c2); p.drawPolygon(QPolygonF{{12,2},{22,2},{22,12},{12,12}});
        p.setBrush(c2); p.drawPolygon(QPolygonF{{2,12},{12,12},{12,22},{2,22}});
        p.setBrush(c1); p.drawPolygon(QPolygonF{{12,12},{22,12},{22,22},{12,22}});
        p.setBrush(WithAlpha(c3, 0.88)); p.drawPolygon(QPolygonF{{12,2},{22,12},{12,22},{2,12}});
        p.setBrush(QColor(255, 255, 255, 28)); p.drawPolygon(QPolygonF{{12,2},{22,12},{12,12},{2,12}});
        p.setPen(QPen(QColor(9, 13, 22, 150), 0.65));
        p.drawLine(QPointF(12, 2), QPointF(12, 22));
        p.drawLine(QPointF(2, 12), QPointF(22, 12));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(5, 8, 20, 138));
        p.drawEllipse(QPointF(12.0, 12.0), 7.5, 7.5);
        p.restore();
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(255, 255, 255, 130), 0.6));
        p.drawRoundedRect(QRectF(2.2, 2.2, 19.6, 19.6), 3.4, 3.4);
    } else if (pack == 4) { // cyber_hologram_tube
        glyph_target_span = 13.2;
        glyph_center_y = 12.0;
        QLinearGradient bg(12.0, 1.25, 12.0, 22.75);
        bg.setColorAt(0.0, QColor(0x0B, 0x11, 0x22));
        bg.setColorAt(1.0, QColor(0x03, 0x05, 0x0C));
        p.setBrush(bg);
        p.setPen(QPen(WithAlpha(c1, 0.74), 0.8));
        p.drawRoundedRect(QRectF(1.25, 1.25, 21.5, 21.5), 3.4, 3.4);
        QRadialGradient gl(12.0, 12.0, 8.2);
        gl.setColorAt(0.0, WithAlpha(c1, 0.34));
        gl.setColorAt(1.0, Qt::transparent);
        p.setPen(Qt::NoPen);
        p.setBrush(gl);
        p.drawEllipse(QPointF(12.0, 12.0), 8.2, 8.2);
        p.setPen(QPen(c3, 1.05, Qt::SolidLine, Qt::SquareCap));
        p.drawLine(QPointF(3.1, 6.0), QPointF(3.1, 3.1)); p.drawLine(QPointF(3.1, 3.1), QPointF(6.0, 3.1));
        p.drawLine(QPointF(18.0, 3.1), QPointF(20.9, 3.1)); p.drawLine(QPointF(20.9, 3.1), QPointF(20.9, 6.0));
        p.drawLine(QPointF(20.9, 18.0), QPointF(20.9, 20.9)); p.drawLine(QPointF(20.9, 20.9), QPointF(18.0, 20.9));
        p.drawLine(QPointF(6.0, 20.9), QPointF(3.1, 20.9)); p.drawLine(QPointF(3.1, 20.9), QPointF(3.1, 18.0));
    } else if (pack == 5) { // tactile_clay_soft3d
        glyph_target_span = 13.0;
        glyph_center_y = 12.0;
        p.setBrush(QColor(2, 6, 23, 108));
        p.drawRoundedRect(QRectF(1.5, 2.5, 21.0, 20.6), 6.0, 6.0);
        QRadialGradient cl(12.0, 8.0, 16.0);
        cl.setColorAt(0.0, QColor(0xEF, 0xF6, 0xFF));
        cl.setColorAt(0.32, c1);
        cl.setColorAt(1.0, c2);
        p.setBrush(cl);
        p.drawRoundedRect(QRectF(1.5, 1.5, 21.0, 21.0), 6.0, 6.0);
        p.setBrush(QColor(2, 6, 23, 108));
        p.drawEllipse(QPointF(12.0, 12.0), 7.5, 7.5);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(255, 255, 255, 96), 0.85));
        p.drawRoundedRect(QRectF(2.1, 2.1, 19.8, 19.8), 5.3, 5.3);
    } else if (pack == 6) { // horology_microgear
        glyph_target_span = 11.6;
        glyph_center_y = 12.0;
        p.setBrush(QColor(2, 6, 23, 152));
        p.drawEllipse(QPointF(12.0, 12.6), 10.6, 10.6);
        QLinearGradient rg(1.4, 1.4, 22.6, 22.6);
        rg.setColorAt(0.0, QColor(0xFD, 0xE6, 0xC4));
        rg.setColorAt(1.0, QColor(0x7C, 0x3F, 0x21));
        p.setBrush(rg);
        p.drawEllipse(QPointF(12.0, 12.0), 10.6, 10.6);
        QRadialGradient dl(12.0, 10.0, 11.0);
        dl.setColorAt(0.0, c2);
        dl.setColorAt(0.68, QColor(0x0D, 0x14, 0x26));
        dl.setColorAt(1.0, QColor(0x04, 0x07, 0x0F));
        p.setBrush(dl);
        p.setPen(QPen(QColor(0xFE, 0xF0, 0x8A), 0.38));
        p.drawEllipse(QPointF(12.0, 12.0), 9.2, 9.2);
        for (int i = 0; i < 12; ++i) {
            const double rad = i * 30.0 * kPi / 180.0;
            const double sx = 12.0 + std::sin(rad) * 9.0;
            const double sy = 12.0 - std::cos(rad) * 9.0;
            const double ln = (i % 3 == 0) ? 1.7 : 0.95;
            p.setPen(QPen(i % 3 == 0 ? QColor(0xFD, 0xE6, 0x8A) : QColor(0x94, 0xA3, 0xB8),
                          i % 3 == 0 ? 0.85 : 0.45));
            p.drawLine(QPointF(sx, sy), QPointF(12.0 + std::sin(rad) * (9.0 - ln), 12.0 - std::cos(rad) * (9.0 - ln)));
        }
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0xFB, 0x71, 0x85));
        p.drawEllipse(QPointF(12.0, 5.2), 0.62, 0.62);
        p.drawEllipse(QPointF(12.0, 18.8), 0.62, 0.62);
    } else if (pack == 7) { // obsidian_plasma_core
        glyph_target_span = 13.0;
        glyph_center_y = 12.0;
        const QPolygonF oct{{5.6,1.4},{18.4,1.4},{22.6,5.6},{22.6,18.4},{18.4,22.6},{5.6,22.6},{1.4,18.4},{1.4,5.6}};
        const QPolygonF oct_in{{6.8,3.4},{17.2,3.4},{20.6,6.8},{20.6,17.2},{17.2,20.6},{6.8,20.6},{3.4,17.2},{3.4,6.8}};
        QLinearGradient ob(12.0, 1.4, 12.0, 22.6);
        ob.setColorAt(0.0, QColor(0x27, 0x2E, 0x40));
        ob.setColorAt(1.0, QColor(0x05, 0x07, 0x0C));
        p.setBrush(ob);
        p.setPen(QPen(c1, 0.85));
        p.drawPolygon(oct);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x07, 0x0A, 0x12));
        p.drawPolygon(oct_in);
        QRadialGradient pl(12.0, 12.0, 8.2);
        pl.setColorAt(0.0, QColor(255, 255, 255, 115));
        pl.setColorAt(0.30, WithAlpha(c1, 0.72));
        pl.setColorAt(0.64, WithAlpha(c3, 0.50));
        pl.setColorAt(1.0, Qt::transparent);
        p.setBrush(pl);
        p.drawEllipse(QPointF(12.0, 12.0), 8.2, 8.2);
        p.setBrush(QColor(5, 8, 20, 122));
        p.drawEllipse(QPointF(12.0, 12.0), 6.9, 6.9);
    } else { // pack 0: prism_crystal_3d (default, strictly symmetric)
        glyph_target_span = 13.6;
        glyph_center_y = 12.0;
        QPainterPath clip;
        clip.addRoundedRect(QRectF(1.0, 1.0, 22.0, 22.0), 4.5, 4.5);
        p.save();
        p.setClipPath(clip);
        QLinearGradient pb(12.0, 1.0, 12.0, 23.0);
        pb.setColorAt(0.0, QColor((c1.red() + 0x1E) / 2, (c1.green() + 0x29) / 2, (c1.blue() + 0x3B) / 2));
        pb.setColorAt(1.0, QColor(0x09, 0x0F, 0x20));
        p.setBrush(pb);
        p.drawRect(QRectF(1.0, 1.0, 22.0, 22.0));
        QRadialGradient halo(12.0, 12.0, 9.6);
        halo.setColorAt(0.0, WithAlpha(c1, 0.34));
        halo.setColorAt(0.65, WithAlpha(c3, 0.14));
        halo.setColorAt(1.0, Qt::transparent);
        p.setBrush(halo);
        p.drawEllipse(QPointF(12.0, 12.0), 9.6, 9.6);
        p.setBrush(QColor(255, 255, 255, 24));
        p.drawRect(QRectF(1.0, 1.0, 22.0, 11.0));
        p.setBrush(QColor(5, 8, 20, 105));
        p.drawEllipse(QPointF(12.0, 12.0), 7.8, 7.8);
        p.restore();
        QLinearGradient pr(12.0, 1.25, 12.0, 22.75);
        pr.setColorAt(0.0, QColor(255, 255, 255, 225));
        pr.setColorAt(1.0, c3);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(pr, 0.95));
        p.drawRoundedRect(QRectF(1.25, 1.25, 21.5, 21.5), 4.3, 4.3);
        p.setPen(QPen(QColor(255, 255, 255, 210), 0.65, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(6.5, 2.0), QPointF(17.5, 2.0));
    }
    p.restore();
}

void RenderSvgToPainter(QPainter& p, const QByteArray& raw_svg, const QRectF& target_rect,
                        const QColor& accent, const QString& key = QString()) {
    if (raw_svg.isEmpty()) {
        return;
    }
    QByteArray svg_data = raw_svg;
    if (svg_data.contains("{{ACCENT}}")) {
        const QString hex = accent.isValid() ? accent.name(QColor::HexRgb) : QStringLiteral("#38BDF8");
        svg_data.replace("{{ACCENT}}", hex.toUtf8());
    }
    const int icon_pack = std::clamp(UISettings::values.icon_pack.GetValue(), 0, 7);
    const bool is_light = !UISettings::IsDarkTheme();
    const bool draw_shell = !key.isEmpty() && !IsFramelessChromeKey(key);
    auto remap_pairs = [&](std::initializer_list<std::pair<const char*, const char*>> map) {
        for (const auto& [src, dst] : map) {
            if (svg_data.contains(src)) { svg_data.replace(src, dst); }
        }
    };
    if (icon_pack == 1) {
        // Pack 1: Isometric Diorama 3D (architectural cobalt/emerald/amber/slate)
        remap_pairs({
            {"#c084fc", "#4f46e5"}, {"#C084FC", "#4f46e5"}, {"#8b5cf6", "#3b82f6"}, {"#8B5CF6", "#3b82f6"},
            {"#38bdf8", "#0ea5e9"}, {"#38BDF8", "#0ea5e9"}, {"#22d3ee", "#14b8a6"}, {"#22D3EE", "#14b8a6"},
            {"#34d399", "#10b981"}, {"#34D399", "#10b981"}, {"#fbbf24", "#f59e0b"}, {"#FBBF24", "#f59e0b"},
            {"#f472b6", "#f97316"}, {"#F472B6", "#f97316"}, {"#fb7185", "#ef4444"}, {"#FB7185", "#ef4444"},
        });
    } else if (icon_pack == 2) {
        // Pack 2: Candy Lacquer Studio (glossy cherry/sky/mint/butterscotch)
        remap_pairs({
            {"#c084fc", "#e879f9"}, {"#C084FC", "#e879f9"}, {"#8b5cf6", "#d946ef"}, {"#8B5CF6", "#d946ef"},
            {"#818cf8", "#38bdf8"}, {"#818CF8", "#38bdf8"}, {"#22d3ee", "#2dd4bf"}, {"#22D3EE", "#2dd4bf"},
            {"#34d399", "#4ade80"}, {"#34D399", "#4ade80"}, {"#fbbf24", "#facc15"}, {"#FBBF24", "#facc15"},
            {"#f472b6", "#fb7185"}, {"#F472B6", "#fb7185"}, {"#60a5fa", "#38bdf8"}, {"#60A5FA", "#38bdf8"},
        });
    } else if (icon_pack == 3) {
        // Pack 3: Stained Glass Facets (cathedral ruby/sapphire/amethyst/emerald)
        remap_pairs({
            {"#fbbf24", "#818cf8"}, {"#FBBF24", "#818cf8"}, {"#f59e0b", "#6366f1"}, {"#F59E0B", "#6366f1"},
            {"#fb923c", "#60a5fa"}, {"#FB923C", "#60a5fa"}, {"#f472b6", "#c084fc"}, {"#F472B6", "#c084fc"},
            {"#fb7185", "#ec4899"}, {"#FB7185", "#ec4899"}, {"#34d399", "#2dd4bf"}, {"#34D399", "#2dd4bf"},
            {"#10b981", "#0d9488"}, {"#10B981", "#0d9488"}, {"#a3e635", "#38bdf8"}, {"#A3E635", "#38bdf8"},
        });
    } else if (icon_pack == 4) {
        // Pack 4: Cyber Hologram Tube (electric cyan/magenta/lime/yellow)
        remap_pairs({
            {"#c084fc", "#a855f7"}, {"#C084FC", "#a855f7"}, {"#8b5cf6", "#a855f7"}, {"#8B5CF6", "#a855f7"},
            {"#818cf8", "#00f0ff"}, {"#818CF8", "#00f0ff"}, {"#38bdf8", "#00f0ff"}, {"#38BDF8", "#00f0ff"},
            {"#22d3ee", "#00f0ff"}, {"#22D3EE", "#00f0ff"}, {"#06b6d4", "#00f0ff"}, {"#06B6D4", "#00f0ff"},
            {"#34d399", "#39ff14"}, {"#34D399", "#39ff14"}, {"#10b981", "#39ff14"}, {"#10B981", "#39ff14"},
            {"#fbbf24", "#fcee0a"}, {"#FBBF24", "#fcee0a"}, {"#f59e0b", "#fcee0a"}, {"#F59E0B", "#fcee0a"},
            {"#f472b6", "#ff2a85"}, {"#F472B6", "#ff2a85"}, {"#fb7185", "#ff2a85"}, {"#FB7185", "#ff2a85"},
        });
    } else if (icon_pack == 5) {
        // Pack 5: Tactile Clay Soft 3D (pastel coral/lavender/sage/peach)
        remap_pairs({
            {"#c084fc", "#d8b4fe"}, {"#C084FC", "#d8b4fe"}, {"#8b5cf6", "#c4b5fd"}, {"#8B5CF6", "#c4b5fd"},
            {"#38bdf8", "#7dd3fc"}, {"#38BDF8", "#7dd3fc"}, {"#22d3ee", "#67e8f9"}, {"#22D3EE", "#67e8f9"},
            {"#34d399", "#86efac"}, {"#34D399", "#86efac"}, {"#10b981", "#6ee7b7"}, {"#10B981", "#6ee7b7"},
            {"#fbbf24", "#fcd34d"}, {"#FBBF24", "#fcd34d"}, {"#f472b6", "#f9a8d4"}, {"#F472B6", "#f9a8d4"},
        });
    } else if (icon_pack == 6) {
        // Pack 6: Horology Microgear (antique brass/champagne gold/copper)
        remap_pairs({
            {"#c084fc", "#d4af37"}, {"#C084FC", "#d4af37"}, {"#8b5cf6", "#f59e0b"}, {"#8B5CF6", "#f59e0b"},
            {"#818cf8", "#d4af37"}, {"#818CF8", "#d4af37"}, {"#38bdf8", "#fbbf24"}, {"#38BDF8", "#fbbf24"},
            {"#22d3ee", "#eab308"}, {"#22D3EE", "#eab308"}, {"#06b6d4", "#f59e0b"}, {"#06B6D4", "#f59e0b"},
            {"#34d399", "#d97706"}, {"#34D399", "#d97706"}, {"#10b981", "#b45309"}, {"#10B981", "#b45309"},
            {"#60a5fa", "#fbbf24"}, {"#60A5FA", "#fbbf24"}, {"#f472b6", "#b45309"}, {"#F472B6", "#b45309"},
        });
    } else if (icon_pack == 7) {
        // Pack 7: Obsidian Plasma Core (plasma cyan/violet/crimson on obsidian)
        remap_pairs({
            {"#c084fc", "#9333ea"}, {"#C084FC", "#9333ea"}, {"#8b5cf6", "#7c3aed"}, {"#8B5CF6", "#7c3aed"},
            {"#38bdf8", "#06b6d4"}, {"#38BDF8", "#06b6d4"}, {"#22d3ee", "#00d4ff"}, {"#22D3EE", "#00d4ff"},
            {"#34d399", "#10b981"}, {"#34D399", "#10b981"}, {"#fbbf24", "#ec4899"}, {"#FBBF24", "#ec4899"},
            {"#f472b6", "#e11d48"}, {"#F472B6", "#e11d48"}, {"#60a5fa", "#6366f1"}, {"#60A5FA", "#6366f1"},
        });
    }
    // Law 61 DAY theme WCAG AA >= 4.5:1 multi-color icon contrast remapping (--ico-*)
    if (is_light && !draw_shell) {
        static constexpr std::pair<const char*, const char*> kDayIconMap[] = {
            {"#c084fc", "#6d28d9"}, {"#C084FC", "#6d28d9"},
            {"#818cf8", "#4338ca"}, {"#818CF8", "#4338ca"},
            {"#38bdf8", "#0369a1"}, {"#38BDF8", "#0369a1"},
            {"#22d3ee", "#0e7490"}, {"#22D3EE", "#0e7490"},
            {"#2dd4bf", "#0f766e"}, {"#2DD4BF", "#0f766e"},
            {"#34d399", "#047857"}, {"#34D399", "#047857"},
            {"#a3e635", "#3f6212"}, {"#A3E635", "#3f6212"},
            {"#fbbf24", "#b45309"}, {"#FBBF24", "#b45309"},
            {"#fb923c", "#c2410c"}, {"#FB923C", "#c2410c"},
            {"#fb7185", "#be123c"}, {"#FB7185", "#be123c"},
            {"#fda4af", "#be123c"}, {"#FDA4AF", "#be123c"},
            {"#f472b6", "#be185d"}, {"#F472B6", "#be185d"},
            {"#00f0ff", "#0e7490"}, {"#39ff14", "#15803d"},
            {"#fcee0a", "#a16207"}, {"#ff2a85", "#be123c"},
            {"#d4af37", "#92400e"}, {"#f59e0b", "#b45309"},
            {"#d8b4fe", "#6d28d9"}, {"#c4b5fd", "#6d28d9"},
            {"#7dd3fc", "#0369a1"}, {"#67e8f9", "#0e7490"},
            {"#86efac", "#047857"}, {"#6ee7b7", "#047857"},
            {"#fcd34d", "#b45309"}, {"#f9a8d4", "#be185d"},
            {"#4ade80", "#047857"}, {"#facc15", "#a16207"},
            {"#e879f9", "#86198f"}, {"#eab308", "#a16207"},
            {"#00d4ff", "#0e7490"}, {"#06b6d4", "#0e7490"},
            {"#10b981", "#047857"}, {"#d97706", "#b45309"},
        };
        for (const auto& [dark_hex, day_hex] : kDayIconMap) {
            if (svg_data.contains(dark_hex)) {
                svg_data.replace(dark_hex, day_hex);
            }
        }
    }

    QXmlStreamReader xml(svg_data);
    double vb_x = 0.0, vb_y = 0.0, vb_w = 24.0, vb_h = 24.0;
    std::vector<ParsedShape> shapes;
    QRectF content_bounds;

    // Pass 1: parse all SVG shapes and compute exact union bounding box (including half stroke width)
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement()) {
            continue;
        }
        const auto name = xml.name();
        const auto attrs = xml.attributes();

        if (name == QStringLiteral("svg")) {
            const QString vb = attrs.value(QStringLiteral("viewBox")).toString();
            if (!vb.isEmpty()) {
                int pos = 0;
                ParseNextNumber(vb, pos, vb_x);
                ParseNextNumber(vb, pos, vb_y);
                ParseNextNumber(vb, pos, vb_w);
                ParseNextNumber(vb, pos, vb_h);
            }
            if (vb_w <= 0.0) vb_w = 24.0;
            if (vb_h <= 0.0) vb_h = 24.0;
            continue;
        }

        QPainterPath path;
        bool valid_shape = true;
        if (name == QStringLiteral("path")) {
            path = ParseSvgPathData(attrs.value(QStringLiteral("d")).toString());
        } else if (name == QStringLiteral("rect")) {
            const double x = attrs.value(QStringLiteral("x")).toDouble();
            const double y = attrs.value(QStringLiteral("y")).toDouble();
            const double w = attrs.value(QStringLiteral("width")).toDouble();
            const double h = attrs.value(QStringLiteral("height")).toDouble();
            const double rx = attrs.value(QStringLiteral("rx")).toDouble();
            const double ry = attrs.hasAttribute(QStringLiteral("ry"))
                                  ? attrs.value(QStringLiteral("ry")).toDouble()
                                  : rx;
            if (rx > 0.0 || ry > 0.0) {
                path.addRoundedRect(QRectF(x, y, w, h), rx, ry);
            } else {
                path.addRect(QRectF(x, y, w, h));
            }
        } else if (name == QStringLiteral("circle")) {
            const double cx = attrs.value(QStringLiteral("cx")).toDouble();
            const double cy = attrs.value(QStringLiteral("cy")).toDouble();
            const double r = attrs.value(QStringLiteral("r")).toDouble();
            path.addEllipse(QPointF(cx, cy), r, r);
        } else if (name == QStringLiteral("ellipse")) {
            const double cx = attrs.value(QStringLiteral("cx")).toDouble();
            const double cy = attrs.value(QStringLiteral("cy")).toDouble();
            const double rx = attrs.value(QStringLiteral("rx")).toDouble();
            const double ry = attrs.value(QStringLiteral("ry")).toDouble();
            path.addEllipse(QPointF(cx, cy), rx, ry);
        } else if (name == QStringLiteral("line")) {
            path.moveTo(attrs.value(QStringLiteral("x1")).toDouble(),
                        attrs.value(QStringLiteral("y1")).toDouble());
            path.lineTo(attrs.value(QStringLiteral("x2")).toDouble(),
                        attrs.value(QStringLiteral("y2")).toDouble());
        } else if (name == QStringLiteral("polygon")) {
            path.addPolygon(ParsePoints(attrs.value(QStringLiteral("points")).toString()));
            path.closeSubpath();
        } else if (name == QStringLiteral("polyline")) {
            path.addPolygon(ParsePoints(attrs.value(QStringLiteral("points")).toString()));
        } else {
            valid_shape = false;
        }
        if (!valid_shape || path.isEmpty()) {
            continue;
        }
        QBrush brush;
        QPen pen;
        BuildStyle(attrs, brush, pen);
        const double pad = (pen.style() != Qt::NoPen) ? pen.widthF() * 0.5 : 0.0;
        const QRectF sb = path.boundingRect().adjusted(-pad, -pad, pad, pad);
        content_bounds = content_bounds.isEmpty() ? sb : content_bounds.united(sb);
        shapes.push_back(ParsedShape{std::move(path), std::move(brush), std::move(pen)});
    }

    // Pass 2: render symmetric shell + mathematically 2D-centered glyph
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const double scale = std::min(target_rect.width() / vb_w, target_rect.height() / vb_h);
    const double ox = target_rect.x() + (target_rect.width() - vb_w * scale) * 0.5;
    const double oy = target_rect.y() + (target_rect.height() - vb_h * scale) * 0.5;
    p.translate(ox - vb_x * scale, oy - vb_y * scale);
    p.scale(scale, scale);

    double glyph_target_span = 18.0;
    double glyph_center_y = 12.0;
    if (draw_shell) {
        DrawPrismPackShell(p, icon_pack, ResolveIconPalette(key, accent),
                           glyph_target_span, glyph_center_y);
    }

    if (!content_bounds.isEmpty()) {
        const double max_dim = std::max(content_bounds.width(), content_bounds.height());
        const double fit = (max_dim > 1e-4) ? std::clamp(glyph_target_span / max_dim, 0.45, 1.35) : 1.0;
        const double optical_dx = (key == QStringLiteral("play")) ? 0.45 : 0.0;
        p.translate(12.0 + optical_dx, glyph_center_y);
        p.scale(fit, fit);
        p.translate(-content_bounds.center().x(), -content_bounds.center().y());
    }

    for (const auto& s : shapes) {
        p.setBrush(s.brush);
        p.setPen(s.pen);
        p.drawPath(s.path);
    }
    p.restore();
}

qreal ResolveDpr(qreal requested) {
    if (requested > 0.0) {
        return requested;
    }
    if (const QScreen* screen = QApplication::primaryScreen()) {
        return std::max<qreal>(1.0, screen->devicePixelRatio());
    }
    return 1.0;
}

QPixmap RenderCachedPixmap(const QString& key, const QSize& logical_size, qreal dpr,
                           QIcon::Mode mode, const QColor& accent) {
    const int lw = std::max(1, logical_size.width());
    const int lh = std::max(1, logical_size.height());
    const qreal eff_dpr = ResolveDpr(dpr);
    const int dpr_i = static_cast<int>(std::lround(eff_dpr * 100.0));
    const int pack = std::clamp(UISettings::values.icon_pack.GetValue(), 0, 7);
    const int is_light = UISettings::IsDarkTheme() ? 0 : 1;
    const QString cache_key = QStringLiteral("storm_svg_%1_p%2_l%3_%4x%5_%6_%7_%8")
                                  .arg(key)
                                  .arg(pack)
                                  .arg(is_light)
                                  .arg(lw)
                                  .arg(lh)
                                  .arg(dpr_i)
                                  .arg(static_cast<int>(mode))
                                  .arg(accent.isValid() ? accent.name(QColor::HexArgb) : QStringLiteral("none"));

    QPixmap pm;
    if (QPixmapCache::find(cache_key, &pm)) {
        return pm;
    }

    const int pw = std::max(1, static_cast<int>(std::lround(lw * eff_dpr)));
    const int ph = std::max(1, static_cast<int>(std::lround(lh * eff_dpr)));
    pm = QPixmap(pw, ph);
    pm.setDevicePixelRatio(eff_dpr);
    pm.fill(Qt::transparent);

    const QByteArray svg_bytes = LoadSvgBytes(key);
    {
        QPainter painter(&pm);
        if (mode == QIcon::Disabled) {
            painter.setOpacity(0.42);
        }
        RenderSvgToPainter(painter, svg_bytes, QRectF(0.0, 0.0, lw, lh), accent, key);
    }

    QPixmapCache::insert(cache_key, pm);
    return pm;
}

class StormSvgIconEngine final : public QIconEngine {
public:
    StormSvgIconEngine(QString key, int default_size, QColor accent)
        : m_key(std::move(key)), m_default_size(default_size), m_accent(accent) {}

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State) override {
        if (!painter || rect.isEmpty()) {
            return;
        }
        const qreal dpr = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        const QPixmap pm = RenderCachedPixmap(m_key, rect.size(), dpr, mode, m_accent);
        painter->drawPixmap(rect, pm);
    }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        return scaledPixmap(size, mode, state, ResolveDpr(0.0));
    }

    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State, qreal scale) override {
        const QSize sz = size.isValid() ? size : QSize(m_default_size, m_default_size);
        return RenderCachedPixmap(m_key, sz, scale, mode, m_accent);
    }

    QSize actualSize(const QSize& size, QIcon::Mode, QIcon::State) override {
        return size.isValid() ? size : QSize(m_default_size, m_default_size);
    }

    QIconEngine* clone() const override {
        return new StormSvgIconEngine(m_key, m_default_size, m_accent);
    }

private:
    QString m_key;
    int m_default_size;
    QColor m_accent;
};

} // namespace

QString KeyFor(IconId id) {
    switch (id) {
    case IconId::SecControls:       return QStringLiteral("sec_controls");
    case IconId::SecAddons:         return QStringLiteral("sec_addons");
    case IconId::SecRender:         return QStringLiteral("sec_render");
    case IconId::SecGraphics:       return QStringLiteral("sec_graphics");
    case IconId::SecAstc:           return QStringLiteral("sec_astc");
    case IconId::SecMode:           return QStringLiteral("sec_mode");
    case IconId::SecSystem:         return QStringLiteral("sec_system");
    case IconId::SecNetwork:        return QStringLiteral("sec_network");
    case IconId::Gamepad:           return QStringLiteral("gamepad");
    case IconId::Mods:              return QStringLiteral("mods");
    case IconId::Cheats:            return QStringLiteral("cheats");
    case IconId::Vulkan:            return QStringLiteral("vulkan");
    case IconId::OpenGL:            return QStringLiteral("opengl");
    case IconId::GpuAccuracy:       return QStringLiteral("gpu_accuracy");
    case IconId::UpscaleFilter:     return QStringLiteral("upscale_filter");
    case IconId::ResolutionScale:   return QStringLiteral("resolution_scale");
    case IconId::AntiAliasing:      return QStringLiteral("antialiasing");
    case IconId::AstcDecode:        return QStringLiteral("astc_decode");
    case IconId::AstcRecompress:    return QStringLiteral("astc_recompress");
    case IconId::Docked:            return QStringLiteral("docked");
    case IconId::Handheld:          return QStringLiteral("handheld");
    case IconId::SpeedLimit:        return QStringLiteral("speed_limit");
    case IconId::VolumeHigh:        return QStringLiteral("volume_high");
    case IconId::VolumeLow:         return QStringLiteral("volume_low");
    case IconId::VolumeMute:        return QStringLiteral("volume_mute");
    case IconId::Firmware:          return QStringLiteral("firmware");
    case IconId::NetworkOnline:     return QStringLiteral("network_online");
    case IconId::NetworkOffline:    return QStringLiteral("network_offline");
    case IconId::FpsMeter:          return QStringLiteral("fps_meter");
    case IconId::Frametime:         return QStringLiteral("frametime");
    case IconId::RamChip:           return QStringLiteral("ram_chip");
    case IconId::CustomizeGear:     return QStringLiteral("customize_gear");
    case IconId::Refresh:           return QStringLiteral("refresh");
    case IconId::MouseCursor:       return QStringLiteral("mouse_cursor");
    case IconId::CatGeneral:        return QStringLiteral("cat_general");
    case IconId::CatSystem:         return QStringLiteral("cat_system");
    case IconId::CatCpu:            return QStringLiteral("cat_cpu");
    case IconId::CatGraphics:       return QStringLiteral("cat_graphics");
    case IconId::CatAudio:          return QStringLiteral("cat_audio");
    case IconId::CatControls:       return QStringLiteral("cat_controls");
    case IconId::CatFilesystem:     return QStringLiteral("cat_filesystem");
    case IconId::CatWeb:            return QStringLiteral("cat_web");
    case IconId::CatDebug:          return QStringLiteral("cat_debug");
    case IconId::TabHotkeys:        return QStringLiteral("tab_hotkeys");
    case IconId::TabUi:             return QStringLiteral("tab_ui");
    case IconId::TabAdvanced:       return QStringLiteral("tab_advanced");
    case IconId::TabProfiles:       return QStringLiteral("tab_profiles");
    case IconId::TabShaders:        return QStringLiteral("tab_shaders");
    case IconId::TabAmiibo:         return QStringLiteral("tab_amiibo");
    case IconId::Checked:           return QStringLiteral("checked");
    case IconId::Failed:            return QStringLiteral("failed");
    case IconId::NoAvatar:          return QStringLiteral("no_avatar");
    case IconId::PlusFolder:        return QStringLiteral("plus_folder");
    case IconId::Lock:              return QStringLiteral("lock");
    case IconId::Chip:              return QStringLiteral("chip");
    case IconId::Search:            return QStringLiteral("search");
    case IconId::ClearClose:        return QStringLiteral("clear_close");
    case IconId::ViewList:          return QStringLiteral("view_list");
    case IconId::ViewGrid:          return QStringLiteral("view_grid");
    case IconId::TranslateGlobe:    return QStringLiteral("translate_globe");
    case IconId::BoltLightning:     return QStringLiteral("bolt_lightning");
    case IconId::TagLabel:          return QStringLiteral("tag_label");
    case IconId::PublisherBuilding: return QStringLiteral("publisher_building");
    case IconId::PackageBox:        return QStringLiteral("package_box");
    case IconId::UpdateArrow:       return QStringLiteral("update_arrow");
    case IconId::Play:              return QStringLiteral("play");
    case IconId::Pause:             return QStringLiteral("pause");
    case IconId::Stop:              return QStringLiteral("stop");
    case IconId::Folder:            return QStringLiteral("folder");
    case IconId::SaveDisk:          return QStringLiteral("save_disk");
    case IconId::CloudSync:         return QStringLiteral("cloud_sync");
    case IconId::ShieldCheck:       return QStringLiteral("shield_check");
    case IconId::DownloadArrow:     return QStringLiteral("download_arrow");
    case IconId::TrashDelete:       return QStringLiteral("trash_delete");
    case IconId::InfoCircle:        return QStringLiteral("info_circle");
    case IconId::WarningTriangle:   return QStringLiteral("warning_triangle");
    case IconId::StarFavorite:      return QStringLiteral("star_favorite");
    case IconId::KeyLock:           return QStringLiteral("key_lock");
    case IconId::Camera:            return QStringLiteral("camera");
    case IconId::TerminalLog:       return QStringLiteral("terminal_log");
    case IconId::Sliders:           return QStringLiteral("sliders");
    case IconId::ArrowDown:         return QStringLiteral("arrow_down");
    case IconId::ArrowUp:           return QStringLiteral("arrow_up");
    }
    return QStringLiteral("info_circle");
}

QIcon Get(IconId id, int logical_size) {
    return QIcon(new StormSvgIconEngine(KeyFor(id), logical_size, QColor()));
}

QIcon GetTinted(IconId id, const QColor& accent, int logical_size) {
    return QIcon(new StormSvgIconEngine(KeyFor(id), logical_size, accent));
}

QIcon FromName(const QString& key, int logical_size, const QColor& accent) {
    const QString clean = key.trimmed();
    const QString resolved = QFile::exists(QStringLiteral(":/storm_icons/%1.svg").arg(clean))
                                 ? clean
                                 : QStringLiteral("info_circle");
    return QIcon(new StormSvgIconEngine(resolved, logical_size, accent));
}

QPixmap GetPixmap(IconId id, int logical_size, qreal dpr, const QColor& accent) {
    return RenderCachedPixmap(KeyFor(id), QSize(logical_size, logical_size), dpr, QIcon::Normal, accent);
}

QString GetThemedArrowPath(const QColor& color, bool up, int px_size) {
    const QColor c = color.isValid() ? color : QColor(QStringLiteral("#38BDF8"));
    const QString dir_tag = up ? QStringLiteral("up") : QStringLiteral("down");
    const QString hex = c.name(QColor::HexRgb).mid(1);
    const QString map_key = QStringLiteral("%1_%2_%3").arg(dir_tag, hex).arg(px_size);

    {
        QMutexLocker lock(&CacheMutex());
        if (auto it = ArrowPathCache().constFind(map_key); it != ArrowPathCache().constEnd()) {
            if (QFile::exists(it.value())) {
                return it.value();
            }
        }
    }

    QString base_dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (base_dir.isEmpty()) {
        base_dir = QDir::tempPath();
    }
    const QString icon_dir = QDir::cleanPath(base_dir + QStringLiteral("/storm_icons"));
    QDir().mkpath(icon_dir);

    const QString file_path = QDir::fromNativeSeparators(
        QStringLiteral("%1/arrow_%2_%3_%4.png").arg(icon_dir, dir_tag, hex).arg(px_size));

    if (!QFile::exists(file_path)) {
        const QPixmap pm = RenderCachedPixmap(
            up ? QStringLiteral("arrow_up") : QStringLiteral("arrow_down"),
            QSize(px_size, px_size), 1.0, QIcon::Normal, c);
        pm.save(file_path, "PNG");
    }

    QMutexLocker lock(&CacheMutex());
    ArrowPathCache().insert(map_key, file_path);
    return file_path;
}

void ClearCache() {
    QPixmapCache::clear();
}

} // namespace StormIcons
