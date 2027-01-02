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

int NormalizeIconPack(int raw) {
    // 10 canonical crisp unboxed STORM PRISM 5.0.0 icon packs; default 0 = sculpted_toy_hd
    return (raw >= 0 && raw <= 9) ? raw : 0;
}

bool IsFramelessChromeKey(const QString& key) {
    return key == QStringLiteral("arrow_up") || key == QStringLiteral("arrow_down") ||
           key == QStringLiteral("clear_close") || key == QStringLiteral("refresh");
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

void DrawMonolithPackShell(QPainter&, int pack, const IconTriad&,
                           double& glyph_target_span, double& glyph_center_y) {
    // STORM PRISM 5.0.0 Law 89: ALL 10 icon packs are strictly unboxed (0 tile/medallion, 0 blur).
    glyph_center_y = 12.0;
    glyph_target_span = (pack == 0 || pack == 1 || pack == 7) ? 19.2
                      : (pack == 3 || pack == 5) ? 18.6 : 18.8;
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
    const int icon_pack = NormalizeIconPack(UISettings::values.icon_pack.GetValue());
    const bool is_light = !UISettings::IsDarkTheme();
    const bool is_enamel_shell = false; // All 10 STORM PRISM 5.0.0 packs are strictly unboxed.
    auto remap_pairs = [&](std::initializer_list<std::pair<const char*, const char*>> map) {
        for (const auto& [src, dst] : map) {
            if (svg_data.contains(src)) { svg_data.replace(src, dst); }
        }
    };
    switch (icon_pack) {
    case 0: // sculpted_toy_hd (default): vibrant collectible toy miniature HD
        break;
    case 1: // ultra_gloss_3d: hyper-saturated vivid neo-3D gloss
        remap_pairs({
            {"#c084fc", "#a855f7"}, {"#C084FC", "#a855f7"},
            {"#22d3ee", "#00e5ff"}, {"#22D3EE", "#00e5ff"},
            {"#34d399", "#00e676"}, {"#34D399", "#00e676"},
            {"#fbbf24", "#ffd600"}, {"#FBBF24", "#ffd600"},
            {"#fb7185", "#ff1744"}, {"#FB7185", "#ff1744"},
        });
        break;
    case 2: // jewel_enamel_chrome: ruby, sapphire, emerald, citrine
        remap_pairs({
            {"#c084fc", "#7c3aed"}, {"#C084FC", "#7c3aed"},
            {"#38bdf8", "#2563eb"}, {"#38BDF8", "#2563eb"},
            {"#22d3ee", "#0284c7"}, {"#22D3EE", "#0284c7"},
            {"#34d399", "#059669"}, {"#34D399", "#059669"},
            {"#fbbf24", "#eab308"}, {"#FBBF24", "#eab308"},
            {"#fb7185", "#e11d48"}, {"#FB7185", "#e11d48"},
        });
        break;
    case 3: // hyper_vector_25d: precision engineering Apple/Linear contrast
        remap_pairs({
            {"#c084fc", "#818cf8"}, {"#C084FC", "#818cf8"},
            {"#22d3ee", "#38bdf8"}, {"#22D3EE", "#38bdf8"},
            {"#34d399", "#2dd4bf"}, {"#34D399", "#2dd4bf"},
            {"#fbbf24", "#f59e0b"}, {"#FBBF24", "#f59e0b"},
        });
        break;
    case 4: // studio_cel_vivid: bold two-tone cel-shaded pop
        remap_pairs({
            {"#c084fc", "#d946ef"}, {"#C084FC", "#d946ef"},
            {"#38bdf8", "#06b6d4"}, {"#38BDF8", "#06b6d4"},
            {"#fbbf24", "#facc15"}, {"#FBBF24", "#facc15"},
            {"#fb7185", "#fb7185"}, {"#FB7185", "#fb7185"},
        });
        break;
    case 5: // anodized_neon_precision: dark titanium + laser neon accents
        remap_pairs({
            {"#8b5cf6", "#334155"}, {"#8B5CF6", "#334155"},
            {"#6366f1", "#1e293b"}, {"#6366F1", "#1e293b"},
            {"#22d3ee", "#00f0ff"}, {"#22D3EE", "#00f0ff"},
            {"#34d399", "#39ff14"}, {"#34D399", "#39ff14"},
            {"#fbbf24", "#fcee0a"}, {"#FBBF24", "#fcee0a"},
            {"#fb7185", "#ff2a85"}, {"#FB7185", "#ff2a85"},
        });
        break;
    case 6: // crisp_optical_glass: prismatic aqua-indigo glass tones
        remap_pairs({
            {"#c084fc", "#a5b4fc"}, {"#C084FC", "#a5b4fc"},
            {"#fbbf24", "#67e8f9"}, {"#FBBF24", "#67e8f9"},
            {"#fb7185", "#f0abfc"}, {"#FB7185", "#f0abfc"},
            {"#34d399", "#5eead4"}, {"#34D399", "#5eead4"},
        });
        break;
    case 7: // vivid_porcelain_3d: bright glazed ceramic studio hues
        remap_pairs({
            {"#8b5cf6", "#7c3aed"}, {"#8B5CF6", "#7c3aed"},
            {"#22d3ee", "#38bdf8"}, {"#22D3EE", "#38bdf8"},
            {"#34d399", "#4ade80"}, {"#34D399", "#4ade80"},
            {"#fbbf24", "#fde047"}, {"#FBBF24", "#fde047"},
            {"#fb7185", "#f472b6"}, {"#FB7185", "#f472b6"},
        });
        break;
    case 8: // premium_ink_vivid: rich indigo ink contour + saturated fills
        remap_pairs({
            {"#c084fc", "#9333ea"}, {"#C084FC", "#9333ea"},
            {"#818cf8", "#4338ca"}, {"#818CF8", "#4338ca"},
            {"#38bdf8", "#0284c7"}, {"#38BDF8", "#0284c7"},
            {"#fbbf24", "#d97706"}, {"#FBBF24", "#d97706"},
            {"#f472b6", "#db2777"}, {"#F472B6", "#db2777"},
        });
        break;
    case 9: // luxe_electro_3d: 24K gold + cyan/magenta energy cores
        remap_pairs({
            {"#c084fc", "#ec4899"}, {"#C084FC", "#ec4899"},
            {"#8b5cf6", "#d4af37"}, {"#8B5CF6", "#d4af37"},
            {"#6366f1", "#f59e0b"}, {"#6366F1", "#f59e0b"},
            {"#38bdf8", "#00f0ff"}, {"#38BDF8", "#00f0ff"},
            {"#34d399", "#22d3ee"}, {"#34D399", "#22d3ee"},
        });
        break;
    default:
        break;
    }
    // Law 61 DAY theme WCAG AA >= 4.5:1 multi-color icon contrast remapping (--ico-*)
    if (is_light && !is_enamel_shell) {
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
    if (is_enamel_shell) {
        DrawMonolithPackShell(p, icon_pack, ResolveIconPalette(key, accent),
                              glyph_target_span, glyph_center_y);
    } else {
        glyph_target_span = (icon_pack == 1) ? 18.4 : (icon_pack == 4) ? 17.8 : 18.0;
    }

    if (!content_bounds.isEmpty()) {
        const double max_dim = std::max(content_bounds.width(), content_bounds.height());
        const double fit = (max_dim > 1e-4) ? std::clamp(glyph_target_span / max_dim, 0.45, 1.35) : 1.0;
        const double optical_dx = (key == QStringLiteral("play")) ? 0.45 : 0.0;
        p.translate(12.0 + optical_dx, glyph_center_y);
        p.scale(fit, fit);
        p.translate(-content_bounds.center().x(), -content_bounds.center().y());
    }

    if (icon_pack == 1 && !is_light && !IsFramelessChromeKey(key)) {
        // studio_3d soft volumetric drop shadow beneath glyph
        p.save();
        p.translate(0.0, 0.9);
        for (const auto& s : shapes) {
            if (s.brush.style() != Qt::NoBrush) {
                p.setBrush(QColor(2, 6, 23, 88));
            } else {
                p.setBrush(Qt::NoBrush);
            }
            if (s.pen.style() != Qt::NoPen) {
                QPen sp = s.pen;
                sp.setColor(QColor(2, 6, 23, 92));
                p.setPen(sp);
            } else {
                p.setPen(Qt::NoPen);
            }
            p.drawPath(s.path);
        }
        p.restore();
    }

    for (const auto& s : shapes) {
        QPen eff_pen = s.pen;
        if (icon_pack == 3 && eff_pen.style() != Qt::NoPen) {
            eff_pen.setWidthF(std::max(1.6, eff_pen.widthF() * 1.18));
        }
        p.setBrush(s.brush);
        p.setPen(eff_pen);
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
    const int pack = NormalizeIconPack(UISettings::values.icon_pack.GetValue());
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
    case IconId::Player1:           return QStringLiteral("player_1");
    case IconId::Player2:           return QStringLiteral("player_2");
    case IconId::Player3:           return QStringLiteral("player_3");
    case IconId::Player4:           return QStringLiteral("player_4");
    case IconId::Player5:           return QStringLiteral("player_5");
    case IconId::Player6:           return QStringLiteral("player_6");
    case IconId::Player7:           return QStringLiteral("player_7");
    case IconId::Player8:           return QStringLiteral("player_8");
    case IconId::AutoTuneWand:      return QStringLiteral("auto_tune_wand");
    case IconId::PresetProfiles:    return QStringLiteral("preset_profiles");
    case IconId::TabApplets:        return QStringLiteral("tab_applets");
    case IconId::TabGeneral:        return QStringLiteral("tab_general");
    case IconId::TabSystemClock:    return QStringLiteral("tab_system_clock");
    case IconId::TabGraphicsMain:   return QStringLiteral("tab_graphics_main");
    case IconId::TabExtensions:     return QStringLiteral("tab_extensions");
    case IconId::TabInputAdvanced:  return QStringLiteral("tab_input_advanced");
    case IconId::TabCpuDebug:       return QStringLiteral("tab_cpu_debug");
    case IconId::TabDebugLog:       return QStringLiteral("tab_debug_log");
    case IconId::GuideBook:         return QStringLiteral("guide_book");
    case IconId::HelpQuestion:      return QStringLiteral("help_question");
    case IconId::QuickOverlay:      return QStringLiteral("quick_overlay");
    case IconId::RecordVideo:       return QStringLiteral("record_video");
    case IconId::InstantReplay:     return QStringLiteral("instant_replay");
    case IconId::BottleneckGraph:   return QStringLiteral("bottleneck_graph");
    case IconId::AiTranslator:      return QStringLiteral("ai_translator");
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
