// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import android.content.Intent
import android.os.SystemClock
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.ViewConfiguration
import android.widget.TextView
import android.widget.Toast
import androidx.activity.OnBackPressedCallback
import androidx.core.content.res.ResourcesCompat
import androidx.core.view.isVisible
import androidx.drawerlayout.widget.DrawerLayout
import androidx.drawerlayout.widget.DrawerLayout.DrawerListener
import androidx.lifecycle.lifecycleScope
import androidx.navigation.findNavController
import androidx.preference.PreferenceManager
import androidx.window.layout.WindowInfoTracker
import com.google.android.material.bottomsheet.BottomSheetBehavior
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import org.yuzu.yuzu_emu.utils.EdenMaterialDialog
import kotlin.coroutines.resume
import kotlin.coroutines.suspendCoroutine
import kotlin.math.hypot
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.yuzu.yuzu_emu.HomeNavigationDirections
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.activities.EmulationActivity
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.features.settings.model.Settings
import org.yuzu.yuzu_emu.features.settings.utils.SettingsFile
import org.yuzu.yuzu_emu.translator.GameTranslatorManager
import org.yuzu.yuzu_emu.translator.ui.TranslationSettingsDialogFragment
import org.yuzu.yuzu_emu.utils.CustomSettingsHandler
import org.yuzu.yuzu_emu.utils.DirectoryInitialization
import org.yuzu.yuzu_emu.utils.GameIconUtils
import org.yuzu.yuzu_emu.utils.GpuDriverHelper
import org.yuzu.yuzu_emu.utils.InputHandler
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.NativeConfig
import org.yuzu.yuzu_emu.utils.ViewUtils
import org.yuzu.yuzu_emu.utils.collect

/**
 * Handles EmuReady custom-settings launch intents and confirmation dialogs.
 */
