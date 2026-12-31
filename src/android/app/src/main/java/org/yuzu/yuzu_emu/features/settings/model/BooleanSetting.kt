// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package org.yuzu.yuzu_emu.features.settings.model

import org.yuzu.yuzu_emu.utils.NativeConfig

enum class BooleanSetting(override val key: String) : AbstractBooleanSetting {
    AUDIO_MUTED("audio_muted"),
    FASTMEM("cpuopt_fastmem"),
    FASTMEM_EXCLUSIVES("cpuopt_fastmem_exclusives"),
    CORE_SYNC_CORE_SPEED("sync_core_speed"),
    RENDERER_USE_SPEED_LIMIT("use_speed_limit"),
    USE_CUSTOM_CPU_TICKS("use_custom_cpu_ticks"),
    SKIP_CPU_INNER_INVALIDATION("skip_cpu_inner_invalidation"),
    FIX_BLOOM_EFFECTS("fix_bloom_effects"),
    EMULATE_BGR565("emulate_bgr565"),
    RESCALE_HACK("rescale_hack"),
    CPUOPT_UNSAFE_HOST_MMU("cpuopt_unsafe_host_mmu"),
    USE_DOCKED_MODE("use_docked_mode"),
    EMULATE_CARTRIDGE_SPEED("emulate_cartridge_speed"),
    USE_AUTO_STUB("use_auto_stub"),
    RENDERER_USE_DISK_SHADER_CACHE("use_disk_shader_cache"),
    RENDERER_FORCE_MAX_CLOCK("force_max_clock"),
    RENDERER_ASYNCHRONOUS_GPU_EMULATION("use_asynchronous_gpu_emulation"),
    RENDERER_ASYNC_PRESENTATION("async_presentation"),
    RENDERER_ASYNCHRONOUS_SHADERS("use_asynchronous_shaders"),
    RENDERER_REACTIVE_FLUSHING("use_reactive_flushing"),
    RENDERER_BARRIER_FEEDBACK_LOOPS("barrier_feedback_loops"),
    DEPTH_3D_SWAP_EYES("depth_3d_swap_eyes"),
    ENABLE_BUFFER_HISTORY("enable_buffer_history"),
    USE_OPTIMIZED_VERTEX_BUFFERS("use_optimized_vertex_buffers"),
    ENABLE_GPU_BUFFER_READBACK("enable_gpu_buffer_readback"),
    SYNC_MEMORY_OPERATIONS("sync_memory_operations"),
    BUFFER_REORDER_DISABLE("disable_buffer_reorder"),
    ENABLE_PANVK_GBUFFER_FIX("enable_panvk_gbuffer_fix"),
    ENABLE_PANVK_MAGENTA_FIX("enable_panvk_magenta_fix"),
    ENABLE_PANVK_FOLIAGE_FIX("enable_panvk_foliage_fix"),
    RENDERER_DEBUG("debug"),
    RENDERER_PATCH_OLD_QCOM_DRIVERS("patch_old_qcom_drivers"),
    RENDERER_VERTEX_INPUT_DYNAMIC_STATE("vertex_input_dynamic_state"),
    RENDERER_FRAME_GEN("frame_gen"),
    RENDERER_FRAME_GEN_FP16("frame_gen_fp16"),
    RENDERER_FRAME_GEN_FLOW_SCALE_AUTO("frame_gen_flow_scale_auto"),
    RENDERER_FRAME_GEN_DUMP_FLOW("frame_gen_dump_flow"),
    ENABLE_VRR("enable_vrr"),
    ENABLE_HDR10("enable_hdr10"),
    MIC_ENABLED("mic_enabled"),
    GPU_UNSWIZZLE_ENABLED("gpu_unswizzle_enabled"),
    PICTURE_IN_PICTURE("picture_in_picture"),
    USE_CUSTOM_RTC("custom_rtc_enabled"),
    BLACK_BACKGROUNDS("black_backgrounds"),
    INVERT_CONFIRM_BACK_CONTROLLER_BUTTONS("invert_confirm_back_controller_buttons"),
    SERIALIZE_ADRENO8XX_PSO("serialize_adreno8xx_pso"),

