# SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
# SPDX-License-Identifier: GPL-3.0-or-later

# SPDX-FileCopyrightText: 2018 yuzu Emulator Project
# SPDX-License-Identifier: GPL-2.0-or-later

add_executable(tests
    common/bit_field.cpp
    common/cityhash.cpp
    common/container_hash.cpp
    common/fibers.cpp
    common/host_memory.cpp
    common/param_package.cpp
    common/range_map.cpp
    common/ring_buffer.cpp
    common/scratch_buffer.cpp
    common/undefined_fix.cpp
    common/unique_function.cpp
    core/core_timing.cpp
    core/eden_pack_and_cheats.cpp
    core/program_metadata.cpp
    core/native_gpu_characteristics.cpp
    core/graphics_supervisor.cpp
    core/storm_tier2_rewrite.cpp
    core/stub_telemetry.cpp
    core/internal_network/network.cpp
    video_core/constant_propagation_pseudo_ops.cpp
    video_core/native_semaphore.cpp
    video_core/native_shader.cpp
    video_core/native_swizzle.cpp
    video_core/image_overlap.cpp
    video_core/pending_download.cpp
    video_core/memory_tracker.cpp
    video_core/storm_nextgen_arch.cpp
    video_core/syncpoint_actions.cpp
    core/qt_software_keyboard.cpp
    video_core/vk_texture_cache.cpp
    input_common/calibration_configuration_job.cpp
)

create_target_directory_groups(tests)

target_link_libraries(tests PRIVATE common core input_common video_core)
target_link_libraries(tests PRIVATE ${PLATFORM_LIBRARIES} Catch2::Catch2WithMain Threads::Threads)

add_test(NAME tests COMMAND tests)

# needed for vma
if (NOT MSVC)
    target_compile_options(tests PRIVATE
        $<$<COMPILE_LANGUAGE:C,CXX>:-Wno-conversion>
        $<$<COMPILE_LANGUAGE:C,CXX>:-Wno-unused-variable>
        $<$<COMPILE_LANGUAGE:C,CXX>:-Wno-unused-parameter>
        $<$<COMPILE_LANGUAGE:C,CXX>:-Wno-missing-field-initializers>)
endif()
