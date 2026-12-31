// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

#include "common/common_types.h"
#include "common/nx2_title_id.h"

namespace Common::SwitchPlatform {

enum class FolderHint : u8 {
    Ambiguous = 0,
    Switch1 = 1,
    Switch2 = 2,
};

struct Resolution {
    FolderHint folder_hint = FolderHint::Ambiguous;
    bool is_switch2 = false;
    bool recommended_is_switch2 = false;
    bool auto_confident = false;
    bool needs_user_prompt = false;
};

inline std::string ToLowerNormalized(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (const char ch : input) {
        if (ch == '\\') {
            out.push_back('/');
        } else {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        }
    }
    return out;
}

inline FolderHint DetectSegmentHint(std::string_view seg) {
    if (seg.empty()) {
        return FolderHint::Ambiguous;
    }
    // Check explicit Switch 2 indicators first (including common typos like "swich 2").
    if (seg.find("nintendo switch 2") != std::string_view::npos ||
        seg.find("nintendo swich 2") != std::string_view::npos ||
        seg.find("nintendo_switch_2") != std::string_view::npos ||
        seg.find("nintendo-switch-2") != std::string_view::npos ||
        seg.find("switch 2") != std::string_view::npos ||
        seg.find("swich 2") != std::string_view::npos ||
        seg.find("switch2") != std::string_view::npos ||
        seg.find("swich2") != std::string_view::npos ||
        seg.find("ounce") != std::string_view::npos ||
        seg == "ns2" || seg == "nx2" || seg == "nsw2") {
        return FolderHint::Switch2;
    }
    // Explicit Switch 1 indicators (never matching any string containing "2").
    if (seg.find("nintendo switch 1") != std::string_view::npos ||
        seg.find("nintendo swich 1") != std::string_view::npos ||
        seg.find("switch 1") != std::string_view::npos ||
        seg.find("swich 1") != std::string_view::npos ||
        seg.find("switch1") != std::string_view::npos ||
        seg.find("swich1") != std::string_view::npos ||
        seg == "ns1" || seg == "nx1" || seg == "nsw1" || seg == "hac" ||
        seg == "nintendo switch" || seg == "nintendo swich" ||
        seg == "nintendo_switch" || seg == "nintendo-switch" ||
        seg == "switch" || seg == "swich") {
        return FolderHint::Switch1;
    }
    return FolderHint::Ambiguous;
}

inline FolderHint DetectFolderPlatformHint(std::string_view path) {
    const std::string lower = ToLowerNormalized(path);
    // Strip filename so only parent folder segments decide platform affinity.
    const size_t last_slash = lower.rfind('/');
    if (last_slash == std::string::npos) {
        return FolderHint::Ambiguous;
    }
    std::string_view dir_part = std::string_view(lower).substr(0, last_slash);
    // Walk from innermost parent folder outward so nested Switch 2 subfolders win.
    while (!dir_part.empty()) {
        const size_t slash = dir_part.rfind('/');
        const std::string_view seg =
            (slash == std::string_view::npos) ? dir_part : dir_part.substr(slash + 1);
        const FolderHint hint = DetectSegmentHint(seg);
        if (hint != FolderHint::Ambiguous) {
            return hint;
        }
        if (slash == std::string_view::npos) {
            break;
        }
        dir_part = dir_part.substr(0, slash);
    }
    return FolderHint::Ambiguous;
}

/// Resolves whether a game entry should run in Nintendo Switch or Nintendo Switch 2 mode.
/// Folder hint takes priority over TitleID/metadata when the same title exists in both
/// Switch 1 and Switch 2 folders (e.g. 0400... dual-edition dumps).
inline Resolution ResolveGamePlatform(std::string_view path, u64 title_id,
                                      bool metadata_is_switch2,
                                      int saved_override = -1,
                                      bool has_duplicate_cross_platform = false) {
    Resolution res{};
    res.folder_hint = DetectFolderPlatformHint(path);
    const std::string lower = ToLowerNormalized(path);
    const bool is_nup = lower.size() >= 4 && lower.compare(lower.size() - 4, 4, ".nup") == 0;
    const bool tid_is_s2 = title_id != 0 && Common::IsSwitch2TitleId(title_id);
    res.recommended_is_switch2 = metadata_is_switch2 || tid_is_s2 || is_nup;

    if (saved_override == 0 || saved_override == 1) {
        res.is_switch2 = (saved_override == 1);
        res.auto_confident = true;
        res.needs_user_prompt = false;
        return res;
    }
    if (res.folder_hint == FolderHint::Switch2) {
        res.is_switch2 = true;
        res.auto_confident = true;
        res.needs_user_prompt = false;
        return res;
    }
    if (res.folder_hint == FolderHint::Switch1) {
        res.is_switch2 = false;
        res.auto_confident = true;
        res.needs_user_prompt = false;
        return res;
    }
    // Ambiguous folder: prompt user with a styled STORM MONOLITH dialog.
    res.is_switch2 = res.recommended_is_switch2;
    res.auto_confident = false;
    res.needs_user_prompt = (is_nup || tid_is_s2 || metadata_is_switch2 ||
                             has_duplicate_cross_platform || res.folder_hint == FolderHint::Ambiguous);
    return res;
}

} // namespace Common::SwitchPlatform
