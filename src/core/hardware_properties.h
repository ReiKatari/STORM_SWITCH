// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <tuple>

#include "common/bit_util.h"
#include "common/common_types.h"

namespace Core {

namespace Hardware {

constexpr u64 BASE_CLOCK_RATE = 1'020'000'000;          // Switch 1 T210 A57 CPU Frequency = 1020 MHz
constexpr u64 SWITCH2_BASE_CLOCK_RATE = 1'101'000'000;  // Switch 2 T239 A78C CPU Frequency = 1101 MHz
constexpr u64 CNTFREQ = 19'200'000;                     // Switch 1 CNTPCT_EL0 Frequency = 19.2 MHz
constexpr u64 SWITCH2_CNTFREQ = 31'250'000;             // Switch 2 CNTPCT_EL0 Frequency = 31.25 MHz
constexpr u32 SWITCH1_CPU_CORES = 4;                    // Switch 1 physical CPU core count
constexpr u32 SWITCH2_GAME_CPU_CORES = 6;               // Switch 2 game-usable Cortex-A78C cores (0..5)
constexpr u32 SWITCH2_CPU_CORES = 8;                    // Switch 2 total physical Cortex-A78C cores (0..7)
constexpr u32 MAX_CPU_CORES = SWITCH2_CPU_CORES;        // Max physical cores supported by kernel arrays
constexpr u32 NUM_CPU_CORES = MAX_CPU_CORES;            // Sync with dynarmic exclusive_monitor.h (MAX_NUM_CPU_CORES)

// Virtual to Physical core map (Switch 1 - 4 physical cores).
constexpr std::array<s32, Common::BitSize<u64>()> VirtualToPhysicalCoreMap{
    0, 1, 2, 3, 2, 3, 1, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3,
    1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 3,
};

// Virtual to Physical core map (Switch 2 T239 - 6 game cores 0..5 + 2 OS cores 6..7).
constexpr std::array<s32, Common::BitSize<u64>()> Switch2VirtualToPhysicalCoreMap{
    0, 1, 2, 3, 4, 5, 6, 7, 0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5,
    0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5, 4, 5,
};

static constexpr inline s32 VirtualToPhysicalCore(s32 virt_core, bool is_switch2) {
    const auto idx = static_cast<size_t>(virt_core);
    return is_switch2 ? Switch2VirtualToPhysicalCoreMap[idx] : VirtualToPhysicalCoreMap[idx];
}

static constexpr inline size_t NumVirtualCores = Common::BitSize<u64>();

static constexpr inline u64 VirtualCoreMask = [] {
    u64 mask = 0;
    for (size_t i = 0; i < NumVirtualCores; ++i) {
        mask |= (UINT64_C(1) << i);
    }
    return mask;
}();

static constexpr inline u64 ConvertVirtualCoreMaskToPhysical(u64 v_core_mask, bool is_switch2 = false) {
    u64 p_core_mask = 0;
    while (v_core_mask != 0) {
        const u64 next = std::countr_zero(v_core_mask);
        v_core_mask &= ~(static_cast<u64>(1) << next);
        p_core_mask |= (static_cast<u64>(1) << VirtualToPhysicalCore(static_cast<s32>(next), is_switch2));
    }
    return p_core_mask;
}

// Cortex-A57 supports 4 memory watchpoints
constexpr u64 NUM_WATCHPOINTS = 4;

} // namespace Hardware

} // namespace Core
