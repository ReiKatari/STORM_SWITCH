// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include <QColor>
#include <QImage>
#include <QString>

#include "common/common_types.h"
#include "common/vector_math.h"
#include "hid_core/hid_types.h"

namespace Storm3D {

enum class ControllerEdition : u32 {
    ClassicBlack = 0,
    Splatoon2,
    Xenoblade2,
    SmashBrosUltimate,
    MonsterHunterRise,
    MonsterHunterSunbreak,
    Splatoon3,
    ZeldaTotk,
    JoyConNeonRedBlue,
    JoyConGray,
    OLEDWhite,
    AnimalCrossing,
    ZeldaSkywardSword,
    MarioRed,
    PokemonScarletViolet,
    NeonPurpleOrange,
    PastelPinkYellow,
    PastelPurpleGreen,
    FortniteWildcat,
    PikachuEevee,
    Switch2Official,
    GameCubeIndigo,
    GameCubeJetBlack,
    GameCubePlatinum,
    GameCubeSpiceOrange,
    GameCubeEmerald,
    Count
};

struct ControllerAnimState {
    // 0.0 (released) .. 1.0 (fully pressed)
    float a = 0.0f;
    float b = 0.0f;
    float x = 0.0f;
    float y = 0.0f;
    float l = 0.0f;
    float r = 0.0f;
    float zl = 0.0f;
    float zr = 0.0f;
    float plus = 0.0f;
    float minus = 0.0f;
    float home = 0.0f;
    float capture = 0.0f;
    float c_btn = 0.0f;
    float gl = 0.0f;
    float gr = 0.0f;
    float sl = 0.0f;
    float sr = 0.0f;
    float d_up = 0.0f;
    float d_down = 0.0f;
    float d_left = 0.0f;
    float d_right = 0.0f;
    float l_stick_click = 0.0f;
    float r_stick_click = 0.0f;

    // -1.0 .. +1.0 (right = +x, up = +y)
    float l_stick_x = 0.0f;
    float l_stick_y = 0.0f;
    float r_stick_x = 0.0f;
    float r_stick_y = 0.0f;

    // Rumble 0.0 .. 1.0
    float rumble_left = 0.0f;
    float rumble_right = 0.0f;
    float rumble_phase = 0.0f;

    // Mapping highlight mask (index matches Settings::NativeButton)
    int mapping_highlight_button = -1;
    int mapping_highlight_stick = -1;
    float mapping_pulse = 0.0f;

    // Status
    bool is_connected = true;
    bool is_charging = false;
    u8 player_led_mask = 0x01; // bits 0..3
    float battery_level = 1.0f;
    Common::Vec3f gyro_euler{};
    bool apply_gyro_tilt = false;