    ENABLE_FOLDER_BUTTON("enable_folder_button"),
    ENABLE_QLAUNCH_BUTTON("enable_qlaunch_button"),

    ENABLE_UPDATE_CHECKS("enable_update_checks"),
    JOYSTICK_REL_CENTER("joystick_rel_center"),
    DPAD_SLIDE("dpad_slide"),
    BUTTON_SLIDE("button_slide"),
    HAPTIC_FEEDBACK("haptic_feedback"),
    SHOW_INPUT_OVERLAY("show_input_overlay"),
    OVERLAY_SNAP_TO_GRID("overlay_snap_to_grid"),
    TOUCHSCREEN("touchscreen"),
    AIRPLANE_MODE("airplane_mode"),
    SHOW_QUICK_SAVE_LOAD_OVERLAY("show_quick_save_load_overlay"),

    SHOW_SOC_OVERLAY("show_soc_overlay"),
    SHOW_BUILD_ID("show_build_id"),
    SHOW_DRIVER_VERSION("show_driver_version"),
    SHOW_DEVICE_MODEL("show_device_model"),
    SHOW_GPU_MODEL("show_gpu_model"),
    SHOW_SOC_MODEL("show_soc_model"),
    SHOW_FW_VERSION("show_firmware_version"),
    SHOW_DEVICE_LOAD_OVERLAY("show_device_load_overlay"),

    SOC_OVERLAY_BACKGROUND("soc_overlay_background"),
    ENABLE_INPUT_OVERLAY_AUTO_HIDE("enable_input_overlay_auto_hide"),
    HIDE_OVERLAY_ON_CONTROLLER_INPUT("hide_overlay_on_controller_input"),

    PERF_OVERLAY_BACKGROUND("perf_overlay_background"),
    SHOW_PERFORMANCE_OVERLAY("show_performance_overlay"),

    SHOW_FPS("show_fps"),
    SHOW_FRAMETIME("show_frame_time"),
    SHOW_APP_RAM_USAGE("show_app_ram_usage"),
    SHOW_SYSTEM_RAM_USAGE("show_system_ram_usage"),
    SHOW_BAT_TEMPERATURE("show_bat_temperature"),
    SHOW_POWER_INFO("show_power_info"),
    SHOW_SHADERS_BUILDING("show_shaders_building"),

    DEBUG_FLUSH_BY_LINE("flush_line"),
    EXTENDED_LOGGING("extended_logging"),
    DONT_SHOW_DRIVER_SHADER_WARNING("dont_show_driver_shader_warning"),
    ENABLE_OVERLAY("enable_overlay"),

    // GPU Logging
    GPU_LOG_VULKAN_CALLS("gpu_log_vulkan_calls"),
    GPU_LOG_SHADER_DUMPS("gpu_log_shader_dumps"),
    DUMP_GUEST_SHADERS("dump_guest_shaders"),
    DUMP_MACROS("dump_macros"),
    GPU_LOG_MEMORY_TRACKING("gpu_log_memory_tracking"),
    GPU_LOG_DRIVER_DEBUG("gpu_log_driver_debug"),

    ENABLE_QUICK_SETTINGS("enable_quick_settings"),
    SHOW_FILENAME_AS_TITLE("show_filename_as_title"),

    ENABLE_CHEATS_BY_DEFAULT("enable_cheats_by_default"),

    // Optimization and Thermal / Memory Features
    ECO_THERMAL_MODE("eco_thermal_mode"),
    ECO_FRAME_PACING("eco_frame_pacing"),
    STORM_THERMAL_GOVERNOR("storm_thermal_governor"),
    STORM_LOWEND_TURBO("storm_lowend_turbo"),
    AUTO_60FPS_UNLOCK("auto_60fps_unlock"),
    AUTO_ASPECT_RATIO_PATCH("auto_aspect_ratio_patch"),
    SMART_SHADER_THROTTLE("smart_shader_throttle"),
    CPU_AFFINITY_PINNING("cpu_affinity_pinning"),
    STORM_TIER2_COMPILER("use_storm_tier2_compiler"),
    VULKAN_PIPELINE_CACHE("use_vulkan_driver_pipeline_cache"),
    VRAM_GARBAGE_COLLECTION("vram_garbage_collection"),
    VRAM_BUDGET_GOVERNOR("vram_budget_governor"),
    THERMAL_EMERGENCY_PROTECTION("thermal_emergency_protection"),
    EXT_CONTENT_FROM_GAME_DIRS("ext_content_from_game_dirs"),

