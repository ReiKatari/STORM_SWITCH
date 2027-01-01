// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <unordered_map>

#include <QImage>

#include "storm_switch/configuration/controller_3d_renderer.h"

namespace Storm3D {

struct AtlasTileUV {
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 1.0f;
    float v1 = 1.0f;

    constexpr float Uc() const { return (u0 + u1) * 0.5f; }
    constexpr float Vc() const { return (v0 + v1) * 0.5f; }
    constexpr float HalfW() const { return (u1 - u0) * 0.5f; }
    constexpr float HalfH() const { return (v1 - v0) * 0.5f; }
};

namespace AtlasLayout {
constexpr int kSize = 2048;

// Quadrant 0: Front Shell Artwork
constexpr AtlasTileUV kShellFront{0.02f, 0.02f, 0.48f, 0.48f};

// Quadrant 1: Grips, Rear Shell, Top Bezel, Triggers, Dark Buttons, IR
constexpr AtlasTileUV kLeftGrip{0.52f, 0.02f, 0.73f, 0.23f};
constexpr AtlasTileUV kRightGrip{0.77f, 0.02f, 0.98f, 0.23f};
constexpr AtlasTileUV kShellRear{0.52f, 0.27f, 0.73f, 0.48f};
constexpr AtlasTileUV kTopBezel{0.77f, 0.27f, 0.87f, 0.37f};
constexpr AtlasTileUV kTrigger{0.89f, 0.27f, 0.98f, 0.37f};
constexpr AtlasTileUV kButtonDark{0.77f, 0.39f, 0.87f, 0.48f};
constexpr AtlasTileUV kIrWindow{0.89f, 0.39f, 0.98f, 0.48f};

// Quadrant 2: 4x4 Double-Shot Molded Button Legend Grid [0..0.5, 0.5..1.0]
enum ButtonCell : int {
    CellA = 0,
    CellB = 1,
    CellX = 2,
    CellY = 3,
    CellPlus = 4,
    CellMinus = 5,
    CellL = 6,
    CellR = 7,
    CellZL = 8,
    CellZR = 9,
    CellC = 10,
    CellGL = 11,
    CellGR = 12,
    CellHome = 13,
    CellCapture = 14,
    CellDPad = 15,
};

constexpr AtlasTileUV ButtonCellUV(int cell_idx) {
    const int col = cell_idx & 3;
    const int row = (cell_idx >> 2) & 3;
    const float x0 = col * 0.125f + 0.012f;
    const float y0 = 0.5f + row * 0.125f + 0.012f;
    return {x0, y0, x0 + 0.101f, y0 + 0.101f};
}

// Quadrant 3: Internal Hardware, Stick Cap, Screen, Rings, Metal
constexpr AtlasTileUV kInternalPcb{0.52f, 0.52f, 0.72f, 0.72f};
constexpr AtlasTileUV kInternalBattery{0.76f, 0.52f, 0.98f, 0.63f};
constexpr AtlasTileUV kScreenGlass{0.76f, 0.65f, 0.98f, 0.73f};
constexpr AtlasTileUV kStickCap{0.52f, 0.76f, 0.72f, 0.96f};
constexpr AtlasTileUV kStickRingL{0.76f, 0.76f, 0.85f, 0.85f};
constexpr AtlasTileUV kStickRingR{0.87f, 0.76f, 0.98f, 0.85f};
constexpr AtlasTileUV kButtonZ{0.76f, 0.87f, 0.85f, 0.98f};
constexpr AtlasTileUV kMetalBrushed{0.87f, 0.87f, 0.98f, 0.98f};
} // namespace AtlasLayout

struct ControllerAtlas {
    QImage albedo;   // 2048x2048 Format_RGBA8888 (sRGB)
    QImage normal;   // Lightweight 2x2 flat neutral tangent normal (micro-grain is procedural in GLSL)
    QImage material; // 2048x2048 Format_RGBA8888 (R=roughness, G=metallic, B=clearcoat, A=AO)
    u64 revision = 0;
};

class Controller3DAtlasCache {
public:
    static Controller3DAtlasCache& Instance();

    std::shared_ptr<const ControllerAtlas> GetOrBuild(ControllerEdition edition,
                                                      Core::HID::NpadStyleIndex style);

private:
    Controller3DAtlasCache() = default;

    static constexpr std::size_t kMaxCacheEntries = 4;

    struct CacheEntry {
        std::shared_ptr<const ControllerAtlas> atlas;
        std::list<u64>::iterator lru_it;
    };

    std::list<u64> lru_order_;
    std::unordered_map<u64, CacheEntry> cache_;
    u64 next_revision_ = 1;
};

} // namespace Storm3D
