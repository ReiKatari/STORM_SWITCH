// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/configuration/controller_3d_renderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include <QPainter>

namespace Storm3D {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator*(const Vec3& a, const Vec3& b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }
inline Vec3 Normalize(const Vec3& a) {
    const float len = Length(a);
    return len > 1e-6f ? a * (1.0f / len) : Vec3{0.0f, 0.0f, 1.0f};
}
inline Vec3 Lerp(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }
inline float Clamp01(float x) { return std::clamp(x, 0.0f, 1.0f); }
inline Vec3 Rgb(int r, int g, int b) {
    return {std::pow(r / 255.0f, 2.2f), std::pow(g / 255.0f, 2.2f), std::pow(b / 255.0f, 2.2f)};
}

struct Mat3 {
    // row-major
    float m[9]{1, 0, 0, 0, 1, 0, 0, 0, 1};

    Vec3 Mul(const Vec3& v) const {
        return {
            m[0] * v.x + m[1] * v.y + m[2] * v.z,
            m[3] * v.x + m[4] * v.y + m[5] * v.z,
            m[6] * v.x + m[7] * v.y + m[8] * v.z,
        };
    }

    static Mat3 Identity() { return {}; }

    static Mat3 RotX(float a) {
        const float c = std::cos(a);
        const float s = std::sin(a);
        return {{1, 0, 0, 0, c, -s, 0, s, c}};
    }

    static Mat3 RotY(float a) {
        const float c = std::cos(a);
        const float s = std::sin(a);
        return {{c, 0, s, 0, 1, 0, -s, 0, c}};
    }

    static Mat3 RotZ(float a) {
        const float c = std::cos(a);
        const float s = std::sin(a);
        return {{c, -s, 0, s, c, 0, 0, 0, 1}};
    }

    Mat3 operator*(const Mat3& o) const {
        Mat3 r{};
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 3; ++col) {
                r.m[row * 3 + col] =
                    m[row * 3 + 0] * o.m[0 * 3 + col] +
                    m[row * 3 + 1] * o.m[1 * 3 + col] +
                    m[row * 3 + 2] * o.m[2 * 3 + col];
            }
        }
        return r;
    }
};

struct PartTransform {
    Mat3 rot = Mat3::Identity();
    Vec3 pivot{};
    Vec3 translate{};
    bool identity = true;
};

inline void EmitTri(ControllerMesh& mesh, u32 a, u32 b, u32 c,
                    PartId part, RegionId region, bool translucent) {
    Triangle t{a, b, c, part, region, translucent};
    if (translucent) {
        mesh.translucent_tris.push_back(t);
    } else {
        mesh.opaque_tris.push_back(t);
    }
}

inline u32 AddVtx(ControllerMesh& mesh, const Vec3& p, const Vec3& n,
                  PartId part, RegionId region) {
    const u32 idx = static_cast<u32>(mesh.vertices.size());
    mesh.vertices.push_back({p, Normalize(n), part, region});
    return idx;
}

// Sculpted volumetric rounded slab with domed front/back faces and curved bevel sides.
void AddSculptedBox(ControllerMesh& mesh, Vec3 center, Vec3 half_ext, float corner_r,
                    float dome_z, int seg_w, int seg_h, int seg_d,
                    PartId part, RegionId region, bool translucent = false,
                    bool is_front_only_bevel = false, float taper_bottom = 1.0f) {
    const float rx = std::min(corner_r, half_ext.x * 0.85f);
    const float ry = std::min(corner_r, half_ext.y * 0.85f);
    const float rz = std::min(corner_r, half_ext.z * 0.88f);

    // Superellipsoid-like smooth rounded box mapped over UV sphere rings
    const int stacks = std::max(6, seg_h + seg_d);
    const int slices = std::max(10, seg_w * 2);
    const u32 base = static_cast<u32>(mesh.vertices.size());

    auto spow = [](float v, float e) {
        return (v >= 0.0f ? 1.0f : -1.0f) * std::pow(std::fabs(v), e);
    };

    const float exp_xy = std::clamp(0.18f + (rx / std::max(1.0f, half_ext.x)) * 0.45f, 0.22f, 0.72f);
    const float exp_z = std::clamp(0.24f + (rz / std::max(1.0f, half_ext.z)) * 0.42f, 0.26f, 0.78f);
    (void)ry;

    for (int i = 0; i <= stacks; ++i) {
        const float v = static_cast<float>(i) / static_cast<float>(stacks);
        const float phi = (v - 0.5f) * kPi;
        const float cp = std::cos(phi);
        const float sp = std::sin(phi);
        for (int j = 0; j <= slices; ++j) {
            const float u = static_cast<float>(j) / static_cast<float>(slices);
            const float theta = u * 2.0f * kPi;
            const float ct = std::cos(theta);
            const float st = std::sin(theta);

            float px = spow(cp, exp_z) * spow(ct, exp_xy);
            float py = spow(cp, exp_z) * spow(st, exp_xy);
            float pz = spow(sp, exp_z);

            const float y_norm = py;
            const float width_scale = 1.0f - (1.0f - taper_bottom) * Clamp01(-y_norm * 0.5f + 0.5f);
            float x = px * half_ext.x * width_scale;
            float y = py * half_ext.y;
            float z = pz * half_ext.z;

            if (pz > 0.0f) {
                z += dome_z * (1.0f - std::min(1.0f, px * px + py * py)) * pz;
            } else if (!is_front_only_bevel) {
                z -= dome_z * 0.65f * (1.0f - std::min(1.0f, px * px + py * py)) * (-pz);
            }

            // Analytical approximate normal from surface gradient
            Vec3 n = {
                px / std::max(0.2f, half_ext.x),
                py / std::max(0.2f, half_ext.y),
                pz / std::max(0.2f, half_ext.z),
            };
            if (Length(n) < 1e-4f) {
                n = {0.0f, 0.0f, sp >= 0.0f ? 1.0f : -1.0f};
            }
            AddVtx(mesh, center + Vec3{x, y, z}, n, part, region);
        }
    }

    const int stride = slices + 1;
    for (int i = 0; i < stacks; ++i) {
        for (int j = 0; j < slices; ++j) {
            const u32 a = base + static_cast<u32>(i * stride + j);
            const u32 b = a + 1;
            const u32 c = a + static_cast<u32>(stride);
            const u32 d = c + 1;
            if (i != 0) {
                EmitTri(mesh, a, b, c, part, region, translucent);
            }
            if (i != stacks - 1) {
                EmitTri(mesh, b, d, c, part, region, translucent);
            }
        }
    }
}

// Swept ergonomic teardrop palm grip along a 3D spine curve with closed rounded tip.
void AddSweptGrip(ControllerMesh& mesh, const std::vector<Vec3>& spine,
                  const std::vector<float>& rx, const std::vector<float>& rz,
                  int radial_segs, PartId part, RegionId region, bool translucent = false) {
    const int rings = static_cast<int>(spine.size());
    if (rings < 2) {
        return;
    }
    const u32 base = static_cast<u32>(mesh.vertices.size());

    for (int i = 0; i < rings; ++i) {
        Vec3 tang{};
        if (i == 0) {
            tang = spine[1] - spine[0];
        } else if (i == rings - 1) {
            tang = spine[rings - 1] - spine[rings - 2];
        } else {
            tang = spine[i + 1] - spine[i - 1];
        }
        tang = Normalize(tang);
        Vec3 right = Normalize(Cross(Vec3{0.0f, 0.0f, 1.0f}, tang));
        if (Length(right) < 0.01f) {
            right = {1.0f, 0.0f, 0.0f};
        }
        Vec3 fwd = Normalize(Cross(tang, right));

        for (int j = 0; j <= radial_segs; ++j) {
            const float a = (static_cast<float>(j) / static_cast<float>(radial_segs)) * 2.0f * kPi;
            const float ca = std::cos(a);
            const float sa = std::sin(a);
            // Slightly ergonomic palm ridge flattening on back face
            const float back_bulge = (sa < 0.0f) ? 1.12f : 0.90f;
            const Vec3 offset = right * (ca * rx[i]) + fwd * (sa * rz[i] * back_bulge);
            const Vec3 n = Normalize(right * (ca / std::max(0.5f, rx[i])) +
                                     fwd * (sa / std::max(0.5f, rz[i] * back_bulge)));
            AddVtx(mesh, spine[i] + offset, n, part, region);
        }
    }

    const int stride = radial_segs + 1;
    for (int i = 0; i < rings - 1; ++i) {
        for (int j = 0; j < radial_segs; ++j) {
            const u32 a = base + static_cast<u32>(i * stride + j);
            const u32 b = a + 1;
            const u32 c = a + static_cast<u32>(stride);
            const u32 d = c + 1;
            EmitTri(mesh, a, b, c, part, region, translucent);
            EmitTri(mesh, b, d, c, part, region, translucent);
        }
    }

    // End cap for tip
    const u32 tip_center = AddVtx(mesh, spine.back(), Normalize(spine.back() - spine[rings - 2]), part, region);
    const u32 last_ring = base + static_cast<u32>((rings - 1) * stride);
    for (int j = 0; j < radial_segs; ++j) {
        EmitTri(mesh, last_ring + j, last_ring + j + 1, tip_center, part, region, translucent);
    }
}

