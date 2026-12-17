// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/common_types.h"

namespace Common {

constexpr u8 PLATFORM_FLAG_NONE = 0U;
constexpr u8 PLATFORM_FLAG_NATIVE_SWITCH2 = 1U << 0;
constexpr u8 PLATFORM_FLAG_SWITCH2_EDITION = 1U << 1;

constexpr bool IsSwitch2TitleId(u64 title_id) noexcept {
    return (title_id >> 48) == 0x0400ULL;
}

constexpr u64 GetBaseProgramId(u64 title_id) noexcept {
    return title_id & ~0x1FFFULL;
}

constexpr bool IsSwitch2UpgradeAddOnId(u64 base_program_id, u64 candidate_id) noexcept {
    if (!IsSwitch2TitleId(candidate_id) || candidate_id == base_program_id) {
        return false;
    }
    const u64 base_low = base_program_id & 0x0000FFFFFFFFE000ULL;
    const u64 cand_low = candidate_id & 0x0000FFFFFFFFE000ULL;
    return base_low != 0ULL && base_low == cand_low;
}

constexpr bool IsSwitch2PlatformFlags(u8 flags) noexcept {
    return (flags & (PLATFORM_FLAG_NATIVE_SWITCH2 | PLATFORM_FLAG_SWITCH2_EDITION)) != 0U;
}

} // namespace Common