internal fun EmulationFragment.handleEmuReadyIntent(intent: Intent) {
    val titleId = intent.getStringExtra(CustomSettingsHandler.EXTRA_TITLE_ID)
    val customSettings = intent.getStringExtra(CustomSettingsHandler.EXTRA_CUSTOM_SETTINGS)

    if (titleId != null) {
        Log.info("[EmulationFragment] Received EmuReady intent for title: $titleId")

        lifecycleScope.launch {
            try {
                Toast.makeText(
                    requireContext(),
                    getString(R.string.searching_for_game),
                    Toast.LENGTH_SHORT
                ).show()
                val foundGame = CustomSettingsHandler.findGameByTitleId(
                    titleId,
                    requireContext()
                )
                if (foundGame == null) {
                    Log.error("[EmulationFragment] Game not found for title ID: $titleId")
                    Toast.makeText(
                        requireContext(),
                        getString(R.string.game_not_found_for_title_id, titleId),
                        Toast.LENGTH_LONG
                    ).show()
                    requireActivity().finish()
                    return@launch
                }

                val shouldLaunch = showLaunchConfirmationDialog(
                    foundGame.title,
                    customSettings != null
                )
                if (!shouldLaunch) {
                    Log.info("[EmulationFragment] User cancelled EmuReady launch")
                    requireActivity().finish()
                    return@launch
                }

                if (customSettings != null) {
                    intentGame = CustomSettingsHandler.applyCustomSettingsWithDriverCheck(
                        titleId,
                        customSettings,
                        requireContext(),
                        requireActivity(),
                        driverViewModel
                    )

                    if (intentGame == null) {
                        Log.error(
                            "[EmulationFragment] Custom settings processing failed for title ID: $titleId"
                        )
                        Toast.makeText(
                            requireContext(),
                            getString(R.string.custom_settings_failed_title),
                            Toast.LENGTH_SHORT
                        ).show()

                        val launchWithDefault = askUserToLaunchWithDefaultSettings(
                            foundGame.title,
                            getString(R.string.custom_settings_failure_reasons)
                        )

                        if (launchWithDefault) {
                            Log.info(
                                "[EmulationFragment] User chose to launch with default settings"
                            )
                            Toast.makeText(
                                requireContext(),
                                getString(R.string.launch_with_default_settings),
                                Toast.LENGTH_SHORT
                            ).show()
                            intentGame = foundGame
                            isCustomSettingsIntent = false
                        } else {
                            Log.info(
                                "[EmulationFragment] User cancelled launch after custom settings failure"
                            )
                            Toast.makeText(
                                requireContext(),
                                getString(R.string.launch_cancelled),
                                Toast.LENGTH_SHORT
                            ).show()
                            requireActivity().finish()
                            return@launch
                        }
                    } else {
                        isCustomSettingsIntent = true
                    }
                } else {
                    Log.info("[EmulationFragment] Launching game with default settings")

                    val customConfigFile = SettingsFile.getCustomSettingsFile(foundGame)
                    if (customConfigFile.exists()) {
                        withContext(Dispatchers.IO) { SettingsFile.loadCustomConfig(foundGame) }
                    }

                    Toast.makeText(
                        requireContext(),
                        getString(R.string.launching_game, foundGame.title),
                        Toast.LENGTH_SHORT
                    ).show()
                    intentGame = foundGame
                    isCustomSettingsIntent = false
                }

                if (intentGame != null) {
                    withContext(Dispatchers.Main) {
                        try {
                            finishGameSetup()
                            Log.info(
                                "[EmulationFragment] Game setup complete for intent launch"
                            )

                            if (_binding != null) {
                                binding.loadingIndicator.visibility = View.GONE
                                binding.surfaceEmulation.visibility = View.VISIBLE

                                completeViewSetup()

                                binding.root.post {
                                    if (binding.surfaceEmulation.holder.surface?.isValid == true) {
                                        val frame = binding.surfaceEmulation.holder.surfaceFrame
                                        emulationState.newSurface(
                                            binding.surfaceEmulation.holder.surface,
                                            frame.width(),
                                            frame.height()
                                        )
                                    }
                                }
                            }
                        } catch (e: Exception) {
                            Log.error(
                                "[EmulationFragment] Error in finishGameSetup: ${e.message}"
                            )
                            requireActivity().finish()
                            return@withContext
                        }
                    }
                } else {
                    Log.error("[EmulationFragment] No valid game found after processing intent")
                    Toast.makeText(
                        requireContext(),
                        getString(R.string.failed_to_initialize_game),
                        Toast.LENGTH_SHORT
                    ).show()
                    requireActivity().finish()
                }
            } catch (e: Exception) {
                Log.error("[EmulationFragment] Error processing EmuReady intent: ${e.message}")
                Toast.makeText(
                    requireContext(),
                    getString(R.string.storm_error_fmt, e.message?.take(50) ?: ""),
                    Toast.LENGTH_LONG
                ).show()
                requireActivity().finish()
            }
        }
    } else {
        Log.error("[EmulationFragment] EmuReady intent missing title_id")
        Toast.makeText(
            requireContext(),
            getString(R.string.storm_invalid_request_missing_tid),
            Toast.LENGTH_SHORT
        ).show()
        requireActivity().finish()
    }
}

private suspend fun EmulationFragment.showLaunchConfirmationDialog(
    gameTitle: String,
    hasCustomSettings: Boolean
): Boolean {
    return suspendCoroutine { continuation ->
        requireActivity().runOnUiThread {
            val message = if (hasCustomSettings) {
                getString(
                    R.string.custom_intent_launch_message_with_settings,
                    gameTitle
                )
            } else {
                getString(R.string.custom_intent_launch_message, gameTitle)
            }

            EdenMaterialDialog.builder(requireContext())
                .setTitle(getString(R.string.custom_intent_launch_title))
                .setMessage(message)
                .setPositiveButton(getString(R.string.launch)) { _, _ ->
                    continuation.resume(true)
                }
                .setNegativeButton(getString(R.string.cancel)) { _, _ ->
                    continuation.resume(false)
                }
                .setCancelable(false)
                .show()
        }
    }
}