// Cylinder oriented along local Z axis with optional dome/concave top cap.
void AddCylinderZ(ControllerMesh& mesh, Vec3 center, float radius_base, float radius_top,
                  float height, int segs, float top_dome,
                  PartId part, RegionId region, bool translucent = false) {
    const float z0 = center.z;
    const float z1 = center.z + height;
    const u32 base = static_cast<u32>(mesh.vertices.size());

    // Side wall
    for (int j = 0; j <= segs; ++j) {
        const float a = (static_cast<float>(j) / static_cast<float>(segs)) * 2.0f * kPi;
        const float ca = std::cos(a);
        const float sa = std::sin(a);
        AddVtx(mesh, {center.x + ca * radius_base, center.y + sa * radius_base, z0},
               {ca, sa, 0.12f}, part, region);
        AddVtx(mesh, {center.x + ca * radius_top, center.y + sa * radius_top, z1},
               {ca, sa, 0.25f}, part, region);
    }
    for (int j = 0; j < segs; ++j) {
        const u32 a = base + static_cast<u32>(j * 2);
        const u32 b = a + 1;
        const u32 c = a + 2;
        const u32 d = a + 3;
        EmitTri(mesh, a, c, b, part, region, translucent);
        EmitTri(mesh, b, c, d, part, region, translucent);
    }

    // Top ring + dome/dish center
    const u32 cap_center = AddVtx(mesh, {center.x, center.y, z1 + top_dome}, {0, 0, 1}, part, region);
    const u32 cap_base = static_cast<u32>(mesh.vertices.size());
    for (int j = 0; j <= segs; ++j) {
        const float a = (static_cast<float>(j) / static_cast<float>(segs)) * 2.0f * kPi;
        const float ca = std::cos(a);
        const float sa = std::sin(a);
        const float nr = -top_dome / std::max(0.5f, radius_top);
        AddVtx(mesh, {center.x + ca * radius_top, center.y + sa * radius_top, z1},
               {ca * nr, sa * nr, 1.0f}, part, region);
    }
    for (int j = 0; j < segs; ++j) {
        EmitTri(mesh, cap_center, cap_base + j, cap_base + j + 1, part, region, translucent);
    }

    // Bottom cap
    const u32 bot_center = AddVtx(mesh, {center.x, center.y, z0}, {0, 0, -1}, part, region);
    const u32 bot_base = static_cast<u32>(mesh.vertices.size());
    for (int j = 0; j <= segs; ++j) {
        const float a = (static_cast<float>(j) / static_cast<float>(segs)) * 2.0f * kPi;
        AddVtx(mesh, {center.x + std::cos(a) * radius_base, center.y + std::sin(a) * radius_base, z0},
               {0, 0, -1}, part, region);
    }
    for (int j = 0; j < segs; ++j) {
        EmitTri(mesh, bot_center, bot_base + j + 1, bot_base + j, part, region, translucent);
    }
}

void AddSphere(ControllerMesh& mesh, Vec3 center, Vec3 rad, int stacks, int slices,
               PartId part, RegionId region, bool translucent = false) {
    const u32 base = static_cast<u32>(mesh.vertices.size());
    for (int i = 0; i <= stacks; ++i) {
        const float phi = (static_cast<float>(i) / static_cast<float>(stacks) - 0.5f) * kPi;
        const float cp = std::cos(phi);
        const float sp = std::sin(phi);
        for (int j = 0; j <= slices; ++j) {
            const float th = (static_cast<float>(j) / static_cast<float>(slices)) * 2.0f * kPi;
            const Vec3 n{cp * std::cos(th), cp * std::sin(th), sp};
            AddVtx(mesh, center + Vec3{n.x * rad.x, n.y * rad.y, n.z * rad.z}, n, part, region);
        }
    }
    const int stride = slices + 1;
    for (int i = 0; i < stacks; ++i) {
        for (int j = 0; j < slices; ++j) {
            const u32 a = base + static_cast<u32>(i * stride + j);
            const u32 b = a + 1;
            const u32 c = a + static_cast<u32>(stride);
            const u32 d = c + 1;
            if (i != 0) EmitTri(mesh, a, b, c, part, region, translucent);
            if (i != stacks - 1) EmitTri(mesh, b, d, c, part, region, translucent);
        }
    }
}

void AddTorusZ(ControllerMesh& mesh, Vec3 center, float major_r, float minor_r,
               int major_s, int minor_s, PartId part, RegionId region, bool oct_gate = false) {
    const u32 base = static_cast<u32>(mesh.vertices.size());
    for (int i = 0; i <= major_s; ++i) {
        const float u = (static_cast<float>(i) / static_cast<float>(major_s)) * 2.0f * kPi;
        const float cu = std::cos(u);
        const float su = std::sin(u);
        float r_mod = major_r;
        if (oct_gate) {
            const float sector = std::fmod(u + kPi / 8.0f, kPi / 4.0f) - kPi / 8.0f;
            r_mod = major_r / std::max(0.88f, std::cos(sector));
        }
        for (int j = 0; j <= minor_s; ++j) {
            const float v = (static_cast<float>(j) / static_cast<float>(minor_s)) * 2.0f * kPi;
            const float cv = std::cos(v);
            const float sv = std::sin(v);
            const Vec3 p{
                center.x + (r_mod + minor_r * cv) * cu,
                center.y + (r_mod + minor_r * cv) * su,
                center.z + minor_r * sv,
            };
            const Vec3 n{cv * cu, cv * su, sv};
            AddVtx(mesh, p, n, part, region);
        }
    }
    const int stride = minor_s + 1;
    for (int i = 0; i < major_s; ++i) {
        for (int j = 0; j < minor_s; ++j) {
            const u32 a = base + static_cast<u32>(i * stride + j);
            const u32 b = a + 1;
            const u32 c = a + static_cast<u32>(stride);
            const u32 d = c + 1;
            EmitTri(mesh, a, c, b, part, region, false);
            EmitTri(mesh, b, c, d, part, region, false);
        }
    }
}

void AddStickAssembly(ControllerMesh& mesh, Vec3 pivot, float socket_r, float cap_r,
                      float shaft_len, PartId part, RegionId ring_region,
                      RegionId cap_region, bool oct_gate = false) {
    // Stationary outer recessed collar / gate
    AddTorusZ(mesh, {pivot.x, pivot.y, pivot.z + 1.8f}, socket_r, oct_gate ? 2.4f : 2.2f,
              oct_gate ? 16 : 24, 8, PartId::Body, ring_region, oct_gate);
    // Moving stick ball-joint, shaft, and concave rubber thumb cap
    mesh.pivots[static_cast<size_t>(part)] = pivot;
    mesh.normals[static_cast<size_t>(part)] = {0, 0, 1};
    AddSphere(mesh, {pivot.x, pivot.y, pivot.z + 1.0f}, {8.8f, 8.8f, 7.6f}, 8, 16, part, RegionId::StickCap);
    AddCylinderZ(mesh, {pivot.x, pivot.y, pivot.z + 4.5f}, 4.2f, 4.0f, shaft_len, 14, 0.0f,
                 part, RegionId::StickShaft);
    AddCylinderZ(mesh, {pivot.x, pivot.y, pivot.z + 4.5f + shaft_len}, cap_r * 0.86f, cap_r,
                 4.6f, 22, -2.0f, part, cap_region);
    AddTorusZ(mesh, {pivot.x, pivot.y, pivot.z + 4.5f + shaft_len + 4.2f}, cap_r * 0.90f, 1.4f,
              22, 6, part, cap_region);
}

void AddDPadCross(ControllerMesh& mesh, Vec3 center, float arm_len, float arm_w, float height) {
    const size_t pi = static_cast<size_t>(PartId::DPad);
    mesh.pivots[pi] = center;
    mesh.normals[pi] = {0, 0, 1};
    AddSculptedBox(mesh, {center.x, center.y, center.z + height * 0.5f},
                   {arm_len, arm_w, height * 0.5f}, 1.4f, 0.6f, 6, 4, 3,
                   PartId::DPad, RegionId::DPad);
    AddSculptedBox(mesh, {center.x, center.y, center.z + height * 0.5f},
                   {arm_w, arm_len, height * 0.5f}, 1.4f, 0.6f, 4, 6, 3,
                   PartId::DPad, RegionId::DPad);
    AddCylinderZ(mesh, {center.x, center.y, center.z + height * 0.85f},
                 arm_w * 0.65f, arm_w * 0.55f, 1.3f, 14, -0.7f, PartId::DPad, RegionId::DPad);
}

void AddInternalHardware(ControllerMesh& mesh, float z_mid, float scale_x, float scale_y) {
    // Internal emerald motherboard PCB
    AddSculptedBox(mesh, {0, 6.0f * scale_y, z_mid - 1.5f},
                   {58.0f * scale_x, 30.0f * scale_y, 1.6f}, 4.0f, 0.0f, 6, 4, 2,
                   PartId::Internal, RegionId::InternalPcb);
    // Internal battery pack
    AddSculptedBox(mesh, {0, -2.0f * scale_y, z_mid + 3.5f},
                   {26.0f * scale_x, 18.0f * scale_y, 3.8f}, 3.0f, 0.0f, 4, 4, 2,
                   PartId::Internal, RegionId::InternalBattery);
    // Left and right HD Rumble linear resonant actuators inside ergonomic grips
    AddCylinderZ(mesh, {-58.0f * scale_x, -26.0f * scale_y, z_mid - 3.5f},
                 7.8f, 7.8f, 10.5f, 14, 0.4f, PartId::MotorL, RegionId::InternalMotorL);
    AddCylinderZ(mesh, {58.0f * scale_x, -26.0f * scale_y, z_mid - 3.5f},
                 7.8f, 7.8f, 10.5f, 14, 0.4f, PartId::MotorR, RegionId::InternalMotorR);
}

void AddPlayerLeds(ControllerMesh& mesh, float y, float z, float spacing) {
    static constexpr std::array<RegionId, 4> kLedRegions = {
        RegionId::LedPlayer0, RegionId::LedPlayer1, RegionId::LedPlayer2, RegionId::LedPlayer3};
    for (int i = 0; i < 4; ++i) {
        const float x = (static_cast<float>(i) - 1.5f) * spacing;
        AddSculptedBox(mesh, {x, y, z}, {2.6f, 1.2f, 0.9f}, 0.5f, 0.0f, 2, 2, 2,
                       PartId::Body, kLedRegions[i]);
    }
}

