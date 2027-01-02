// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/configuration/controller_3d_mesh.h"
#include "storm_switch/configuration/controller_3d_atlas.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace Storm3D {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kProCenterY = 8.0f;
constexpr float kProDeckChamferRho = 0.88f;
constexpr float kProDeckCrownZ = 20.2f;
constexpr float kProSeamZ = 4.2f;

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }
inline Vec3 Normalize(const Vec3& a) {
    const float len = Length(a);
    return len > 1e-6f ? a * (1.0f / len) : Vec3{0.0f, 0.0f, 1.0f};
}
inline float Clamp01(float x) { return std::clamp(x, 0.0f, 1.0f); }
inline float SmoothStep(float e0, float e1, float x) {
    const float t = Clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

inline Vec3 ComputeTangent(const Vec3& n) {
    const Vec3 up = (std::fabs(n.y) < 0.92f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    return Normalize(Cross(up, n));
}

inline bool IsInternalPart(PartId part) {
    return part == PartId::Internal || part == PartId::MotorL || part == PartId::MotorR;
}

inline std::vector<Triangle>& SelectTriList(ControllerMesh& mesh, PartId part, bool translucent) {
    if (IsInternalPart(part)) return mesh.internal_tris;
    return translucent ? mesh.translucent_tris : mesh.opaque_tris;
}

inline void EmitTri(ControllerMesh& mesh, u32 a, u32 b, u32 c,
                    PartId part, RegionId region, bool translucent) {
    SelectTriList(mesh, part, translucent).push_back({a, b, c, part, region, translucent});
}

inline u32 AddVtx(ControllerMesh& mesh, const Vec3& p, const Vec3& n,
                  float u, float v, PartId part, RegionId region, float ao = 1.0f) {
    const Vec3 nn = Normalize(n);
    const u32 idx = static_cast<u32>(mesh.vertices.size());
    mesh.vertices.push_back({p, nn, ComputeTangent(nn), u, v, part, region, ao});
    return idx;
}

// Area- and angle-weighted smooth vertex normal recomputation for a single smooth patch
void RecomputeSmoothNormals(ControllerMesh& mesh, u32 v_begin, u32 v_end,
                            const std::vector<Triangle>& tris, size_t t_begin, size_t t_end,
                            int weld_rows = 0, int weld_stride = 0) {
    for (u32 vi = v_begin; vi < v_end; ++vi) {
        mesh.vertices[vi].normal = {0.0f, 0.0f, 0.0f};
    }
    for (size_t ti = t_begin; ti < t_end; ++ti) {
        const Triangle& t = tris[ti];
        const Vec3& p0 = mesh.vertices[t.i0].pos;
        const Vec3& p1 = mesh.vertices[t.i1].pos;
        const Vec3& p2 = mesh.vertices[t.i2].pos;
        const Vec3 e01 = p1 - p0;
        const Vec3 e02 = p2 - p0;
        const Vec3 e12 = p2 - p1;
        const Vec3 fn = Cross(e01, e02);
        if (Length(fn) < 1e-8f) continue;
        const float a0 = std::acos(std::clamp(Dot(Normalize(e01), Normalize(e02)), -1.0f, 1.0f));
        const float a1 = std::acos(std::clamp(Dot(Normalize(p0 - p1), Normalize(e12)), -1.0f, 1.0f));
        const float a2 = std::acos(std::clamp(Dot(Normalize(p0 - p2), Normalize(p1 - p2)), -1.0f, 1.0f));
        if (t.i0 >= v_begin && t.i0 < v_end) mesh.vertices[t.i0].normal = mesh.vertices[t.i0].normal + fn * a0;
        if (t.i1 >= v_begin && t.i1 < v_end) mesh.vertices[t.i1].normal = mesh.vertices[t.i1].normal + fn * a1;
        if (t.i2 >= v_begin && t.i2 < v_end) mesh.vertices[t.i2].normal = mesh.vertices[t.i2].normal + fn * a2;
    }
    if (weld_rows > 0 && weld_stride > 1) {
        for (int r = 0; r < weld_rows; ++r) {
            const u32 i_first = v_begin + static_cast<u32>(r * weld_stride);
            const u32 i_last = i_first + static_cast<u32>(weld_stride - 1);
            if (i_last < v_end) {
                const Vec3 sum = mesh.vertices[i_first].normal + mesh.vertices[i_last].normal;
                mesh.vertices[i_first].normal = sum;
                mesh.vertices[i_last].normal = sum;
            }
        }
    }
    for (u32 vi = v_begin; vi < v_end; ++vi) {
        const Vec3 n = Normalize(mesh.vertices[vi].normal);
        mesh.vertices[vi].normal = n;
        mesh.vertices[vi].tangent = ComputeTangent(n);
    }
}

LocalFrame MakeProSurfaceFrame(float x, float y) {
    return MakeFrameFromNormal({x, y, EvalProFrontZ(x, y)}, EvalProFrontNormal(x, y));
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
    case RegionId::StickShaft:
    case RegionId::InternalMotorL:
    case RegionId::InternalMotorR:
    case RegionId::InternalBrass: return AtlasLayout::kMetalBrushed;
    case RegionId::ButtonZ: return AtlasLayout::kButtonZ;
    case RegionId::ButtonDark:
    case RegionId::InternalRib: return AtlasLayout::kButtonDark;
    case RegionId::StickRingL: return AtlasLayout::kStickRingL;
    case RegionId::StickRingR: return AtlasLayout::kStickRingR;
    case RegionId::StickCap: return AtlasLayout::kStickCap;
    case RegionId::Trigger:
    case RegionId::PaddleRear: return AtlasLayout::kTrigger;
    case RegionId::InternalPcb: return AtlasLayout::kInternalPcb;
    case RegionId::InternalBattery: return AtlasLayout::kInternalBattery;
    case RegionId::ScreenGlass: return AtlasLayout::kScreenGlass;
    case RegionId::IrWindow: return AtlasLayout::kIrWindow;
    default: return AtlasLayout::kButtonDark;
    }
}

void MapPlanarUV(const Vec3& p, const Vec3& n, PartId part, RegionId reg,
                 const Vec3& center, float scale_x, float scale_y, float& u, float& v) {
    AtlasTileUV tile = RegionDefaultTile(reg, part);
    if (reg == RegionId::Shell && n.z < -0.25f) tile = AtlasLayout::kShellRear;
    const float nx = std::clamp((p.x - center.x) / std::max(1.0f, scale_x), -1.0f, 1.0f);
    const float ny = std::clamp((p.y - center.y) / std::max(1.0f, scale_y), -1.0f, 1.0f);
    // Viewing the rear (-Z face) flips +X to screen left; negate nx so text reads left-to-right
    const float sx = (n.z < -0.25f) ? -nx : nx;
    u = tile.Uc() + sx * tile.HalfW() * 0.94f;
    v = tile.Vc() - ny * tile.HalfH() * 0.94f;
}

template <typename T>
T EvalCatmullRom(const std::vector<T>& pts, float t) {
    const int n = static_cast<int>(pts.size());
    if (n == 0) return T{};
    if (n == 1) return pts[0];
    const float scaled = Clamp01(t) * static_cast<float>(n - 1);
    const int seg = std::min(n - 2, static_cast<int>(scaled));
    const float u = scaled - static_cast<float>(seg);
    const T& p0 = pts[std::max(0, seg - 1)];
    const T& p1 = pts[seg];
    const T& p2 = pts[std::min(n - 1, seg + 1)];
    const T& p3 = pts[std::min(n - 1, seg + 2)];
    const float u2 = u * u;
    const float u3 = u2 * u;
    return (p1 * 2.0f +
            (p2 - p0) * u +
            (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * u2 +
            (p1 * 3.0f - p0 - p2 * 3.0f + p3) * u3) * 0.5f;
}

struct GripSample {
    Vec3 center{};
    Vec3 right{};
    Vec3 fwd{};
    Vec3 tang{};
    float rx = 1.0f;
    float rz = 1.0f;
};

GripSample EvalGripStation(const std::vector<Vec3>& ctrl_pts,
                           const std::vector<float>& ctrl_rx,
                           const std::vector<float>& ctrl_rz, float t) {
    GripSample s{};
    s.center = EvalCatmullRom(ctrl_pts, t);
    const Vec3 p_prev = EvalCatmullRom(ctrl_pts, std::max(0.0f, t - 0.01f));
    const Vec3 p_next = EvalCatmullRom(ctrl_pts, std::min(1.0f, t + 0.01f));
    s.tang = Normalize(p_next - p_prev);
    s.right = Normalize(Cross(Vec3{0.0f, 0.0f, 1.0f}, s.tang));
    if (Length(s.right) < 0.01f) s.right = {1.0f, 0.0f, 0.0f};
    s.fwd = Normalize(Cross(s.tang, s.right));
    s.rx = EvalCatmullRom(ctrl_rx, t);
    s.rz = EvalCatmullRom(ctrl_rz, t);
    return s;
}

Vec3 GripTeardropOffset(const GripSample& st, float a, float radius_scale = 1.0f) {
    const float ca = std::cos(a);
    const float sa = std::sin(a);
    // C-infinity smooth teardrop palm cross-section: fuller rear palm belly (sa < 0)
    const float back_mod = 1.0f - 0.13f * sa + 0.035f * std::cos(2.0f * a);
    const float side_mod = 1.0f + 0.04f * sa * ca;
    return st.right * (ca * st.rx * side_mod * radius_scale) +
           st.fwd * (sa * st.rz * back_mod * radius_scale);
}

float EvalProRearZ(float x, float y) {
    const float dy = y - kProCenterY;
    const float dist = std::hypot(x, dy);
    const float theta = (dist > 1e-4f) ? std::atan2(dy, x) : 0.0f;
    const float rho = std::clamp(dist / std::max(1.0f, EvalProBoundaryRadius(theta)), 0.0f, 0.999f);
    const float sin_a = std::sqrt(std::max(0.0f, 1.0f - rho * rho));
    return (kProSeamZ - 2.40f) - 20.6f * std::pow(sin_a, 0.78f);
}

Vec3 EvalProRearNormal(float x, float y) {
    constexpr float kEps = 0.25f;
    const float dz_dx = (EvalProRearZ(x + kEps, y) - EvalProRearZ(x - kEps, y)) / (2.0f * kEps);
    const float dz_dy = (EvalProRearZ(x, y + kEps) - EvalProRearZ(x, y - kEps)) / (2.0f * kEps);
    return Normalize({dz_dx, dz_dy, -1.0f});
}

void AddRearScrewPocket(ControllerMesh& mesh, const Vec3& pos, const Vec3& outward_n) {
    const LocalFrame f = MakeFrameFromNormal(pos, outward_n);
    const std::vector<LathePt> bore = {
        {2.65f, -0.35f, 0.72f}, {2.45f, 0.18f, 0.65f}, {2.05f, 0.18f, 0.48f},
        {1.90f, -1.05f, 0.32f}, {0.00f, -1.05f, 0.28f},
    };
    AddLathe(mesh, f, bore, 14, PartId::Body, RegionId::ButtonDark);
    const std::vector<LathePt> screw = {
        {1.55f, -1.00f, 0.55f}, {1.52f, -0.42f, 0.88f},
        {1.15f, -0.22f, 0.96f}, {0.00f, -0.18f, 0.98f},
    };
    AddLathe(mesh, f, screw, 14, PartId::Body, RegionId::PortMetal);
}

void AddCurvedBumper(ControllerMesh& mesh, bool is_right, PartId part) {
    const float sx = is_right ? 1.0f : -1.0f;
    const int segs_u = 16;
    const int segs_v = 10;
    const std::vector<Vec3> arc = {
        {sx * 28.0f, 44.5f, 2.5f}, {sx * 43.0f, 46.8f, 2.0f},
        {sx * 56.5f, 42.5f, 1.0f}, {sx * 67.5f, 32.5f, -0.5f},
    };
    const std::vector<float> rw = {4.2f, 5.4f, 5.2f, 3.6f};
    const std::vector<float> rd = {8.2f, 9.6f, 9.2f, 6.8f};
    SetPartPivot(mesh, part, {sx * 48.0f, 43.5f, 1.0f}, {sx * 0.22f, 0.94f, 0.24f});

    const u32 v_begin = static_cast<u32>(mesh.vertices.size());
    auto& tri_list = SelectTriList(mesh, part, false);
    const size_t t_begin = tri_list.size();
    const AtlasTileUV tile = RegionDefaultTile(RegionId::Trigger, part);
    const int stride = segs_v + 1;

    for (int i = 0; i <= segs_u; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(segs_u);
        const Vec3 c = EvalCatmullRom(arc, t);
        Vec3 tang = Normalize(EvalCatmullRom(arc, std::min(1.0f, t + 0.02f)) -
                              EvalCatmullRom(arc, std::max(0.0f, t - 0.02f)));
        if (!is_right) tang = tang * -1.0f;
        const Vec3 fwd = {0.0f, 0.0f, 1.0f};
        const Vec3 out_up = Normalize(Cross(fwd, tang));
        const float w_rad = EvalCatmullRom(rw, t);
        const float d_rad = EvalCatmullRom(rd, t);
        const float cap_sc = (i == 0 || i == segs_u)
            ? 0.0f
            : (0.28f + 0.72f * std::pow(std::sin(std::clamp(t, 0.02f, 0.98f) * kPi), 0.22f));

        for (int j = 0; j <= segs_v; ++j) {
            const float a = (static_cast<float>(j) / static_cast<float>(segs_v)) * 2.0f * kPi;
            const float ca = std::cos(a);
            const float sa = std::sin(a);
            const float sq = 1.0f / std::pow(std::pow(std::fabs(ca), 3.0f) + std::pow(std::fabs(sa), 3.0f), 1.0f / 3.0f);
            const Vec3 pos = c + out_up * (ca * sq * w_rad * cap_sc) + fwd * (sa * sq * d_rad * cap_sc);
            float u = tile.u0 + 0.004f;
            float v = tile.v0 + 0.004f;
            if (ca > 0.35f && t > 0.22f && t < 0.78f) {
                const float lt = (t - 0.5f) / 0.28f;
                u = tile.Uc() + (is_right ? lt : -lt) * tile.HalfW() * 0.70f;
                v = tile.Vc() - sa * tile.HalfH() * 0.65f;
            }
            AddVtx(mesh, pos, out_up * ca + fwd * sa, u, v, part, RegionId::Trigger, 0.94f);
        }
    }
    for (int i = 0; i < segs_u; ++i) {
        for (int j = 0; j < segs_v; ++j) {
            const u32 a = v_begin + static_cast<u32>(i * stride + j);
            const u32 b = a + 1;
            const u32 c = a + static_cast<u32>(stride);
            const u32 d = c + 1;
            if (is_right) {
                if (i != 0) EmitTri(mesh, a, b, c, part, RegionId::Trigger, false);
                if (i != segs_u - 1) EmitTri(mesh, b, d, c, part, RegionId::Trigger, false);
            } else {
                if (i != 0) EmitTri(mesh, a, c, b, part, RegionId::Trigger, false);
                if (i != segs_u - 1) EmitTri(mesh, b, c, d, part, RegionId::Trigger, false);
            }
        }
    }
    RecomputeSmoothNormals(mesh, v_begin, static_cast<u32>(mesh.vertices.size()),
                           tri_list, t_begin, tri_list.size(), segs_u + 1, stride);
}

void AddRecessedUsbCPort(ControllerMesh& mesh, const Vec3& center) {
    const LocalFrame f = MakeFrameFromNormal(center, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f});
    const int segs = 24;
    const u32 v_begin = static_cast<u32>(mesh.vertices.size());
    auto& tri_list = SelectTriList(mesh, PartId::Body, false);
    const size_t t_begin = tri_list.size();
    const AtlasTileUV mt = AtlasLayout::kMetalBrushed;

    struct RingSpec { float rx; float ry; float z; float ao; };
    const std::array<RingSpec, 5> rings = {{
        {5.2f, 2.25f, -0.60f, 0.70f}, {5.1f, 2.20f, 0.45f, 0.96f},
        {4.5f, 1.75f,  0.55f, 0.94f}, {4.3f, 1.55f, -0.25f, 0.55f}, {4.2f, 1.48f, -2.40f, 0.32f},
    }};
    const int stride = segs + 1;
    for (int r = 0; r < static_cast<int>(rings.size()); ++r) {
        for (int j = 0; j <= segs; ++j) {
            const float a = (static_cast<float>(j) / static_cast<float>(segs)) * 2.0f * kPi;
            const float ca = std::cos(a);
            const float sa = std::sin(a);
            const float ex = (ca >= 0.0f ? 1.0f : -1.0f) * std::pow(std::fabs(ca), 0.65f);
            const float ey = (sa >= 0.0f ? 1.0f : -1.0f) * std::pow(std::fabs(sa), 0.85f);
            AddVtx(mesh, f.Point(ex * rings[r].rx, ey * rings[r].ry, rings[r].z),
                   f.n, mt.Uc(), mt.Vc(), PartId::Body, RegionId::PortMetal, rings[r].ao);
        }
    }
    for (int r = 0; r < static_cast<int>(rings.size()) - 1; ++r) {
        for (int j = 0; j < segs; ++j) {
            const u32 a = v_begin + static_cast<u32>(r * stride + j);
            const u32 b = a + 1;
            const u32 c = a + static_cast<u32>(stride);
            const u32 d = c + 1;
            EmitTri(mesh, a, b, c, PartId::Body, RegionId::PortMetal, false);
            EmitTri(mesh, b, d, c, PartId::Body, RegionId::PortMetal, false);
        }
    }
    RecomputeSmoothNormals(mesh, v_begin, static_cast<u32>(mesh.vertices.size()),
                           tri_list, t_begin, tri_list.size(), static_cast<int>(rings.size()), stride);

    LocalFrame cav_f = f;
    cav_f.origin = f.Point(0.0f, 0.0f, -2.2f);
    AddSculptedBoxFramed(mesh, cav_f, {4.1f, 1.40f, 0.35f}, 0.4f, 0.0f, 4, 2, 1,
                         PartId::Body, RegionId::ButtonDark);
    LocalFrame tongue_f = f;
    tongue_f.origin = f.Point(0.0f, 0.0f, -0.85f);
    AddSculptedBoxFramed(mesh, tongue_f, {3.15f, 0.36f, 1.25f}, 0.15f, 0.0f, 4, 2, 1,
                         PartId::Body, RegionId::PortMetal);
}

void AddProPlayerLedBar(ControllerMesh& mesh, float y, float spacing) {
    const LocalFrame cf = MakeProSurfaceFrame(0.0f, y);
    LocalFrame tf = cf;
    tf.origin = cf.Point(0.0f, 0.0f, -0.18f);
    AddSculptedBoxFramed(mesh, tf, {spacing * 2.15f, 1.90f, 0.78f}, 0.70f, 0.0f, 8, 3, 2,
                         PartId::Body, RegionId::ButtonDark);

    static constexpr std::array<RegionId, 4> kLedRegions = {
        RegionId::LedPlayer0, RegionId::LedPlayer1, RegionId::LedPlayer2, RegionId::LedPlayer3};
    for (int i = 0; i < 4; ++i) {
        const float x = (static_cast<float>(i) - 1.5f) * spacing;
        const LocalFrame lf = MakeProSurfaceFrame(x, y);
        LocalFrame lens_f = lf;
        lens_f.origin = lf.Point(0.0f, 0.0f, 0.44f);
        AddSculptedBoxFramed(mesh, lens_f, {1.95f, 0.88f, 0.52f}, 0.32f, 0.10f, 4, 2, 2,
                             PartId::Body, kLedRegions[i]);
    }
}

void BuildProShellMesh(ControllerMesh& mesh) {
    constexpr int kAng = 88;
    constexpr int kDeckRings = 14;
    constexpr int kFilletRings = 6;
    constexpr int kGrooveRings = 4;
    constexpr int kRearRings = 10;
    constexpr int kStride = kAng + 1;
    auto& tri_list = SelectTriList(mesh, PartId::Body, true);

    auto map_uv = [](float x, float y, bool rear, float& u, float& v) {
        const auto& tile = rear ? AtlasLayout::kShellRear : AtlasLayout::kShellFront;
        const float nx = std::clamp(x / 74.0f, -1.0f, 1.0f);
        const float ny = std::clamp((y - kProCenterY) / 42.0f, -1.0f, 1.0f);
        u = tile.Uc() + (rear ? -nx : nx) * tile.HalfW() * (rear ? 0.92f : 0.96f);
        v = tile.Vc() - ny * tile.HalfH() * (rear ? 0.92f : 0.96f);
    };

    auto emit_grid = [&](u32 v_begin, size_t t_begin, int rows, bool skip_first_tri, bool skip_last_tri,
                         const std::vector<bool>* holes = nullptr) {
        for (int i = 0; i < rows - 1; ++i) {
            for (int j = 0; j < kAng; ++j) {
                const u32 a = v_begin + static_cast<u32>(i * kStride + j);
                const u32 b = a + 1;
                const u32 c = a + static_cast<u32>(kStride);
                const u32 d = c + 1;
                auto is_h = [&](u32 idx) { return holes && (*holes)[idx - v_begin]; };
                if (!(skip_first_tri && i == 0) && !(is_h(a) && is_h(c) && is_h(b))) {
                    EmitTri(mesh, a, c, b, PartId::Body, RegionId::Shell, true);
                }
                if (!(skip_last_tri && i == rows - 2) && !(is_h(b) && is_h(c) && is_h(d))) {
                    EmitTri(mesh, b, c, d, PartId::Body, RegionId::Shell, true);
                }
            }
        }
        RecomputeSmoothNormals(mesh, v_begin, static_cast<u32>(mesh.vertices.size()),
                               tri_list, t_begin, tri_list.size(), rows, kStride);
    };

    // Zone 1: Flat-crowned ergonomic front control deck (rho: 0 -> 0.88)
    {
        const u32 vb = static_cast<u32>(mesh.vertices.size());
        const size_t tb = tri_list.size();
        std::vector<bool> holes;
        holes.reserve(static_cast<size_t>((kDeckRings + 1) * kStride));
        for (int i = 0; i <= kDeckRings; ++i) {
            const float rho = (static_cast<float>(i) / static_cast<float>(kDeckRings)) * kProDeckChamferRho;
            for (int j = 0; j <= kAng; ++j) {
                const float th = (static_cast<float>(j) / static_cast<float>(kAng)) * 2.0f * kPi;
                const float R = EvalProBoundaryRadius(th);
                const float x = rho * R * std::cos(th);
                const float y = kProCenterY + rho * R * std::sin(th);
                const float dmin = std::min(std::hypot(x + 44.0f, y - 18.0f), std::hypot(x - 24.0f, y + 4.0f));
                const bool hole = (dmin < 12.2f);
                float dep = (dmin < 14.3f) ? SmoothStep(14.3f, 11.8f, dmin) * 4.8f : 0.0f;
                const float dpx = std::fabs(x + 24.0f);
                const float dpy = std::fabs(y + 4.0f);
                if ((dpx < 13.8f && dpy < 4.8f) || (dpy < 13.8f && dpx < 4.8f)) dep = std::max(dep, 1.8f);
                float u = 0.0f, v = 0.0f;
                map_uv(x, y, false, u, v);
                AddVtx(mesh, {x, y, EvalProFrontZ(x, y) - dep}, {0.0f, 0.0f, 1.0f}, u, v, PartId::Body, RegionId::Shell, 1.0f);
                holes.push_back(hole);
            }
        }
        emit_grid(vb, tb, kDeckRings + 1, true, false, &holes);
    }

    // Zone 2: Crisp chamfered perimeter fillet (rho: 0.88 -> 1.00)
    {
        const u32 vb = static_cast<u32>(mesh.vertices.size());
        const size_t tb = tri_list.size();
        for (int i = 0; i <= kFilletRings; ++i) {
            const float ang = (static_cast<float>(i) / static_cast<float>(kFilletRings)) * (0.5f * kPi);
            const float rho = kProDeckChamferRho + std::sin(ang) * (1.0f - kProDeckChamferRho);
            for (int j = 0; j <= kAng; ++j) {
                const float th = (static_cast<float>(j) / static_cast<float>(kAng)) * 2.0f * kPi;
                const float R = EvalProBoundaryRadius(th);
                const float z_edge = EvalProFrontZ(kProDeckChamferRho * R * std::cos(th),
                                                   kProCenterY + kProDeckChamferRho * R * std::sin(th));
                const float x = rho * R * std::cos(th);
                const float y = kProCenterY + rho * R * std::sin(th);
                const float z = kProSeamZ + (z_edge - kProSeamZ) * std::cos(ang);
                float u = 0.0f, v = 0.0f;
                map_uv(x, y, false, u, v);
                AddVtx(mesh, {x, y, z}, {std::cos(th), std::sin(th), 0.5f}, u, v,
                       PartId::Body, RegionId::Shell, 0.92f + 0.08f * std::cos(ang));
            }
        }
        emit_grid(vb, tb, kFilletRings + 1, false, false);
    }

    // Zone 3: Perimeter mold parting groove (split normals across sharp seam)
    {
        const u32 vb = static_cast<u32>(mesh.vertices.size());
        const size_t tb = tri_list.size();
        const std::array<float, kGrooveRings> gz = {kProSeamZ, kProSeamZ - 0.75f, kProSeamZ - 1.65f, kProSeamZ - 2.40f};
        const std::array<float, kGrooveRings> gr = {1.000f, 0.986f, 0.986f, 1.000f};
        const std::array<float, kGrooveRings> gao = {0.86f, 0.48f, 0.48f, 0.84f};
        for (int i = 0; i < kGrooveRings; ++i) {
            for (int j = 0; j <= kAng; ++j) {
                const float th = (static_cast<float>(j) / static_cast<float>(kAng)) * 2.0f * kPi;
                const float R = EvalProBoundaryRadius(th) * gr[i];
                const float x = R * std::cos(th);
                const float y = kProCenterY + R * std::sin(th);
                float u = 0.0f, v = 0.0f;
                map_uv(x, y, true, u, v);
                AddVtx(mesh, {x, y, gz[i]}, {std::cos(th), std::sin(th), 0.0f}, u, v, PartId::Body, RegionId::Shell, gao[i]);
            }
        }
        emit_grid(vb, tb, kGrooveRings, false, false);
    }

    // Zone 4: Smooth sculpted rear belly (rho: 1.00 -> 0.00)
    {
        const u32 vb = static_cast<u32>(mesh.vertices.size());
        const size_t tb = tri_list.size();
        const float z_lip = kProSeamZ - 2.40f;
        for (int i = 0; i <= kRearRings; ++i) {
            const float ang = (static_cast<float>(i) / static_cast<float>(kRearRings)) * (0.5f * kPi);
            const float rho = std::cos(ang);
            const float z = z_lip - 20.6f * std::pow(std::sin(ang), 0.78f);
            for (int j = 0; j <= kAng; ++j) {
                const float th = (static_cast<float>(j) / static_cast<float>(kAng)) * 2.0f * kPi;
                const float R = EvalProBoundaryRadius(th);
                const float x = rho * R * std::cos(th);
                const float y = kProCenterY + rho * R * std::sin(th);
                float u = 0.0f, v = 0.0f;
                map_uv(x, y, true, u, v);
                AddVtx(mesh, {x, y, z}, {0.0f, 0.0f, -1.0f}, u, v, PartId::Body, RegionId::Shell, 0.84f + 0.10f * rho);
            }
        }
        emit_grid(vb, tb, kRearRings + 1, false, true);
    }
}

void AddProInternalHardware(ControllerMesh& mesh, const std::vector<Vec3>& left_ctrl,
                            const std::vector<float>& ctrl_rx, const std::vector<float>& ctrl_rz) {
    AddSculptedBox(mesh, {0.0f, 7.0f, 2.0f}, {49.0f, 23.5f, 1.1f}, 3.0f, 0.0f, 6, 4, 2,
                   PartId::Internal, RegionId::InternalPcb);
    AddSculptedBox(mesh, {0.0f, 0.0f, -5.2f}, {23.5f, 16.5f, 3.0f}, 2.4f, 0.0f, 4, 4, 2,
                   PartId::Internal, RegionId::InternalBattery);

    const std::array<Vec3, 5> rib_h = {{{0, 29.5f, 12.8f}, {0, 19.0f, 12.8f}, {0, 5.5f, 12.8f}, {0, -8.0f, 12.8f}, {0, -15.5f, 12.4f}}};
    const std::array<float, 5> rib_w = {38.0f, 24.0f, 32.0f, 14.0f, 22.0f};
    for (size_t i = 0; i < rib_h.size(); ++i) {
        AddSculptedBox(mesh, rib_h[i], {rib_w[i], 0.95f, 2.2f}, 0.35f, 0.0f, 3, 2, 2, PartId::Internal, RegionId::InternalRib);
    }
    for (float vx : {-28.0f, -9.5f, 9.5f, 28.0f}) {
        AddSculptedBox(mesh, {vx, 8.5f, 12.6f}, {0.95f, 18.5f, 2.1f}, 0.35f, 0.0f, 2, 3, 2, PartId::Internal, RegionId::InternalRib);
    }
    const std::array<Vec3, 6> standoffs = {{{-34, 26, 8.2f}, {34, 26, 8.2f}, {-11, 31, 8.5f}, {11, 31, 8.5f}, {-36, -13, 8.0f}, {36, -13, 8.0f}}};
    const std::vector<LathePt> boss = {{2.8f, -4.0f, 0.58f}, {2.5f, 4.8f, 0.92f}, {1.5f, 4.8f, 0.72f}, {1.4f, 2.5f, 0.35f}, {0.0f, 2.5f, 0.30f}};
    for (const auto& sp : standoffs) {
        LocalFrame sf{};
        sf.origin = sp;
        AddLathe(mesh, sf, boss, 14, PartId::Internal, RegionId::InternalBrass);
    }

    // Compact LRA HD-Rumble actuators strictly inside lower palm grips (~(-65,-38,-14) / (+65,-38,-14), >8 units clearance!)
    for (int side = 0; side < 2; ++side) {
        const bool is_right = (side == 1);
        std::vector<Vec3> pts = left_ctrl;
        if (is_right) for (auto& p : pts) p.x = -p.x;
        const GripSample st = EvalGripStation(pts, ctrl_rx, ctrl_rz, 0.61f);
        LocalFrame lf{st.center, st.right, st.fwd, st.tang};
        const PartId pid = is_right ? PartId::MotorR : PartId::MotorL;
        const RegionId reg = is_right ? RegionId::InternalMotorR : RegionId::InternalMotorL;
        SetPartPivot(mesh, pid, st.center, st.tang);
        AddSculptedBoxFramed(mesh, lf, {4.8f, 4.2f, 8.5f}, 1.4f, 0.25f, 6, 4, 4, pid, reg);
        LocalFrame cap_f = lf;
        cap_f.origin = st.center - st.tang * 9.0f;
        AddSculptedBoxFramed(mesh, cap_f, {3.8f, 3.2f, 1.2f}, 0.6f, 0.0f, 4, 3, 2, PartId::Internal, RegionId::InternalBrass);
    }
}

} // namespace

