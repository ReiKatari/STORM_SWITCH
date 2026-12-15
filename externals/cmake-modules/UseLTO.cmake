# SPDX-FileCopyrightText: Copyright 2025 crueter
# SPDX-License-Identifier: LGPL-3.0-or-later

## UseLTO ##

# Enable Interprocedural Optimization (IPO) / Link-Time Optimization (LTO).

option(ENABLE_LTO "Enable Link-Time Optimization (LTO)" OFF)
option(YUZU_USE_THIN_LTO "Use Clang ThinLTO for faster and scalable LTO" ON)

# K-01: Respect Low-CPU Build thread limit (<= 25% logical CPUs, capped at 4) for link-time codegen.
if (NOT DEFINED STORM_LTO_THREADS)
    cmake_host_system_information(RESULT _storm_host_logical_cores QUERY NUMBER_OF_LOGICAL_CORES)
    math(EXPR _storm_default_lto_threads "${_storm_host_logical_cores} / 4")
    if (_storm_default_lto_threads LESS 1)
        set(_storm_default_lto_threads 1)
    elseif (_storm_default_lto_threads GREATER 4)
        set(_storm_default_lto_threads 4)
    endif()
    set(STORM_LTO_THREADS "${_storm_default_lto_threads}" CACHE STRING
        "Maximum link-time codegen threads (Low-CPU Build: <= 25% logical CPUs, capped at 4)")
endif()

if (ENABLE_LTO)
    if (CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND YUZU_USE_THIN_LTO)
        message(STATUS "LTO: Using Clang ThinLTO (-flto=thin, jobs=${STORM_LTO_THREADS}, Release/RelWithDebInfo)")
        add_compile_options(
            $<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>>:-flto=thin>
        )
        add_link_options(
            $<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>:-flto=thin>
        )
        if (NOT APPLE)
            add_link_options(
                $<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>:-Wl,--thinlto-cache-dir=${CMAKE_BINARY_DIR}/thinlto-cache>
                $<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>:-Wl,--thinlto-jobs=${STORM_LTO_THREADS}>
            )
        endif()
        set(CMAKE_POLICY_DEFAULT_CMP0069 NEW)
    elseif (MSVC AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        # K-01: Handled in root CMakeLists.txt with /GL, /LTCG (or /LTCG:PG*), and /cgthreads:${STORM_LTO_THREADS}.
        message(STATUS "LTO: MSVC Release /GL + /LTCG (/cgthreads:${STORM_LTO_THREADS}) managed by root CMakeLists.txt")
    else()
        include(CheckIPOSupported)
        check_ipo_supported(RESULT COMPILER_SUPPORTS_LTO)
        if(NOT COMPILER_SUPPORTS_LTO)
            message(FATAL_ERROR
            "Your compiler does not support interprocedural optimization"
            " (IPO). Disable ENABLE_LTO and try again.")
        endif()
        set(CMAKE_POLICY_DEFAULT_CMP0069 NEW)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ${COMPILER_SUPPORTS_LTO})
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO ${COMPILER_SUPPORTS_LTO})
    endif()
endif()
