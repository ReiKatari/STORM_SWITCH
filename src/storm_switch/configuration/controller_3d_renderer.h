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
    LeftGrip,
    RightGrip,
    TopBezel,
    Rail,
    ButtonFace,
    ButtonA,
    ButtonB,
    ButtonX,
    ButtonY,
    ButtonZ,
    ButtonDark,
    DPad,
    StickRingL,
    StickRingR,
    StickCap,
    StickShaft,
    Trigger,
    InternalPcb,
    InternalBattery,
    InternalMotorL,
    InternalMotorR,
    ScreenGlass,
    LedHome,
    LedPlayer0,
    LedPlayer1,
    LedPlayer2,
    LedPlayer3,
    PortMetal,
    IrWindow,
    PaddleRear,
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
    float shell_roughness = 0.34f;
    float grip_roughness = 0.66f;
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
    const ControllerMesh& GetOrBuildMesh(Core::HID::NpadStyleIndex style);

    std::vector<float> z_buffer_;
    std::array<ControllerMesh, 7> mesh_cache_{};
    std::array<bool, 7> mesh_built_{};
};

} // namespace Storm3D
