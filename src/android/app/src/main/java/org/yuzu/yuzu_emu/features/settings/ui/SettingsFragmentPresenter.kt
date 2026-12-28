// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.features.settings.ui
import org.yuzu.yuzu_emu.features.settings.model.SettingConflicts

import android.annotation.SuppressLint
import android.os.Build
import android.widget.Toast
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.updater.StormUpdateManager
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.activities.EmulationActivity
import org.yuzu.yuzu_emu.features.input.NativeInput
import org.yuzu.yuzu_emu.features.input.model.AnalogDirection
import org.yuzu.yuzu_emu.features.input.model.NativeAnalog
import org.yuzu.yuzu_emu.features.input.model.NativeButton
import org.yuzu.yuzu_emu.features.input.model.NpadStyleIndex
import org.yuzu.yuzu_emu.features.settings.model.AbstractBooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.AbstractIntSetting
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.ByteSetting
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.features.settings.model.LongSetting
import org.yuzu.yuzu_emu.features.settings.model.Settings
import org.yuzu.yuzu_emu.features.settings.model.Settings.MenuTag
import org.yuzu.yuzu_emu.features.settings.model.ShortSetting
import org.yuzu.yuzu_emu.features.settings.model.StringSetting
import org.yuzu.yuzu_emu.features.settings.model.view.*
import org.yuzu.yuzu_emu.utils.InputHandler
import org.yuzu.yuzu_emu.utils.LosslessScalingHelper
import org.yuzu.yuzu_emu.utils.NativeConfig
import org.yuzu.yuzu_emu.utils.DirectoryInitialization
import org.yuzu.yuzu_emu.utils.FullscreenHelper
import androidx.fragment.app.FragmentActivity
import java.io.File
import org.yuzu.yuzu_emu.fragments.MessageDialogFragment

