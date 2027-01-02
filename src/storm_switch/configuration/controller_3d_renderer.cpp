// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/configuration/controller_3d_renderer.h"
#include "storm_switch/configuration/controller_3d_atlas.h"
#include "storm_switch/configuration/controller_3d_mesh.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace Storm3D {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator*(const Vec3& a, const Vec3& b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }
inline Vec3 Normalize(const Vec3& a) {
    const float len = Length(a);
    return len > 1e-6f ? a * (1.0f / len) : Vec3{0.0f, 0.0f, 1.0f};
}
inline Vec3 Lerp(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }
inline float Clamp01(float x) { return std::clamp(x, 0.0f, 1.0f); }

// Fast precomputed sRGB <-> linear LUTs (eliminates per-pixel std::pow in CPU fallback)
struct ColorLuts {
    std::array<float, 256> srgb8_to_lin{};
    std::array<u8, 4096> lin_to_srgb8{};

    ColorLuts() {
        for (int i = 0; i < 256; ++i) {
            srgb8_to_lin[i] = std::pow(static_cast<float>(i) / 255.0f, 2.2f);
        }
        for (int i = 0; i < 4096; ++i) {
            const float lin = static_cast<float>(i) / 4095.0f;
            lin_to_srgb8[i] = static_cast<u8>(
                std::clamp(std::pow(lin, 1.0f / 2.2f) * 255.0f + 0.5f, 0.0f, 255.0f));
        }
    }
};

const ColorLuts& GetColorLuts() {
    static const ColorLuts kLuts;
    return kLuts;
}

inline Vec3 Rgb(int r, int g, int b) {
    const auto& luts = GetColorLuts();
    return {
        luts.srgb8_to_lin[std::clamp(r, 0, 255)],
        luts.srgb8_to_lin[std::clamp(g, 0, 255)],
        luts.srgb8_to_lin[std::clamp(b, 0, 255)],
    };
}

inline u8 LinToSrgb8(float lin) {
    const int idx = static_cast<int>(Clamp01(lin) * 4095.0f + 0.5f);
    return GetColorLuts().lin_to_srgb8[idx];
}

inline float Pow5(float x) {
    const float x2 = x * x;
    return x2 * x2 * x;
}

inline Vec3 ApplyPartTransform(const PartTransform& tf, const Vec3& p) {
    if (tf.identity) return p;
    return tf.rot.Mul(p - tf.pivot) + tf.pivot + tf.translate;
}

inline Vec3 ApplyPartNormal(const PartTransform& tf, const Vec3& n) {
    if (tf.identity) return n;
    return Normalize(tf.rot.Mul(n));
}

inline Vec3 SampleLinearRGB(const QImage& img, float u, float v) {
    const auto& luts = GetColorLuts();
    const int w = img.width();
    const int h = img.height();
    const float fx = std::clamp(u, 0.0f, 0.9999f) * static_cast<float>(w - 1);
    const float fy = std::clamp(v, 0.0f, 0.9999f) * static_cast<float>(h - 1);
    const int x0 = static_cast<int>(fx);
    const int y0 = static_cast<int>(fy);
    const int x1 = std::min(w - 1, x0 + 1);
    const int y1 = std::min(h - 1, y0 + 1);
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);

    const u8* r0 = img.constScanLine(y0);
    const u8* r1 = img.constScanLine(y1);
    auto rd = [&](const u8* row, int x) -> Vec3 {
        return {luts.srgb8_to_lin[row[x * 4 + 0]],
                luts.srgb8_to_lin[row[x * 4 + 1]],
                luts.srgb8_to_lin[row[x * 4 + 2]]};
    };
    const Vec3 c00 = rd(r0, x0);
    const Vec3 c10 = rd(r0, x1);
    const Vec3 c01 = rd(r1, x0);
    const Vec3 c11 = rd(r1, x1);
    return Lerp(Lerp(c00, c10, tx), Lerp(c01, c11, tx), ty);
}

inline Vec3 SampleMaterialRGB(const QImage& img, float u, float v) {
    const int w = img.width();
    const int h = img.height();
    const int x = std::clamp(static_cast<int>(u * static_cast<float>(w - 1) + 0.5f), 0, w - 1);
    const int y = std::clamp(static_cast<int>(v * static_cast<float>(h - 1) + 0.5f), 0, h - 1);
    const u8* row = img.constScanLine(y);
    return {row[x * 4 + 0] * (1.0f / 255.0f),
            row[x * 4 + 1] * (1.0f / 255.0f),
            row[x * 4 + 2] * (1.0f / 255.0f)};
}

inline Vec3 ACESFilmic(const Vec3& x) {
    auto f = [](float v) {
        return Clamp01((v * (2.51f * v + 0.03f)) / (v * (2.43f * v + 0.59f) + 0.14f));
    };
    return {f(x.x), f(x.y), f(x.z)};
}

void AddPlayerLedsSimple(ControllerMesh& mesh, float y, float z, float spacing) {
    static constexpr std::array<RegionId, 4> kLedRegions = {
        RegionId::LedPlayer0, RegionId::LedPlayer1, RegionId::LedPlayer2, RegionId::LedPlayer3};
    for (int i = 0; i < 4; ++i) {
        const float x = (static_cast<float>(i) - 1.5f) * spacing;
        AddSculptedBox(mesh, {x, y, z}, {2.4f, 1.1f, 0.85f}, 0.45f, 0.0f, 3, 2, 2,
                       PartId::Body, kLedRegions[i]);
    }
}