Vec3 LocalFrame::Point(float lx, float ly, float lz) const {
    return origin + tx * lx + ty * ly + n * lz;
}

Vec3 LocalFrame::Dir(float lx, float ly, float lz) const {
    return Normalize(tx * lx + ty * ly + n * lz);
}

LocalFrame MakeFrameFromNormal(const Vec3& origin, const Vec3& normal, const Vec3& ref_x) {
    LocalFrame f{};
    f.origin = origin;
    f.n = Normalize(normal);
    Vec3 t = ref_x - f.n * Dot(ref_x, f.n);
    if (Length(t) < 0.05f) {
        const Vec3 alt = {0.0f, 1.0f, 0.0f};
        t = alt - f.n * Dot(alt, f.n);
    }
    f.tx = Normalize(t);
    f.ty = Normalize(Cross(f.n, f.tx));
    return f;
}

void SetPartPivot(ControllerMesh& mesh, PartId id, const Vec3& pivot, const Vec3& n) {
    mesh.pivots[static_cast<size_t>(id)] = pivot;
    mesh.normals[static_cast<size_t>(id)] = Normalize(n);
}

void AddLathe(ControllerMesh& mesh, const LocalFrame& frame,
              const std::vector<LathePt>& profile, int segs,
              PartId part, RegionId region, bool translucent,
              bool oct_gate, bool conform_pro_outer,
              float knurl_amp, int knurl_freq,
              float cardinal_notch_depth, int notch_ring_idx) {
    const int rows = static_cast<int>(profile.size());
    if (rows < 2 || segs < 3) return;
    const u32 v_begin = static_cast<u32>(mesh.vertices.size());
    auto& tri_list = SelectTriList(mesh, part, translucent);
    const size_t t_begin = tri_list.size();
    const AtlasTileUV tile = RegionDefaultTile(region, part);
    const float side_u = tile.u0 + 0.004f;
    const float side_v = tile.v0 + 0.004f;

    for (int i = 0; i < rows; ++i) {
        const LathePt& lp = profile[i];
        for (int j = 0; j <= segs; ++j) {
            const float a = (static_cast<float>(j) / static_cast<float>(segs)) * 2.0f * kPi;
            const float ca = std::cos(a);
            const float sa = std::sin(a);
            float r_eff = lp.r;
            if (oct_gate && r_eff > 1.0f) {
                const float sector = std::fmod(a + kPi / 8.0f, kPi / 4.0f) - kPi / 8.0f;
                r_eff = r_eff / std::max(0.88f, std::cos(sector));
            }
            if (knurl_amp > 0.0f && knurl_freq > 0 && r_eff > 2.0f) {
                r_eff += knurl_amp * std::cos(a * static_cast<float>(knurl_freq));
            }
            float z_eff = lp.z;
            if (cardinal_notch_depth > 0.0f && i == notch_ring_idx) {
                z_eff -= cardinal_notch_depth * std::pow(std::max(0.0f, std::cos(4.0f * a)), 12.0f);
            }
            Vec3 pos = frame.Point(ca * r_eff, sa * r_eff, z_eff);
            if (conform_pro_outer && i == 0) {
                pos.z = EvalProFrontZ(pos.x, pos.y) + z_eff;
            }
            float u = side_u;
            float v = side_v;
            if (lp.map_planar && lp.uv_radius > 0.01f) {
                const float nr = std::min(1.0f, lp.r / lp.uv_radius);
                u = tile.Uc() + ca * nr * tile.HalfW() * 0.88f;
                v = tile.Vc() - sa * nr * tile.HalfH() * 0.88f;
            }
            AddVtx(mesh, pos, frame.n, u, v, part, region, lp.ao);
        }
    }
    const int stride = segs + 1;
    for (int i = 0; i < rows - 1; ++i) {
        const bool bot_pole = profile[i].r < 1e-4f;
        const bool top_pole = profile[i + 1].r < 1e-4f;
        for (int j = 0; j < segs; ++j) {
            const u32 a = v_begin + static_cast<u32>(i * stride + j);
            const u32 b = a + 1;
            const u32 c = a + static_cast<u32>(stride);
            const u32 d = c + 1;
            if (!bot_pole) EmitTri(mesh, a, b, c, part, region, translucent);
            if (!top_pole) EmitTri(mesh, b, d, c, part, region, translucent);
        }
    }
    RecomputeSmoothNormals(mesh, v_begin, static_cast<u32>(mesh.vertices.size()),
                           tri_list, t_begin, tri_list.size(), rows, stride);
}

