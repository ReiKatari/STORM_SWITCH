// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

#include "common/common_types.h"

namespace Common::CheatBundle {

struct ExtractedStats {
    size_t build_id_files_written{};
    size_t cheats_added{};
};

/// Returns the first accessible path to cheats_bundle.szb, or empty if not bundled.
[[nodiscard]] std::filesystem::path FindBundlePath();

/// Extracts all bundled cheats for the given Title ID (plus Switch 1 fallback for 0400* Switch 2
/// titles) into out_dir as <BUILD_ID>.txt files without removing existing user cheats.
ExtractedStats ExtractForTitle(u64 title_id, const std::filesystem::path& out_dir);

/// Returns true if the bundle contains at least one cheat entry for title_id (or 0100* fallback).
[[nodiscard]] bool HasCheatsForTitle(u64 title_id);

/// Reads raw UTF-8 payload for a single Title ID from cheats_bundle.szb (empty if absent).
[[nodiscard]] std::string ReadRawPayloadForTitle(u64 title_id);

} // namespace Common::CheatBundle