void BuildProControllerMesh(ControllerMesh& mesh, bool is_switch2) {
    mesh.style = is_switch2 ? Core::HID::NpadStyleIndex::Fullkey2 : Core::HID::NpadStyleIndex::Fullkey;
    mesh.camera_base_dist = 325.0f;
    mesh.base_radius = 128.0f;

    // Realistic Pro Controller thickness: ~152 x 106 x 60 mm -> 40% depth ratio!
    AddSculptedBox(mesh, {0, 8.0f, 0.0f}, {68.0f, 38.0f, 21.0f}, 24.0f, 6.2f,
                   14, 8, 6, PartId::Body, RegionId::Shell, true, false, 0.88f);
    // Top glossy bridge bezel (signature Switch Pro / pale gray Switch 2 top bar)
    AddSculptedBox(mesh, {0, 41.0f, -1.0f}, {56.0f, 11.0f, 18.0f}, 10.0f, 1.5f,
                   10, 4, 4, PartId::Body, RegionId::TopBezel, false, false, 1.0f);
    // USB-C port on top center
    AddSculptedBox(mesh, {0, 51.8f, -1.0f}, {6.2f, 1.5f, 3.0f}, 1.0f, 0.0f,
                   4, 2, 2, PartId::Body, RegionId::PortMetal);
    if (is_switch2) {
        // 3.5mm audio jack on bottom center (Switch 2 Pro Controller hardware detail)
        AddCylinderZ(mesh, {0, -29.0f, -3.0f}, 2.4f, 2.4f, 4.0f, 12, 0.0f,
                     PartId::Body, RegionId::PortMetal);
    }

    // Internal hardware visible inside translucent polycarbonate shells
    AddInternalHardware(mesh, -1.0f, 1.0f, 1.0f);

    // Thick swept ergonomic palm grips (true 3D teardrop handles curving rearward)
    const std::vector<Vec3> left_spine = {
        {-46.0f, 28.0f, 6.0f},
        {-58.0f, 10.0f, 3.0f},
        {-65.0f, -12.0f, -4.0f},
        {-70.0f, -34.0f, -13.0f},
        {-72.0f, -54.0f, -21.0f},
        {-68.0f, -66.0f, -24.0f},
    };
    const std::vector<float> grip_rx = {22.0f, 20.5f, 18.5f, 16.5f, 14.0f, 9.5f};
    const std::vector<float> grip_rz = {19.5f, 19.0f, 17.5f, 16.0f, 13.5f, 9.0f};
    AddSweptGrip(mesh, left_spine, grip_rx, grip_rz, 18, PartId::Body, RegionId::LeftGrip, false);

    std::vector<Vec3> right_spine;
    right_spine.reserve(left_spine.size());
    for (const auto& p : left_spine) {
        right_spine.push_back({-p.x, p.y, p.z});
    }
    AddSweptGrip(mesh, right_spine, grip_rx, grip_rz, 18, PartId::Body, RegionId::RightGrip, false);

    // Shoulder bumpers L / R (wide contoured bars)
    mesh.pivots[static_cast<size_t>(PartId::BtnL)] = {-47.0f, 47.0f, 1.0f};
    mesh.normals[static_cast<size_t>(PartId::BtnL)] = {-0.18f, 0.96f, 0.2f};
    AddSculptedBox(mesh, {-47.0f, 47.5f, 1.0f}, {19.5f, 5.2f, 9.5f}, 4.2f, 1.0f,
                   6, 3, 3, PartId::BtnL, RegionId::Trigger);

    mesh.pivots[static_cast<size_t>(PartId::BtnR)] = {47.0f, 47.0f, 1.0f};
    mesh.normals[static_cast<size_t>(PartId::BtnR)] = {0.18f, 0.96f, 0.2f};
    AddSculptedBox(mesh, {47.0f, 47.5f, 1.0f}, {19.5f, 5.2f, 9.5f}, 4.2f, 1.0f,
                   6, 3, 3, PartId::BtnR, RegionId::Trigger);

    // Hinged rear triggers ZL / ZR
    mesh.pivots[static_cast<size_t>(PartId::BtnZL)] = {-47.0f, 48.0f, -8.5f};
    mesh.normals[static_cast<size_t>(PartId::BtnZL)] = {0, 0.7f, -0.7f};
    AddSculptedBox(mesh, {-47.0f, 44.5f, -15.5f}, {16.5f, 9.0f, 8.2f}, 4.8f, 1.5f,
                   6, 4, 3, PartId::BtnZL, RegionId::Trigger);

    mesh.pivots[static_cast<size_t>(PartId::BtnZR)] = {47.0f, 48.0f, -8.5f};
    mesh.normals[static_cast<size_t>(PartId::BtnZR)] = {0, 0.7f, -0.7f};
    AddSculptedBox(mesh, {47.0f, 44.5f, -15.5f}, {16.5f, 9.0f, 8.2f}, 4.8f, 1.5f,
                   6, 4, 3, PartId::BtnZR, RegionId::Trigger);

    // Front thumbsticks (Left high, Right low)
    AddStickAssembly(mesh, {-44.0f, 18.0f, 20.5f}, 14.5f, 12.2f, 9.5f,
                     PartId::StickL, RegionId::StickRingL, RegionId::StickCap);
    AddStickAssembly(mesh, {24.0f, -4.0f, 20.5f}, 14.5f, 12.2f, 9.5f,
                     PartId::StickR, RegionId::StickRingR, RegionId::StickCap);

    // D-Pad (thick sculpted cross)
    AddDPadCross(mesh, {-24.0f, -4.0f, 21.5f}, 14.5f, 4.9f, 5.2f);

    // ABXY buttons (convex glossy domes in diamond cluster)
    struct FaceBtn { PartId id; RegionId reg; Vec3 pos; };
    const std::array<FaceBtn, 4> abxy = {{
        {PartId::BtnX, RegionId::ButtonX, {44.0f, 28.0f, 21.5f}},
        {PartId::BtnY, RegionId::ButtonY, {32.5f, 16.5f, 21.5f}},
        {PartId::BtnA, RegionId::ButtonA, {55.5f, 16.5f, 21.5f}},
        {PartId::BtnB, RegionId::ButtonB, {44.0f, 5.0f, 21.5f}},
    }};
    for (const auto& b : abxy) {
        mesh.pivots[static_cast<size_t>(b.id)] = b.pos;
        mesh.normals[static_cast<size_t>(b.id)] = {0, 0, 1};
        AddCylinderZ(mesh, b.pos, 5.6f, 5.3f, 4.8f, 16, 1.3f, b.id, b.reg);
    }

    // Center system buttons: Minus, Plus, Capture, Home (with LED halo), Switch 2 C
    mesh.pivots[static_cast<size_t>(PartId::BtnMinus)] = {-18.0f, 28.0f, 25.0f};
    mesh.normals[static_cast<size_t>(PartId::BtnMinus)] = {0, 0, 1};
    AddCylinderZ(mesh, {-18.0f, 28.0f, 25.0f}, 3.6f, 3.3f, 3.2f, 12, 0.5f,
                 PartId::BtnMinus, RegionId::ButtonDark);

    mesh.pivots[static_cast<size_t>(PartId::BtnPlus)] = {18.0f, 28.0f, 25.0f};
    mesh.normals[static_cast<size_t>(PartId::BtnPlus)] = {0, 0, 1};
    AddCylinderZ(mesh, {18.0f, 28.0f, 25.0f}, 3.6f, 3.3f, 3.2f, 12, 0.5f,
                 PartId::BtnPlus, RegionId::ButtonDark);

    mesh.pivots[static_cast<size_t>(PartId::BtnCapture)] = {-13.0f, 14.0f, 25.4f};
    mesh.normals[static_cast<size_t>(PartId::BtnCapture)] = {0, 0, 1};
    AddSculptedBox(mesh, {-13.0f, 14.0f, 26.2f}, {3.7f, 3.7f, 1.8f}, 0.9f, 0.3f,
                   3, 3, 2, PartId::BtnCapture, RegionId::ButtonDark);

    // Home LED ring + dome button proud above center shell dome
    AddTorusZ(mesh, {13.0f, 14.0f, 25.8f}, 4.8f, 1.15f, 18, 6, PartId::Body, RegionId::LedHome);
    mesh.pivots[static_cast<size_t>(PartId::BtnHome)] = {13.0f, 14.0f, 25.2f};
    mesh.normals[static_cast<size_t>(PartId::BtnHome)] = {0, 0, 1};
    AddCylinderZ(mesh, {13.0f, 14.0f, 25.2f}, 4.0f, 3.8f, 3.4f, 16, 0.6f,
                 PartId::BtnHome, RegionId::ButtonDark);

    if (is_switch2) {
        // Front GameChat C button (distinctive Switch 2 Pro hardware) proud above center dome
        mesh.pivots[static_cast<size_t>(PartId::BtnC)] = {0.0f, 6.0f, 25.5f};
        mesh.normals[static_cast<size_t>(PartId::BtnC)] = {0, 0, 1};
        AddSculptedBox(mesh, {0.0f, 6.0f, 26.4f}, {3.8f, 3.8f, 1.8f}, 1.0f, 0.35f,
                       3, 3, 2, PartId::BtnC, RegionId::ButtonDark);

        // Sculpted rear grip paddles GL & GR
        mesh.pivots[static_cast<size_t>(PartId::BtnGL)] = {-54.0f, -18.0f, -20.5f};
        mesh.normals[static_cast<size_t>(PartId::BtnGL)] = {0.25f, 0.0f, -0.96f};
        AddSculptedBox(mesh, {-54.0f, -18.0f, -21.0f}, {6.0f, 13.0f, 3.0f}, 2.0f, 0.8f,
                       4, 6, 2, PartId::BtnGL, RegionId::PaddleRear);

        mesh.pivots[static_cast<size_t>(PartId::BtnGR)] = {54.0f, -18.0f, -20.5f};
        mesh.normals[static_cast<size_t>(PartId::BtnGR)] = {-0.25f, 0.0f, -0.96f};
        AddSculptedBox(mesh, {54.0f, -18.0f, -21.0f}, {6.0f, 13.0f, 3.0f}, 2.0f, 0.8f,
                       4, 6, 2, PartId::BtnGR, RegionId::PaddleRear);
    }

    // 4 Player LEDs on bottom rim
    AddPlayerLeds(mesh, -27.5f, 16.0f, 7.2f);
}