void AddSculptedBoxFramed(ControllerMesh& mesh, const LocalFrame& frame, Vec3 half_ext,
                          float corner_r, float dome_z, int seg_w, int seg_h, int seg_d,
                          PartId part, RegionId region, bool translucent,
                          bool front_only_dome, float taper_bottom, bool apply_legend_uv) {
    const float rx = std::min(corner_r, half_ext.x * 0.85f);
    const float rz = std::min(corner_r, half_ext.z * 0.88f);
    const int stacks = std::max(6, seg_h + seg_d);
    const int slices = std::max(12, seg_w * 2);
    const u32 v_begin = static_cast<u32>(mesh.vertices.size());
    auto& tri_list = SelectTriList(mesh, part, translucent);
    const size_t t_begin = tri_list.size();

    auto spow = [](float val, float e) { return (val >= 0.0f ? 1.0f : -1.0f) * std::pow(std::fabs(val), e); };
    const float exp_xy = std::clamp(0.16f + (rx / std::max(1.0f, half_ext.x)) * 0.45f, 0.20f, 0.72f);
    const float exp_z = std::clamp(0.22f + (rz / std::max(1.0f, half_ext.z)) * 0.42f, 0.24f, 0.76f);
    const AtlasTileUV tile = RegionDefaultTile(region, part);

    for (int i = 0; i <= stacks; ++i) {
        const float phi = (static_cast<float>(i) / static_cast<float>(stacks) - 0.5f) * kPi;
        const float cp = std::cos(phi);
        const float sp = std::sin(phi);
        for (int j = 0; j <= slices; ++j) {
            const float th = (static_cast<float>(j) / static_cast<float>(slices)) * 2.0f * kPi;
            const float px = spow(cp, exp_z) * spow(std::cos(th), exp_xy);
            const float py = spow(cp, exp_z) * spow(std::sin(th), exp_xy);
            const float pz = spow(sp, exp_z);
            const float w_sc = 1.0f - (1.0f - taper_bottom) * Clamp01(-py * 0.5f + 0.5f);
            float lz = pz * half_ext.z;
            if (pz > 0.0f) {
                lz += dome_z * (1.0f - std::min(1.0f, px * px + py * py)) * pz;
            } else if (!front_only_dome) {
                lz -= dome_z * 0.65f * (1.0f - std::min(1.0f, px * px + py * py)) * (-pz);
            }
            const Vec3 pos = frame.Point(px * half_ext.x * w_sc, py * half_ext.y, lz);
            const Vec3 an = frame.Dir(px / std::max(0.2f, half_ext.x), py / std::max(0.2f, half_ext.y), pz / std::max(0.2f, half_ext.z));
            float u = tile.u0 + 0.004f;
            float v = tile.v0 + 0.004f;
            if (apply_legend_uv && pz > 0.25f) {
                u = tile.Uc() + px * tile.HalfW() * 0.84f;
                v = tile.Vc() - py * tile.HalfH() * 0.84f;
            } else if (apply_legend_uv && pz < -0.25f &&
                       (part == PartId::BtnGL || part == PartId::BtnGR || part == PartId::BtnZL || part == PartId::BtnZR)) {
                u = tile.Uc() - px * tile.HalfW() * 0.84f;
                v = tile.Vc() - py * tile.HalfH() * 0.84f;
            } else if (region == RegionId::Shell || region == RegionId::InternalPcb ||
                       region == RegionId::ScreenGlass || region == RegionId::InternalBattery) {
                MapPlanarUV(pos, an, part, region, frame.origin, half_ext.x, half_ext.y, u, v);
            }
            AddVtx(mesh, pos, an, u, v, part, region, (pz < 0.0f) ? 0.86f : 1.0f);
        }
    }
    const int stride = slices + 1;
    for (int i = 0; i < stacks; ++i) {
        for (int j = 0; j < slices; ++j) {
            const u32 a = v_begin + static_cast<u32>(i * stride + j);
            const u32 b = a + 1;
            const u32 c = a + static_cast<u32>(stride);
            const u32 d = c + 1;
            if (i != 0) EmitTri(mesh, a, b, c, part, region, translucent);
            if (i != stacks - 1) EmitTri(mesh, b, d, c, part, region, translucent);
        }
    }
    RecomputeSmoothNormals(mesh, v_begin, static_cast<u32>(mesh.vertices.size()),
                           tri_list, t_begin, tri_list.size(), stacks + 1, stride);
}