private suspend fun EmulationFragment.askUserToLaunchWithDefaultSettings(
    gameTitle: String,
    errorMessage: String
): Boolean {
    return suspendCoroutine { continuation ->
        requireActivity().runOnUiThread {
            EdenMaterialDialog.builder(requireContext())
                .setTitle(getString(R.string.custom_settings_failed_title))
                .setMessage(
                    getString(R.string.custom_settings_failed_message, gameTitle, errorMessage)
                )
                .setPositiveButton(getString(R.string.launch_with_default_settings)) { _, _ ->
                    continuation.resume(true)
                }
                .setNegativeButton(getString(R.string.cancel)) { _, _ ->
                    continuation.resume(false)
                }
                .setCancelable(false)
                .show()
        }
    }
}

/**
 * Configures the drawer layout, floating quick-save/load pill, translator overlay,
 * navigation menu actions, quick-settings sheet, and back-button handling.
 */
internal fun EmulationFragment.setupInGameMenuAndDrawer() {
    binding.drawerLayout.addDrawerListener(object : DrawerListener {
        override fun onDrawerSlide(drawerView: View, slideOffset: Float) {
            binding.surfaceInputOverlay.dispatchTouchEvent(
                MotionEvent.obtain(
                    SystemClock.uptimeMillis(),
                    SystemClock.uptimeMillis() + 100,
                    MotionEvent.ACTION_UP,
                    0f,
                    0f,
                    0
                )
            )
        }

        override fun onDrawerOpened(drawerView: View) {
            binding.drawerLayout.setDrawerLockMode(DrawerLayout.LOCK_MODE_UNLOCKED)
            binding.inGameMenu.requestFocus()
            emulationViewModel.setDrawerOpen(true)
            updateQuickOverlayMenuEntry(BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean())
            val qsEnabled = BooleanSetting.ENABLE_QUICK_SETTINGS.getBoolean()
            binding.inGameMenu.menu.findItem(R.id.menu_toggle_quick_settings)?.isChecked = qsEnabled
            binding.inGameMenu.menu.findItem(R.id.menu_quick_settings)?.isVisible = qsEnabled
            binding.inGameMenu.menu.findItem(R.id.menu_swap_stick_dpad)?.isChecked =
                InputHandler.isStickDpadSwapped
            val behavior = BottomSheetBehavior.from(binding.quickSettingsSheet)
            if (behavior.state != BottomSheetBehavior.STATE_HIDDEN) {
                behavior.state = BottomSheetBehavior.STATE_HIDDEN
            }
        }

        override fun onDrawerClosed(drawerView: View) {
            binding.drawerLayout.setDrawerLockMode(IntSetting.LOCK_DRAWER.getInt())
            emulationViewModel.setDrawerOpen(false)
        }

        override fun onDrawerStateChanged(newState: Int) {
            // No op
        }
    })
    binding.drawerLayout.setDrawerLockMode(DrawerLayout.LOCK_MODE_LOCKED_CLOSED)

    updateGameTitle()

    val isQuickSettingsEnabled = BooleanSetting.ENABLE_QUICK_SETTINGS.getBoolean()
    binding.inGameMenu.menu.findItem(R.id.menu_toggle_quick_settings)?.isChecked = isQuickSettingsEnabled
    binding.inGameMenu.menu.findItem(R.id.menu_quick_settings)?.isVisible = isQuickSettingsEnabled
    binding.inGameMenu.menu.findItem(R.id.menu_swap_stick_dpad)?.isChecked =
        InputHandler.isStickDpadSwapped

    val showSaveLoadOverlay = BooleanSetting.SHOW_QUICK_SAVE_LOAD_OVERLAY.getBoolean()
    binding.inGameMenu.menu.findItem(R.id.menu_toggle_quick_save_load_overlay)?.isChecked = showSaveLoadOverlay
    binding.layoutFloatingSaveLoad.visibility = if (showSaveLoadOverlay) View.VISIBLE else View.GONE
    binding.btnFloatingQuickSave.setOnClickListener { quickSaveSlot(1) }
    binding.btnFloatingQuickLoad.setOnClickListener { quickLoadSlot(1) }

    var pillDX = 0f
    var pillDY = 0f
    var pillStartX = 0f
    var pillStartY = 0f
    val pillTouchSlop = ViewConfiguration.get(requireContext()).scaledTouchSlop

    binding.layoutFloatingSaveLoad.setOnTouchListener { v, event ->
        when (event.action) {
            MotionEvent.ACTION_DOWN -> {
                pillDX = v.x - event.rawX
                pillDY = v.y - event.rawY
                pillStartX = event.rawX
                pillStartY = event.rawY
                false
            }
            MotionEvent.ACTION_MOVE -> {
                val dist = hypot((event.rawX - pillStartX).toDouble(), (event.rawY - pillStartY).toDouble()).toFloat()
                if (dist > pillTouchSlop) {
                    val parent = v.parent as? View
                    val maxX = (parent?.width ?: 1000) - v.width
                    val maxY = (parent?.height ?: 1000) - v.height
                    v.x = (event.rawX + pillDX).coerceIn(0f, maxX.toFloat().coerceAtLeast(0f))
                    v.y = (event.rawY + pillDY).coerceIn(0f, maxY.toFloat().coerceAtLeast(0f))
                    true
                } else {
                    false
                }
            }
            else -> false
        }
    }

    gameTranslatorManager = GameTranslatorManager(
        requireContext(),
        viewLifecycleOwner.lifecycleScope
    ).apply {
        overlayView = binding.translationOverlay
    }

    binding.translationOverlay.onOpenSettingsRequested = {
        val dialog = TranslationSettingsDialogFragment.newInstance()
        dialog.onSettingsChanged = {
            setupFloatingTranslateButton()
        }
        dialog.onConfigureRegionsRequested = {
            binding.translationOverlay.enterRegionEditMode()
        }
        dialog.show(childFragmentManager, TranslationSettingsDialogFragment.TAG)
    }

    setupFloatingTranslateButton()

    binding.buttonFloatingAutoCorrection.setOnClickListener {
        val currentGame = game ?: args.game
        if (currentGame != null) {
            AutoCorrectionDialogFragment.newInstance(currentGame)
                .show(childFragmentManager, AutoCorrectionDialogFragment.TAG)
        }
    }
    binding.buttonFloatingAutoCorrection.visibility = View.GONE

    binding.pausedIcon.setOnClickListener {
        if (isEmulationStateInitialized && emulationState.isPaused) {
            resumeEmulationFromUi()
        }
    }
    binding.pausedCoolingContainer.setOnClickListener {
        if (isEmulationStateInitialized && emulationState.isPaused) {
            resumeEmulationFromUi()
        }
    }
    binding.pausedFrameImage.setOnClickListener {
        if (isEmulationStateInitialized && emulationState.isPaused) {
            resumeEmulationFromUi()
        }
    }

    binding.inGameMenu.menu.findItem(R.id.menu_lock_drawer).apply {
        val lockMode = IntSetting.LOCK_DRAWER.getInt()
        val titleId = if (lockMode == DrawerLayout.LOCK_MODE_LOCKED_CLOSED) {
            R.string.unlock_drawer
        } else {
            R.string.lock_drawer
        }
        val iconId = if (lockMode == DrawerLayout.LOCK_MODE_UNLOCKED) {
            R.drawable.ic_unlock
        } else {
            R.drawable.ic_lock
        }

        title = getString(titleId)
        icon = ResourcesCompat.getDrawable(
            resources,
            iconId,
            requireContext().theme
        )
    }

    binding.inGameMenu.setNavigationItemSelectedListener {
        when (it.itemId) {
            R.id.menu_quick_save -> {
                binding.drawerLayout.close()
                quickSaveSlot(1)
                true
            }

            R.id.menu_quick_load -> {
                binding.drawerLayout.close()
                quickLoadSlot(1)
                true
            }

            R.id.menu_save_state_manager -> {
                binding.drawerLayout.close()
                val currentGame = game ?: args.game
                SaveStateManagerDialogFragment.newInstance(currentGame)
                    .show(childFragmentManager, SaveStateManagerDialogFragment.TAG)
                true
            }

            R.id.menu_toggle_quick_save_load_overlay -> {
                val newState = !BooleanSetting.SHOW_QUICK_SAVE_LOAD_OVERLAY.getBoolean()
                BooleanSetting.SHOW_QUICK_SAVE_LOAD_OVERLAY.setBoolean(newState)
                NativeConfig.saveGlobalConfig()
                it.isChecked = newState
                binding.layoutFloatingSaveLoad.visibility = if (newState) View.VISIBLE else View.GONE
                true
            }

            R.id.menu_pause_emulation -> {
                if (emulationState.isPaused) {
                    resumeEmulationFromUi()
                } else {
                    pauseEmulationAndCaptureFrame()
                }
                binding.inGameMenu.requestFocus()
                true
            }

            R.id.menu_quick_overlay -> {
                val newState = !BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean()
                toggleOverlay(newState)
                updateQuickOverlayMenuEntry(BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean())
                NativeConfig.saveGlobalConfig()
                true
            }

            R.id.menu_swap_stick_dpad -> {
                val swapped = InputHandler.toggleStickDpadSwap()
                it.isChecked = swapped
                Toast.makeText(
                    requireContext(),
                    getString(
                        if (swapped) {
                            R.string.emulation_swap_stick_dpad_enabled
                        } else {
                            R.string.emulation_swap_stick_dpad_disabled
                        }
                    ),
                    Toast.LENGTH_SHORT
                ).show()
                true
            }

            R.id.menu_settings -> {
                val action = HomeNavigationDirections.actionGlobalSettingsActivity(
                    null,
                    Settings.MenuTag.SECTION_ROOT
                )
                binding.inGameMenu.requestFocus()
                binding.drawerLayout.close()
                val behavior = BottomSheetBehavior.from(binding.quickSettingsSheet)
                if (behavior.state != BottomSheetBehavior.STATE_HIDDEN) {
                    behavior.state = BottomSheetBehavior.STATE_HIDDEN
                }
                binding.root.findNavController().navigate(action)
                true
            }

            R.id.menu_auto_correction -> {
                binding.drawerLayout.close()
                val currentGame = game ?: args.game
                if (currentGame != null) {
                    AutoCorrectionDialogFragment.newInstance(currentGame)
                        .show(childFragmentManager, AutoCorrectionDialogFragment.TAG)
                }
                true
            }

            R.id.menu_quick_resolution -> {
                binding.drawerLayout.close()
                showQuickResolutionDialog()
                true
            }

            R.id.menu_quick_scaling_filter -> {
                binding.drawerLayout.close()
                showQuickScalingFilterDialog()
                true
            }

            R.id.menu_quick_speed_limit -> {
                toggleQuickSpeedLimit()
                true
            }

            R.id.menu_toggle_quick_settings -> {
                val newState = !BooleanSetting.ENABLE_QUICK_SETTINGS.getBoolean()
                BooleanSetting.ENABLE_QUICK_SETTINGS.setBoolean(newState)
                NativeConfig.saveGlobalConfig()
                it.isChecked = newState
                binding.inGameMenu.menu.findItem(R.id.menu_quick_settings)?.isVisible = newState
                true
            }

            R.id.menu_quick_settings -> {
                openQuickSettingsMenu()
                true
            }

            R.id.menu_settings_per_game -> {
                val action = HomeNavigationDirections.actionGlobalSettingsActivity(
                    game ?: args.game,
                    Settings.MenuTag.SECTION_ROOT
                )
                binding.inGameMenu.requestFocus()
                binding.drawerLayout.close()
                val behavior = BottomSheetBehavior.from(binding.quickSettingsSheet)
                if (behavior.state != BottomSheetBehavior.STATE_HIDDEN) {
                    behavior.state = BottomSheetBehavior.STATE_HIDDEN
                }
                binding.root.findNavController().navigate(action)
                true
            }

            R.id.menu_load_amiibo -> handleLoadAmiiboSelection()

            R.id.menu_cheats -> {
                binding.drawerLayout.close()
                showRuntimeCheatDialog()
                true
            }

            R.id.menu_multiplayer -> {
                binding.drawerLayout.close()
                (activity as? EmulationActivity)?.displayMultiplayerDialog()
                true
            }

            R.id.menu_view_logs -> {
                binding.drawerLayout.close()
                LogViewerDialogFragment.newInstance(game ?: args.game)
                    .show(childFragmentManager, LogViewerDialogFragment.TAG)
                true
            }

            R.id.menu_translate_screen -> {
                binding.drawerLayout.close()
                gameTranslatorManager?.triggerTranslation(binding.surfaceEmulation)
                true
            }

            R.id.menu_toggle_translate_button -> {
                val prefs = PreferenceManager.getDefaultSharedPreferences(requireContext())
                val currentVisible = binding.buttonFloatingTranslate.isVisible
                val newVisible = !currentVisible
                prefs.edit().putBoolean("translator_enable_floating_button", newVisible).apply()
                binding.buttonFloatingTranslate.isVisible = newVisible
                if (newVisible) {
                    binding.buttonFloatingTranslate.invalidate()
                }
                it.title = if (newVisible) {
                    getString(R.string.translator_disable_floating_button)
                } else {
                    getString(R.string.translator_enable_floating_button)
                }
                true
            }

            R.id.menu_controls -> {
                val action = HomeNavigationDirections.actionGlobalSettingsActivity(
                    null,
                    Settings.MenuTag.SECTION_INPUT
                )
                binding.root.findNavController().navigate(action)
                true
            }

            R.id.menu_overlay_controls -> {
                showOverlayOptions()
                true
            }

            R.id.menu_lock_drawer -> {
                when (IntSetting.LOCK_DRAWER.getInt()) {
                    DrawerLayout.LOCK_MODE_UNLOCKED -> {
                        IntSetting.LOCK_DRAWER.setInt(DrawerLayout.LOCK_MODE_LOCKED_CLOSED)
                        it.title = resources.getString(R.string.unlock_drawer)
                        it.icon = ResourcesCompat.getDrawable(
                            resources,
                            R.drawable.ic_lock,
                            requireContext().theme
                        )
                    }

                    DrawerLayout.LOCK_MODE_LOCKED_CLOSED -> {
                        IntSetting.LOCK_DRAWER.setInt(DrawerLayout.LOCK_MODE_UNLOCKED)
                        it.title = resources.getString(R.string.lock_drawer)
                        it.icon = ResourcesCompat.getDrawable(
                            resources,
                            R.drawable.ic_unlock,
                            requireContext().theme
                        )
                    }
                }
                binding.inGameMenu.requestFocus()
                NativeConfig.saveGlobalConfig()
                true
            }

            R.id.menu_exit -> {
                clearPausedFrame()
                emulationState.stop()
                NativeConfig.reloadGlobalConfig()
                emulationViewModel.setIsEmulationStopping(true)
                binding.drawerLayout.close()
                binding.inGameMenu.requestFocus()
                true
            }

            else -> true
        }
    }

    addQuickSettings()

    val quickSettingsBehavior = BottomSheetBehavior.from(binding.quickSettingsSheet)
    quickSettingsBehavior.state = BottomSheetBehavior.STATE_HIDDEN
    quickSettingsBehavior.addBottomSheetCallback(object : BottomSheetBehavior.BottomSheetCallback() {
        override fun onStateChanged(bottomSheet: View, newState: Int) {
            if (newState == BottomSheetBehavior.STATE_EXPANDED || newState == BottomSheetBehavior.STATE_HALF_EXPANDED) {
                isQuickSettingsMenuOpen = true
            } else if (newState == BottomSheetBehavior.STATE_HIDDEN) {
                isQuickSettingsMenuOpen = false
                emulationActivity?.buildPictureInPictureParams()
                updateOrientation()
            }
        }

        override fun onSlide(bottomSheet: View, slideOffset: Float) {
            // no op
        }
    })

    setInsets()

    requireActivity().onBackPressedDispatcher.addCallback(
        viewLifecycleOwner,
        object : OnBackPressedCallback(true) {
            override fun handleOnBackPressed() {
                if (!NativeLibrary.isRunning()) {
                    return
                }
                val behavior = BottomSheetBehavior.from(binding.quickSettingsSheet)
                if (behavior.state != BottomSheetBehavior.STATE_HIDDEN) {
                    behavior.state = BottomSheetBehavior.STATE_HIDDEN
                    return
                }
                if (binding.drawerLayout.isDrawerOpen(Gravity.START) ||
                    binding.drawerLayout.isDrawerVisible(Gravity.START)
                ) {
                    binding.drawerLayout.closeDrawer(Gravity.START)
                    emulationViewModel.setDrawerOpen(false)
                } else {
                    binding.drawerLayout.setDrawerLockMode(DrawerLayout.LOCK_MODE_UNLOCKED)
                    binding.drawerLayout.openDrawer(Gravity.START)
                    binding.inGameMenu.requestFocus()
                    emulationViewModel.setDrawerOpen(true)
                }
            }
        }
    )
}

