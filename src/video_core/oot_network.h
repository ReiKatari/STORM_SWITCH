// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <mutex>

#include "common/common_types.h"
#include "common/settings.h"
#include "video_core/engines/maxwell_3d.h"

namespace VideoCommon::OotNetwork {

constexpr u64 ProgramId = 0x0400486024DEC000ULL;

constexpr u64 PrepassProgramKey = 0x8475d671e6967428ULL;
constexpr u64 NetworkProgramKey = 0x42593194bb0b2b32ULL;
constexpr u64 OutputProgramKey = 0xda6df3e54c716df2ULL;

constexpr u32 OutputImageHandleOffset = 0xd0;

constexpr bool IsTonemapShader(u64 hash) {
    return hash == 0xbded5ce917183214ULL ||
           hash == 0x6cb06edf14be1d79ULL ||
           hash == 0x3ac011bd2d772994ULL;
}

struct BypassState {
    std::mutex mutex;
    Tegra::Engines::Maxwell3D::Regs::RenderTargetConfig tonemapped{};
    std::atomic<bool> output_replaced{};
};

inline bool BypassEnabled(u64 program_id) {
    return (program_id & ~0x1FFFULL) == ProgramId &&
           Settings::values.oot_anti_aliasing.GetValue() == Settings::OotAntiAliasing::NoSharpening;
}

} // namespace VideoCommon::OotNetwork