void BuildJoyConHalf(ControllerMesh& mesh, bool is_right, float x_off, bool is_switch2,
                     bool show_rail, bool with_c_btn) {
    const float sx = is_right ? 1.0f : -1.0f;
    const float half_w = is_switch2 ? 23.0f : 20.5f;
    const float half_h = is_switch2 ? 60.0f : 53.0f;
    const float half_d = is_switch2 ? 15.0f : 13.5f;
    const RegionId body_reg = is_right ? RegionId::RightGrip : RegionId::LeftGrip;

    AddSculptedBox(mesh, {x_off, 0.0f, 0.0f}, {half_w, half_h, half_d}, 18.0f, 3.6f,
                   10, 12, 5, PartId::Body, body_reg);

    // Ergonomic rear shoulder bulge
    AddSculptedBox(mesh, {x_off + sx * 2.0f, 18.0f, -half_d * 0.72f},
                   {half_w * 0.82f, half_h * 0.42f, 5.5f}, 10.0f, 1.5f,
                   6, 6, 3, PartId::Body, body_reg);

    // Inner metal/magnetic rail + SL/SR buttons
    if (show_rail) {
        const float rail_x = x_off - sx * (half_w + 1.8f);
        AddSculptedBox(mesh, {rail_x, 0.0f, -1.0f}, {2.6f, half_h * 0.86f, 6.2f}, 1.5f, 0.0f,
                       2, 8, 2, PartId::Body, RegionId::Rail);
        mesh.pivots[static_cast<size_t>(PartId::BtnSL)] = {rail_x - sx * 2.2f, 18.0f, -1.0f};
        mesh.normals[static_cast<size_t>(PartId::BtnSL)] = {-sx, 0, 0};
        AddSculptedBox(mesh, {rail_x - sx * 2.2f, 18.0f, -1.0f}, {1.6f, 7.5f, 3.5f}, 0.8f, 0.2f,
                       2, 3, 2, PartId::BtnSL, RegionId::ButtonDark);
        mesh.pivots[static_cast<size_t>(PartId::BtnSR)] = {rail_x - sx * 2.2f, -18.0f, -1.0f};
        mesh.normals[static_cast<size_t>(PartId::BtnSR)] = {-sx, 0, 0};
        AddSculptedBox(mesh, {rail_x - sx * 2.2f, -18.0f, -1.0f}, {1.6f, 7.5f, 3.5f}, 0.8f, 0.2f,
                       2, 3, 2, PartId::BtnSR, RegionId::ButtonDark);
        if (is_switch2 && is_right) {
            // Optical mouse sensor window on Switch 2 Joy-Con 2 inner edge
            AddSculptedBox(mesh, {rail_x - sx * 2.5f, 0.0f, -1.0f}, {0.9f, 5.0f, 3.0f}, 0.4f, 0.0f,
                           2, 2, 1, PartId::Body, RegionId::IrWindow);
        }
    }

    // L/R bumper & ZL/ZR curved trigger on top
    const PartId bump_id = is_right ? PartId::BtnR : PartId::BtnL;
    const PartId trig_id = is_right ? PartId::BtnZR : PartId::BtnZL;
    mesh.pivots[static_cast<size_t>(bump_id)] = {x_off + sx * 2.0f, half_h + 1.0f, 2.0f};
    mesh.normals[static_cast<size_t>(bump_id)] = {0, 1, 0};
    AddSculptedBox(mesh, {x_off + sx * 2.0f, half_h + 2.0f, 2.0f}, {half_w * 0.72f, 4.0f, 6.8f}, 3.5f, 0.8f,
                   5, 2, 2, bump_id, body_reg);

    mesh.pivots[static_cast<size_t>(trig_id)] = {x_off + sx * 2.0f, half_h - 4.0f, -half_d * 0.4f};
    mesh.normals[static_cast<size_t>(trig_id)] = {0, 0.65f, -0.75f};
    AddSculptedBox(mesh, {x_off + sx * 2.0f, half_h - 6.0f, -half_d - 2.0f},
                   {half_w * 0.66f, 8.5f, 5.8f}, 3.5f, 1.0f, 5, 3, 2, trig_id, RegionId::Trigger);

    if (!is_right) {
        // Left Joy-Con: Stick top, D-pad buttons bottom, Minus top-right, Capture bottom-right
        AddStickAssembly(mesh, {x_off, 24.0f, half_d}, 11.8f, 9.8f, 7.6f,
                         PartId::StickL, RegionId::StickRingL, RegionId::StickCap);
        mesh.pivots[static_cast<size_t>(PartId::DPad)] = {x_off, -10.0f, half_d + 0.8f};
        mesh.normals[static_cast<size_t>(PartId::DPad)] = {0, 0, 1};
        AddCylinderZ(mesh, {x_off, 1.5f, half_d}, 4.3f, 4.0f, 3.8f, 14, 0.6f, PartId::DPad, RegionId::ButtonDark);
        AddCylinderZ(mesh, {x_off, -21.5f, half_d}, 4.3f, 4.0f, 3.8f, 14, 0.6f, PartId::DPad, RegionId::ButtonDark);
        AddCylinderZ(mesh, {x_off - 11.2f, -10.0f, half_d}, 4.3f, 4.0f, 3.8f, 14, 0.6f, PartId::DPad, RegionId::ButtonDark);
        AddCylinderZ(mesh, {x_off + 11.2f, -10.0f, half_d}, 4.3f, 4.0f, 3.8f, 14, 0.6f, PartId::DPad, RegionId::ButtonDark);

        mesh.pivots[static_cast<size_t>(PartId::BtnMinus)] = {x_off + 10.5f, 41.0f, half_d + 0.5f};
        mesh.normals[static_cast<size_t>(PartId::BtnMinus)] = {0, 0, 1};
        AddSculptedBox(mesh, {x_off + 10.5f, 41.0f, half_d + 1.8f}, {3.6f, 1.2f, 1.6f}, 0.4f, 0.0f,
                       2, 2, 2, PartId::BtnMinus, RegionId::ButtonDark);

        mesh.pivots[static_cast<size_t>(PartId::BtnCapture)] = {x_off + 8.5f, -33.0f, half_d + 0.5f};
        mesh.normals[static_cast<size_t>(PartId::BtnCapture)] = {0, 0, 1};
        AddSculptedBox(mesh, {x_off + 8.5f, -33.0f, half_d + 1.8f}, {3.2f, 3.2f, 1.6f}, 0.8f, 0.2f,
                       2, 2, 2, PartId::BtnCapture, RegionId::ButtonDark);
    } else {
        // Right Joy-Con: ABXY top, Stick bottom, Plus top-left, Home bottom-left, optional C button
        struct Btn { PartId id; RegionId reg; Vec3 pos; };
        const std::array<Btn, 4> btns = {{
            {PartId::BtnX, RegionId::ButtonX, {x_off, 33.0f, half_d}},
            {PartId::BtnY, RegionId::ButtonY, {x_off - 11.2f, 22.0f, half_d}},
            {PartId::BtnA, RegionId::ButtonA, {x_off + 11.2f, 22.0f, half_d}},
            {PartId::BtnB, RegionId::ButtonB, {x_off, 11.0f, half_d}},
        }};
        for (const auto& b : btns) {
            mesh.pivots[static_cast<size_t>(b.id)] = b.pos;
            mesh.normals[static_cast<size_t>(b.id)] = {0, 0, 1};
            AddCylinderZ(mesh, b.pos, 4.4f, 4.1f, 3.9f, 14, 0.8f, b.id, b.reg);
        }

        AddStickAssembly(mesh, {x_off, -12.0f, half_d}, 11.8f, 9.8f, 7.6f,
                         PartId::StickR, RegionId::StickRingR, RegionId::StickCap);

        mesh.pivots[static_cast<size_t>(PartId::BtnPlus)] = {x_off - 10.5f, 41.0f, half_d + 0.5f};
        mesh.normals[static_cast<size_t>(PartId::BtnPlus)] = {0, 0, 1};
        AddCylinderZ(mesh, {x_off - 10.5f, 41.0f, half_d}, 3.0f, 2.8f, 2.6f, 10, 0.4f,
                     PartId::BtnPlus, RegionId::ButtonDark);

        AddTorusZ(mesh, {x_off - 8.5f, -33.0f, half_d + 0.8f}, 4.0f, 0.9f, 14, 5,
                  PartId::Body, RegionId::LedHome);
        mesh.pivots[static_cast<size_t>(PartId::BtnHome)] = {x_off - 8.5f, -33.0f, half_d};
        mesh.normals[static_cast<size_t>(PartId::BtnHome)] = {0, 0, 1};
        AddCylinderZ(mesh, {x_off - 8.5f, -33.0f, half_d}, 3.3f, 3.1f, 2.9f, 12, 0.5f,
                     PartId::BtnHome, RegionId::ButtonDark);

        if (with_c_btn) {
            mesh.pivots[static_cast<size_t>(PartId::BtnC)] = {x_off - 8.5f, -43.5f, half_d};
            mesh.normals[static_cast<size_t>(PartId::BtnC)] = {0, 0, 1};
            AddSculptedBox(mesh, {x_off - 8.5f, -43.5f, half_d + 1.6f}, {3.0f, 3.0f, 1.5f}, 0.7f, 0.25f,
                           2, 2, 2, PartId::BtnC, RegionId::ButtonDark);
        }

        // Bottom IR sensor window
        AddSculptedBox(mesh, {x_off, -half_h - 0.8f, -1.0f}, {9.0f, 1.2f, 5.2f}, 0.8f, 0.0f,
                       3, 2, 2, PartId::Body, RegionId::IrWindow);
    }
}

void BuildDualJoyConMesh(ControllerMesh& mesh, bool is_switch2) {
    mesh.style = is_switch2 ? Core::HID::NpadStyleIndex::JoyconDual2 : Core::HID::NpadStyleIndex::JoyconDual;
    mesh.camera_base_dist = 325.0f;
    mesh.base_radius = 122.0f;

    // Comfort Grip center bridge with realistic thickness & rear palm wings
    AddSculptedBox(mesh, {0, 2.0f, -4.0f}, {38.0f, 44.0f, 14.5f}, 8.0f, 1.8f,
                   8, 8, 4, PartId::Body, RegionId::TopBezel);
    AddPlayerLeds(mesh, -26.0f, 10.5f, 6.2f);
    BuildJoyConHalf(mesh, false, -52.0f, is_switch2, false, false);
    BuildJoyConHalf(mesh, true, 52.0f, is_switch2, false, is_switch2);
}

void BuildSingleJoyConMesh(ControllerMesh& mesh, bool is_right, bool is_switch2) {
    mesh.style = is_right
        ? (is_switch2 ? Core::HID::NpadStyleIndex::JoyconRight2 : Core::HID::NpadStyleIndex::JoyconRight)
        : (is_switch2 ? Core::HID::NpadStyleIndex::JoyconLeft2 : Core::HID::NpadStyleIndex::JoyconLeft);
    mesh.camera_base_dist = 270.0f;
    mesh.base_radius = 85.0f;
    BuildJoyConHalf(mesh, is_right, 0.0f, is_switch2, true, is_switch2 && is_right);
}