void AddSculptedBox(ControllerMesh& mesh, Vec3 center, Vec3 half_ext, float corner_r,
                    float dome_z, int seg_w, int seg_h, int seg_d,
                    PartId part, RegionId region, bool translucent,
                    bool front_only_dome, float taper_bottom, bool apply_legend_uv) {
    LocalFrame f{};
    f.origin = center;
    AddSculptedBoxFramed(mesh, f, half_ext, corner_r, dome_z, seg_w, seg_h, seg_d,
                         part, region, translucent, front_only_dome, taper_bottom, apply_legend_uv);
}

void AddCatmullRomGrip(ControllerMesh& mesh, const std::vector<Vec3>& ctrl_pts,
                       const std::vector<float>& ctrl_rx, const std::vector<float>& ctrl_rz,
                       int stations, int radial_segs, int cap_rings,
                       PartId part, RegionId region, bool add_parting_groove, bool is_right) {
    const AtlasTileUV tile = RegionDefaultTile(region, part);
    const int stride = radial_segs + 1;

    auto emit_tube = [&](const std::vector<float>& ts, const std::vector<float>& r_scales,
                         const std::vector<float>& aos, RegionId seg_reg, const AtlasTileUV& seg_tile) {
        const int rows = static_cast<int>(ts.size());
        const u32 vb = static_cast<u32>(mesh.vertices.size());
        auto& tri_list = SelectTriList(mesh, part, false);
        const size_t tb = tri_list.size();
        for (int i = 0; i < rows; ++i) {
            for (int j = 0; j <= radial_segs; ++j) {
                const float a = (static_cast<float>(j) / static_cast<float>(radial_segs)) * 2.0f * kPi;
                const float ca = std::cos(a);
                const float sa = std::sin(a);
                const float t_eff = Clamp01(ts[i] + (is_right ? -0.028f : 0.028f) * ca + 0.014f * sa);
                const GripSample st = EvalGripStation(ctrl_pts, ctrl_rx, ctrl_rz, t_eff);
                const float u = seg_tile.u0 + (static_cast<float>(j) / static_cast<float>(radial_segs)) * (seg_tile.u1 - seg_tile.u0);
                const float v = seg_tile.v0 + t_eff * (seg_tile.v1 - seg_tile.v0);
                AddVtx(mesh, st.center + GripTeardropOffset(st, a, r_scales[i]), st.right * ca + st.fwd * sa,
                       u, v, part, seg_reg, aos[i] * (sa < -0.25f ? 0.90f : 1.0f));
            }
        }
        for (int i = 0; i < rows - 1; ++i) {
            for (int j = 0; j < radial_segs; ++j) {
                const u32 a = vb + static_cast<u32>(i * stride + j);
                EmitTri(mesh, a, a + 1, a + stride, part, seg_reg, false);
                EmitTri(mesh, a + 1, a + stride + 1, a + stride, part, seg_reg, false);
            }
        }
        RecomputeSmoothNormals(mesh, vb, static_cast<u32>(mesh.vertices.size()), tri_list, tb, tri_list.size(), rows, stride);
    };

    if (add_parting_groove) {
        // Precision CNC-molded removable grip parting crease (keeps grip material & tile)
        emit_tube({0.0f, 0.055f, 0.11f, 0.165f, 0.212f},
                  {1.0f, 1.0f, 1.0f, 1.0f, 0.996f},
                  {0.76f, 0.90f, 0.97f, 0.99f, 0.86f}, region, tile);
        emit_tube({0.212f, 0.216f, 0.220f, 0.224f},
                  {0.996f, 0.984f, 0.984f, 0.996f},
                  {0.82f, 0.62f, 0.62f, 0.82f}, region, tile);
    }

    const int body_steps = add_parting_groove ? std::max(18, stations - 4) : stations;
    const float t_start = add_parting_groove ? 0.224f : 0.0f;
    const int total_rows = body_steps + cap_rings;
    const u32 vb = static_cast<u32>(mesh.vertices.size());
    auto& tri_list = SelectTriList(mesh, part, false);
    const size_t tb = tri_list.size();

    for (int i = 0; i < body_steps; ++i) {
        const float f = static_cast<float>(i) / static_cast<float>(body_steps - 1);
        const float t_base = t_start + f * (1.0f - t_start);
        const float r_sc = (add_parting_groove && i == 0) ? 0.996f : 1.0f;
        const float ao_row = (add_parting_groove && i == 0) ? 0.86f : 1.0f;
        for (int j = 0; j <= radial_segs; ++j) {
            const float a = (static_cast<float>(j) / static_cast<float>(radial_segs)) * 2.0f * kPi;
            const float ca = std::cos(a);
            const float sa = std::sin(a);
            float t_eff = t_base;
            if (add_parting_groove) {
                const float fade = 1.0f - SmoothStep(0.0f, 0.55f, f);
                t_eff = Clamp01(t_base + ((is_right ? -0.028f : 0.028f) * ca + 0.014f * sa) * fade);
            }
            const GripSample st = EvalGripStation(ctrl_pts, ctrl_rx, ctrl_rz, t_eff);
            const float u = tile.u0 + (static_cast<float>(j) / static_cast<float>(radial_segs)) * (tile.u1 - tile.u0);
            const float v = tile.v0 + t_eff * (tile.v1 - tile.v0);
            AddVtx(mesh, st.center + GripTeardropOffset(st, a, r_sc), st.right * ca + st.fwd * sa,
                   u, v, part, region, ao_row * (sa < -0.25f ? 0.90f : 1.0f));
        }
    }

    const GripSample st_end = EvalGripStation(ctrl_pts, ctrl_rx, ctrl_rz, 1.0f);
    const float cap_len = 0.5f * (st_end.rx + st_end.rz) * 0.94f;
    for (int k = 1; k <= cap_rings; ++k) {
        const float beta = (static_cast<float>(k) / static_cast<float>(cap_rings)) * (0.5f * kPi);
        const float cb = std::cos(beta);
        const float sb = std::sin(beta);
        for (int j = 0; j <= radial_segs; ++j) {
            const float a = (static_cast<float>(j) / static_cast<float>(radial_segs)) * 2.0f * kPi;
            const Vec3 pos = st_end.center + st_end.tang * (sb * cap_len) + GripTeardropOffset(st_end, a, cb);
            AddVtx(mesh, pos, st_end.tang, tile.Uc(), tile.v1, part, region, 0.88f + 0.08f * cb);
        }
    }
    for (int i = 0; i < total_rows - 1; ++i) {
        const bool is_tip = (i == total_rows - 2);
        for (int j = 0; j < radial_segs; ++j) {
            const u32 a = vb + static_cast<u32>(i * stride + j);
            EmitTri(mesh, a, a + 1, a + stride, part, region, false);
            if (!is_tip) EmitTri(mesh, a + 1, a + stride + 1, a + stride, part, region, false);
        }
    }
    RecomputeSmoothNormals(mesh, vb, static_cast<u32>(mesh.vertices.size()), tri_list, tb, tri_list.size(), total_rows, stride);
}