/**
 * Binds loading title, foldable layout info, and ViewModel state flows for the emulation view.
 */
internal fun EmulationFragment.bindEmulationViewModelObservers() {
    game?.let {
        GameIconUtils.loadGameIcon(it, binding.loadingImage)
        binding.loadingTitle.text = it.title
    } ?: run {
        binding.loadingTitle.text = ""
    }
    binding.loadingTitle.isSelected = true
    binding.loadingText.isSelected = true

    WindowInfoTracker.getOrCreate(requireContext())
        .windowLayoutInfo(requireActivity()).collect(viewLifecycleOwner) {
            updateFoldableLayout(requireActivity() as EmulationActivity, it)
        }
    emulationViewModel.shaderProgress.collect(viewLifecycleOwner) {
        if (it > 0 && it != emulationViewModel.totalShaders.value) {
            binding.loadingProgressIndicator.isIndeterminate = false

            if (it < binding.loadingProgressIndicator.max) {
                binding.loadingProgressIndicator.progress = it
            }
        }

        if (it == emulationViewModel.totalShaders.value) {
            binding.loadingText.setText(R.string.loading)
            binding.loadingProgressIndicator.isIndeterminate = true
        }
    }
    emulationViewModel.totalShaders.collect(viewLifecycleOwner) {
        binding.loadingProgressIndicator.max = it
    }
    emulationViewModel.shaderMessage.collect(viewLifecycleOwner) {
        if (it.isNotEmpty()) {
            binding.loadingText.text = it
        }
    }

    emulationViewModel.emulationStarted.collect(viewLifecycleOwner) {
        if (it) {
            binding.drawerLayout.setDrawerLockMode(IntSetting.LOCK_DRAWER.getInt())
            ViewUtils.showView(binding.surfaceInputOverlay)
            ViewUtils.hideView(binding.loadingIndicator)

            emulationState.updateSurface()

            updateShowStatsOverlay()
            updateSocOverlay()
            updateDeviceLoadOverlay()

            initializeOverlayAutoHide()

            binding.inGameMenu.getHeaderView(0).apply {
                val titleView = findViewById<TextView>(R.id.text_game_title)
                val cpuBackendLabel = findViewById<TextView>(R.id.cpu_backend)
                val vendorLabel = findViewById<TextView>(R.id.gpu_vendor)

                titleView.text = game?.title ?: ""
                cpuBackendLabel.text = NativeLibrary.getCpuBackend()
                vendorLabel.text = NativeLibrary.getGpuDriver()
            }

            val position = IntSetting.PERF_OVERLAY_POSITION.getInt()
            updateStatsPosition(position)

            val socPosition = IntSetting.SOC_OVERLAY_POSITION.getInt()
            updateSocPosition(socPosition)
        }
    }
    emulationViewModel.isEmulationStopping.collect(viewLifecycleOwner) {
        if (it) {
            binding.loadingText.setText(R.string.shutting_down)
            ViewUtils.showView(binding.loadingIndicator)
            ViewUtils.hideView(binding.inputContainer)
            ViewUtils.hideView(binding.showStatsOverlayText)
        } else if (deferGameSetupUntilStopCompletes) {
            if (!isAdded) {
                return@collect
            }
            deferGameSetupUntilStopCompletes = false
            finishGameSetup()
        }
    }
    emulationViewModel.drawerOpen.collect(viewLifecycleOwner) {
        if (it) {
            binding.drawerLayout.setDrawerLockMode(DrawerLayout.LOCK_MODE_UNLOCKED)
            binding.drawerLayout.openDrawer(Gravity.START)
            binding.inGameMenu.requestFocus()
        } else {
            binding.drawerLayout.closeDrawer(Gravity.START)
        }
    }
    emulationViewModel.programChanged.collect(viewLifecycleOwner) {
        if (it != -1) {
            emulationViewModel.setEmulationStarted(false)
            binding.drawerLayout.close()
            binding.drawerLayout
                .setDrawerLockMode(DrawerLayout.LOCK_MODE_LOCKED_CLOSED)
            ViewUtils.hideView(binding.surfaceInputOverlay)
            ViewUtils.showView(binding.loadingIndicator)
        }
    }

    emulationViewModel.emulationStopped.collect(viewLifecycleOwner) { stopped ->
        if (stopped && emulationViewModel.programChanged.value != -1) {
            statsOverlayController.pausePolling()
            val targetProgram = emulationViewModel.programChanged.value
            emulationViewModel.setProgramChanged(-1)
            GpuDriverHelper.clearInflightDriverMarker()
            emulationViewModel.setEmulationStopped(false)
            _binding?.let { b -> ViewUtils.showView(b.loadingIndicator) }
            viewLifecycleOwner.lifecycleScope.launch {
                withContext(Dispatchers.IO) {
                    runCatching { YuzuApplication.driverInitDeferred.await() }
                    emulationState.joinPreviousThreadIfNeeded()
                }
                if (isAdded && _binding != null) {
                    emulationState.startProgram(targetProgram)
                }
            }
        }
    }

    driverViewModel.isInteractionAllowed.collect(viewLifecycleOwner) {
        if (it &&
            !isStoppingForRomSwap &&
            !NativeLibrary.isRunning() &&
            !NativeLibrary.isPaused()
        ) {
            val appCtx = requireContext().applicationContext
            if (!YuzuApplication.driverInitDeferred.isCompleted ||
                !DirectoryInitialization.areDirectoriesReady
            ) {
                _binding?.let { b -> ViewUtils.showView(b.loadingIndicator) }
            }
            viewLifecycleOwner.lifecycleScope.launch {
                configPrepJob?.join()
                driverViewModel.isInteractionAllowed.first { it }
                withContext(Dispatchers.IO) {
                    contentRestoreJob?.join()
                    runCatching { YuzuApplication.driverInitDeferred.await() }
                    DirectoryInitialization.awaitReady()
                    game?.let { g ->
                        GpuDriverHelper.activeGameProgramId = g.programIdHex
                        GpuDriverHelper.activeGameTitle = g.title
                        GpuDriverHelper.applyPerGameDriverConfig(g.programIdHex, g.title)
                    }
                    GpuDriverHelper.ensureStormDriverReadyForLaunch(appCtx)
                    game?.let { g ->
                        GpuDriverHelper.applyPerGameDriverConfig(g.programIdHex, g.title)
                    }
                }
                if (!isAdded || _binding == null || isStoppingForRomSwap ||
                    NativeLibrary.isRunning() || NativeLibrary.isPaused()
                ) {
                    return@launch
                }
                updateScreenLayout()
                emulationActivity?.let { activity ->
                    emulationState.run(activity.isActivityRecreated)
                }
            }
        }
    }
}