void BuildHandheldMesh(ControllerMesh& mesh, bool is_switch2) {
    mesh.style = is_switch2 ? Core::HID::NpadStyleIndex::Handheld2 : Core::HID::NpadStyleIndex::Handheld;
    mesh.camera_base_dist = 420.0f;
    mesh.base_radius = 165.0f;

    const float tablet_w = is_switch2 ? 98.0f : 86.0f;
    const float tablet_h = is_switch2 ? 58.0f : 52.0f;
    const float tablet_d = is_switch2 ? 9.5f : 8.8f;

    // Thick tablet chassis + top vents + wide rear kickstand + glossy glass screen
    AddSculptedBox(mesh, {0, 0, -2.0f}, {tablet_w, tablet_h, tablet_d}, 6.0f, 0.8f,
                   12, 8, 4, PartId::Body, RegionId::Shell);
    AddSculptedBox(mesh, {0, 0, tablet_d - 1.2f}, {tablet_w - 6.0f, tablet_h - 6.0f, 1.2f}, 2.0f, 0.0f,
                   8, 6, 1, PartId::Body, RegionId::ScreenGlass);
    // Top exhaust vent & power/volume buttons
    AddSculptedBox(mesh, {22.0f, tablet_h + 0.5f, -2.0f}, {18.0f, 1.4f, 3.8f}, 0.8f, 0.0f,
                   4, 2, 1, PartId::Body, RegionId::PortMetal);
    AddSculptedBox(mesh, {-tablet_w * 0.55f, tablet_h + 0.9f, -2.0f}, {10.0f, 1.4f, 2.5f}, 0.5f, 0.0f,
                   3, 1, 1, PartId::Body, RegionId::ButtonDark);
    // Wide OLED / Switch 2 kickstand seam on rear
    AddSculptedBox(mesh, {0, -tablet_h * 0.35f, -tablet_d - 2.3f},
                   {tablet_w * 0.86f, tablet_h * 0.42f, 1.2f}, 2.0f, 0.0f,
                   6, 4, 1, PartId::Body, RegionId::TopBezel);

    const float jc_x = tablet_w + (is_switch2 ? 22.0f : 19.5f);
    BuildJoyConHalf(mesh, false, -jc_x, is_switch2, false, false);
    BuildJoyConHalf(mesh, true, jc_x, is_switch2, false, is_switch2);
}

void BuildGameCubeMesh(ControllerMesh& mesh, bool is_switch2) {
    mesh.style = is_switch2 ? Core::HID::NpadStyleIndex::GameCube2 : Core::HID::NpadStyleIndex::GameCube;
    mesh.camera_base_dist = 345.0f;
    mesh.base_radius = 135.0f;

    // Classic chunky rounded GameCube body with deep sculpted bottom bridge
    AddSculptedBox(mesh, {0, 10.0f, 0.0f}, {70.0f, 35.0f, 20.5f}, 28.0f, 7.5f,
                   14, 8, 6, PartId::Body, RegionId::Shell, false, false, 0.92f);
    // Round control lobes (left & right front blisters)
    AddSphere(mesh, {-42.0f, 12.0f, 8.0f}, {28.0f, 27.0f, 18.0f}, 10, 16, PartId::Body, RegionId::Shell);
    AddSphere(mesh, {42.0f, 12.0f, 8.0f}, {28.0f, 27.0f, 18.0f}, 10, 16, PartId::Body, RegionId::Shell);

    // Iconic long sweeping GameCube palm handles
    const std::vector<Vec3> left_spine = {
        {-48.0f, 12.0f, 4.0f},
        {-58.0f, -8.0f, -2.0f},
        {-63.0f, -32.0f, -9.0f},
        {-64.0f, -56.0f, -16.0f},
        {-61.0f, -73.0f, -20.0f},
    };
    const std::vector<float> grx = {20.0f, 17.5f, 15.0f, 12.8f, 9.5f};
    const std::vector<float> grz = {18.0f, 16.5f, 14.5f, 12.2f, 9.2f};
    AddSweptGrip(mesh, left_spine, grx, grz, 16, PartId::Body, RegionId::LeftGrip);
    std::vector<Vec3> right_spine;
    for (const auto& p : left_spine) right_spine.push_back({-p.x, p.y, p.z});
    AddSweptGrip(mesh, right_spine, grx, grz, 16, PartId::Body, RegionId::RightGrip);

    // Deep analog L & R triggers + iconic purple Z bumper
    mesh.pivots[static_cast<size_t>(PartId::BtnZL)] = {-48.0f, 41.0f, -6.0f};
    mesh.normals[static_cast<size_t>(PartId::BtnZL)] = {0, 0.72f, -0.69f};
    AddSculptedBox(mesh, {-48.0f, 38.0f, -14.0f}, {16.5f, 10.5f, 9.5f}, 5.5f, 1.8f,
                   6, 4, 3, PartId::BtnZL, RegionId::Trigger);

    mesh.pivots[static_cast<size_t>(PartId::BtnZR)] = {48.0f, 41.0f, -6.0f};
    mesh.normals[static_cast<size_t>(PartId::BtnZR)] = {0, 0.72f, -0.69f};
    AddSculptedBox(mesh, {48.0f, 38.0f, -14.0f}, {16.5f, 10.5f, 9.5f}, 5.5f, 1.8f,
                   6, 4, 3, PartId::BtnZR, RegionId::Trigger);

    mesh.pivots[static_cast<size_t>(PartId::BtnR)] = {47.0f, 44.0f, 5.0f};
    mesh.normals[static_cast<size_t>(PartId::BtnR)] = {0.15f, 0.96f, 0.2f};
    AddSculptedBox(mesh, {47.0f, 45.0f, 5.0f}, {15.5f, 4.8f, 6.8f}, 3.5f, 0.8f,
                   5, 2, 2, PartId::BtnR, RegionId::ButtonZ);
    if (is_switch2) {
        mesh.pivots[static_cast<size_t>(PartId::BtnL)] = {-47.0f, 44.0f, 5.0f};
        mesh.normals[static_cast<size_t>(PartId::BtnL)] = {-0.15f, 0.96f, 0.2f};
        AddSculptedBox(mesh, {-47.0f, 45.0f, 5.0f}, {15.5f, 4.8f, 6.8f}, 3.5f, 0.8f,
                       5, 2, 2, PartId::BtnL, RegionId::ButtonZ);
    }

    // Main analog stick (octagonal gate!) and yellow C-Stick (smaller cap, octagonal gate!)
    AddStickAssembly(mesh, {-43.0f, 14.0f, 22.0f}, 14.2f, 11.8f, 9.0f,
                     PartId::StickL, RegionId::StickRingL, RegionId::StickCap, true);
    AddStickAssembly(mesh, {24.0f, -11.0f, 20.0f}, 10.6f, 8.2f, 8.2f,
                     PartId::StickR, RegionId::StickRingR, RegionId::ButtonY, true);

    // Classic small recessed GameCube D-Pad
    AddDPadCross(mesh, {-24.0f, -11.0f, 19.5f}, 10.5f, 3.8f, 4.4f);

    // Iconic GameCube face cluster: large green A, small red B, bean X (right), bean Y (top)
    mesh.pivots[static_cast<size_t>(PartId::BtnA)] = {43.0f, 14.0f, 23.0f};
    mesh.normals[static_cast<size_t>(PartId::BtnA)] = {0, 0, 1};
    AddCylinderZ(mesh, {43.0f, 14.0f, 23.0f}, 8.8f, 8.3f, 5.2f, 18, 1.8f, PartId::BtnA, RegionId::ButtonA);

    mesh.pivots[static_cast<size_t>(PartId::BtnB)] = {29.0f, 4.5f, 23.0f};
    mesh.normals[static_cast<size_t>(PartId::BtnB)] = {0, 0, 1};
    AddCylinderZ(mesh, {29.0f, 4.5f, 23.0f}, 4.8f, 4.4f, 4.6f, 16, 1.0f, PartId::BtnB, RegionId::ButtonB);

    mesh.pivots[static_cast<size_t>(PartId::BtnX)] = {58.0f, 16.0f, 22.5f};
    mesh.normals[static_cast<size_t>(PartId::BtnX)] = {0, 0, 1};
    AddSculptedBox(mesh, {58.0f, 16.0f, 24.5f}, {4.2f, 9.2f, 3.2f}, 3.6f, 0.9f,
                   4, 6, 3, PartId::BtnX, RegionId::ButtonX);

    mesh.pivots[static_cast<size_t>(PartId::BtnY)] = {41.0f, 29.0f, 22.5f};
    mesh.normals[static_cast<size_t>(PartId::BtnY)] = {0, 0, 1};
    AddSculptedBox(mesh, {41.0f, 29.0f, 24.5f}, {9.2f, 4.2f, 3.2f}, 3.6f, 0.9f,
                   6, 4, 3, PartId::BtnY, RegionId::ButtonY);

    // Center Start / Pause button
    mesh.pivots[static_cast<size_t>(PartId::BtnPlus)] = {0.0f, 14.0f, 21.0f};
    mesh.normals[static_cast<size_t>(PartId::BtnPlus)] = {0, 0, 1};
    AddCylinderZ(mesh, {0.0f, 14.0f, 21.0f}, 4.2f, 3.9f, 3.5f, 14, 0.6f,
                 PartId::BtnPlus, RegionId::ButtonDark);
}

