// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include <QColor>
#include <QFont>
#include <QImage>
#include <QPainter>
#include <QRect>
#include <QString>

namespace StormShaders::Preview {

struct Vec3 {
    float r{0.0f};
    float g{0.0f};
    float b{0.0f};

    constexpr Vec3() = default;
    constexpr Vec3(float v) : r(v), g(v), b(v) {}
    constexpr Vec3(float rr, float gg, float bb) : r(rr), g(gg), b(bb) {}

    constexpr Vec3 operator+(const Vec3& o) const { return {r + o.r, g + o.g, b + o.b}; }
    constexpr Vec3 operator-(const Vec3& o) const { return {r - o.r, g - o.g, b - o.b}; }
    constexpr Vec3 operator*(const Vec3& o) const { return {r * o.r, g * o.g, b * o.b}; }
    constexpr Vec3 operator*(float s) const { return {r * s, g * s, b * s}; }
    constexpr Vec3 operator/(const Vec3& o) const {
        return {r / std::max(o.r, 0.0001f), g / std::max(o.g, 0.0001f), b / std::max(o.b, 0.0001f)};
    }
};

inline float Clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
inline Vec3 Clamp01(const Vec3& c) { return {Clamp01(c.r), Clamp01(c.g), Clamp01(c.b)}; }
inline Vec3 ClampVec(const Vec3& c, const Vec3& lo, const Vec3& hi) {
    return {std::clamp(c.r, lo.r, hi.r), std::clamp(c.g, lo.g, hi.g), std::clamp(c.b, lo.b, hi.b)};
}
inline Vec3 Mix(const Vec3& a, const Vec3& b, float t) { return a * (1.0f - t) + b * t; }
inline Vec3 MinV(const Vec3& a, const Vec3& b) {
    return {std::min(a.r, b.r), std::min(a.g, b.g), std::min(a.b, b.b)};
}
inline Vec3 MaxV(const Vec3& a, const Vec3& b) {
    return {std::max(a.r, b.r), std::max(a.g, b.g), std::max(a.b, b.b)};
}
inline float Luma(const Vec3& c) { return c.r * 0.299f + c.g * 0.587f + c.b * 0.114f; }
inline float Smoothstep(float e0, float e1, float x) {
    const float t = Clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}
inline float Fract(float x) { return x - std::floor(x); }
inline float Hash12(float px, float py) {
    float p3x = Fract(px * 0.1031f);
    float p3y = Fract(py * 0.1031f);
    float p3z = Fract(px * 0.1031f);
    const float d = p3x * (p3y + 33.33f) + p3y * (p3z + 33.33f) + p3z * (p3x + 33.33f);
    p3x += d;
    p3y += d;
    p3z += d;
    return Fract((p3x + p3y) * p3z);
}

inline QRgb ToQRgb(const Vec3& c) {
    return qRgb(static_cast<int>(Clamp01(c.r) * 255.0f + 0.5f),
                static_cast<int>(Clamp01(c.g) * 255.0f + 0.5f),
                static_cast<int>(Clamp01(c.b) * 255.0f + 0.5f));
}

inline Vec3 FromQRgb(QRgb p) {
    return {qRed(p) * (1.0f / 255.0f), qGreen(p) * (1.0f / 255.0f), qBlue(p) * (1.0f / 255.0f)};
}

struct ImageSampler {
    const QImage& img;
    int w;
    int h;

    explicit ImageSampler(const QImage& image) : img(image), w(image.width()), h(image.height()) {}

    Vec3 Fetch(int x, int y) const {
        const int cx = std::clamp(x, 0, w - 1);
        const int cy = std::clamp(y, 0, h - 1);
        const auto* row = reinterpret_cast<const QRgb*>(img.constScanLine(cy));
        return FromQRgb(row[cx]);
    }

    Vec3 SampleNearest(float u, float v) const {
        return Fetch(static_cast<int>(std::floor(u * w)), static_cast<int>(std::floor(v * h)));
    }

    Vec3 SampleLinear(float u, float v) const {
        const float fx = u * w - 0.5f;
        const float fy = v * h - 0.5f;
        const int x0 = static_cast<int>(std::floor(fx));
        const int y0 = static_cast<int>(std::floor(fy));
        const float tx = fx - static_cast<float>(x0);
        const float ty = fy - static_cast<float>(y0);
        const Vec3 c00 = Fetch(x0, y0);
        const Vec3 c10 = Fetch(x0 + 1, y0);
        const Vec3 c01 = Fetch(x0, y0 + 1);
        const Vec3 c11 = Fetch(x0 + 1, y0 + 1);
        return Mix(Mix(c00, c10, tx), Mix(c01, c11, tx), ty);
    }

    Vec3 SampleSharp(float u, float v, float sharpness) const {
        const float px = u * w;
        const float py = v * h;
        const float ix = std::floor(px);
        const float iy = std::floor(py);
        const float fx = std::clamp((px - ix - 0.5f) * sharpness, -0.5f, 0.5f) + 0.5f;
        const float fy = std::clamp((py - iy - 0.5f) * sharpness, -0.5f, 0.5f) + 0.5f;
        return SampleLinear((ix + fx) / static_cast<float>(w), (iy + fy) / static_cast<float>(h));
    }

    Vec3 SampleBloom9(float u, float v, float radius) const {
        const float dx = radius / static_cast<float>(w);
        const float dy = radius / static_cast<float>(h);
        Vec3 acc = SampleLinear(u, v) * 0.25f;
        acc = acc + SampleLinear(u + dx, v) * 0.125f;
        acc = acc + SampleLinear(u - dx, v) * 0.125f;
        acc = acc + SampleLinear(u, v + dy) * 0.125f;
        acc = acc + SampleLinear(u, v - dy) * 0.125f;
        acc = acc + SampleLinear(u + dx, v + dy) * 0.0625f;
        acc = acc + SampleLinear(u - dx, v + dy) * 0.0625f;
        acc = acc + SampleLinear(u + dx, v - dy) * 0.0625f;
        acc = acc + SampleLinear(u - dx, v - dy) * 0.0625f;
        return acc;
    }