    bool NearlyEquals(const ControllerAnimState& o, float eps = 0.0005f) const {
        auto eq = [eps](float lhs, float rhs) { return std::fabs(lhs - rhs) <= eps; };
        return eq(a, o.a) && eq(b, o.b) && eq(x, o.x) && eq(y, o.y) &&
               eq(l, o.l) && eq(r, o.r) && eq(zl, o.zl) && eq(zr, o.zr) &&
               eq(plus, o.plus) && eq(minus, o.minus) && eq(home, o.home) &&
               eq(capture, o.capture) && eq(c_btn, o.c_btn) && eq(gl, o.gl) &&
               eq(gr, o.gr) && eq(sl, o.sl) && eq(sr, o.sr) &&
               eq(d_up, o.d_up) && eq(d_down, o.d_down) &&
               eq(d_left, o.d_left) && eq(d_right, o.d_right) &&
               eq(l_stick_click, o.l_stick_click) && eq(r_stick_click, o.r_stick_click) &&
               eq(l_stick_x, o.l_stick_x) && eq(l_stick_y, o.l_stick_y) &&
               eq(r_stick_x, o.r_stick_x) && eq(r_stick_y, o.r_stick_y) &&
               eq(rumble_left, o.rumble_left) && eq(rumble_right, o.rumble_right) &&
               eq(rumble_phase, o.rumble_phase) &&
               mapping_highlight_button == o.mapping_highlight_button &&
               mapping_highlight_stick == o.mapping_highlight_stick &&
               eq(mapping_pulse, o.mapping_pulse) &&
               is_connected == o.is_connected &&
               is_charging == o.is_charging &&
               player_led_mask == o.player_led_mask &&
               eq(battery_level, o.battery_level) &&
               apply_gyro_tilt == o.apply_gyro_tilt &&
               (!apply_gyro_tilt ||
                (eq(gyro_euler.x, o.gyro_euler.x) &&
                 eq(gyro_euler.y, o.gyro_euler.y) &&
                 eq(gyro_euler.z, o.gyro_euler.z)));
    }
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Mat3 {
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

enum class PartId : u8 {
    Body = 0,
    BtnA,
    BtnB,
    BtnX,
    BtnY,
    BtnL,
    BtnR,
    BtnZL,
    BtnZR,
    BtnPlus,
    BtnMinus,
    BtnHome,
    BtnCapture,
    BtnC,
    BtnGL,
    BtnGR,
    BtnSL,
    BtnSR,
    DPad,
    StickL,
    StickR,
    Internal,
    MotorL,
    MotorR,
    Count
};

enum class RegionId : u8 {
    Shell = 0,
    LeftGrip = 1,
    RightGrip = 2,
    TopBezel = 3,
    Rail = 4,
    ButtonFace = 5,
    ButtonA = 6,
    ButtonB = 7,
    ButtonX = 8,
    ButtonY = 9,
    ButtonZ = 10,
    ButtonDark = 11,
    DPad = 12,
    StickRingL = 13,
    StickRingR = 14,
    StickCap = 15,
    StickShaft = 16,
    Trigger = 17,
    InternalPcb = 18,
    InternalBattery = 19,
    InternalMotorL = 20,
    InternalMotorR = 21,
    ScreenGlass = 22,
    LedHome = 23,
    LedPlayer0 = 24,
    LedPlayer1 = 25,
    LedPlayer2 = 26,
    LedPlayer3 = 27,
    PortMetal = 28,
    IrWindow = 29,
    PaddleRear = 30,
    InternalRib = 31,
    InternalBrass = 32,
};

struct Vertex {
    Vec3 pos{};
    Vec3 normal{};
    Vec3 tangent{};
    float u = 0.0f;
    float v = 0.0f;
    PartId part = PartId::Body;
    RegionId region = RegionId::Shell;
    float ao = 1.0f;
};

struct Triangle {
    u32 i0 = 0;
    u32 i1 = 0;
    u32 i2 = 0;
    PartId part = PartId::Body;
    RegionId region = RegionId::Shell;
    bool translucent = false;
};

struct PartTransform {
    Mat3 rot = Mat3::Identity();
    Vec3 pivot{};
    Vec3 translate{};
    bool identity = true;
};

struct ControllerMesh {
    std::vector<Vertex> vertices;
    std::vector<Triangle> opaque_tris;
    std::vector<Triangle> internal_tris;
    std::vector<Triangle> translucent_tris;
    std::array<Vec3, static_cast<size_t>(PartId::Count)> pivots{};
    std::array<Vec3, static_cast<size_t>(PartId::Count)> normals{};
    float camera_base_dist = 330.0f;
    float base_radius = 120.0f;
    Core::HID::NpadStyleIndex style = Core::HID::NpadStyleIndex::Fullkey;
};

struct EditionPalette {
    Vec3 shell{};
    Vec3 left_grip{};
    Vec3 right_grip{};
    Vec3 top_bezel{};
    Vec3 rail{};
    Vec3 btn_face{};
    Vec3 btn_a{};
    Vec3 btn_b{};
    Vec3 btn_x{};
    Vec3 btn_y{};
    Vec3 btn_z{};
    Vec3 btn_dark{};
    Vec3 dpad{};
    Vec3 stick_ring_l{};
    Vec3 stick_ring_r{};
    Vec3 stick_cap{};
    Vec3 stick_shaft{};
    Vec3 trigger{};
    Vec3 accent_primary{};
    Vec3 accent_secondary{};
    Vec3 home_led{};
    float shell_opacity = 1.0f;
    float shell_roughness = 0.30f;
    float grip_roughness = 0.68f;
    float shell_metallic = 0.04f;
    bool translucent_shell = false;
    bool glossy_body = false;
    int decal_style = 0;
};

class Controller3DRenderer {
public:
    Controller3DRenderer();

    void Render(QImage& target,
                Core::HID::NpadStyleIndex style,
                ControllerEdition edition,
                float rot_x_deg,
                float rot_y_deg,
                float zoom,
                const ControllerAnimState& anim);

    const ControllerMesh& GetMesh(Core::HID::NpadStyleIndex style);

    static EditionPalette GetPalette(ControllerEdition edition,
                                     Core::HID::NpadStyleIndex style);

    static void ComputePartTransforms(
        const ControllerMesh& mesh, const ControllerAnimState& anim,
        std::array<PartTransform, static_cast<size_t>(PartId::Count)>& out_tf);

    static float PartPressedAmount(PartId part, const ControllerAnimState& anim);
    static bool IsPartMappingHighlighted(PartId part, const ControllerAnimState& anim);
    static bool IsSwitch2Style(Core::HID::NpadStyleIndex style);
    static size_t StyleToCacheSlot(Core::HID::NpadStyleIndex style);

private:
    struct XformedVtx {
        Vec3 cam_pos{};
        Vec3 cam_n{};
        float u = 0.0f;
        float v = 0.0f;
        float ao = 1.0f;
        float sx = 0.0f;
        float sy = 0.0f;
        float depth = 0.0f;
    };

    const ControllerMesh& GetOrBuildMesh(Core::HID::NpadStyleIndex style);

    std::vector<float> z_buffer_;
    std::vector<XformedVtx> xformed_verts_;
    std::array<ControllerMesh, 7> mesh_cache_{};
    std::array<bool, 7> mesh_built_{};
};

} // namespace Storm3D