void BuildJoyConHalf(ControllerMesh& mesh, bool is_right, float x_off, bool is_switch2,
                     bool show_rail, bool with_c_btn) {
    const float sx = is_right ? 1.0f : -1.0f;
    const float half_w = is_switch2 ? 23.0f : 20.5f;
    const float half_h = is_switch2 ? 60.0f : 53.0f;
    const float half_d = is_switch2 ? 15.0f : 13.5f;
    const RegionId body_reg = is_right ? RegionId::RightGrip : RegionId::LeftGrip;

    AddSculptedBox(mesh, {x_off, 0.0f, 0.0f}, {half_w, half_h, half_d}, 17.5f, 3.2f,
                   14, 16, 6, PartId::Body, body_reg);
    AddSculptedBox(mesh, {x_off + sx * 2.0f, 18.0f, -half_d * 0.72f},
                   {half_w * 0.80f, half_h * 0.40f, 5.2f}, 9.5f, 1.4f,
                   8, 8, 3, PartId::Body, body_reg);

    auto jc_frame = [&](float gx, float gy) -> LocalFrame {
        const float nx = std::clamp((gx - x_off) / half_w, -0.95f, 0.95f);
        const float ny = std::clamp(gy / half_h, -0.95f, 0.95f);
        const float r2 = std::min(0.95f, nx * nx + ny * ny);
        const float z = half_d * std::pow(std::max(0.05f, 1.0f - r2 * 0.32f), 0.55f) + 3.0f * (1.0f - r2);
        return MakeFrameFromNormal({gx, gy, z - 0.5f}, {0.0f, 0.0f, 1.0f});
    };

    if (show_rail) {
        const float rail_x = x_off - sx * (half_w + 1.8f);
        AddSculptedBox(mesh, {rail_x, 0.0f, -1.0f}, {2.6f, half_h * 0.86f, 6.2f}, 1.5f, 0.0f,
                       4, 10, 2, PartId::Body, RegionId::Rail);
        SetPartPivot(mesh, PartId::BtnSL, {rail_x - sx * 2.2f, 18.0f, -1.0f}, {-sx, 0.0f, 0.0f});
        AddSculptedBox(mesh, {rail_x - sx * 2.2f, 18.0f, -1.0f}, {1.6f, 7.5f, 3.5f}, 0.8f, 0.2f,
                       3, 4, 2, PartId::BtnSL, RegionId::ButtonDark);
        SetPartPivot(mesh, PartId::BtnSR, {rail_x - sx * 2.2f, -18.0f, -1.0f}, {-sx, 0.0f, 0.0f});
        AddSculptedBox(mesh, {rail_x - sx * 2.2f, -18.0f, -1.0f}, {1.6f, 7.5f, 3.5f}, 0.8f, 0.2f,
                       3, 4, 2, PartId::BtnSR, RegionId::ButtonDark);
        if (is_switch2 && is_right) {
            AddSculptedBox(mesh, {rail_x - sx * 2.5f, 0.0f, -1.0f}, {0.9f, 5.0f, 3.0f}, 0.4f, 0.0f,
                           2, 2, 1, PartId::Body, RegionId::IrWindow);
        }
    }

    const PartId bump_id = is_right ? PartId::BtnR : PartId::BtnL;
    const PartId trig_id = is_right ? PartId::BtnZR : PartId::BtnZL;
    SetPartPivot(mesh, bump_id, {x_off + sx * 2.0f, half_h + 1.0f, 2.0f}, {0.0f, 1.0f, 0.0f});
    AddSculptedBox(mesh, {x_off + sx * 2.0f, half_h + 2.0f, 2.0f},
                   {half_w * 0.72f, 4.0f, 6.8f}, 3.5f, 0.8f, 6, 3, 2, bump_id, body_reg);

    SetPartPivot(mesh, trig_id, {x_off + sx * 2.0f, half_h - 4.0f, -half_d * 0.4f}, {0.0f, 0.65f, -0.75f});
    AddSculptedBox(mesh, {x_off + sx * 2.0f, half_h - 6.0f, -half_d - 2.0f},
                   {half_w * 0.66f, 8.5f, 5.8f}, 3.5f, 1.0f, 6, 4, 2, trig_id, RegionId::Trigger);

    if (!is_right) {
        AddPhotorealStickAssembly(mesh, jc_frame(x_off, 24.0f), 11.4f, 9.6f, 7.2f,
                                  PartId::StickL, RegionId::StickRingL, RegionId::StickCap, false, false);
        SetPartPivot(mesh, PartId::DPad, {x_off, -10.0f, half_d + 1.0f}, {0.0f, 0.0f, 1.0f});
        AddAcrylicFaceButton(mesh, jc_frame(x_off, 1.5f), 4.2f, 3.4f, 0.7f, PartId::DPad, RegionId::ButtonDark, true);
        AddAcrylicFaceButton(mesh, jc_frame(x_off, -21.5f), 4.2f, 3.4f, 0.7f, PartId::DPad, RegionId::ButtonDark, true);
        AddAcrylicFaceButton(mesh, jc_frame(x_off - 11.0f, -10.0f), 4.2f, 3.4f, 0.7f, PartId::DPad, RegionId::ButtonDark, true);
        AddAcrylicFaceButton(mesh, jc_frame(x_off + 11.0f, -10.0f), 4.2f, 3.4f, 0.7f, PartId::DPad, RegionId::ButtonDark, true);
        AddExtrudedPlusMinus(mesh, jc_frame(x_off + 10.5f, 41.0f), false, PartId::BtnMinus);

        const LocalFrame cf = jc_frame(x_off + 8.5f, -33.0f);
        SetPartPivot(mesh, PartId::BtnCapture, cf.origin, cf.n);
        LocalFrame cap_f = cf;
        cap_f.origin = cf.Point(0.0f, 0.0f, 1.4f);
        AddSculptedBoxFramed(mesh, cap_f, {3.2f, 3.2f, 1.5f}, 0.8f, 0.25f, 4, 4, 2,
                             PartId::BtnCapture, RegionId::ButtonDark, false, false, 1.0f, true);
    } else {
        struct Btn { PartId id; RegionId reg; float x; float y; };
        for (const auto& b : std::array<Btn, 4>{{
                 {PartId::BtnX, RegionId::ButtonX, x_off, 33.0f},
                 {PartId::BtnY, RegionId::ButtonY, x_off - 11.0f, 22.0f},
                 {PartId::BtnA, RegionId::ButtonA, x_off + 11.0f, 22.0f},
                 {PartId::BtnB, RegionId::ButtonB, x_off, 11.0f}}}) {
            AddAcrylicFaceButton(mesh, jc_frame(b.x, b.y), 4.3f, 3.6f, 1.0f, b.id, b.reg, true);
        }
        AddPhotorealStickAssembly(mesh, jc_frame(x_off, -12.0f), 11.4f, 9.6f, 7.2f,
                                  PartId::StickR, RegionId::StickRingR, RegionId::StickCap, false, false);
        AddExtrudedPlusMinus(mesh, jc_frame(x_off - 10.5f, 41.0f), true, PartId::BtnPlus);

        const LocalFrame hf = jc_frame(x_off - 8.5f, -33.0f);
        AddLathe(mesh, hf, {{4.5f, 0.1f, 0.8f}, {4.3f, 0.9f, 1.0f}, {3.5f, 0.9f, 1.0f}, {3.3f, 0.1f, 0.8f}},
                 24, PartId::Body, RegionId::LedHome);
        AddAcrylicFaceButton(mesh, hf, 3.3f, 2.4f, 0.55f, PartId::BtnHome, RegionId::ButtonDark, false);

        if (with_c_btn) {
            const LocalFrame cbf = jc_frame(x_off - 8.5f, -43.5f);
            SetPartPivot(mesh, PartId::BtnC, cbf.origin, cbf.n);
            LocalFrame c2 = cbf;
            c2.origin = cbf.Point(0.0f, 0.0f, 1.4f);
            AddSculptedBoxFramed(mesh, c2, {3.0f, 3.0f, 1.4f}, 0.7f, 0.22f, 4, 4, 2,
                                 PartId::BtnC, RegionId::ButtonDark, false, false, 1.0f, true);
        }
        AddSculptedBox(mesh, {x_off, -half_h - 0.8f, -1.0f}, {9.0f, 1.2f, 5.2f}, 0.8f, 0.0f,
                       4, 2, 2, PartId::Body, RegionId::IrWindow);
    }
}

void BuildDualJoyConMesh(ControllerMesh& mesh, bool is_switch2) {
    mesh.style = is_switch2 ? Core::HID::NpadStyleIndex::JoyconDual2 : Core::HID::NpadStyleIndex::JoyconDual;
    mesh.camera_base_dist = 325.0f;
    mesh.base_radius = 122.0f;
    AddSculptedBox(mesh, {0.0f, 2.0f, -4.0f}, {38.0f, 44.0f, 14.5f}, 8.0f, 1.8f,
                   10, 10, 4, PartId::Body, RegionId::TopBezel);
    AddPlayerLedsSimple(mesh, -26.0f, 10.6f, 6.2f);
    BuildJoyConHalf(mesh, false, -52.0f, is_switch2, false, false);
    BuildJoyConHalf(mesh, true, 52.0f, is_switch2, false, is_switch2);
    BakeCreviceAO(mesh);
}

void BuildSingleJoyConMesh(ControllerMesh& mesh, bool is_right, bool is_switch2) {
    mesh.style = is_right
        ? (is_switch2 ? Core::HID::NpadStyleIndex::JoyconRight2 : Core::HID::NpadStyleIndex::JoyconRight)
        : (is_switch2 ? Core::HID::NpadStyleIndex::JoyconLeft2 : Core::HID::NpadStyleIndex::JoyconLeft);
    mesh.camera_base_dist = 270.0f;
    mesh.base_radius = 85.0f;
    BuildJoyConHalf(mesh, is_right, 0.0f, is_switch2, true, is_switch2 && is_right);
    BakeCreviceAO(mesh);
}

