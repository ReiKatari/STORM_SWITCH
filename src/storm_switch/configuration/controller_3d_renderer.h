// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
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
    PartId part = PartId::Body;
    RegionId region = RegionId::Shell;
};

struct Triangle {
    u32 i0 = 0;
    u32 i1 = 0;
    u32 i2 = 0;
    PartId part = PartId::Body;
    RegionId region = RegionId::Shell;
    bool translucent = false;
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
    float shell_roughness = 0.42f;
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

    static EditionPalette GetPalette(ControllerEdition edition,
                                     Core::HID::NpadStyleIndex style);

private:
    const ControllerMesh& GetOrBuildMesh(Core::HID::NpadStyleIndex style);

    std::vector<float> z_buffer_;
    std::array<ControllerMesh, 7> mesh_cache_{};
    std::array<bool, 7> mesh_built_{};
};

} // namespace Storm3D