void AddPhotorealStickAssembly(ControllerMesh& mesh, const LocalFrame& deck_frame,
                               float socket_r, float cap_r, float shaft_len,
                               PartId part, RegionId ring_region, RegionId cap_region,
                               bool oct_gate, bool conform_pro_deck) {
    const int well_segs = oct_gate ? 24 : 36;
    const int cap_segs = 36;

    AddLathe(mesh, deck_frame, {
        {socket_r + 2.0f, -0.85f, 0.68f}, {socket_r + 1.9f, 0.14f, 0.84f},
        {socket_r + 1.35f, 0.68f, 0.92f}, {socket_r + 0.72f, 0.72f, 0.72f}, {socket_r + 0.55f, 0.10f, 0.50f},
    }, well_segs, PartId::Body, RegionId::ButtonDark, false, oct_gate, conform_pro_deck);

    AddLathe(mesh, deck_frame, {
        {socket_r + 0.75f, 0.20f, 0.72f}, {socket_r + 0.65f, 1.15f, 0.94f}, {socket_r + 0.18f, 1.62f, 1.00f},
        {socket_r - 0.35f, 1.62f, 0.98f}, {socket_r - 0.78f, 1.12f, 0.88f}, {socket_r - 0.82f, 0.35f, 0.62f},
    }, well_segs, PartId::Body, ring_region, false, oct_gate);

    const float bd = conform_pro_deck ? 4.4f : 2.6f;
    AddLathe(mesh, deck_frame, {
        {socket_r - 0.75f, 0.55f, 0.54f}, {socket_r - 1.15f, -0.95f, 0.42f},
        {socket_r * 0.74f, -bd * 0.62f, 0.34f}, {socket_r * 0.42f, -bd * 0.90f, 0.28f}, {0.0f, -bd, 0.24f},
    }, well_segs, PartId::Body, RegionId::ButtonDark, false, oct_gate);

    SetPartPivot(mesh, part, deck_frame.Point(0.0f, 0.0f, -2.0f), deck_frame.n);

    AddLathe(mesh, deck_frame, {
        {socket_r * 0.68f, -2.10f, 0.42f}, {socket_r * 0.62f, -0.70f, 0.56f}, {socket_r * 0.55f, 0.30f, 0.50f},
        {socket_r * 0.58f, 0.95f, 0.66f}, {socket_r * 0.46f, 1.85f, 0.60f}, {socket_r * 0.34f, 2.75f, 0.76f}, {4.15f, 3.25f, 0.72f},
    }, 28, part, RegionId::ButtonDark);

    const float z0 = 2.8f;
    const float z1 = z0 + shaft_len;
    AddLathe(mesh, deck_frame, {{4.20f, z0, 0.68f}, {4.00f, z0 + shaft_len * 0.5f, 0.88f}, {3.85f, z1 + 0.8f, 0.94f}},
             24, part, RegionId::StickShaft);

    const bool map_cap = (cap_region == RegionId::StickCap);
    AddLathe(mesh, deck_frame, {
        {3.85f, z1, 0.58f, false, cap_r}, {cap_r * 0.78f, z1 + 0.55f, 0.72f, false, cap_r},
        {cap_r * 0.96f, z1 + 1.65f, 0.86f, false, cap_r}, {cap_r * 1.00f, z1 + 3.25f, 0.94f, false, cap_r},
        {cap_r * 0.98f, z1 + 4.35f, 0.98f, false, cap_r},
    }, cap_segs, part, cap_region, false, false, false, 0.11f, 36);

    AddLathe(mesh, deck_frame, {
        {cap_r * 0.98f, z1 + 4.35f, 0.98f, map_cap, cap_r}, {cap_r * 0.91f, z1 + 4.92f, 1.00f, map_cap, cap_r},
        {cap_r * 0.80f, z1 + 4.76f, 0.97f, map_cap, cap_r}, {cap_r * 0.64f, z1 + 3.92f, 0.92f, map_cap, cap_r},
        {cap_r * 0.42f, z1 + 3.30f, 0.88f, map_cap, cap_r}, {cap_r * 0.20f, z1 + 3.00f, 0.86f, map_cap, cap_r},
        {0.00f, z1 + 2.90f, 0.85f, map_cap, cap_r},
    }, cap_segs, part, cap_region, false, false, false, 0.0f, 0, 0.42f, 1);
}