void BuildHandheldMesh(ControllerMesh& mesh, bool is_switch2) {
    mesh.style = is_switch2 ? Core::HID::NpadStyleIndex::Handheld2 : Core::HID::NpadStyleIndex::Handheld;
    mesh.camera_base_dist = 420.0f;
    mesh.base_radius = 165.0f;
    const float tablet_w = is_switch2 ? 98.0f : 86.0f;
    const float tablet_h = is_switch2 ? 58.0f : 52.0f;
    const float tablet_d = is_switch2 ? 9.5f : 8.8f;

    AddSculptedBox(mesh, {0.0f, 0.0f, -2.0f}, {tablet_w, tablet_h, tablet_d}, 6.0f, 0.8f,
                   14, 10, 4, PartId::Body, RegionId::Shell);
    AddSculptedBox(mesh, {0.0f, 0.0f, tablet_d - 1.1f}, {tablet_w - 5.5f, tablet_h - 5.5f, 1.2f}, 2.0f, 0.0f,
                   10, 8, 2, PartId::Body, RegionId::ScreenGlass);
    AddSculptedBox(mesh, {22.0f, tablet_h + 0.5f, -2.0f}, {18.0f, 1.4f, 3.8f}, 0.8f, 0.0f,
                   4, 2, 1, PartId::Body, RegionId::PortMetal);
    AddSculptedBox(mesh, {-tablet_w * 0.55f, tablet_h + 0.9f, -2.0f}, {10.0f, 1.4f, 2.5f}, 0.5f, 0.0f,
                   3, 2, 1, PartId::Body, RegionId::ButtonDark);
    AddSculptedBox(mesh, {0.0f, -tablet_h * 0.35f, -tablet_d - 2.3f},
                   {tablet_w * 0.86f, tablet_h * 0.42f, 1.2f}, 2.0f, 0.0f,
                   6, 4, 2, PartId::Body, RegionId::TopBezel);

    const float jc_x = tablet_w + (is_switch2 ? 22.0f : 19.5f);
    BuildJoyConHalf(mesh, false, -jc_x, is_switch2, false, false);
    BuildJoyConHalf(mesh, true, jc_x, is_switch2, false, is_switch2);
    BakeCreviceAO(mesh);
}

void BuildGameCubeMesh(ControllerMesh& mesh, bool is_switch2) {
    mesh.style = is_switch2 ? Core::HID::NpadStyleIndex::GameCube2 : Core::HID::NpadStyleIndex::GameCube;
    mesh.camera_base_dist = 345.0f;
    mesh.base_radius = 135.0f;

    AddSculptedBox(mesh, {0.0f, 10.0f, 0.0f}, {70.0f, 35.0f, 20.5f}, 28.0f, 6.2f,
                   18, 12, 6, PartId::Body, RegionId::Shell, true, false, 0.92f);
    AddSculptedBox(mesh, {-42.5f, 13.0f, 7.5f}, {26.0f, 25.0f, 16.5f}, 22.0f, 3.2f,
                   14, 12, 5, PartId::Body, RegionId::Shell, true);
    AddSculptedBox(mesh, { 42.5f, 13.0f, 7.5f}, {26.0f, 25.0f, 16.5f}, 22.0f, 3.2f,
                   14, 12, 5, PartId::Body, RegionId::Shell, true);

    const std::vector<Vec3> left_ctrl = {
        {-48.0f, 12.0f, 4.0f}, {-57.5f, -8.0f, -2.0f}, {-62.5f, -32.0f, -9.0f},
        {-63.5f, -56.0f, -16.0f}, {-60.5f, -72.0f, -20.0f},
    };
    const std::vector<float> grx = {20.0f, 17.5f, 15.0f, 12.8f, 9.5f};
    const std::vector<float> grz = {18.0f, 16.5f, 14.5f, 12.2f, 9.2f};
    AddCatmullRomGrip(mesh, left_ctrl, grx, grz, 20, 32, 6, PartId::Body, RegionId::LeftGrip, false, false);
    std::vector<Vec3> right_ctrl = left_ctrl;
    for (auto& p : right_ctrl) p.x = -p.x;
    AddCatmullRomGrip(mesh, right_ctrl, grx, grz, 20, 32, 6, PartId::Body, RegionId::RightGrip, false, true);

    AddFingerScoopedTrigger(mesh, false, PartId::BtnZL);
    AddFingerScoopedTrigger(mesh, true, PartId::BtnZR);
    SetPartPivot(mesh, PartId::BtnR, {47.0f, 44.0f, 5.0f}, {0.15f, 0.96f, 0.2f});
    AddSculptedBox(mesh, {47.0f, 45.0f, 5.0f}, {15.5f, 4.8f, 6.8f}, 3.5f, 0.8f,
                   6, 3, 2, PartId::BtnR, RegionId::ButtonZ, false, false, 1.0f, true);
    if (is_switch2) {
        SetPartPivot(mesh, PartId::BtnL, {-47.0f, 44.0f, 5.0f}, {-0.15f, 0.96f, 0.2f});
        AddSculptedBox(mesh, {-47.0f, 45.0f, 5.0f}, {15.5f, 4.8f, 6.8f}, 3.5f, 0.8f,
                       6, 3, 2, PartId::BtnL, RegionId::ButtonZ, false, false, 1.0f, true);
    }

    AddPhotorealStickAssembly(mesh, MakeFrameFromNormal({-43.0f, 14.0f, 25.0f}, {0.0f, 0.0f, 1.0f}),
                              14.0f, 11.6f, 8.8f, PartId::StickL, RegionId::StickRingL, RegionId::StickCap, true, false);
    AddPhotorealStickAssembly(mesh, MakeFrameFromNormal({24.0f, -11.0f, 20.5f}, {0.0f, 0.0f, 1.0f}),
                              10.5f, 8.2f, 8.0f, PartId::StickR, RegionId::StickRingR, RegionId::ButtonY, true, false);
    AddFilletedDPad(mesh, MakeFrameFromNormal({-24.0f, -11.0f, 20.2f}, {0.0f, 0.0f, 1.0f}), 10.5f, 3.8f, 4.2f);

    AddAcrylicFaceButton(mesh, MakeFrameFromNormal({43.0f, 14.0f, 25.2f}, {0.0f, 0.0f, 1.0f}),
                         8.6f, 4.6f, 1.8f, PartId::BtnA, RegionId::ButtonA, true);
    AddAcrylicFaceButton(mesh, MakeFrameFromNormal({29.0f, 4.5f, 24.4f}, {0.0f, 0.0f, 1.0f}),
                         4.8f, 4.2f, 1.0f, PartId::BtnB, RegionId::ButtonB, true);
    SetPartPivot(mesh, PartId::BtnX, {58.0f, 16.0f, 23.5f}, {0.0f, 0.0f, 1.0f});
    AddSculptedBox(mesh, {58.0f, 16.0f, 25.2f}, {4.2f, 9.2f, 3.2f}, 3.6f, 0.9f,
                   6, 8, 3, PartId::BtnX, RegionId::ButtonX, false, true, 1.0f, true);
    SetPartPivot(mesh, PartId::BtnY, {41.0f, 29.0f, 23.5f}, {0.0f, 0.0f, 1.0f});
    AddSculptedBox(mesh, {41.0f, 29.0f, 25.2f}, {9.2f, 4.2f, 3.2f}, 3.6f, 0.9f,
                   8, 6, 3, PartId::BtnY, RegionId::ButtonY, false, true, 1.0f, true);
    AddAcrylicFaceButton(mesh, MakeFrameFromNormal({0.0f, 14.0f, 24.2f}, {0.0f, 0.0f, 1.0f}),
                         4.1f, 3.2f, 0.6f, PartId::BtnPlus, RegionId::ButtonDark, true);
    BakeCreviceAO(mesh);
}

} // namespace

Controller3DRenderer::Controller3DRenderer() = default;

