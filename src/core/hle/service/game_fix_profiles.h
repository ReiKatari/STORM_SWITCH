// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <vector>
#include "core/hle/service/game_fix_database.h"

namespace Core {

/// Lazily loads and returns the built-in GameFix profile database from the shared
/// JSON asset (or an optional user override in ConfigDir/game_fix_profiles.json).
const std::vector<GameFixProfile>& GetGameFixProfiles();

} // namespace Core