void AddAcrylicFaceButton(ControllerMesh& mesh, const LocalFrame& frame,
                          float radius, float height, float dome_h,
                          PartId part, RegionId region, bool add_bezel) {
    constexpr int kSegs = 28;
    if (add_bezel) {
        AddLathe(mesh, frame, {
            {radius + 1.05f, -1.10f, 0.62f}, {radius + 0.98f, 0.14f, 0.82f}, {radius + 0.62f, 0.48f, 0.88f},
            {radius + 0.22f, 0.46f, 0.56f}, {radius + 0.14f, -0.60f, 0.38f},
        }, kSegs, PartId::Body, RegionId::ButtonDark);
    }
    SetPartPivot(mesh, part, frame.origin, frame.n);
    AddLathe(mesh, frame, {
        {radius * 0.98f, -0.35f, 0.62f, false, radius},
        {radius * 0.97f, height * 0.55f, 0.88f, false, radius},
        {radius * 0.94f, height, 0.96f, false, radius},
    }, kSegs, part, region);

    std::vector<LathePt> dome;
    dome.reserve(6);
    for (int k = 0; k <= 5; ++k) {
        const float ang = (static_cast<float>(k) / 5.0f) * (0.5f * kPi);
        dome.push_back({radius * 0.94f * std::cos(ang), height + dome_h * std::sin(ang),
                        0.96f + 0.04f * std::sin(ang), true, radius * 0.95f});
    }
    AddLathe(mesh, frame, dome, kSegs, part, region);
}

void AddFilletedDPad(ControllerMesh& mesh, const LocalFrame& frame,
                     float arm_len, float arm_w, float height) {
    SetPartPivot(mesh, PartId::DPad, frame.origin, frame.n);
    LocalFrame bf = frame;
    bf.origin = frame.Point(0.0f, 0.0f, -0.35f);
    AddSculptedBoxFramed(mesh, bf, {arm_len + 1.05f, arm_w + 0.95f, 1.05f}, 1.2f, 0.0f, 6, 4, 2, PartId::Body, RegionId::ButtonDark);
    AddSculptedBoxFramed(mesh, bf, {arm_w + 0.95f, arm_len + 1.05f, 1.05f}, 1.2f, 0.0f, 4, 6, 2, PartId::Body, RegionId::ButtonDark);

    const AtlasTileUV tile = AtlasLayout::ButtonCellUV(AtlasLayout::CellDPad);
    auto& tri_list = SelectTriList(mesh, PartId::DPad, false);

    auto emit_arm = [&](bool horiz) {
        const int nx = horiz ? 14 : 6;
        const int ny = horiz ? 6 : 14;
        const float hx = horiz ? arm_len : arm_w;
        const float hy = horiz ? arm_w : arm_len;
        auto eval_top_z = [&](float lx, float ly) -> float {
            const float r2 = (lx * lx + ly * ly) / (arm_len * arm_len);
            const float ed = horiz ? std::max(std::fabs(lx) / arm_len, std::fabs(ly) / arm_w)
                                   : std::max(std::fabs(ly) / arm_len, std::fabs(lx) / arm_w);
            return height + 0.85f * std::min(1.0f, r2) - 0.55f * std::exp(-r2 * 5.0f) - SmoothStep(0.84f, 1.0f, ed) * 0.72f;
        };

        const u32 vb = static_cast<u32>(mesh.vertices.size());
        const size_t tb = tri_list.size();
        for (int iy = 0; iy <= ny; ++iy) {
            const float fy = (static_cast<float>(iy) / static_cast<float>(ny)) * 2.0f - 1.0f;
            for (int ix = 0; ix <= nx; ++ix) {
                const float fx = (static_cast<float>(ix) / static_cast<float>(nx)) * 2.0f - 1.0f;
                const float lx = fx * hx;
                const float ly = fy * hy;
                AddVtx(mesh, frame.Point(lx, ly, eval_top_z(lx, ly)), frame.n,
                       tile.Uc() + (lx / arm_len) * tile.HalfW() * 0.82f,
                       tile.Vc() - (ly / arm_len) * tile.HalfH() * 0.82f,
                       PartId::DPad, RegionId::DPad, 0.98f);
            }
        }
        const int rs = nx + 1;
        for (int iy = 0; iy < ny; ++iy) {
            for (int ix = 0; ix < nx; ++ix) {
                const u32 a = vb + static_cast<u32>(iy * rs + ix);
                EmitTri(mesh, a, a + 1, a + rs + 1, PartId::DPad, RegionId::DPad, false);
                EmitTri(mesh, a, a + rs + 1, a + rs, PartId::DPad, RegionId::DPad, false);
            }
        }
        RecomputeSmoothNormals(mesh, vb, static_cast<u32>(mesh.vertices.size()), tri_list, tb, tri_list.size());

        std::vector<Vec3> loop;
        loop.reserve(static_cast<size_t>(2 * (nx + ny) + 1));
        for (int ix = 0; ix < nx; ++ix) loop.push_back({((float)ix / nx * 2.0f - 1.0f) * hx, -hy, 0.0f});
        for (int iy = 0; iy < ny; ++iy) loop.push_back({hx, ((float)iy / ny * 2.0f - 1.0f) * hy, 0.0f});
        for (int ix = nx; ix > 0; --ix) loop.push_back({((float)ix / nx * 2.0f - 1.0f) * hx, hy, 0.0f});
        for (int iy = ny; iy > 0; --iy) loop.push_back({-hx, ((float)iy / ny * 2.0f - 1.0f) * hy, 0.0f});
        loop.push_back(loop.front());

        const u32 swb = static_cast<u32>(mesh.vertices.size());
        const size_t stb = tri_list.size();
        const int ps = static_cast<int>(loop.size());
        const std::array<float, 4> zf = {-0.25f, 0.45f, 0.88f, 1.0f};
        const std::array<float, 4> rsc = {1.03f, 1.02f, 1.00f, 0.99f};
        const std::array<float, 4> aos = {0.52f, 0.78f, 0.92f, 0.96f};
        for (int r = 0; r < 4; ++r) {
            for (int j = 0; j < ps; ++j) {
                const float zt = eval_top_z(loop[j].x, loop[j].y);
                AddVtx(mesh, frame.Point(loop[j].x * rsc[r], loop[j].y * rsc[r], (r == 0) ? -0.6f : zt * zf[r]),
                       frame.n, tile.u0 + 0.004f, tile.v0 + 0.004f, PartId::DPad, RegionId::DPad, aos[r]);
            }
        }
        for (int r = 0; r < 3; ++r) {
            for (int j = 0; j < ps - 1; ++j) {
                const u32 a = swb + static_cast<u32>(r * ps + j);
                EmitTri(mesh, a, a + 1, a + ps + 1, PartId::DPad, RegionId::DPad, false);
                EmitTri(mesh, a, a + ps + 1, a + ps, PartId::DPad, RegionId::DPad, false);
            }
        }
        RecomputeSmoothNormals(mesh, swb, static_cast<u32>(mesh.vertices.size()), tri_list, stb, tri_list.size(), 4, ps);
    };
    emit_arm(true);
    emit_arm(false);

    // 4 embossed directional arrow pips
    const float pd = arm_len * 0.64f;
    const float pz = height + 0.55f;
    for (const Vec3 d : std::array<Vec3, 4>{{{0, 1, 0}, {0, -1, 0}, {-1, 0, 0}, {1, 0, 0}}}) {
        LocalFrame pf{frame.Point(d.x * pd, d.y * pd, pz), {}, frame.Dir(d.x, d.y, 0.0f), frame.n};
        pf.tx = Normalize(Cross(pf.ty, pf.n));
        const u32 vb = static_cast<u32>(mesh.vertices.size());
        const size_t tb = tri_list.size();
        const float u = tile.u0 + 0.008f;
        const float v = tile.v0 + 0.008f;
        const u32 i0 = AddVtx(mesh, pf.Point(-1.7f, -1.4f, -0.15f), pf.n, u, v, PartId::DPad, RegionId::DPad, 0.96f);
        const u32 i1 = AddVtx(mesh, pf.Point( 1.7f, -1.4f, -0.15f), pf.n, u, v, PartId::DPad, RegionId::DPad, 0.96f);
        const u32 i2 = AddVtx(mesh, pf.Point( 0.0f,  2.1f, -0.10f), pf.n, u, v, PartId::DPad, RegionId::DPad, 0.98f);
        const u32 i3 = AddVtx(mesh, pf.Point( 0.0f,  0.0f,  0.65f), pf.n, u, v, PartId::DPad, RegionId::DPad, 1.00f);
        EmitTri(mesh, i0, i1, i3, PartId::DPad, RegionId::DPad, false);
        EmitTri(mesh, i1, i2, i3, PartId::DPad, RegionId::DPad, false);
        EmitTri(mesh, i2, i0, i3, PartId::DPad, RegionId::DPad, false);
        RecomputeSmoothNormals(mesh, vb, static_cast<u32>(mesh.vertices.size()), tri_list, tb, tri_list.size());
    }
}