size_t StyleToCacheSlot(Core::HID::NpadStyleIndex style) {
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

bool IsSwitch2Style(Core::HID::NpadStyleIndex s) {
    return s == Core::HID::NpadStyleIndex::Fullkey2 ||
           s == Core::HID::NpadStyleIndex::JoyconDual2 ||
           s == Core::HID::NpadStyleIndex::JoyconLeft2 ||
           s == Core::HID::NpadStyleIndex::JoyconRight2 ||
           s == Core::HID::NpadStyleIndex::Handheld2 ||
           s == Core::HID::NpadStyleIndex::GameCube2;
}

inline Vec3 ApplyPartTransform(const PartTransform& tf, const Vec3& p) {
    if (tf.identity) return p;
    return tf.rot.Mul(p - tf.pivot) + tf.pivot + tf.translate;
}

inline Vec3 ApplyPartNormal(const PartTransform& tf, const Vec3& n) {
    if (tf.identity) return n;
    return Normalize(tf.rot.Mul(n));
}

// Procedural hash for realistic diamond grip micro-grain & ink splatters
inline float Hash2D(float x, float y) {
    const float v = std::sin(x * 12.9898f + y * 78.233f) * 43758.5453f;
    return v - std::floor(v);
}

// Evaluates authentic real-world Nintendo edition decals directly in 3D model space!
Vec3 EvaluateSurfaceAlbedo(const EditionPalette& pal, RegionId reg,
                           const Vec3& mpos, const ControllerAnimState& anim) {
    switch (reg) {
    case RegionId::Shell: {
        Vec3 c = pal.shell;
        if (pal.decal_style == 1) {
            // Xenoblade Chronicles 2: gold V-wings and glowing emerald Aegis core crystal
            const float ad = std::fabs(mpos.x);
            if (mpos.z > 10.0f && mpos.y > -20.0f && mpos.y < 22.0f) {
                if (ad < 8.5f && std::fabs(mpos.y - 2.0f) * 0.65f + ad < 9.5f) {
                    c = Lerp(c, pal.accent_primary, 0.92f);
                } else if (std::fabs(mpos.y - (ad * 0.42f - 4.0f)) < 1.8f && ad > 6.0f && ad < 42.0f) {
                    c = pal.accent_secondary;
                }
            }
        } else if (pal.decal_style == 2) {
            // Super Smash Bros. Ultimate: iconic off-center silver/white cross
            if (mpos.z > 12.0f) {
                const float vbar = std::fabs(mpos.x + 14.0f);
                const float hbar = std::fabs(mpos.y + 4.0f);
                if (vbar < 5.2f || hbar < 4.5f) {
                    c = pal.accent_primary;
                }
            }
        } else if (pal.decal_style == 3) {
            // Zelda: Tears of the Kingdom: mint/gold Zonai concentric rings & crest
            if (mpos.z > 12.0f) {
                const float d = std::sqrt((mpos.x + 12.0f) * (mpos.x + 12.0f) + mpos.y * mpos.y);
                if (std::fabs(d - 22.0f) < 1.5f || std::fabs(d - 14.0f) < 1.1f) {
                    c = pal.accent_primary;
                } else if (std::fabs(mpos.x - 16.0f) < 2.2f && mpos.y > -12.0f && mpos.y < 14.0f) {
                    c = pal.accent_secondary;
                }
            }
        } else if (pal.decal_style == 4 || pal.decal_style == 5) {
            // Splatoon 2 / Splatoon 3: authentic vibrant ink splatters
            const float n1 = std::sin(mpos.x * 0.14f + mpos.y * 0.09f) * std::cos(mpos.y * 0.16f);
            if (mpos.z > 10.0f && mpos.x < -12.0f && n1 > 0.35f) {
                c = pal.accent_primary;
            } else if (mpos.z > 10.0f && mpos.x > 12.0f && n1 < -0.35f) {
                c = pal.accent_secondary;
            }
        } else if (pal.decal_style == 6 || pal.decal_style == 7) {
            // Monster Hunter Rise (gold) / Sunbreak (silver-gold) crest lines
            if (mpos.z > 12.0f) {
                const float wave = std::fabs(std::sin(mpos.x * 0.22f) * 6.0f - (mpos.y - 2.0f));
                if (wave < 1.6f && std::fabs(mpos.x) < 38.0f) {
                    c = pal.accent_primary;
                }
                const float crest = std::fabs(mpos.x) * 1.1f + std::fabs(mpos.y + 4.0f) * 0.7f;
                if (crest > 10.0f && crest < 12.8f) {
                    c = pal.accent_secondary;
                }
            }
        } else if (pal.decal_style == 8) {
            // Pokemon Scarlet & Violet diagonal emblems
            if (mpos.z > 12.0f && std::fabs(mpos.x + mpos.y * 0.5f) < 3.0f) {
                c = (mpos.x < 0.0f) ? pal.accent_primary : pal.accent_secondary;
            }
        }
        return c;
    }
    case RegionId::LeftGrip: return pal.left_grip;
    case RegionId::RightGrip: return pal.right_grip;
    case RegionId::TopBezel: return pal.top_bezel;
    case RegionId::Rail: return pal.rail;
    case RegionId::ButtonFace: return pal.btn_face;
    case RegionId::ButtonA: return pal.btn_a;
    case RegionId::ButtonB: return pal.btn_b;
    case RegionId::ButtonX: return pal.btn_x;
    case RegionId::ButtonY: return pal.btn_y;
    case RegionId::ButtonZ: return pal.btn_z;
    case RegionId::ButtonDark: return pal.btn_dark;
    case RegionId::DPad: return pal.dpad;
    case RegionId::StickRingL: return pal.stick_ring_l;
    case RegionId::StickRingR: return pal.stick_ring_r;
    case RegionId::StickCap: return pal.stick_cap;
    case RegionId::StickShaft: return pal.stick_shaft;
    case RegionId::Trigger: return pal.trigger;
    case RegionId::InternalPcb: {
        // Authentic dark emerald PCB with subtle gold trace grid lines
        Vec3 pcb = Rgb(14, 72, 46);
        const float gx = std::fabs(std::fmod(std::fabs(mpos.x), 8.0f) - 4.0f);
        const float gy = std::fabs(std::fmod(std::fabs(mpos.y), 8.0f) - 4.0f);
        if (gx < 0.35f || gy < 0.35f) pcb = Rgb(188, 152, 72);
        return pcb;
    }
    case RegionId::InternalBattery: return Rgb(128, 136, 148);
    case RegionId::InternalMotorL: {
        const float glow = Clamp01(anim.rumble_left * 1.4f);
        return Lerp(Rgb(165, 170, 178), Rgb(0, 225, 255), glow * 0.85f);
    }
    case RegionId::InternalMotorR: {
        const float glow = Clamp01(anim.rumble_right * 1.4f);
        return Lerp(Rgb(165, 170, 178), Rgb(255, 80, 180), glow * 0.85f);
    }
    case RegionId::ScreenGlass: {
        // Deep OLED dark glass with crisp subtle cyan/violet studio reflection band
        const float band = Clamp01(1.0f - std::fabs(mpos.x * 0.008f + mpos.y * 0.014f - 0.15f) * 3.2f);
        return Lerp(Rgb(12, 16, 26), Rgb(42, 62, 92), band * 0.65f);
    }
    case RegionId::LedHome: return pal.home_led;
    case RegionId::LedPlayer0: return (anim.player_led_mask & 1) ? Rgb(0, 240, 170) : Rgb(26, 30, 38);
    case RegionId::LedPlayer1: return (anim.player_led_mask & 2) ? Rgb(0, 240, 170) : Rgb(26, 30, 38);
    case RegionId::LedPlayer2: return (anim.player_led_mask & 4) ? Rgb(0, 240, 170) : Rgb(26, 30, 38);
    case RegionId::LedPlayer3: return (anim.player_led_mask & 8) ? Rgb(0, 240, 170) : Rgb(26, 30, 38);
    case RegionId::PortMetal: return Rgb(175, 182, 194);
    case RegionId::IrWindow: return Rgb(18, 8, 22);
    case RegionId::PaddleRear: return pal.btn_dark;
    }
    return pal.shell;
}

float PartPressedAmount(PartId part, const ControllerAnimState& a) {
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
    case PartId::StickL: return a.l_stick_click;
    case PartId::StickR: return a.r_stick_click;
    default: return 0.0f;
    }
}

bool IsPartMappingHighlighted(PartId part, const ControllerAnimState& a) {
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

} // namespace

Controller3DRenderer::Controller3DRenderer() = default;

