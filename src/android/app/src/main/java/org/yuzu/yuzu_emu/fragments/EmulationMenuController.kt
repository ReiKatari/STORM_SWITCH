// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import android.content.DialogInterface
import android.content.res.Configuration
import android.net.Uri
import android.view.View
import android.view.ViewGroup
import android.widget.TextView
import android.widget.Toast
import androidx.annotation.StringRes
import androidx.core.content.res.ResourcesCompat
import androidx.core.view.isVisible
import com.google.android.material.bottomsheet.BottomSheetBehavior
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import org.yuzu.yuzu_emu.utils.EdenMaterialDialog
import com.google.android.material.materialswitch.MaterialSwitch
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.dialogs.QuickSettings
import org.yuzu.yuzu_emu.features.input.NativeInput
import org.yuzu.yuzu_emu.features.input.model.NpadStyleIndex
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.features.settings.model.ShortSetting
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.NativeConfig
import java.io.ByteArrayOutputStream

/**
 * B-08: Dedicated controller for in-game quick settings drawer, runtime cheats dialog,
 * AI screen translator UI, quick graphics pickers, and Amiibo loading flow.
 */
internal class EmulationMenuController(
    private val fragment: EmulationFragment
) {
    internal var gameTranslatorManager: org.yuzu.yuzu_emu.translator.GameTranslatorManager? = null
    internal var isAmiiboPickerOpen = false
    internal var amiiboLoadJob: Job? = null
    internal var isQuickSettingsMenuOpen = false
    private val quickSettings = QuickSettings(fragment)

    private val _binding get() = fragment.bindingOrNull
    private val binding get() = fragment.bindingOrNull!!
    private val isAdded get() = fragment.isAdded
    private val context get() = fragment.context
    private val resources get() = fragment.resources
    private val parentFragmentManager get() = fragment.parentFragmentManager
    private val childFragmentManager get() = fragment.childFragmentManager
    private fun requireContext() = fragment.requireContext()
    private fun getString(@StringRes resId: Int) = fragment.getString(resId)
    private fun getString(@StringRes resId: Int, vararg formatArgs: Any) =
        fragment.getString(resId, *formatArgs)

    private val args get() = fragment.args
    private val game get() = fragment.game
    private val shouldUseCustom get() = fragment.shouldUseCustom
    private val loadAmiiboLauncher get() = fragment.loadAmiiboLauncher

    private fun onAspectRatioChanged() = fragment.onAspectRatioChanged()
    private fun toggleOverlay(enable: Boolean) = fragment.toggleOverlay(enable)

    fun destroy() {
        amiiboLoadJob?.cancel()
        amiiboLoadJob = null
        gameTranslatorManager?.onDestroy()
        gameTranslatorManager = null
        isAmiiboPickerOpen = false
        isQuickSettingsMenuOpen = false
    }

    fun showRuntimeCheatDialog() {
        val cheats = try {
            NativeLibrary.getRuntimeCheats()
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[EmulationMenuController] ${err.message ?: "error"}")
            emptyArray()
        }
        if (cheats.isEmpty()) {
            val currentGame = game ?: args.game
            if (currentGame != null) {
                CheatsDialogFragment.newInstance(currentGame)
                    .show(childFragmentManager, CheatsDialogFragment.TAG)
            }
            return
        }

        val adapter = org.yuzu.yuzu_emu.adapters.RuntimeCheatAdapter(cheats.toList())
        val dialogBinding = org.yuzu.yuzu_emu.databinding.DialogListBinding.inflate(fragment.layoutInflater)
        dialogBinding.dialogList.apply {
            layoutManager = androidx.recyclerview.widget.LinearLayoutManager(requireContext())
            this.adapter = adapter
        }
        val dialog = EdenMaterialDialog.builder(requireContext())
            .setTitle(R.string.cheats)
            .setView(dialogBinding.root)
            .setNegativeButton(R.string.disable_all_cheats, null)
            .setNeutralButton(R.string.enable_all_cheats, null)
            .setPositiveButton(R.string.close, null)
            .create()
        dialog.setOnShowListener {
            dialog.getButton(android.content.DialogInterface.BUTTON_NEGATIVE).setOnClickListener {
                adapter.setAllEnabled(false)
            }
            dialog.getButton(android.content.DialogInterface.BUTTON_NEUTRAL).setOnClickListener {
                adapter.setAllEnabled(true)
            }
        }
        dialog.show()
    }

    fun updateCheatsMenuEntry() {
        val b = _binding ?: return
        val item = b.inGameMenu.menu.findItem(R.id.menu_cheats) ?: return
        item.isVisible = try {
            NativeLibrary.getRuntimeCheats().isNotEmpty()
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[EmulationMenuController] ${err.message ?: "error"}")
            false
        } || (game != null || args.game != null)
    }

    fun addQuickSettings() {
        val sheet = binding.quickSettingsSheet
        val container = sheet.findViewById<ViewGroup>(R.id.quick_settings_container) ?: return
        val closeBtn = sheet.findViewById<View>(R.id.quick_settings_close_btn)
        closeBtn?.setOnClickListener {
            val behavior = BottomSheetBehavior.from(sheet)
            behavior.state = BottomSheetBehavior.STATE_HIDDEN
        }

        val isSharpnessFilterSelected = isSharpnessScalingFilterSelected()
        val isFsr2FilterSelected = IntSetting.RENDERER_SCALING_FILTER.getInt(needsGlobal = false) in setOf(6, 17, 18)

        container.removeAllViews()

        if (shouldUseCustom) {
            quickSettings.addPerGameConfigStatusIndicator(container)
        }

        // Section 1: Performance and graphics
        quickSettings.addSectionHeader(
            R.string.qs_section_performance_graphics,
            R.drawable.ic_qs_speed,
            container
        )

        val resChoices = if (BooleanSetting.USE_DOCKED_MODE.getBoolean()) {
            R.array.rendererResolutionNamesDocked
        } else {
            R.array.rendererResolutionNamesHandheld
        }
        quickSettings.addIntSetting(
            R.string.renderer_resolution,
            container,
            IntSetting.RENDERER_RESOLUTION,
            resChoices,
            R.array.rendererResolutionValues,
            R.drawable.ic_graphics
        )

        var fsrSliderView: View? = null
        var fsr2QualityView: View? = null
        quickSettings.addIntSetting(
            R.string.renderer_scaling_filter,
            container,
            IntSetting.RENDERER_SCALING_FILTER,
            R.array.rendererScalingFilterNames,
            R.array.rendererScalingFilterValues,
            R.drawable.ic_filter
        ) {
            val filterVal = IntSetting.RENDERER_SCALING_FILTER.getInt(needsGlobal = false)
            fsrSliderView?.visibility = View.VISIBLE
            fsr2QualityView?.visibility = if (filterVal in setOf(6, 17, 18)) View.VISIBLE else View.GONE
            try {
                NativeLibrary.applySettings()
            } catch (err: Exception) {
                Log.warning("[EmulationMenuController] ${err.message ?: "error"}")
            }
        }

        fsrSliderView = quickSettings.addSliderSetting(
            R.string.fsr_sharpness,
            container,
            IntSetting.FSR_SHARPENING_SLIDER,
            minValue = 0,
            maxValue = 100,
            units = "%"
        )
        fsrSliderView.visibility = View.VISIBLE

        fsr2QualityView = quickSettings.addIntSetting(
            R.string.fsr2_quality_mode,
            container,
            IntSetting.RENDERER_FSR2_QUALITY_MODE,
            R.array.fsr2QualityModeNames,
            R.array.fsr2QualityModeValues
        ) {
            try {
                NativeLibrary.applySettings()
            } catch (err: Exception) {
                Log.warning("[EmulationMenuController] ${err.message ?: "error"}")
            }
        }
        fsr2QualityView.visibility = if (isFsr2FilterSelected) View.VISIBLE else View.GONE

        // 1-tap FPS Limit / Turbo / Slow selector
        val limitEnabled = BooleanSetting.RENDERER_USE_SPEED_LIMIT.getBoolean(false)
        val turboActive = NativeLibrary.isTurboMode()
        val slowActive = NativeLibrary.isSlowMode()
        quickSettings.addSegmentedToggleRow(
            labelRes = R.string.qs_fps_speed_controls,
            iconRes = R.drawable.ic_qs_speed,
            options = listOf(
                QuickSettings.SegmentOption(
                    labelRes = R.string.qs_speed_limit_short,
                    isSelected = limitEnabled && !turboActive && !slowActive
                ) {
                    val nextLimit = if (turboActive || slowActive) true else !limitEnabled
                    quickSettings.ensureCustomConfigLoaded()
                    if (!nextLimit) {
                        NativeLibrary.setTurboSpeedLimit(false)
                        NativeLibrary.setSlowSpeedLimit(false)
                    } else {
                        NativeLibrary.setTurboSpeedLimit(false)
                        NativeLibrary.setSlowSpeedLimit(false)
                    }
                    BooleanSetting.RENDERER_USE_SPEED_LIMIT.setBoolean(nextLimit)
                    NativeLibrary.setStandardSpeedLimit(nextLimit)
                    NativeConfig.saveGlobalConfig()
                    addQuickSettings()
                },
                QuickSettings.SegmentOption(
                    labelRes = R.string.qs_speed_turbo_short,
                    isSelected = turboActive,
                    isEnabled = limitEnabled
                ) {
                    val next = !turboActive
                    if (next) NativeLibrary.setSlowSpeedLimit(false)
                    NativeLibrary.setTurboSpeedLimit(next)
                    addQuickSettings()
                },
                QuickSettings.SegmentOption(
                    labelRes = R.string.qs_speed_slow_short,
                    isSelected = slowActive,
                    isEnabled = limitEnabled
                ) {
                    val next = !slowActive
                    if (next) NativeLibrary.setTurboSpeedLimit(false)
                    NativeLibrary.setSlowSpeedLimit(next)
                    addQuickSettings()
                }
            ),
            container = container
        )

        quickSettings.addSliderSetting(
            R.string.frame_limit_slider,
            container,
            ShortSetting.RENDERER_SPEED_LIMIT,
            minValue = 0,
            maxValue = 1000,
            units = "%"
        )

        quickSettings.addIntSetting(
            R.string.qs_gpu_accuracy,
            container,
            IntSetting.RENDERER_ACCURACY,
            R.array.rendererAccuracyNames,
            R.array.rendererAccuracyValues,
            R.drawable.ic_qs_gpu_accuracy
        )

        // Hook slots for Post-Processing Effects (#114) and Flush Memory (#115)
        val perfActions = mutableListOf<QuickSettings.QuickAction>()
        perfActions.add(
            QuickSettings.QuickAction(
                labelRes = R.string.qs_post_processing_effects,
                iconRes = R.drawable.ic_menu_post_fx,
                onClick = { openPostProcessingDialog() }
            )
        )
        if (isFlushMemoryButtonVisible()) {
            perfActions.add(
                QuickSettings.QuickAction(
                    labelRes = R.string.qs_flush_memory,
                    iconRes = R.drawable.ic_qs_flush_memory,
                    onClick = { triggerFlushMemory() }
                )
            )
        }
        quickSettings.addActionGrid(container, perfActions)

        quickSettings.addCollapsibleGroup(
            R.string.qs_advanced_graphics_toggle,
            R.drawable.ic_tune,
            container,
            initiallyExpanded = false
        ) { adv ->
            quickSettings.addButton(
                R.string.fast_forward_toggle,
                R.drawable.ic_arrow_forward,
                adv
            ) {
                fragment.toggleFastForward()
            }
            quickSettings.addSliderSetting(
                R.string.frame_skip,
                adv,
                IntSetting.RENDERER_FRAME_SKIP,
                minValue = 0,
                maxValue = 3,
                units = ""
            )
            quickSettings.addIntSetting(
                R.string.renderer_aspect_ratio,
                adv,
                IntSetting.RENDERER_ASPECT_RATIO,
                R.array.rendererAspectRatioNames,
                R.array.rendererAspectRatioValues
            ) { onAspectRatioChanged() }
            quickSettings.addIntSetting(
                R.string.renderer_anti_aliasing,
                adv,
                IntSetting.RENDERER_ANTI_ALIASING,
                R.array.rendererAntiAliasingNames,
                R.array.rendererAntiAliasingValues
            )
            quickSettings.addIntSetting(
                R.string.nx2_frames_ahead,
                adv,
                IntSetting.NX2_FRAMES_AHEAD,
                R.array.nx2FramesAheadNames,
                R.array.nx2FramesAheadValues
            )
            quickSettings.addIntSetting(
                R.string.post_processing_shader,
                adv,
                IntSetting.RENDERER_POST_PROCESSING_SHADER,
                R.array.postProcessingShaderNames,
                R.array.postProcessingShaderValues
            )
            quickSettings.addIntSetting(
                R.string.dyna_state,
                adv,
                IntSetting.RENDERER_DYNA_STATE,
                R.array.dynaStateEntries,
                R.array.dynaStateValues
            )
            quickSettings.addIntSetting(
                R.string.astc_recompression,
                adv,
                IntSetting.ASTC_RECOMPRESSION,
                R.array.astcRecompressionNames,
                R.array.astcRecompressionValues
            )
            quickSettings.addIntSetting(
                R.string.renderer_vsync,
                adv,
                IntSetting.RENDERER_VSYNC,
                R.array.rendererVSyncNames,
                R.array.rendererVSyncValues
            )
            quickSettings.addBooleanSetting(
                R.string.renderer_asynchronous_shaders,
                adv,
                BooleanSetting.RENDERER_ASYNCHRONOUS_SHADERS
            )
            quickSettings.addBooleanSetting(
                R.string.enable_fast_gpu_time,
                adv,
                BooleanSetting.ENABLE_FAST_GPU_TIME
            )
            quickSettings.addBooleanSetting(
                R.string.renderer_reactive_flushing,
                adv,
                BooleanSetting.RENDERER_REACTIVE_FLUSHING
            )
            quickSettings.addBooleanSetting(
                R.string.barrier_feedback_loops,
                adv,
                BooleanSetting.RENDERER_BARRIER_FEEDBACK_LOOPS
            )
            quickSettings.addBooleanSetting(
                R.string.enable_gpu_buffer_readback,
                adv,
                BooleanSetting.ENABLE_GPU_BUFFER_READBACK
            )
            quickSettings.addBooleanSetting(
                R.string.fix_bloom_effects,
                adv,
                BooleanSetting.FIX_BLOOM_EFFECTS
            )
            quickSettings.addBooleanSetting(
                R.string.frame_gen,
                adv,
                BooleanSetting.RENDERER_FRAME_GEN
            )
            quickSettings.addSliderSetting(
                R.string.audio_volume,
                adv,
                org.yuzu.yuzu_emu.features.settings.model.ByteSetting.AUDIO_VOLUME,
                minValue = 0,
                maxValue = 200,
                units = "%"
            )
            quickSettings.addBooleanSetting(
                R.string.mute,
                adv,
                BooleanSetting.AUDIO_MUTED
            )
            quickSettings.addIntSetting(
                R.string.cpu_backend,
                adv,
                IntSetting.CPU_BACKEND,
                R.array.cpuBackendArm64Names,
                R.array.cpuBackendArm64Values
            )
            quickSettings.addBooleanSetting(
                R.string.airplane_mode,
                adv,
                BooleanSetting.AIRPLANE_MODE
            )
            quickSettings.addBooleanSetting(
                R.string.eco_thermal_mode,
                adv,
                BooleanSetting.ECO_THERMAL_MODE
            )
            quickSettings.addBooleanSetting(
                R.string.eco_frame_pacing,
                adv,
                BooleanSetting.ECO_FRAME_PACING
            )
            quickSettings.addBooleanSetting(
                R.string.storm_thermal_governor,
                adv,
                BooleanSetting.STORM_THERMAL_GOVERNOR
            )
            quickSettings.addBooleanSetting(
                R.string.storm_lowend_turbo,
                adv,
                BooleanSetting.STORM_LOWEND_TURBO
            )
            quickSettings.addBooleanSetting(
                R.string.auto_60fps_unlock,
                adv,
                BooleanSetting.AUTO_60FPS_UNLOCK
            )
            quickSettings.addBooleanSetting(
                R.string.auto_aspect_ratio_patch,
                adv,
                BooleanSetting.AUTO_ASPECT_RATIO_PATCH
            )
        }

        // Section 2: Controls and input
        quickSettings.addSectionHeader(
            R.string.qs_section_controls_input,
            R.drawable.ic_controller,
            container
        )

        val isDocked = BooleanSetting.USE_DOCKED_MODE.getBoolean(needsGlobal = false)
        quickSettings.addSegmentedToggleRow(
            labelRes = R.string.qs_console_mode,
            options = listOf(
                QuickSettings.SegmentOption(
                    labelRes = R.string.qs_console_mode_docked,
                    iconRes = R.drawable.ic_qs_docked,
                    isSelected = isDocked
                ) {
                    if (!isDocked) {
                        quickSettings.ensureCustomConfigLoaded()
                        if (NativeConfig.isPerGameConfigLoaded()) {
                            BooleanSetting.USE_DOCKED_MODE.global = false
                        }
                        BooleanSetting.USE_DOCKED_MODE.setBoolean(true)
                        if (NativeInput.getStyleIndex(0) == NpadStyleIndex.Handheld) {
                            NativeInput.setStyleIndex(0, NpadStyleIndex.Fullkey)
                        }
                        NativeConfig.savePerGameConfig()
                        NativeConfig.saveGlobalConfig()
                        try {
                            NativeLibrary.applySettings()
                        } catch (err: Exception) {
                            Log.warning("[EmulationMenuController] ${err.message ?: "error"}")
                        }
                        addQuickSettings()
                    }
                },
                QuickSettings.SegmentOption(
                    labelRes = R.string.qs_console_mode_handheld,
                    iconRes = R.drawable.ic_qs_handheld,
                    isSelected = !isDocked
                ) {
                    if (isDocked) {
                        quickSettings.ensureCustomConfigLoaded()
                        if (NativeConfig.isPerGameConfigLoaded()) {
                            BooleanSetting.USE_DOCKED_MODE.global = false
                        }
                        BooleanSetting.USE_DOCKED_MODE.setBoolean(false)
                        NativeConfig.savePerGameConfig()
                        NativeConfig.saveGlobalConfig()
                        try {
                            NativeLibrary.applySettings()
                        } catch (err: Exception) {
                            Log.warning("[EmulationMenuController] ${err.message ?: "error"}")
                        }
                        addQuickSettings()
                    }
                }
            ),
            container = container
        )

        quickSettings.addBooleanSetting(
            R.string.emulation_show_overlay,
            container,
            BooleanSetting.SHOW_INPUT_OVERLAY,
            R.drawable.ic_overlay
        ) { isVisible ->
            toggleOverlay(isVisible)
        }

        quickSettings.addCustomToggle(
            R.string.emulation_swap_stick_dpad,
            org.yuzu.yuzu_emu.utils.InputHandler.isStickDpadSwapped,
            true,
            container,
            R.drawable.ic_sync
        ) { _ ->
            val swapped = org.yuzu.yuzu_emu.utils.InputHandler.toggleStickDpadSwap()
            Toast.makeText(
                requireContext(),
                getString(
                    if (swapped) R.string.emulation_swap_stick_dpad_enabled
                    else R.string.emulation_swap_stick_dpad_disabled
                ),
                Toast.LENGTH_SHORT
            ).show()
        }

        quickSettings.addSliderSetting(
            R.string.qs_overlay_scale,
            container,
            IntSetting.OVERLAY_SCALE,
            minValue = 50,
            maxValue = 150,
            units = "%",
            perGameScoped = false
        ) {
            binding.surfaceInputOverlay.refreshControls()
        }

        quickSettings.addSliderSetting(
            R.string.qs_overlay_opacity,
            container,
            IntSetting.OVERLAY_OPACITY,
            minValue = 0,
            maxValue = 100,
            units = "%",
            perGameScoped = false
        ) {
            binding.surfaceInputOverlay.refreshControls()
        }

        quickSettings.addBooleanSetting(
            R.string.emulation_haptics,
            container,
            BooleanSetting.HAPTIC_FEEDBACK
        )

        // Section 3: Utilities
        quickSettings.addSectionHeader(
            R.string.qs_section_utilities,
            R.drawable.ic_build,
            container
        )

        val prefs = androidx.preference.PreferenceManager.getDefaultSharedPreferences(requireContext())
        val floatingTranslateOn = prefs.getBoolean("translator_enable_floating_button", false)
        val perfOverlayOn = BooleanSetting.SHOW_PERFORMANCE_OVERLAY.getBoolean(false)

        quickSettings.addActionGrid(
            container,
            listOf(
                QuickSettings.QuickAction(
                    labelRes = R.string.qs_action_translate,
                    iconRes = R.drawable.ic_languages,
                    onClick = {
                        closeDrawers()
                        gameTranslatorManager?.triggerTranslation(binding.surfaceEmulation)
                    }
                ),
                QuickSettings.QuickAction(
                    labelRes = R.string.qs_action_amiibo,
                    iconRes = R.drawable.ic_nfc,
                    onClick = {
                        closeDrawers()
                        handleLoadAmiiboSelection()
                    }
                ),
                QuickSettings.QuickAction(
                    labelRes = R.string.qs_action_quick_save,
                    iconRes = R.drawable.ic_save,
                    onClick = {
                        closeDrawers()
                        fragment.quickSaveSlot(1)
                    }
                ),
                QuickSettings.QuickAction(
                    labelRes = R.string.qs_action_quick_load,
                    iconRes = R.drawable.ic_menu_quick_load,
                    onClick = {
                        closeDrawers()
                        fragment.quickLoadSlot(1)
                    }
                ),
                QuickSettings.QuickAction(
                    labelRes = R.string.qs_action_screenshot,
                    iconRes = R.drawable.ic_qs_screenshot,
                    onClick = {
                        closeDrawers()
                        fragment.captureScreenshotToGallery()
                    }
                ),
                QuickSettings.QuickAction(
                    labelRes = R.string.qs_perf_overlay_short,
                    iconRes = R.drawable.ic_qs_perf_overlay,
                    isActive = perfOverlayOn,
                    onClick = {
                        val next = !BooleanSetting.SHOW_PERFORMANCE_OVERLAY.getBoolean(false)
                        BooleanSetting.SHOW_PERFORMANCE_OVERLAY.setBoolean(next)
                        NativeConfig.saveGlobalConfig()
                        binding.showStatsOverlayText.visibility = if (next) View.VISIBLE else View.GONE
                        addQuickSettings()
                    }
                )
            )
        )

        quickSettings.addCustomToggle(
            R.string.qs_floating_translate_short,
            floatingTranslateOn,
            true,
            container,
            R.drawable.ic_translate_floating
        ) { checked ->
            prefs.edit().putBoolean("translator_enable_floating_button", checked).apply()
            binding.buttonFloatingTranslate.isVisible = checked
            if (checked) {
                binding.buttonFloatingTranslate.invalidate()
            }
        }

        quickSettings.addBooleanSetting(
            R.string.qs_floating_save_load_short,
            container,
            BooleanSetting.SHOW_QUICK_SAVE_LOAD_OVERLAY
        ) { visible ->
            binding.layoutFloatingSaveLoad.visibility = if (visible) View.VISIBLE else View.GONE
        }

        quickSettings.addBooleanSetting(
            R.string.show_soc_overlay,
            container,
            BooleanSetting.SHOW_SOC_OVERLAY
        ) { isVisible ->
            binding.showSocOverlayText.visibility = if (isVisible) View.VISIBLE else View.GONE
        }

        quickSettings.addBooleanSetting(
            R.string.show_device_load_overlay,
            container,
            BooleanSetting.SHOW_DEVICE_LOAD_OVERLAY
        ) { isVisible ->
            binding.showLoadOverlayText.visibility = if (isVisible) View.VISIBLE else View.GONE
        }

        quickSettings.addButton(
            R.string.settings_profiles_title,
            R.drawable.ic_folder_open,
            container
        ) {
            SettingsProfilesDialogFragment.newInstance()
                .show(childFragmentManager, SettingsProfilesDialogFragment.TAG)
        }

        quickSettings.wireFocusNavigation(container)
    }

    fun isFlushMemoryButtonVisible(): Boolean {
        return org.yuzu.yuzu_emu.dialogs.QuickSettingsHooks.isFlushMemoryEnabled?.invoke() ?: false
    }

    fun openPostProcessingDialog() {
        closeDrawers()
        val hook = org.yuzu.yuzu_emu.dialogs.QuickSettingsHooks.onOpenPostProcessingDialog
        if (hook != null) {
            hook.invoke(fragment)
            return
        }
        // Fallback: built-in RetroArch post-processing shader picker
        val names = resources.getStringArray(R.array.postProcessingShaderNames)
        val values = resources.getIntArray(R.array.postProcessingShaderValues)
        val currentVal = IntSetting.RENDERER_POST_PROCESSING_SHADER.getInt(needsGlobal = false)
        val currentIndex = values.indexOf(currentVal).coerceAtLeast(0)
        EdenMaterialDialog.builder(requireContext())
            .setTitle(R.string.qs_post_processing_effects)
            .setSingleChoiceItems(names, currentIndex) { dialog, which ->
                IntSetting.RENDERER_POST_PROCESSING_SHADER.setInt(values[which])
                if (NativeConfig.isPerGameConfigLoaded()) {
                    NativeConfig.savePerGameConfig()
                } else {
                    NativeConfig.saveGlobalConfig()
                }
                try {
                    NativeLibrary.applySettings()
                } catch (err: Exception) {
                    Log.warning("[EmulationMenuController] ${err.message ?: "error"}")
                }
                dialog.dismiss()
            }
            .setNegativeButton(android.R.string.cancel, null)
            .show()
    }

    fun triggerFlushMemory() {
        val hook = org.yuzu.yuzu_emu.dialogs.QuickSettingsHooks.onFlushMemory
        if (hook != null) {
            hook.invoke(fragment)
        } else {
            showEdenSnackbar(getString(R.string.qs_flush_memory_unavailable), false)
        }
    }

    private fun isSharpnessScalingFilterSelected(): Boolean {
        val selectedFilter = IntSetting.RENDERER_SCALING_FILTER.getInt()
        return selectedFilter in setOf(6, 17, 18) || selectedFilter in resolveSharpnessScalingFilterValues()
    }

    private fun resolveSharpnessScalingFilterValues(): Set<Int> {
        val names = resources.getStringArray(R.array.rendererScalingFilterNames)
        val values = resources.getIntArray(R.array.rendererScalingFilterValues)
        val sharpnessFilterNames = setOf(
            getString(R.string.scaling_filter_fsr),
            getString(R.string.scaling_filter_fsr3),
        )
        return names.asSequence()
            .mapIndexedNotNull { index, name ->
                if (name in sharpnessFilterNames && index in values.indices) values[index] else null
            }
            .toSet()
    }

    fun isQuickSettingsOpen(): Boolean {
        val b = _binding ?: return false
        val behavior = BottomSheetBehavior.from(b.quickSettingsSheet)
        return behavior.state != BottomSheetBehavior.STATE_HIDDEN
    }

    fun openQuickSettingsMenu() {
        val b = _binding ?: return
        b.drawerLayout.closeDrawer(b.inGameMenu)
        addQuickSettings()
        val sheet = b.quickSettingsSheet
        val isLandscape = resources.configuration.orientation == Configuration.ORIENTATION_LANDSCAPE
        val dm = resources.displayMetrics
        val behavior = BottomSheetBehavior.from(sheet)
        val lp = sheet.layoutParams
        if (lp is androidx.coordinatorlayout.widget.CoordinatorLayout.LayoutParams) {
            if (isLandscape) {
                lp.width = minOf((dm.widthPixels * 0.36f).toInt(), (360 * dm.density).toInt())
                lp.height = ViewGroup.LayoutParams.MATCH_PARENT
                lp.gravity = android.view.Gravity.END or android.view.Gravity.TOP
                sheet.alpha = 0.94f
                behavior.peekHeight = dm.heightPixels
                behavior.skipCollapsed = true
            } else {
                lp.width = ViewGroup.LayoutParams.MATCH_PARENT
                lp.height = ViewGroup.LayoutParams.WRAP_CONTENT
                lp.gravity = android.view.Gravity.BOTTOM or android.view.Gravity.CENTER_HORIZONTAL
                sheet.alpha = 0.97f
                behavior.peekHeight = (dm.heightPixels * 0.62f).toInt()
                behavior.skipCollapsed = false
                behavior.maxHeight = (dm.heightPixels * 0.68f).toInt()
            }
            sheet.layoutParams = lp
        }
        behavior.state = BottomSheetBehavior.STATE_EXPANDED
        sheet.post {
            sheet.findViewById<View>(R.id.quick_settings_close_btn)?.requestFocus()
        }
    }

    fun closeDrawers() {
        val b = _binding ?: return
        try {
            b.drawerLayout.closeDrawers()
            val behavior = BottomSheetBehavior.from(b.quickSettingsSheet)
            if (behavior.state != BottomSheetBehavior.STATE_HIDDEN) {
                behavior.state = BottomSheetBehavior.STATE_HIDDEN
            }
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[EmulationMenuController] ${err.message ?: "error"}") }
    }

    fun updateQuickOverlayMenuEntry(isVisible: Boolean) {
        // Touch overlay toggle now lives solely in Quick Settings (zero sidebar duplication).
    }

    fun updatePauseMenuEntry(isPaused: Boolean) {
        val b = _binding ?: return
        val pauseItem = b.inGameMenu.menu.findItem(R.id.menu_pause_emulation) ?: return
        if (isPaused) {
            pauseItem.title = getString(R.string.emulation_unpause)
            pauseItem.icon = ResourcesCompat.getDrawable(
                resources,
                R.drawable.ic_play,
                requireContext().theme
            )
        } else {
            pauseItem.title = getString(R.string.emulation_pause)
            pauseItem.icon = ResourcesCompat.getDrawable(
                resources,
                R.drawable.ic_pause,
                requireContext().theme
            )
        }
    }

    fun setupFloatingTranslateButton() {
        val b = _binding ?: return
        val prefs = androidx.preference.PreferenceManager.getDefaultSharedPreferences(requireContext())
        val enabled = prefs.getBoolean("translator_enable_floating_button", false)
        b.buttonFloatingTranslate.isVisible = enabled
        if (enabled) {
            b.buttonFloatingTranslate.invalidate()
        }
        b.buttonFloatingTranslate.onSingleTap = {
            if (b.translationOverlay.isVisible) {
                b.translationOverlay.clear()
            } else {
                gameTranslatorManager?.triggerTranslation(b.surfaceEmulation)
            }
        }
        b.buttonFloatingTranslate.onLongPress = {
            showQuickTranslatorMenu()
        }
    }

    fun showQuickTranslatorMenu() {
        val b = _binding ?: return
        val prefs = androidx.preference.PreferenceManager.getDefaultSharedPreferences(requireContext())
        val curEngine = prefs.getString("translator_engine", "google") ?: "google"
        val curTriggerMode = prefs.getString("translator_trigger_mode", "on_demand") ?: "on_demand"
        var isAutoTranslate = curTriggerMode == "auto_screen_change"
        var autoSpeak = prefs.getBoolean("translator_auto_speak", false)

        val menuBinding = org.yuzu.yuzu_emu.databinding.DialogQuickTranslatorMenuBinding.inflate(fragment.layoutInflater)

        val engineNames = mapOf(
            "google" to "Google Translate",
            "yandex" to getString(R.string.translator_engine_yandex),
            "lingva" to "Lingva Neural",
            "deepl" to "DeepL Neural",
            "libre" to "LibreTranslate",
            "mymemory" to "MyMemory",
            "custom_ai" to getString(R.string.translator_engine_custom_ai)
        )
        menuBinding.textCurrentEngine.text = engineNames[curEngine] ?: curEngine

        menuBinding.switchAutoTranslate.isChecked = isAutoTranslate
        menuBinding.textAutoTranslateStatus.text = if (isAutoTranslate) getString(R.string.translator_quick_auto_on) else getString(R.string.translator_quick_auto_off)

        menuBinding.switchTts.isChecked = autoSpeak
        menuBinding.textTtsStatus.text = if (autoSpeak) getString(R.string.translator_quick_tts_on) else getString(R.string.translator_quick_tts_off)

        val dialog = EdenMaterialDialog.builder(requireContext())
            .setView(menuBinding.root)
            .create()

        menuBinding.itemTranslateNow.setOnClickListener {
            dialog.dismiss()
            gameTranslatorManager?.triggerTranslation(b.surfaceEmulation)
        }

        val toggleAutoTranslate = {
            isAutoTranslate = !isAutoTranslate
            val newMode = if (isAutoTranslate) "auto_screen_change" else "on_demand"
            prefs.edit().putString("translator_trigger_mode", newMode).apply()
            menuBinding.switchAutoTranslate.isChecked = isAutoTranslate
            menuBinding.textAutoTranslateStatus.text = if (isAutoTranslate) getString(R.string.translator_quick_auto_on) else getString(R.string.translator_quick_auto_off)
            if (isAutoTranslate) {
                gameTranslatorManager?.startAutoTranslateLoop(b.surfaceEmulation)
                showEdenSnackbar(getString(R.string.translator_snack_auto_on), true)
            } else {
                gameTranslatorManager?.stopAutoTranslateLoop()
                showEdenSnackbar(getString(R.string.translator_snack_auto_off), true)
            }
        }
        menuBinding.itemAutoTranslate.setOnClickListener { toggleAutoTranslate() }

        menuBinding.itemEnginePicker.setOnClickListener {
            dialog.dismiss()
            showQuickEnginePicker()
        }

        menuBinding.itemEditRegions.setOnClickListener {
            dialog.dismiss()
            b.translationOverlay.enterRegionEditMode()
        }

        val toggleTts = {
            autoSpeak = !autoSpeak
            prefs.edit().putBoolean("translator_auto_speak", autoSpeak).apply()
            menuBinding.switchTts.isChecked = autoSpeak
            menuBinding.textTtsStatus.text = if (autoSpeak) getString(R.string.translator_quick_tts_on) else getString(R.string.translator_quick_tts_off)
            showEdenSnackbar(if (autoSpeak) getString(R.string.translator_snack_tts_on) else getString(R.string.translator_snack_tts_off), true)
        }
        menuBinding.itemTtsVoice.setOnClickListener { toggleTts() }

        var enableFloating = prefs.getBoolean("translator_enable_floating_button", true)
        menuBinding.switchFloatingBtn.isChecked = enableFloating
        menuBinding.textFloatingBtnStatus.text = if (enableFloating) getString(R.string.translator_quick_float_on) else getString(R.string.translator_quick_float_off)
        val toggleFloating = {
            enableFloating = !enableFloating
            prefs.edit().putBoolean("translator_enable_floating_button", enableFloating).apply()
            menuBinding.switchFloatingBtn.isChecked = enableFloating
            menuBinding.textFloatingBtnStatus.text = if (enableFloating) getString(R.string.translator_quick_float_on) else getString(R.string.translator_quick_float_off)
            setupFloatingTranslateButton()
            showEdenSnackbar(if (enableFloating) getString(R.string.translator_snack_float_on) else getString(R.string.translator_snack_float_off), true)
        }
        menuBinding.itemFloatingBtn.setOnClickListener { toggleFloating() }

        menuBinding.buttonAllSettings.setOnClickListener {
            dialog.dismiss()
            val settingsDlg = org.yuzu.yuzu_emu.translator.ui.TranslationSettingsDialogFragment.newInstance()
            settingsDlg.onSettingsChanged = { setupFloatingTranslateButton() }
            settingsDlg.onConfigureRegionsRequested = { b.translationOverlay.enterRegionEditMode() }
            settingsDlg.show(childFragmentManager, org.yuzu.yuzu_emu.translator.ui.TranslationSettingsDialogFragment.TAG)
        }

        dialog.show()
        dialog.window?.let { window ->
            val dm = resources.displayMetrics
            val isLandscape = resources.configuration.orientation == android.content.res.Configuration.ORIENTATION_LANDSCAPE
            val width = if (isLandscape) (dm.widthPixels * 0.65).toInt() else (dm.widthPixels * 0.92).toInt()
            val height = if (isLandscape) (dm.heightPixels * 0.90).toInt() else (dm.heightPixels * 0.85).toInt()
            window.setLayout(width, height)
            window.setBackgroundDrawableResource(android.R.color.transparent)
        }
    }

    fun showQuickEnginePicker() {
        val prefs = androidx.preference.PreferenceManager.getDefaultSharedPreferences(requireContext())
        val engines = listOf(
            "google" to getString(R.string.translator_engine_google),
            "yandex" to getString(R.string.translator_engine_yandex),
            "lingva" to getString(R.string.translator_engine_lingva),
            "deepl" to "DeepL Neural API",
            "libre" to "LibreTranslate (Open-Source)",
            "mymemory" to "MyMemory Translated",
            "custom_ai" to getString(R.string.translator_engine_custom_ai)
        )
        val curEngine = prefs.getString("translator_engine", "google") ?: "google"
        val selectedIdx = engines.indexOfFirst { it.first == curEngine }.coerceAtLeast(0)

        EdenMaterialDialog.builder(requireContext())
            .setTitle(getString(R.string.translator_dialog_select_model))
            .setSingleChoiceItems(engines.map { it.second }.toTypedArray(), selectedIdx) { dialog, which ->
                val chosen = engines[which].first
                prefs.edit().putString("translator_engine", chosen).apply()
                android.widget.Toast.makeText(requireContext(), getString(R.string.translator_toast_model_selected_fmt, engines[which].second), android.widget.Toast.LENGTH_SHORT).show()
                dialog.dismiss()
            }
            .setNegativeButton(android.R.string.cancel, null)
            .show()
    }

    fun showEdenSnackbar(text: String, isSuccess: Boolean = true) {
        val surface = _binding?.surfaceEmulation ?: return
        try {
            val snackbar = com.google.android.material.snackbar.Snackbar.make(surface, text, com.google.android.material.snackbar.Snackbar.LENGTH_SHORT)
            val surfaceVar = com.google.android.material.color.MaterialColors.getColor(surface, com.google.android.material.R.attr.colorSurfaceVariant)
            val textColor = if (isSuccess) {
                com.google.android.material.color.MaterialColors.getColor(surface, com.google.android.material.R.attr.colorPrimary)
            } else {
                com.google.android.material.color.MaterialColors.getColor(surface, com.google.android.material.R.attr.colorError)
            }
            snackbar.view.setBackgroundResource(R.drawable.eden_card_background)
            snackbar.view.backgroundTintList = android.content.res.ColorStateList.valueOf(surfaceVar)
            val textView = snackbar.view.findViewById<android.widget.TextView>(com.google.android.material.R.id.snackbar_text)
            textView?.setTextColor(textColor)
            textView?.setTypeface(null, android.graphics.Typeface.BOLD)
            snackbar.show()
        } catch (err: Exception) {
            Log.warning("[EmulationMenuController] ${err.message ?: "error"}")
        }
    }

    fun handleLoadAmiiboSelection(): Boolean {
        val binding = _binding ?: return true

        binding.inGameMenu.requestFocus()

        if (!NativeLibrary.isRunning()) {
            showAmiiboDialog(R.string.amiibo_wrong_state)
            return true
        }

        if (AmiiboState.fromValue(NativeLibrary.getVirtualAmiiboState()) == AmiiboState.TagNearby) {
            amiiboLoadJob?.cancel()
            NativeInput.onRemoveNfcTag()
            showAmiiboDialog(R.string.amiibo_removed_message)
            return true
        }

        binding.drawerLayout.close()

        val dialogBinding = org.yuzu.yuzu_emu.databinding.DialogAmiiboSelectionBinding.inflate(fragment.layoutInflater)
        val dialog = EdenMaterialDialog.builder(requireContext())
            .setView(dialogBinding.root)
            .create()
        dialog.window?.setBackgroundDrawable(android.graphics.drawable.ColorDrawable(android.graphics.Color.TRANSPARENT))

        dialogBinding.cardAmiiboDatabase.setOnClickListener {
            dialog.dismiss()
            AmiiboDialogFragment.newInstance(
                isEmulating = true,
                gameTitle = game?.title ?: "",
                titleId = game?.programId ?: ""
            ).show(parentFragmentManager, AmiiboDialogFragment.TAG)
        }

        dialogBinding.cardAmiiboFile.setOnClickListener {
            dialog.dismiss()
            isAmiiboPickerOpen = true
            loadAmiiboLauncher.launch(AMIIBO_MIME_TYPES)
        }

        dialogBinding.btnCancelAmiibo.setOnClickListener {
            dialog.dismiss()
        }

        dialog.show()
        return true
    }

    fun handleAmiiboLoadResult(result: Int) {
        when (AmiiboLoadResult.fromValue(result)) {
            AmiiboLoadResult.Success -> {
                if (!isAdded) {
                    return
                }
                Toast.makeText(
                    requireContext(),
                    getString(R.string.amiibo_load_success),
                    Toast.LENGTH_SHORT
                ).show()
            }

            AmiiboLoadResult.UnableToLoad -> showAmiiboDialog(R.string.amiibo_in_use)
            AmiiboLoadResult.NotAnAmiibo -> showAmiiboDialog(R.string.amiibo_not_valid)
            AmiiboLoadResult.WrongDeviceState -> showAmiiboDialog(R.string.amiibo_wrong_state)
            AmiiboLoadResult.Unknown -> showAmiiboDialog(R.string.amiibo_unknown_error)
        }
    }

    fun showAmiiboDialog(@StringRes messageRes: Int) {
        if (!isAdded) {
            return
        }

        EdenMaterialDialog.builder(requireContext())
            .setTitle(R.string.amiibo_title)
            .setMessage(messageRes)
            .setPositiveButton(R.string.ok, null)
            .show()
    }

    suspend fun readAmiiboFile(uri: Uri): ByteArray? =
        withContext(Dispatchers.IO) {
            val resolver = context?.contentResolver ?: return@withContext null
            try {
                resolver.openInputStream(uri)?.use { stream ->
                    val buffer = ByteArrayOutputStream()
                    val chunk = ByteArray(DEFAULT_BUFFER_SIZE)
                    while (true) {
                        coroutineContext.ensureActive()
                        val read = stream.read(chunk)
                        if (read == -1) {
                            break
                        }
                        buffer.write(chunk, 0, read)
                    }
                    buffer.toByteArray()
                }
            } catch (ce: CancellationException) {
                throw ce
            } catch (e: Exception) {
                Log.error("[EmulationFragment] Failed to read amiibo: ${e.message}")
                null
            }
        }

    fun showQuickResolutionDialog() {
        val resChoices = if (BooleanSetting.USE_DOCKED_MODE.getBoolean()) {
            R.array.rendererResolutionNamesDocked
        } else {
            R.array.rendererResolutionNamesHandheld
        }
        val names = resources.getStringArray(resChoices)
        val values = resources.getIntArray(R.array.rendererResolutionValues)
        val currentVal = IntSetting.RENDERER_RESOLUTION.getInt(needsGlobal = false)
        val currentIndex = values.indexOf(currentVal).coerceAtLeast(0)

        EdenMaterialDialog.builder(requireContext())
            .setTitle(R.string.renderer_resolution)
            .setSingleChoiceItems(names, currentIndex) { dialog, which ->
                IntSetting.RENDERER_RESOLUTION.setInt(values[which])
                if (NativeConfig.isPerGameConfigLoaded()) {
                    NativeConfig.savePerGameConfig()
                } else {
                    NativeConfig.saveGlobalConfig()
                }
                try {
                    NativeLibrary.applySettings()
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[EmulationMenuController] ${err.message ?: "error"}") }
                dialog.dismiss()
            }
            .setNegativeButton(android.R.string.cancel, null)
            .show()
    }

    fun showQuickScalingFilterDialog() {
        val names = resources.getStringArray(R.array.rendererScalingFilterNames)
        val values = resources.getIntArray(R.array.rendererScalingFilterValues)
        val currentVal = IntSetting.RENDERER_SCALING_FILTER.getInt(needsGlobal = false)
        val currentIndex = values.indexOf(currentVal).coerceAtLeast(0)

        EdenMaterialDialog.builder(requireContext())
            .setTitle(R.string.renderer_scaling_filter)
            .setSingleChoiceItems(names, currentIndex) { dialog, which ->
                IntSetting.RENDERER_SCALING_FILTER.setInt(values[which])
                if (NativeConfig.isPerGameConfigLoaded()) {
                    NativeConfig.savePerGameConfig()
                } else {
                    NativeConfig.saveGlobalConfig()
                }
                try {
                    NativeLibrary.applySettings()
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[EmulationMenuController] ${err.message ?: "error"}") }
                dialog.dismiss()
            }
            .setNegativeButton(android.R.string.cancel, null)
            .show()
    }

    fun toggleQuickSpeedLimit() {
        val isTurbo = NativeLibrary.isTurboMode()
        NativeLibrary.setTurboSpeedLimit(!isTurbo)
        val msg = getString(if (!isTurbo) R.string.speed_limit_turbo_on else R.string.speed_limit_normal)
        showEdenSnackbar(msg, true)
    }

    private enum class AmiiboState(val value: Int) {
        Disabled(0),
        Initialized(1),
        WaitingForAmiibo(2),
        TagNearby(3);

        companion object {
            fun fromValue(value: Int): AmiiboState =
                entries.firstOrNull { it.value == value } ?: Disabled
        }
    }

    enum class AmiiboLoadResult(val value: Int) {
        Success(0),
        UnableToLoad(1),
        NotAnAmiibo(2),
        WrongDeviceState(3),
        Unknown(4);

        companion object {
            fun fromValue(value: Int): AmiiboLoadResult =
                entries.firstOrNull { it.value == value } ?: Unknown
        }
    }

    companion object {
        private val AMIIBO_MIME_TYPES =
            arrayOf("application/octet-stream", "application/x-binary", "*/*")
    }
}
