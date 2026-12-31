// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package org.yuzu.yuzu_emu.features.settings.model

import org.yuzu.yuzu_emu.utils.NativeConfig

enum class IntSetting(override val key: String) : AbstractIntSetting {
    CPU_BACKEND("cpu_backend"),
    CPU_ACCURACY("cpu_accuracy"),
    REGION_INDEX("region_index"),
    LANGUAGE_INDEX("language_index"),
    RENDERER_BACKEND("backend") {
        override fun getInt(needsGlobal: Boolean): Int {
            val v = super.getInt(needsGlobal)
            return if (v != 1) 1 else v
        }
        override val defaultValue: Int = 1
    },
    RENDERER_VRAM_USAGE_MODE("vram_usage_mode"),
    RENDERER_NVDEC_EMULATION("nvdec_emulation"),
    RENDERER_ASTC_DECODE_METHOD("accelerate_astc"),
    ASTC_RECOMPRESSION("astc_recompression"),
    BCN_PATCHING_MODE("bcn_patching_mode"),
    RENDERER_ACCURACY("gpu_accuracy"),
    PERFORMANCE_PRESET("performance_preset") {
        override fun getInt(needsGlobal: Boolean): Int {
            val eco = BooleanSetting.ECO_THERMAL_MODE.getBoolean()
            val res = RENDERER_RESOLUTION.getInt()
            val acc = RENDERER_ACCURACY.getInt()
            return when {
                eco && res == 3 && acc == 0 -> 0
                !eco && res == 3 && acc == 1 -> 1
                !eco && res == 6 && acc == 2 -> 2
                else -> 3
            }
        }
        override fun setInt(value: Int) {
            when (value) {
                0 -> {
                    RENDERER_RESOLUTION.setInt(3)
                    RENDERER_ACCURACY.setInt(0)
                    BooleanSetting.ECO_THERMAL_MODE.setBoolean(true)
                    BooleanSetting.RENDERER_ASYNCHRONOUS_SHADERS.setBoolean(true)
                    RENDERER_VSYNC.setInt(2)
                    BooleanSetting.RENDERER_USE_SPEED_LIMIT.setBoolean(true)
                }
                1 -> {
                    RENDERER_RESOLUTION.setInt(3)
                    RENDERER_ACCURACY.setInt(1)
                    BooleanSetting.ECO_THERMAL_MODE.setBoolean(false)
                    BooleanSetting.RENDERER_ASYNCHRONOUS_SHADERS.setBoolean(true)
                    RENDERER_VSYNC.setInt(2)
                    BooleanSetting.RENDERER_USE_SPEED_LIMIT.setBoolean(true)
                }
                2 -> {
                    RENDERER_RESOLUTION.setInt(6)
                    RENDERER_ACCURACY.setInt(2)
                    BooleanSetting.ECO_THERMAL_MODE.setBoolean(false)
                    BooleanSetting.RENDERER_ASYNCHRONOUS_SHADERS.setBoolean(true)
                    RENDERER_VSYNC.setInt(2)
                    BooleanSetting.RENDERER_USE_SPEED_LIMIT.setBoolean(true)
                }
            }
        }
        override val defaultValue: Int = 1
    },
    RENDERER_RESOLUTION("resolution_setup"),
    RENDERER_FRAME_SKIP("frame_skip"),
    RENDERER_FRAME_GEN_MULTIPLIER("frame_gen_multiplier"),
    RENDERER_FRAME_GEN_TARGET_RATE("frame_gen_target_rate"),
    RENDERER_FRAME_GEN_QUEUE_TARGET("frame_gen_queue_target"),
    RENDERER_FRAME_GEN_FLOW_SCALE("frame_gen_flow_scale"),
    RENDERER_VSYNC("use_vsync"),
    RENDERER_SCALING_FILTER("scaling_filter"),
    RENDERER_FSR2_QUALITY_MODE("fsr2_quality_mode"),
    RENDERER_ANTI_ALIASING("anti_aliasing"),
    OOT_ANTI_ALIASING("oot_anti_aliasing") {
        override fun getInt(needsGlobal: Boolean): Int {
            val v = super.getInt(needsGlobal)
            return if (v < 0) defaultValue else v
        }
    },
    LIMIT_SCENE_UPLOAD_MEMORY("limit_scene_upload_memory") {
        override fun getInt(needsGlobal: Boolean): Int {
            val v = super.getInt(needsGlobal)
            return if (v < 0) defaultValue else v
        }
    },
    RENDERER_POST_PROCESSING_SHADER("post_processing_shader"),
    RENDERER_DEPTH_3D_MODE("depth_3d_mode"),
    RENDERER_DEPTH_3D_STRENGTH("depth_3d_strength"),
    RENDERER_DEPTH_3D_CONVERGENCE("depth_3d_convergence"),
    RENDERER_SCREEN_LAYOUT("screen_layout"),
    RENDERER_ASPECT_RATIO("aspect_ratio"),

