// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <mutex>

#include "common/common_types.h"
#include "common/compat_registry.h"
#include "common/settings.h"
#include "video_core/engines/maxwell_3d.h"

namespace VideoCommon::OotNetwork {

constexpr u64 PrepassProgramKey = 0x8475d671e6967428ULL;
constexpr u64 NetworkProgramKey = 0x42593194bb0b2b32ULL;
constexpr u64 OutputProgramKey = 0xda6df3e54c716df2ULL;

constexpr u32 OutputImageHandleOffset = 0xd0;

constexpr bool IsTonemapShader(u64 hash) noexcept {
    return hash == 0xbded5ce917183214ULL ||
           hash == 0x6cb06edf14be1d79ULL ||
           hash == 0x3ac011bd2d772994ULL;
}

template <typename Range>
constexpr bool HasTonemapShader(const Range& hashes) noexcept {
    for (const u64 hash : hashes) {
        if (IsTonemapShader(hash)) {
            return true;
        }
    }
    return false;
}

struct BypassState {
    std::mutex mutex;
    Tegra::Engines::Maxwell3D::Regs::RenderTargetConfig tonemapped{};
    std::atomic<bool> output_replaced{};
};

inline bool IsProfileActive() noexcept {
    return Settings::values.enable_oot_network_bypass ||
           Settings::values.oot_anti_aliasing.GetValue() == Settings::OotAntiAliasing::NoSharpening;
}

inline bool BypassEnabled() noexcept {
    const auto mode = Settings::values.oot_anti_aliasing.GetValue();
    if (mode == Settings::OotAntiAliasing::NoSharpening) {
        return true;
    }
    if (mode == Settings::OotAntiAliasing::Auto) {
        return Settings::values.enable_oot_network_bypass;
    }
    return false;
}

inline bool IsTargetProgram(u64 program_id) noexcept {
    return Common::Compat::HasQuirk(program_id, Common::Compat::Quirk::OotNetworkBypassTarget);
}

inline bool BypassEnabled(u64 /*program_id*/) noexcept {
    return BypassEnabled();
}

} // namespace VideoCommon::OotNetwork
