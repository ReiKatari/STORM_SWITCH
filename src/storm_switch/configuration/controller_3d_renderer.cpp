// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/configuration/controller_3d_renderer.h"
#include "storm_switch/configuration/controller_3d_atlas.h"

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

inline Vec3 ComputeTangent(const Vec3& n) {
    const Vec3 up = (std::fabs(n.y) < 0.92f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    return Normalize(Cross(up, n));
}

inline void EmitTri(ControllerMesh& mesh, u32 a, u32 b, u32 c,
                    PartId part, RegionId region, bool translucent) {
    const Triangle t{a, b, c, part, region, translucent};
    if (translucent) {
        mesh.translucent_tris.push_back(t);
    } else {
        mesh.opaque_tris.push_back(t);
    }
}

inline u32 AddVtx(ControllerMesh& mesh, const Vec3& p, const Vec3& n,
                  float u, float v, PartId part, RegionId region, float ao = 1.0f) {
    const Vec3 nn = Normalize(n);
    const u32 idx = static_cast<u32>(mesh.vertices.size());
    mesh.vertices.push_back({p, nn, ComputeTangent(nn), u, v, part, region, ao});
    return idx;
}

AtlasTileUV RegionDefaultTile(RegionId reg, PartId part) {
    switch (part) {
    case PartId::BtnA: return AtlasLayout::ButtonCellUV(AtlasLayout::CellA);
    case PartId::BtnB: return AtlasLayout::ButtonCellUV(AtlasLayout::CellB);
    case PartId::BtnX: return AtlasLayout::ButtonCellUV(AtlasLayout::CellX);
    case PartId::BtnY: return AtlasLayout::ButtonCellUV(AtlasLayout::CellY);
    case PartId::BtnPlus: return AtlasLayout::ButtonCellUV(AtlasLayout::CellPlus);
    case PartId::BtnMinus: return AtlasLayout::ButtonCellUV(AtlasLayout::CellMinus);
    case PartId::BtnL: return AtlasLayout::ButtonCellUV(AtlasLayout::CellL);
    case PartId::BtnR: return AtlasLayout::ButtonCellUV(AtlasLayout::CellR);
    case PartId::BtnZL: return AtlasLayout::ButtonCellUV(AtlasLayout::CellZL);
    case PartId::BtnZR: return AtlasLayout::ButtonCellUV(AtlasLayout::CellZR);
    case PartId::BtnC: return AtlasLayout::ButtonCellUV(AtlasLayout::CellC);
    case PartId::BtnGL: return AtlasLayout::ButtonCellUV(AtlasLayout::CellGL);
    case PartId::BtnGR: return AtlasLayout::ButtonCellUV(AtlasLayout::CellGR);
    case PartId::BtnHome: return AtlasLayout::ButtonCellUV(AtlasLayout::CellHome);
    case PartId::BtnCapture: return AtlasLayout::ButtonCellUV(AtlasLayout::CellCapture);
    case PartId::DPad: return AtlasLayout::ButtonCellUV(AtlasLayout::CellDPad);
    default: break;
    }
    switch (reg) {
    case RegionId::Shell: return AtlasLayout::kShellFront;
    case RegionId::LeftGrip: return AtlasLayout::kLeftGrip;
    case RegionId::RightGrip: return AtlasLayout::kRightGrip;
    case RegionId::TopBezel: return AtlasLayout::kTopBezel;
    case RegionId::Rail:
    case RegionId::PortMetal:
    case RegionId::StickShaft: return AtlasLayout::kMetalBrushed;
    case RegionId::ButtonZ: return AtlasLayout::kButtonZ;
    case RegionId::ButtonDark: return AtlasLayout::kButtonDark;
    case RegionId::StickRingL: return AtlasLayout::kStickRingL;
    case RegionId::StickRingR: return AtlasLayout::kStickRingR;
    case RegionId::StickCap: return AtlasLayout::kStickCap;
    case RegionId::Trigger:
    case RegionId::PaddleRear: return AtlasLayout::kTrigger;
    case RegionId::InternalPcb: return AtlasLayout::kInternalPcb;
    case RegionId::InternalBattery:
    case RegionId::InternalMotorL:
    case RegionId::InternalMotorR: return AtlasLayout::kInternalBattery;
    case RegionId::ScreenGlass: return AtlasLayout::kScreenGlass;
    case RegionId::IrWindow: return AtlasLayout::kIrWindow;
    default: return AtlasLayout::kButtonDark;
    }
}

void MapPlanarUV(const Vec3& p, const Vec3& n, PartId part, RegionId reg,
                 const Vec3& center, float scale_x, float scale_y, float& u, float& v) {
    AtlasTileUV tile = RegionDefaultTile(reg, part);
    if (reg == RegionId::Shell && n.z < -0.25f) {
        tile = AtlasLayout::kShellRear;
    }
    const float nx = std::clamp((p.x - center.x) / std::max(1.0f, scale_x), -1.0f, 1.0f);
    const float ny = std::clamp((p.y - center.y) / std::max(1.0f, scale_y), -1.0f, 1.0f);
    u = tile.Uc() + nx * tile.HalfW() * 0.90f;
    v = tile.Vc() - ny * tile.HalfH() * 0.90f;
}

void AddSculptedBox(ControllerMesh& mesh, Vec3 center, Vec3 half_ext, float corner_r,
                    float dome_z, int seg_w, int seg_h, int seg_d,
                    PartId part, RegionId region, bool translucent = false,
                    bool is_front_only_bevel = false, float taper_bottom = 1.0f,
                    bool apply_legend_uv = false) {
    const float rx = std::min(corner_r, half_ext.x * 0.85f);
    const float rz = std::min(corner_r, half_ext.z * 0.88f);
    const int stacks = std::max(6, seg_h + seg_d);
    const int slices = std::max(12, seg_w * 2);
    const u32 base = static_cast<u32>(mesh.vertices.size());

    auto spow = [](float val, float e) {
        return (val >= 0.0f ? 1.0f : -1.0f) * std::pow(std::fabs(val), e);
    };

    const float exp_xy = std::clamp(0.16f + (rx / std::max(1.0f, half_ext.x)) * 0.45f, 0.20f, 0.72f);
    const float exp_z = std::clamp(0.22f + (rz / std::max(1.0f, half_ext.z)) * 0.42f, 0.24f, 0.76f);
    const AtlasTileUV tile = RegionDefaultTile(region, part);

    for (int i = 0; i <= stacks; ++i) {
        const float vv = static_cast<float>(i) / static_cast<float>(stacks);
        const float phi = (vv - 0.5f) * kPi;
        const float cp = std::cos(phi);
        const float sp = std::sin(phi);
        for (int j = 0; j <= slices; ++j) {
            const float uu = static_cast<float>(j) / static_cast<float>(slices);
            const float theta = uu * 2.0f * kPi;
            const float ct = std::cos(theta);
            const float st = std::sin(theta);

            const float px = spow(cp, exp_z) * spow(ct, exp_xy);
            const float py = spow(cp, exp_z) * spow(st, exp_xy);
            const float pz = spow(sp, exp_z);

            const float width_scale = 1.0f - (1.0f - taper_bottom) * Clamp01(-py * 0.5f + 0.5f);
            const float x = px * half_ext.x * width_scale;
            const float y = py * half_ext.y;
            float z = pz * half_ext.z;

            if (pz > 0.0f) {
                z += dome_z * (1.0f - std::min(1.0f, px * px + py * py)) * pz;
            } else if (!is_front_only_bevel) {
                z -= dome_z * 0.65f * (1.0f - std::min(1.0f, px * px + py * py)) * (-pz);
            }

            Vec3 n = {
                px / std::max(0.2f, half_ext.x),
                py / std::max(0.2f, half_ext.y),
                pz / std::max(0.2f, half_ext.z),
            };
            if (Length(n) < 1e-4f) {
                n = {0.0f, 0.0f, sp >= 0.0f ? 1.0f : -1.0f};
            }
            const Vec3 pos = center + Vec3{x, y, z};
            float u = tile.Uc();
            float v = tile.Vc();
            if (apply_legend_uv && pz > 0.15f) {
                u = tile.Uc() + px * tile.HalfW() * 0.85f;
                v = tile.Vc() - py * tile.HalfH() * 0.85f;
            } else if (apply_legend_uv && pz < -0.15f && (part == PartId::BtnGL || part == PartId::BtnGR || part == PartId::BtnZL || part == PartId::BtnZR)) {
                u = tile.Uc() - px * tile.HalfW() * 0.85f;
                v = tile.Vc() - py * tile.HalfH() * 0.85f;
            } else if (region == RegionId::Shell || region == RegionId::InternalPcb || region == RegionId::ScreenGlass) {
                MapPlanarUV(pos, n, part, region, center, half_ext.x, half_ext.y, u, v);
            }
            const float ao = (pz < 0.0f) ? 0.86f : 1.0f;
            AddVtx(mesh, pos, n, u, v, part, region, ao);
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

void AddSweptGrip(ControllerMesh& mesh, const std::vector<Vec3>& spine,
                  const std::vector<float>& rx, const std::vector<float>& rz,
                  int radial_segs, PartId part, RegionId region, bool translucent = false) {
    const int rings = static_cast<int>(spine.size());
    if (rings < 2) return;
    const u32 base = static_cast<u32>(mesh.vertices.size());
    const AtlasTileUV tile = RegionDefaultTile(region, part);

    for (int i = 0; i < rings; ++i) {
        Vec3 tang{};
        if (i == 0) tang = spine[1] - spine[0];
        else if (i == rings - 1) tang = spine[rings - 1] - spine[rings - 2];
        else tang = spine[i + 1] - spine[i - 1];
        tang = Normalize(tang);
        Vec3 right = Normalize(Cross(Vec3{0.0f, 0.0f, 1.0f}, tang));
        if (Length(right) < 0.01f) right = {1.0f, 0.0f, 0.0f};
        Vec3 fwd = Normalize(Cross(tang, right));
        const float ring_t = static_cast<float>(i) / static_cast<float>(rings - 1);

        for (int j = 0; j <= radial_segs; ++j) {
            const float a = (static_cast<float>(j) / static_cast<float>(radial_segs)) * 2.0f * kPi;
            const float ca = std::cos(a);
            const float sa = std::sin(a);
            const float back_bulge = (sa < 0.0f) ? 1.15f : 0.88f;
            const Vec3 offset = right * (ca * rx[i]) + fwd * (sa * rz[i] * back_bulge);
            const Vec3 n = Normalize(right * (ca / std::max(0.5f, rx[i])) +
                                     fwd * (sa / std::max(0.5f, rz[i] * back_bulge)));
            const float u = tile.u0 + (static_cast<float>(j) / static_cast<float>(radial_segs)) * (tile.u1 - tile.u0);
            const float v = tile.v0 + ring_t * (tile.v1 - tile.v0);
            const float ao = (i == 0) ? 0.65f : (sa < -0.3f ? 0.86f : 1.0f);
            AddVtx(mesh, spine[i] + offset, n, u, v, part, region, ao);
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

    const u32 tip_center = AddVtx(mesh, spine.back(), Normalize(spine.back() - spine[rings - 2]),
                                  tile.Uc(), tile.v1, part, region, 0.88f);
    const u32 last_ring = base + static_cast<u32>((rings - 1) * stride);
    for (int j = 0; j < radial_segs; ++j) {
        EmitTri(mesh, last_ring + j, last_ring + j + 1, tip_center, part, region, translucent);
    }
}

void AddCylinderZ(ControllerMesh& mesh, Vec3 center, float radius_base, float radius_top,
                  float height, int segs, float top_dome,
                  PartId part, RegionId region, bool translucent = false,
                  bool map_top_tile = false) {
    const float z0 = center.z;
    const float z1 = center.z + height;
    const u32 base = static_cast<u32>(mesh.vertices.size());
    const AtlasTileUV tile = RegionDefaultTile(region, part);

    // Side wall (samples solid edge of tile so legends never smear onto sides)
    const float side_u = tile.u0 + 0.004f;
    const float side_v = tile.v0 + 0.004f;
    for (int j = 0; j <= segs; ++j) {
        const float a = (static_cast<float>(j) / static_cast<float>(segs)) * 2.0f * kPi;
        const float ca = std::cos(a);
        const float sa = std::sin(a);
        AddVtx(mesh, {center.x + ca * radius_base, center.y + sa * radius_base, z0},
               {ca, sa, 0.12f}, side_u, side_v, part, region, 0.72f);
        AddVtx(mesh, {center.x + ca * radius_top, center.y + sa * radius_top, z1},
               {ca, sa, 0.25f}, side_u, side_v, part, region, 0.96f);
    }
    for (int j = 0; j < segs; ++j) {
        const u32 a = base + static_cast<u32>(j * 2);
        const u32 b = a + 1;
        const u32 c = a + 2;
        const u32 d = a + 3;
        EmitTri(mesh, a, c, b, part, region, translucent);
        EmitTri(mesh, b, c, d, part, region, translucent);
    }

    // Top ring + dome/dish center mapped cleanly to tile
    const u32 cap_center = AddVtx(mesh, {center.x, center.y, z1 + top_dome}, {0, 0, 1},
                                  tile.Uc(), tile.Vc(), part, region, 1.0f);
    const u32 cap_base = static_cast<u32>(mesh.vertices.size());
    for (int j = 0; j <= segs; ++j) {
        const float a = (static_cast<float>(j) / static_cast<float>(segs)) * 2.0f * kPi;
        const float ca = std::cos(a);
        const float sa = std::sin(a);
        const float nr = -top_dome / std::max(0.5f, radius_top);
        const float tu = map_top_tile ? (tile.Uc() + ca * tile.HalfW() * 0.88f) : side_u;
        const float tv = map_top_tile ? (tile.Vc() - sa * tile.HalfH() * 0.88f) : side_v;
        AddVtx(mesh, {center.x + ca * radius_top, center.y + sa * radius_top, z1},
               {ca * nr, sa * nr, 1.0f}, tu, tv, part, region, 0.98f);
    }
    for (int j = 0; j < segs; ++j) {
        EmitTri(mesh, cap_center, cap_base + j, cap_base + j + 1, part, region, translucent);
    }

    const u32 bot_center = AddVtx(mesh, {center.x, center.y, z0}, {0, 0, -1},
                                  side_u, side_v, part, region, 0.65f);
    const u32 bot_base = static_cast<u32>(mesh.vertices.size());
    for (int j = 0; j <= segs; ++j) {
        const float a = (static_cast<float>(j) / static_cast<float>(segs)) * 2.0f * kPi;
        AddVtx(mesh, {center.x + std::cos(a) * radius_base, center.y + std::sin(a) * radius_base, z0},
               {0, 0, -1}, side_u, side_v, part, region, 0.65f);
    }
    for (int j = 0; j < segs; ++j) {
        EmitTri(mesh, bot_center, bot_base + j + 1, bot_base + j, part, region, translucent);
    }
}

void AddSphere(ControllerMesh& mesh, Vec3 center, Vec3 rad, int stacks, int slices,
               PartId part, RegionId region, bool translucent = false) {
    const u32 base = static_cast<u32>(mesh.vertices.size());
    const AtlasTileUV tile = RegionDefaultTile(region, part);
    for (int i = 0; i <= stacks; ++i) {
        const float phi = (static_cast<float>(i) / static_cast<float>(stacks) - 0.5f) * kPi;
        const float cp = std::cos(phi);
        const float sp = std::sin(phi);
        for (int j = 0; j <= slices; ++j) {
            const float th = (static_cast<float>(j) / static_cast<float>(slices)) * 2.0f * kPi;
            const Vec3 n{cp * std::cos(th), cp * std::sin(th), sp};
            const Vec3 pos = center + Vec3{n.x * rad.x, n.y * rad.y, n.z * rad.z};
            float u = tile.Uc();
            float v = tile.Vc();
            if (region == RegionId::Shell) {
                MapPlanarUV(pos, n, part, region, center, rad.x, rad.y, u, v);
            }
            AddVtx(mesh, pos, n, u, v, part, region, 0.96f);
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
               int major_s, int minor_s, PartId part, RegionId region, bool oct_gate = false,
               float ao = 0.92f) {
    const u32 base = static_cast<u32>(mesh.vertices.size());
    const AtlasTileUV tile = RegionDefaultTile(region, part);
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
            AddVtx(mesh, p, n, tile.Uc(), tile.Vc(), part, region, ao);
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
    // Deep recessed outer bezel & colored anti-friction ring
    AddTorusZ(mesh, {pivot.x, pivot.y, pivot.z + 0.6f}, socket_r + 1.6f, 1.4f,
              24, 6, PartId::Body, RegionId::ButtonDark, oct_gate, 0.58f);
    AddTorusZ(mesh, {pivot.x, pivot.y, pivot.z + 1.8f}, socket_r, oct_gate ? 2.4f : 2.1f,
              oct_gate ? 16 : 28, 10, PartId::Body, ring_region, oct_gate, 0.96f);

    mesh.pivots[static_cast<size_t>(part)] = pivot;
    mesh.normals[static_cast<size_t>(part)] = {0, 0, 1};
    AddSphere(mesh, {pivot.x, pivot.y, pivot.z + 1.0f}, {9.0f, 9.0f, 7.8f},
              8, 18, part, RegionId::ButtonDark);
    AddCylinderZ(mesh, {pivot.x, pivot.y, pivot.z + 4.5f}, 4.3f, 4.0f, shaft_len, 16, 0.0f,
                 part, RegionId::StickShaft);
    AddCylinderZ(mesh, {pivot.x, pivot.y, pivot.z + 4.5f + shaft_len}, cap_r * 0.85f, cap_r,
                 4.8f, 26, -2.2f, part, cap_region, false, cap_region == RegionId::StickCap);
    AddTorusZ(mesh, {pivot.x, pivot.y, pivot.z + 4.5f + shaft_len + 4.4f}, cap_r * 0.91f, 1.45f,
              26, 7, part, cap_region, false, 0.95f);
}

inline void SetPartPivot(ControllerMesh& mesh, PartId id, const Vec3& pivot, const Vec3& n) {
    mesh.pivots[static_cast<size_t>(id)] = pivot;
    mesh.normals[static_cast<size_t>(id)] = n;
}

void AddDPadCross(ControllerMesh& mesh, Vec3 center, float arm_len, float arm_w, float height) {
    SetPartPivot(mesh, PartId::DPad, center, {0, 0, 1});
    AddSculptedBox(mesh, {center.x, center.y, center.z + height * 0.5f},
                   {arm_len, arm_w, height * 0.5f}, 1.4f, 0.6f, 8, 5, 3,
                   PartId::DPad, RegionId::DPad);
    AddSculptedBox(mesh, {center.x, center.y, center.z + height * 0.5f},
                   {arm_w, arm_len, height * 0.5f}, 1.4f, 0.6f, 5, 8, 3,
                   PartId::DPad, RegionId::DPad);
    AddCylinderZ(mesh, {center.x, center.y, center.z + height * 0.85f},
                 arm_w * 0.66f, arm_w * 0.56f, 1.4f, 16, -0.75f, PartId::DPad, RegionId::DPad,
                 false, true);
}

void AddInternalHardware(ControllerMesh& mesh, float z_mid, float scale_x, float scale_y) {
    AddSculptedBox(mesh, {0, 6.0f * scale_y, z_mid - 1.5f},
                   {58.0f * scale_x, 30.0f * scale_y, 1.6f}, 4.0f, 0.0f, 6, 4, 2,
                   PartId::Internal, RegionId::InternalPcb);
    AddSculptedBox(mesh, {0, -2.0f * scale_y, z_mid + 3.5f},
                   {26.0f * scale_x, 18.0f * scale_y, 3.8f}, 3.0f, 0.0f, 4, 4, 2,
                   PartId::Internal, RegionId::InternalBattery);
    AddCylinderZ(mesh, {-58.0f * scale_x, -26.0f * scale_y, z_mid - 3.5f},
                 8.0f, 8.0f, 11.0f, 16, 0.4f, PartId::MotorL, RegionId::InternalMotorL);
    AddCylinderZ(mesh, {58.0f * scale_x, -26.0f * scale_y, z_mid - 3.5f},
                 8.0f, 8.0f, 11.0f, 16, 0.4f, PartId::MotorR, RegionId::InternalMotorR);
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

    // Seamless lofted central polycarbonate shell (organic curved shoulder wings + tapered lower chin)
    AddSculptedBox(mesh, {0, 8.0f, 0.0f}, {69.0f, 38.5f, 21.5f}, 25.0f, 6.4f,
                   18, 12, 8, PartId::Body, RegionId::Shell, true, false, 0.86f);
    // Subtle parting seam & grip collar bezels where handles meet central faceplate
    AddTorusZ(mesh, {-51.0f, 12.0f, 3.0f}, 18.5f, 1.2f, 18, 5, PartId::Body, RegionId::ButtonDark, false, 0.48f);
    AddTorusZ(mesh, {51.0f, 12.0f, 3.0f}, 18.5f, 1.2f, 18, 5, PartId::Body, RegionId::ButtonDark, false, 0.48f);

    // Top bezel collar + recessed metallic USB-C port + Switch 2 audio jack
    AddSculptedBox(mesh, {0, 41.2f, -1.0f}, {56.0f, 11.2f, 18.2f}, 10.5f, 1.6f,
                   12, 4, 4, PartId::Body, RegionId::TopBezel, false, false, 1.0f);
    AddSculptedBox(mesh, {0, 52.0f, -1.0f}, {6.4f, 1.5f, 3.1f}, 1.0f, 0.0f,
                   4, 2, 2, PartId::Body, RegionId::PortMetal);
    if (is_switch2) {
        AddCylinderZ(mesh, {0, -29.0f, -3.0f}, 2.4f, 2.4f, 4.0f, 12, 0.0f,
                     PartId::Body, RegionId::PortMetal);
    }

    AddInternalHardware(mesh, -1.0f, 1.0f, 1.0f);

    // High-density swept ergonomic palm grips flowing smoothly from shoulder wings
    const std::vector<Vec3> left_spine = {
        {-44.0f, 28.0f, 6.5f},
        {-56.0f, 14.0f, 4.0f},
        {-62.0f, -4.0f, -1.5f},
        {-67.0f, -24.0f, -9.0f},
        {-70.5f, -44.0f, -16.5f},
        {-72.0f, -58.0f, -22.0f},
        {-68.0f, -67.0f, -24.5f},
    };
    const std::vector<float> grip_rx = {22.5f, 21.2f, 19.6f, 17.6f, 15.2f, 12.6f, 8.8f};
    const std::vector<float> grip_rz = {19.8f, 19.2f, 18.2f, 16.8f, 14.5f, 12.0f, 8.5f};
    AddSweptGrip(mesh, left_spine, grip_rx, grip_rz, 24, PartId::Body, RegionId::LeftGrip, false);

    std::vector<Vec3> right_spine;
    right_spine.reserve(left_spine.size());
    for (const auto& p : left_spine) right_spine.push_back({-p.x, p.y, p.z});
    AddSweptGrip(mesh, right_spine, grip_rx, grip_rz, 24, PartId::Body, RegionId::RightGrip, false);

    // Contoured L / R bumpers & hinged ZL / ZR triggers with legends
    SetPartPivot(mesh, PartId::BtnL, {-47.0f, 47.0f, 1.0f}, {-0.18f, 0.96f, 0.2f});
    AddSculptedBox(mesh, {-47.0f, 47.5f, 1.0f}, {19.5f, 5.2f, 9.5f}, 4.2f, 1.0f,
                   8, 4, 4, PartId::BtnL, RegionId::Trigger, false, false, 1.0f, true);
    SetPartPivot(mesh, PartId::BtnR, {47.0f, 47.0f, 1.0f}, {0.18f, 0.96f, 0.2f});
    AddSculptedBox(mesh, {47.0f, 47.5f, 1.0f}, {19.5f, 5.2f, 9.5f}, 4.2f, 1.0f,
                   8, 4, 4, PartId::BtnR, RegionId::Trigger, false, false, 1.0f, true);
    SetPartPivot(mesh, PartId::BtnZL, {-47.0f, 48.0f, -8.5f}, {0, 0.7f, -0.7f});
    AddSculptedBox(mesh, {-47.0f, 44.5f, -15.5f}, {16.5f, 9.0f, 8.2f}, 4.8f, 1.5f,
                   8, 5, 4, PartId::BtnZL, RegionId::Trigger, false, false, 1.0f, true);
    SetPartPivot(mesh, PartId::BtnZR, {47.0f, 48.0f, -8.5f}, {0, 0.7f, -0.7f});
    AddSculptedBox(mesh, {47.0f, 44.5f, -15.5f}, {16.5f, 9.0f, 8.2f}, 4.8f, 1.5f,
                   8, 5, 4, PartId::BtnZR, RegionId::Trigger, false, false, 1.0f, true);

    // Thumbsticks with recessed wells & colored rings
    AddStickAssembly(mesh, {-44.0f, 18.0f, 20.5f}, 14.5f, 12.2f, 9.5f,
                     PartId::StickL, RegionId::StickRingL, RegionId::StickCap);
    AddStickAssembly(mesh, {24.0f, -4.0f, 20.5f}, 14.5f, 12.2f, 9.5f,
                     PartId::StickR, RegionId::StickRingR, RegionId::StickCap);
    AddDPadCross(mesh, {-24.0f, -4.0f, 21.5f}, 14.5f, 4.9f, 5.2f);

    // Sculpted domed glossy acrylic ABXY caps seated in recessed circular bezels
    struct FaceBtn { PartId id; RegionId reg; Vec3 pos; };
    const std::array<FaceBtn, 4> abxy = {{
        {PartId::BtnX, RegionId::ButtonX, {44.0f, 28.0f, 21.5f}},
        {PartId::BtnY, RegionId::ButtonY, {32.5f, 16.5f, 21.5f}},
        {PartId::BtnA, RegionId::ButtonA, {55.5f, 16.5f, 21.5f}},
        {PartId::BtnB, RegionId::ButtonB, {44.0f, 5.0f, 21.5f}},
    }};
    for (const auto& b : abxy) {
        AddTorusZ(mesh, {b.pos.x, b.pos.y, b.pos.z + 0.5f}, 6.1f, 0.85f, 20, 5,
                  PartId::Body, RegionId::ButtonDark, false, 0.52f);
        SetPartPivot(mesh, b.id, b.pos, {0, 0, 1});
        AddCylinderZ(mesh, b.pos, 5.6f, 5.3f, 4.8f, 22, 1.4f, b.id, b.reg, false, true);
    }

    // Center system buttons with crisp molded legends
    SetPartPivot(mesh, PartId::BtnMinus, {-18.0f, 28.0f, 25.0f}, {0, 0, 1});
    AddCylinderZ(mesh, {-18.0f, 28.0f, 25.0f}, 3.6f, 3.3f, 3.2f, 14, 0.5f,
                 PartId::BtnMinus, RegionId::ButtonDark, false, true);
    SetPartPivot(mesh, PartId::BtnPlus, {18.0f, 28.0f, 25.0f}, {0, 0, 1});
    AddCylinderZ(mesh, {18.0f, 28.0f, 25.0f}, 3.6f, 3.3f, 3.2f, 14, 0.5f,
                 PartId::BtnPlus, RegionId::ButtonDark, false, true);
    SetPartPivot(mesh, PartId::BtnCapture, {-13.0f, 14.0f, 25.4f}, {0, 0, 1});
    AddSculptedBox(mesh, {-13.0f, 14.0f, 26.2f}, {3.7f, 3.7f, 1.8f}, 0.9f, 0.3f,
                   4, 4, 2, PartId::BtnCapture, RegionId::ButtonDark, false, false, 1.0f, true);
    AddTorusZ(mesh, {13.0f, 14.0f, 25.8f}, 4.8f, 1.15f, 20, 6, PartId::Body, RegionId::LedHome);
    SetPartPivot(mesh, PartId::BtnHome, {13.0f, 14.0f, 25.2f}, {0, 0, 1});
    AddCylinderZ(mesh, {13.0f, 14.0f, 25.2f}, 4.0f, 3.8f, 3.4f, 18, 0.6f,
                 PartId::BtnHome, RegionId::ButtonDark, false, true);

    if (is_switch2) {
        SetPartPivot(mesh, PartId::BtnC, {0.0f, 6.0f, 25.5f}, {0, 0, 1});
        AddSculptedBox(mesh, {0.0f, 6.0f, 26.4f}, {3.8f, 3.8f, 1.8f}, 1.0f, 0.35f,
                       4, 4, 2, PartId::BtnC, RegionId::ButtonDark, false, false, 1.0f, true);
        SetPartPivot(mesh, PartId::BtnGL, {-54.0f, -18.0f, -20.5f}, {0.25f, 0.0f, -0.96f});
        AddSculptedBox(mesh, {-54.0f, -18.0f, -21.0f}, {6.0f, 13.0f, 3.0f}, 2.0f, 0.8f,
                       5, 6, 2, PartId::BtnGL, RegionId::PaddleRear, false, false, 1.0f, true);
        SetPartPivot(mesh, PartId::BtnGR, {54.0f, -18.0f, -20.5f}, {-0.25f, 0.0f, -0.96f});
        AddSculptedBox(mesh, {54.0f, -18.0f, -21.0f}, {6.0f, 13.0f, 3.0f}, 2.0f, 0.8f,
                       5, 6, 2, PartId::BtnGR, RegionId::PaddleRear, false, false, 1.0f, true);
    }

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
                   12, 14, 6, PartId::Body, body_reg);
    AddSculptedBox(mesh, {x_off + sx * 2.0f, 18.0f, -half_d * 0.72f},
                   {half_w * 0.82f, half_h * 0.42f, 5.5f}, 10.0f, 1.5f,
                   6, 6, 3, PartId::Body, body_reg);

    if (show_rail) {
        const float rail_x = x_off - sx * (half_w + 1.8f);
        AddSculptedBox(mesh, {rail_x, 0.0f, -1.0f}, {2.6f, half_h * 0.86f, 6.2f}, 1.5f, 0.0f,
                       3, 8, 2, PartId::Body, RegionId::Rail);
        mesh.pivots[static_cast<size_t>(PartId::BtnSL)] = {rail_x - sx * 2.2f, 18.0f, -1.0f};
        mesh.normals[static_cast<size_t>(PartId::BtnSL)] = {-sx, 0, 0};
        AddSculptedBox(mesh, {rail_x - sx * 2.2f, 18.0f, -1.0f}, {1.6f, 7.5f, 3.5f}, 0.8f, 0.2f,
                       2, 3, 2, PartId::BtnSL, RegionId::ButtonDark);
        mesh.pivots[static_cast<size_t>(PartId::BtnSR)] = {rail_x - sx * 2.2f, -18.0f, -1.0f};
        mesh.normals[static_cast<size_t>(PartId::BtnSR)] = {-sx, 0, 0};
        AddSculptedBox(mesh, {rail_x - sx * 2.2f, -18.0f, -1.0f}, {1.6f, 7.5f, 3.5f}, 0.8f, 0.2f,
                       2, 3, 2, PartId::BtnSR, RegionId::ButtonDark);
        if (is_switch2 && is_right) {
            AddSculptedBox(mesh, {rail_x - sx * 2.5f, 0.0f, -1.0f}, {0.9f, 5.0f, 3.0f}, 0.4f, 0.0f,
                           2, 2, 1, PartId::Body, RegionId::IrWindow);
        }
    }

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
        AddStickAssembly(mesh, {x_off, 24.0f, half_d}, 11.8f, 9.8f, 7.6f,
                         PartId::StickL, RegionId::StickRingL, RegionId::StickCap);
        mesh.pivots[static_cast<size_t>(PartId::DPad)] = {x_off, -10.0f, half_d + 0.8f};
        mesh.normals[static_cast<size_t>(PartId::DPad)] = {0, 0, 1};
        AddCylinderZ(mesh, {x_off, 1.5f, half_d}, 4.3f, 4.0f, 3.8f, 16, 0.6f, PartId::DPad, RegionId::ButtonDark);
        AddCylinderZ(mesh, {x_off, -21.5f, half_d}, 4.3f, 4.0f, 3.8f, 16, 0.6f, PartId::DPad, RegionId::ButtonDark);
        AddCylinderZ(mesh, {x_off - 11.2f, -10.0f, half_d}, 4.3f, 4.0f, 3.8f, 16, 0.6f, PartId::DPad, RegionId::ButtonDark);
        AddCylinderZ(mesh, {x_off + 11.2f, -10.0f, half_d}, 4.3f, 4.0f, 3.8f, 16, 0.6f, PartId::DPad, RegionId::ButtonDark);

        mesh.pivots[static_cast<size_t>(PartId::BtnMinus)] = {x_off + 10.5f, 41.0f, half_d + 0.5f};
        mesh.normals[static_cast<size_t>(PartId::BtnMinus)] = {0, 0, 1};
        AddSculptedBox(mesh, {x_off + 10.5f, 41.0f, half_d + 1.8f}, {3.6f, 1.2f, 1.6f}, 0.4f, 0.0f,
                       2, 2, 2, PartId::BtnMinus, RegionId::ButtonDark, false, false, 1.0f, true);

        mesh.pivots[static_cast<size_t>(PartId::BtnCapture)] = {x_off + 8.5f, -33.0f, half_d + 0.5f};
        mesh.normals[static_cast<size_t>(PartId::BtnCapture)] = {0, 0, 1};
        AddSculptedBox(mesh, {x_off + 8.5f, -33.0f, half_d + 1.8f}, {3.2f, 3.2f, 1.6f}, 0.8f, 0.2f,
                       2, 2, 2, PartId::BtnCapture, RegionId::ButtonDark, false, false, 1.0f, true);
    } else {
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
            AddCylinderZ(mesh, b.pos, 4.4f, 4.1f, 3.9f, 18, 0.9f, b.id, b.reg, false, true);
        }

        AddStickAssembly(mesh, {x_off, -12.0f, half_d}, 11.8f, 9.8f, 7.6f,
                         PartId::StickR, RegionId::StickRingR, RegionId::StickCap);

        mesh.pivots[static_cast<size_t>(PartId::BtnPlus)] = {x_off - 10.5f, 41.0f, half_d + 0.5f};
        mesh.normals[static_cast<size_t>(PartId::BtnPlus)] = {0, 0, 1};
        AddCylinderZ(mesh, {x_off - 10.5f, 41.0f, half_d}, 3.0f, 2.8f, 2.6f, 12, 0.4f,
                     PartId::BtnPlus, RegionId::ButtonDark, false, true);

        AddTorusZ(mesh, {x_off - 8.5f, -33.0f, half_d + 0.8f}, 4.0f, 0.9f, 16, 5,
                  PartId::Body, RegionId::LedHome);
        mesh.pivots[static_cast<size_t>(PartId::BtnHome)] = {x_off - 8.5f, -33.0f, half_d};
        mesh.normals[static_cast<size_t>(PartId::BtnHome)] = {0, 0, 1};
        AddCylinderZ(mesh, {x_off - 8.5f, -33.0f, half_d}, 3.3f, 3.1f, 2.9f, 14, 0.5f,
                     PartId::BtnHome, RegionId::ButtonDark, false, true);

        if (with_c_btn) {
            mesh.pivots[static_cast<size_t>(PartId::BtnC)] = {x_off - 8.5f, -43.5f, half_d};
            mesh.normals[static_cast<size_t>(PartId::BtnC)] = {0, 0, 1};
            AddSculptedBox(mesh, {x_off - 8.5f, -43.5f, half_d + 1.6f}, {3.0f, 3.0f, 1.5f}, 0.7f, 0.25f,
                           2, 2, 2, PartId::BtnC, RegionId::ButtonDark, false, false, 1.0f, true);
        }

        AddSculptedBox(mesh, {x_off, -half_h - 0.8f, -1.0f}, {9.0f, 1.2f, 5.2f}, 0.8f, 0.0f,
                       3, 2, 2, PartId::Body, RegionId::IrWindow);
    }
}

void BuildDualJoyConMesh(ControllerMesh& mesh, bool is_switch2) {
    mesh.style = is_switch2 ? Core::HID::NpadStyleIndex::JoyconDual2 : Core::HID::NpadStyleIndex::JoyconDual;
    mesh.camera_base_dist = 325.0f;
    mesh.base_radius = 122.0f;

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

    AddSculptedBox(mesh, {0, 0, -2.0f}, {tablet_w, tablet_h, tablet_d}, 6.0f, 0.8f,
                   12, 8, 4, PartId::Body, RegionId::Shell);
    AddSculptedBox(mesh, {0, 0, tablet_d - 1.2f}, {tablet_w - 6.0f, tablet_h - 6.0f, 1.2f}, 2.0f, 0.0f,
                   8, 6, 1, PartId::Body, RegionId::ScreenGlass);
    AddSculptedBox(mesh, {22.0f, tablet_h + 0.5f, -2.0f}, {18.0f, 1.4f, 3.8f}, 0.8f, 0.0f,
                   4, 2, 1, PartId::Body, RegionId::PortMetal);
    AddSculptedBox(mesh, {-tablet_w * 0.55f, tablet_h + 0.9f, -2.0f}, {10.0f, 1.4f, 2.5f}, 0.5f, 0.0f,
                   3, 1, 1, PartId::Body, RegionId::ButtonDark);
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

    AddSculptedBox(mesh, {0, 10.0f, 0.0f}, {70.0f, 35.0f, 20.5f}, 28.0f, 7.5f,
                   16, 10, 6, PartId::Body, RegionId::Shell, false, false, 0.92f);
    AddSphere(mesh, {-42.0f, 12.0f, 8.0f}, {28.0f, 27.0f, 18.0f}, 12, 18, PartId::Body, RegionId::Shell);
    AddSphere(mesh, {42.0f, 12.0f, 8.0f}, {28.0f, 27.0f, 18.0f}, 12, 18, PartId::Body, RegionId::Shell);

    const std::vector<Vec3> left_spine = {
        {-48.0f, 12.0f, 4.0f},
        {-58.0f, -8.0f, -2.0f},
        {-63.0f, -32.0f, -9.0f},
        {-64.0f, -56.0f, -16.0f},
        {-61.0f, -73.0f, -20.0f},
    };
    const std::vector<float> grx = {20.0f, 17.5f, 15.0f, 12.8f, 9.5f};
    const std::vector<float> grz = {18.0f, 16.5f, 14.5f, 12.2f, 9.2f};
    AddSweptGrip(mesh, left_spine, grx, grz, 20, PartId::Body, RegionId::LeftGrip);
    std::vector<Vec3> right_spine;
    for (const auto& p : left_spine) right_spine.push_back({-p.x, p.y, p.z});
    AddSweptGrip(mesh, right_spine, grx, grz, 20, PartId::Body, RegionId::RightGrip);

    SetPartPivot(mesh, PartId::BtnZL, {-48.0f, 41.0f, -6.0f}, {0, 0.72f, -0.69f});
    AddSculptedBox(mesh, {-48.0f, 38.0f, -14.0f}, {16.5f, 10.5f, 9.5f}, 5.5f, 1.8f,
                   6, 4, 3, PartId::BtnZL, RegionId::Trigger, false, false, 1.0f, true);
    SetPartPivot(mesh, PartId::BtnZR, {48.0f, 41.0f, -6.0f}, {0, 0.72f, -0.69f});
    AddSculptedBox(mesh, {48.0f, 38.0f, -14.0f}, {16.5f, 10.5f, 9.5f}, 5.5f, 1.8f,
                   6, 4, 3, PartId::BtnZR, RegionId::Trigger, false, false, 1.0f, true);
    SetPartPivot(mesh, PartId::BtnR, {47.0f, 44.0f, 5.0f}, {0.15f, 0.96f, 0.2f});
    AddSculptedBox(mesh, {47.0f, 45.0f, 5.0f}, {15.5f, 4.8f, 6.8f}, 3.5f, 0.8f,
                   5, 2, 2, PartId::BtnR, RegionId::ButtonZ, false, false, 1.0f, true);
    if (is_switch2) {
        SetPartPivot(mesh, PartId::BtnL, {-47.0f, 44.0f, 5.0f}, {-0.15f, 0.96f, 0.2f});
        AddSculptedBox(mesh, {-47.0f, 45.0f, 5.0f}, {15.5f, 4.8f, 6.8f}, 3.5f, 0.8f,
                       5, 2, 2, PartId::BtnL, RegionId::ButtonZ, false, false, 1.0f, true);
    }

    AddStickAssembly(mesh, {-43.0f, 14.0f, 22.0f}, 14.2f, 11.8f, 9.0f,
                     PartId::StickL, RegionId::StickRingL, RegionId::StickCap, true);
    AddStickAssembly(mesh, {24.0f, -11.0f, 20.0f}, 10.6f, 8.2f, 8.2f,
                     PartId::StickR, RegionId::StickRingR, RegionId::ButtonY, true);
    AddDPadCross(mesh, {-24.0f, -11.0f, 19.5f}, 10.5f, 3.8f, 4.4f);

    SetPartPivot(mesh, PartId::BtnA, {43.0f, 14.0f, 23.0f}, {0, 0, 1});
    AddCylinderZ(mesh, {43.0f, 14.0f, 23.0f}, 8.8f, 8.3f, 5.2f, 22, 1.8f,
                 PartId::BtnA, RegionId::ButtonA, false, true);
    SetPartPivot(mesh, PartId::BtnB, {29.0f, 4.5f, 23.0f}, {0, 0, 1});
    AddCylinderZ(mesh, {29.0f, 4.5f, 23.0f}, 4.8f, 4.4f, 4.6f, 18, 1.0f,
                 PartId::BtnB, RegionId::ButtonB, false, true);
    SetPartPivot(mesh, PartId::BtnX, {58.0f, 16.0f, 22.5f}, {0, 0, 1});
    AddSculptedBox(mesh, {58.0f, 16.0f, 24.5f}, {4.2f, 9.2f, 3.2f}, 3.6f, 0.9f,
                   5, 6, 3, PartId::BtnX, RegionId::ButtonX, false, false, 1.0f, true);
    SetPartPivot(mesh, PartId::BtnY, {41.0f, 29.0f, 22.5f}, {0, 0, 1});
    AddSculptedBox(mesh, {41.0f, 29.0f, 24.5f}, {9.2f, 4.2f, 3.2f}, 3.6f, 0.9f,
                   6, 5, 3, PartId::BtnY, RegionId::ButtonY, false, false, 1.0f, true);
    SetPartPivot(mesh, PartId::BtnPlus, {0.0f, 14.0f, 21.0f}, {0, 0, 1});
    AddCylinderZ(mesh, {0.0f, 14.0f, 21.0f}, 4.2f, 3.9f, 3.5f, 16, 0.6f,
                 PartId::BtnPlus, RegionId::ButtonDark, false, true);
}

inline Vec3 ApplyPartTransform(const PartTransform& tf, const Vec3& p) {
    if (tf.identity) return p;
    return tf.rot.Mul(p - tf.pivot) + tf.pivot + tf.translate;
}

inline Vec3 ApplyPartNormal(const PartTransform& tf, const Vec3& n) {
    if (tf.identity) return n;
    return Normalize(tf.rot.Mul(n));
}

inline Vec3 SampleRGBA(const QImage& img, float u, float v) {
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
    auto rd = [](const u8* row, int x) -> Vec3 {
        return {row[x * 4 + 0] / 255.0f, row[x * 4 + 1] / 255.0f, row[x * 4 + 2] / 255.0f};
    };
    const Vec3 c00 = rd(r0, x0);
    const Vec3 c10 = rd(r0, x1);
    const Vec3 c01 = rd(r1, x0);
    const Vec3 c11 = rd(r1, x1);
    return Lerp(Lerp(c00, c10, tx), Lerp(c01, c11, tx), ty);
}

inline Vec3 ACESFilmic(const Vec3& x) {
    auto f = [](float v) {
        const float a = 2.51f;
        const float b = 0.03f;
        const float c = 2.43f;
        const float d = 0.59f;
        const float e = 0.14f;
        return Clamp01((v * (a * v + b)) / (v * (c * v + d) + e));
    };
    return {f(x.x), f(x.y), f(x.z)};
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
                const float ang = pressed * 0.38f;
                out_tf[i].rot = Mat3::RotX(ang);
                out_tf[i].translate = {0, -pressed * 1.2f, -pressed * 1.8f};
                out_tf[i].identity = false;
            }
        } else if (pid == PartId::DPad) {
            const float tilt_y = (anim.d_right - anim.d_left) * 0.24f;
            const float tilt_x = (anim.d_down - anim.d_up) * 0.24f;
            const float any_d = Clamp01(anim.d_up + anim.d_down + anim.d_left + anim.d_right);
            if (std::fabs(tilt_x) > 0.005f || std::fabs(tilt_y) > 0.005f || any_d > 0.005f) {
                out_tf[i].rot = Mat3::RotY(tilt_y) * Mat3::RotX(tilt_x);
                out_tf[i].translate = {0, 0, -any_d * 1.4f};
                out_tf[i].identity = false;
            }
        } else if (pid == PartId::StickL || pid == PartId::StickR) {
            const float sx = (pid == PartId::StickL) ? anim.l_stick_x : anim.r_stick_x;
            const float sy = (pid == PartId::StickL) ? anim.l_stick_y : anim.r_stick_y;
            if (std::fabs(sx) > 0.005f || std::fabs(sy) > 0.005f || pressed > 0.005f) {
                out_tf[i].rot = Mat3::RotY(sx * 0.48f) * Mat3::RotX(-sy * 0.48f);
                out_tf[i].translate = {0, 0, -pressed * 2.8f};
                out_tf[i].identity = false;
            }
        } else if (pressed > 0.005f) {
            out_tf[i].translate = Normalize(mesh.normals[i]) * (-pressed * 3.1f);
            out_tf[i].identity = false;
        }
    }
}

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
        p.left_grip = Rgb(30, 224, 102);
        p.right_grip = Rgb(248, 60, 146);
        p.accent_primary = Rgb(30, 224, 102);
        p.accent_secondary = Rgb(248, 60, 146);
        p.home_led = Rgb(30, 224, 102);
        p.decal_style = 4;
        break;
    case ControllerEdition::Xenoblade2:
        p.shell = Rgb(30, 26, 34);
        p.left_grip = Rgb(192, 24, 68);
        p.right_grip = Rgb(192, 24, 68);
        p.accent_primary = Rgb(24, 232, 168);
        p.accent_secondary = Rgb(232, 196, 86);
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
        p.left_grip = Rgb(44, 96, 232);
        p.right_grip = Rgb(228, 236, 32);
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
        p.top_bezel = Rgb(28, 30, 38);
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
        p.shell = Rgb(32, 34, 38);
        p.left_grip = Rgb(30, 32, 36);
        p.right_grip = Rgb(30, 32, 36);
        p.top_bezel = Rgb(168, 172, 180);
        p.stick_ring_l = Rgb(56, 186, 236);
        p.stick_ring_r = Rgb(238, 92, 86);
        p.accent_primary = Rgb(56, 186, 236);
        p.accent_secondary = Rgb(238, 92, 86);
        p.home_led = Rgb(56, 186, 236);
        p.shell_roughness = 0.34f;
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

    if (style == Core::HID::NpadStyleIndex::GameCube ||
        style == Core::HID::NpadStyleIndex::GameCube2) {
        p.btn_a = Rgb(30, 184, 134);
        p.btn_b = Rgb(222, 48, 52);
        p.btn_x = Rgb(176, 182, 192);
        p.btn_y = Rgb(242, 208, 38);
        p.btn_z = Rgb(106, 82, 186);
        p.trigger = Rgb(168, 174, 182);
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

    // Soft studio ground contact shadow under floating controller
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
                const float a = (1.0f - d2) * (1.0f - d2) * 0.36f;
                const u8 alpha = static_cast<u8>(a * 255.0f);
                pixels[y * stride_u32 + x] = (static_cast<u32>(alpha) << 24);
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

    struct XformedVtx {
        Vec3 cam_pos{};
        Vec3 cam_n{};
        Vec3 cam_t{};
        float u = 0.0f;
        float v = 0.0f;
        float ao = 1.0f;
        float sx = 0.0f;
        float sy = 0.0f;
        float depth = 0.0f;
    };
    const size_t vcount = mesh.vertices.size();
    std::vector<XformedVtx> xv(vcount);
    for (size_t i = 0; i < vcount; ++i) {
        const auto& vtx = mesh.vertices[i];
        const auto& tf = part_tf[static_cast<size_t>(vtx.part)];
        const Vec3 mp = ApplyPartTransform(tf, vtx.pos);
        const Vec3 mn = ApplyPartNormal(tf, vtx.normal);
        const Vec3 mt = ApplyPartNormal(tf, vtx.tangent);
        const Vec3 cp = view_rot.Mul(mp + shake);
        const Vec3 cn = Normalize(view_rot.Mul(mn));
        const Vec3 ct = Normalize(view_rot.Mul(mt));
        const float z = cam_dist - cp.z;
        const float inv_z = focal / std::max(40.0f, z);
        xv[i] = {cp, cn, ct, vtx.u, vtx.v, vtx.ao, cx + cp.x * inv_z, cy - cp.y * inv_z, z};
    }

    // 3-softbox Studio Light directions + intensities
    const Vec3 l_key = Normalize({-0.46f, 0.72f, 0.86f});
    const Vec3 l_fill = Normalize({0.78f, 0.28f, 0.62f});
    const Vec3 l_rim = Normalize({0.0f, 0.65f, -0.78f});
    const Vec3 c_key = {2.35f, 2.28f, 2.18f};
    const Vec3 c_fill = {0.72f, 0.94f, 1.32f};
    const Vec3 c_rim = {1.35f, 1.56f, 1.92f};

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
        const float fres = std::pow(1.0f - vdh, 5.0f);
        const Vec3 F = {f0.x + (1.0f - f0.x) * fres,
                        f0.y + (1.0f - f0.y) * fres,
                        f0.z + (1.0f - f0.z) * fres};
        return F * (d * g_v * g_l / (4.0f * ndv * ndl_out + 0.001f));
    };

    auto raster_tri = [&](const Triangle& tri, bool blend_translucent) {
        const auto& v0 = xv[tri.i0];
        const auto& v1 = xv[tri.i1];
        const auto& v2 = xv[tri.i2];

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

                Vec3 n = Normalize(v0.cam_n * w0 + v1.cam_n * w1 + v2.cam_n * w2);
                const Vec3 t = Normalize(v0.cam_t * w0 + v1.cam_t * w1 + v2.cam_t * w2);
                const Vec3 b_vec = Cross(n, t);
                const Vec3 nm = SampleRGBA(atlas->normal, tu, tv) * 2.0f - Vec3{1.0f, 1.0f, 1.0f};
                n = Normalize(t * nm.x + b_vec * nm.y + n * nm.z);

                Vec3 base = SampleRGBA(atlas->albedo, tu, tv);
                base = {std::pow(base.x, 2.2f), std::pow(base.y, 2.2f), std::pow(base.z, 2.2f)};
                const Vec3 mat = SampleRGBA(atlas->material, tu, tv);
                const float rough = std::clamp(mat.x, 0.05f, 0.95f);
                const float metallic = std::clamp(mat.y, 0.0f, 1.0f);
                const float clearcoat = std::clamp(mat.z, 0.0f, 1.0f);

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
                    const Vec3 f0 = Lerp({0.04f, 0.04f, 0.04f}, base, metallic);
                    float ndl_k = 0.0f, ndl_f = 0.0f, ndl_r = 0.0f;
                    const Vec3 spec_k = eval_ggx_lobe(n, view_dir, l_key, rough, f0, ndl_k);
                    const Vec3 spec_f = eval_ggx_lobe(n, view_dir, l_fill, rough, f0, ndl_f);
                    const Vec3 spec_r = eval_ggx_lobe(n, view_dir, l_rim, rough, f0, ndl_r);

                    // Clearcoat GGX lobe (roughness ~0.06) for acrylic ABXY, OLED glass, glossy bodies
                    Vec3 cc_spec{};
                    if (clearcoat > 0.05f) {
                        float cc_ndl = 0.0f;
                        const Vec3 cc_f0{0.04f, 0.04f, 0.04f};
                        cc_spec = (eval_ggx_lobe(n, view_dir, l_key, 0.06f, cc_f0, cc_ndl) * c_key * cc_ndl +
                                   eval_ggx_lobe(n, view_dir, l_fill, 0.06f, cc_f0, cc_ndl) * c_fill * cc_ndl * 0.6f) *
                                  (clearcoat * 0.85f);
                    }

                    // Studio IBL ambient gradient (softbox overhead + cool bounce below)
                    const Vec3 refl = n * (2.0f * Dot(n, view_dir)) - view_dir;
                    const float sky_t = Clamp01(refl.y * 0.5f + 0.5f);
                    const Vec3 ibl_env = Lerp({0.08f, 0.10f, 0.14f}, {0.32f, 0.36f, 0.44f}, sky_t);
                    const float ndv = std::max(0.0f, Dot(n, view_dir));
                    const float fres = std::pow(1.0f - ndv, 4.0f);

                    const Vec3 kd = base * (1.0f - metallic) * (1.0f / kPi);
                    const Vec3 direct =
                        (kd + spec_k) * c_key * ndl_k +
                        (kd + spec_f) * c_fill * ndl_f +
                        (kd * 0.25f + spec_r) * c_rim * ndl_r;
                    const Vec3 ambient = base * (1.0f - metallic * 0.5f) * ibl_env * 0.45f +
                                         ibl_env * fres * (0.28f + clearcoat * 0.45f);
                    lit = (direct + cc_spec + ambient) * v_ao;

                    if (pressed > 0.05f) {
                        lit = Lerp(lit, Rgb(0, 232, 255), pressed * 0.42f);
                    }
                    if (is_map_hi) {
                        lit = Lerp(lit, Rgb(255, 198, 42), anim.mapping_pulse * 0.72f);
                    }
                }

                const Vec3 mapped = ACESFilmic(lit);
                const u8 sr = static_cast<u8>(std::pow(mapped.x, 1.0f / 2.2f) * 255.0f + 0.5f);
                const u8 sg = static_cast<u8>(std::pow(mapped.y, 1.0f / 2.2f) * 255.0f + 0.5f);
                const u8 sb = static_cast<u8>(std::pow(mapped.z, 1.0f / 2.2f) * 255.0f + 0.5f);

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

    for (const auto& tri : mesh.opaque_tris) {
        raster_tri(tri, false);
    }
    for (const auto& tri : mesh.translucent_tris) {
        raster_tri(tri, pal.translucent_shell);
    }
}

} // namespace Storm3D