    RENDERER_DYNA_STATE("dyna_state"),
    DMA_ACCURACY("dma_accuracy"),
    GPU_FENCE_BEHAVIOR("gpu_fence_behavior"),
    FRAME_PACING_MODE("frame_pacing_mode"),
    AUDIO_OUTPUT_ENGINE("output_engine"),
    MAX_ANISOTROPY("max_anisotropy"),
    THEME("theme"),
    THEME_MODE("theme_mode"),
    STATIC_THEME_COLOR("static_theme_color"),
    UI_DESIGN_STYLE("ui_design_style") {
        override fun getInt(needsGlobal: Boolean): Int {
            val prefValue = try {
                val pref = androidx.preference.PreferenceManager.getDefaultSharedPreferences(org.yuzu.yuzu_emu.YuzuApplication.appContext)
                pref.getInt(Settings.PREF_UI_DESIGN_STYLE, -1)
            } catch (e: Exception) {
                android.util.Log.w("IntSetting", "Failed to read UI_DESIGN_STYLE pref: ${e.message}")
                -1
            }
            if (prefValue in 0..4) {
                return prefValue
            }
            return try {
                super.getInt(needsGlobal).coerceIn(0, 4)
            } catch (e: UnsatisfiedLinkError) {
                android.util.Log.w("IntSetting", "NativeConfig unavailable for UI_DESIGN_STYLE: ${e.message}")
                0
            } catch (e: Exception) {
                android.util.Log.w("IntSetting", "Failed to read UI_DESIGN_STYLE: ${e.message}")
                0
            }
        }

        override fun setInt(value: Int) {
            val clamped = value.coerceIn(0, 4)
            try {
                val pref = androidx.preference.PreferenceManager.getDefaultSharedPreferences(org.yuzu.yuzu_emu.YuzuApplication.appContext)
                pref.edit().putInt(Settings.PREF_UI_DESIGN_STYLE, clamped).apply()
            } catch (e: Exception) {
                android.util.Log.w("IntSetting", "Failed to save UI_DESIGN_STYLE pref: ${e.message}")
            }
            try {
                super.setInt(clamped)
            } catch (e: UnsatisfiedLinkError) {
                android.util.Log.w("IntSetting", "NativeConfig unavailable saving UI_DESIGN_STYLE: ${e.message}")
            } catch (e: Exception) {
                android.util.Log.w("IntSetting", "Failed to save UI_DESIGN_STYLE: ${e.message}")
            }
        }

        override val defaultValue: Int = 0

        override fun reset() {
            setInt(defaultValue)
        }
    },
    APP_LANGUAGE("app_language"),
    OVERLAY_SCALE("control_scale"),
    OVERLAY_OPACITY("control_opacity"),
    OVERLAY_SKIN_THEME("overlay_skin_theme"),
    LOCK_DRAWER("lock_drawer"),
    VERTICAL_ALIGNMENT("vertical_alignment"),
    PERF_OVERLAY_POSITION("perf_overlay_position"),
    SOC_OVERLAY_POSITION("soc_overlay_position"),
    MEMORY_LAYOUT("memory_layout_mode"),
    FSR_SHARPENING_SLIDER("fsr_sharpening_slider"),
    RENDERER_SAMPLE_SHADING("sample_shading_fraction"),
    FAST_CPU_TIME("cpu_clock"),
    CPU_TICKS("cpu_ticks"),
    FAST_GPU_TIME("gpu_clock"),
    RENDERER_OPTIMIZE_SPIRV_OUTPUT("optimize_spirv_output"),
    GPU_UNSWIZZLE_TEXTURE_SIZE("gpu_unswizzle_texture_size"),
    GPU_UNSWIZZLE_STREAM_SIZE("gpu_unswizzle_stream_size"),
    GPU_UNSWIZZLE_CHUNK_SIZE("gpu_unswizzle_chunk_size"),
    BAT_TEMPERATURE_UNIT("bat_temperature_unit"),
    CABINET_APPLET("cabinet_applet_mode"),
    CONTROLLER_APPLET("controller_applet_mode"),
    DATA_ERASE_APPLET("data_erase_applet_mode"),
    ERROR_APPLET("error_applet_mode"),
    NET_CONNECT_APPLET("net_connect_applet_mode"),
    PLAYER_SELECT_APPLET("player_select_applet_mode"),
    SWKBD_APPLET("swkbd_applet_mode"),
    MII_EDIT_APPLET("mii_edit_applet_mode"),
    WEB_APPLET("web_applet_mode"),
    SHOP_APPLET("shop_applet_mode"),
    PHOTO_VIEWER_APPLET("photo_viewer_applet_mode"),
    OFFLINE_WEB_APPLET("offline_web_applet_mode"),
    LOGIN_SHARE_APPLET("login_share_applet_mode"),
    WIFI_WEB_AUTH_APPLET("wifi_web_auth_applet_mode"),
    MY_PAGE_APPLET("my_page_applet_mode"),
    INPUT_OVERLAY_AUTO_HIDE("input_overlay_auto_hide"),
    OVERLAY_GRID_SIZE("overlay_grid_size"),
    GPU_LOG_RING_BUFFER_SIZE("gpu_log_ring_buffer_size"),
    ANDROID_PIPELINE_WORKERS("pipeline_worker_threads"),
    NX2_FRAMES_AHEAD("nx2_frames_ahead"),
    THERMAL_EMERGENCY_LIMIT("thermal_emergency_limit"),
    SAVE_STATES_MODE("save_states_mode"),
    NETWORK_MODE("network_mode"),
    DNS_PRESET("dns_preset"),
    WEB_MIRROR_MODE("web_mirror_mode"),
    CONSOLE_HARDWARE_MODE("console_hardware_mode"),
    NX2_DLSS_MODE("nx2_dlss_mode"),
    NX2_REFRESH_RATE("nx2_refresh_rate"),
    NX2_SPARSE_TEXTURE_MODE("nx2_sparse_texture_mode"),
    ADAPTIVE_VRS_MODE("adaptive_vrs_mode"),
    LOWEND_HALFRES_SHADOW_POSTFX("lowend_halfres_shadow_postfx"),
    LITE_SHADER_TIER("lite_shader_tier"),
    UPSCALER_BACKEND("upscaler_backend"),
    DYNAMIC_FPS_CAP_LADDER("dynamic_fps_cap_ladder"),
    NX2_CPU_TOPOLOGY("nx2_cpu_topology"),
    MOUSE_MODE("mouse_mode"),
    BUTTON_LAYOUT("button_layout"),
    POST_PROC_SHARPENING("post_proc_sharpening"),
    POST_PROC_VIBRANCE("post_proc_vibrance"),
    POST_PROC_SATURATION("post_proc_saturation"),
    POST_PROC_CONTRAST("post_proc_contrast"),
    POST_PROC_BRIGHTNESS("post_proc_brightness"),
    POST_PROC_GAMMA("post_proc_gamma"),
    POST_PROC_BLOOM("post_proc_bloom"),
    POST_PROC_HDR_TONEMAP("post_proc_hdr_tonemap"),
    POST_PROC_TEMPERATURE("post_proc_temperature"),
    POST_PROC_VIGNETTE("post_proc_vignette"),
    POST_PROC_DEBAND("post_proc_deband"),
    POST_PROC_SCANLINES("post_proc_scanlines")
    ;

    val int: Int
        get() = getInt()

    override fun getInt(needsGlobal: Boolean): Int = NativeConfig.getInt(key, needsGlobal)

    override fun setInt(value: Int) {
        if (NativeConfig.isPerGameConfigLoaded()) {
            global = false
        } else {
            global = true
        }
        NativeConfig.setInt(key, value)
    }

    override val defaultValue: Int by lazy {
        when (this) {
            OVERLAY_SKIN_THEME -> 15
            RENDERER_SCALING_FILTER -> 1
            RENDERER_FRAME_SKIP -> 0
            FSR_SHARPENING_SLIDER -> 0
            OOT_ANTI_ALIASING -> NativeConfig.getDefaultToString(key).toIntOrNull() ?: 0
            LIMIT_SCENE_UPLOAD_MEMORY -> NativeConfig.getDefaultToString(key).toIntOrNull() ?: 0
            else -> NativeConfig.getDefaultToString(key).toIntOrNull() ?: 0
        }
    }

    override fun getValueAsString(needsGlobal: Boolean): String = getInt(needsGlobal).toString()

    override fun reset() = NativeConfig.setInt(key, defaultValue)
}
