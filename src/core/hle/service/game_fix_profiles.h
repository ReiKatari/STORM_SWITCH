// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>
#include <string>
#include <vector>
#include "core/hle/service/game_fix_database.h"

namespace Core {

/// Returns the built-in GameFix profile database (binary SGFP registry first, JSON fallback).
const std::vector<GameFixProfile>& GetGameFixProfiles();

/// O(log N) binary lookup by TitleID via external mmap'd or embedded SGFP v1 registry.
std::optional<GameFixProfile> FindGameFixProfileFast(u64 title_id);

/// Returns true when a persisted per-game Switch 2 setting is an obsolete auto-fix
/// value that should be migrated to the updated profile recommendation.
bool ShouldMigrateStaleSwitch2Setting(const std::string& key_name,
                                      int current_value,
                                      int profile_value,
                                      bool is_switch2) noexcept;

} // namespace Core