size_t Controller3DRenderer::StyleToCacheSlot(Core::HID::NpadStyleIndex style) {
    switch (style) {
    case Core::HID::NpadStyleIndex::Fullkey: return 0;
    case Core::HID::NpadStyleIndex::Fullkey2: return 1;
    case Core::HID::NpadStyleIndex::JoyconDual:
    case Core::HID::NpadStyleIndex::JoyconDual2: return 2;
    case Core::HID::NpadStyleIndex::JoyconLeft:
    case Core::HID::NpadStyleIndex::JoyconLeft2: return 3;
    case Core::HID::NpadStyleIndex::JoyconRight:
    case Core::HID::NpadStyleIndex::JoyconRight2: return 4;
    case Core::HID::NpadStyleIndex::Handheld:
    case Core::HID::NpadStyleIndex::Handheld2: return 5;
    case Core::HID::NpadStyleIndex::GameCube:
    case Core::HID::NpadStyleIndex::GameCube2: return 6;
    default: return 0;
    }
}

bool Controller3DRenderer::IsSwitch2Style(Core::HID::NpadStyleIndex s) {
    return s == Core::HID::NpadStyleIndex::Fullkey2 ||
           s == Core::HID::NpadStyleIndex::JoyconDual2 ||
           s == Core::HID::NpadStyleIndex::JoyconLeft2 ||
           s == Core::HID::NpadStyleIndex::JoyconRight2 ||
           s == Core::HID::NpadStyleIndex::Handheld2 ||
           s == Core::HID::NpadStyleIndex::GameCube2;
}

float Controller3DRenderer::PartPressedAmount(PartId part, const ControllerAnimState& a) {
    switch (part) {
    case PartId::BtnA: return a.a;
    case PartId::BtnB: return a.b;
    case PartId::BtnX: return a.x;
    case PartId::BtnY: return a.y;
    case PartId::BtnL: return a.l;
    case PartId::BtnR: return a.r;
    case PartId::BtnZL: return a.zl;
    case PartId::BtnZR: return a.zr;
    case PartId::BtnPlus: return a.plus;
    case PartId::BtnMinus: return a.minus;
    case PartId::BtnHome: return a.home;
    case PartId::BtnCapture: return a.capture;
    case PartId::BtnC: return a.c_btn;
    case PartId::BtnGL: return a.gl;
    case PartId::BtnGR: return a.gr;
    case PartId::BtnSL: return a.sl;
    case PartId::BtnSR: return a.sr;
    case PartId::DPad: return Clamp01(std::max({a.d_up, a.d_down, a.d_left, a.d_right}));
    case PartId::StickL: return a.l_stick_click;
    case PartId::StickR: return a.r_stick_click;
    default: return 0.0f;
    }
}

bool Controller3DRenderer::IsPartMappingHighlighted(PartId part, const ControllerAnimState& a) {
    if (a.mapping_highlight_button == -1 && a.mapping_highlight_stick == -1) return false;
    if (a.mapping_highlight_stick == 0 && part == PartId::StickL) return true;
    if (a.mapping_highlight_stick == 1 && part == PartId::StickR) return true;
    switch (a.mapping_highlight_button) {
    case 0: return part == PartId::BtnA;
    case 1: return part == PartId::BtnB;
    case 2: return part == PartId::BtnX;
    case 3: return part == PartId::BtnY;
    case 4: return part == PartId::StickL;
    case 5: return part == PartId::StickR;
    case 6: return part == PartId::BtnL;
    case 7: return part == PartId::BtnR;
    case 8: return part == PartId::BtnZL;
    case 9: return part == PartId::BtnZR;
    case 10: return part == PartId::BtnPlus;
    case 11: return part == PartId::BtnMinus;
    case 12: case 13: case 14: case 15: return part == PartId::DPad;
    case 16: case 20: return part == PartId::BtnSL;
    case 17: case 21: return part == PartId::BtnSR;
    case 18: return part == PartId::BtnHome;
    case 19: return part == PartId::BtnCapture;
    case 22: return part == PartId::BtnC;
    case 23: return part == PartId::BtnGL;
    case 24: return part == PartId::BtnGR;
    default: return false;
    }
}

void Controller3DRenderer::ComputePartTransforms(
    const ControllerMesh& mesh, const ControllerAnimState& anim,
    std::array<PartTransform, static_cast<size_t>(PartId::Count)>& out_tf) {
    for (size_t i = 0; i < out_tf.size(); ++i) {
        const PartId pid = static_cast<PartId>(i);
        out_tf[i] = PartTransform{};
        out_tf[i].pivot = mesh.pivots[i];
        const float pressed = PartPressedAmount(pid, anim);
        if (pid == PartId::BtnZL || pid == PartId::BtnZR) {
            if (pressed > 0.005f) {
                // Trigger hinges inward (negative X tilt swings lower face backward along -Z cleanly).
                const float ang = -pressed * 0.28f;
                out_tf[i].rot = Mat3::RotX(ang);
                out_tf[i].translate = {0.0f, -pressed * 0.5f, -pressed * 1.15f};
                out_tf[i].identity = false;
            }
        } else if (pid == PartId::DPad) {
            const float tilt_y = (anim.d_right - anim.d_left) * 0.22f;
            const float tilt_x = (anim.d_down - anim.d_up) * 0.22f;
            const float any_d = Clamp01(anim.d_up + anim.d_down + anim.d_left + anim.d_right);
            if (std::fabs(tilt_x) > 0.005f || std::fabs(tilt_y) > 0.005f || any_d > 0.005f) {
                out_tf[i].rot = Mat3::RotY(tilt_y) * Mat3::RotX(tilt_x);
                out_tf[i].translate = {0.0f, 0.0f, -any_d * 1.15f};
                out_tf[i].identity = false;
            }
        } else if (pid == PartId::StickL || pid == PartId::StickR) {
            const float sx = (pid == PartId::StickL) ? anim.l_stick_x : anim.r_stick_x;
            const float sy = (pid == PartId::StickL) ? anim.l_stick_y : anim.r_stick_y;
            if (std::fabs(sx) > 0.005f || std::fabs(sy) > 0.005f || pressed > 0.005f) {
                const Mat3 rot = Mat3::RotY(sx * 0.46f) * Mat3::RotX(-sy * 0.46f);
                out_tf[i].rot = rot;
                // Click depresses along the stick's own tilted shaft axis.
                const Vec3 shaft_axis = rot.Mul(Normalize(mesh.normals[i]));
                out_tf[i].translate = shaft_axis * (-pressed * 1.9f);
                out_tf[i].identity = false;
            }
        } else if (pressed > 0.005f) {
            // Shallow system buttons (+/-, Home, Capture) travel less so they never sink below bezels.
            const bool shallow_btn = (pid == PartId::BtnPlus || pid == PartId::BtnMinus ||
                                      pid == PartId::BtnHome || pid == PartId::BtnCapture ||
                                      pid == PartId::BtnC);
            const float travel = shallow_btn ? 1.15f : 2.15f;
            out_tf[i].translate = Normalize(mesh.normals[i]) * (-pressed * travel);
            out_tf[i].identity = false;
        }
    }
}

