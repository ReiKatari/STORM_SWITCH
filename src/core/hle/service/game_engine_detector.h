// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cctype>
#include <string>
#include <string_view>
#include "common/common_types.h"

namespace Core {

enum class GameEngineKind : u32 {
    Unknown = 0,
    UnrealEngine = 1,
    MonolithSoft = 2,
    NintendoEPD = 3,
    AnvilUbisoft = 4,
    TTGames = 5,
    Unity = 6,
};

[[nodiscard]] inline GameEngineKind DetectEngineForTitle(u64 title_id,
                                                         std::string_view title_name) noexcept {
    switch (title_id) {
    case 0x0100FF500E34A000ULL: // Xenoblade Chronicles: Definitive Edition
    case 0x0100E95004038000ULL: // Xenoblade Chronicles 2
    case 0x010074F013262000ULL: // Xenoblade Chronicles 3
    case 0x0100453019AA8000ULL: // Xenoblade Chronicles X: Definitive Edition
        return GameEngineKind::MonolithSoft;
    case 0x01007EF00011E000ULL: // Zelda: BotW
    case 0x0100F2C0115B6000ULL: // Zelda: TotK
    case 0x0400C3F00006E000ULL: // Mario Kart World
    case 0x0400C3F00895E000ULL:
        return GameEngineKind::NintendoEPD;
    case 0x010092A0172E4000ULL: // It Takes Two
    case 0x0100F2200C984000ULL: // Mortal Kombat 11
    case 0x0100670014481000ULL: // Mortal Kombat 1
        return GameEngineKind::UnrealEngine;
    case 0x010044700DEB0000ULL: // Assassin's Creed: The Rebel Collection
        return GameEngineKind::AnvilUbisoft;
    default:
        break;
    }

    auto contains_icase = [title_name](std::string_view needle) noexcept -> bool {
        if (needle.empty() || title_name.size() < needle.size()) {
            return false;
        }
        for (size_t i = 0; i + needle.size() <= title_name.size(); ++i) {
            bool match = true;
            for (size_t j = 0; j < needle.size(); ++j) {
                const auto a = static_cast<unsigned char>(title_name[i + j]);
                const auto b = static_cast<unsigned char>(needle[j]);
                if (std::tolower(a) != std::tolower(b)) {
                    match = false;
                    break;
                }
            }
            if (match) {
                return true;
            }
        }
        return false;
    };

    if (contains_icase("xenoblade")) {
        return GameEngineKind::MonolithSoft;
    }
    if (contains_icase("assassin") && contains_icase("creed")) {
        return GameEngineKind::AnvilUbisoft;
    }
    if (contains_icase("lego") && contains_icase("star wars")) {
        return GameEngineKind::TTGames;
    }
    if (contains_icase("mortal kombat") || contains_icase("it takes two")) {
        return GameEngineKind::UnrealEngine;
    }
    if (contains_icase("zelda") || contains_icase("mario")) {
        return GameEngineKind::NintendoEPD;
    }
    return GameEngineKind::Unknown;
}

[[nodiscard]] inline const char* EngineLabel(GameEngineKind kind) noexcept {
    switch (kind) {
    case GameEngineKind::UnrealEngine:
        return "Unreal Engine";
    case GameEngineKind::MonolithSoft:
        return "Monolith Soft";
    case GameEngineKind::NintendoEPD:
        return "Nintendo EPD";
    case GameEngineKind::AnvilUbisoft:
        return "Ubisoft Anvil";
    case GameEngineKind::TTGames:
        return "TT Engine";
    case GameEngineKind::Unity:
        return "Unity";
    default:
        return "Standard";
    }
}

} // namespace Core