class SettingsFragmentPresenter(
    private val settingsViewModel: SettingsViewModel,
    private val adapter: SettingsAdapter,
    private var menuTag: MenuTag,
    private var activity: FragmentActivity?
) {
    private var settingsList = ArrayList<SettingsItem>()

    private val context get() = YuzuApplication.appContext

    // Extension for altering settings list based on each setting's properties
    fun ArrayList<SettingsItem>.add(key: String) {
        val item = SettingsItem.settingsItems[key]!!
        if (settingsViewModel.game != null && !item.setting.isSwitchable) {
            return
        }

        if (!NativeConfig.isPerGameConfigLoaded() && !NativeLibrary.isRunning()) {
            item.setting.global = true
        }

        val pairedSettingKey = item.setting.pairedSettingKey

        if (pairedSettingKey.isNotEmpty()) {
            val needsGlobal = getNeedsGlobalForKey(pairedSettingKey)
            val pairedSettingValue = NativeConfig.getBoolean(
                pairedSettingKey,
                needsGlobal
            )
            if (!pairedSettingValue) return
        }
        add(item)
    }

    private fun getNeedsGlobalForKey(key: String): Boolean {
        return if (NativeLibrary.isRunning() && !NativeConfig.isPerGameConfigLoaded()) {
            !NativeConfig.usingGlobal(key)
        } else {
            NativeConfig.usingGlobal(key)
        }
    }

    private fun addFrameGenSettings(sl: ArrayList<SettingsItem>) {
        sl.apply {
            LosslessScalingHelper.refreshStatus()
            val isDllInstalled = LosslessScalingHelper.isInstalled()
            add(
                RunnableSetting(
                    titleId = if (isDllInstalled) R.string.lossless_scaling_install else R.string.lossless_scaling_missing,
                    descriptionId = if (isDllInstalled) R.string.lossless_scaling_replace_description else R.string.lossless_scaling_missing_description,
                    isRunnable = !NativeLibrary.isRunning(),
                    iconId = R.drawable.ic_install
                ) {
                    val intent = android.content.Intent(context, SettingsSubscreenActivity::class.java).apply {
                        putExtras(SettingsSubscreenActivityArgs(SettingsSubscreen.LOSSLESS_MANAGER, null).toBundle())
                        if (activity == null) {
                            addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK)
                        }
                    }
                    (activity ?: context).startActivity(intent)
                }
            )

            add(BooleanSetting.RENDERER_FRAME_GEN.key)
            add(IntSetting.RENDERER_FRAME_GEN_TARGET_RATE.key)
            if (IntSetting.RENDERER_FRAME_GEN_TARGET_RATE.getInt(
                    getNeedsGlobalForKey(IntSetting.RENDERER_FRAME_GEN_TARGET_RATE.key)
                ) == 0
            ) {
                add(IntSetting.RENDERER_FRAME_GEN_MULTIPLIER.key)
            }
            add(IntSetting.RENDERER_FRAME_GEN_QUEUE_TARGET.key)
            add(BooleanSetting.RENDERER_FRAME_GEN_FLOW_SCALE_AUTO.key)
            if (!BooleanSetting.RENDERER_FRAME_GEN_FLOW_SCALE_AUTO.getBoolean(
                    getNeedsGlobalForKey(BooleanSetting.RENDERER_FRAME_GEN_FLOW_SCALE_AUTO.key)
                )
            ) {
                add(IntSetting.RENDERER_FRAME_GEN_FLOW_SCALE.key)
            }
            add(BooleanSetting.RENDERER_FRAME_GEN_FP16.key)
        }
    }

    private fun isFsrScalingFilterSelected(): Boolean {
        return IntSetting.RENDERER_SCALING_FILTER.getInt() in setOf(6, 17, 18)
    }

    private fun isSharpnessScalingFilterSelected(): Boolean {
        val selectedFilter = IntSetting.RENDERER_SCALING_FILTER.getInt()
        return selectedFilter in setOf(6, 17, 18) || selectedFilter in resolveSharpnessScalingFilterValues()
    }

    private fun resolveSharpnessScalingFilterValues(): Set<Int> {
        val names = context.resources.getStringArray(R.array.rendererScalingFilterNames)
        val values = context.resources.getIntArray(R.array.rendererScalingFilterValues)
        val sharpnessFilterNames = setOf(
            context.getString(R.string.scaling_filter_fsr),
            context.getString(R.string.scaling_filter_fsr3),
            context.getString(R.string.scaling_filter_fsr31),
        )
        return names.asSequence()
            .mapIndexedNotNull { index, name ->
                if (name in sharpnessFilterNames && index in values.indices) values[index] else null
            }
            .toSet()
    }

    // Allows you to show/hide abstract settings based on the paired setting key
    private fun ArrayList<SettingsItem>.addAbstract(item: SettingsItem) {
        val pairedSettingKey = item.setting.pairedSettingKey
        if (pairedSettingKey.isNotEmpty()) {
            val pairedSettingsItem =
                this.firstOrNull { it.setting.key == pairedSettingKey } ?: return
            val pairedSetting = pairedSettingsItem.setting as AbstractBooleanSetting
            if (!pairedSetting.getBoolean(!NativeConfig.isPerGameConfigLoaded())) return
        }
        add(item)
    }

    fun onViewCreated() {
        loadSettingsList()
    }

    @SuppressLint("NotifyDataSetChanged")

    fun filterSettings(query: String) {
        if (query.trim().isEmpty()) {
            adapter.submitList(settingsList)
            return
        }
        val cleanQuery = query.trim().lowercase()
        val filtered = ArrayList<SettingsItem>()
        var currentHeader: HeaderSetting? = null
        var headerHasMatches = false
        for (item in settingsList) {
            if (item is HeaderSetting) {
                currentHeader = item
                headerHasMatches = false
                continue
            }
            val matchTitle = item.title.contains(cleanQuery, ignoreCase = true)
            val matchDesc = item.description.contains(cleanQuery, ignoreCase = true)
            if (matchTitle || matchDesc) {
                if (currentHeader != null && !headerHasMatches) {
                    filtered.add(currentHeader)
                    headerHasMatches = true
                }
                filtered.add(item)
            }
        }
        adapter.submitList(filtered)
    }

    fun loadSettingsList(notifyDataSetChanged: Boolean = false) {
        val sl = ArrayList<SettingsItem>()
        when (menuTag) {
            MenuTag.SECTION_ROOT -> addConfigSettings(sl)
            MenuTag.SECTION_SYSTEM -> addSystemSettings(sl)
            MenuTag.SECTION_RENDERER -> addGraphicsSettings(sl)
            MenuTag.SECTION_FRAME_GEN -> addFrameGenSettings(sl)
            MenuTag.SECTION_PERFORMANCE_STATS -> addPerformanceOverlaySettings(sl)
            MenuTag.SECTION_SOC_OVERLAY -> addSocOverlaySettings(sl)
            MenuTag.SECTION_INPUT_OVERLAY -> addInputOverlaySettings(sl)
            MenuTag.SECTION_AUDIO -> addAudioSettings(sl)
            MenuTag.SECTION_INPUT -> addInputSettings(sl)
            MenuTag.SECTION_INPUT_PLAYER_ONE -> addInputPlayer(sl, 0)
            MenuTag.SECTION_INPUT_PLAYER_TWO -> addInputPlayer(sl, 1)
            MenuTag.SECTION_INPUT_PLAYER_THREE -> addInputPlayer(sl, 2)
            MenuTag.SECTION_INPUT_PLAYER_FOUR -> addInputPlayer(sl, 3)
            MenuTag.SECTION_INPUT_PLAYER_FIVE -> addInputPlayer(sl, 4)
            MenuTag.SECTION_INPUT_PLAYER_SIX -> addInputPlayer(sl, 5)
            MenuTag.SECTION_INPUT_PLAYER_SEVEN -> addInputPlayer(sl, 6)
            MenuTag.SECTION_INPUT_PLAYER_EIGHT -> addInputPlayer(sl, 7)
            MenuTag.SECTION_APP_SETTINGS -> addThemeSettings(sl)
            MenuTag.SECTION_DEBUG -> addDebugSettings(sl)
            MenuTag.SECTION_FREEDRENO -> addFreedrenoSettings(sl)
            MenuTag.SECTION_APPLETS -> addAppletSettings(sl)
            MenuTag.SECTION_CUSTOM_PATHS -> addCustomPathsSettings(sl)
        }

        settingsList = sl
        adapter.submitList(settingsList) {
            if (notifyDataSetChanged) {
                adapter.notifyDataSetChanged()
            }
        }
    }

    private fun addConfigSettings(sl: ArrayList<SettingsItem>) {
        sl.apply {
            if (!NativeConfig.isPerGameConfigLoaded()) {
                add(
                    SubmenuSetting(
                        titleId = R.string.app_settings,
                        descriptionId = R.string.app_settings_description,
                        iconId = R.drawable.ic_storm_settings,
                        menuKey = MenuTag.SECTION_APP_SETTINGS
                    )
                )
            }
            add(
                SubmenuSetting(
                    titleId = R.string.preferences_system,
                    descriptionId = R.string.preferences_system_description,
                    iconId = R.drawable.ic_storm_system,
                    menuKey = MenuTag.SECTION_SYSTEM
                )
            )
            add(
                SubmenuSetting(
                    titleId = R.string.preferences_graphics,
                    descriptionId = R.string.preferences_graphics_description,
                    iconId = R.drawable.ic_storm_graphics,
                    menuKey = MenuTag.SECTION_RENDERER
                )
            )
            add(
                SubmenuSetting(
                    titleId = R.string.preferences_controls,
                    descriptionId = R.string.preferences_controls_description,
                    iconId = R.drawable.ic_storm_controls,
                    menuKey = MenuTag.SECTION_INPUT
                )
            )
            if (!NativeConfig.isPerGameConfigLoaded()) {
                add(
                    SubmenuSetting(
                        titleId = R.string.stats_overlay_options,
                        descriptionId = R.string.stats_overlay_options_description,
                        iconId = R.drawable.ic_storm_graphics,
                        menuKey = MenuTag.SECTION_PERFORMANCE_STATS
                    )
                )

                add(
                    SubmenuSetting(
                        titleId = R.string.soc_overlay_options,
                        descriptionId = R.string.soc_overlay_options_description,
                        iconId = R.drawable.ic_storm_system,
                        menuKey = MenuTag.SECTION_SOC_OVERLAY
                    )
                )
                add(
                    SubmenuSetting(
                        titleId = R.string.input_overlay_options,
                        iconId = R.drawable.ic_storm_controls,
                        descriptionId = R.string.input_overlay_options_description,
                        menuKey = MenuTag.SECTION_INPUT_OVERLAY
                    )
                )
            }
            add(
                SubmenuSetting(
                    titleId = R.string.preferences_audio,
                    descriptionId = R.string.preferences_audio_description,
                    iconId = R.drawable.ic_storm_audio,
                    menuKey = MenuTag.SECTION_AUDIO
                )
            )
            add(
                SubmenuSetting(
                    titleId = R.string.preferences_debug,
                    descriptionId = R.string.preferences_debug_description,
                    iconId = R.drawable.ic_storm_cheats,
                    menuKey = MenuTag.SECTION_DEBUG
                )
            )
            add(
                SubmenuSetting(
                    titleId = R.string.applets_menu,
                    descriptionId = R.string.applets_menu_description,
                    iconId = R.drawable.ic_storm_firmware,
                    menuKey = MenuTag.SECTION_APPLETS
                )
            )
            if (!NativeConfig.isPerGameConfigLoaded()) {
                add(
                    SubmenuSetting(
                        titleId = R.string.preferences_custom_paths,
                        descriptionId = R.string.preferences_custom_paths_description,
                        iconId = R.drawable.ic_storm_folder,
                        menuKey = MenuTag.SECTION_CUSTOM_PATHS
                    )
                )
            }
            add(
                RunnableSetting(
                    titleId = R.string.reset_to_default,
                    descriptionId = R.string.reset_to_default_description,
                    isRunnable = !NativeLibrary.isRunning(),
                    iconId = R.drawable.ic_storm_refresh
                ) { settingsViewModel.setShouldShowResetSettingsDialog(true) }
            )
            if (!NativeConfig.isPerGameConfigLoaded()) {
                add(
                    RunnableSetting(
                        titleId = R.string.apply_global_to_all_games,
                        descriptionId = R.string.apply_global_to_all_games_description,
                        isRunnable = !NativeLibrary.isRunning(),
                        iconId = R.drawable.ic_storm_gamefix
                    ) { settingsViewModel.setShouldShowApplyGlobalToAllDialog(true) }
                )
            }
        }
    }

    private fun addSystemSettings(sl: ArrayList<SettingsItem>) {
        sl.apply {
            add(StringSetting.DEVICE_NAME.key)
            add(BooleanSetting.RENDERER_USE_SPEED_LIMIT.key)
            add(ShortSetting.RENDERER_SPEED_LIMIT.key)
            add(ShortSetting.RENDERER_TURBO_SPEED_LIMIT.key)
            add(ShortSetting.RENDERER_SLOW_SPEED_LIMIT.key)
            add(BooleanSetting.USE_DOCKED_MODE.key)
            add(BooleanSetting.EMULATE_CARTRIDGE_SPEED.key)
            add(IntSetting.SAVE_STATES_MODE.key)
            add(IntSetting.REGION_INDEX.key)
            add(IntSetting.LANGUAGE_INDEX.key)
            add(BooleanSetting.USE_CUSTOM_RTC.key)
            add(LongSetting.CUSTOM_RTC.key)

            add(HeaderSetting(R.string.clocks))
            add(IntSetting.FAST_CPU_TIME.key)
            add(ShortSetting.CUSTOM_CPU_CLOCK_MHZ.key)
            add(IntSetting.FAST_GPU_TIME.key)
            add(ShortSetting.CUSTOM_GPU_CLOCK_MHZ.key)
            add(BooleanSetting.CORE_SYNC_CORE_SPEED.key)
            add(BooleanSetting.ENABLE_CHEATS_BY_DEFAULT.key)

            add(IntSetting.MEMORY_LAYOUT.key)
            add(BooleanSetting.USE_CUSTOM_CPU_TICKS.key)
            add(IntSetting.CPU_TICKS.key)
            Switch2SettingsRegistry.systemKeys().forEach { add(it) }
            if (!NativeConfig.isPerGameConfigLoaded()) {
                add(HeaderSetting(R.string.network))
                add(IntSetting.NETWORK_MODE.key)
                add(IntSetting.DNS_PRESET.key)
                add(StringSetting.CUSTOM_DNS_PRIMARY.key)
                add(StringSetting.CUSTOM_DNS_SECONDARY.key)
                add(BooleanSetting.BLOCK_NINTENDO_TELEMETRY.key)
                add(BooleanSetting.TCP_NODELAY.key)
                add(StringSetting.WEB_API_URL.key)
                add(IntSetting.WEB_MIRROR_MODE.key)
                add(BooleanSetting.WEB_ENABLE_CACHE.key)
                add(StringSetting.WEB_TOKEN.key)
                add(StringSetting.WEB_USERNAME.key)
                add(BooleanSetting.NX2_ONLINE_REDIRECT_ENABLED.key)
                add(StringSetting.NX2_ONLINE_SERVER.key)
                add(StringSetting.NX2_ONLINE_HOSTS.key)
            }
        }
    }

    // TODO(crueter): Nested menus?
    private fun addGraphicsSettings(sl: ArrayList<SettingsItem>) {
        sl.apply {
            add(IntSetting.PERFORMANCE_PRESET.key)
            add(IntSetting.RENDERER_RESOLUTION.key)
            add(IntSetting.RENDERER_FRAME_SKIP.key)
            add(IntSetting.RENDERER_VSYNC.key)
            add(IntSetting.RENDERER_SCALING_FILTER.key)
            // Issue #120 / GH-139: Independent scaling quality & sharpening apply across window adapting filters.
            add(IntSetting.FSR_SHARPENING_SLIDER.key)
            add(IntSetting.RENDERER_FSR2_QUALITY_MODE.key)
            add(IntSetting.RENDERER_ANTI_ALIASING.key)
            add(IntSetting.OOT_ANTI_ALIASING.key)
            add(IntSetting.RENDERER_POST_PROCESSING_SHADER.key)
            add(
                RunnableSetting(
                    titleId = R.string.post_proc_dialog_title,
                    descriptionId = R.string.post_proc_open_description,
                    isRunnable = true,
                    iconId = R.drawable.ic_menu_post_fx
                ) {
                    activity?.supportFragmentManager?.let { fm ->
                        org.yuzu.yuzu_emu.dialogs.PostProcessingDialogFragment.newInstance()
                            .show(fm, org.yuzu.yuzu_emu.dialogs.PostProcessingDialogFragment.TAG)
                    }
                }
            )
            add(IntSetting.RENDERER_NVDEC_EMULATION.key)
            add(
                SubmenuSetting(
                    titleId = R.string.frame_gen,
                    descriptionId = R.string.frame_gen_description,
                    iconId = 0,
                    menuKey = MenuTag.SECTION_FRAME_GEN
                )
            )

            add(HeaderSetting(R.string.depth_3d_category))
            add(IntSetting.RENDERER_DEPTH_3D_MODE.key)
            add(IntSetting.RENDERER_DEPTH_3D_STRENGTH.key)
            add(IntSetting.RENDERER_DEPTH_3D_CONVERGENCE.key)
            add(BooleanSetting.DEPTH_3D_SWAP_EYES.key)
            add(HeaderSetting(R.string.advanced))

            add(IntSetting.RENDERER_ACCURACY.key)
            add(IntSetting.DMA_ACCURACY.key)
            add(IntSetting.GPU_FENCE_BEHAVIOR.key)
            add(IntSetting.MAX_ANISOTROPY.key)
            add(IntSetting.FRAME_PACING_MODE.key)
            add(ShortSetting.CUSTOM_FPS_LIMIT.key)
            add(IntSetting.RENDERER_VRAM_USAGE_MODE.key)
            add(IntSetting.LIMIT_SCENE_UPLOAD_MEMORY.key)
            add(BooleanSetting.USE_LRU_CACHE.key)
            add(BooleanSetting.ENABLE_FLUSH_MEMORY.key)
            if (NativeLibrary.isRunning()) {
                add(
                    RunnableSetting(
                        titleId = R.string.flush_memory_now,
                        descriptionId = R.string.flush_memory_now_description,
                        isRunnable = true,
                        iconId = R.drawable.ic_storm_refresh
                    ) {
                        NativeLibrary.flushMemoryCaches()
                        Toast.makeText(context, R.string.flush_memory_done, Toast.LENGTH_SHORT).show()
                    }
                )
            }
            add(IntSetting.RENDERER_ASTC_DECODE_METHOD.key)
            add(IntSetting.ASTC_RECOMPRESSION.key)
            add(IntSetting.BCN_PATCHING_MODE.key)

            add(BooleanSetting.SYNC_MEMORY_OPERATIONS.key)
            add(BooleanSetting.RENDERER_USE_DISK_SHADER_CACHE.key)
            add(BooleanSetting.RENDERER_FORCE_MAX_CLOCK.key)
            add(BooleanSetting.RENDERER_REACTIVE_FLUSHING.key)
            add(BooleanSetting.RENDERER_BARRIER_FEEDBACK_LOOPS.key)
            add(BooleanSetting.RESCALE_HACK.key)
            add(BooleanSetting.ENABLE_BUFFER_HISTORY.key)
            add(BooleanSetting.ENABLE_GPU_BUFFER_READBACK.key)
            add(BooleanSetting.USE_OPTIMIZED_VERTEX_BUFFERS.key)
            add(HeaderSetting(R.string.optimization_features))
            add(BooleanSetting.ECO_THERMAL_MODE.key)
            add(BooleanSetting.ECO_FRAME_PACING.key)
            add(BooleanSetting.STORM_THERMAL_GOVERNOR.key)
            add(BooleanSetting.STORM_LOWEND_TURBO.key)
            add(BooleanSetting.AUTO_60FPS_UNLOCK.key)
            add(BooleanSetting.AUTO_ASPECT_RATIO_PATCH.key)
            add(BooleanSetting.SMART_SHADER_THROTTLE.key)
            add(BooleanSetting.CPU_AFFINITY_PINNING.key)
            add(BooleanSetting.VULKAN_PIPELINE_CACHE.key)
            add(BooleanSetting.ADAPTIVE_PIPELINE_WORKERS.key)
            add(BooleanSetting.SKIP_PIPELINE_OPTIMIZATION.key)
            add(IntSetting.NX2_FRAMES_AHEAD.key); Switch2SettingsRegistry.graphicsSwitch2Keys().forEach { add(it) }
            add(BooleanSetting.VRAM_GARBAGE_COLLECTION.key)
            add(BooleanSetting.THERMAL_EMERGENCY_PROTECTION.key)
            add(IntSetting.THERMAL_EMERGENCY_LIMIT.key)
            add(BooleanSetting.RENDERER_EARLY_RELEASE_FENCES.key)
            add(IntSetting.RENDERER_OPTIMIZE_SPIRV_OUTPUT.key)
            add(BooleanSetting.ENABLE_FRAME_SKIPPING.key)

            add(HeaderSetting(R.string.hacks))

            add(BooleanSetting.SKIP_CPU_INNER_INVALIDATION.key)
            add(BooleanSetting.FIX_BLOOM_EFFECTS.key)
            add(BooleanSetting.EMULATE_BGR565.key)
            add(BooleanSetting.RENDERER_ASYNCHRONOUS_SHADERS.key)
            add(BooleanSetting.ENABLE_FAST_GPU_TIME.key)
            add(IntSetting.ANDROID_PIPELINE_WORKERS.key)
            if (org.yuzu.yuzu_emu.utils.GpuDriverHelper.isAdreno8xx()) {
                add(BooleanSetting.SERIALIZE_ADRENO8XX_PSO.key)
            }
            add(BooleanSetting.ENABLE_PANVK_GBUFFER_FIX.key)
            add(BooleanSetting.ENABLE_PANVK_MAGENTA_FIX.key)
            add(BooleanSetting.ENABLE_PANVK_FOLIAGE_FIX.key)
            add(BooleanSetting.RENDERER_ASYNCHRONOUS_GPU_EMULATION.key)
            add(BooleanSetting.RENDERER_ASYNC_PRESENTATION.key)
            add(SettingsItem.GPU_UNSWIZZLE_COMBINED)

            add(HeaderSetting(R.string.extensions))

            add(IntSetting.RENDERER_DYNA_STATE.key)
            add(BooleanSetting.RENDERER_VERTEX_INPUT_DYNAMIC_STATE.key)
            add(IntSetting.RENDERER_SAMPLE_SHADING.key)

            add(HeaderSetting(R.string.display))

            add(IntSetting.RENDERER_SCREEN_LAYOUT.key)
            add(IntSetting.RENDERER_ASPECT_RATIO.key)
            add(IntSetting.VERTICAL_ALIGNMENT.key)
            add(BooleanSetting.PICTURE_IN_PICTURE.key)
        }
    }

    private fun addPerformanceOverlaySettings(sl: ArrayList<SettingsItem>) {
        sl.apply {
            add(HeaderSetting(R.string.stats_overlay_customization))
            add(BooleanSetting.SHOW_PERFORMANCE_OVERLAY.key)
            add(BooleanSetting.PERF_OVERLAY_BACKGROUND.key)
            add(IntSetting.PERF_OVERLAY_POSITION.key)

            add(HeaderSetting(R.string.stats_overlay_items))
            add(BooleanSetting.SHOW_FPS.key)
            add(BooleanSetting.SHOW_FRAMETIME.key)
            add(BooleanSetting.SHOW_APP_RAM_USAGE.key)
            add(BooleanSetting.SHOW_SYSTEM_RAM_USAGE.key)
            add(BooleanSetting.SHOW_BAT_TEMPERATURE.key)
            add(IntSetting.BAT_TEMPERATURE_UNIT.key)
            add(BooleanSetting.SHOW_POWER_INFO.key)
            add(BooleanSetting.SHOW_SHADERS_BUILDING.key)
        }
    }

    private fun addInputOverlaySettings(sl: ArrayList<SettingsItem>) {
        val overlayThemes = org.yuzu.yuzu_emu.overlay.model.OverlayTheme.values()
        val overlayThemeNames = overlayThemes.map { context.getString(it.titleResId) }.toTypedArray()
        val overlayThemeValues = overlayThemes.map { it.id }.toTypedArray()

        sl.apply {
            add(BooleanSetting.SHOW_INPUT_OVERLAY.key)
            add(
                IntSingleChoiceSetting(
                    IntSetting.OVERLAY_SKIN_THEME,
                    titleId = R.string.overlay_skin_theme,
                    descriptionId = R.string.overlay_skin_theme_description,
                    choices = overlayThemeNames,
                    values = overlayThemeValues
                )
            )
            add(BooleanSetting.OVERLAY_SNAP_TO_GRID.key)
            add(IntSetting.OVERLAY_GRID_SIZE.key)
            add(
                LaunchableSetting(
                    titleId = R.string.edit_overlay_layout,
                    descriptionId = R.string.edit_overlay_layout_description,
                    launchIntent = { context ->
                        EmulationActivity.launchForOverlayEdit(context)
                    }
                )
            )
            add(HeaderSetting(R.string.input_overlay_behavior))
            add(BooleanSetting.ENABLE_INPUT_OVERLAY_AUTO_HIDE.key)
            add(IntSetting.INPUT_OVERLAY_AUTO_HIDE.key)
            add(BooleanSetting.HIDE_OVERLAY_ON_CONTROLLER_INPUT.key)
        }
    }

    private fun addSocOverlaySettings(sl: ArrayList<SettingsItem>) {
        sl.apply {
            add(HeaderSetting(R.string.stats_overlay_customization))
            add(BooleanSetting.SHOW_SOC_OVERLAY.key)
            add(BooleanSetting.SHOW_DEVICE_LOAD_OVERLAY.key)
            add(BooleanSetting.SOC_OVERLAY_BACKGROUND.key)
            add(IntSetting.SOC_OVERLAY_POSITION.key)

            add(HeaderSetting(R.string.stats_overlay_items))
            add(BooleanSetting.SHOW_BUILD_ID.key)
            add(BooleanSetting.SHOW_DRIVER_VERSION.key)
            add(BooleanSetting.SHOW_DEVICE_MODEL.key)
            add(BooleanSetting.SHOW_GPU_MODEL.key)

            // the Build.SOC_MODEL API is 31+ only
            if (Build.VERSION.SDK_INT >= 31) {
                add(BooleanSetting.SHOW_SOC_MODEL.key)
            }

            add(BooleanSetting.SHOW_FW_VERSION.key)
        }
    }

    private fun addAudioSettings(sl: ArrayList<SettingsItem>) {
        sl.apply {
            add(IntSetting.AUDIO_OUTPUT_ENGINE.key)
            add(ByteSetting.AUDIO_VOLUME.key); Switch2SettingsRegistry.audioSwitch2Keys().forEach { add(it) }
        }
    }

    private fun addInputSettings(sl: ArrayList<SettingsItem>) {
        settingsViewModel.currentDevice = 0
        settingsViewModel.currentFilterPlayerIndex = -1

        if (NativeConfig.isPerGameConfigLoaded()) {
            NativeInput.loadInputProfiles()
            val profiles = NativeInput.getInputProfileNames().toMutableList()
            profiles.add(0, "")
            val prettyProfiles = profiles.toTypedArray()
            prettyProfiles[0] =
                context.getString(R.string.use_global_input_configuration)
            sl.apply {
                for (i in 0 until 8) {
                    add(
                        IntSingleChoiceSetting(
                            getPerGameProfileSetting(profiles, i),
                            titleString = getPlayerProfileString(i + 1),
                            choices = prettyProfiles,
                            values = IntArray(profiles.size) { it }.toTypedArray()
                        )
                    )
                }
            }
            return
        }

        val getConnectedIcon: (Int) -> Int = { playerIndex: Int ->
            if (NativeInput.getIsConnected(playerIndex)) {
                R.drawable.ic_controller
            } else {
                R.drawable.ic_controller_disconnected
            }
        }

        val inputSettings = NativeConfig.getInputSettings(true)

        sl.apply {
            add(
                SubmenuSetting(
                    titleString = Settings.getPlayerString(1),
                    descriptionString = inputSettings[0].profileName,
                    menuKey = MenuTag.SECTION_INPUT_PLAYER_ONE,
                    iconId = getConnectedIcon(0)
                )
            )
            add(
                SubmenuSetting(
                    titleString = Settings.getPlayerString(2),
                    descriptionString = inputSettings[1].profileName,
                    menuKey = MenuTag.SECTION_INPUT_PLAYER_TWO,
                    iconId = getConnectedIcon(1)
                )
            )
            add(
                SubmenuSetting(
                    titleString = Settings.getPlayerString(3),
                    descriptionString = inputSettings[2].profileName,
                    menuKey = MenuTag.SECTION_INPUT_PLAYER_THREE,
                    iconId = getConnectedIcon(2)
                )
            )
            add(
                SubmenuSetting(
                    titleString = Settings.getPlayerString(4),
                    descriptionString = inputSettings[3].profileName,
                    menuKey = MenuTag.SECTION_INPUT_PLAYER_FOUR,
                    iconId = getConnectedIcon(3)
                )
            )
            add(
                SubmenuSetting(
                    titleString = Settings.getPlayerString(5),
                    descriptionString = inputSettings[4].profileName,
                    menuKey = MenuTag.SECTION_INPUT_PLAYER_FIVE,
                    iconId = getConnectedIcon(4)
                )
            )
            add(
                SubmenuSetting(
                    titleString = Settings.getPlayerString(6),
                    descriptionString = inputSettings[5].profileName,
                    menuKey = MenuTag.SECTION_INPUT_PLAYER_SIX,
                    iconId = getConnectedIcon(5)
                )
            )
            add(
                SubmenuSetting(
                    titleString = Settings.getPlayerString(7),
                    descriptionString = inputSettings[6].profileName,
                    menuKey = MenuTag.SECTION_INPUT_PLAYER_SEVEN,
                    iconId = getConnectedIcon(6)
                )
            )
            add(
                SubmenuSetting(
                    titleString = Settings.getPlayerString(8),
                    descriptionString = inputSettings[7].profileName,
                    menuKey = MenuTag.SECTION_INPUT_PLAYER_EIGHT,
                    iconId = getConnectedIcon(7)
                )
            )
            add(IntSetting.BUTTON_LAYOUT.key)
            Switch2SettingsRegistry.controlsSwitch2Keys().forEach { add(it) }
            add(BooleanSetting.USE_DEVICE_SENSORS.key)
        }
    }

    private fun getPlayerProfileString(player: Int): String =
        context.getString(R.string.player_num_profile, player)

    private fun getPerGameProfileSetting(
        profiles: List<String>,
        playerIndex: Int
    ): AbstractIntSetting {
        return object : AbstractIntSetting {
            private val players
                get() = NativeConfig.getInputSettings(false)

            override val key = ""

            override fun getInt(needsGlobal: Boolean): Int {
                val currentProfile = players[playerIndex].profileName
                profiles.forEachIndexed { i, profile ->
                    if (profile == currentProfile) {
                        return i
                    }
                }
                return 0
            }

            override fun setInt(value: Int) {
                NativeInput.loadPerGameConfiguration(playerIndex, value, profiles[value])
                NativeInput.connectControllers(playerIndex)
                NativeConfig.saveControlPlayerValues()
            }

            override val defaultValue = 0

            override fun getValueAsString(needsGlobal: Boolean): String = getInt().toString()

            override fun reset() = setInt(defaultValue)

            override var global = true

            override val isRuntimeModifiable = true

            override val isSaveable = true
        }
    }

    private fun addFreedrenoSettings(sl: ArrayList<SettingsItem>) {
        // No additional settings needed here - the SubmenuSetting handles navigation
        // This method is kept for consistency with other menu sections
    }

    private fun addAppletSettings(sl: ArrayList<SettingsItem>) {
        sl.apply {
            add(IntSetting.SWKBD_APPLET.key)
            add(BooleanSetting.AIRPLANE_MODE.key)
            add(BooleanSetting.ENABLE_OVERLAY.key)
        }
    }
    private fun addInputPlayer(sl: ArrayList<SettingsItem>, playerIndex: Int) {
        sl.apply {
            val connectedSetting = object : AbstractBooleanSetting {
                override val key = "connected"

                override fun getBoolean(needsGlobal: Boolean): Boolean =
                    NativeInput.getIsConnected(playerIndex)

                override fun setBoolean(value: Boolean) =
                    NativeInput.connectControllers(playerIndex, value)

                override val defaultValue = playerIndex == 0

                override fun getValueAsString(needsGlobal: Boolean): String =
                    getBoolean(needsGlobal).toString()

                override fun reset() = setBoolean(defaultValue)
            }
            add(SwitchSetting(connectedSetting, R.string.connected))

            val styleTags = NativeInput.getSupportedStyleTags(playerIndex)
            val npadType = object : AbstractIntSetting {
                override val key = "npad_type"
                override fun getInt(needsGlobal: Boolean): Int {
                    val styleIndex = NativeInput.getStyleIndex(playerIndex)
                    return styleTags.indexOfFirst { it == styleIndex }
                }

                override fun setInt(value: Int) {
                    NativeInput.setStyleIndex(playerIndex, styleTags[value])
                    settingsViewModel.setReloadListAndNotifyDataset(true)
                }

                override val defaultValue = NpadStyleIndex.Fullkey.int
                override fun getValueAsString(needsGlobal: Boolean): String = getInt().toString()
                override fun reset() = setInt(defaultValue)
                override val pairedSettingKey: String = "connected"
            }
            addAbstract(
                IntSingleChoiceSetting(
                    npadType,
                    titleId = R.string.controller_type,
                    choices = styleTags.map { context.getString(it.nameId) }
                        .toTypedArray(),
                    values = IntArray(styleTags.size) { it }.toTypedArray()
                )
            )

            InputHandler.updateControllerData()
            val autoMappingControllers = InputHandler.registeredControllers.filter {
                val port = it.get("port", -1)
                port != 100 && port != -1
            }

            val autoMappingSetting = object : AbstractIntSetting {
                override val key = "auto_mapping_device"

                override fun getInt(needsGlobal: Boolean): Int = -1

                override fun setInt(value: Int) {
                    if (value !in autoMappingControllers.indices) return
                    val registeredController = autoMappingControllers[value]
                    val displayName = registeredController.get(
                        "display",
                        context.getString(R.string.unknown)
                    )
                    NativeInput.updateMappingsWithDefault(
                        playerIndex,
                        registeredController,
                        displayName
                    )
                    Toast.makeText(
                        context,
                        context.getString(R.string.attempted_auto_map, displayName),
                        Toast.LENGTH_SHORT
                    ).show()
                    settingsViewModel.setReloadListAndNotifyDataset(true)
                }

                override val defaultValue = -1

                override fun getValueAsString(needsGlobal: Boolean) = getInt().toString()

                override fun reset() = setInt(defaultValue)

                override val isRuntimeModifiable: Boolean = true
            }

            val unknownString = context.getString(R.string.unknown)
            val prettyAutoMappingControllerList = autoMappingControllers.map {
                it.get("display", unknownString)
            }.toTypedArray()
            add(
                IntSingleChoiceSetting(
                    autoMappingSetting,
                    titleId = R.string.auto_map,
                    descriptionId = R.string.auto_map_description,
                    choices = prettyAutoMappingControllerList,
                    values = IntArray(prettyAutoMappingControllerList.size) { it }.toTypedArray()
                )
            )

            val filterControllers = settingsViewModel.getFilteredControllers()
            if (settingsViewModel.currentFilterPlayerIndex != playerIndex) {
                settingsViewModel.currentFilterPlayerIndex = playerIndex
                val matchingIdx = filterControllers.indexOfFirst { it.get("port", -1) == playerIndex }
                settingsViewModel.currentDevice = if (matchingIdx >= 0) matchingIdx else -1
            }

            val mappingFilterSetting = object : AbstractIntSetting {
                override val key = "mapping_filter"

                override fun getInt(needsGlobal: Boolean): Int = settingsViewModel.currentDevice

                override fun setInt(value: Int) {
                    settingsViewModel.currentDevice = value
                }

                override val defaultValue = 0

                override fun getValueAsString(needsGlobal: Boolean) = getInt().toString()

                override fun reset() = setInt(defaultValue)

                override val isRuntimeModifiable: Boolean = true
            }

            val prettyControllerList = filterControllers.map {
                it.get("display", unknownString)
            }.toTypedArray()
            add(
                IntSingleChoiceSetting(
                    mappingFilterSetting,
                    titleId = R.string.input_mapping_filter,
                    descriptionId = R.string.input_mapping_filter_description,
                    choices = prettyControllerList,
                    values = IntArray(prettyControllerList.size) { it }.toTypedArray()
                )
            )

            add(InputProfileSetting(playerIndex))
            add(
                RunnableSetting(titleId = R.string.reset_to_default, isRunnable = true) {
                    settingsViewModel.setShouldShowResetInputDialog(true)
                }
            )

            val styleIndex = NativeInput.getStyleIndex(playerIndex)

            // Buttons
            when (styleIndex) {
                NpadStyleIndex.Fullkey,
                NpadStyleIndex.Handheld,
                NpadStyleIndex.JoyconDual -> {
                    add(HeaderSetting(R.string.buttons))
                    add(ButtonInputSetting(playerIndex, NativeButton.A, R.string.button_a))
                    add(ButtonInputSetting(playerIndex, NativeButton.B, R.string.button_b))
                    add(ButtonInputSetting(playerIndex, NativeButton.X, R.string.button_x))
                    add(ButtonInputSetting(playerIndex, NativeButton.Y, R.string.button_y))
                    add(ButtonInputSetting(playerIndex, NativeButton.Plus, R.string.button_plus))
                    add(ButtonInputSetting(playerIndex, NativeButton.Minus, R.string.button_minus))
                    add(ButtonInputSetting(playerIndex, NativeButton.Home, R.string.button_home))
                    add(
                        ButtonInputSetting(
                            playerIndex,
                            NativeButton.Capture,
                            R.string.button_capture
                        )
                    )
                }

                NpadStyleIndex.JoyconLeft -> {
                    add(HeaderSetting(R.string.buttons))
                    add(ButtonInputSetting(playerIndex, NativeButton.Minus, R.string.button_minus))
                    add(
                        ButtonInputSetting(
                            playerIndex,
                            NativeButton.Capture,
                            R.string.button_capture
                        )
                    )
                }

                NpadStyleIndex.JoyconRight -> {
                    add(HeaderSetting(R.string.buttons))
                    add(ButtonInputSetting(playerIndex, NativeButton.A, R.string.button_a))
                    add(ButtonInputSetting(playerIndex, NativeButton.B, R.string.button_b))
                    add(ButtonInputSetting(playerIndex, NativeButton.X, R.string.button_x))
                    add(ButtonInputSetting(playerIndex, NativeButton.Y, R.string.button_y))
                    add(ButtonInputSetting(playerIndex, NativeButton.Plus, R.string.button_plus))
                    add(ButtonInputSetting(playerIndex, NativeButton.Home, R.string.button_home))
                }

                NpadStyleIndex.GameCube -> {
                    add(HeaderSetting(R.string.buttons))
                    add(ButtonInputSetting(playerIndex, NativeButton.A, R.string.button_a))
                    add(ButtonInputSetting(playerIndex, NativeButton.B, R.string.button_b))
                    add(ButtonInputSetting(playerIndex, NativeButton.X, R.string.button_x))
                    add(ButtonInputSetting(playerIndex, NativeButton.Y, R.string.button_y))
                    add(ButtonInputSetting(playerIndex, NativeButton.Plus, R.string.start_pause))
                }

                else -> {
                    // No-op
                }
            }

            when (styleIndex) {
                NpadStyleIndex.Fullkey,
                NpadStyleIndex.Handheld,
                NpadStyleIndex.JoyconDual,
                NpadStyleIndex.JoyconLeft -> {
                    add(HeaderSetting(R.string.dpad))
                    add(ButtonInputSetting(playerIndex, NativeButton.DUp, R.string.up))
                    add(ButtonInputSetting(playerIndex, NativeButton.DDown, R.string.down))
                    add(ButtonInputSetting(playerIndex, NativeButton.DLeft, R.string.left))
                    add(ButtonInputSetting(playerIndex, NativeButton.DRight, R.string.right))
                }

                else -> {
                    // No-op
                }
            }

            // Left stick
            when (styleIndex) {
                NpadStyleIndex.Fullkey,
                NpadStyleIndex.Handheld,
                NpadStyleIndex.JoyconDual,
                NpadStyleIndex.JoyconLeft -> {
                    add(HeaderSetting(R.string.left_stick))
                    addAll(getStickDirections(playerIndex, NativeAnalog.LStick))
                    add(ButtonInputSetting(playerIndex, NativeButton.LStick, R.string.pressed))
                    addAll(getExtraStickSettings(playerIndex, NativeAnalog.LStick))
                }

                NpadStyleIndex.GameCube -> {
                    add(HeaderSetting(R.string.control_stick))
                    addAll(getStickDirections(playerIndex, NativeAnalog.LStick))
                    addAll(getExtraStickSettings(playerIndex, NativeAnalog.LStick))
                }

                else -> {
                    // No-op
                }
            }

            // Right stick
            when (styleIndex) {
                NpadStyleIndex.Fullkey,
                NpadStyleIndex.Handheld,
                NpadStyleIndex.JoyconDual,
                NpadStyleIndex.JoyconRight -> {
                    add(HeaderSetting(R.string.right_stick))
                    addAll(getStickDirections(playerIndex, NativeAnalog.RStick))
                    add(ButtonInputSetting(playerIndex, NativeButton.RStick, R.string.pressed))
                    addAll(getExtraStickSettings(playerIndex, NativeAnalog.RStick))
                }

                NpadStyleIndex.GameCube -> {
                    add(HeaderSetting(R.string.c_stick))
                    addAll(getStickDirections(playerIndex, NativeAnalog.RStick))
                    addAll(getExtraStickSettings(playerIndex, NativeAnalog.RStick))
                }

                else -> {
                    // No-op
                }
            }

            // L/R, ZL/ZR, and SL/SR
            when (styleIndex) {
                NpadStyleIndex.Fullkey,
                NpadStyleIndex.Handheld -> {
                    add(HeaderSetting(R.string.triggers))
                    add(ButtonInputSetting(playerIndex, NativeButton.L, R.string.button_l))
                    add(ButtonInputSetting(playerIndex, NativeButton.R, R.string.button_r))
                    add(ButtonInputSetting(playerIndex, NativeButton.ZL, R.string.button_zl))
                    add(ButtonInputSetting(playerIndex, NativeButton.ZR, R.string.button_zr))
                }

                NpadStyleIndex.JoyconDual -> {
                    add(HeaderSetting(R.string.triggers))
                    add(ButtonInputSetting(playerIndex, NativeButton.L, R.string.button_l))
                    add(ButtonInputSetting(playerIndex, NativeButton.R, R.string.button_r))
                    add(ButtonInputSetting(playerIndex, NativeButton.ZL, R.string.button_zl))
                    add(ButtonInputSetting(playerIndex, NativeButton.ZR, R.string.button_zr))
                    add(
                        ButtonInputSetting(
                            playerIndex,
                            NativeButton.SLLeft,
                            R.string.button_sl_left
                        )
                    )
                    add(
                        ButtonInputSetting(
                            playerIndex,
                            NativeButton.SRLeft,
                            R.string.button_sr_left
                        )
                    )
                    add(
                        ButtonInputSetting(
                            playerIndex,
                            NativeButton.SLRight,
                            R.string.button_sl_right
                        )
                    )
                    add(
                        ButtonInputSetting(
                            playerIndex,
                            NativeButton.SRRight,
                            R.string.button_sr_right
                        )
                    )
                }

                NpadStyleIndex.JoyconLeft -> {
                    add(HeaderSetting(R.string.triggers))
                    add(ButtonInputSetting(playerIndex, NativeButton.L, R.string.button_l))
                    add(ButtonInputSetting(playerIndex, NativeButton.ZL, R.string.button_zl))
                    add(
                        ButtonInputSetting(
                            playerIndex,
                            NativeButton.SLLeft,
                            R.string.button_sl_left
                        )
                    )
                    add(
                        ButtonInputSetting(
                            playerIndex,
                            NativeButton.SRLeft,
                            R.string.button_sr_left
                        )
                    )
                }

                NpadStyleIndex.JoyconRight -> {
                    add(HeaderSetting(R.string.triggers))
                    add(ButtonInputSetting(playerIndex, NativeButton.R, R.string.button_r))
                    add(ButtonInputSetting(playerIndex, NativeButton.ZR, R.string.button_zr))
                    add(
                        ButtonInputSetting(
                            playerIndex,
                            NativeButton.SLRight,
                            R.string.button_sl_right
                        )
                    )
                    add(
                        ButtonInputSetting(
                            playerIndex,
                            NativeButton.SRRight,
                            R.string.button_sr_right
                        )
                    )
                }

                NpadStyleIndex.GameCube -> {
                    add(HeaderSetting(R.string.triggers))
                    add(ButtonInputSetting(playerIndex, NativeButton.R, R.string.button_z))
                    add(ButtonInputSetting(playerIndex, NativeButton.ZL, R.string.button_l))
                    add(ButtonInputSetting(playerIndex, NativeButton.ZR, R.string.button_r))
                }

                else -> {
                    // No-op
                }
            }

            add(HeaderSetting(R.string.vibration))
            val vibrationEnabledSetting = object : AbstractBooleanSetting {
                override val key = "vibration"

                override fun getBoolean(needsGlobal: Boolean): Boolean =
                    NativeConfig.getInputSettings(true)[playerIndex].vibrationEnabled

                override fun setBoolean(value: Boolean) {
                    val settings = NativeConfig.getInputSettings(true)
                    settings[playerIndex].vibrationEnabled = value
                    NativeConfig.setInputSettings(settings, true)
                }

                override val defaultValue = true

                override fun getValueAsString(needsGlobal: Boolean): String =
                    getBoolean(needsGlobal).toString()

                override fun reset() = setBoolean(defaultValue)
            }
            add(SwitchSetting(vibrationEnabledSetting, R.string.vibration))

            val useSystemVibratorSetting = object : AbstractBooleanSetting {
                override val key = ""

                override fun getBoolean(needsGlobal: Boolean): Boolean =
                    NativeConfig.getInputSettings(true)[playerIndex].useSystemVibrator

                override fun setBoolean(value: Boolean) {
                    val settings = NativeConfig.getInputSettings(true)
                    settings[playerIndex].useSystemVibrator = value
                    NativeConfig.setInputSettings(settings, true)
                }

                override val defaultValue = playerIndex == 0

                override fun getValueAsString(needsGlobal: Boolean): String =
                    getBoolean(needsGlobal).toString()

                override fun reset() = setBoolean(defaultValue)

                override val pairedSettingKey: String = "vibration"
            }
            addAbstract(SwitchSetting(useSystemVibratorSetting, R.string.use_system_vibrator))

            val vibrationStrengthSetting = object : AbstractIntSetting {
                override val key = ""

                override fun getInt(needsGlobal: Boolean): Int =
                    NativeConfig.getInputSettings(true)[playerIndex].vibrationStrength

                override fun setInt(value: Int) {
                    val settings = NativeConfig.getInputSettings(true)
                    settings[playerIndex].vibrationStrength = value
                    NativeConfig.setInputSettings(settings, true)
                }

                override val defaultValue = 100

                override fun getValueAsString(needsGlobal: Boolean): String =
                    getInt(needsGlobal).toString()

                override fun reset() = setInt(defaultValue)

                override val pairedSettingKey: String = "vibration"
            }
            addAbstract(
                SliderSetting(vibrationStrengthSetting, R.string.vibration_strength, units = "%")
            )

            add(HeaderSetting(R.string.hotkey_quick_actions))
            org.yuzu.yuzu_emu.features.input.model.NativeHotkey.values().forEach { hotkey ->
                add(org.yuzu.yuzu_emu.features.settings.model.view.HotkeyInputSetting(playerIndex, hotkey))
            }
        }
    }

    // Convenience function for creating AbstractIntSettings for modifier range/stick range/stick deadzones
    private fun getStickIntSettingFromParam(
        playerIndex: Int,
        paramName: String,
        stick: NativeAnalog,
        defaultValue: Float
    ): AbstractIntSetting =
        object : AbstractIntSetting {
            val params get() = NativeInput.getStickParam(playerIndex, stick)

            override val key = ""

            override fun getInt(needsGlobal: Boolean): Int =
                (params.get(paramName, defaultValue) * 100).toInt()

            override fun setInt(value: Int) {
                val tempParams = params
                tempParams.set(paramName, value.toFloat() / 100)
                NativeInput.setStickParam(playerIndex, stick, tempParams)
            }

            override val defaultValue = (defaultValue * 100).toInt()

            override fun getValueAsString(needsGlobal: Boolean): String =
                getInt(needsGlobal).toString()

            override fun reset() = setInt(this.defaultValue)
        }

    private fun getExtraStickSettings(
        playerIndex: Int,
        nativeAnalog: NativeAnalog
    ): List<SettingsItem> {
        val stickIsController =
            NativeInput.isController(NativeInput.getStickParam(playerIndex, nativeAnalog))
        val modifierRangeSetting =
            getStickIntSettingFromParam(playerIndex, "modifier_scale", nativeAnalog, 0.5f)
        val stickRangeSetting =
            getStickIntSettingFromParam(playerIndex, "range", nativeAnalog, 0.95f)
        val stickDeadzoneSetting =
            getStickIntSettingFromParam(playerIndex, "deadzone", nativeAnalog, 0.15f)

        val out = mutableListOf<SettingsItem>().apply {
            if (stickIsController) {
                add(SliderSetting(stickRangeSetting, titleId = R.string.range, min = 25, max = 150))
                add(SliderSetting(stickDeadzoneSetting, R.string.deadzone))
            } else {
                add(ModifierInputSetting(playerIndex, nativeAnalog, R.string.modifier))
                add(SliderSetting(modifierRangeSetting, R.string.modifier_range))
            }
        }
        return out
    }

    private fun getStickDirections(player: Int, stick: NativeAnalog): List<AnalogInputSetting> =
        listOf(
            AnalogInputSetting(
                player,
                stick,
                AnalogDirection.Up,
                R.string.up
            ),
            AnalogInputSetting(
                player,
                stick,
                AnalogDirection.Down,
                R.string.down
            ),
            AnalogInputSetting(
                player,
                stick,
                AnalogDirection.Left,
                R.string.left
            ),
            AnalogInputSetting(
                player,
                stick,
                AnalogDirection.Right,
                R.string.right
            )
        )

    private fun addThemeSettings(sl: ArrayList<SettingsItem>) {
        sl.apply {
            add(HeaderSetting(R.string.app_settings))
            add(IntSetting.APP_LANGUAGE.key)

            add(
                RunnableSetting(
                    titleId = R.string.storm_check_updates_now,
                    descriptionId = R.string.storm_check_updates_now_desc,
                    isRunnable = true,
                    iconId = R.drawable.ic_system_update_alt
                ) {
                    activity?.let { StormUpdateManager.checkForUpdates(it, manual = true) }
                }
            )
            if (NativeLibrary.isUpdateCheckerEnabled()) {
                add(BooleanSetting.ENABLE_UPDATE_CHECKS.key)
            }

            add(BooleanSetting.SHOW_FILENAME_AS_TITLE.key)
            add(BooleanSetting.ENABLE_QUICK_SETTINGS.key)
            add(BooleanSetting.INVERT_CONFIRM_BACK_CONTROLLER_BUTTONS.key)

            val floatingTranslateBtnSetting = object : AbstractBooleanSetting {
                override val key = "translator_enable_floating_button"
                override fun getBoolean(needsGlobal: Boolean): Boolean {
                    val prefs = androidx.preference.PreferenceManager.getDefaultSharedPreferences(context)
                    return prefs.getBoolean("translator_enable_floating_button", true)
                }
                override fun setBoolean(value: Boolean) {
                    val prefs = androidx.preference.PreferenceManager.getDefaultSharedPreferences(context)
                    prefs.edit().putBoolean("translator_enable_floating_button", value).apply()
                }
                override val defaultValue = true
                override fun getValueAsString(needsGlobal: Boolean): String = getBoolean().toString()
                override fun reset() = setBoolean(defaultValue)
                override var global = true
                override val isRuntimeModifiable = true
                override val isSaveable = true
            }
            add(
                SwitchSetting(
                    floatingTranslateBtnSetting,
                    titleId = R.string.translator_floating_btn_title,
                    descriptionId = R.string.translator_floating_btn_description
                )
            )

            add(HeaderSetting(R.string.theme_and_color))

            val themeMode: AbstractIntSetting = object : AbstractIntSetting {
                override fun getInt(needsGlobal: Boolean): Int =
                    org.yuzu.yuzu_emu.utils.ThemeHelper.normalizeThemeMode(IntSetting.THEME_MODE.getInt())
                override fun setInt(value: Int) {
                    val normalized = org.yuzu.yuzu_emu.utils.ThemeHelper.normalizeThemeMode(value)
                    IntSetting.THEME_MODE.setInt(normalized)
                    IntSetting.STATIC_THEME_COLOR.setInt(normalized)
                    IntSetting.THEME.setInt(0)
                    try {
                        NativeConfig.saveGlobalConfig()
                    } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[SettingsFragmentPresenter] ${err.message ?: "error"}") }
                    try {
                        androidx.preference.PreferenceManager.getDefaultSharedPreferences(context).edit()
                            .putInt(Settings.PREF_THEME_MODE, normalized)
                            .putInt(Settings.PREF_STATIC_THEME_COLOR, normalized)
                            .apply()
                    } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[SettingsFragmentPresenter] ${err.message ?: "error"}") }
                    settingsViewModel.setShouldRecreate(true)
                }

                override val key: String = IntSetting.THEME_MODE.key
                override val isRuntimeModifiable: Boolean = true

                override fun getValueAsString(needsGlobal: Boolean): String =
                    org.yuzu.yuzu_emu.utils.ThemeHelper.normalizeThemeMode(IntSetting.THEME_MODE.getInt()).toString()

                override val defaultValue: Int = org.yuzu.yuzu_emu.utils.ThemeHelper.DEFAULT_THEME_MODE // STORM DAY is Default
                override fun reset() {
                    IntSetting.THEME_MODE.setInt(defaultValue)
                    IntSetting.STATIC_THEME_COLOR.setInt(defaultValue)
                    IntSetting.THEME.setInt(0)
                    try {
                        NativeConfig.saveGlobalConfig()
                    } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[SettingsFragmentPresenter] ${err.message ?: "error"}") }
                    try {
                        androidx.preference.PreferenceManager.getDefaultSharedPreferences(context).edit()
                            .putInt(Settings.PREF_THEME_MODE, defaultValue)
                            .putInt(Settings.PREF_STATIC_THEME_COLOR, defaultValue)
                            .apply()
                    } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[SettingsFragmentPresenter] ${err.message ?: "error"}") }
                    settingsViewModel.setShouldRecreate(true)
                }
            }

            add(
                SingleChoiceSetting(
                    themeMode,
                    titleId = R.string.change_theme_mode,
                    choicesId = R.array.staticThemeNames,
                    valuesId = R.array.staticThemeValues
                )
            )

            val accentColorSetting: AbstractIntSetting = object : AbstractIntSetting {
                override fun getInt(needsGlobal: Boolean): Int =
                    org.yuzu.yuzu_emu.utils.ThemeHelper.getSelectedAccentIndex()

                override fun setInt(value: Int) {
                    org.yuzu.yuzu_emu.utils.ThemeHelper.setSelectedAccentIndex(value)
                    settingsViewModel.setShouldRecreate(true)
                }

                override val key: String = Settings.PREF_ACCENT_COLOR
                override val isRuntimeModifiable: Boolean = true
                override val defaultValue: Int = 0
                override fun getValueAsString(needsGlobal: Boolean): String = getInt(needsGlobal).toString()
                override fun reset() {
                    org.yuzu.yuzu_emu.utils.ThemeHelper.setSelectedAccentIndex(defaultValue)
                    settingsViewModel.setShouldRecreate(true)
                }
            }
            add(
                SingleChoiceSetting(
                    accentColorSetting,
                    titleId = R.string.accent_color_title,
                    choicesId = R.array.accentColorNames,
                    valuesId = R.array.accentColorValues
                )
            )

            val uiFontSetting: AbstractIntSetting = object : AbstractIntSetting {
                override fun getInt(needsGlobal: Boolean): Int =
                    org.yuzu.yuzu_emu.utils.ThemeHelper.getSelectedUiFontIndex()

                override fun setInt(value: Int) {
                    org.yuzu.yuzu_emu.utils.ThemeHelper.setSelectedUiFontIndex(value)
                    settingsViewModel.setShouldRecreate(true)
                }

                override val key: String = Settings.PREF_UI_FONT
                override val isRuntimeModifiable: Boolean = true
                override val defaultValue: Int = 0
                override fun getValueAsString(needsGlobal: Boolean): String = getInt(needsGlobal).toString()
                override fun reset() {
                    org.yuzu.yuzu_emu.utils.ThemeHelper.setSelectedUiFontIndex(defaultValue)
                    settingsViewModel.setShouldRecreate(true)
                }
            }
            add(
                SingleChoiceSetting(
                    uiFontSetting,
                    titleId = R.string.ui_font_title,
                    choicesId = R.array.uiFontNames,
                    valuesId = R.array.uiFontValues
                )
            )

            val fullscreenSetting: AbstractBooleanSetting = object : AbstractBooleanSetting {
                override fun getBoolean(needsGlobal: Boolean): Boolean =
                    FullscreenHelper.isFullscreenEnabled(context)

                override fun setBoolean(value: Boolean) {
                    FullscreenHelper.setFullscreenEnabled(context, value)
                    settingsViewModel.setShouldRecreate(true)
                }

                override val key: String = Settings.PREF_APP_FULLSCREEN
                override val isRuntimeModifiable: Boolean = true
                override val pairedSettingKey: String = ""
                override val isSwitchable: Boolean = false
                override var global: Boolean = true
                override val isSaveable: Boolean = true
                override val defaultValue: Boolean = Settings.APP_FULLSCREEN_DEFAULT

                override fun getValueAsString(needsGlobal: Boolean): String =
                    getBoolean(needsGlobal).toString()

                override fun reset() {
                    setBoolean(defaultValue)
                }
            }

            add(
                SwitchSetting(
                    fullscreenSetting,
                    titleId = R.string.fullscreen_mode,
                    descriptionId = R.string.fullscreen_mode_description
                )
            )

            add(HeaderSetting(R.string.buttons))
            add(BooleanSetting.ENABLE_FOLDER_BUTTON.key)
            add(BooleanSetting.ENABLE_QLAUNCH_BUTTON.key)
            if (!NativeLibrary.isFirmwareAvailable()) {
                BooleanSetting.ENABLE_QLAUNCH_BUTTON.setBoolean(false)
            }
        }
    }

    private fun addDebugSettings(sl: ArrayList<SettingsItem>) {
        sl.apply {
            add(HeaderSetting(R.string.gpu))

            add(IntSetting.RENDERER_BACKEND.key)
            add(BooleanSetting.RENDERER_DEBUG.key)
            add(BooleanSetting.RENDERER_PATCH_OLD_QCOM_DRIVERS.key)
            add(BooleanSetting.BUFFER_REORDER_DISABLE.key)

            add(HeaderSetting(R.string.cpu))

            add(IntSetting.CPU_BACKEND.key)
            add(IntSetting.CPU_ACCURACY.key)
            add(BooleanSetting.STORM_TIER2_COMPILER.key)
            add(BooleanSetting.USE_AUTO_STUB.key)
            add(SettingsItem.FASTMEM_COMBINED)
            add(BooleanSetting.CPUOPT_UNSAFE_HOST_MMU.key)

            if (!NativeConfig.isPerGameConfigLoaded()) {
                add(HeaderSetting(R.string.log))
                add(BooleanSetting.DEBUG_FLUSH_BY_LINE.key)
                add(BooleanSetting.EXTENDED_LOGGING.key)
                add(StringSetting.LOG_FILTER.key)
            }

            add(HeaderSetting(R.string.general))

            add(ShortSetting.DEBUG_KNOBS.key)
            add(StringSetting.PROGRAM_ARGS.key)

            if (!NativeConfig.isPerGameConfigLoaded()) {
                add(HeaderSetting(R.string.gpu_logging_header))
                add(ByteSetting.GPU_LOG_LEVEL.key)
                add(BooleanSetting.GPU_LOG_VULKAN_CALLS.key)
                add(BooleanSetting.DUMP_GUEST_SHADERS.key)
                add(BooleanSetting.GPU_LOG_SHADER_DUMPS.key)
                add(BooleanSetting.DUMP_MACROS.key)
                add(BooleanSetting.RENDERER_FRAME_GEN_DUMP_FLOW.key)
                add(BooleanSetting.GPU_LOG_MEMORY_TRACKING.key)
                add(BooleanSetting.GPU_LOG_DRIVER_DEBUG.key)
                add(IntSetting.GPU_LOG_RING_BUFFER_SIZE.key)
            }
        }
    }

    private fun addCustomPathsSettings(sl: ArrayList<SettingsItem>) {
        val stormSwitchDir = "/storage/emulated/0/STORM SWITCH"
        val defaultNand = "$stormSwitchDir/nand"
        val defaultSdmc = "$stormSwitchDir/sdmc"

        sl.apply {
            add(
                PathSetting(
                    titleId = R.string.custom_save_directory,
                    descriptionId = R.string.custom_save_directory_description,
                    iconId = R.drawable.ic_save,
                    pathType = PathSetting.PathType.SAVE_DATA,
                    defaultPathGetter = { defaultNand },
                    currentPathGetter = {
                        val cur = NativeConfig.getSaveDir()
                        if (cur.isBlank() || cur.contains("dev.storm_switch/files") || cur.endsWith("/nand/user/save") || cur.equals(NativeConfig.getDefaultSaveDir(), ignoreCase = true)) {
                            defaultNand
                        } else {
                            cur
                        }
                    },
                    pathSetter = { path ->
                        val cleanPath = if (path.contains("dev.storm_switch/files")) defaultNand else path
                        NativeConfig.setSaveDir(cleanPath)
                        try {
                            NativeConfig.saveGlobalConfig()
                        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[SettingsFragmentPresenter] ${err.message ?: "error"}") }
                    }
                )
            )
            add(
                PathSetting(
                    titleId = R.string.custom_nand_directory,
                    descriptionId = R.string.custom_nand_directory_description,
                    iconId = R.drawable.ic_folder_open,
                    pathType = PathSetting.PathType.NAND,
                    defaultPathGetter = { defaultNand },
                    currentPathGetter = {
                        val cur = NativeConfig.getNandDir()
                        if (cur.isBlank() || cur.contains("dev.storm_switch/files")) defaultNand else cur
                    },
                    pathSetter = { path ->
                        val cleanPath = if (path.contains("dev.storm_switch/files")) defaultNand else path
                        NativeConfig.setNandDir(cleanPath)
                        try {
                            NativeConfig.saveGlobalConfig()
                        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[SettingsFragmentPresenter] ${err.message ?: "error"}") }
                    }
                )
            )
            add(
                PathSetting(
                    titleId = R.string.custom_sdmc_directory,
                    descriptionId = R.string.custom_sdmc_directory_description,
                    iconId = R.drawable.ic_folder_open,
                    pathType = PathSetting.PathType.SDMC,
                    defaultPathGetter = { defaultSdmc },
                    currentPathGetter = {
                        val cur = NativeConfig.getSdmcDir()
                        if (cur.isBlank() || cur.contains("dev.storm_switch/files")) defaultSdmc else cur
                    },
                    pathSetter = { path ->
                        val cleanPath = if (path.contains("dev.storm_switch/files")) defaultSdmc else path
                        NativeConfig.setSdmcDir(cleanPath)
                        try {
                            NativeConfig.saveGlobalConfig()
                        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[SettingsFragmentPresenter] ${err.message ?: "error"}") }
                    }
                )
            )
        }
    }
}