    Vec3 SampleBicubic(float u, float v, float B, float C) const {
        const float px = u * w - 0.5f;
        const float py = v * h - 0.5f;
        const int bx = static_cast<int>(std::floor(px));
        const int by = static_cast<int>(std::floor(py));
        const float fx = px - static_cast<float>(bx);
        const float fy = py - static_cast<float>(by);
        auto weight = [B, C](float d) {
            d = std::abs(d);
            if (d < 1.0f) {
                return ((12.0f - 9.0f * B - 6.0f * C) * d * d * d +
                        (-18.0f + 12.0f * B + 6.0f * C) * d * d + (6.0f - 2.0f * B)) /
                       6.0f;
            }
            if (d < 2.0f) {
                return ((-B - 6.0f * C) * d * d * d + (6.0f * B + 30.0f * C) * d * d +
                        (-12.0f * B - 48.0f * C) * d + (8.0f * B + 24.0f * C)) /
                       6.0f;
            }
            return 0.0f;
        };
        Vec3 sum{0.0f};
        float wsum = 0.0f;
        for (int j = -1; j <= 2; ++j) {
            const float wy = weight(static_cast<float>(j) - fy);
            for (int i = -1; i <= 2; ++i) {
                const float wt = weight(static_cast<float>(i) - fx) * wy;
                sum = sum + Fetch(bx + i, by + j) * wt;
                wsum += wt;
            }
        }
        return sum * (1.0f / std::max(wsum, 0.0001f));
    }
};

inline Vec3 ApertureGrilleMask(float x, float strength, float pitch) {
    const float phase = std::fmod(std::floor(x / std::max(pitch, 0.5f)), 3.0f);
    Vec3 m{1.0f - strength};
    if (phase < 0.5f) {
        m.r = 1.0f + strength * 0.40f;
    } else if (phase < 1.5f) {
        m.g = 1.0f + strength * 0.40f;
    } else {
        m.b = 1.0f + strength * 0.40f;
    }
    return m;
}

inline Vec3 ShadowMaskTriad(float x, float y, float strength) {
    const float row_off = (static_cast<int>(y) & 1) ? 1.5f : 0.0f;
    const float idx = std::fmod(std::floor(x) + row_off, 3.0f);
    Vec3 m{1.0f - strength};
    if (idx < 1.0f) {
        m.r = 1.0f + strength * 0.42f;
    } else if (idx < 2.0f) {
        m.g = 1.0f + strength * 0.42f;
    } else {
        m.b = 1.0f + strength * 0.42f;
    }
    return m;
}

inline QImage BuildDemoScene(int low_w, int low_h, int tick) {
    QImage low(low_w, low_h, QImage::Format_RGB32);
    // Quantized sunset-to-night sky gradient (makes Deband, HDR, OLED, Sepia, Technicolor pop!)
    for (int y = 0; y < low_h; ++y) {
        auto* row = reinterpret_cast<QRgb*>(low.scanLine(y));
        const int band = (y * 12) / low_h;
        const float t = static_cast<float>(band) / 11.0f;
        const int r = static_cast<int>(10 + t * 54);
        const int g = static_cast<int>(18 + t * 44);
        const int b = static_cast<int>(46 + t * 88);
        for (int x = 0; x < low_w; ++x) {
            row[x] = qRgb(r, g, b);
        }
    }

    QPainter lp(&low);
    lp.setRenderHint(QPainter::Antialiasing, false);

    // Subtle dithering cloud band in upper-right (showcases MDAPT/GDAPT de-dithering!)
    for (int y = 16; y < 34; ++y) {
        for (int x = 108; x < 148; ++x) {
            if (((x + y) & 1) == 0) {
                lp.setPen(QColor(135, 206, 250));
                lp.drawPoint(x, y);
            }
        }
    }

    // Glowing sun/moon highlight orb (showcases Bloom, Halation, 35mm Film, Kawase Glow, CRT glow!)
    lp.setPen(Qt::NoPen);
    lp.setBrush(QColor(255, 232, 130));
    lp.drawEllipse(124, 14, 18, 18);
    lp.setBrush(QColor(255, 252, 220));
    lp.drawEllipse(128, 18, 10, 10);

    // Distant diagonal mountains (showcases xBRZ, ScaleFX, HQ4x, SMAA, FXAA, Anime4K!)
    QPolygon m1;
    m1 << QPoint(0, 74) << QPoint(28, 40) << QPoint(56, 74);
    lp.setBrush(QColor(34, 52, 92));
    lp.drawPolygon(m1);
    QPolygon m2;
    m2 << QPoint(44, 74) << QPoint(80, 34) << QPoint(116, 74);
    lp.setBrush(QColor(46, 70, 118));
    lp.drawPolygon(m2);
    QPolygon m3;
    m3 << QPoint(98, 74) << QPoint(132, 42) << QPoint(160, 74);
    lp.setBrush(QColor(30, 48, 86));
    lp.drawPolygon(m3);

    // Crisp dark mountain snow & anime-style ridge outline
    lp.setPen(QColor(12, 16, 28));
    lp.drawLine(28, 40, 56, 74);
    lp.drawLine(80, 34, 44, 74);
    lp.drawLine(80, 34, 116, 74);
    lp.setPen(Qt::NoPen);

    // Animated drifting cloud
    const int cloud_x = (tick / 2) % (low_w + 30) - 24;
    lp.setBrush(QColor(235, 244, 255));
    lp.drawRect(cloud_x, 22, 20, 6);
    lp.drawRect(cloud_x + 4, 18, 12, 4);

    // Grass & textured brick platform
    lp.fillRect(0, 74, low_w, 5, QColor(36, 198, 92));
    lp.fillRect(0, 76, low_w, 2, QColor(24, 150, 68));
    lp.fillRect(0, 79, low_w, low_h - 79, QColor(156, 54, 42));
    lp.setPen(QColor(82, 24, 20));
    for (int by = 79; by < low_h; by += 6) {
        lp.drawLine(0, by, low_w, by);
        const int off = ((by / 6) % 2) * 6;
        for (int bx = off; bx < low_w; bx += 12) {
            lp.drawLine(bx, by, bx, by + 6);
        }
    }

    // Animated bouncing pixel-art hero sprite with diagonal sword & dark outline
    const int bob = static_cast<int>(std::round(std::sin(tick * 0.22) * 3.0));
    const int hx = 42;
    const int hy = 56 + bob;
    lp.fillRect(hx - 1, hy - 1, 12, 19, QColor(14, 16, 26)); // crisp dark outline
    lp.fillRect(hx, hy, 10, 4, QColor(239, 68, 68));        // red cap
    lp.fillRect(hx + 1, hy + 4, 8, 5, QColor(253, 212, 168)); // face
    lp.fillRect(hx + 6, hy + 5, 2, 2, QColor(18, 22, 34));  // eye
    lp.fillRect(hx, hy + 9, 10, 6, QColor(59, 130, 246));   // tunic
    lp.fillRect(hx + 1, hy + 15, 3, 3, QColor(30, 41, 59)); // boot L
    lp.fillRect(hx + 6, hy + 15, 3, 3, QColor(30, 41, 59)); // boot R
    // Diagonal pixel-art blade (classic staircase test for xBRZ/ScaleFX/HQx!)
    lp.setPen(QColor(226, 242, 255));
    for (int k = 0; k < 10; ++k) {
        lp.drawPoint(hx + 10 + k, hy + 10 - k);
        lp.drawPoint(hx + 11 + k, hy + 10 - k);
    }

    // Spinning golden coin
    const int coin_w = std::max(2, static_cast<int>(std::round(std::abs(std::cos(tick * 0.16)) * 8.0)));
    lp.fillRect(80 - coin_w / 2, 48 + (bob / 2), coin_w, 10, QColor(250, 204, 21));
    if (coin_w >= 4) {
        lp.fillRect(80 - coin_w / 4, 50 + (bob / 2), std::max(1, coin_w / 2), 6, QColor(254, 249, 195));
    }

    // High-contrast red/gold emblem & diagonal neon laser beam on right side
    lp.setPen(QColor(0, 240, 255));
    lp.drawLine(108, 36, 154, 72);
    lp.drawLine(109, 36, 155, 72);
    lp.setPen(QColor(255, 215, 0));
    lp.setBrush(QColor(210, 40, 56));
    lp.drawRect(118, 46, 16, 16);
    lp.drawEllipse(121, 49, 10, 10);

    // Bottom calibration swatches (R, G, B, Y, M, W, Gray, Dark)
    const QColor swatches[8] = {
        QColor(239, 68, 68),  QColor(34, 197, 94),  QColor(59, 130, 246), QColor(250, 204, 21),
        QColor(236, 72, 153), QColor(248, 250, 252), QColor(128, 138, 156), QColor(22, 26, 36),
    };
    for (int i = 0; i < 8; ++i) {
        lp.fillRect(6 + i * 10, 86, 9, 9, swatches[i]);
    }

    // Crisp pixel text placed safely below top badges (y=26..36)
    QFont pf(QStringLiteral("Consolas"));
    pf.setPixelSize(8);
    pf.setBold(true);
    lp.setFont(pf);
    lp.setPen(QColor(10, 14, 24));
    lp.drawText(QRect(7, 25, 96, 11), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("STORM 4K"));
    lp.setPen(QColor(248, 250, 252));
    lp.drawText(QRect(6, 24, 96, 11), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("STORM 4K"));

    lp.end();
    return low;
}

inline QImage RenderFilteredPreview(const QImage& low, int shader_id, int hi_w, int hi_h, int tick) {
    const float u_time = static_cast<float>(tick) * 0.042f;
    constexpr float PI = 3.14159265359f;

    if (shader_id <= 0) {
        return low.scaled(hi_w, hi_h, Qt::IgnoreAspectRatio, Qt::FastTransformation)
            .convertToFormat(QImage::Format_ARGB32);
    }

    const ImageSampler low_s(low);
    const float low_w = static_cast<float>(low.width());
    const float low_h = static_cast<float>(low.height());
    const float inv_lx = 1.0f / low_w;
    const float inv_ly = 1.0f / low_h;

    // For sharpening / AA / cinema / CRT shaders that benefit from crisp intermediate canvas
    const bool use_low_direct =
        (shader_id >= 16 && shader_id <= 45) || (shader_id >= 46 && shader_id <= 53);
    QImage src_hi;
    if (!use_low_direct) {
        const bool smooth_base = (shader_id >= 54 && shader_id <= 74);
        src_hi = low.scaled(hi_w, hi_h, Qt::IgnoreAspectRatio,
                            smooth_base ? Qt::SmoothTransformation : Qt::FastTransformation)
                     .convertToFormat(QImage::Format_ARGB32);
    }
    const ImageSampler hi_s(use_low_direct ? low : src_hi);

    QImage dst(hi_w, hi_h, QImage::Format_ARGB32);

    for (int y = 0; y < hi_h; ++y) {
        auto* out_row = reinterpret_cast<QRgb*>(dst.scanLine(y));
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(hi_h);

        for (int x = 0; x < hi_w; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(hi_w);
            Vec3 c{0.0f};

            // =========================================================================
            // GROUP 1: CRT & Scanlines (1..15) - 15 DISTINCT AUTHENTIC PROFILES
            // =========================================================================
            if (shader_id >= 1 && shader_id <= 15) {
                float wx = 0.0f;
                float wy = 0.0f;
                if (shader_id == 1) { wx = 0.032f; wy = 0.044f; }       // CRT-Royale
                else if (shader_id == 2) { wx = 0.024f; wy = 0.032f; }  // CRT-Guest-Advanced
                else if (shader_id == 3) { wx = 0.085f; wy = 0.110f; }  // CRT-Geom (deep curve)
                else if (shader_id == 4) { wx = 0.048f; wy = 0.064f; }  // CRT-Lottes (arcade)
                else if (shader_id == 5) { wx = 0.056f; wy = 0.072f; }  // CRT-Mattias (80s TV)
                else if (shader_id == 11) { wx = 0.042f; wy = 0.055f; } // CRT-Consumer (90s TV)
                else if (shader_id == 12) { wx = 0.016f; wy = 0.022f; } // Sony PVM-20L4
                else if (shader_id == 13) { wx = 0.028f; wy = 0.036f; } // NEC XM29+

                float cu = u;
                float cv = v;
                if (wx > 0.0f) {
                    const float ccx = u * 2.0f - 1.0f;
                    const float ccy = v * 2.0f - 1.0f;
                    const float r2 = ccx * ccx + ccy * ccy;
                    cu = ccx * (1.0f + r2 * wx) * 0.5f + 0.5f;
                    cv = ccy * (1.0f + r2 * wy) * 0.5f + 0.5f;
                }
                if (cu < 0.0f || cu > 1.0f || cv < 0.0f || cv > 1.0f) {
                    out_row[x] = qRgb(4, 6, 10);
                    continue;
                }

                float chroma_shift = 0.0f;
                if (shader_id == 5) {
                    cu += std::sin(cv * 64.0f + u_time * 6.0f) * 0.0022f;
                    chroma_shift = 2.6f / static_cast<float>(hi_w);
                } else if (shader_id == 11) {
                    chroma_shift = 3.2f / static_cast<float>(hi_w);
                } else if (shader_id == 1) {
                    chroma_shift = 1.1f / static_cast<float>(hi_w);
                } else if (shader_id == 3) {
                    chroma_shift = 1.4f / static_cast<float>(hi_w);
                }

                const float sharp = (shader_id == 8) ? 1.4f
                                  : (shader_id == 9 || shader_id == 12 || shader_id == 10) ? 3.8f
                                  : (shader_id == 6) ? 3.2f : 2.3f;
                Vec3 col = low_s.SampleSharp(cu, cv, sharp);
                if (chroma_shift > 0.0f) {
                    col.r = low_s.SampleSharp(cu + chroma_shift, cv, sharp).r;
                    col.b = low_s.SampleSharp(cu - chroma_shift, cv, sharp).b;
                }

                // Scanline density & beam profile unique to each CRT model
                const float scan_lines = (shader_id == 12) ? 145.0f
                                       : (shader_id == 10 || shader_id == 13) ? 120.0f
                                       : (shader_id == 9 || shader_id == 6) ? 100.0f
                                       : (shader_id == 15) ? 75.0f
                                       : (shader_id == 8) ? 68.0f : 90.0f;
                const float scan_phase = Fract(cv * scan_lines);
                const float luma = Luma(col);
                const float beam_dist = std::abs(scan_phase - 0.5f) * 2.0f;
                const float beam_width = 0.42f + 0.48f * luma;
                float scan_weight = 1.0f;

                if (shader_id == 15) {
                    // Scanlines-Sine-Abs: clean mathematical sine bands, NO mask, NO curve
                    scan_weight = 0.46f + 0.68f * std::abs(std::sin(cv * scan_lines * PI));
                } else if (shader_id == 14) {
                    // ZFast-CRT: bright lightweight quadratic scanlines
                    scan_weight = 0.74f + 0.36f * (1.0f - beam_dist * beam_dist);
                } else if (shader_id == 8) {
                    // CRT-Caligari: visible circular glowing phosphor dots
                    const float spot_x = std::abs(Fract(cu * scan_lines * 1.6f) - 0.5f) * 2.0f;
                    const float dot_w = Clamp01(1.0f - 0.72f * (beam_dist * beam_dist + spot_x * spot_x));
                    scan_weight = 0.42f + 0.90f * dot_w;
                } else if (shader_id == 9) {
                    // CRT-Hyllian: razor-sharp BVM high-contrast dark scanline gaps
                    scan_weight = 0.30f + 0.98f * std::exp(-(beam_dist * beam_dist) / (0.34f * 0.34f * std::max(beam_width, 0.35f)));
                } else if (shader_id == 12) {
                    // Sony PVM-20L4: dense crisp 800-TVL broadcast scanlines
                    scan_weight = 0.42f + 0.86f * std::exp(-(beam_dist * beam_dist) / (0.36f * 0.36f * std::max(beam_width, 0.35f)));
                } else if (shader_id == 6) {
                    // CRT-Easymode: clean flat uniform scanlines
                    scan_weight = 0.58f + 0.56f * (1.0f - beam_dist * beam_dist);
                } else if (shader_id == 10) {
                    // CRT-Yeetron: crisp HD pixel-exact 3-line scanlines
                    scan_weight = ((y % 3) == 0) ? 0.52f : ((y % 3) == 1 ? 1.16f : 0.94f);
                } else {
                    const float sigma = (shader_id == 1 || shader_id == 7) ? 0.46f : 0.52f;
                    scan_weight = 0.44f + 0.82f * std::exp(-(beam_dist * beam_dist) / (sigma * sigma * std::max(beam_width, 0.35f)));
                }
                col = col * scan_weight;

                // Phosphor mask differentiation
                if (shader_id != 15) {
                    const float fx = static_cast<float>(x);
                    const float fy = static_cast<float>(y);
                    if (shader_id == 2 || shader_id == 4 || shader_id == 13) {
                        // Triad shadow mask (CRT-Guest-Advanced, CRT-Lottes, NEC XM29+)
                        const float mstr = (shader_id == 4) ? 0.34f : (shader_id == 13 ? 0.28f : 0.24f);
                        col = col * ShadowMaskTriad(fx, fy, mstr);
                    } else if (shader_id == 11) {
                        // Coarse consumer TV slot mask
                        const float slot = ((y % 4) == 0) ? 0.80f : 1.04f;
                        col = col * ApertureGrilleMask(fx, 0.28f, 1.5f) * slot;
                    } else if (shader_id == 7) {
                        // CRT-Aperture: bright vivid Japanese aperture grille
                        col = col * ApertureGrilleMask(fx, 0.32f, 1.0f) * 1.14f;
                    } else if (shader_id == 1) {
                        // CRT-Royale: Sony Trinitron grille + vertical damper wire hint
                        col = col * ApertureGrilleMask(fx, 0.26f, 1.0f);
                        if (y == hi_h / 3 || y == (hi_h * 2) / 3) {
                            col = col * 0.86f;
                        }
                    } else if (shader_id == 14) {
                        col = col * ApertureGrilleMask(fx, 0.12f, 1.0f);
                    } else {
                        col = col * ApertureGrilleMask(fx, 0.20f, 1.0f);
                    }
                }

                // Halation & phosphor bloom differentiation
                if (shader_id == 1 || shader_id == 4 || shader_id == 5 || shader_id == 7 ||
                    shader_id == 2 || shader_id == 12) {
                    const float rad = (shader_id == 5) ? 2.4f : (shader_id == 1 || shader_id == 4 ? 1.8f : 1.2f);
                    const Vec3 bloom = low_s.SampleBloom9(cu, cv, rad);
                    const Vec3 glow = MaxV(bloom - Vec3(0.22f), Vec3(0.0f));
                    const float amt = (shader_id == 5) ? 0.55f
                                    : (shader_id == 4) ? 0.42f
                                    : (shader_id == 1) ? 0.34f
                                    : (shader_id == 7) ? 0.28f : 0.16f;
                    col = col + glow * amt;
                }

                // Distinct per-CRT color temperature & grading
                if (shader_id == 5) {
                    col = col * Vec3(1.14f, 1.02f, 0.84f); // Warm amber 80s phosphor
                } else if (shader_id == 11) {
                    col = col * Vec3(1.06f, 0.98f, 0.90f); // Warm consumer 90s NTSC TV
                } else if (shader_id == 12) {
                    col = col * Vec3(0.96f, 1.02f, 1.08f); // Cool crisp D65/D93 Sony studio PVM
                } else if (shader_id == 13) {
                    col = Clamp01((col - Vec3(0.5f)) * 1.24f + Vec3(0.5f)) * Vec3(1.08f, 1.04f, 1.02f); // Punchy NEC arcade RGB
                } else if (shader_id == 2) {
                    const float gl = Luma(col);
                    col = Mix(Vec3(gl), col, 1.18f); // Rich CRT-Guest color vibrancy
                } else if (shader_id == 3) {
                    col = col * Vec3(1.02f, 1.05f, 1.00f);
                }

                // Tube vignette proportional to curvature
                if (wx > 0.0f) {
                    const float vv = cu * (1.0f - cu) * cv * (1.0f - cv) * 16.0f;
                    const float vig_pow = (shader_id == 3 || shader_id == 5) ? 0.28f : 0.18f;
                    const float vig = Clamp01(std::pow(std::max(vv, 0.0f), vig_pow));
                    col = col * vig;
                }
                c = Clamp01(col * 1.06f);
            }
            // =========================================================================
            // GROUP 2: Pixel-Art & Vector Contour Upscaling (16..30) - TRUE LOW->HI SCALE
            // =========================================================================
            else if (shader_id >= 16 && shader_id <= 30) {
                const float lx = u * low_w;
                const float ly = v * low_h;
                const int ix = static_cast<int>(std::floor(lx));
                const int iy = static_cast<int>(std::floor(ly));
                const float fx = lx - static_cast<float>(ix);
                const float fy = ly - static_cast<float>(iy);

                const Vec3 cC = low_s.Fetch(ix, iy);
                const Vec3 cN = low_s.Fetch(ix, iy - 1);
                const Vec3 cS = low_s.Fetch(ix, iy + 1);
                const Vec3 cW = low_s.Fetch(ix - 1, iy);
                const Vec3 cE = low_s.Fetch(ix + 1, iy);
                const Vec3 cNW = low_s.Fetch(ix - 1, iy - 1);
                const Vec3 cNE = low_s.Fetch(ix + 1, iy - 1);
                const Vec3 cSW = low_s.Fetch(ix - 1, iy + 1);
                const Vec3 cSE = low_s.Fetch(ix + 1, iy + 1);

                auto color_dist = [](const Vec3& a, const Vec3& b) {
                    return std::abs(a.r - b.r) * 0.30f + std::abs(a.g - b.g) * 0.59f + std::abs(a.b - b.b) * 0.11f;
                };

                if (shader_id == 29) {
                    // AdvMAME Scale4x: strict palette-exact corner rounding (zero new blended colors!)
                    Vec3 res = cC;
                    const float thr = 0.07f;
                    if (color_dist(cN, cS) > thr && color_dist(cW, cE) > thr) {
                        if (fx < 0.38f && fy < 0.38f && color_dist(cN, cW) < thr) res = cN;
                        else if (fx > 0.62f && fy < 0.38f && color_dist(cN, cE) < thr) res = cN;
                        else if (fx < 0.38f && fy > 0.62f && color_dist(cS, cW) < thr) res = cS;
                        else if (fx > 0.62f && fy > 0.62f && color_dist(cS, cE) < thr) res = cS;
                    }
                    c = res;
                } else {
                    // Genuine diagonal-edge pixel-art contour reconstruction!
                    // Detect diagonal joins in all 4 quadrants (xBRZ / ScaleFX / MMPX / HQx / 2xSaI / Eagle / SABR)
                    const float qx = (fx < 0.5f) ? (0.5f - fx) * 2.0f : (fx - 0.5f) * 2.0f;
                    const float qy = (fy < 0.5f) ? (0.5f - fy) * 2.0f : (fy - 0.5f) * 2.0f;
                    const Vec3& adjH = (fx < 0.5f) ? cW : cE;
                    const Vec3& adjV = (fy < 0.5f) ? cN : cS;
                    const Vec3& oppH = (fx < 0.5f) ? cE : cW;
                    const Vec3& oppV = (fy < 0.5f) ? cS : cN;

                    const float dHV = color_dist(adjH, adjV);
                    const float dCH = color_dist(cC, adjH);
                    const float dCV = color_dist(cC, adjV);
                    const float dOpp = color_dist(oppH, oppV);
                    const bool diag_match = (dHV < 0.14f) && (dCH > 0.08f) && (dCV > 0.08f);

                    const float diag_coord = qx + qy; // 0 at pixel center, 2 at corner
                    // Per-algorithm contour slope, blend smoothness, and anti-aliasing
                    float cut = 1.0f;
                    float aa_width = 0.25f;
                    float smooth_mix = 0.0f;
                    float sat_boost = 1.0f;
                    float sharpen = 0.0f;

                    switch (shader_id) {
                    case 16: cut = 1.15f; aa_width = 0.22f; sat_boost = 1.04f; break;                // xBRZ 2x
                    case 17: cut = 0.95f; aa_width = 0.16f; sat_boost = 1.08f; break;                // xBRZ 4x
                    case 18: cut = 0.80f; aa_width = 0.10f; sat_boost = 1.12f; sharpen = 0.25f; break; // xBRZ 6x ultra-crisp vector
                    case 19: cut = 0.88f; aa_width = 0.30f; smooth_mix = 0.18f; break;               // ScaleFX smooth corners
                    case 20: cut = 0.85f; aa_width = 0.18f; sharpen = 0.42f; sat_boost = 1.06f; break; // ScaleFX+rAA crisp reverse-AA
                    case 21: cut = 1.05f; aa_width = 0.12f; break;                                   // MMPX crisp pixel-art
                    case 22: cut = 1.12f; aa_width = 0.40f; smooth_mix = 0.25f; break;               // HQ2x soft blend
                    case 23: cut = 0.92f; aa_width = 0.34f; smooth_mix = 0.32f; sat_boost = 1.05f; break; // HQ4x rich smooth
                    case 24: cut = 1.02f; aa_width = 0.55f; smooth_mix = 0.42f; break;               // 2xSaI soft interpolation
                    case 25: cut = 0.96f; aa_width = 0.48f; smooth_mix = 0.48f; break;               // Super 2xSaI extra smooth
                    case 26: cut = 0.94f; aa_width = 0.45f; smooth_mix = 0.38f; sharpen = 0.15f; break; // Super Eagle
                    case 27: cut = 0.90f; aa_width = 0.24f; smooth_mix = 0.15f; sat_boost = 1.08f; break; // OmniScale
                    case 28: cut = 0.82f; aa_width = 0.08f; sat_boost = 1.10f; break;                // SABR v3 razor-sharp beveled vector
                    case 30: cut = 1.00f; aa_width = 0.50f; smooth_mix = 0.52f; break;               // 2xSal silky soft
                    default: break;
                    }

                    Vec3 res = cC;
                    if (diag_match && (dOpp > 0.04f || dCH > 0.16f)) {
                        const float blend = Smoothstep(cut - aa_width, cut + aa_width, diag_coord);
                        const Vec3 edge_col = Mix(adjH, adjV, 0.5f);
                        res = Mix(cC, edge_col, blend);
                    }
                    if (smooth_mix > 0.0f) {
                        const Vec3 lin = low_s.SampleLinear(u, v);
                        res = Mix(res, lin, smooth_mix);
                    }
                    if (sharpen > 0.0f) {
                        const Vec3 avg4 = (cN + cS + cW + cE) * 0.25f;
                        res = Clamp01(res + (res - avg4) * sharpen);
                    }
                    if (sat_boost > 1.0f) {
                        const float lm = Luma(res);
                        res = Clamp01(Mix(Vec3(lm), res, sat_boost));
                    }
                    c = res;
                }
            }
            // =========================================================================
            // GROUP 3: Anime, Neural & Super-Resolution (31..38)
            // =========================================================================
            else if (shader_id >= 31 && shader_id <= 38) {
                const Vec3 cC = low_s.SampleBicubic(u, v, 0.0f, 0.5f);
                const Vec3 cN = low_s.SampleLinear(u, v - inv_ly * 0.7f);
                const Vec3 cS = low_s.SampleLinear(u, v + inv_ly * 0.7f);
                const Vec3 cW = low_s.SampleLinear(u - inv_lx * 0.7f, v);
                const Vec3 cE = low_s.SampleLinear(u + inv_lx * 0.7f, v);
                const Vec3 min4 = MinV(MinV(cN, cS), MinV(cW, cE));
                const Vec3 max4 = MaxV(MaxV(cN, cS), MaxV(cW, cE));
                const Vec3 avg4 = (cN + cS + cW + cE) * 0.25f;

                if (shader_id == 31 || shader_id == 32) {
                    // Anime4K v4 Restore (31) / Fast (32): dark line thinning + anime color pop
                    const float str = (shader_id == 31) ? 0.85f : 0.48f;
                    const float lC = Luma(cC);
                    const float lMin = std::min({Luma(cN), Luma(cS), Luma(cW), Luma(cE)});
                    const float lMax = std::max({Luma(cN), Luma(cS), Luma(cW), Luma(cE)});
                    const Vec3 target = (std::abs(lC - lMin) < std::abs(lMax - lC)) ? min4 : max4;
                    Vec3 res = Mix(cC + (cC - avg4) * (str * 1.4f), target, str * 0.55f);
                    // Bold dark ink line thinning for Anime4K Restore
                    if (shader_id == 31 && (lC - lMin) > 0.14f) {
                        res = res * 0.72f;
                    }
                    const float lm = Luma(res);
                    c = Clamp01(Mix(Vec3(lm), res, shader_id == 31 ? 1.28f : 1.14f));
                } else if (shader_id == 33 || shader_id == 34) {
                    // AMD FSR EASU+RCAS (33) / Snapdragon SGSR v2 (34)
                    const float sharp = (shader_id == 33) ? 1.15f : 0.78f;
                    const Vec3 base = low_s.SampleBicubic(u, v, 0.0f, shader_id == 33 ? 0.75f : 0.55f);
                    c = Clamp01(base + (base - avg4) * sharp);
                } else if (shader_id == 35) {
                    // ScaleForce: ultra-clean smooth contour + edge tightening
                    const Vec3 bic = low_s.SampleBicubic(u, v, 0.0f, 0.65f);
                    c = ClampVec(bic + (bic - avg4) * 0.65f, MinV(min4, bic), MaxV(max4, bic));
                } else {
                    // RAVU-Zoom (36), NNEDI3-64 (37), FSRCNNX (38)
                    const float boost = (shader_id == 38) ? 1.40f : (shader_id == 37 ? 0.95f : 0.60f);
                    const Vec3 base = low_s.SampleBicubic(u, v, 0.10f, 0.60f);
                    Vec3 res = Clamp01(base + (base - avg4) * boost);
                    if (shader_id == 38) {
                        const float lm = Luma(res);
                        res = Clamp01(Mix(Vec3(lm), res, 1.12f));
                    }
                    c = res;
                }
            }
            // =========================================================================
            // GROUP 4: Precision Interpolation Kernels (39..45)
            // =========================================================================
            else if (shader_id >= 39 && shader_id <= 45) {
                if (shader_id == 39) {
                    // Jinc2-Sharp (anti-ringing)
                    const Vec3 k = low_s.SampleBicubic(u, v, 0.0f, 0.85f);
                    const Vec3 c0 = low_s.SampleNearest(u, v);
                    const Vec3 c1 = low_s.SampleLinear(u, v);
                    c = ClampVec(k, MinV(c0, c1) * 0.92f, MaxV(c0, c1) * 1.08f);
                } else if (shader_id == 40) {
                    // Lanczos3-Sharp (crisp lobes with slight intentional edge contrast)
                    c = Clamp01(low_s.SampleBicubic(u, v, 0.0f, 1.05f));
                } else if (shader_id == 41) {
                    // Spline36 (balanced smooth)
                    c = Clamp01(low_s.SampleBicubic(u, v, 0.15f, 0.55f));
                } else if (shader_id == 42) {
                    // Mitchell-Netravali (soft filmic bicubic B=1/3, C=1/3)
                    c = Clamp01(low_s.SampleBicubic(u, v, 0.3333f, 0.3333f));
                } else if (shader_id == 43) {
                    // Catmull-Rom (sharp interpolating bicubic B=0, C=0.5)
                    c = Clamp01(low_s.SampleBicubic(u, v, 0.0f, 0.5f));
                } else if (shader_id == 44) {
                    // Sharp-Bilinear (razor pixel interiors + smooth single-pixel borders)
                    c = Clamp01(low_s.SampleSharp(u, v, 3.4f));
                } else {
                    // Pixel-AA (soft anti-aliased pixel boundaries)
                    c = Clamp01(low_s.SampleSharp(u, v, 1.65f));
                }
            }
            // =========================================================================
            // GROUP 5: Handheld & LCD Matrices (46..53) - 8 DISTINCT CONSOLE SCREENS
            // =========================================================================
            else if (shader_id >= 46 && shader_id <= 53) {
                const float cell_x = Fract(u * low_w);
                const float cell_y = Fract(v * low_h);
                const float bx = Smoothstep(0.0f, 0.18f, cell_x) * Smoothstep(1.0f, 0.82f, cell_x);
                const float by = Smoothstep(0.0f, 0.18f, cell_y) * Smoothstep(1.0f, 0.82f, cell_y);
                const float grid = 0.58f + 0.50f * (bx * by);
                const Vec3 col = low_s.SampleSharp(u, v, 2.8f);

                if (shader_id == 46) {
                    // LCD-Grid v2: RGB subpixel stripes inside each LCD pixel cell
                    const Vec3 sub = ApertureGrilleMask(cell_x * 3.0f, 0.24f, 1.0f);
                    c = Clamp01(col * sub * grid);
                } else if (shader_id == 47) {
                    // ZFast-LCD: bright clean minimal pixel grid
                    c = Clamp01(col * (0.78f + 0.28f * (bx * by)));
                } else if (shader_id == 48) {
                    // GBA Color LCD: authentic non-backlit warm desaturated GBA color matrix
                    Vec3 gba{
                        col.r * 0.84f + col.g * 0.12f + col.b * 0.04f,
                        col.r * 0.08f + col.g * 0.80f + col.b * 0.12f,
                        col.r * 0.06f + col.g * 0.14f + col.b * 0.72f,
                    };
                    gba = Vec3(std::pow(Clamp01(gba.r), 1.18f), std::pow(Clamp01(gba.g), 1.16f),
                               std::pow(Clamp01(gba.b), 1.24f));
                    c = Clamp01(gba * (0.64f + 0.44f * (bx * by)));
                } else if (shader_id == 49) {
                    // GBC Dot-Matrix: vibrant warm Game Boy Color dot matrix
                    Vec3 gbc{
                        col.r * 0.94f + col.g * 0.08f,
                        col.r * 0.04f + col.g * 0.88f + col.b * 0.08f,
                        col.g * 0.06f + col.b * 0.88f,
                    };
                    c = Clamp01(Mix(Vec3(0.08f, 0.10f, 0.09f), gbc * 1.06f, 0.28f + 0.72f * (bx * by)));
                } else if (shader_id == 50) {
                    // GB DMG Green: classic 4-shade olive dot-matrix LCD (#0f380f .. #9bbc0f)
                    const float l = Luma(col);
                    const Vec3 p0{0.059f, 0.220f, 0.059f};
                    const Vec3 p1{0.188f, 0.384f, 0.188f};
                    const Vec3 p2{0.545f, 0.675f, 0.059f};
                    const Vec3 p3{0.608f, 0.737f, 0.059f};
                    Vec3 dmg = (l < 0.25f) ? Mix(p0, p1, l * 4.0f)
                             : (l < 0.55f) ? Mix(p1, p2, (l - 0.25f) / 0.30f)
                             : Mix(p2, p3, (l - 0.55f) / 0.45f);
                    c = Clamp01(Mix(p3 * 0.72f, dmg, bx * by));
                } else if (shader_id == 51) {
                    // GB Pocket Silver: crisp high-contrast silver-gray monochrome dot-matrix
                    const float l = Luma(col);
                    const Vec3 ink{0.12f, 0.14f, 0.13f};
                    const Vec3 bg{0.80f, 0.83f, 0.79f};
                    const Vec3 mono = Mix(ink, bg, Smoothstep(0.06f, 0.94f, l));
                    c = Clamp01(Mix(bg * 0.76f, mono, bx * by));
                } else if (shader_id == 52) {
                    // PSP Color: vivid wide-gamut + subtle horizontal LCD scanline
                    const Vec3 psp{
                        col.r * 1.16f - col.g * 0.08f - col.b * 0.04f,
                        -col.r * 0.04f + col.g * 1.12f - col.b * 0.04f,
                        -col.r * 0.03f - col.g * 0.07f + col.b * 1.18f,
                    };
                    c = Clamp01(psp * (0.86f + 0.18f * by));
                } else {
                    // NDS LCD Grid: warm dual-screen gamma + distinct dark pixel grid
                    const Vec3 nds{std::pow(Clamp01(col.r), 1.15f) * 1.06f,
                                   std::pow(Clamp01(col.g), 1.14f) * 1.01f,
                                   std::pow(Clamp01(col.b), 1.16f) * 0.93f};
                    c = Clamp01(nds * (0.62f + 0.46f * (bx * by)));
                }
            }
            // =========================================================================
            // GROUP 6: Sharpening & Micro-Contrast (54..58)
            // =========================================================================
            else if (shader_id >= 54 && shader_id <= 58) {
                const Vec3 cC = hi_s.Fetch(x, y);
                const Vec3 cN = hi_s.Fetch(x, y - 1);
                const Vec3 cS = hi_s.Fetch(x, y + 1);
                const Vec3 cW = hi_s.Fetch(x - 1, y);
                const Vec3 cE = hi_s.Fetch(x + 1, y);
                const Vec3 cNW = hi_s.Fetch(x - 1, y - 1);
                const Vec3 cNE = hi_s.Fetch(x + 1, y - 1);
                const Vec3 cSW = hi_s.Fetch(x - 1, y + 1);
                const Vec3 cSE = hi_s.Fetch(x + 1, y + 1);
                const Vec3 avg4 = (cN + cS + cW + cE) * 0.25f;
                const Vec3 avg8 = (cN + cS + cW + cE + cNW + cNE + cSW + cSE) * 0.125f;

                if (shader_id == 54) {
                    // AMD CAS (contrast-adaptive crisp edge sharpening)
                    const Vec3 mn = MinV(cC, MinV(MinV(cN, cS), MinV(cW, cE)));
                    const Vec3 mx = MaxV(cC, MaxV(MaxV(cN, cS), MaxV(cW, cE)));
                    const Vec3 amp{
                        std::sqrt(Clamp01(std::min(mn.r, 1.0f - mx.r) / std::max(mx.r, 0.001f))),
                        std::sqrt(Clamp01(std::min(mn.g, 1.0f - mx.g) / std::max(mx.g, 0.001f))),
                        std::sqrt(Clamp01(std::min(mn.b, 1.0f - mx.b) / std::max(mx.b, 0.001f))),
                    };
                    c = Clamp01(cC + (cC - avg4) * (amp * 2.2f + Vec3(0.45f)));
                } else if (shader_id == 55) {
                    // LumaSharpen (luma-only halo-free crispness)
                    const float ld = std::clamp((Luma(cC) - Luma(avg8)) * 2.4f, -0.32f, 0.32f);
                    c = Clamp01(cC + Vec3(ld));
                } else if (shader_id == 56) {
                    // AdaptiveSharpen (strong micro-contrast & shadow pop)
                    const Vec3 diff = cC - avg8;
                    const float edge = std::sqrt(diff.r * diff.r + diff.g * diff.g + diff.b * diff.b);
                    const float w = 2.6f - 1.4f * Smoothstep(0.05f, 0.35f, edge);
                    c = Clamp01(cC + diff * w);
                } else if (shader_id == 57) {
                    // FineSharp (nonlinear micro-detail accent)
                    const Vec3 d = cC - avg4;
                    auto nl = [](float v) {
                        return (v >= 0.0f ? 1.0f : -1.0f) * std::pow(std::abs(v), 0.72f) * 1.15f;
                    };
                    c = Clamp01(cC + Vec3(nl(d.r), nl(d.g), nl(d.b)));
                } else {
                    // Fast-Sharpen (clean direct unsharp mask)
                    c = Clamp01(cC + (cC - avg4) * 1.25f);
                }
            }
            // =========================================================================
            // GROUP 7: Anti-Aliasing, De-Dithering & Debanding (59..64)
            // =========================================================================
            else if (shader_id >= 59 && shader_id <= 64) {
                const Vec3 cC = hi_s.Fetch(x, y);
                const Vec3 cN = hi_s.Fetch(x, y - 1);
                const Vec3 cS = hi_s.Fetch(x, y + 1);
                const Vec3 cW = hi_s.Fetch(x - 1, y);
                const Vec3 cE = hi_s.Fetch(x + 1, y);
                const Vec3 cNW = hi_s.Fetch(x - 1, y - 1);
                const Vec3 cNE = hi_s.Fetch(x + 1, y - 1);
                const Vec3 cSW = hi_s.Fetch(x - 1, y + 1);
                const Vec3 cSE = hi_s.Fetch(x + 1, y + 1);

                if (shader_id == 59 || shader_id == 60) {
                    // SMAA Ultra (59) / FXAA Quality (60)
                    const float lNW = Luma(cNW), lNE = Luma(cNE), lSW = Luma(cSW), lSE = Luma(cSE), lM = Luma(cC);
                    const float lMin = std::min({lM, lNW, lNE, lSW, lSE});
                    const float lMax = std::max({lM, lNW, lNE, lSW, lSE});
                    c = cC;
                    if ((lMax - lMin) >= std::max(0.03f, lMax * 0.12f)) {
                        float dx = -((lNW + lNE) - (lSW + lSE));
                        float dy = ((lNW + lSW) - (lNE + lSE));
                        const float red = std::max((lNW + lNE + lSW + lSE) * 0.03125f, 1.0f / 128.0f);
                        const float rcp = 1.0f / (std::min(std::abs(dx), std::abs(dy)) + red);
                        const float span = (shader_id == 59) ? 6.0f : 3.5f;
                        dx = std::clamp(dx * rcp, -span, span) / static_cast<float>(hi_w);
                        dy = std::clamp(dy * rcp, -span, span) / static_cast<float>(hi_h);
                        const Vec3 a = (hi_s.SampleLinear(u - dx * 0.25f, v - dy * 0.25f) +
                                        hi_s.SampleLinear(u + dx * 0.25f, v + dy * 0.25f)) * 0.5f;
                        const Vec3 b = a * 0.5f +
                                       (hi_s.SampleLinear(u - dx * 0.5f, v - dy * 0.5f) +
                                        hi_s.SampleLinear(u + dx * 0.5f, v + dy * 0.5f)) * 0.25f;
                        const float lB = Luma(b);
                        c = (lB < lMin || lB > lMax) ? a : b;
                    }
                } else if (shader_id == 61) {
                    // Temporal Soft AA (filmic soft anti-shimmer)
                    const Vec3 avg = (cC * 2.0f + cN + cS + cW + cE) * (1.0f / 6.0f);
                    const float edge = std::abs(Luma(cC) - Luma(avg));
                    c = Mix(cC, avg, Smoothstep(0.008f, 0.10f, edge) * 0.85f);
                } else if (shader_id == 62) {
                    // Deband Pro (visibly smooths quantized sky bands!)
                    const float r1 = Hash12(static_cast<float>(x) + 1.7f, static_cast<float>(y) + 3.1f);
                    const float r2 = Hash12(static_cast<float>(y) + 5.3f, static_cast<float>(x) + 2.9f);
                    const float ox = std::cos(r1 * 6.28318f) * (2.0f + r2 * 14.0f) / static_cast<float>(hi_w);
                    const float oy = std::sin(r1 * 6.28318f) * (2.0f + r2 * 14.0f) / static_cast<float>(hi_h);
                    const Vec3 avg = (hi_s.SampleLinear(u + ox, v + oy) + hi_s.SampleLinear(u - ox, v - oy) +
                                      hi_s.SampleLinear(u + oy, v - ox) + hi_s.SampleLinear(u - oy, v + ox)) *
                                     0.25f;
                    const float df = std::max({std::abs(cC.r - avg.r), std::abs(cC.g - avg.g), std::abs(cC.b - avg.b)});
                    const float fac = 1.0f - Smoothstep(0.015f, 0.085f, df);
                    c = Clamp01(Mix(cC, avg + Vec3((r1 - 0.5f) * 0.012f), fac));
                } else {
                    // MDAPT (63) / GDAPT (64): de-dithering checkerboard/vertical patterns in sky cloud!
                    const Vec3 pC = low_s.SampleNearest(u, v);
                    const Vec3 pW = low_s.SampleNearest(u - inv_lx, v);
                    const Vec3 pE = low_s.SampleNearest(u + inv_lx, v);
                    const Vec3 pN = low_s.SampleNearest(u, v - inv_ly);
                    const Vec3 pS = low_s.SampleNearest(u, v + inv_ly);
                    auto d3 = [](const Vec3& a, const Vec3& b) {
                        return std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b);
                    };
                    const bool h_alt = d3(pW, pE) < 0.12f && d3(pC, pW) > 0.08f;
                    const bool v_alt = d3(pN, pS) < 0.12f && d3(pC, pN) > 0.08f;
                    c = pC;
                    if (h_alt && v_alt) {
                        c = (pC * 2.0f + pN + pS + pW + pE) * (1.0f / 6.0f);
                    } else if (h_alt || shader_id == 64) {
                        const float w = h_alt ? 0.52f : Clamp01(1.0f - d3(pW, pE) * 4.0f) * 0.35f;
                        c = Mix(pC, (pW + pE) * 0.5f, w);
                    }
                }
            }
            // =========================================================================
            // GROUP 8: Cinema, Color Grading, HDR & Retro FX (65..74) - 10 DISTINCT STYLES
            // =========================================================================
            else {
                const Vec3 cC = hi_s.Fetch(x, y);
                if (shader_id == 65) {
                    // Fake HDR + Vibrance & Bloom
                    const Vec3 bloom = hi_s.SampleBloom9(u, v, 4.5f);
                    Vec3 hdr = cC + MaxV(bloom - Vec3(0.28f), Vec3(0.0f)) * 0.80f;
                    hdr = Clamp01((hdr - Vec3(0.5f)) * 1.24f + Vec3(0.5f));
                    const float l = Luma(hdr);
                    const float sat = std::max({hdr.r, hdr.g, hdr.b}) - std::min({hdr.r, hdr.g, hdr.b});
                    c = Clamp01(Mix(Vec3(l), hdr, 1.0f + (1.0f - sat) * 0.55f));
                } else if (shader_id == 66) {
                    // Switch OLED Vivid (deep true blacks + punchy DCI-P3 saturation)
                    Vec3 oled{Smoothstep(0.05f, 0.96f, cC.r), Smoothstep(0.05f, 0.96f, cC.g),
                              Smoothstep(0.05f, 0.96f, cC.b)};
                    const float l = Luma(oled);
                    c = Clamp01(Mix(Vec3(l), oled, 1.48f));
                } else if (shader_id == 67) {
                    // VHS Pro Tape (animated wave, tracking bar, chroma shift, magnetic noise)
                    const float wave = std::sin(v * 18.0f + u_time * 4.0f) * 0.005f;
                    const float band = Smoothstep(0.92f, 1.0f, std::sin(v * 4.0f - u_time * 1.8f));
                    const float vu = Clamp01(u + wave + band * 0.025f);
                    const float l = Luma(hi_s.SampleLinear(vu, v));
                    const Vec3 chr = (hi_s.SampleLinear(vu - 7.0f / hi_w, v) +
                                      hi_s.SampleLinear(vu + 7.0f / hi_w, v)) *
                                     0.5f;
                    Vec3 vhs = chr + Vec3(l - Luma(chr));
                    const float scan = 0.84f + 0.20f * std::abs(std::sin(v * 120.0f * PI));
                    const float noise = (Hash12(static_cast<float>(x) + u_time * 60.0f,
                                                static_cast<float>(y) + u_time * 17.0f) -
                                         0.5f) *
                                        (0.09f + band * 0.30f);
                    c = Clamp01(vhs * scan + Vec3(noise));
                } else if (shader_id == 68) {
                    // NTSC Adaptive Composite (rainbow composite fringe on horizontal edges!)
                    const Vec3 cW = hi_s.Fetch(x - 2, y);
                    const Vec3 cE = hi_s.Fetch(x + 2, y);
                    const float phase = (static_cast<float>(x) + static_cast<float>(y) * 2.0f) * (PI * 0.5f);
                    const float luma_edge = Luma(cE) - Luma(cW);
                    const Vec3 bleed = (cW + cC * 2.0f + cE) * 0.25f;
                    Vec3 comp = Vec3(Luma(cC)) + (bleed - Vec3(Luma(bleed)));
                    comp = comp + Vec3(std::sin(phase), std::sin(phase + 2.094f), std::sin(phase + 4.188f)) *
                                      (luma_edge * 0.55f);
                    c = Clamp01(comp);
                } else if (shader_id == 69) {
                    // 35mm Film Grain & Red-Orange Emulsion Halation
                    const Vec3 bloom = hi_s.SampleBloom9(u, v, 5.0f);
                    const Vec3 hal = MaxV(bloom - Vec3(0.42f), Vec3(0.0f)) * Vec3(1.10f, 0.34f, 0.08f);
                    Vec3 film = Clamp01(cC + hal);
                    film = {std::pow(film.r, 0.94f), std::pow(film.g, 0.99f), std::pow(film.b, 1.12f)};
                    const float grain = (Hash12(static_cast<float>(x) + Fract(u_time * 24.0f) * 100.0f,
                                                static_cast<float>(y)) -
                                         0.5f) *
                                        0.10f;
                    c = Clamp01(film + Vec3(grain * (1.0f - Luma(film) * 0.45f)));
                } else if (shader_id == 70) {
                    // Technicolor 2-Strip Cinema (vivid crimson & teal-cyan)
                    const float cyan = cC.g * 0.62f + cC.b * 0.38f;
                    Vec3 tech{cC.r * 1.24f, cyan * 0.98f, cyan * 0.86f};
                    tech = Mix(Vec3(Luma(cC)), tech, 1.38f);
                    const float vv = u * (1.0f - u) * v * (1.0f - v) * 15.0f;
                    c = Clamp01(tech * Clamp01(std::pow(std::max(vv, 0.0f), 0.20f)));
                } else if (shader_id == 71) {
                    // Cel-Shading / Comic Ink (bold Sobel black ink outlines + quantized cel bands!)
                    const float lNW = Luma(hi_s.Fetch(x - 1, y - 1)), lN = Luma(hi_s.Fetch(x, y - 1)),
                                lNE = Luma(hi_s.Fetch(x + 1, y - 1));
                    const float lW = Luma(hi_s.Fetch(x - 1, y)), lE = Luma(hi_s.Fetch(x + 1, y));
                    const float lSW = Luma(hi_s.Fetch(x - 1, y + 1)), lS = Luma(hi_s.Fetch(x, y + 1)),
                                lSE = Luma(hi_s.Fetch(x + 1, y + 1));
                    const float gx = (-lNW - 2.0f * lW - lSW) + (lNE + 2.0f * lE + lSE);
                    const float gy = (-lNW - 2.0f * lN - lNE) + (lSW + 2.0f * lS + lSE);
                    const float edge = std::sqrt(gx * gx + gy * gy);
                    const float ink = 1.0f - Smoothstep(0.18f, 0.48f, edge);
                    const float l = Luma(cC);
                    const float cel_l = std::floor(l * 5.0f + 0.5f) / 5.0f;
                    Vec3 cel = cC * (Mix(Vec3(l), Vec3(cel_l), 0.65f).r / std::max(l, 0.001f));
                    cel = Mix(Vec3(Luma(cel)), cel, 1.32f);
                    c = Clamp01(cel * ink);
                } else if (shader_id == 72) {
                    // Sepia Vintage (warm antique sepia photograph + dark vignette)
                    const Vec3 sep{
                        cC.r * 0.393f + cC.g * 0.769f + cC.b * 0.189f,
                        cC.r * 0.349f + cC.g * 0.686f + cC.b * 0.168f,
                        cC.r * 0.272f + cC.g * 0.534f + cC.b * 0.131f,
                    };
                    const float vv = u * (1.0f - u) * v * (1.0f - v) * 16.0f;
                    c = Clamp01(Mix(cC, sep, 0.92f) * Clamp01(std::pow(std::max(vv, 0.0f), 0.26f)));
                } else if (shader_id == 73) {
                    // Night Vision Goggles (green tactical NVG phosphor + grain + round scope vignette)
                    const float l = Luma(cC);
                    const float bl = Luma(hi_s.SampleBloom9(u, v, 3.5f));
                    const float amp = std::pow(Clamp01(l * 1.45f + bl * 0.50f), 0.70f);
                    const float scan = 0.82f + 0.26f * std::abs(std::sin(v * 140.0f * PI));
                    const float noise = (Hash12(static_cast<float>(x) + u_time * 90.0f,
                                                static_cast<float>(y) + u_time * 31.0f) -
                                         0.5f) *
                                        0.14f;
                    const float nvg = Clamp01(amp * scan + noise);
                    const Vec3 phos{nvg * nvg * 0.20f, nvg * 1.08f, nvg * nvg * 0.26f};
                    const float vv = u * (1.0f - u) * v * (1.0f - v) * 18.0f;
                    c = Clamp01(phos * Clamp01(std::pow(std::max(vv, 0.0f), 0.36f)));
                } else {
                    // Kawase Glow (74: atmospheric neon multi-radius bloom + subtle scanlines)
                    const Vec3 b1 = hi_s.SampleBloom9(u, v, 3.0f);
                    const Vec3 b2 = hi_s.SampleBloom9(u, v, 7.5f);
                    const Vec3 glow = MaxV((b1 + b2) * 0.5f - Vec3(0.20f), Vec3(0.0f)) * 1.15f;
                    const float scan = 0.90f + 0.14f * std::abs(std::sin(v * 130.0f * PI));
                    c = Clamp01((cC + glow) * scan);
                }
            }

            out_row[x] = ToQRgb(c);
        }
    }

    return dst;
}

} // namespace StormShaders::Preview
