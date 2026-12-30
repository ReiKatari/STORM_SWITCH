// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <vector>
#include "core/hle/service/game_fix_database.h"

namespace Core {

/// Lazily loads and returns the built-in GameFix profile database from the shared
/// JSON asset (or an optional user override in ConfigDir/game_fix_profiles.json).
const std::vector<GameFixProfile>& GetGameFixProfiles();

/// Returns true when a persisted per-game Switch 2 setting is an obsolete auto-fix
/// value that should be migrated to the updated profile recommendation.
bool ShouldMigrateStaleSwitch2Setting(const std::string& key_name,
                                      int current_value,
                                      int profile_value,
                                      bool is_switch2) noexcept;

} // namespace Core