EditionPalette Controller3DRenderer::GetPalette(ControllerEdition edition,
                                                Core::HID::NpadStyleIndex style) {
    EditionPalette p{};
    p.shell = Rgb(36, 38, 46);
    p.left_grip = Rgb(30, 32, 40);
    p.right_grip = Rgb(30, 32, 40);
    p.top_bezel = Rgb(20, 22, 28);
    p.rail = Rgb(44, 48, 56);
    p.btn_face = Rgb(24, 26, 32);
    p.btn_a = p.btn_b = p.btn_x = p.btn_y = Rgb(24, 26, 32);
    p.btn_z = Rgb(92, 68, 178);
    p.btn_dark = Rgb(28, 30, 36);
    p.dpad = Rgb(30, 32, 38);
    p.stick_ring_l = p.stick_ring_r = Rgb(26, 28, 34);
    p.stick_cap = Rgb(32, 34, 40);
    p.stick_shaft = Rgb(156, 162, 174);
    p.trigger = Rgb(32, 34, 42);
    p.accent_primary = Rgb(0, 210, 255);
    p.accent_secondary = Rgb(220, 180, 90);
    p.home_led = Rgb(0, 210, 255);

    switch (edition) {
    case ControllerEdition::ClassicBlack:
        p.shell = Rgb(32, 34, 40);
        p.shell_opacity = 0.78f;
        p.translucent_shell = true;
        p.shell_roughness = 0.26f;
        break;
    case ControllerEdition::Splatoon2:
        p.shell = Rgb(32, 34, 42);
        p.left_grip = Rgb(36, 214, 96);
        p.right_grip = Rgb(236, 52, 134);
        p.accent_primary = Rgb(36, 214, 96);
        p.accent_secondary = Rgb(236, 52, 134);
        p.home_led = Rgb(36, 214, 96);
        p.shell_opacity = 0.80f;
        p.translucent_shell = true;
        p.shell_roughness = 0.26f;
        p.grip_roughness = 0.68f;
        p.decal_style = 4;
        break;
    case ControllerEdition::Xenoblade2:
        p.shell = Rgb(28, 25, 32);
        p.left_grip = Rgb(192, 24, 68);
        p.right_grip = Rgb(192, 24, 68);
        p.accent_primary = Rgb(24, 232, 168);
        p.accent_secondary = Rgb(232, 196, 86);
        p.home_led = Rgb(24, 232, 168);
        p.shell_opacity = 0.80f;
        p.translucent_shell = true;
        p.shell_roughness = 0.26f;
        p.decal_style = 1;
        break;
    case ControllerEdition::SmashBrosUltimate:
        p.shell = Rgb(29, 31, 37);
        p.left_grip = Rgb(238, 240, 245);
        p.right_grip = Rgb(238, 240, 245);
        p.btn_a = p.btn_b = p.btn_x = p.btn_y = Rgb(22, 24, 30);
        p.accent_primary = Rgb(234, 238, 245);
        p.accent_secondary = Rgb(198, 205, 218);
        p.home_led = Rgb(220, 234, 255);
        p.shell_opacity = 0.78f;
        p.translucent_shell = true;
        p.shell_roughness = 0.26f;
        p.grip_roughness = 0.66f;
        p.decal_style = 2;
        break;
    case ControllerEdition::MonsterHunterRise:
        p.shell = Rgb(30, 30, 36);
        p.left_grip = Rgb(26, 26, 32);
        p.right_grip = Rgb(26, 26, 32);
        p.accent_primary = Rgb(218, 178, 72);
        p.accent_secondary = Rgb(186, 134, 48);
        p.home_led = Rgb(230, 180, 68);
        p.shell_opacity = 0.80f;
        p.translucent_shell = true;
        p.shell_roughness = 0.26f;
        p.decal_style = 6;
        break;
    case ControllerEdition::MonsterHunterSunbreak:
        p.shell = Rgb(26, 28, 34);
        p.left_grip = Rgb(182, 188, 198);
        p.right_grip = Rgb(182, 188, 198);
        p.accent_primary = Rgb(214, 184, 96);
        p.accent_secondary = Rgb(182, 46, 62);
        p.home_led = Rgb(214, 184, 96);
        p.shell_opacity = 0.80f;
        p.translucent_shell = true;
        p.shell_roughness = 0.26f;
        p.decal_style = 7;
        break;
    case ControllerEdition::Splatoon3:
        p.shell = Rgb(30, 32, 40);
        p.left_grip = Rgb(44, 96, 232);
        p.right_grip = Rgb(228, 236, 32);
        p.accent_primary = Rgb(44, 96, 232);
        p.accent_secondary = Rgb(228, 236, 32);
        p.home_led = Rgb(228, 236, 32);
        p.shell_opacity = 0.80f;
        p.translucent_shell = true;
        p.shell_roughness = 0.26f;
        p.grip_roughness = 0.68f;
        p.decal_style = 5;
        break;
    case ControllerEdition::ZeldaTotk:
        p.shell = Rgb(28, 30, 36);
        p.left_grip = Rgb(30, 32, 38);
        p.right_grip = Rgb(234, 232, 226);
        p.accent_primary = Rgb(218, 182, 78);
        p.accent_secondary = Rgb(46, 206, 174);
        p.home_led = Rgb(46, 206, 174);
        p.shell_opacity = 0.80f;
        p.translucent_shell = true;
        p.shell_roughness = 0.26f;
        p.decal_style = 3;
        break;
    case ControllerEdition::JoyConNeonRedBlue:
        p.left_grip = Rgb(0, 195, 227);
        p.right_grip = Rgb(255, 60, 40);
        p.shell = Rgb(34, 36, 42);
        p.home_led = Rgb(0, 195, 227);
        break;
    case ControllerEdition::JoyConGray:
        p.left_grip = Rgb(126, 130, 138);
        p.right_grip = Rgb(126, 130, 138);
        p.shell = Rgb(46, 48, 56);
        break;
    case ControllerEdition::OLEDWhite:
        p.left_grip = Rgb(236, 238, 242);
        p.right_grip = Rgb(236, 238, 242);
        p.shell = Rgb(228, 232, 236);
        p.top_bezel = Rgb(24, 26, 32);
        p.grip_roughness = 0.50f;
        break;
    case ControllerEdition::AnimalCrossing:
        p.left_grip = Rgb(130, 224, 186);
        p.right_grip = Rgb(118, 202, 236);
        p.shell = Rgb(238, 232, 214);
        p.top_bezel = Rgb(242, 238, 226);
        break;
    case ControllerEdition::ZeldaSkywardSword:
        p.left_grip = Rgb(34, 86, 196);
        p.right_grip = Rgb(54, 118, 222);
        p.accent_primary = Rgb(226, 192, 82);
        p.shell = Rgb(34, 72, 168);
        p.decal_style = 3;
        break;
    case ControllerEdition::MarioRed:
        p.left_grip = Rgb(226, 36, 42);
        p.right_grip = Rgb(226, 36, 42);
        p.shell = Rgb(216, 32, 38);
        p.top_bezel = Rgb(26, 28, 36);
        p.home_led = Rgb(255, 215, 0);
        break;
    case ControllerEdition::PokemonScarletViolet:
        p.left_grip = Rgb(230, 62, 46);
        p.right_grip = Rgb(126, 60, 196);
        p.shell = Rgb(226, 224, 218);
        p.accent_primary = Rgb(230, 62, 46);
        p.accent_secondary = Rgb(126, 60, 196);
        p.decal_style = 8;
        break;
    case ControllerEdition::NeonPurpleOrange:
        p.left_grip = Rgb(168, 56, 234);
        p.right_grip = Rgb(255, 112, 28);
        p.shell = Rgb(34, 36, 42);
        break;
    case ControllerEdition::PastelPinkYellow:
        p.left_grip = Rgb(255, 174, 206);
        p.right_grip = Rgb(252, 234, 128);
        p.shell = Rgb(236, 234, 238);
        break;
    case ControllerEdition::PastelPurpleGreen:
        p.left_grip = Rgb(192, 158, 246);
        p.right_grip = Rgb(148, 236, 178);
        p.shell = Rgb(236, 234, 238);
        break;
    case ControllerEdition::FortniteWildcat:
        p.left_grip = Rgb(246, 206, 44);
        p.right_grip = Rgb(36, 98, 218);
        p.shell = Rgb(32, 34, 42);
        break;
    case ControllerEdition::PikachuEevee:
        p.left_grip = Rgb(248, 202, 44);
        p.right_grip = Rgb(168, 108, 58);
        p.shell = Rgb(42, 36, 32);
        break;
    case ControllerEdition::Switch2Official:
        p.shell = Rgb(30, 32, 38);
        p.left_grip = Rgb(28, 30, 36);
        p.right_grip = Rgb(28, 30, 36);
        p.top_bezel = Rgb(172, 176, 184);
        p.stick_ring_l = Rgb(56, 186, 236);
        p.stick_ring_r = Rgb(238, 92, 86);
        p.accent_primary = Rgb(56, 186, 236);
        p.accent_secondary = Rgb(238, 92, 86);
        p.home_led = Rgb(56, 186, 236);
        p.shell_opacity = 0.84f;
        p.translucent_shell = true;
        p.shell_roughness = 0.28f;
        break;
    case ControllerEdition::GameCubeIndigo:
        p.shell = Rgb(86, 78, 168);
        p.left_grip = Rgb(82, 74, 164);
        p.right_grip = Rgb(82, 74, 164);
        p.glossy_body = true;
        p.shell_roughness = 0.20f;
        p.grip_roughness = 0.22f;
        break;
    case ControllerEdition::GameCubeJetBlack:
        p.shell = Rgb(26, 28, 34);
        p.left_grip = Rgb(24, 26, 32);
        p.right_grip = Rgb(24, 26, 32);
        p.glossy_body = true;
        p.shell_roughness = 0.20f;
        p.grip_roughness = 0.22f;
        break;
    case ControllerEdition::GameCubePlatinum:
        p.shell = Rgb(192, 198, 206);
        p.left_grip = Rgb(186, 192, 200);
        p.right_grip = Rgb(186, 192, 200);
        p.shell_metallic = 0.62f;
        p.shell_roughness = 0.26f;
        p.grip_roughness = 0.30f;
        break;
    case ControllerEdition::GameCubeSpiceOrange:
        p.shell = Rgb(232, 108, 32);
        p.left_grip = Rgb(228, 104, 28);
        p.right_grip = Rgb(228, 104, 28);
        p.glossy_body = true;
        p.shell_roughness = 0.20f;
        p.grip_roughness = 0.22f;
        break;
    case ControllerEdition::GameCubeEmerald:
        p.shell = Rgb(24, 166, 152);
        p.left_grip = Rgb(20, 156, 142);
        p.right_grip = Rgb(20, 156, 142);
        p.shell_opacity = 0.74f;
        p.translucent_shell = true;
        p.shell_roughness = 0.22f;
        break;
    case ControllerEdition::Count:
        break;
    }

    const bool is_pro_style = (style == Core::HID::NpadStyleIndex::Fullkey ||
                               style == Core::HID::NpadStyleIndex::Fullkey2);
    const bool is_gc_style = (style == Core::HID::NpadStyleIndex::GameCube ||
                              style == Core::HID::NpadStyleIndex::GameCube2);
    if (is_gc_style) {
        p.btn_a = Rgb(30, 184, 134);
        p.btn_b = Rgb(222, 48, 52);
        p.btn_x = Rgb(176, 182, 192);
        p.btn_y = Rgb(242, 208, 38);
        p.btn_z = Rgb(106, 82, 186);
        p.trigger = Rgb(168, 174, 182);
    }
    if (!is_pro_style && !(is_gc_style && edition == ControllerEdition::GameCubeEmerald)) {
        p.translucent_shell = false;
        p.shell_opacity = 1.0f;
    }

    return p;
}