EditionPalette Controller3DRenderer::GetPalette(ControllerEdition edition,
                                                Core::HID::NpadStyleIndex style) {
    EditionPalette p{};
    p.shell = Rgb(38, 40, 48);
    p.left_grip = Rgb(32, 34, 42);
    p.right_grip = Rgb(32, 34, 42);
    p.top_bezel = Rgb(24, 26, 32);
    p.rail = Rgb(42, 46, 54);
    p.btn_face = Rgb(28, 30, 36);
    p.btn_a = p.btn_b = p.btn_x = p.btn_y = Rgb(28, 30, 36);
    p.btn_z = Rgb(92, 68, 178);
    p.btn_dark = Rgb(30, 32, 38);
    p.dpad = Rgb(30, 32, 38);
    p.stick_ring_l = p.stick_ring_r = Rgb(28, 30, 36);
    p.stick_cap = Rgb(34, 36, 42);
    p.stick_shaft = Rgb(148, 154, 166);
    p.trigger = Rgb(34, 36, 44);
    p.accent_primary = Rgb(0, 210, 255);
    p.accent_secondary = Rgb(220, 180, 90);
    p.home_led = Rgb(0, 210, 255);

    switch (edition) {
    case ControllerEdition::ClassicBlack:
        p.shell = Rgb(34, 36, 42);
        p.shell_opacity = 0.72f;
        p.translucent_shell = true;
        p.shell_roughness = 0.24f;
        break;
    case ControllerEdition::Splatoon2:
        p.shell = Rgb(36, 38, 46);
        p.left_grip = Rgb(30, 224, 102);   // Neon Green
        p.right_grip = Rgb(248, 60, 146);  // Neon Pink
        p.accent_primary = Rgb(30, 224, 102);
        p.accent_secondary = Rgb(248, 60, 146);
        p.home_led = Rgb(30, 224, 102);
        p.decal_style = 4;
        break;
    case ControllerEdition::Xenoblade2:
        p.shell = Rgb(30, 26, 34);
        p.left_grip = Rgb(192, 24, 68);
        p.right_grip = Rgb(192, 24, 68);
        p.accent_primary = Rgb(24, 232, 168);  // Emerald Aegis crystal
        p.accent_secondary = Rgb(232, 196, 86); // Gold wings
        p.home_led = Rgb(24, 232, 168);
        p.decal_style = 1;
        break;
    case ControllerEdition::SmashBrosUltimate:
        p.shell = Rgb(32, 34, 40);
        p.left_grip = Rgb(228, 230, 235);
        p.right_grip = Rgb(228, 230, 235);
        p.accent_primary = Rgb(222, 225, 232);
        p.home_led = Rgb(220, 232, 255);
        p.decal_style = 2;
        break;
    case ControllerEdition::MonsterHunterRise:
        p.shell = Rgb(34, 34, 38);
        p.left_grip = Rgb(26, 26, 32);
        p.right_grip = Rgb(26, 26, 32);
        p.accent_primary = Rgb(218, 178, 72);
        p.accent_secondary = Rgb(186, 134, 48);
        p.home_led = Rgb(230, 180, 68);
        p.decal_style = 6;
        break;
    case ControllerEdition::MonsterHunterSunbreak:
        p.shell = Rgb(28, 30, 36);
        p.left_grip = Rgb(178, 184, 196);
        p.right_grip = Rgb(178, 184, 196);
        p.accent_primary = Rgb(214, 184, 96);
        p.accent_secondary = Rgb(182, 46, 62);
        p.home_led = Rgb(214, 184, 96);
        p.decal_style = 7;
        break;
    case ControllerEdition::Splatoon3:
        p.shell = Rgb(32, 34, 42);
        p.left_grip = Rgb(44, 96, 232);    // Deep Cobalt Blue
        p.right_grip = Rgb(228, 236, 32);  // Acid Neon Yellow
        p.accent_primary = Rgb(44, 96, 232);
        p.accent_secondary = Rgb(228, 236, 32);
        p.home_led = Rgb(228, 236, 32);
        p.decal_style = 5;
        break;
    case ControllerEdition::ZeldaTotk:
        p.shell = Rgb(30, 32, 38);
        p.left_grip = Rgb(32, 34, 40);
        p.right_grip = Rgb(230, 228, 222);
        p.accent_primary = Rgb(216, 180, 78);
        p.accent_secondary = Rgb(46, 206, 174);
        p.home_led = Rgb(46, 206, 174);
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
        p.top_bezel = Rgb(26, 28, 34);
        p.grip_roughness = 0.45f;
        break;
    case ControllerEdition::AnimalCrossing:
        p.left_grip = Rgb(130, 224, 186);  // Pastel Mint
        p.right_grip = Rgb(118, 202, 236); // Pastel Sky Blue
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
        p.top_bezel = Rgb(28, 30, 38);
        p.home_led = Rgb(255, 215, 0);
        break;
    case ControllerEdition::PokemonScarletViolet:
        p.left_grip = Rgb(230, 62, 46);    // Scarlet
        p.right_grip = Rgb(126, 60, 196);  // Violet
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
        p.shell = Rgb(32, 34, 38);
        p.left_grip = Rgb(30, 32, 36);
        p.right_grip = Rgb(30, 32, 36);
        p.top_bezel = Rgb(168, 172, 180);  // Pale gray Switch 2 Pro top bezel
        p.stick_ring_l = Rgb(56, 186, 236);// Light Blue accent
        p.stick_ring_r = Rgb(238, 92, 86); // Light Coral Red accent
        p.accent_primary = Rgb(56, 186, 236);
        p.accent_secondary = Rgb(238, 92, 86);
        p.home_led = Rgb(56, 186, 236);
        p.shell_roughness = 0.36f;
        break;
    case ControllerEdition::GameCubeIndigo:
        p.shell = Rgb(86, 78, 168);
        p.left_grip = Rgb(82, 74, 164);
        p.right_grip = Rgb(82, 74, 164);
        p.glossy_body = true;
        break;
    case ControllerEdition::GameCubeJetBlack:
        p.shell = Rgb(26, 28, 34);
        p.left_grip = Rgb(24, 26, 32);
        p.right_grip = Rgb(24, 26, 32);
        p.glossy_body = true;
        break;
    case ControllerEdition::GameCubePlatinum:
        p.shell = Rgb(192, 198, 206);
        p.left_grip = Rgb(186, 192, 200);
        p.right_grip = Rgb(186, 192, 200);
        p.shell_metallic = 0.58f;
        p.shell_roughness = 0.28f;
        break;
    case ControllerEdition::GameCubeSpiceOrange:
        p.shell = Rgb(232, 108, 32);
        p.left_grip = Rgb(228, 104, 28);
        p.right_grip = Rgb(228, 104, 28);
        p.glossy_body = true;
        break;
    case ControllerEdition::GameCubeEmerald:
        p.shell = Rgb(24, 166, 152);
        p.left_grip = Rgb(20, 156, 142);
        p.right_grip = Rgb(20, 156, 142);
        p.shell_opacity = 0.78f;
        p.translucent_shell = true;
        p.shell_roughness = 0.22f;
        break;
    case ControllerEdition::Count:
        break;
    }

    // Authentic GameCube face button colors on GameCube silhouette
    if (style == Core::HID::NpadStyleIndex::GameCube ||
        style == Core::HID::NpadStyleIndex::GameCube2) {
        p.btn_a = Rgb(30, 184, 134);
        p.btn_b = Rgb(222, 48, 52);
        p.btn_x = Rgb(176, 182, 192);
        p.btn_y = Rgb(242, 208, 38); // Yellow C-stick & Y accent
        p.btn_z = Rgb(106, 82, 186);
        p.trigger = Rgb(168, 174, 182);
    }

    return p;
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

    // Clear with transparent pixels so QFrame theme background + studio radial glow shows cleanly
    target.fill(Qt::transparent);
    u32* pixels = reinterpret_cast<u32*>(target.bits());
    const int stride_u32 = target.bytesPerLine() / 4;

    // Soft studio ground contact shadow under the floating 3D controller
    const float sh_cx = w * 0.5f;
    const float sh_cy = h * 0.80f;
    const float sh_rx = w * 0.28f * std::clamp(zoom, 0.7f, 1.3f);
    const float sh_ry = h * 0.085f * std::clamp(zoom, 0.7f, 1.3f);
    for (int y = std::max(0, static_cast<int>(sh_cy - sh_ry));
         y < std::min(h, static_cast<int>(sh_cy + sh_ry)); ++y) {
        const float dy = (y - sh_cy) / sh_ry;
        for (int x = std::max(0, static_cast<int>(sh_cx - sh_rx));
             x < std::min(w, static_cast<int>(sh_cx + sh_rx)); ++x) {
            const float dx = (x - sh_cx) / sh_rx;
            const float d2 = dx * dx + dy * dy;
            if (d2 < 1.0f) {
                const float a = (1.0f - d2) * (1.0f - d2) * 0.34f;
                const u8 alpha = static_cast<u8>(a * 255.0f);
                pixels[y * stride_u32 + x] = (static_cast<u32>(alpha) << 24);
            }
        }
    }

    const ControllerMesh& mesh = GetOrBuildMesh(style);
    const EditionPalette pal = GetPalette(edition, style);

    // Compute live per-part 3D animation transforms
    std::array<PartTransform, static_cast<size_t>(PartId::Count)> part_tf{};
    for (size_t i = 0; i < part_tf.size(); ++i) {
        const PartId pid = static_cast<PartId>(i);
        part_tf[i].pivot = mesh.pivots[i];
        const float pressed = PartPressedAmount(pid, anim);
        if (pid == PartId::BtnZL || pid == PartId::BtnZR) {
            if (pressed > 0.005f) {
                const float ang = pressed * 0.38f; // Real hinge pivot trigger squeeze (~22 deg)
                part_tf[i].rot = Mat3::RotX(ang);
                part_tf[i].translate = {0, -pressed * 1.2f, -pressed * 1.8f};
                part_tf[i].identity = false;
            }
        } else if (pid == PartId::DPad) {
            const float tilt_y = (anim.d_right - anim.d_left) * 0.24f;
            const float tilt_x = (anim.d_down - anim.d_up) * 0.24f;
            const float any_d = Clamp01(anim.d_up + anim.d_down + anim.d_left + anim.d_right);
            if (std::fabs(tilt_x) > 0.005f || std::fabs(tilt_y) > 0.005f || any_d > 0.005f) {
                part_tf[i].rot = Mat3::RotY(tilt_y) * Mat3::RotX(tilt_x);
                part_tf[i].translate = {0, 0, -any_d * 1.4f};
                part_tf[i].identity = false;
            }
        } else if (pid == PartId::StickL || pid == PartId::StickR) {
            const float sx = (pid == PartId::StickL) ? anim.l_stick_x : anim.r_stick_x;
            const float sy = (pid == PartId::StickL) ? anim.l_stick_y : anim.r_stick_y;
            if (std::fabs(sx) > 0.005f || std::fabs(sy) > 0.005f || pressed > 0.005f) {
                // Realistic +-28 degree spherical thumbstick tilt + axial click plunge
                part_tf[i].rot = Mat3::RotY(sx * 0.48f) * Mat3::RotX(-sy * 0.48f);
                part_tf[i].translate = {0, 0, -pressed * 2.8f};
                part_tf[i].identity = false;
            }
        } else if (pressed > 0.005f) {
            part_tf[i].translate = Normalize(mesh.normals[i]) * (-pressed * 3.1f);
            part_tf[i].identity = false;
        }
    }

    // Camera matrix: orbit yaw + pitch + optional live gyro + subtle HD Rumble micro-shake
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

    // Pre-transform all vertices into camera space + screen projection
    struct XformedVtx {
        Vec3 cam_pos{};
        Vec3 cam_n{};
        Vec3 model_pos{};
        float sx = 0.0f;
        float sy = 0.0f;
        float depth = 0.0f;
    };
    const size_t vcount = mesh.vertices.size();
    std::vector<XformedVtx> xv(vcount);
    for (size_t i = 0; i < vcount; ++i) {
        const auto& v = mesh.vertices[i];
        const auto& tf = part_tf[static_cast<size_t>(v.part)];
        const Vec3 mp = ApplyPartTransform(tf, v.pos);
        const Vec3 mn = ApplyPartNormal(tf, v.normal);
        const Vec3 cp = view_rot.Mul(mp + shake);
        const Vec3 cn = Normalize(view_rot.Mul(mn));
        const float z = cam_dist - cp.z;
        const float inv_z = focal / std::max(40.0f, z);
        xv[i] = {cp, cn, mp, cx + cp.x * inv_z, cy - cp.y * inv_z, z};
    }

    // 3-point studio PBR lighting (camera space)
    const Vec3 l_key = Normalize({-0.45f, 0.72f, 0.85f});
    const Vec3 l_fill = Normalize({0.75f, 0.25f, 0.60f});
    const Vec3 l_rim = Normalize({0.0f, 0.60f, -0.80f});
    const Vec3 c_key = {1.05f, 1.02f, 0.98f};
    const Vec3 c_fill = {0.36f, 0.48f, 0.68f};
    const Vec3 c_rim = {0.72f, 0.84f, 1.05f};
    const Vec3 c_amb = {0.14f, 0.15f, 0.19f};

    // Soft dual-axis studio alpha + double-check camera orientation: compute world normal directly
    auto raster_tri = [&](const Triangle& tri, bool blend_translucent) {
        const auto& v0 = xv[tri.i0];
        const auto& v1 = xv[tri.i1];
        const auto& v2 = xv[tri.i2];

        const float area = (v1.sx - v0.sx) * (v2.sy - v0.sy) - (v1.sy - v0.sy) * (v2.sx - v0.sx);
        if (std::fabs(area) < 0.05f) return;
        // Backface cull only using screen-space winding (negative = front-facing after Y flip)
        if (area >= 0.0f) return;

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

        float rough = pal.shell_roughness;
        float metallic = pal.shell_metallic;
        if (tri.region == RegionId::LeftGrip || tri.region == RegionId::RightGrip) {
            rough = pal.grip_roughness;
            metallic = 0.02f;
        } else if (tri.region == RegionId::ButtonA || tri.region == RegionId::ButtonB ||
                   tri.region == RegionId::ButtonX || tri.region == RegionId::ButtonY ||
                   tri.region == RegionId::ScreenGlass || pal.glossy_body) {
            rough = 0.16f;
            metallic = 0.08f;
        } else if (tri.region == RegionId::PortMetal || tri.region == RegionId::StickShaft ||
                   tri.region == RegionId::Rail) {
            rough = 0.22f;
            metallic = 0.85f;
        } else if (tri.region == RegionId::StickCap) {
            rough = 0.82f;
            metallic = 0.0f;
        }

        const float shininess = std::max(4.0f, 2.0f / std::max(0.02f, rough * rough) - 2.0f);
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

                Vec3 n = Normalize(v0.cam_n * w0 + v1.cam_n * w1 + v2.cam_n * w2);
                Vec3 mpos = v0.model_pos * w0 + v1.model_pos * w1 + v2.model_pos * w2;
                Vec3 base = EvaluateSurfaceAlbedo(pal, tri.region, mpos, anim);

                // Subtle diamond micro-texture on grips and rubber thumbstick caps
                if (tri.region == RegionId::StickCap ||
                    tri.region == RegionId::LeftGrip || tri.region == RegionId::RightGrip) {
                    const float grain = (Hash2D(std::floor(mpos.x * 1.9f), std::floor(mpos.y * 1.9f)) - 0.5f) * 0.08f;
                    base = base * (1.0f + grain);
                }

                Vec3 lit{};
                if (is_emissive_led) {
                    lit = base * 1.6f;
                } else {
                    const Vec3 view_dir = {0.0f, 0.0f, 1.0f};
                    const float ndl_k = std::max(0.0f, Dot(n, l_key));
                    const float ndl_f = std::max(0.0f, Dot(n, l_fill));
                    const float ndl_r = std::max(0.0f, Dot(n, l_rim));
                    const float ndv = std::max(0.0f, Dot(n, view_dir));
                    const float fresnel = std::pow(1.0f - ndv, 3.2f);

                    const Vec3 h_key = Normalize(l_key + view_dir);
                    const Vec3 h_fill = Normalize(l_fill + view_dir);
                    const float spec_k = std::pow(std::max(0.0f, Dot(n, h_key)), shininess);
                    const float spec_f = std::pow(std::max(0.0f, Dot(n, h_fill)), shininess * 0.7f);
                    const float spec_strength = Lerp({0.06f, 0, 0}, {0.95f, 0, 0}, metallic).x +
                                                (pal.glossy_body || pal.translucent_shell ? 0.35f : 0.14f);
                    const Vec3 spec_col = Lerp({1.0f, 1.0f, 1.0f}, base, metallic);

                    // Soft vertical ambient occlusion darkening under controller
                    const float ao = std::clamp(0.76f + (mpos.y + 60.0f) * 0.0028f, 0.68f, 1.0f);
                    const Vec3 diff = base * (1.0f - metallic * 0.65f) *
                                      (c_amb + c_key * ndl_k + c_fill * ndl_f * 0.55f) * ao;
                    const Vec3 spec = spec_col * (c_key * spec_k + c_fill * spec_f * 0.45f) * spec_strength;
                    const Vec3 rim = c_rim * (ndl_r * 0.38f + fresnel * (pal.translucent_shell ? 0.70f : 0.42f));
                    lit = diff + spec + rim;

                    // Crisp luminous highlight on pressed buttons & active mapping blink
                    if (pressed > 0.05f) {
                        lit = Lerp(lit, Rgb(0, 232, 255), pressed * 0.45f);
                    }
                    if (is_map_hi) {
                        lit = Lerp(lit, Rgb(255, 198, 42), anim.mapping_pulse * 0.72f);
                    }
                }

                // Tone-map (ACES-lite Reinhard) + gamma 2.2 encode
                auto encode = [](float c) -> u8 {
                    c = std::max(0.0f, c);
                    c = c / (1.0f + c * 0.55f) * 1.15f;
                    c = std::pow(Clamp01(c), 1.0f / 2.2f);
                    return static_cast<u8>(c * 255.0f + 0.5f);
                };

                const u8 sr = encode(lit.x);
                const u8 sg = encode(lit.y);
                const u8 sb = encode(lit.z);

                if (opacity >= 0.999f) {
                    dst_row[x] = 0xFF000000u | (static_cast<u32>(sr) << 16) |
                                 (static_cast<u32>(sg) << 8) | static_cast<u32>(sb);
                } else {
                    const u32 bg = dst_row[x];
                    const float ba = static_cast<float>((bg >> 24) & 0xFFu) / 255.0f;
                    const float br = static_cast<float>((bg >> 16) & 0xFFu);
                    const float bgc = static_cast<float>((bg >> 8) & 0xFFu);
                    const float bb = static_cast<float>(bg & 0xFFu);
                    const float out_a = opacity + ba * (1.0f - opacity);
                    const u8 oa = static_cast<u8>(std::clamp(out_a, 0.0f, 1.0f) * 255.0f);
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

    // Pass 1: all opaque geometry (grips, buttons, sticks, triggers, internal PCB/battery/motors)
    for (const auto& tri : mesh.opaque_tris) {
        raster_tri(tri, false);
    }
    // Pass 2: translucent polycarbonate shell over internal electronics (if edition is translucent)
    for (const auto& tri : mesh.translucent_tris) {
        raster_tri(tri, pal.translucent_shell);
    }

    // Pass 3: depth-tested 3D-projected crisp button legends (never bleed through rear/sides)
    struct LegendSpec {
        PartId part;
        const char* label;
        float z_pad;
        int font_px;
        QColor color;
    };
    const bool is_gc = style == Core::HID::NpadStyleIndex::GameCube ||
                       style == Core::HID::NpadStyleIndex::GameCube2;
    const bool is_s2 = IsSwitch2Style(style);
    const std::array<LegendSpec, 13> legends = {{
        {PartId::BtnA, "A", is_gc ? 7.2f : 6.4f, is_gc ? 11 : 9, QColor(248, 250, 255)},
        {PartId::BtnB, "B", is_gc ? 5.8f : 6.4f, 9, QColor(248, 250, 255)},
        {PartId::BtnX, "X", is_gc ? 4.4f : 6.4f, 9, is_gc ? QColor(28, 32, 42) : QColor(248, 250, 255)},
        {PartId::BtnY, "Y", is_gc ? 4.4f : 6.4f, 9, is_gc ? QColor(28, 32, 42) : QColor(248, 250, 255)},
        {PartId::BtnPlus, "+", 4.2f, 9, QColor(235, 240, 250)},
        {PartId::BtnMinus, "-", 4.2f, 9, QColor(235, 240, 250)},
        {PartId::BtnL, "L", 5.8f, 8, QColor(235, 240, 250)},
        {PartId::BtnR, is_gc ? "Z" : "R", 5.8f, 8, QColor(235, 240, 250)},
        {PartId::BtnZL, is_gc ? "L" : "ZL", 9.6f, 8, is_gc ? QColor(32, 36, 46) : QColor(235, 240, 250)},
        {PartId::BtnZR, is_gc ? "R" : "ZR", 9.6f, 8, is_gc ? QColor(32, 36, 46) : QColor(235, 240, 250)},
        {PartId::BtnC, is_s2 ? "C" : "", 3.6f, 8, QColor(235, 240, 250)},
        {PartId::BtnGL, is_s2 ? "GL" : "", 4.0f, 8, QColor(225, 232, 248)},
        {PartId::BtnGR, is_s2 ? "GR" : "", 4.0f, 8, QColor(225, 232, 248)},
    }};

    QPainter lp(&target);
    lp.setRenderHint(QPainter::Antialiasing);
    lp.setRenderHint(QPainter::TextAntialiasing);
    QFont lf = lp.font();
    lf.setBold(true);
    for (const auto& lg : legends) {
        if (lg.label[0] == '\0') continue;
        const size_t pi = static_cast<size_t>(lg.part);
        const Vec3 base_pivot = mesh.pivots[pi];
        const Vec3 base_n = Normalize(mesh.normals[pi]);
        if (Length(base_pivot) < 0.1f) continue;

        const auto& tf = part_tf[pi];
        const Vec3 mp = ApplyPartTransform(tf, base_pivot + base_n * lg.z_pad);
        const Vec3 mn = ApplyPartNormal(tf, base_n);
        const Vec3 cp = view_rot.Mul(mp + shake);
        const Vec3 cn = Normalize(view_rot.Mul(mn));
        // Skip labels facing away from the camera
        if (cn.z < 0.25f) continue;

        const float depth = cam_dist - cp.z;
        const float inv_z = focal / std::max(40.0f, depth);
        const float sx = cx + cp.x * inv_z;
        const float sy = cy - cp.y * inv_z;
        const int ix = static_cast<int>(sx + 0.5f);
        const int iy = static_cast<int>(sy + 0.5f);
        if (ix < 4 || ix >= w - 4 || iy < 4 || iy >= h - 4) continue;

        const float zb = z_buffer_[static_cast<size_t>(iy) * static_cast<size_t>(w) + static_cast<size_t>(ix)];
        if (depth > zb + 6.0f) continue;

        const float scale_f = std::clamp(zoom, 0.75f, 1.35f);
        lf.setPixelSize(std::max(7, static_cast<int>(lg.font_px * scale_f)));
        lp.setFont(lf);
        QColor c = lg.color;
        c.setAlphaF(std::clamp((cn.z - 0.15f) / 0.65f, 0.0f, 0.96f));
        const QString text = QLatin1String(lg.label);
        const QRect box(ix - 14, iy - 9, 28, 18);
        lp.setPen(QColor(0, 0, 0, c.alpha() * 140 / 255));
        lp.drawText(box.translated(0, 1), Qt::AlignCenter, text);
        lp.setPen(c);
        lp.drawText(box, Qt::AlignCenter, text);
    }
    lp.end();
}

} // namespace Storm3D