void AddExtrudedPlusMinus(ControllerMesh& mesh, const LocalFrame& frame, bool is_plus, PartId part) {
    SetPartPivot(mesh, part, frame.origin, frame.n);
    LocalFrame bf = frame;
    bf.origin = frame.Point(0.0f, 0.0f, -0.35f);
    AddSculptedBoxFramed(mesh, bf, {4.40f, 1.93f, 0.70f}, 0.5f, 0.0f, 4, 2, 2, PartId::Body, RegionId::ButtonDark);
    if (is_plus) {
        AddSculptedBoxFramed(mesh, bf, {1.93f, 4.40f, 0.70f}, 0.5f, 0.0f, 2, 4, 2, PartId::Body, RegionId::ButtonDark);
    }
    LocalFrame cf = frame;
    cf.origin = frame.Point(0.0f, 0.0f, 0.82f);
    AddSculptedBoxFramed(mesh, cf, {3.85f, 1.38f, 1.07f}, 0.45f, 0.18f, 6, 3, 2, part, RegionId::ButtonDark);
    if (is_plus) {
        AddSculptedBoxFramed(mesh, cf, {1.38f, 3.85f, 1.07f}, 0.45f, 0.18f, 3, 6, 2, part, RegionId::ButtonDark);
    }
}

void AddFingerScoopedTrigger(ControllerMesh& mesh, bool is_right, PartId part) {
    const float sx = is_right ? 1.0f : -1.0f;
    SetPartPivot(mesh, part, {sx * 46.5f, 44.5f, -7.5f}, {0.0f, 0.72f, -0.69f});
    const int u_segs = 14;
    const int v_segs = 10;
    const u32 vb = static_cast<u32>(mesh.vertices.size());
    auto& tri_list = SelectTriList(mesh, part, false);
    const size_t tb = tri_list.size();
    const AtlasTileUV tile = RegionDefaultTile(RegionId::Trigger, part);
    const int stride = v_segs + 1;

    for (int i = 0; i <= u_segs; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(u_segs);
        const float end_s = (i == 0 || i == u_segs)
            ? 0.0f
            : (0.35f + 0.65f * std::pow(std::sin(std::clamp(t, 0.02f, 0.98f) * kPi), 0.25f));
        const float cx = sx * (45.0f + 5.0f * t);
        const float cy = 44.0f - 11.5f * t;
        const float cz = -9.5f - 10.5f * std::sin(t * 0.75f * kPi) + 1.8f * t * t;
        const float hw = (15.5f - 2.2f * t) * end_s;
        const float hd = (4.8f + 1.4f * std::sin(t * kPi)) * end_s;
        for (int j = 0; j <= v_segs; ++j) {
            const float a = (static_cast<float>(j) / static_cast<float>(v_segs)) * 2.0f * kPi;
            const float ca = std::cos(a);
            const float sa = std::sin(a);
            const float scoop = (sa < 0.0f) ? (1.45f * (1.0f - ca * ca) * std::sin(t * kPi) * (-sa) * end_s) : 0.0f;
            float u = tile.u0 + 0.004f;
            float v = tile.v0 + 0.004f;
            if (sa < -0.35f && t > 0.2f && t < 0.85f) {
                u = tile.Uc() - ca * tile.HalfW() * 0.75f;
                v = tile.Vc() + (t - 0.5f) * 2.0f * tile.HalfH() * 0.70f;
            }
            AddVtx(mesh, {cx + ca * hw, cy + sa * hd * 0.35f, cz + sa * hd + scoop},
                   {ca, 0.2f, sa}, u, v, part, RegionId::Trigger, 0.90f);
        }
    }
    for (int i = 0; i < u_segs; ++i) {
        for (int j = 0; j < v_segs; ++j) {
            const u32 a = vb + static_cast<u32>(i * stride + j);
            if (i != 0) EmitTri(mesh, a, a + 1, a + stride, part, RegionId::Trigger, false);
            if (i != u_segs - 1) EmitTri(mesh, a + 1, a + stride + 1, a + stride, part, RegionId::Trigger, false);
        }
    }
    RecomputeSmoothNormals(mesh, vb, static_cast<u32>(mesh.vertices.size()), tri_list, tb, tri_list.size(), u_segs + 1, stride);
}

float EvalProBoundaryRadius(float theta) {
    const float c = std::cos(theta);
    const float s = std::sin(theta);
    const float ac = std::fabs(c);
    const float as = std::fabs(s);
    const float r_sq = 1.0f / std::pow(std::pow(ac / 72.5f, 3.35f) + std::pow(as / 36.8f, 3.35f), 1.0f / 3.35f);
    const float ds_wing = s - 0.32f;
    const float shoulder_flare = 2.6f * std::exp(-(ds_wing * ds_wing) / 0.14f) * (ac * ac);
    const float chin_arch = -4.2f * std::exp(-(c * c) / 0.14f) * SmoothStep(-0.20f, -0.92f, s);
    const float dc_flank = ac - 0.68f;
    const float flank_sweep = 3.4f * std::exp(-(dc_flank * dc_flank) / 0.08f) * SmoothStep(-0.05f, -0.65f, s);
    return r_sq + shoulder_flare + chin_arch + flank_sweep;
}

float EvalProFrontZ(float x, float y) {
    const float dy = y - kProCenterY;
    const float dist = std::hypot(x, dy);
    const float theta = (dist > 1e-4f) ? std::atan2(dy, x) : 0.0f;
    const float rho = dist / std::max(1.0f, EvalProBoundaryRadius(theta));
    const float u = std::min(rho, kProDeckChamferRho) / kProDeckChamferRho;
    const float dy_n = std::clamp(dy / 38.0f, -1.0f, 1.0f);
    const float z_deck = kProDeckCrownZ - 1.35f * (u * u) - 0.45f * (dy_n * dy_n);
    if (rho <= kProDeckChamferRho) return z_deck;
    const float t = Clamp01((rho - kProDeckChamferRho) / (1.0f - kProDeckChamferRho));
    return z_deck - (z_deck - kProSeamZ) * (1.0f - std::sqrt(std::max(0.0f, 1.0f - t * t)));
}

Vec3 EvalProFrontNormal(float x, float y) {
    constexpr float kEps = 0.25f;
    const float dz_dx = (EvalProFrontZ(x + kEps, y) - EvalProFrontZ(x - kEps, y)) / (2.0f * kEps);
    const float dz_dy = (EvalProFrontZ(x, y + kEps) - EvalProFrontZ(x, y - kEps)) / (2.0f * kEps);
    return Normalize({-dz_dx, -dz_dy, 1.0f});
}

void BakeCreviceAO(ControllerMesh& mesh) {
    const bool is_pro = (mesh.style == Core::HID::NpadStyleIndex::Fullkey ||
                         mesh.style == Core::HID::NpadStyleIndex::Fullkey2);
    const bool is_s2 = (mesh.style == Core::HID::NpadStyleIndex::Fullkey2);

    struct ContactRing { float x; float y; float r_in; float r_out; float strength; };
    const std::array<ContactRing, 12> pro_features = {{
        {-44.0f, 18.0f, 15.2f, 20.5f, 0.34f}, { 24.0f, -4.0f, 15.2f, 20.5f, 0.34f},
        {-24.0f, -4.0f, 11.5f, 18.0f, 0.28f}, { 44.0f, 28.0f,  5.8f,  9.2f, 0.26f},
        { 32.5f, 16.5f,  5.8f,  9.2f, 0.26f}, { 55.5f, 16.5f,  5.8f,  9.2f, 0.26f},
        { 44.0f,  5.0f,  5.8f,  9.2f, 0.26f}, {-18.0f, 27.5f,  3.6f,  6.5f, 0.22f},
        { 18.0f, 27.5f,  3.6f,  6.5f, 0.22f}, {-13.0f, 14.5f,  4.0f,  7.0f, 0.24f},
        { 13.0f, 14.5f,  4.5f,  7.8f, 0.24f}, {  0.0f,-18.5f,  5.5f, 16.0f, 0.20f},
    }};

    for (auto& v : mesh.vertices) {
        float ao = v.ao;
        if (is_pro && v.region == RegionId::Shell && v.normal.z > 0.35f) {
            for (const auto& f : pro_features) {
                const float d = std::hypot(v.pos.x - f.x, v.pos.y - f.y);
                if (d < f.r_out) ao *= (1.0f - f.strength * (1.0f - SmoothStep(f.r_in, f.r_out, d)));
            }
            if (is_s2) {
                const float dc = std::hypot(v.pos.x, v.pos.y - 6.5f);
                if (dc < 7.0f) ao *= (1.0f - 0.24f * (1.0f - SmoothStep(3.8f, 7.0f, dc)));
            }
            if (v.pos.y > 37.5f && std::fabs(v.pos.x) < 55.0f) {
                ao *= (1.0f - 0.22f * SmoothStep(37.5f, 43.0f, v.pos.y));
            }
        } else if (is_pro && (v.region == RegionId::LeftGrip || v.region == RegionId::RightGrip)) {
            // Crevice AO along grip-to-shell seam, bumper/trigger shoulder pockets & inner palm curve.
            const float ax = std::fabs(v.pos.x);
            if (ax < 58.0f && v.pos.y > -18.0f) {
                ao *= (1.0f - 0.30f * (1.0f - SmoothStep(44.0f, 58.0f, ax)));
            }
            if (v.pos.y > 22.0f) {
                ao *= (1.0f - 0.26f * SmoothStep(22.0f, 39.0f, v.pos.y));
            }
            if (v.normal.z < -0.15f && ax < 54.0f) {
                ao *= (1.0f - 0.18f * (1.0f - SmoothStep(40.0f, 54.0f, ax)));
            }
        }
        if (v.normal.y < -0.35f) {
            ao *= (1.0f - 0.14f * SmoothStep(-0.35f, -0.95f, v.normal.y));
        }
        v.ao = std::clamp(ao, 0.22f, 1.0f);
    }
}