const ControllerMesh& Controller3DRenderer::GetMesh(Core::HID::NpadStyleIndex style) {
    return GetOrBuildMesh(style);
}

const ControllerMesh& Controller3DRenderer::GetOrBuildMesh(Core::HID::NpadStyleIndex style) {
    const size_t slot = StyleToCacheSlot(style);
    const bool s2 = IsSwitch2Style(style);
    if (mesh_built_[slot] && IsSwitch2Style(mesh_cache_[slot].style) == s2) {
        return mesh_cache_[slot];
    }
    ControllerMesh mesh{};
    switch (style) {
    case Core::HID::NpadStyleIndex::Fullkey:
    case Core::HID::NpadStyleIndex::Fullkey2:
        BuildProControllerMesh(mesh, s2);
        break;
    case Core::HID::NpadStyleIndex::JoyconDual:
    case Core::HID::NpadStyleIndex::JoyconDual2:
        BuildDualJoyConMesh(mesh, s2);
        break;
    case Core::HID::NpadStyleIndex::JoyconLeft:
    case Core::HID::NpadStyleIndex::JoyconLeft2:
        BuildSingleJoyConMesh(mesh, false, s2);
        break;
    case Core::HID::NpadStyleIndex::JoyconRight:
    case Core::HID::NpadStyleIndex::JoyconRight2:
        BuildSingleJoyConMesh(mesh, true, s2);
        break;
    case Core::HID::NpadStyleIndex::Handheld:
    case Core::HID::NpadStyleIndex::Handheld2:
        BuildHandheldMesh(mesh, s2);
        break;
    case Core::HID::NpadStyleIndex::GameCube:
    case Core::HID::NpadStyleIndex::GameCube2:
        BuildGameCubeMesh(mesh, s2);
        break;
    default:
        BuildProControllerMesh(mesh, false);
        break;
    }
    mesh_cache_[slot] = std::move(mesh);
    mesh_built_[slot] = true;
    return mesh_cache_[slot];
}

