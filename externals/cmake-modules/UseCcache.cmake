# SPDX-FileCopyrightText: Copyright 2025 crueter
# SPDX-License-Identifier: LGPL-3.0-or-later

## UseCcache ##

# Adds an option to enable CCache and uses it if provided.
# Also does some debug info downgrading to make it easier.
# Credit to DraVee for his work on this

option(USE_CCACHE "Use ccache/sccache for compilation" ON)
set(CCACHE_PATH "sccache" CACHE STRING "Path to ccache or sccache binary")
if(USE_CCACHE)
    # On MSVC, sccache cannot cache /GL (LTCG) objects; skip launcher only when MSVC LTO is ON.
    set(_storm_skip_cache OFF)
    if(MSVC AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        if(STORM_ENABLE_MSVC_LTO OR ENABLE_LTO OR YUZU_ENABLE_PGO_GENERATE OR YUZU_ENABLE_PGO_USE)
            set(_storm_skip_cache ON)
            message(STATUS "[UseCcache] Skipping compiler cache for MSVC /GL LTO build (set -DSTORM_ENABLE_MSVC_LTO=OFF for cached fast dev builds)")
        endif()
    endif()

    if(NOT _storm_skip_cache)
        find_program(CCACHE_BINARY
            NAMES ${CCACHE_PATH} sccache ccache
            HINTS
                "$ENV{LOCALAPPDATA}/Microsoft/WinGet/Links"
                "$ENV{LOCALAPPDATA}/Microsoft/WinGet/Packages/Mozilla.sccache_Microsoft.Winget.Source_8wekyb3d8bbwe/sccache-v0.21.0-x86_64-pc-windows-msvc"
            NO_CMAKE_FIND_ROOT_PATH
        )
        if(CCACHE_BINARY)
            message(STATUS "[UseCcache] Found compiler cache at: ${CCACHE_BINARY}")
            set(CMAKE_C_COMPILER_LAUNCHER ${CCACHE_BINARY})
            set(CMAKE_CXX_COMPILER_LAUNCHER ${CCACHE_BINARY})
            if(WIN32)
                string(REPLACE "/Zi" "/Z7" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
                string(REPLACE "/Zi" "/Z7" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
                string(REPLACE "/Zi" "/Z7" CMAKE_CXX_FLAGS_RELWITHDEBINFO "${CMAKE_CXX_FLAGS_RELWITHDEBINFO}")
                string(REPLACE "/Zi" "/Z7" CMAKE_C_FLAGS_RELWITHDEBINFO "${CMAKE_C_FLAGS_RELWITHDEBINFO}")
            endif()
        else()
            message(STATUS "[UseCcache] Compiler cache '${CCACHE_PATH}' not found; continuing without cache")
        endif()
    endif()
endif()