void BuildProControllerMesh(ControllerMesh& mesh, bool is_switch2) {
    mesh.style = is_switch2 ? Core::HID::NpadStyleIndex::Fullkey2 : Core::HID::NpadStyleIndex::Fullkey;
    mesh.camera_base_dist = 325.0f;
    mesh.base_radius = 128.0f;

    BuildProShellMesh(mesh);

    AddSculptedBox(mesh, {0.0f, 42.2f, -0.8f}, {51.5f, 7.8f, 16.5f}, 9.5f, 1.4f,
                   14, 5, 4, PartId::Body, RegionId::TopBezel);
    // Subtle gloss-black upper port bezel chamfer strip framing USB-C & Sync button
    AddSculptedBox(mesh, {0.0f, 48.7f, -0.8f}, {25.5f, 1.35f, 7.2f}, 2.4f, 0.35f,
                   10, 3, 2, PartId::Body, RegionId::TopBezel);
    AddRecessedUsbCPort(mesh, {0.0f, 49.6f, -0.8f});
    // Authentic small recessed Sync pairing button next to USB-C port
    {
        const LocalFrame sync_f = MakeFrameFromNormal({14.5f, 48.2f, -0.8f}, {0.0f, 1.0f, 0.0f});
        AddLathe(mesh, sync_f, {
            {2.85f, 0.95f, 0.72f}, {2.75f, 1.52f, 0.95f}, {2.28f, 1.55f, 0.86f},
            {2.18f, 0.88f, 0.44f}, {0.00f, 0.88f, 0.38f},
        }, 18, PartId::Body, RegionId::TopBezel);
        AddLathe(mesh, sync_f, {
            {1.92f, 0.92f, 0.62f}, {1.88f, 1.46f, 0.90f},
            {1.42f, 1.62f, 0.98f}, {0.00f, 1.65f, 1.00f},
        }, 18, PartId::Body, RegionId::ButtonDark);
    }
    if (is_switch2) {
        const LocalFrame jf = MakeFrameFromNormal({0.0f, -24.8f, -2.5f}, {0.0f, -1.0f, 0.0f});
        AddLathe(mesh, jf, {{2.4f, -0.4f, 0.72f}, {2.3f, 0.4f, 0.96f}, {1.6f, 0.4f, 0.58f},
                            {1.5f, -1.6f, 0.25f}, {0.0f, -1.6f, 0.20f}}, 16, PartId::Body, RegionId::PortMetal);
    }

    const std::vector<Vec3> left_ctrl = {
        {-45.0f,  25.0f,   3.5f}, {-54.5f,  10.0f,   1.2f}, {-60.5f,  -8.0f,  -4.2f},
        {-64.0f, -25.0f,  -9.8f}, {-66.0f, -42.0f, -15.2f}, {-66.2f, -56.0f, -19.8f}, {-62.5f, -66.0f, -22.5f},
    };
    const std::vector<float> ctrl_rx = {20.5f, 20.6f, 19.6f, 18.2f, 16.2f, 13.2f, 9.2f};
    const std::vector<float> ctrl_rz = {18.5f, 19.0f, 18.4f, 17.4f, 15.4f, 12.6f, 8.8f};
    AddCatmullRomGrip(mesh, left_ctrl, ctrl_rx, ctrl_rz, 24, 36, 6, PartId::Body, RegionId::LeftGrip, true, false);
    std::vector<Vec3> right_ctrl = left_ctrl;
    for (auto& p : right_ctrl) p.x = -p.x;
    AddCatmullRomGrip(mesh, right_ctrl, ctrl_rx, ctrl_rz, 24, 36, 6, PartId::Body, RegionId::RightGrip, true, true);

    // 4 authentic HAC-013 deeply recessed Phillips screws seated strictly on the dark rear central shell
    const std::array<Vec3, 4> rear_screw_xy = {{
        {-32.0f,  18.5f, 0.0f}, { 32.0f,  18.5f, 0.0f},
        {-30.0f, -11.0f, 0.0f}, { 30.0f, -11.0f, 0.0f},
    }};
    for (const auto& s : rear_screw_xy) {
        const float sz = EvalProRearZ(s.x, s.y);
        const Vec3 sn = EvalProRearNormal(s.x, s.y);
        AddRearScrewPocket(mesh, {s.x, s.y, sz + 0.06f}, sn);
    }

    AddProInternalHardware(mesh, left_ctrl, ctrl_rx, ctrl_rz);
    AddCurvedBumper(mesh, false, PartId::BtnL);
    AddCurvedBumper(mesh, true, PartId::BtnR);
    AddFingerScoopedTrigger(mesh, false, PartId::BtnZL);
    AddFingerScoopedTrigger(mesh, true, PartId::BtnZR);

    AddPhotorealStickAssembly(mesh, MakeProSurfaceFrame(-44.0f, 18.0f), 14.4f, 12.1f, 9.2f,
                              PartId::StickL, RegionId::StickRingL, RegionId::StickCap, false, true);
    AddPhotorealStickAssembly(mesh, MakeProSurfaceFrame(24.0f, -4.0f), 14.4f, 12.1f, 9.2f,
                              PartId::StickR, RegionId::StickRingR, RegionId::StickCap, false, true);
    AddFilletedDPad(mesh, MakeProSurfaceFrame(-24.0f, -4.0f), 14.2f, 4.7f, 4.4f);

    struct FaceBtn { PartId id; RegionId reg; float x; float y; };
    for (const auto& b : std::array<FaceBtn, 4>{{
             {PartId::BtnX, RegionId::ButtonX, 44.0f, 28.0f},
             {PartId::BtnY, RegionId::ButtonY, 32.5f, 16.5f},
             {PartId::BtnA, RegionId::ButtonA, 55.5f, 16.5f},
             {PartId::BtnB, RegionId::ButtonB, 44.0f,  5.0f}}}) {
        AddAcrylicFaceButton(mesh, MakeProSurfaceFrame(b.x, b.y), 5.45f, 3.65f, 1.45f, b.id, b.reg, true);
    }

    AddExtrudedPlusMinus(mesh, MakeProSurfaceFrame(-18.0f, 27.5f), false, PartId::BtnMinus);
    AddExtrudedPlusMinus(mesh, MakeProSurfaceFrame( 18.0f, 27.5f), true,  PartId::BtnPlus);

    {
        const LocalFrame cf = MakeProSurfaceFrame(-13.0f, 14.5f);
        LocalFrame wf = cf;
        wf.origin = cf.Point(0.0f, 0.0f, -0.25f);
        AddSculptedBoxFramed(mesh, wf, {4.15f, 4.15f, 0.85f}, 1.05f, 0.0f, 6, 4, 2, PartId::Body, RegionId::ButtonDark);
        SetPartPivot(mesh, PartId::BtnCapture, cf.origin, cf.n);
        LocalFrame bf = cf;
        bf.origin = cf.Point(0.0f, 0.0f, 1.25f);
        AddSculptedBoxFramed(mesh, bf, {3.55f, 3.55f, 1.35f}, 0.85f, 0.22f, 6, 4, 2, PartId::BtnCapture, RegionId::ButtonDark, false, true, 1.0f, true);
    }

    {
        const LocalFrame hf = MakeProSurfaceFrame(13.0f, 14.5f);
        AddLathe(mesh, hf, {{5.15f, -0.45f, 0.72f}, {5.05f, 0.45f, 0.96f}, {4.55f, 0.92f, 1.00f},
                            {4.05f, 0.88f, 0.96f}, {3.92f, 0.10f, 0.78f}}, 28, PartId::Body, RegionId::LedHome);
        AddAcrylicFaceButton(mesh, hf, 3.85f, 2.55f, 0.58f, PartId::BtnHome, RegionId::ButtonDark, false);
    }

    if (is_switch2) {
        const LocalFrame cbf = MakeProSurfaceFrame(0.0f, 6.5f);
        LocalFrame wf = cbf;
        wf.origin = cbf.Point(0.0f, 0.0f, -0.25f);
        AddSculptedBoxFramed(mesh, wf, {4.15f, 4.15f, 0.85f}, 1.05f, 0.0f, 5, 4, 2, PartId::Body, RegionId::ButtonDark);
        SetPartPivot(mesh, PartId::BtnC, cbf.origin, cbf.n);
        LocalFrame bf = cbf;
        bf.origin = cbf.Point(0.0f, 0.0f, 1.25f);
        AddSculptedBoxFramed(mesh, bf, {3.55f, 3.55f, 1.35f}, 0.85f, 0.22f, 5, 4, 2, PartId::BtnC, RegionId::ButtonDark, false, true, 1.0f, true);

        for (int side = 0; side < 2; ++side) {
            const bool is_right = (side == 1);
            const auto& pts = is_right ? right_ctrl : left_ctrl;
            const GripSample st = EvalGripStation(pts, ctrl_rx, ctrl_rz, 0.44f);
            const float ang = is_right ? (-0.5f * kPi - 0.56f) : (-0.5f * kPi + 0.56f);
            const Vec3 surf = st.center + GripTeardropOffset(st, ang, 0.96f);
            const Vec3 n_out = Normalize(st.right * std::cos(ang) + st.fwd * std::sin(ang));
            LocalFrame pf{surf, {}, Normalize(st.tang - n_out * Dot(st.tang, n_out)) * -1.0f, n_out};
            pf.tx = Normalize(Cross(pf.ty, pf.n));
            const PartId pid = is_right ? PartId::BtnGR : PartId::BtnGL;
            SetPartPivot(mesh, pid, surf, n_out);
            LocalFrame rf = pf;
            rf.origin = pf.Point(0.0f, 0.0f, -0.5f);
            AddSculptedBoxFramed(mesh, rf, {4.5f, 10.6f, 1.2f}, 1.8f, 0.0f, 5, 6, 2, PartId::Body, RegionId::ButtonDark);
            LocalFrame kf = pf;
            kf.origin = pf.Point(0.0f, 0.0f, 0.65f);
            AddSculptedBoxFramed(mesh, kf, {3.9f, 9.8f, 1.55f}, 1.5f, 0.45f, 6, 8, 2, pid, RegionId::PaddleRear, false, true, 1.0f, true);
        }
    }

    // Recessed 4-LED light-pipe bar seated strictly inside lower flat chin deck (y = -18.5, rho <= 0.873)
    AddProPlayerLedBar(mesh, -18.5f, 6.5f);
    BakeCreviceAO(mesh);
}

} // namespace Storm3D