void Controller3DRenderer::Render(QImage& target,
                                  Core::HID::NpadStyleIndex style,
                                  ControllerEdition edition,
                                  float rot_x_deg,
                                  float rot_y_deg,
                                  float zoom,
                                  const ControllerAnimState& anim) {
    const int w = target.width();
    const int h = target.height();
    if (w <= 4 || h <= 4) return;

    const size_t px_count = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (z_buffer_.size() < px_count) {
        z_buffer_.resize(px_count);
    }
    std::fill(z_buffer_.begin(), z_buffer_.begin() + px_count, 1e9f);

    target.fill(Qt::transparent);
    u32* pixels = reinterpret_cast<u32*>(target.bits());
    const int stride_u32 = target.bytesPerLine() / 4;

    // Camera yaw/pitch reactive studio floor contact shadow
    const float yaw_r = rot_y_deg * kDegToRad;
    const float pitch_r = rot_x_deg * kDegToRad;
    const float z_clamp = std::clamp(zoom, 0.7f, 1.3f);
    const float pitch_top = Clamp01(-std::sin(pitch_r));
    const float yaw_w_sc = 0.62f + 0.38f * std::fabs(std::cos(yaw_r));
    const float sh_cx = w * (0.5f + std::sin(yaw_r) * 0.025f);
    const float sh_cy = h * (0.80f - pitch_top * 0.09f);
    const float sh_rx = w * 0.28f * z_clamp * yaw_w_sc;
    const float sh_ry = h * 0.082f * z_clamp * (0.88f + 0.55f * pitch_top);
    for (int y = std::max(0, static_cast<int>(sh_cy - sh_ry));
         y < std::min(h, static_cast<int>(sh_cy + sh_ry)); ++y) {
        const float dy = (y - sh_cy) / std::max(1.0f, sh_ry);
        for (int x = std::max(0, static_cast<int>(sh_cx - sh_rx));
             x < std::min(w, static_cast<int>(sh_cx + sh_rx)); ++x) {
            const float dx = (x - sh_cx) / std::max(1.0f, sh_rx);
            const float d2 = dx * dx + dy * dy;
            if (d2 < 1.0f) {
                const float a = (1.0f - d2) * (1.0f - d2) * 0.38f;
                pixels[y * stride_u32 + x] = (static_cast<u32>(a * 255.0f) << 24);
            }
        }
    }

    const ControllerMesh& mesh = GetOrBuildMesh(style);
    const EditionPalette pal = GetPalette(edition, style);
    const auto atlas = Controller3DAtlasCache::Instance().GetOrBuild(edition, style);

    std::array<PartTransform, static_cast<size_t>(PartId::Count)> part_tf{};
    ComputePartTransforms(mesh, anim, part_tf);

    float cam_rx = rot_x_deg * kDegToRad;
    float cam_ry = rot_y_deg * kDegToRad;
    float cam_rz = 0.0f;
    if (anim.apply_gyro_tilt) {
        cam_rx += std::clamp(anim.gyro_euler.x * 0.5f, -0.6f, 0.6f);
        cam_rz += std::clamp(-anim.gyro_euler.z * 0.5f, -0.6f, 0.6f);
    }
    const Mat3 view_rot = Mat3::RotX(cam_rx) * Mat3::RotY(cam_ry) * Mat3::RotZ(cam_rz);

    const float rumble_amp = (anim.rumble_left + anim.rumble_right) * 1.9f;
    const Vec3 shake = {
        rumble_amp * std::sin(anim.rumble_phase * 47.0f),
        rumble_amp * std::cos(anim.rumble_phase * 53.0f),
        0.0f,
    };

    const float focal = std::min(w, h) * 1.72f * std::clamp(zoom, 0.65f, 1.8f);
    const float cam_dist = mesh.camera_base_dist;
    const float cx = w * 0.5f;
    const float cy = h * 0.47f;

    // Preallocated CPU vertex transform buffer (zero per-frame heap churn)
    const size_t vcount = mesh.vertices.size();
    if (xformed_verts_.size() < vcount) {
        xformed_verts_.resize(vcount);
    }
    for (size_t i = 0; i < vcount; ++i) {
        const auto& vtx = mesh.vertices[i];
        const auto& tf = part_tf[static_cast<size_t>(vtx.part)];
        const Vec3 mp = ApplyPartTransform(tf, vtx.pos);
        const Vec3 mn = ApplyPartNormal(tf, vtx.normal);
        const Vec3 cp = view_rot.Mul(mp + shake);
        const Vec3 cn = Normalize(view_rot.Mul(mn));
        const float z = cam_dist - cp.z;
        const float inv_z = focal / std::max(40.0f, z);
        xformed_verts_[i] = {cp, cn, vtx.u, vtx.v, vtx.ao, cx + cp.x * inv_z, cy - cp.y * inv_z, z};
    }

    const Vec3 l_key = Normalize({-0.46f, 0.72f, 0.86f});
    const Vec3 l_fill = Normalize({0.78f, 0.28f, 0.62f});
    const Vec3 l_rim = Normalize({0.0f, 0.65f, -0.78f});
    const Vec3 c_key = {2.30f, 2.22f, 2.10f};
    const Vec3 c_fill = {0.72f, 0.94f, 1.32f};
    const Vec3 c_rim = {1.38f, 1.58f, 1.95f};

    auto eval_ggx_lobe = [](const Vec3& n, const Vec3& v, const Vec3& l,
                            float rough, const Vec3& f0, float& ndl_out) -> Vec3 {
        ndl_out = std::max(0.0f, Dot(n, l));
        const float ndv = std::max(0.001f, Dot(n, v));
        if (ndl_out <= 0.0f) return {};
        const Vec3 h_vec = Normalize(l + v);
        const float ndh = std::max(0.0f, Dot(n, h_vec));
        const float vdh = std::max(0.0f, Dot(v, h_vec));
        const float a = std::max(0.04f, rough * rough);
        const float a2 = a * a;
        const float denom = ndh * ndh * (a2 - 1.0f) + 1.0f;
        const float d = a2 / (kPi * denom * denom + 1e-5f);
        const float k = (rough + 1.0f) * (rough + 1.0f) * 0.125f;
        const float g_v = ndv / (ndv * (1.0f - k) + k);
        const float g_l = ndl_out / (ndl_out * (1.0f - k) + k);
        const float fres = Pow5(1.0f - vdh);
        const Vec3 F = {f0.x + (1.0f - f0.x) * fres,
                        f0.y + (1.0f - f0.y) * fres,
                        f0.z + (1.0f - f0.z) * fres};
        return F * (d * g_v * g_l / (4.0f * ndv * ndl_out + 0.001f));
    };

    auto raster_tri = [&](const Triangle& tri, bool blend_translucent) {
        const auto& v0 = xformed_verts_[tri.i0];
        const auto& v1 = xformed_verts_[tri.i1];
        const auto& v2 = xformed_verts_[tri.i2];

        const float area = (v1.sx - v0.sx) * (v2.sy - v0.sy) - (v1.sy - v0.sy) * (v2.sx - v0.sx);
        if (std::fabs(area) < 0.05f || area >= 0.0f) return;

        const float inv_area = 1.0f / area;
        const int min_x = std::max(0, static_cast<int>(std::floor(std::min({v0.sx, v1.sx, v2.sx}))));
        const int max_x = std::min(w - 1, static_cast<int>(std::ceil(std::max({v0.sx, v1.sx, v2.sx}))));
        const int min_y = std::max(0, static_cast<int>(std::floor(std::min({v0.sy, v1.sy, v2.sy}))));
        const int max_y = std::min(h - 1, static_cast<int>(std::ceil(std::max({v0.sy, v1.sy, v2.sy}))));
        if (min_x > max_x || min_y > max_y) return;

        const float pressed = PartPressedAmount(tri.part, anim);
        const bool is_map_hi = IsPartMappingHighlighted(tri.part, anim);
        const bool is_emissive_led =
            tri.region == RegionId::LedHome ||
            (tri.region == RegionId::LedPlayer0 && (anim.player_led_mask & 1)) ||
            (tri.region == RegionId::LedPlayer1 && (anim.player_led_mask & 2)) ||
            (tri.region == RegionId::LedPlayer2 && (anim.player_led_mask & 4)) ||
            (tri.region == RegionId::LedPlayer3 && (anim.player_led_mask & 8)) ||
            (tri.region == RegionId::InternalMotorL && anim.rumble_left > 0.05f) ||
            (tri.region == RegionId::InternalMotorR && anim.rumble_right > 0.05f);

        const float opacity = blend_translucent && pal.translucent_shell ? pal.shell_opacity : 1.0f;

        for (int y = min_y; y <= max_y; ++y) {
            const float py = y + 0.5f;
            const size_t row_off = static_cast<size_t>(y) * static_cast<size_t>(w);
            u32* dst_row = pixels + y * stride_u32;
            for (int x = min_x; x <= max_x; ++x) {
                const float px = x + 0.5f;
                const float w0 = ((v1.sx - px) * (v2.sy - py) - (v1.sy - py) * (v2.sx - px)) * inv_area;
                const float w1 = ((v2.sx - px) * (v0.sy - py) - (v2.sy - py) * (v0.sx - px)) * inv_area;
                const float w2 = 1.0f - w0 - w1;
                if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;

                const float z = w0 * v0.depth + w1 * v1.depth + w2 * v2.depth;
                const size_t zi = row_off + static_cast<size_t>(x);
                if (z >= z_buffer_[zi]) continue;
                if (!blend_translucent || !pal.translucent_shell) {
                    z_buffer_[zi] = z;
                }

                const float tu = v0.u * w0 + v1.u * w1 + v2.u * w2;
                const float tv = v0.v * w0 + v1.v * w1 + v2.v * w2;
                const float v_ao = v0.ao * w0 + v1.ao * w1 + v2.ao * w2;
                const Vec3 n = Normalize(v0.cam_n * w0 + v1.cam_n * w1 + v2.cam_n * w2);

                Vec3 base = SampleLinearRGB(atlas->albedo, tu, tv);
                const Vec3 mat = SampleMaterialRGB(atlas->material, tu, tv);
                float rough = std::clamp(mat.x, 0.04f, 0.95f);
                float metallic = std::clamp(mat.y, 0.0f, 1.0f);
                float clearcoat = std::clamp(mat.z, 0.0f, 1.0f);
                if (tri.region == RegionId::InternalBrass) {
                    base = {0.72f, 0.50f, 0.14f};
                    metallic = 0.88f;
                    rough = 0.25f;
                } else if (tri.region == RegionId::InternalRib) {
                    base = {0.015f, 0.016f, 0.020f};
                    rough = 0.65f;
                    clearcoat = 0.0f;
                }

                Vec3 lit{};
                if (is_emissive_led) {
                    if (tri.region == RegionId::LedHome) {
                        lit = pal.home_led * 2.2f;
                    } else if (tri.region == RegionId::InternalMotorL) {
                        lit = Lerp(Rgb(165, 170, 178), Rgb(0, 225, 255), Clamp01(anim.rumble_left * 1.4f)) * 1.8f;
                    } else if (tri.region == RegionId::InternalMotorR) {
                        lit = Lerp(Rgb(165, 170, 178), Rgb(255, 80, 180), Clamp01(anim.rumble_right * 1.4f)) * 1.8f;
                    } else {
                        lit = Rgb(0, 240, 170) * 2.1f;
                    }
                } else {
                    const Vec3 view_dir = {0.0f, 0.0f, 1.0f};
                    const bool is_elastomer =
                        (tri.region == RegionId::LeftGrip || tri.region == RegionId::RightGrip) &&
                        (rough >= 0.35f);
                    const bool is_acrylic =
                        (tri.region >= RegionId::ButtonFace && tri.region <= RegionId::ButtonZ);
                    const Vec3 f0 = Lerp({0.04f, 0.04f, 0.04f}, base, metallic);
                    float ndl_k = 0.0f, ndl_f = 0.0f, ndl_r = 0.0f;
                    const Vec3 spec_k = eval_ggx_lobe(n, view_dir, l_key, rough, f0, ndl_k);
                    const Vec3 spec_f = eval_ggx_lobe(n, view_dir, l_fill, rough, f0, ndl_f);
                    const Vec3 spec_r = eval_ggx_lobe(n, view_dir, l_rim, rough, f0, ndl_r);

                    const float diff_k = is_elastomer ? std::max(0.0f, (Dot(n, l_key) + 0.28f) / 1.28f) : ndl_k;
                    const float diff_f = is_elastomer ? std::max(0.0f, (Dot(n, l_fill) + 0.28f) / 1.28f) : ndl_f;
                    const float diff_r = is_elastomer ? std::max(0.0f, (Dot(n, l_rim) + 0.28f) / 1.28f) : ndl_r;

                    Vec3 cc_spec{};
                    if (clearcoat > 0.05f) {
                        float cc_ndl = 0.0f;
                        const Vec3 cc_f0{0.04f, 0.04f, 0.04f};
                        const float cc_r = is_acrylic ? 0.035f : 0.055f;
                        cc_spec = (eval_ggx_lobe(n, view_dir, l_key, cc_r, cc_f0, cc_ndl) * c_key * cc_ndl +
                                   eval_ggx_lobe(n, view_dir, l_fill, cc_r, cc_f0, cc_ndl) * c_fill * cc_ndl * 0.6f) *
                                  (clearcoat * 0.90f);
                        if (is_acrylic) {
                            cc_spec = cc_spec +
                                      eval_ggx_lobe(n, view_dir, l_key, 0.14f, cc_f0, cc_ndl) *
                                          c_key * (cc_ndl * 0.26f);
                        }
                    }

                    // Split diffuse irradiance + dark negative-fill horizon specular studio IBL
                    const Vec3 refl = n * (2.0f * Dot(n, view_dir)) - view_dir;
                    const float horizon_dark = 1.0f - 0.72f * std::exp(-(refl.y * refl.y) / 0.04f);
                    const float sky_t = Clamp01(refl.y * 0.5f + 0.5f);
                    const Vec3 ibl_spec = Lerp({0.05f, 0.06f, 0.09f}, {0.42f, 0.46f, 0.54f}, sky_t) * horizon_dark;
                    const Vec3 ibl_diff = Lerp({0.06f, 0.07f, 0.10f}, {0.26f, 0.28f, 0.34f}, Clamp01(n.y * 0.5f + 0.5f));
                    const float ndv = std::max(0.0f, Dot(n, view_dir));
                    const float fres = Pow5(1.0f - ndv);

                    const Vec3 kd = base * (1.0f - metallic) * (1.0f / kPi);
                    Vec3 body_part =
                        kd * (c_key * diff_k + c_fill * diff_f + c_rim * (diff_r * 0.25f)) +
                        base * (1.0f - metallic * 0.55f) * ibl_diff * 0.55f;
                    if (is_acrylic) {
                        const float depth_t = Clamp01((ndv - 0.15f) / 0.70f);
                        body_part = body_part * (0.84f + 0.20f * depth_t);
                    }
                    Vec3 spec_part =
                        spec_k * c_key * ndl_k + spec_f * c_fill * ndl_f + spec_r * c_rim * ndl_r +
                        cc_spec +
                        ibl_spec * (f0 + Vec3{fres, fres, fres} * (is_acrylic ? 1.15f : (0.35f + clearcoat * 0.55f)));
                    if (is_elastomer) {
                        const float inv_ndv = Clamp01(1.0f - ndv);
                        const float sheen = inv_ndv * inv_ndv * inv_ndv * 0.16f;
                        spec_part = spec_part + Lerp({0.92f, 0.95f, 1.0f}, base * 1.15f, 0.40f) * sheen;
                    }
                    lit = (body_part + spec_part) * v_ao;

                    if (pressed > 0.05f) {
                        lit = Lerp(lit, Rgb(0, 232, 255), pressed * 0.42f);
                    }
                    if (is_map_hi) {
                        lit = Lerp(lit, Rgb(255, 198, 42), anim.mapping_pulse * 0.72f);
                    }
                }

                const Vec3 mapped = ACESFilmic(lit);
                const u8 sr = LinToSrgb8(mapped.x);
                const u8 sg = LinToSrgb8(mapped.y);
                const u8 sb = LinToSrgb8(mapped.z);

                if (opacity >= 0.999f) {
                    dst_row[x] = 0xFF000000u | (static_cast<u32>(sr) << 16) |
                                 (static_cast<u32>(sg) << 8) | static_cast<u32>(sb);
                } else {
                    const u32 bg = dst_row[x];
                    const float ba = static_cast<float>((bg >> 24) & 0xFFu) * (1.0f / 255.0f);
                    const float br = static_cast<float>((bg >> 16) & 0xFFu);
                    const float bgc = static_cast<float>((bg >> 8) & 0xFFu);
                    const float bb = static_cast<float>(bg & 0xFFu);
                    const float out_a = opacity + ba * (1.0f - opacity);
                    const u8 oa = static_cast<u8>(Clamp01(out_a) * 255.0f);
                    const float inv_oa = out_a > 1e-4f ? 1.0f / out_a : 0.0f;
                    const u8 or_ = static_cast<u8>(std::clamp((sr * opacity + br * ba * (1.0f - opacity)) * inv_oa, 0.0f, 255.0f));
                    const u8 og = static_cast<u8>(std::clamp((sg * opacity + bgc * ba * (1.0f - opacity)) * inv_oa, 0.0f, 255.0f));
                    const u8 ob = static_cast<u8>(std::clamp((sb * opacity + bb * ba * (1.0f - opacity)) * inv_oa, 0.0f, 255.0f));
                    dst_row[x] = (static_cast<u32>(oa) << 24) | (static_cast<u32>(or_) << 16) |
                                 (static_cast<u32>(og) << 8) | static_cast<u32>(ob);
                }
            }
        }
    };

    for (const auto& tri : mesh.opaque_tris) {
        raster_tri(tri, false);
    }
    // Render internal PCB / ribs / standoffs / grip LRAs ONLY when shell is translucent!
    if (pal.translucent_shell) {
        for (const auto& tri : mesh.internal_tris) {
            raster_tri(tri, false);
        }
    }
    for (const auto& tri : mesh.translucent_tris) {
        raster_tri(tri, pal.translucent_shell);
    }
}

} // namespace Storm3D