    RENDERER_EARLY_RELEASE_FENCES("early_release_fences"),
    ENABLE_FAST_GPU_TIME("use_fast_gpu_time"),
    ENABLE_FRAME_SKIPPING("enable_frame_skipping"),
    ADAPTIVE_PIPELINE_WORKERS("adaptive_pipeline_workers"),
    SKIP_PIPELINE_OPTIMIZATION("skip_pipeline_optimization"),
    USE_INDIRECT_DRAW_BATCHING("use_indirect_draw_batching"),
    ENABLE_WAVE64_FP16_STORAGE("enable_wave64_fp16_storage"),
    USE_VULKAN_VIDEO_DECODE("use_vulkan_video_decode"),
    USE_DEPTH_MOTION_VECTORS("use_depth_motion_vectors"),
    USE_PLL_FRAME_PACER("use_pll_frame_pacer"),
    USE_IDLE_SHADER_WARMUP("use_idle_shader_warmup"),
    USE_ASYNC_TRANSFER_QUEUE("use_async_transfer_queue"),
    USE_COLD_RAM_LZ4_PAGING("use_cold_ram_lz4_paging"),
    USE_DISK_TRANSCODE_CACHE("use_disk_transcode_cache"),
    USE_NCZ_ASYNC_READAHEAD("use_ncz_async_readahead"),
    USE_DELTA_SAVE_STATES("use_delta_save_states"),
    USE_MMAP_PIPELINE_CACHE("use_mmap_pipeline_cache"),
    USE_DEVICE_SENSORS("use_device_sensors"),
    TCP_NODELAY("tcp_nodelay"),
    BLOCK_NINTENDO_TELEMETRY("block_nintendo_telemetry"),
    WEB_ENABLE_CACHE("web_enable_cache"),
    NX2_ONLINE_REDIRECT_ENABLED("nx2_online_redirect_enabled"),
    USE_LRU_CACHE("use_lru_cache"),
    ENABLE_FLUSH_MEMORY("enable_flush_memory"),
    POST_PROC_ENABLED("post_proc_enabled");

    override fun getBoolean(needsGlobal: Boolean): Boolean {
        if (this == SHOW_QUICK_SAVE_LOAD_OVERLAY || this == USE_DEVICE_SENSORS) {
            val defVal = false
            return try {
                androidx.preference.PreferenceManager.getDefaultSharedPreferences(org.yuzu.yuzu_emu.YuzuApplication.appContext)
                    .getBoolean(key, defVal)
            } catch (e: Exception) {
                android.util.Log.w("BooleanSetting", "Failed to read pref $key: ${e.message}")
                defVal
            }
        }
        return NativeConfig.getBoolean(key, needsGlobal)
    }

    override fun setBoolean(value: Boolean) {
        if (this == SHOW_QUICK_SAVE_LOAD_OVERLAY || this == USE_DEVICE_SENSORS) {
            try {
                androidx.preference.PreferenceManager.getDefaultSharedPreferences(org.yuzu.yuzu_emu.YuzuApplication.appContext)
                    .edit().putBoolean(key, value).apply()
            } catch (e: Exception) {
                android.util.Log.w("BooleanSetting", "Failed to write pref $key: ${e.message}")
            }
            return
        }
        if (NativeConfig.isPerGameConfigLoaded()) {
            global = false
        } else {
            global = true
        }
        NativeConfig.setBoolean(key, value)
    }

    override val defaultValue: Boolean by lazy {
        if (this == SHOW_QUICK_SAVE_LOAD_OVERLAY || this == USE_DEVICE_SENSORS) {
            false
        } else {
            NativeConfig.getDefaultToString(key).toBoolean()
        }
    }

    override fun getValueAsString(needsGlobal: Boolean): String = getBoolean(needsGlobal).toString()

    override fun reset() = NativeConfig.setBoolean(key, defaultValue)
}
