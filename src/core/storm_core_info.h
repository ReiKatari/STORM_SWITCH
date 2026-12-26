// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#if defined(__has_include)
#if __has_include("storm_version_config.h")
#include "storm_version_config.h"
#endif
#endif

// K-07: Propagated from GIT-TAG by root CMakeLists.txt; fallback kept in sync by tools/storm_version_sync.py.
#ifndef STORM_SWITCH_VERSION_LITERAL
#define STORM_SWITCH_VERSION_LITERAL "20.11.0"
#endif

namespace Core::StormEngine {

inline constexpr const char* STORM_CORE_NAME = "STORM CORE";
inline constexpr const char* STORM_COMPILER_NAME = "STORM COMPILER";
inline constexpr const char* STORM_ENGINE_VERSION = STORM_SWITCH_VERSION_LITERAL;

} // namespace Core::StormEngine
