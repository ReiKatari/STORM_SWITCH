// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string_view>

#include "common/common_types.h"

namespace Common::Compat {

inline constexpr u64 kBaseTitleIdMask = ~0x1FFFULL;

struct ProfileEntry {
    u64 base_title_id;
    u64 quirk_mask;
    std::string_view name;
};

#include "common/compat_registry_data.inc"

[[nodiscard]] constexpr u64 ToBaseTitleId(u64 title_id) noexcept {
    return title_id & kBaseTitleIdMask;
}

[[nodiscard]] constexpr u64 GetQuirkMask(u64 title_id) noexcept {
    if (title_id == 0) {
        return 0ULL;
    }
    const u64 base_tid = ToBaseTitleId(title_id);
    std::size_t lo = 0;
    std::size_t hi = kCompatRegistryEntries.size();
    while (lo < hi) {
        const std::size_t mid = lo + (hi - lo) / 2;
        const u64 mid_tid = kCompatRegistryEntries[mid].base_title_id;
        if (mid_tid < base_tid) {
            lo = mid + 1;
        } else if (mid_tid > base_tid) {
            hi = mid;
        } else {
            return kCompatRegistryEntries[mid].quirk_mask;
        }
    }
    return 0ULL;
}

[[nodiscard]] constexpr bool HasQuirk(u64 title_id, Quirk quirk) noexcept {
    return (GetQuirkMask(title_id) & static_cast<u64>(quirk)) != 0ULL;
}

[[nodiscard]] constexpr bool HasAnyQuirk(u64 title_id, u64 mask) noexcept {
    return (GetQuirkMask(title_id) & mask) != 0ULL;
}

[[nodiscard]] constexpr std::string_view GetProfileName(u64 title_id) noexcept {
    if (title_id == 0) {
        return {};
    }
    const u64 base_tid = ToBaseTitleId(title_id);
    std::size_t lo = 0;
    std::size_t hi = kCompatRegistryEntries.size();
    while (lo < hi) {
        const std::size_t mid = lo + (hi - lo) / 2;
        const u64 mid_tid = kCompatRegistryEntries[mid].base_title_id;
        if (mid_tid < base_tid) {
            lo = mid + 1;
        } else if (mid_tid > base_tid) {
            hi = mid;
        } else {
            return kCompatRegistryEntries[mid].name;
        }
    }
    return {};
}

[[nodiscard]] constexpr std::span<const ProfileEntry> AllEntries() noexcept {
    return kCompatRegistryEntries;
}

// Extracts a Switch 1 (0100...) or Switch 2 (0400...) base Title ID from a filename/hint string
// when a 13-to-16 hex digit program ID token is embedded in the text, avoiding hardcoded IDs.
[[nodiscard]] constexpr u64 ExtractBaseTitleIdFromHint(std::string_view hint) noexcept {
    auto hex_val = [](char ch) noexcept -> int {
        if (ch >= '0' && ch <= '9') {
            return ch - '0';
        }
        if (ch >= 'a' && ch <= 'f') {
            return 10 + (ch - 'a');
        }
        if (ch >= 'A' && ch <= 'F') {
            return 10 + (ch - 'A');
        }
        return -1;
    };

    if (hint.size() < 13) {
        return 0ULL;
    }
    for (std::size_t i = 0; i + 13 <= hint.size(); ++i) {
        if (hint[i] != '0' || (hint[i + 1] != '1' && hint[i + 1] != '4') ||
            hint[i + 2] != '0' || hint[i + 3] != '0') {
            continue;
        }
        if (i > 0 && hex_val(hint[i - 1]) >= 0) {
            continue;
        }
        u64 value = 0ULL;
        bool valid = true;
        for (std::size_t j = 0; j < 13; ++j) {
            const int d = hex_val(hint[i + j]);
            if (d < 0) {
                valid = false;
                break;
            }
            value = (value << 4) | static_cast<u64>(d);
        }
        if (!valid) {
            continue;
        }
        return (value << 12) & kBaseTitleIdMask;
    }
    return 0ULL;
}

} // namespace Common::Compat
