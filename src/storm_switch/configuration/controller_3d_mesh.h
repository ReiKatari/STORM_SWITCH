// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <vector>

#include "storm_switch/configuration/controller_3d_renderer.h"

namespace Storm3D {

struct LocalFrame {
    Vec3 origin{};
    Vec3 tx{1.0f, 0.0f, 0.0f};
    Vec3 ty{0.0f, 1.0f, 0.0f};
    Vec3 n{0.0f, 0.0f, 1.0f};

    Vec3 Point(float lx, float ly, float lz) const;
    Vec3 Dir(float lx, float ly, float lz) const;
};

struct LathePt {
    float r = 0.0f;
    float z = 0.0f;
    float ao = 1.0f;
    bool map_planar = false;
    float uv_radius = 1.0f;
};

// Shared CAD primitives & normal utilities (used across Pro, Joy-Con, Handheld, GameCube)
LocalFrame MakeFrameFromNormal(const Vec3& origin, const Vec3& normal,
                               const Vec3& ref_x = {1.0f, 0.0f, 0.0f});
void SetPartPivot(ControllerMesh& mesh, PartId id, const Vec3& pivot, const Vec3& n);

void AddLathe(ControllerMesh& mesh, const LocalFrame& frame,
              const std::vector<LathePt>& profile, int segs,
              PartId part, RegionId region, bool translucent = false,
              bool oct_gate = false, bool conform_pro_outer = false,
              float knurl_amp = 0.0f, int knurl_freq = 0,
              float cardinal_notch_depth = 0.0f, int notch_ring_idx = -1);

void AddSculptedBoxFramed(ControllerMesh& mesh, const LocalFrame& frame, Vec3 half_ext,
                          float corner_r, float dome_z, int seg_w, int seg_h, int seg_d,
                          PartId part, RegionId region, bool translucent = false,
                          bool front_only_dome = false, float taper_bottom = 1.0f,
                          bool apply_legend_uv = false);

void AddSculptedBox(ControllerMesh& mesh, Vec3 center, Vec3 half_ext, float corner_r,
                    float dome_z, int seg_w, int seg_h, int seg_d,
                    PartId part, RegionId region, bool translucent = false,
                    bool front_only_dome = false, float taper_bottom = 1.0f,
                    bool apply_legend_uv = false);

void AddCatmullRomGrip(ControllerMesh& mesh, const std::vector<Vec3>& ctrl_pts,
                       const std::vector<float>& ctrl_rx, const std::vector<float>& ctrl_rz,
                       int stations, int radial_segs, int cap_rings,
                       PartId part, RegionId region, bool add_parting_groove, bool is_right);

void AddPhotorealStickAssembly(ControllerMesh& mesh, const LocalFrame& deck_frame,
                               float socket_r, float cap_r, float shaft_len,
                               PartId part, RegionId ring_region, RegionId cap_region,
                               bool oct_gate, bool conform_pro_deck);

void AddAcrylicFaceButton(ControllerMesh& mesh, const LocalFrame& frame,
                          float radius, float height, float dome_h,
                          PartId part, RegionId region, bool add_bezel);

void AddFilletedDPad(ControllerMesh& mesh, const LocalFrame& frame,
                     float arm_len, float arm_w, float height);

void AddExtrudedPlusMinus(ControllerMesh& mesh, const LocalFrame& frame,
                          bool is_plus, PartId part);

void AddFingerScoopedTrigger(ControllerMesh& mesh, bool is_right, PartId part);

// Exact analytical Pro Controller front deck surface queries (flush +/-0.05 mm seating)
float EvalProBoundaryRadius(float theta);
float EvalProFrontZ(float x, float y);
Vec3 EvalProFrontNormal(float x, float y);

// High-detail CAD Pro Controller mesh builder (~20k-26k static VBO tris) + crevice AO baker
void BuildProControllerMesh(ControllerMesh& mesh, bool is_switch2);
void BakeCreviceAO(ControllerMesh& mesh);

} // namespace Storm3D
