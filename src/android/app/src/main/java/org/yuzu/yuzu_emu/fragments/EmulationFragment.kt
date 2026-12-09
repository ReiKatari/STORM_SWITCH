// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package org.yuzu.yuzu_emu.fragments

import org.yuzu.yuzu_emu.utils.GameMetadata

import android.annotation.SuppressLint
import android.app.ActivityManager
import android.app.AlertDialog
import android.app.GameManager
import android.app.GameState
import android.content.Context
import android.content.DialogInterface
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.ActivityInfo
import android.content.res.Configuration
import android.graphics.Bitmap
import android.net.Uri
import android.os.BatteryManager
import android.os.BatteryManager.*
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Rational
import android.view.Choreographer
import android.view.Gravity
import android.view.LayoutInflater
import android.view.MotionEvent
import android.view.Surface
import android.view.SurfaceHolder
import android.view.View
import android.view.ViewGroup
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.TextView
import android.widget.Toast
import com.google.android.material.slider.Slider
import androidx.activity.OnBackPressedCallback
import androidx.activity.result.contract.ActivityResultContracts
import androidx.annotation.StringRes
import androidx.appcompat.widget.PopupMenu
import androidx.core.content.res.ResourcesCompat
import androidx.core.graphics.Insets
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.isVisible
import androidx.core.view.updateLayoutParams
import androidx.drawerlayout.widget.DrawerLayout
import androidx.drawerlayout.widget.DrawerLayout.DrawerListener
import androidx.fragment.app.Fragment
import androidx.fragment.app.activityViewModels
import androidx.lifecycle.lifecycleScope
import androidx.navigation.findNavController
import androidx.navigation.fragment.NavHostFragment
import androidx.navigation.fragment.navArgs
import androidx.window.layout.FoldingFeature
import androidx.window.layout.WindowInfoTracker
import androidx.window.layout.WindowLayoutInfo
import com.google.android.material.bottomsheet.BottomSheetBehavior
import com.google.android.material.color.MaterialColors
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import com.google.android.material.materialswitch.MaterialSwitch
import com.google.android.material.textview.MaterialTextView
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.yuzu.yuzu_emu.HomeNavigationDirections
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.activities.EmulationActivity
import org.yuzu.yuzu_emu.databinding.DialogOverlayAdjustBinding
import org.yuzu.yuzu_emu.databinding.FragmentEmulationBinding
import org.yuzu.yuzu_emu.dialogs.QuickSettings
import org.yuzu.yuzu_emu.features.input.NativeInput
import org.yuzu.yuzu_emu.features.input.model.NpadStyleIndex
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.features.settings.model.Settings
import org.yuzu.yuzu_emu.features.settings.model.Settings.EmulationOrientation
import org.yuzu.yuzu_emu.features.settings.model.Settings.EmulationVerticalAlignment
import org.yuzu.yuzu_emu.features.settings.model.ShortSetting
import org.yuzu.yuzu_emu.features.settings.model.StringSetting
import org.yuzu.yuzu_emu.features.settings.model.view.SettingsItem
import org.yuzu.yuzu_emu.features.settings.utils.SettingsFile
import org.yuzu.yuzu_emu.model.DriverViewModel
import org.yuzu.yuzu_emu.model.EmulationViewModel
import org.yuzu.yuzu_emu.model.Game
import org.yuzu.yuzu_emu.model.GameFixDatabase
import org.yuzu.yuzu_emu.fragments.GameFixDialogFragment
import org.yuzu.yuzu_emu.overlay.model.OverlayControl
import org.yuzu.yuzu_emu.overlay.model.OverlayLayout
import org.yuzu.yuzu_emu.utils.DirectoryInitialization
import org.yuzu.yuzu_emu.utils.FileUtil
import org.yuzu.yuzu_emu.utils.GameHelper
import org.yuzu.yuzu_emu.utils.GameIconUtils
import org.yuzu.yuzu_emu.utils.GpuDriverHelper
import org.yuzu.yuzu_emu.utils.InputHandler
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.LosslessScalingHelper
import org.yuzu.yuzu_emu.utils.NativeConfig
import org.yuzu.yuzu_emu.utils.NativeFreedrenoConfig
import org.yuzu.yuzu_emu.utils.ViewUtils
import org.yuzu.yuzu_emu.utils.ViewUtils.setVisible
import org.yuzu.yuzu_emu.utils.collect
import org.yuzu.yuzu_emu.utils.CustomSettingsHandler
import java.io.ByteArrayOutputStream
import java.io.File
import java.nio.ByteBuffer
import kotlin.coroutines.resume
import kotlin.coroutines.suspendCoroutine
import kotlin.or

class EmulationFragment : Fragment(), SurfaceHolder.Callback {
    private lateinit var emulationState: EmulationState
    private var emulationActivity: EmulationActivity? = null

    private var perfStatsUpdater: (() -> Unit)? = null
    private var socUpdater: (() -> Unit)? = null
    private var loadStatsUpdater: (() -> Unit)? = null
    private var loadStatsRunnable: Runnable? = null
    private var prevCpuTotal = 0L
    private var prevCpuIdle = 0L
    private var prevCpuProcessTime = 0L
    private var prevCpuWallTime = 0L

    val handler = Handler(Looper.getMainLooper())

    private var controllerInputReceived = false
    private var hasPhysicalControllerConnected = false
    private var overlayHiddenByPhysicalController = false

    private var _binding: FragmentEmulationBinding? = null

    private val binding get() = _binding!!

    private val args by navArgs<EmulationFragmentArgs>()

    var game: Game? = null

    private val emulationViewModel: EmulationViewModel by activityViewModels()
    private val driverViewModel: DriverViewModel by activityViewModels()

    private var isInFoldableLayout = false

    private lateinit var gpuModel: String
    private lateinit var fwVersion: String
    private lateinit var buildId: String
    private lateinit var driverInUse: String

    private var intentGame: Game? = null
    private var gameTranslatorManager: org.yuzu.yuzu_emu.translator.GameTranslatorManager? = null
    private var isCustomSettingsIntent = false
    private var isStoppingForRomSwap = false
    private var deferGameSetupUntilStopCompletes = false

    private var perfStatsRunnable: Runnable? = null
    private var socRunnable: Runnable? = null
    private var lastSocTextSizeSp = -1f
    private var lastSocBgRes = -1
    private var lastLoadTextSizeSp = -1f
    private var lastLoadBgRes = -1
    private var lastPerfBgRes = -1
    private var sessionStartTime: Long = 0L
    private var isAmiiboPickerOpen = false
    private var amiiboLoadJob: Job? = null

    private var wasInputOverlayAutoHidden = false
    private var overlayTouchActive = false
    private var pausedFrameBitmap: Bitmap? = null

    var shouldUseCustom = false
    private var isQuickSettingsMenuOpen = false
    private val quickSettings = QuickSettings(this)

    private val loadAmiiboLauncher =
        registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
            isAmiiboPickerOpen = false
            val binding = _binding ?: return@registerForActivityResult
            binding.inGameMenu.requestFocus()

            if (!isAdded || uri == null) {
                return@registerForActivityResult
            }

            if (!NativeLibrary.isRunning()) {
                showAmiiboDialog(R.string.amiibo_wrong_state)
                return@registerForActivityResult
            }

            amiiboLoadJob?.cancel()
            val owner = viewLifecycleOwner
            amiiboLoadJob = owner.lifecycleScope.launch {
                val bytes = readAmiiboFile(uri)

                if (!isAdded) {
                    return@launch
                }

                if (bytes == null || bytes.isEmpty()) {
                    showAmiiboDialog(
                        if (bytes == null) R.string.amiibo_unknown_error else R.string.amiibo_not_valid
                    )
                    return@launch
                }

                val result = withContext(Dispatchers.IO) {
                    if (NativeLibrary.isRunning()) {
                        NativeLibrary.loadAmiibo(bytes)
                    } else {
                        AmiiboLoadResult.WrongDeviceState.value
                    }
                }

                if (!isAdded) {
                    return@launch
                }
                handleAmiiboLoadResult(result)
            }.also { job ->
                job.invokeOnCompletion {
                    if (amiiboLoadJob == job) {
                        amiiboLoadJob = null
                    }
                }
            }
        }

    override fun onAttach(context: Context) {
        super.onAttach(context)
        if (context is EmulationActivity) {
            emulationActivity = context
            NativeLibrary.setEmulationActivity(context)
        } else {
            throw IllegalStateException("EmulationFragment must have EmulationActivity parent")
        }
    }

    /**
     * Initialize anything that doesn't depend on the layout / views in here.
     */
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        updateOrientation()

        if (args.overlayGamelessEditMode) {
            return
        }

        val intent = requireActivity().intent
        val intentUri: Uri? = intent.data
        intentGame = null
        isCustomSettingsIntent = false

        if (intent.action == CustomSettingsHandler.CUSTOM_CONFIG_ACTION) {
            handleEmuReadyIntent(intent)
            return
        } else if (intentUri != null) {
            intentGame = if (Game.extensions.contains(FileUtil.getExtension(intentUri))) {
                GameHelper.getGame(requireActivity().intent.data!!, false)
            } else {
                null
            }
        }

        if (emulationViewModel.isEmulationStopping.value) {
            deferGameSetupUntilStopCompletes = true
            if (game == null) {
                game = args.game ?: intentGame
            }
            return
        }

        finishGameSetup()
    }

    /**
     * Complete the game setup process (extracted for async custom settings handling)
     */
    private fun finishGameSetup() {
        try {
            val gameToUse = args.game ?: intentGame

            if (gameToUse == null) {
                Log.error("[EmulationFragment] No game found in arguments or intent")
                Toast.makeText(
                    requireContext(),
                    R.string.no_game_present,
                    Toast.LENGTH_SHORT
                ).show()
                requireActivity().finish()
                return
            }

            game = gameToUse
            emulationActivity?.updateSessionGame(gameToUse)

            continueGameSetupAfterFix()
        } catch (e: Exception) {
            Log.error("[EmulationFragment] Error during game setup: ${e.message}")
            Toast.makeText(
                requireContext(),
                "Setup error: ${e.message?.take(30) ?: "Unknown"}",
                Toast.LENGTH_SHORT
            ).show()
            requireActivity().finish()
            return
        }
    }

    private fun continueGameSetupAfterFix() {
        try {
            val gameToUse = game ?: return
            val launchMode = GameFixDatabase.selectedLaunchMode
            GameFixDatabase.selectedLaunchMode = null

            if (launchMode == GameFixDatabase.LaunchMode.CANCEL) {
                Log.info("[EmulationFragment] Launch cancelled by user for ${gameToUse.title}")
                requireActivity().finish()
                return
            }

            if (!org.yuzu.yuzu_emu.utils.LosslessScalingHelper.isInstalled()) {
                BooleanSetting.RENDERER_FRAME_GEN.setBoolean(false)
            }

            when (launchMode) {
                GameFixDatabase.LaunchMode.AUTO_FIX -> {
                    NativeLibrary.setGameFixesEnabled(true)
                    shouldUseCustom = true
                    if (GameFixDatabase.isUserCustomConfig(gameToUse)) {
                        GameFixDatabase.applyFixWithCustomOverrides(gameToUse)
                        Log.info("[EmulationFragment] Loaded Auto-Fix profile preserving user custom overrides for ${gameToUse.title}")
                    } else {
                        GameFixDatabase.applyCleanFix(gameToUse)
                        Log.info("[EmulationFragment] Loaded clean Auto-Fix profile for ${gameToUse.title}")
                    }
                    SettingsFile.loadCustomConfig(gameToUse)
                }
                GameFixDatabase.LaunchMode.AUTO_FIX_WITH_CUSTOM -> {
                    NativeLibrary.setGameFixesEnabled(true)
                    shouldUseCustom = true
                    GameFixDatabase.applyFixWithCustomOverrides(gameToUse)
                    SettingsFile.loadCustomConfig(gameToUse)
                    Log.info("[EmulationFragment] Loaded Auto-Fix profile with custom overrides for ${gameToUse.title}")
                }
                GameFixDatabase.LaunchMode.CUSTOM -> {
                    NativeLibrary.setGameFixesEnabled(false)
                    shouldUseCustom = true
                    GameFixDatabase.prepareCustomLaunch(gameToUse)
                    SettingsFile.loadCustomConfig(gameToUse)
                    Log.info("[EmulationFragment] Loaded pure custom config for ${gameToUse.title}")
                }
                GameFixDatabase.LaunchMode.GLOBAL -> {
                    NativeLibrary.setGameFixesEnabled(false)
                    shouldUseCustom = false
                    GameFixDatabase.prepareGlobalLaunch(gameToUse)
                    NativeConfig.unloadPerGameConfig()
                    NativeConfig.reloadGlobalConfig()
                    Log.info("[EmulationFragment] Using global config for ${gameToUse.title}")
                }
                GameFixDatabase.LaunchMode.CANCEL -> {
                    Log.info("[EmulationFragment] Launch cancelled for ${gameToUse.title}")
                    requireActivity().finish()
                    return
                }
                null -> {
                    val hasBuiltInFix = GameFixDatabase.hasFix(gameToUse)
                    val isUserCustom = GameFixDatabase.isUserCustomConfig(gameToUse)

                    if (isUserCustom) {
                        NativeLibrary.setGameFixesEnabled(false)
                        shouldUseCustom = true
                        GameFixDatabase.prepareCustomLaunch(gameToUse)
                        SettingsFile.loadCustomConfig(gameToUse)
                        Log.info("[EmulationFragment] Loaded user manual per-game config for ${gameToUse.title} (user custom takes priority)")
                    } else if (hasBuiltInFix || (gameToUse == args.game && args.custom) || GameFixDatabase.isSessionFixActive(gameToUse)) {
                        NativeLibrary.setGameFixesEnabled(true)
                        shouldUseCustom = true
                        val overrides = GameFixDatabase.getManualOverrides(gameToUse)
                        GameFixDatabase.applyFix(gameToUse)
                        SettingsFile.loadCustomConfig(gameToUse)
                        if (overrides.isNotEmpty()) {
                            Log.info("[EmulationFragment] GameFix active with user manual overrides: $overrides")
                        } else {
                            Log.info("[EmulationFragment] Loaded GameFix profile for ${gameToUse.title}")
                        }
                    } else {
                        NativeLibrary.setGameFixesEnabled(false)
                        shouldUseCustom = false
                        GameFixDatabase.cleanupSession(gameToUse)
                        NativeConfig.unloadPerGameConfig()
                        NativeConfig.reloadGlobalConfig()
                        Log.info("[EmulationFragment] Using clean global config for ${gameToUse.title}")
                    }
                }
            }

            org.yuzu.yuzu_emu.utils.StormHardwareCalibrator.sanitizeSettingsForHardware(requireContext())

            runCatching { GameHelper.restoreContentForGame(gameToUse) }
                .onFailure {
                    Log.warning(
                        "[EmulationFragment] Failed to restore content for game: ${it.message}"
                    )
                }
        } catch (e: Exception) {
            Log.error("[EmulationFragment] Error loading configuration: ${e.message}")
            Log.info("[EmulationFragment] Falling back to global settings")
            try {
                NativeConfig.reloadGlobalConfig()
            } catch (fallbackException: Exception) {
                Log.error(
                    "[EmulationFragment] Critical error: could not load global config: ${fallbackException.message}"
                )
                throw fallbackException
            }
        }
        try {
            val currentGame = game ?: return
            val programIdHex = currentGame.programIdHex
            val gameTitle = game?.title ?: ""
            GpuDriverHelper.activeGameProgramId = programIdHex
            GpuDriverHelper.activeGameTitle = gameTitle

            if (GpuDriverHelper.isAdrenoGpu()) {
                if (NativeFreedrenoConfig.loadPerGameConfigWithGlobalFallback(programIdHex)) {
                    Log.info("[EmulationFragment] Loaded per-game Freedreno config for $programIdHex")
                } else {
                    Log.info("[EmulationFragment] Using global Freedreno config for $programIdHex")
                }
            }

            GpuDriverHelper.applyPerGameDriverConfig(programIdHex, gameTitle)
        } catch (e: Exception) {
            Log.warning("[EmulationFragment] Failed to configure Freedreno/Turnip driver: ${e.message}")
        }

        // CRITICAL: Trigger per-game GPU driver installation BEFORE completeViewSetup() registers
        // SurfaceHolder callbacks and collects driverViewModel.isInteractionAllowed, so _isDriverReady
        // is set to false immediately and emulation waits until the per-game driver is extracted!
        driverViewModel.onLaunchGame(game)

        val safeGame = game ?: return
        emulationState = EmulationState(safeGame.path) {
            return@EmulationState driverViewModel.isInteractionAllowed.value &&
                !isStoppingForRomSwap
        }
    }

    /**
     * Handle EmuReady intent for launching games with or without custom settings
     */
    private fun handleEmuReadyIntent(intent: Intent) {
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
                            Log.info(
                                "[EmulationFragment] Found existing custom settings for ${foundGame.title}, loading them"
                            )
                            SettingsFile.loadCustomConfig(foundGame)
                        } else {
                            Log.info(
                                "[EmulationFragment] No custom settings found for ${foundGame.title}, using global settings"
                            )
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
                                    // Hide loading indicator immediately for intent launches
                                    binding.loadingIndicator.visibility = View.GONE
                                    binding.surfaceEmulation.visibility = View.VISIBLE

                                    completeViewSetup()

                                    // For intent launches, check if surface is ready and start emulation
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

    /**
     * Show confirmation dialog for EmuReady game launches
     */
    private suspend fun showLaunchConfirmationDialog(gameTitle: String, hasCustomSettings: Boolean): Boolean {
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

                MaterialAlertDialogBuilder(requireContext())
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

    /**
     * Ask user if they want to launch with default settings when custom settings fail
     */
    private suspend fun askUserToLaunchWithDefaultSettings(
        gameTitle: String,
        errorMessage: String
    ): Boolean {
        return suspendCoroutine { continuation ->
            requireActivity().runOnUiThread {
                MaterialAlertDialogBuilder(requireContext())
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
     * Initialize the UI and start emulation in here.
     */
    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        _binding = FragmentEmulationBinding.inflate(layoutInflater)
        return binding.root
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        super.onViewCreated(view, savedInstanceState)
        if (requireActivity().isFinishing) {
            return
        }

        if (args.overlayGamelessEditMode) {
            setupOverlayGamelessEditMode()
            return
        }

        if (game == null) {
            Log.warning(
                "[EmulationFragment] Game not yet initialized in onViewCreated - will be set up by async intent handler"
            )
            return
        }

        completeViewSetup()
    }


    private fun setupOverlayGamelessEditMode() {
        binding.surfaceInputOverlay.post {
            binding.surfaceInputOverlay.refreshControls(gameless = true)
        }

        binding.doneControlConfig.setOnClickListener {
            finishOverlayGamelessEditMode()
        }

        binding.doneControlConfig.visibility = View.VISIBLE
        binding.surfaceInputOverlay.setIsInEditMode(true)
        binding.drawerLayout.setDrawerLockMode(DrawerLayout.LOCK_MODE_LOCKED_CLOSED)
        binding.surfaceInputOverlay.visibility = View.VISIBLE
        binding.loadingIndicator.visibility = View.GONE

        // in gameless edit mode, back = done
        requireActivity().onBackPressedDispatcher.addCallback(
            viewLifecycleOwner,
            object : OnBackPressedCallback(true) {
                override fun handleOnBackPressed() {
                    finishOverlayGamelessEditMode()
                }
            }
        )
    }

    private fun finishOverlayGamelessEditMode() {
        binding.surfaceInputOverlay.setIsInEditMode(false)
        NativeConfig.saveGlobalConfig()
        requireActivity().finish()
    }


    private fun sanitizeDriverForHud(raw: String): String {
        var d = raw.trim()
        val stormMatch = Regex("""STORM[_\s]+DRIVER(?:[_\s]+v?(\d+\.\d+\.\d+))?""", RegexOption.IGNORE_CASE).find(d)
        if (stormMatch != null) {
            val ver = stormMatch.groupValues[1]
            return if (ver.isNotEmpty()) "STORM DRIVER $ver" else "STORM DRIVER"
        }
        if (d.contains("26.99.99")) {
            return "STORM DRIVER 13.0.0"
        }
        d = d.replace("(Turnip)", "", ignoreCase = true)
             .replace("Turnip", "", ignoreCase = true)
             .trim()
        return d
    }

    private fun completeViewSetup() {
        if (_binding == null || game == null) {
            return
        }
        Log.info("[EmulationFragment] Starting view setup for game: ${game?.title}")

        gpuModel = GpuDriverHelper.hookLibPath?.let { GpuDriverHelper.getGpuModel(hookLibPath = it).toString() } ?: "Unknown"
        fwVersion = NativeLibrary.firmwareVersion()

        val buildVersion = NativeLibrary.getBuildVersion()
        buildId = "STORM SWITCH $buildVersion"
        val activeSummary = runCatching { NativeLibrary.getActiveVulkanDriverSummary() }.getOrDefault("")
        val rawDriver = if (activeSummary.isNotBlank() && !activeSummary.equals("System Vulkan", ignoreCase = true)) {
            activeSummary
        } else if (StringSetting.DRIVER_PATH.getString().isNotEmpty()) {
            val driverTitle = driverViewModel.selectedDriverTitle.value
            if (driverTitle.isNotEmpty()) driverTitle else driverViewModel.selectedDriverVersion.value
        } else {
            activeSummary.ifBlank { getString(R.string.system_gpu_driver) }
        }
        driverInUse = sanitizeDriverForHud(rawDriver)

        updateQuickOverlayMenuEntry(BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean())
        onPhysicalControllerStateChanged(InputHandler.androidControllers.isNotEmpty())

        binding.surfaceEmulation.holder.addCallback(this)
        binding.doneControlConfig.setOnClickListener { stopConfiguringControls() }
        binding.surfaceInputOverlay.onCustomAction = { controlId ->
            handleOverlayCustomAction(controlId)
        }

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

        val showSaveLoadOverlay = BooleanSetting.SHOW_QUICK_SAVE_LOAD_OVERLAY.getBoolean()
        binding.inGameMenu.menu.findItem(R.id.menu_toggle_quick_save_load_overlay)?.isChecked = showSaveLoadOverlay
        binding.layoutFloatingSaveLoad.visibility = if (showSaveLoadOverlay) View.VISIBLE else View.GONE
        binding.btnFloatingQuickSave.setOnClickListener { quickSaveSlot(1) }
        binding.btnFloatingQuickLoad.setOnClickListener { quickLoadSlot(1) }

        var pillDX = 0f
        var pillDY = 0f
        var pillStartX = 0f
        var pillStartY = 0f
        var pillIsDragging = false
        val pillTouchSlop = android.view.ViewConfiguration.get(requireContext()).scaledTouchSlop

        binding.layoutFloatingSaveLoad.setOnTouchListener { v, event ->
            when (event.action) {
                android.view.MotionEvent.ACTION_DOWN -> {
                    pillDX = v.x - event.rawX
                    pillDY = v.y - event.rawY
                    pillStartX = event.rawX
                    pillStartY = event.rawY
                    pillIsDragging = false
                    false
                }
                android.view.MotionEvent.ACTION_MOVE -> {
                    val dist = kotlin.math.hypot((event.rawX - pillStartX).toDouble(), (event.rawY - pillStartY).toDouble()).toFloat()
                    if (dist > pillTouchSlop) {
                        pillIsDragging = true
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

        gameTranslatorManager = org.yuzu.yuzu_emu.translator.GameTranslatorManager(
            requireContext(),
            viewLifecycleOwner.lifecycleScope
        ).apply {
            overlayView = binding.translationOverlay
        }

        binding.translationOverlay.onOpenSettingsRequested = {
            val dialog = org.yuzu.yuzu_emu.translator.ui.TranslationSettingsDialogFragment.newInstance()
            dialog.onSettingsChanged = {
                setupFloatingTranslateButton()
            }
            dialog.onConfigureRegionsRequested = {
                binding.translationOverlay.enterRegionEditMode()
            }
            dialog.show(childFragmentManager, org.yuzu.yuzu_emu.translator.ui.TranslationSettingsDialogFragment.TAG)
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
            if (this::emulationState.isInitialized && emulationState.isPaused) {
                resumeEmulationFromUi()
            }
        }
        binding.pausedCoolingContainer.setOnClickListener {
            if (this::emulationState.isInitialized && emulationState.isPaused) {
                resumeEmulationFromUi()
            }
        }
        binding.pausedFrameImage.setOnClickListener {
            if (this::emulationState.isInitialized && emulationState.isPaused) {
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
                    val prefs = androidx.preference.PreferenceManager.getDefaultSharedPreferences(requireContext())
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

                // Re update binding when the specs values get initialized properly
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
                perfStatsRunnable?.let { runnable ->
                    perfStatsUpdateHandler.removeCallbacks(
                        runnable
                    )
                }
                socRunnable?.let { runnable -> socUpdateHandler.removeCallbacks(runnable) }
                emulationState.changeProgram(emulationViewModel.programChanged.value)
                emulationViewModel.setProgramChanged(-1)
                GpuDriverHelper.clearInflightDriverMarker()
                emulationViewModel.setEmulationStopped(false)
            }
        }

        driverViewModel.isInteractionAllowed.collect(viewLifecycleOwner) {
            if (it &&
                !isStoppingForRomSwap &&
                !NativeLibrary.isRunning() &&
                !NativeLibrary.isPaused()
            ) {
                if (!DirectoryInitialization.areDirectoriesReady) {
                    DirectoryInitialization.start()
                }

                updateScreenLayout()

                game?.let { g ->
                    GpuDriverHelper.activeGameProgramId = g.programIdHex
                    GpuDriverHelper.activeGameTitle = g.title
                    GpuDriverHelper.applyPerGameDriverConfig(g.programIdHex, g.title)
                }

                GpuDriverHelper.ensureStormDriverReadyForLaunch(requireContext())

                // Final safety: ensure per-game driver config is applied right before launch
                game?.let { g ->
                    GpuDriverHelper.applyPerGameDriverConfig(g.programIdHex, g.title)
                }

                emulationState.run(emulationActivity!!.isActivityRecreated)
            }
        }
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        val b = _binding ?: return

        updateScreenLayout()
        val showInputOverlay = BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean()
        if (emulationActivity?.isInPictureInPictureMode == true) {
            if (b.drawerLayout.isOpen) {
                b.drawerLayout.close()
            }
            if (showInputOverlay) {
                b.surfaceInputOverlay.setVisible(visible = false, gone = false)
            }
        } else {
            val shouldShowOverlay = if (args.overlayGamelessEditMode) {
                true
            } else {
                showInputOverlay && emulationViewModel.emulationStarted.value &&
                    !hasPhysicalControllerConnected
            }
            b.surfaceInputOverlay.setVisible(shouldShowOverlay)
            if (!isInFoldableLayout) {
                if (newConfig.orientation == Configuration.ORIENTATION_PORTRAIT) {
                    b.surfaceInputOverlay.layout = OverlayLayout.Portrait
                } else {
                    b.surfaceInputOverlay.layout = OverlayLayout.Landscape
                }
            }
        }
    }

    private fun updateGameTitle() {
        game?.let {
            binding.inGameMenu.getHeaderView(0).apply {
                val titleView = findViewById<TextView>(R.id.text_game_title)
                titleView.text = it.title
            }
        }
    }

    private fun showRuntimeCheatDialog() {
        val cheats = try {
            NativeLibrary.getRuntimeCheats()
        } catch (_: Throwable) {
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
        val dialogBinding = org.yuzu.yuzu_emu.databinding.DialogListBinding.inflate(layoutInflater)
        dialogBinding.dialogList.apply {
            layoutManager = androidx.recyclerview.widget.LinearLayoutManager(requireContext())
            this.adapter = adapter
        }
        val dialog = com.google.android.material.dialog.MaterialAlertDialogBuilder(requireContext())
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

    private fun updateCheatsMenuEntry() {
        val b = _binding ?: return
        val item = b.inGameMenu.menu.findItem(R.id.menu_cheats) ?: return
        item.isVisible = try {
            NativeLibrary.getRuntimeCheats().isNotEmpty()
        } catch (_: Throwable) {
            false
        } || (game != null || args.game != null)
    }

    private fun addQuickSettings() {
        binding.quickSettingsSheet.apply {
            val container = binding.quickSettingsSheet.findViewById<ViewGroup>(R.id.quick_settings_container)
            val isSharpnessFilterSelected = isSharpnessScalingFilterSelected()

            container.removeAllViews()

            if (shouldUseCustom) {
                quickSettings.addPerGameConfigStatusIndicator(container)
            }

            quickSettings.addButton(
                R.string.settings_profiles_title,
                R.drawable.ic_folder_open,
                container
            ) {
                SettingsProfilesDialogFragment.newInstance()
                    .show(childFragmentManager, SettingsProfilesDialogFragment.TAG)
            }

            // --- Performance & Speed Section ---
            lateinit var slowSpeed: MaterialSwitch
            lateinit var turboSpeed: MaterialSwitch

            turboSpeed = quickSettings.addCustomToggle(
                R.string.turbo_speed_limit,
                NativeLibrary.isTurboMode(),
                BooleanSetting.RENDERER_USE_SPEED_LIMIT.getBoolean(false),
                container
            ) { enabled ->
                if (enabled)
                    slowSpeed.isChecked = false
                NativeLibrary.setTurboSpeedLimit(enabled)
            }!!

            slowSpeed = quickSettings.addCustomToggle(
                R.string.slow_speed_limit,
                NativeLibrary.isSlowMode(),
                BooleanSetting.RENDERER_USE_SPEED_LIMIT.getBoolean(false),
                container
            ) { enabled ->
                if (enabled)
                    turboSpeed.isChecked = false
                NativeLibrary.setSlowSpeedLimit(enabled)
            }!!

            quickSettings.addCustomToggle(
                R.string.frame_limit_enable,
                BooleanSetting.RENDERER_USE_SPEED_LIMIT.getBoolean(false),
                true,
                container
            ) { enabled ->
                if (!enabled) {
                    turboSpeed.isChecked = false
                    slowSpeed.isChecked = false
                }

                turboSpeed.isEnabled = enabled
                slowSpeed.isEnabled = enabled

                BooleanSetting.RENDERER_USE_SPEED_LIMIT.setBoolean(enabled)
                NativeLibrary.setStandardSpeedLimit(enabled)
            }!!

            quickSettings.addSliderSetting(
                R.string.frame_limit_slider,
                container,
                ShortSetting.RENDERER_SPEED_LIMIT,
                minValue = 0,
                maxValue = 1000,
                units = "%",
            )

            quickSettings.addBooleanSetting(
                R.string.use_docked_mode,
                container,
                BooleanSetting.USE_DOCKED_MODE,
            ) { enabled ->
                if (enabled && NativeInput.getStyleIndex(0) == NpadStyleIndex.Handheld) {
                    NativeInput.setStyleIndex(0, NpadStyleIndex.Fullkey)
                }
                NativeLibrary.applySettings()
                addQuickSettings()
            }

            quickSettings.addDivider(container)

            // --- Graphics & Resolution Section ---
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
                R.array.rendererResolutionValues
            )

            quickSettings.addIntSetting(
                R.string.renderer_aspect_ratio,
                container,
                IntSetting.RENDERER_ASPECT_RATIO,
                R.array.rendererAspectRatioNames,
                R.array.rendererAspectRatioValues
            ) {
                onAspectRatioChanged()
            }

            var fsrSliderView: View? = null
            var fsr2QualityView: View? = null
            quickSettings.addIntSetting(
                R.string.renderer_scaling_filter,
                container,
                IntSetting.RENDERER_SCALING_FILTER,
                R.array.rendererScalingFilterNames,
                R.array.rendererScalingFilterValues
            ) {
                if (IntSetting.RENDERER_SCALING_FILTER.getInt(needsGlobal = false) in setOf(6, 17, 18)) {
                    IntSetting.FSR_SHARPENING_SLIDER.setInt(85)
                }
                fsrSliderView?.visibility = if (isSharpnessScalingFilterSelected()) View.VISIBLE else View.GONE
                fsr2QualityView?.visibility = if (IntSetting.RENDERER_SCALING_FILTER.getInt(needsGlobal = false) in setOf(6, 17, 18)) View.VISIBLE else View.GONE
                try {
                    NativeLibrary.applySettings()
                } catch (_: Throwable) {}
            }

            fsrSliderView = quickSettings.addSliderSetting(
                R.string.fsr_sharpness,
                container,
                IntSetting.FSR_SHARPENING_SLIDER,
                minValue = 0,
                maxValue = 100,
                units = "%"
            )
            fsrSliderView.visibility = if (isSharpnessFilterSelected) View.VISIBLE else View.GONE

            fsr2QualityView = quickSettings.addIntSetting(
                R.string.fsr2_quality_mode,
                container,
                IntSetting.RENDERER_FSR2_QUALITY_MODE,
                R.array.fsr2QualityModeNames,
                R.array.fsr2QualityModeValues
            ) {
                try {
                    NativeLibrary.applySettings()
                } catch (_: Throwable) {}
            }
            fsr2QualityView.visibility = if (IntSetting.RENDERER_SCALING_FILTER.getInt(needsGlobal = false) in setOf(6, 17, 18)) View.VISIBLE else View.GONE

            quickSettings.addIntSetting(
                R.string.renderer_anti_aliasing,
                container,
                IntSetting.RENDERER_ANTI_ALIASING,
                R.array.rendererAntiAliasingNames,
                R.array.rendererAntiAliasingValues
            )

            quickSettings.addIntSetting(
                R.string.nx2_frames_ahead,
                container,
                IntSetting.NX2_FRAMES_AHEAD,
                R.array.nx2FramesAheadNames,
                R.array.nx2FramesAheadValues
            )

            quickSettings.addIntSetting(
                R.string.post_processing_shader,
                container,
                IntSetting.RENDERER_POST_PROCESSING_SHADER,
                R.array.postProcessingShaderNames,
                R.array.postProcessingShaderValues
            )

            quickSettings.addIntSetting(
                R.string.renderer_accuracy,
                container,
                IntSetting.RENDERER_ACCURACY,
                R.array.rendererAccuracyNames,
                R.array.rendererAccuracyValues
            )

            quickSettings.addIntSetting(
                R.string.dyna_state,
                container,
                IntSetting.RENDERER_DYNA_STATE,
                R.array.dynaStateEntries,
                R.array.dynaStateValues
            )

            quickSettings.addIntSetting(
                R.string.astc_recompression,
                container,
                IntSetting.ASTC_RECOMPRESSION,
                R.array.astcRecompressionNames,
                R.array.astcRecompressionValues
            )

            quickSettings.addIntSetting(
                R.string.renderer_vsync,
                container,
                IntSetting.RENDERER_VSYNC,
                R.array.rendererVSyncNames,
                R.array.rendererVSyncValues
            )

            quickSettings.addBooleanSetting(
                R.string.renderer_asynchronous_shaders,
                container,
                BooleanSetting.RENDERER_ASYNCHRONOUS_SHADERS
            )

            quickSettings.addBooleanSetting(
                R.string.enable_fast_gpu_time,
                container,
                BooleanSetting.ENABLE_FAST_GPU_TIME
            )

            quickSettings.addBooleanSetting(
                R.string.renderer_reactive_flushing,
                container,
                BooleanSetting.RENDERER_REACTIVE_FLUSHING
            )
            quickSettings.addBooleanSetting(
                R.string.barrier_feedback_loops,
                container,
                BooleanSetting.RENDERER_BARRIER_FEEDBACK_LOOPS
            )

            quickSettings.addBooleanSetting(
                R.string.enable_gpu_buffer_readback,
                container,
                BooleanSetting.ENABLE_GPU_BUFFER_READBACK
            )

            quickSettings.addBooleanSetting(
                R.string.fix_bloom_effects,
                container,
                BooleanSetting.FIX_BLOOM_EFFECTS
            )

            quickSettings.addBooleanSetting(
                R.string.frame_gen,
                container,
                BooleanSetting.RENDERER_FRAME_GEN
            )

            quickSettings.addDivider(container)

            // --- Audio Section ---
            quickSettings.addSliderSetting(
                R.string.audio_volume,
                container,
                org.yuzu.yuzu_emu.features.settings.model.ByteSetting.AUDIO_VOLUME,
                minValue = 0,
                maxValue = 200,
                units = "%"
            )

            quickSettings.addBooleanSetting(
                R.string.mute,
                container,
                BooleanSetting.AUDIO_MUTED
            )

            quickSettings.addDivider(container)

            // --- Controls & Overlays Section ---
            quickSettings.addBooleanSetting(
                R.string.emulation_show_overlay,
                container,
                BooleanSetting.SHOW_INPUT_OVERLAY
            ) { isVisible ->
                toggleOverlay(isVisible)
                updateQuickOverlayMenuEntry(isVisible)
            }

            quickSettings.addBooleanSetting(
                R.string.emulation_haptics,
                container,
                BooleanSetting.HAPTIC_FEEDBACK
            )

            quickSettings.addBooleanSetting(
                R.string.enable_stats_overlay_,
                container,
                BooleanSetting.SHOW_PERFORMANCE_OVERLAY
            ) { isVisible ->
                binding.showStatsOverlayText.visibility = if (isVisible) View.VISIBLE else View.GONE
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

            quickSettings.addDivider(container)

            // --- System & CPU Section ---
            quickSettings.addIntSetting(
                R.string.cpu_backend,
                container,
                IntSetting.CPU_BACKEND,
                R.array.cpuBackendArm64Names,
                R.array.cpuBackendArm64Values
            )

            quickSettings.addBooleanSetting(
                R.string.airplane_mode,
                container,
                BooleanSetting.AIRPLANE_MODE
            )

            quickSettings.addDivider(container)

            // --- Thermal & Performance Section ---
            quickSettings.addBooleanSetting(
                R.string.eco_thermal_mode,
                container,
                BooleanSetting.ECO_THERMAL_MODE
            )
            quickSettings.addBooleanSetting(
                R.string.eco_frame_pacing,
                container,
                BooleanSetting.ECO_FRAME_PACING
            )
            quickSettings.addBooleanSetting(
                R.string.storm_thermal_governor,
                container,
                BooleanSetting.STORM_THERMAL_GOVERNOR
            )
            quickSettings.addBooleanSetting(
                R.string.storm_lowend_turbo,
                container,
                BooleanSetting.STORM_LOWEND_TURBO
            )
            quickSettings.addBooleanSetting(
                R.string.auto_60fps_unlock,
                container,
                BooleanSetting.AUTO_60FPS_UNLOCK
            )
            quickSettings.addBooleanSetting(
                R.string.auto_aspect_ratio_patch,
                container,
                BooleanSetting.AUTO_ASPECT_RATIO_PATCH
            )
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
        val behavior = BottomSheetBehavior.from(b.quickSettingsSheet)
        behavior.state = BottomSheetBehavior.STATE_EXPANDED
    }

    fun closeDrawers() {
        val b = _binding ?: return
        try {
            b.drawerLayout.closeDrawers()
            val behavior = BottomSheetBehavior.from(b.quickSettingsSheet)
            if (behavior.state != BottomSheetBehavior.STATE_HIDDEN) {
                behavior.state = BottomSheetBehavior.STATE_HIDDEN
            }
        } catch (_: Exception) {}
    }

    private fun updateQuickOverlayMenuEntry(isVisible: Boolean) {
        val b = _binding ?: return
        val item = b.inGameMenu.menu.findItem(R.id.menu_quick_overlay) ?: return

        if (isVisible) {
            item.title = getString(R.string.emulation_hide_overlay)
            item.icon = ResourcesCompat.getDrawable(
                resources,
                R.drawable.ic_controller_disconnected,
                requireContext().theme
            )
        } else {
            item.title = getString(R.string.emulation_show_overlay)
            item.icon = ResourcesCompat.getDrawable(
                resources,
                R.drawable.ic_controller,
                requireContext().theme
            )
        }
    }

    private fun updatePauseMenuEntry(isPaused: Boolean) {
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

    private fun pauseEmulationAndCaptureFrame() {
        emulationState.pause()
        updatePauseMenuEntry(true)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            try {
                val gameManager = context?.getSystemService(GameManager::class.java)
                gameManager?.setGameState(GameState(false, GameState.MODE_NONE))
            } catch (_: Throwable) {}
        }
        capturePausedFrameFromCore()
        updatePausedFrameVisibility()
    }

    private fun capturePausedFrameFromCore() {
        lifecycleScope.launch(Dispatchers.Default) {
            val frameData = NativeLibrary.getAppletCaptureBuffer()
            val width = NativeLibrary.getAppletCaptureWidth()
            val height = NativeLibrary.getAppletCaptureHeight()
            if (frameData.isEmpty() || width <= 0 || height <= 0) {
                Log.warning(
                    "[EmulationFragment] Paused frame capture returned empty/invalid data. " +
                        "size=${frameData.size}, width=$width, height=$height"
                )
                return@launch
            }

            val expectedSize = width * height * 4
            if (frameData.size < expectedSize) {
                Log.warning(
                    "[EmulationFragment] Paused frame buffer smaller than expected. " +
                        "size=${frameData.size}, expected=$expectedSize"
                )
                return@launch
            }

            val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
            bitmap.copyPixelsFromBuffer(ByteBuffer.wrap(frameData, 0, expectedSize))

            withContext(Dispatchers.Main) {
                pausedFrameBitmap?.recycle()
                pausedFrameBitmap = bitmap
                updatePausedFrameVisibility()
            }
        }
    }

    private var coolingTimerRunnable: Runnable? = null

    private fun startCoolingTimer() {
        stopCoolingTimer()
        val runnable = object : Runnable {
            override fun run() {
                if (_binding != null && this@EmulationFragment::emulationState.isInitialized && emulationState.isPaused) {
                    updateCoolingTemperatureText()
                    handler.postDelayed(this, 1000L)
                }
            }
        }
        coolingTimerRunnable = runnable
        updateCoolingTemperatureText()
        handler.postDelayed(runnable, 1000L)
    }

    private fun stopCoolingTimer() {
        coolingTimerRunnable?.let { handler.removeCallbacks(it) }
        coolingTimerRunnable = null
    }

    private fun updatePausedFrameVisibility() {
        val b = _binding ?: return
        val showPausedUi = this::emulationState.isInitialized && emulationState.isPaused
        b.pausedCoolingContainer.setVisible(showPausedUi)
        if (showPausedUi) {
            try {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
                    activity?.window?.setSustainedPerformanceMode(false)
                }
            } catch (_: Throwable) {}
            startCoolingTimer()
        } else {
            stopCoolingTimer()
        }

        val bitmap = if (showPausedUi) pausedFrameBitmap else null
        if (bitmap != null) {
            val isStretch = try {
                IntSetting.RENDERER_ASPECT_RATIO.getInt() == 4
            } catch (_: Throwable) {
                false
            }
            b.pausedFrameImage.scaleType = if (isStretch) {
                ImageView.ScaleType.FIT_XY
            } else {
                ImageView.ScaleType.FIT_CENTER
            }
        }
        b.pausedFrameImage.setImageBitmap(bitmap)
        b.pausedFrameImage.setVisible(bitmap != null)
    }

    private fun updateCoolingTemperatureText(tempC: Float = getBatteryTemperature()) {
        val b = _binding ?: return
        try {
            if (tempC > 0f) {
                val targetTemp = (tempC - 3.0f).coerceAtMost(tempC - 1.0f).coerceAtLeast(35.0f)
                if (tempC <= targetTemp) {
                    b.pausedCoolingTemp.text = getString(R.string.emulation_cooling_done_fmt, String.format(java.util.Locale.US, "%.1f", tempC))
                } else {
                    b.pausedCoolingTemp.text = getString(R.string.emulation_cooling_temp_fmt, String.format(java.util.Locale.US, "%.1f", tempC), String.format(java.util.Locale.US, "%.1f", targetTemp))
                }
            } else {
                b.pausedCoolingTemp.text = getString(R.string.emulation_cooling_in_progress)
            }
        } catch (_: Throwable) {
            b.pausedCoolingTemp.text = getString(R.string.emulation_cooling_in_progress)
        }
    }

    private fun resumeEmulationFromUi() {
        stopCoolingTimer()
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
                activity?.window?.setSustainedPerformanceMode(true)
            }
        } catch (_: Throwable) {}
        clearPausedFrame()
        emulationState.resume()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            try {
                val gameManager = context?.getSystemService(GameManager::class.java)
                gameManager?.setGameState(GameState(false, GameState.MODE_GAMEPLAY_UNINTERRUPTIBLE))
            } catch (_: Throwable) {}
        }
        updatePauseMenuEntry(emulationState.isPaused)
        updatePausedFrameVisibility()
    }

    private fun clearPausedFrame() {
        val b = _binding
        b?.pausedFrameImage?.setVisible(false)
        b?.pausedFrameImage?.setImageDrawable(null)
        pausedFrameBitmap?.recycle()
        pausedFrameBitmap = null
    }

    private fun setupFloatingTranslateButton() {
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

        val toggleItem = b.inGameMenu.menu.findItem(R.id.menu_toggle_translate_button)
        toggleItem?.title = if (enabled) {
            getString(R.string.translator_disable_floating_button)
        } else {
            getString(R.string.translator_enable_floating_button)
        }
    }

    private fun showQuickTranslatorMenu() {
        val b = _binding ?: return
        val prefs = androidx.preference.PreferenceManager.getDefaultSharedPreferences(requireContext())
        val curEngine = prefs.getString("translator_engine", "google") ?: "google"
        val curTriggerMode = prefs.getString("translator_trigger_mode", "on_demand") ?: "on_demand"
        var isAutoTranslate = curTriggerMode == "auto_screen_change"
        var autoSpeak = prefs.getBoolean("translator_auto_speak", false)

        val menuBinding = org.yuzu.yuzu_emu.databinding.DialogQuickTranslatorMenuBinding.inflate(layoutInflater)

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

        val dialog = com.google.android.material.dialog.MaterialAlertDialogBuilder(requireContext(), R.style.EdenMaterialDialog)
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

    private fun showQuickEnginePicker() {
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

        com.google.android.material.dialog.MaterialAlertDialogBuilder(requireContext())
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

    private fun showEdenSnackbar(text: String, isSuccess: Boolean = true) {
        val surface = _binding?.surfaceEmulation ?: return
        try {
            com.google.android.material.snackbar.Snackbar.make(surface, text, com.google.android.material.snackbar.Snackbar.LENGTH_SHORT).apply {
                view.setBackgroundResource(R.drawable.theme_card_background)
                view.backgroundTintList = android.content.res.ColorStateList.valueOf(
                    androidx.core.content.ContextCompat.getColor(requireContext(), R.color.eden_card_background)
                )
                val textView = view.findViewById<android.widget.TextView>(com.google.android.material.R.id.snackbar_text)
                textView?.setTextColor(
                    if (isSuccess) androidx.core.content.ContextCompat.getColor(requireContext(), R.color.synthwave_neon_cyan)
                    else androidx.core.content.ContextCompat.getColor(requireContext(), R.color.synthwave_neon_red)
                )
                textView?.setTypeface(null, android.graphics.Typeface.BOLD)
                show()
            }
        } catch (_: Exception) {}
    }

    fun triggerScreenTranslation() {
        val binding = _binding ?: return
        gameTranslatorManager?.triggerTranslation(binding.surfaceEmulation)
    }

    fun togglePauseEmulation() {
        if (emulationState.isPaused) {
            resumeEmulationFromUi()
        } else {
            pauseEmulationAndCaptureFrame()
        }
    }

    fun toggleFastForward() {
        val isTurbo = NativeLibrary.isTurboMode()
        NativeLibrary.setTurboSpeedLimit(!isTurbo)
        val ffMsg = getString(if (!isTurbo) R.string.turbo_mode_on else R.string.turbo_mode_off)
        showEdenSnackbar(ffMsg, true)
    }

    fun captureScreenshotToGallery() {
        val frameData = NativeLibrary.getAppletCaptureBuffer()
        val width = NativeLibrary.getAppletCaptureWidth()
        val height = NativeLibrary.getAppletCaptureHeight()
        if (frameData.isNotEmpty() && width > 0 && height > 0) {
            lifecycleScope.launch(Dispatchers.IO) {
                try {
                    val bitmap = android.graphics.Bitmap.createBitmap(width, height, android.graphics.Bitmap.Config.ARGB_8888)
                    bitmap.copyPixelsFromBuffer(java.nio.ByteBuffer.wrap(frameData))
                    val picturesDir = android.os.Environment.getExternalStoragePublicDirectory(android.os.Environment.DIRECTORY_PICTURES)
                    val switchDir = java.io.File(picturesDir, "STORM_SWITCH")
                    switchDir.mkdirs()
                    val fileName = "Screenshot_${System.currentTimeMillis()}.png"
                    val outFile = java.io.File(switchDir, fileName)
                    java.io.FileOutputStream(outFile).use { out ->
                        bitmap.compress(android.graphics.Bitmap.CompressFormat.PNG, 100, out)
                    }
                    bitmap.recycle()
                    withContext(Dispatchers.Main) {
                        showEdenSnackbar(getString(R.string.emulation_screenshot_saved_fmt, fileName), true)
                    }
                } catch (e: Exception) {
                    withContext(Dispatchers.Main) {
                        showEdenSnackbar(getString(R.string.emulation_screenshot_err_fmt, e.localizedMessage ?: ""), false)
                    }
                }
            }
        }
    }

    fun captureSaveStateScreenshot(targetPath: String): Boolean {
        if (targetPath.isEmpty()) return false
        return try {
            val frameData = NativeLibrary.getAppletCaptureBuffer()
            val width = NativeLibrary.getAppletCaptureWidth()
            val height = NativeLibrary.getAppletCaptureHeight()
            if (frameData.isNotEmpty() && width > 0 && height > 0) {
                val bitmap = android.graphics.Bitmap.createBitmap(width, height, android.graphics.Bitmap.Config.ARGB_8888)
                bitmap.copyPixelsFromBuffer(java.nio.ByteBuffer.wrap(frameData))
                val targetFile = java.io.File(targetPath)
                targetFile.parentFile?.mkdirs()
                java.io.FileOutputStream(targetFile).use { out ->
                    bitmap.compress(android.graphics.Bitmap.CompressFormat.PNG, 90, out)
                }
                bitmap.recycle()
                true
            } else {
                false
            }
        } catch (e: Exception) {
            android.util.Log.e("EmulationFragment", "Failed to capture save state screenshot: ${e.message}", e)
            false
        }
    }

    fun quickSaveSlot(slot: Int = 1) {
        if (!NativeLibrary.isRunning()) return
        lifecycleScope.launch(Dispatchers.IO) {
            try {
                val info = NativeLibrary.getSaveStateSlotInfo(slot)
                val previewPath = info.getOrNull(4) ?: ""
                if (previewPath.isNotEmpty()) {
                    withContext(Dispatchers.Main) {
                        captureSaveStateScreenshot(previewPath)
                    }
                }
                val res = NativeLibrary.saveStateSlot(slot, previewPath)
                withContext(Dispatchers.Main) {
                    if (res == 0) {
                        androidx.preference.PreferenceManager.getDefaultSharedPreferences(requireContext())
                            .edit().putInt("last_active_save_slot", slot).apply()
                        showEdenSnackbar(getString(R.string.save_state_saved_toast, slot), true)
                    } else if (res == 9) {
                        showEdenSnackbar(getString(R.string.save_state_unsupported_toast), false)
                    } else if (res == 10) {
                        showEdenSnackbar(getString(R.string.save_states_mode_disabled_toast), false)
                    } else {
                        showEdenSnackbar(getString(R.string.save_state_save_failed, slot), false)
                    }
                }
            } catch (e: Exception) {
                withContext(Dispatchers.Main) {
                    showEdenSnackbar(getString(R.string.save_state_save_failed, slot), false)
                }
            }
        }
    }

    fun quickLoadSlot(slot: Int = 1) {
        if (!NativeLibrary.isRunning()) return
        lifecycleScope.launch(Dispatchers.IO) {
            var targetSlot = slot
            try {
                var info = NativeLibrary.getSaveStateSlotInfo(targetSlot)
                var exists = info.getOrNull(0) == "1"

                if (!exists) {
                    // Try last saved slot from preferences first
                    val prefs = androidx.preference.PreferenceManager.getDefaultSharedPreferences(requireContext())
                    val lastSlot = prefs.getInt("last_active_save_slot", -1)
                    if (lastSlot in 1..10) {
                        val lastInfo = NativeLibrary.getSaveStateSlotInfo(lastSlot)
                        if (lastInfo.getOrNull(0) == "1") {
                            targetSlot = lastSlot
                            info = lastInfo
                            exists = true
                        }
                    }
                }

                if (!exists) {
                    // Automatically search for the freshest non-empty slot (1..10)
                    var freshestSlot = -1
                    var freshestTime = -1L
                    for (s in 1..10) {
                        try {
                            val sInfo = NativeLibrary.getSaveStateSlotInfo(s)
                            if (sInfo.getOrNull(0) == "1") {
                                val filePath = sInfo.getOrNull(3) ?: ""
                                val mtime = if (filePath.isNotEmpty()) java.io.File(filePath).lastModified() else 0L
                                if (mtime > freshestTime) {
                                    freshestTime = mtime
                                    freshestSlot = s
                                } else if (freshestSlot == -1) {
                                    freshestSlot = s
                                }
                            }
                        } catch (_: Exception) {}
                    }
                    if (freshestSlot != -1) {
                        targetSlot = freshestSlot
                        info = NativeLibrary.getSaveStateSlotInfo(targetSlot)
                        exists = true
                    }
                }

                if (!exists) {
                    withContext(Dispatchers.Main) {
                        showEdenSnackbar(getString(R.string.save_state_empty), false)
                    }
                    return@launch
                }
                val saveMode = org.yuzu.yuzu_emu.features.settings.model.IntSetting.SAVE_STATES_MODE.getInt()
                if (saveMode == 2 && !sWarnedExperimentalLoad) {
                    sWarnedExperimentalLoad = true
                    withContext(Dispatchers.Main) {
                        showEdenSnackbar(getString(R.string.save_state_experimental_warning), false)
                    }
                }
                val res = NativeLibrary.loadStateSlot(targetSlot)
                withContext(Dispatchers.Main) {
                    if (res == 0) {
                        showEdenSnackbar(getString(R.string.save_state_loaded_toast, targetSlot), true)
                    } else if (res == 9) {
                        showEdenSnackbar(getString(R.string.save_state_unsupported_toast), false)
                    } else if (res == 10) {
                        showEdenSnackbar(getString(R.string.save_states_mode_disabled_toast), false)
                    } else {
                        showEdenSnackbar(getString(R.string.save_state_load_failed, targetSlot), false)
                    }
                }
            } catch (e: Exception) {
                withContext(Dispatchers.Main) {
                    showEdenSnackbar(getString(R.string.save_state_load_failed, targetSlot), false)
                }
            }
        }
    }

    private fun getGameProgramIdHex(): String {
        val game = args.game
        if (game == null) return "DEFAULT"
        return try {
            val raw = game.programId.trim()
            val longVal = if (raw.startsWith("0x", ignoreCase = true)) {
                raw.substring(2).toULong(16).toLong()
            } else if (raw.all { it.isDigit() }) {
                raw.toULong().toLong()
            } else {
                raw.toULong(16).toLong()
            }
            if (longVal != 0L) java.lang.String.format("%016X", longVal) else "DEFAULT"
        } catch (_: Exception) {
            if (game.programId.isNotEmpty()) game.programId.uppercase() else "DEFAULT"
        }
    }

    private fun handleLoadAmiiboSelection(): Boolean {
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

        val dialogBinding = org.yuzu.yuzu_emu.databinding.DialogAmiiboSelectionBinding.inflate(layoutInflater)
        val dialog = MaterialAlertDialogBuilder(requireContext())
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

    private fun handleAmiiboLoadResult(result: Int) {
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

    private fun showAmiiboDialog(@StringRes messageRes: Int) {
        if (!isAdded) {
            return
        }

        MaterialAlertDialogBuilder(requireContext())
            .setTitle(R.string.amiibo_title)
            .setMessage(messageRes)
            .setPositiveButton(R.string.ok, null)
            .show()
    }

    private suspend fun readAmiiboFile(uri: Uri): ByteArray? =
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

    override fun onPause() {
        gameTranslatorManager?.pauseTranslation()
        if (emulationActivity?.isInPictureInPictureMode != true) {
            perfStatsRunnable?.let { perfStatsUpdateHandler.removeCallbacks(it) }
            socRunnable?.let { socUpdateHandler.removeCallbacks(it) }
            loadStatsRunnable?.let { loadStatsUpdateHandler.removeCallbacks(it) }
        }
        if (this::emulationState.isInitialized) {
            if (emulationState.isRunning && emulationActivity?.isInPictureInPictureMode != true) {
                pauseEmulationAndCaptureFrame()
            } else {
                updatePausedFrameVisibility()
            }
        }
        super.onPause()
    }

    override fun onStop() {
        if (emulationActivity?.isInPictureInPictureMode != true) {
            perfStatsRunnable?.let { perfStatsUpdateHandler.removeCallbacks(it) }
            socRunnable?.let { socUpdateHandler.removeCallbacks(it) }
            loadStatsRunnable?.let { loadStatsUpdateHandler.removeCallbacks(it) }
        }
        if (this::emulationState.isInitialized) {
            if (emulationState.isRunning && emulationActivity?.isInPictureInPictureMode != true) {
                emulationState.pause()
                updatePauseMenuEntry(true)
            }
        }
        super.onStop()
    }

    override fun onDestroyView() {
        super.onDestroyView()
        amiiboLoadJob?.cancel()
        amiiboLoadJob = null
        perfStatsRunnable?.let { perfStatsUpdateHandler.removeCallbacks(it) }
        socRunnable?.let { socUpdateHandler.removeCallbacks(it) }
        loadStatsRunnable?.let { loadStatsUpdateHandler.removeCallbacks(it) }
        stopCoolingTimer()
        handler.removeCallbacksAndMessages(null)
        clearPausedFrame()
        gameTranslatorManager?.onDestroy()
        gameTranslatorManager = null
        _binding?.surfaceInputOverlay?.touchEventListener = null
        _binding = null
        isAmiiboPickerOpen = false
        if (!hasNewerEmulationFragment()) {
            GameFixDatabase.cleanupSession(game)
            try {
                NativeConfig.unloadPerGameConfig()
                NativeConfig.reloadGlobalConfig()
            } catch (_: Exception) {}
        }
    }

    override fun onDetach() {
        if (!hasNewerEmulationFragment()) {
            GameFixDatabase.cleanupSession(game)
            try {
                NativeConfig.unloadPerGameConfig()
                NativeConfig.reloadGlobalConfig()
            } catch (_: Exception) {}
            NativeLibrary.clearEmulationActivity()
        }
        super.onDetach()
    }

    override fun onResume() {
        super.onResume()
        gameTranslatorManager?.resumeTranslation()
        NativeLibrary.refreshThreadPolicies()
        val currentGame = game ?: args.game
        if (currentGame != null) {
            if (GameFixDatabase.isUserCustomConfig(currentGame) || shouldUseCustom) {
                if (!NativeConfig.isPerGameConfigLoaded()) {
                    SettingsFile.loadCustomConfig(currentGame)
                }
            }
            NativeLibrary.applySettings()
        }
        val b = _binding ?: return
        updateStatsPosition(IntSetting.PERF_OVERLAY_POSITION.getInt())
        updateSocPosition(IntSetting.SOC_OVERLAY_POSITION.getInt())

        if (emulationViewModel.emulationStarted.value && !emulationViewModel.isEmulationStopping.value) {
            if (BooleanSetting.SHOW_PERFORMANCE_OVERLAY.getBoolean()) {
                perfStatsRunnable?.let {
                    perfStatsUpdateHandler.removeCallbacks(it)
                    perfStatsUpdateHandler.post(it)
                }
            }
            if (BooleanSetting.SHOW_SOC_OVERLAY.getBoolean()) {
                socRunnable?.let {
                    socUpdateHandler.removeCallbacks(it)
                    socUpdateHandler.post(it)
                }
            }
            if (BooleanSetting.SHOW_DEVICE_LOAD_OVERLAY.getBoolean()) {
                loadStatsRunnable?.let {
                    loadStatsUpdateHandler.removeCallbacks(it)
                    loadStatsUpdateHandler.post(it)
                }
            }
        }

        if (this::emulationState.isInitialized) {
            b.inGameMenu.post {
                if (!this::emulationState.isInitialized || _binding == null) return@post
                updatePauseMenuEntry(emulationState.isPaused)
                updatePausedFrameVisibility()
            }
        }

        // if the overlay auto-hide setting is changed while paused,
        // we need to reinitialize the auto-hide timer
        initializeOverlayAutoHide()

        // Ensure touch overlay skin theme, scale and opacity are refreshed immediately
        b.surfaceInputOverlay.refreshControls()

        addQuickSettings()
    }

    private fun resetInputOverlay() {
        IntSetting.OVERLAY_SCALE.reset()
        IntSetting.OVERLAY_OPACITY.reset()
        binding.surfaceInputOverlay.post {
            binding.surfaceInputOverlay.resetLayoutVisibilityAndPlacement()
            binding.surfaceInputOverlay.resetIndividualControlScale()
        }
    }

    @SuppressLint("DefaultLocale")
    private fun updateShowStatsOverlay() {
        val showPerfOverlay = BooleanSetting.SHOW_PERFORMANCE_OVERLAY.getBoolean()
        binding.showStatsOverlayText.apply {
            setSingleLine(false)
            maxLines = 4
            ellipsize = null
            setTextColor(
                MaterialColors.getColor(
                    this,
                    com.google.android.material.R.attr.colorPrimary
                )
            )
        }
        binding.showStatsOverlayText.setVisible(showPerfOverlay)
        val SYSTEM_FPS = 0
        val FPS = 1
        val FRAMETIME = 2
        //val SPEED = 3
        val sb = StringBuilder()
        perfStatsUpdater = {
            if (emulationViewModel.emulationStarted.value &&
                !emulationViewModel.isEmulationStopping.value
            ) {
                val needsGlobal = !NativeConfig.isPerGameConfigLoaded()
                val perfStats = NativeLibrary.getPerfStats()
                val systemFps = perfStats[SYSTEM_FPS]
                val actualFps = perfStats[FPS]
                val isFrameGen = BooleanSetting.RENDERER_FRAME_GEN.getBoolean(needsGlobal) && LosslessScalingHelper.isInstalled()

                val currentShowPerfOverlay = BooleanSetting.SHOW_PERFORMANCE_OVERLAY.getBoolean(needsGlobal)
                binding.showStatsOverlayText.setVisible(currentShowPerfOverlay)
                if (currentShowPerfOverlay) {
                    sb.setLength(0)

                    if (BooleanSetting.SHOW_FPS.getBoolean(needsGlobal)) {
                        val fpsText = if (isFrameGen && systemFps > 0.0) {
                            val mult = IntSetting.RENDERER_FRAME_GEN_MULTIPLIER.getInt(needsGlobal).coerceIn(2, 4)
                            val tag = "LSFG ${mult}X"
                            String.format(java.util.Locale.US, "FPS: %.0f [%s -> %.0f]", actualFps, tag, systemFps)
                        } else {
                            String.format(java.util.Locale.US, "FPS: %.0f", actualFps)
                        }
                        sb.append(fpsText)
                    }

                    if (BooleanSetting.SHOW_FRAMETIME.getBoolean(needsGlobal)) {
                        if (sb.isNotEmpty()) sb.append(" | ")
                        sb.append(
                            String.format(
                                "FT: %.1fms",
                                (perfStats[FRAMETIME] * 1000.0f).toFloat()
                            )
                        )
                    }

                    if (BooleanSetting.SHOW_APP_RAM_USAGE.getBoolean(needsGlobal)) {
                        if (sb.isNotEmpty()) sb.append(" | ")
                        val appRamUsage =
                            File("/proc/self/statm").readLines()[0].split(' ')[1].toLong() * 4096 / 1000000
                        sb.append(getString(R.string.process_ram, appRamUsage))
                    }

                    if (BooleanSetting.SHOW_SYSTEM_RAM_USAGE.getBoolean(needsGlobal)) {
                        if (sb.isNotEmpty()) sb.append(" | ")
                        context?.let { ctx ->
                            val activityManager =
                                ctx.getSystemService(Context.ACTIVITY_SERVICE) as ActivityManager
                            val memInfo = ActivityManager.MemoryInfo()
                            activityManager.getMemoryInfo(memInfo)
                            val usedRamMB = (memInfo.totalMem - memInfo.availMem) / 1048576L
                            sb.append("RAM: $usedRamMB MB")
                        }
                    }

                    if (BooleanSetting.SHOW_BAT_TEMPERATURE.getBoolean(needsGlobal)) {
                        if (sb.isNotEmpty()) sb.append(" | ")

                        val batteryTemp = getBatteryTemperature()
                        when (IntSetting.BAT_TEMPERATURE_UNIT.getInt(needsGlobal)) {
                            0 -> sb.append(String.format("%.1f°C", batteryTemp))
                            1 -> sb.append(
                                String.format(
                                    "%.1f°F",
                                    celsiusToFahrenheit(batteryTemp)
                                )
                            )
                        }
                    }

                    if (BooleanSetting.SHOW_POWER_INFO.getBoolean(needsGlobal)) {
                        if (sb.isNotEmpty()) sb.append(" | ")

                        val battery: BatteryManager =
                            requireContext().getSystemService(Context.BATTERY_SERVICE) as BatteryManager
                        val batteryIntent = requireContext().registerReceiver(
                            null,
                            IntentFilter(Intent.ACTION_BATTERY_CHANGED)
                        )

                        val capacity = battery.getIntProperty(BATTERY_PROPERTY_CAPACITY)
                        val nowUAmps = battery.getIntProperty(BATTERY_PROPERTY_CURRENT_NOW)

                        sb.append(String.format("%.1fA (%d%%)", nowUAmps / 1000000.0, capacity))

                        val status = batteryIntent?.getIntExtra(BatteryManager.EXTRA_STATUS, -1)
                        val isCharging = status == BatteryManager.BATTERY_STATUS_CHARGING ||
                                status == BatteryManager.BATTERY_STATUS_FULL

                        if (isCharging) {
                            sb.append(" ${getString(R.string.charging)}")
                        }
                    }

                    val shadersBuilding = NativeLibrary.getShadersBuilding()

                    if (BooleanSetting.SHOW_SHADERS_BUILDING.getBoolean(needsGlobal) && shadersBuilding != 0) {
                        if (sb.isNotEmpty()) sb.append(" | ")

                        val prefix = getString(R.string.shaders_prefix)
                        val suffix = getString(R.string.shaders_suffix)
                        sb.append(String.format("$prefix %d $suffix", shadersBuilding))
                    }

                    if (sessionStartTime == 0L) {
                        sessionStartTime = android.os.SystemClock.elapsedRealtime()
                    }

                    val targetPerfBg = if (BooleanSetting.PERF_OVERLAY_BACKGROUND.getBoolean(needsGlobal)) {
                        R.color.yuzu_transparent_black
                    } else {
                        0
                    }
                    if (lastPerfBgRes != targetPerfBg) {
                        lastPerfBgRes = targetPerfBg
                        binding.showStatsOverlayText.setBackgroundResource(targetPerfBg)
                    }

                    binding.showStatsOverlayText.text = sb.toString()
                }

                // Auto-correction floating button: show ONLY if FPS < 30.0 and battery temp >= 40.0°C
                val currentBatteryTemp = getBatteryTemperature()
                val shouldShowAutoCorrection = actualFps > 0.0 && actualFps < 30.0 && currentBatteryTemp >= 40.0f
                val targetVisibility = if (shouldShowAutoCorrection) View.VISIBLE else View.GONE
                if (binding.buttonFloatingAutoCorrection.visibility != targetVisibility) {
                    binding.buttonFloatingAutoCorrection.visibility = targetVisibility
                }

                // Emergency thermal protection: if enabled and battery/chipset reaches user-configured threshold,
                // trigger forced pause to allow the hardware to cool down safely.
                val thermalProtectionEnabled = BooleanSetting.THERMAL_EMERGENCY_PROTECTION.getBoolean(needsGlobal)
                val thermalLimit = IntSetting.THERMAL_EMERGENCY_LIMIT.getInt(needsGlobal).toFloat().coerceIn(44.0f, 60.0f)
                if (thermalProtectionEnabled && currentBatteryTemp >= thermalLimit && this@EmulationFragment::emulationState.isInitialized && !emulationState.isPaused) {
                    pauseEmulationAndCaptureFrame()
                    context?.let { ctx ->
                        val tempStr = String.format(java.util.Locale.US, "%.1f", currentBatteryTemp)
                        val toastMsg = ctx.getString(R.string.thermal_emergency_pause_toast, tempStr)
                        android.widget.Toast.makeText(
                            ctx,
                            toastMsg,
                            android.widget.Toast.LENGTH_LONG
                        ).show()
                    }
                }
                loadStatsUpdater?.invoke()
                val frametimeSec = perfStats[FRAMETIME]
                if (frametimeSec > 0.0) {
                    org.yuzu.yuzu_emu.utils.AdpfManager.reportActualWorkDuration((frametimeSec * 1_000_000_000.0).toLong())
                } else if (!org.yuzu.yuzu_emu.utils.AdpfManager.isSessionActive() && !NativeLibrary.isPaused()) {
                    context?.let { org.yuzu.yuzu_emu.utils.AdpfManager.initSession(it, 60f) }
                }
            }
            perfStatsUpdateHandler.postDelayed(perfStatsRunnable!!, 1000)
        }
        perfStatsRunnable?.let { perfStatsUpdateHandler.removeCallbacks(it) }
        perfStatsRunnable = Runnable { perfStatsUpdater?.invoke() }
        perfStatsUpdateHandler.post(perfStatsRunnable!!)
    }

    private fun updateStatsPosition(position: Int) {
        updateOverlayPosition(binding.showStatsOverlayText, position)
        updateSocPosition(IntSetting.SOC_OVERLAY_POSITION.getInt())
    }

    private fun updateSocPosition(position: Int) {
        val params = binding.showSocOverlayText.layoutParams as FrameLayout.LayoutParams
        val statsPos = IntSetting.PERF_OVERLAY_POSITION.getInt()
        val isSamePos = position == statsPos
        val offset = if (isSamePos && BooleanSetting.SHOW_PERFORMANCE_OVERLAY.getBoolean()) {
            resources.getDimensionPixelSize(R.dimen.spacing_xtralarge) + 16
        } else {
            0
        }

        when (position) {
            0 -> {
                params.gravity = (Gravity.TOP or Gravity.START)
                params.setMargins(resources.getDimensionPixelSize(R.dimen.spacing_large), offset, 0, 0)
            }
            1 -> {
                params.gravity = (Gravity.TOP or Gravity.CENTER_HORIZONTAL)
                params.setMargins(0, offset, 0, 0)
            }
            2 -> {
                params.gravity = (Gravity.TOP or Gravity.END)
                params.setMargins(0, offset, resources.getDimensionPixelSize(R.dimen.spacing_large), 0)
            }
            3 -> {
                params.gravity = (Gravity.BOTTOM or Gravity.START)
                params.setMargins(resources.getDimensionPixelSize(R.dimen.spacing_large), 0, 0, offset)
            }
            4 -> {
                params.gravity = (Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL)
                params.setMargins(0, 0, 0, offset)
            }
            5 -> {
                params.gravity = (Gravity.BOTTOM or Gravity.END)
                params.setMargins(0, 0, resources.getDimensionPixelSize(R.dimen.spacing_large), offset)
            }
        }
    }

    private fun updateOverlayPosition(overlay: MaterialTextView, position: Int) {
        val params = overlay.layoutParams as FrameLayout.LayoutParams
        when (position) {
            0 -> {
                params.gravity = (Gravity.TOP or Gravity.START)
                params.setMargins(resources.getDimensionPixelSize(R.dimen.spacing_large), 0, 0, 0)
            }

            1 -> {
                params.gravity = (Gravity.TOP or Gravity.CENTER_HORIZONTAL)
            }

            2 -> {
                params.gravity = (Gravity.TOP or Gravity.END)
                params.setMargins(0, 0, resources.getDimensionPixelSize(R.dimen.spacing_large), 0)
            }

            3 -> {
                params.gravity = (Gravity.BOTTOM or Gravity.START)
                params.setMargins(resources.getDimensionPixelSize(R.dimen.spacing_large), 0, 0, 0)
            }

            4 -> {
                params.gravity = (Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL)
            }

            5 -> {
                params.gravity = (Gravity.BOTTOM or Gravity.END)
                params.setMargins(0, 0, resources.getDimensionPixelSize(R.dimen.spacing_large), 0)
            }
        }
    }

    private fun getBatteryTemperature(): Float {
        try {
            val batteryIntent =
                requireContext().registerReceiver(null, IntentFilter(Intent.ACTION_BATTERY_CHANGED))
            // Temperature in tenths of a degree Celsius
            val temperature = batteryIntent?.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, 0) ?: 0
            // Convert to degrees Celsius
            return temperature / 10.0f
        } catch (e: Exception) {
            return 0.0f
        }
    }

    private fun celsiusToFahrenheit(celsius: Float): Float {
        return (celsius * 9 / 5) + 32
    }

    private fun updateSocOverlay() {
        val showSOCOverlay = BooleanSetting.SHOW_SOC_OVERLAY.getBoolean()
        binding.showSocOverlayText.apply {
            setSingleLine(true)
            maxLines = 1
            ellipsize = null
            setTextColor(
                MaterialColors.getColor(
                    this,
                    com.google.android.material.R.attr.colorPrimary
                )
            )
        }
        binding.showSocOverlayText.setVisible(showSOCOverlay)

        if (showSOCOverlay) {
            val sb = StringBuilder()
            val appendWithPipe: (String) -> Unit = { text ->
                if (text.isNotEmpty()) {
                    if (sb.isNotEmpty()) sb.append("\u00A0|\u00A0")
                    sb.append(text.replace(' ', '\u00A0'))
                }
            }
            socUpdater = {
                if (emulationViewModel.emulationStarted.value &&
                    !emulationViewModel.isEmulationStopping.value
                ) {
                    sb.setLength(0)

                    if (BooleanSetting.SHOW_BUILD_ID.getBoolean()) {
                        appendWithPipe(buildId)
                    }

                    if (BooleanSetting.SHOW_DRIVER_VERSION.getBoolean()) {
                        val activeSummary = runCatching { NativeLibrary.getActiveVulkanDriverSummary() }.getOrDefault("")
                        val effectiveDriver = if (activeSummary.isNotBlank() && !activeSummary.equals("System Vulkan", ignoreCase = true)) {
                            activeSummary
                        } else {
                            driverInUse
                        }
                        val cleanDriver = sanitizeDriverForHud(effectiveDriver)
                        if (cleanDriver.isNotEmpty()) {
                            val line1 = sb.toString()
                            if (line1.contains("STORM DRIVER") &&
                                (cleanDriver.startsWith("STORM DRIVER") || cleanDriver.contains("26.99.99"))
                            ) {
                                // Omit redundant driver name or Mesa internal number if already displayed on line 1
                            } else {
                                appendWithPipe(cleanDriver)
                            }
                        }
                    }

                    if (BooleanSetting.SHOW_DEVICE_MODEL.getBoolean()) {
                        appendWithPipe(Build.MODEL)
                    }

                    if (BooleanSetting.SHOW_GPU_MODEL.getBoolean()) {
                        appendWithPipe(gpuModel)
                    }

                    if (Build.VERSION.SDK_INT >= 31) {
                        if (BooleanSetting.SHOW_SOC_MODEL.getBoolean()) {
                            appendWithPipe(Build.SOC_MODEL)
                        }
                    }

                    if (BooleanSetting.SHOW_FW_VERSION.getBoolean()) {
                        appendWithPipe(fwVersion)
                    }

                    val dm = resources.displayMetrics
                    val widthDp = dm.widthPixels / dm.density
                    val textSizeSp = if (widthDp < 600) 9.5f else if (widthDp < 750) 10.5f else 11.5f
                    if (lastSocTextSizeSp != textSizeSp) {
                        lastSocTextSizeSp = textSizeSp
                        binding.showSocOverlayText.setTextSize(android.util.TypedValue.COMPLEX_UNIT_SP, textSizeSp)
                    }
                    binding.showSocOverlayText.text = sb.toString()

                    val targetSocBg = if (BooleanSetting.SOC_OVERLAY_BACKGROUND.getBoolean()) {
                        R.color.yuzu_transparent_black
                    } else {
                        0
                    }
                    if (lastSocBgRes != targetSocBg) {
                        lastSocBgRes = targetSocBg
                        binding.showSocOverlayText.setBackgroundResource(targetSocBg)
                    }
                }

                socUpdateHandler.postDelayed(socRunnable!!, 1000)
            }
            socRunnable = Runnable { socUpdater?.invoke() }
            socUpdateHandler.post(socRunnable!!)
        } else {
            socRunnable?.let { socUpdateHandler.removeCallbacks(it) }
        }
    }

    private fun updateDeviceLoadOverlay() {
        val showLoadOverlay = BooleanSetting.SHOW_DEVICE_LOAD_OVERLAY.getBoolean()
        binding.showLoadOverlayText.apply {
            setSingleLine(true)
            maxLines = 1
            ellipsize = null
            setTextColor(
                MaterialColors.getColor(
                    this,
                    com.google.android.material.R.attr.colorPrimary
                )
            )
        }
        binding.showLoadOverlayText.setVisible(showLoadOverlay)

        if (showLoadOverlay) {
            val sb = StringBuilder()
            loadStatsUpdater = {
                if (emulationViewModel.emulationStarted.value &&
                    !emulationViewModel.isEmulationStopping.value
                ) {
                    sb.setLength(0)

                    // 1. CPU Usage Calculation (Android SELinux Safe: Process.getElapsedCpuTime() + /proc/stat fallback)
                    var cpuUsagePercent = 0
                    val curProcessCpuTime = android.os.Process.getElapsedCpuTime()
                    val curWallTime = android.os.SystemClock.elapsedRealtime()
                    val numCores = Runtime.getRuntime().availableProcessors().coerceAtLeast(1)

                    if (prevCpuWallTime > 0L && curWallTime > prevCpuWallTime) {
                        val deltaCpu = curProcessCpuTime - prevCpuProcessTime
                        val deltaWall = curWallTime - prevCpuWallTime
                        val maxCpu = deltaWall * numCores
                        if (maxCpu > 0) {
                            // Process CPU usage scaled across all cores (0-100%)
                            cpuUsagePercent = ((deltaCpu * 100.0) / maxCpu).toInt().coerceIn(0, 100)
                        }
                    }
                    prevCpuProcessTime = curProcessCpuTime
                    prevCpuWallTime = curWallTime

                    // Optional fallback: check /proc/stat if accessible for whole-system CPU load
                    try {
                        val statFile = File("/proc/stat")
                        if (statFile.exists() && statFile.canRead()) {
                            val statLine = statFile.bufferedReader().readLine()
                            if (statLine != null && statLine.startsWith("cpu ")) {
                                val parts = statLine.split("\\s+".toRegex()).drop(1).mapNotNull { it.toLongOrNull() }
                                if (parts.size >= 4) {
                                    val user = parts[0]
                                    val nice = parts[1]
                                    val system = parts[2]
                                    val idle = parts[3]
                                    val iowait = if (parts.size > 4) parts[4] else 0L
                                    val irq = if (parts.size > 5) parts[5] else 0L
                                    val softirq = if (parts.size > 6) parts[6] else 0L
                                    val steal = if (parts.size > 7) parts[7] else 0L

                                    val currentIdle = idle + iowait
                                    val currentTotal = user + nice + system + currentIdle + irq + softirq + steal

                                    val deltaTotal = currentTotal - prevCpuTotal
                                    val deltaIdle = currentIdle - prevCpuIdle

                                    if (prevCpuTotal > 0 && deltaTotal > 0) {
                                        val deltaActive = deltaTotal - deltaIdle
                                        cpuUsagePercent = ((deltaActive * 100.0) / deltaTotal).toInt().coerceIn(0, 100)
                                    }

                                    prevCpuTotal = currentTotal
                                    prevCpuIdle = currentIdle
                                }
                            }
                        }
                    } catch (_: Exception) {}

                    // 2. GPU Usage Calculation
                    var gpuUsagePercent = -1
                    try {
                        val kgslBusy = File("/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage")
                        if (kgslBusy.exists() && kgslBusy.canRead()) {
                            val line = kgslBusy.readText().trim().replace("%", "").trim()
                            gpuUsagePercent = line.toIntOrNull() ?: -1
                        }
                        if (gpuUsagePercent < 0) {
                            val maliBusy = File("/sys/class/misc/mali0/device/utilization")
                            if (maliBusy.exists() && maliBusy.canRead()) {
                                gpuUsagePercent = (maliBusy.readText().trim().toIntOrNull() ?: -1).coerceIn(0, 100)
                            }
                        }
                    } catch (e: Exception) {
                        gpuUsagePercent = -1
                    }

                    // 3. RAM Usage (Process VmRSS + System Total/Used)
                    var ramText = ""
                    context?.let { ctx ->
                        try {
                            var appRssGb = -1.0
                            try {
                                val statusFile = File("/proc/self/status")
                                if (statusFile.exists() && statusFile.canRead()) {
                                    for (line in statusFile.readLines()) {
                                        if (line.startsWith("VmRSS:")) {
                                            val kb = line.replace(Regex("[^0-9]"), "").toLongOrNull()
                                            if (kb != null && kb > 0L) {
                                                appRssGb = kb / (1024.0 * 1024.0)
                                            }
                                            break
                                        }
                                    }
                                }
                            } catch (_: Exception) {}
                            val am = ctx.getSystemService(Context.ACTIVITY_SERVICE) as ActivityManager
                            val memInfo = ActivityManager.MemoryInfo()
                            am.getMemoryInfo(memInfo)
                            val sysUsedGb = (memInfo.totalMem - memInfo.availMem) / (1024.0 * 1024.0 * 1024.0)
                            val sysTotalGb = memInfo.totalMem / (1024.0 * 1024.0 * 1024.0)
                            ramText = if (appRssGb >= 0.0) {
                                String.format(java.util.Locale.US, "%.2f GB (%.1f/%.1f)", appRssGb, sysUsedGb, sysTotalGb)
                            } else {
                                String.format(java.util.Locale.US, "%.1f/%.1f GB", sysUsedGb, sysTotalGb)
                            }
                        } catch (e: Exception) {}
                    }

                    // 4. Device Temperature
                    val temp = getBatteryTemperature()
                    val tempStr = String.format(java.util.Locale.US, "%.1f°C", temp)

                    // 5. Game Resolution
                    val isDocked = BooleanSetting.USE_DOCKED_MODE.getBoolean()
                    val resSetting = IntSetting.RENDERER_RESOLUTION.getInt()
                    val (baseW, baseH) = if (isDocked) Pair(1920, 1080) else Pair(1280, 720)
                    val scale = when (resSetting) {
                        0 -> 0.5f
                        1 -> 0.65f
                        2 -> 0.75f
                        3 -> 1.0f
                        4 -> 1.25f
                        5 -> 1.5f
                        6 -> 2.0f
                        7 -> 3.0f
                        8 -> 4.0f
                        else -> 1.0f
                    }
                    val actualW = (baseW * scale).toInt()
                    val actualH = (baseH * scale).toInt()

                    // Build formatted string without emojis per STORM Single Icon / Zero Emoji Mandate
                    sb.append("${actualW}x${actualH}\u00A0|\u00A0${getString(R.string.emulation_hud_cpu)}\u00A0$cpuUsagePercent%")
                    if (gpuUsagePercent >= 0) {
                        sb.append("\u00A0|\u00A0${getString(R.string.emulation_hud_gpu)}\u00A0$gpuUsagePercent%")
                    }
                    if (ramText.isNotEmpty()) {
                        sb.append("\u00A0|\u00A0${getString(R.string.emulation_hud_ram)}\u00A0${ramText.replace(' ', '\u00A0')}")
                    }
                    sb.append("\u00A0|\u00A0$tempStr")

                    // Position layout params: under SOC overlay if enabled, else Top-Right
                    val showSoc = BooleanSetting.SHOW_SOC_OVERLAY.getBoolean()
                    val params = binding.showLoadOverlayText.layoutParams as FrameLayout.LayoutParams
                    params.gravity = Gravity.TOP or Gravity.END
                    val socHeight = binding.showSocOverlayText.height.takeIf { it > 0 } ?: (resources.getDimensionPixelSize(R.dimen.spacing_large) + 16)
                    val topMargin = if (showSoc) {
                        resources.getDimensionPixelSize(R.dimen.spacing_large) + socHeight + 4
                    } else {
                        resources.getDimensionPixelSize(R.dimen.spacing_large)
                    }
                    params.setMargins(0, topMargin, resources.getDimensionPixelSize(R.dimen.spacing_large), 0)
                    binding.showLoadOverlayText.layoutParams = params

                    val targetLoadBg = if (BooleanSetting.SOC_OVERLAY_BACKGROUND.getBoolean()) {
                        R.color.yuzu_transparent_black
                    } else {
                        0
                    }
                    if (lastLoadBgRes != targetLoadBg) {
                        lastLoadBgRes = targetLoadBg
                        binding.showLoadOverlayText.setBackgroundResource(targetLoadBg)
                    }

                    val dm = resources.displayMetrics
                    val widthDp = dm.widthPixels / dm.density
                    val textSizeSp = if (widthDp < 600) 9.5f else if (widthDp < 750) 10.5f else 11.5f
                    if (lastLoadTextSizeSp != textSizeSp) {
                        lastLoadTextSizeSp = textSizeSp
                        binding.showLoadOverlayText.setTextSize(android.util.TypedValue.COMPLEX_UNIT_SP, textSizeSp)
                    }
                    binding.showLoadOverlayText.text = sb.toString()
                }

            }
            loadStatsUpdater?.invoke()
        }
    }

    @SuppressLint("SourceLockedOrientationActivity")
    private fun updateOrientation() {
        if (isQuickSettingsMenuOpen) {
            return
        }
        emulationActivity?.let {
            val orientationSetting =
                EmulationOrientation.from(IntSetting.RENDERER_SCREEN_LAYOUT.getInt())
            val targetOrientation = when (orientationSetting) {
                EmulationOrientation.Unspecified -> ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED
                EmulationOrientation.SensorLandscape ->
                    ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE

                EmulationOrientation.Landscape -> ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE
                EmulationOrientation.ReverseLandscape ->
                    ActivityInfo.SCREEN_ORIENTATION_REVERSE_LANDSCAPE

                EmulationOrientation.SensorPortrait ->
                    ActivityInfo.SCREEN_ORIENTATION_SENSOR_PORTRAIT

                EmulationOrientation.Portrait -> ActivityInfo.SCREEN_ORIENTATION_PORTRAIT
                EmulationOrientation.ReversePortrait ->
                    ActivityInfo.SCREEN_ORIENTATION_REVERSE_PORTRAIT
            }
            if (it.requestedOrientation != targetOrientation) {
                it.requestedOrientation = targetOrientation
            }
        }
    }

    fun updateScreenLayout() {
        val b = _binding ?: return
        // Keep SurfaceView full-screen (MATCH_PARENT x MATCH_PARENT) at all times so Vulkan
        // WindowAdaptPass & EmuWindow_Android::UpdateCurrentFramebufferLayout handle all 17
        // aspect ratios + vertical alignments cleanly without SurfaceView / OEM WSI mismatches
        // or CoordinatorLayout relayout jitter under QuickSettings.
        b.surfaceEmulation.setAspectRatio(null)
        b.surfaceEmulation.holder.setSizeFromLayout()
        val existing = b.surfaceEmulation.layoutParams as? FrameLayout.LayoutParams
        if (existing == null ||
            existing.width != ViewGroup.LayoutParams.MATCH_PARENT ||
            existing.height != ViewGroup.LayoutParams.MATCH_PARENT ||
            existing.gravity != Gravity.CENTER
        ) {
            val params = FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
            params.gravity = Gravity.CENTER
            b.surfaceEmulation.layoutParams = params
        }
        if (!isQuickSettingsMenuOpen) {
            emulationActivity?.buildPictureInPictureParams()
            updateOrientation()
        }
    }

    fun onAspectRatioChanged() {
        updateScreenLayout()
    }


    private fun updateFoldableLayout(
        emulationActivity: EmulationActivity,
        newLayoutInfo: WindowLayoutInfo
    ) {
        val isFolding =
            (newLayoutInfo.displayFeatures.find { it is FoldingFeature } as? FoldingFeature)?.let {
                if (it.isSeparating) {
                    emulationActivity.requestedOrientation =
                        ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED
                    if (it.orientation == FoldingFeature.Orientation.HORIZONTAL) {
                        // Restrict emulation and overlays to the top of the screen
                        binding.emulationContainer.layoutParams.height = it.bounds.top
                        // Restrict input and menu drawer to the bottom of the screen
                        binding.inputContainer.layoutParams.height = it.bounds.bottom
                        binding.inGameMenu.layoutParams.height = it.bounds.bottom

                        isInFoldableLayout = true
                        binding.surfaceInputOverlay.layout = OverlayLayout.Foldable
                    }
                }
                it.isSeparating
            } ?: false
        if (!isFolding) {
            binding.emulationContainer.layoutParams.height = ViewGroup.LayoutParams.MATCH_PARENT
            binding.inputContainer.layoutParams.height = ViewGroup.LayoutParams.MATCH_PARENT
            binding.inGameMenu.layoutParams.height = ViewGroup.LayoutParams.MATCH_PARENT
            isInFoldableLayout = false
            updateOrientation()
            onConfigurationChanged(resources.configuration)
        }
        binding.emulationContainer.requestLayout()
        binding.inputContainer.requestLayout()
        binding.inGameMenu.requestLayout()
    }

    override fun surfaceCreated(holder: SurfaceHolder) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R && holder.surface.isValid) {
            try {
                val targetRate = if (BooleanSetting.RENDERER_FRAME_GEN.getBoolean()) {
                    IntSetting.RENDERER_FRAME_GEN_TARGET_RATE.getInt().toFloat().let { if (it > 0f) it else 120.0f }
                } else {
                    60.0f
                }
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                    holder.surface.setFrameRate(targetRate, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE, Surface.CHANGE_FRAME_RATE_ONLY_IF_SEAMLESS)
                } else {
                    holder.surface.setFrameRate(targetRate, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE)
                }
                Log.info("[EmulationFragment] Locked surface frame rate to $targetRate FPS (FIXED_SOURCE)")
            } catch (e: Exception) {
                Log.warning("[EmulationFragment] Failed to lock surface frame rate: ${e.message}")
            }
        }
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
        Log.debug("[EmulationFragment] Surface changed. Resolution: " + width + "x" + height)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R && holder.surface.isValid) {
            try {
                val targetRate = if (BooleanSetting.RENDERER_FRAME_GEN.getBoolean()) {
                    IntSetting.RENDERER_FRAME_GEN_TARGET_RATE.getInt().toFloat().let { if (it > 0f) it else 120.0f }
                } else {
                    60.0f
                }
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                    holder.surface.setFrameRate(targetRate, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE, Surface.CHANGE_FRAME_RATE_ONLY_IF_SEAMLESS)
                } else {
                    holder.surface.setFrameRate(targetRate, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE)
                }
            } catch (e: Exception) {
                Log.warning("[EmulationFragment] Failed to update surface frame rate: ${e.message}")
            }
        }
        if (!this::emulationState.isInitialized) {
            return
        }
        if (lastSurface === holder.surface && lastSurfaceWidth == width && lastSurfaceHeight == height) {
            updatePausedFrameVisibility()
            return
        }
        lastSurface = holder.surface
        lastSurfaceWidth = width
        lastSurfaceHeight = height
        lifecycleScope.launch {
            driverViewModel.isInteractionAllowed.first { it }
            if (holder.surface.isValid && this@EmulationFragment::emulationState.isInitialized) {
                emulationState.newSurface(holder.surface, width, height)
            }
        }
        if (holder.surface.isValid) {
            if (this::emulationState.isInitialized) {
                synchronized(emulationState) {
                    emulationState.updateSurfaceReference(holder.surface, width, height)
                }
            }
            NativeLibrary.surfaceChanged(holder.surface, width, height)
        }
        updatePausedFrameVisibility()
    }

    private var lastSurface: Surface? = null
    private var lastSurfaceWidth: Int = -1
    private var lastSurfaceHeight: Int = -1

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        lastSurface = null
        lastSurfaceWidth = -1
        lastSurfaceHeight = -1
        if (this::emulationState.isInitialized && !hasNewerEmulationFragment()) {
            emulationState.clearSurface()
        }
        sessionStartTime = 0L
    }

    private fun hasNewerEmulationFragment(): Boolean {
        val activity = emulationActivity ?: return false
        return try {
            val navHostFragment =
                activity.supportFragmentManager.findFragmentById(R.id.fragment_container) as? NavHostFragment
                    ?: return false
            val currentFragment = navHostFragment.childFragmentManager.fragments
                .filterIsInstance<EmulationFragment>()
                .firstOrNull()
            currentFragment != null && currentFragment !== this
        } catch (_: Exception) {
            false
        }
    }

    // xbzk: called from EmulationActivity when a new game is loaded while this fragment is still active,
    // to wait for the emulation thread to stop before allowing the ROM swap to proceed
    fun notifyWhenEmulationThreadStops(onStopped: () -> Unit) {
        if (!this::emulationState.isInitialized) {
            onStopped()
            return
        }
        val emuThread = runCatching { emulationState.emulationThread }.getOrNull()
        if (emuThread == null || !emuThread.isAlive) {
            onStopped()
            return
        }
        Thread({
            runCatching { emuThread.join(15000L) }
            Handler(Looper.getMainLooper()).post {
                onStopped()
            }
        }, "RomSwapWait").start()
    }

    // xbzk: called from EmulationActivity when a new game is loaded while this
    // fragment is still active, to stop the current emulation before swapping the ROM
    fun stopForRomSwap() {
        if (isStoppingForRomSwap) {
            return
        }
        isStoppingForRomSwap = true
        clearPausedFrame()
        emulationViewModel.setIsEmulationStopping(true)
        _binding?.let {
            binding.loadingText.setText(R.string.shutting_down)
            ViewUtils.showView(binding.loadingIndicator)
            ViewUtils.hideView(binding.inputContainer)
            ViewUtils.hideView(binding.showStatsOverlayText)
        }
        if (this::emulationState.isInitialized) {
            emulationState.stop()
            if (NativeLibrary.isRunning() || NativeLibrary.isPaused()) {
                Log.warning("[EmulationFragment] ROM swap stop fallback: forcing native stop request.")
                NativeLibrary.stopEmulation()
            }
        } else {
            NativeLibrary.stopEmulation()
        }
        NativeConfig.reloadGlobalConfig()
    }

    private fun showOverlayOptions() {
        val anchor = binding.inGameMenu.findViewById<View>(R.id.menu_overlay_controls)
        val popup = PopupMenu(requireContext(), anchor)

        popup.menuInflater.inflate(R.menu.menu_overlay_options, popup.menu)

        try {
            val fieldMPopup = PopupMenu::class.java.getDeclaredField("mPopup")
            fieldMPopup.isAccessible = true
            val mPopup = fieldMPopup.get(popup)
            mPopup?.javaClass?.getDeclaredMethod("setForceShowIcon", Boolean::class.javaPrimitiveType)
                ?.invoke(mPopup, true)
        } catch (_: Exception) {
        }

        popup.menu.apply {
            findItem(R.id.menu_show_stats_overlay).isChecked =
                BooleanSetting.SHOW_PERFORMANCE_OVERLAY.getBoolean()
            findItem(R.id.menu_show_soc_overlay).isChecked =
                BooleanSetting.SHOW_SOC_OVERLAY.getBoolean()
            findItem(R.id.menu_show_load_overlay).isChecked =
                BooleanSetting.SHOW_DEVICE_LOAD_OVERLAY.getBoolean()
            findItem(R.id.menu_rel_stick_center).isChecked =
                BooleanSetting.JOYSTICK_REL_CENTER.getBoolean()
            findItem(R.id.menu_dpad_slide).isChecked = BooleanSetting.DPAD_SLIDE.getBoolean()
            findItem(R.id.menu_button_slide).isChecked = BooleanSetting.BUTTON_SLIDE.getBoolean()
            findItem(R.id.menu_snap_to_grid).isChecked =
                BooleanSetting.OVERLAY_SNAP_TO_GRID.getBoolean()
            findItem(R.id.menu_haptics).isChecked = BooleanSetting.HAPTIC_FEEDBACK.getBoolean()
            findItem(R.id.menu_touchscreen).isChecked = BooleanSetting.TOUCHSCREEN.getBoolean()
        }

        popup.setOnDismissListener { NativeConfig.saveGlobalConfig() }
        popup.setOnMenuItemClickListener {
            when (it.itemId) {
                R.id.menu_show_stats_overlay -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.SHOW_PERFORMANCE_OVERLAY.setBoolean(it.isChecked)
                    updateShowStatsOverlay()
                    true
                }

                R.id.menu_show_soc_overlay -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.SHOW_SOC_OVERLAY.setBoolean(it.isChecked)
                    updateSocOverlay()
                    updateDeviceLoadOverlay()
                    true
                }

                R.id.menu_show_load_overlay -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.SHOW_DEVICE_LOAD_OVERLAY.setBoolean(it.isChecked)
                    updateDeviceLoadOverlay()
                    true
                }

                R.id.menu_edit_overlay -> {
                    binding.drawerLayout.close()
                    binding.surfaceInputOverlay.requestFocus()
                    startConfiguringControls()
                    true
                }

                R.id.menu_snap_to_grid -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.OVERLAY_SNAP_TO_GRID.setBoolean(it.isChecked)
                    binding.surfaceInputOverlay.invalidate()
                    true
                }

                R.id.menu_adjust_overlay -> {
                    adjustOverlay()
                    true
                }

                R.id.menu_overlay_theme -> {
                    TouchOverlayStyleDialogFragment.newInstance {
                        binding.surfaceInputOverlay.refreshControls()
                    }.show(parentFragmentManager, TouchOverlayStyleDialogFragment.TAG)
                    true
                }

                R.id.menu_toggle_controls -> {
                    OverlayToggleDialogFragment.newInstance {
                        binding.surfaceInputOverlay.refreshControls()
                    }.show(parentFragmentManager, OverlayToggleDialogFragment.TAG)
                    true
                }


                R.id.menu_rel_stick_center -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.JOYSTICK_REL_CENTER.setBoolean(it.isChecked)
                    true
                }

                R.id.menu_dpad_slide -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.DPAD_SLIDE.setBoolean(it.isChecked)
                    true
                }

                R.id.menu_button_slide -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.BUTTON_SLIDE.setBoolean(it.isChecked)
                    true
                }

                R.id.menu_haptics -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.HAPTIC_FEEDBACK.setBoolean(it.isChecked)
                    true
                }

                R.id.menu_touchscreen -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.TOUCHSCREEN.setBoolean(it.isChecked)
                    true
                }

                R.id.menu_reset_overlay -> {
                    binding.drawerLayout.close()
                    resetInputOverlay()
                    true
                }

                else -> true
            }
        }

        popup.show()
    }

    @SuppressLint("SourceLockedOrientationActivity")
    private fun startConfiguringControls() {
        // Lock the current orientation to prevent editing inconsistencies
        if (IntSetting.RENDERER_SCREEN_LAYOUT.getInt() == EmulationOrientation.Unspecified.int) {
            emulationActivity?.let {
                it.requestedOrientation =
                    if (resources.configuration.orientation == Configuration.ORIENTATION_PORTRAIT) {
                        ActivityInfo.SCREEN_ORIENTATION_USER_PORTRAIT
                    } else {
                        ActivityInfo.SCREEN_ORIENTATION_USER_LANDSCAPE
                    }
            }
        }
        binding.doneControlConfig.setVisible(true)
        binding.surfaceInputOverlay.setIsInEditMode(true)
    }

    private fun stopConfiguringControls() {
        binding.doneControlConfig.setVisible(false)
        binding.surfaceInputOverlay.setIsInEditMode(false)
        // Unlock the orientation if it was locked for editing
        if (IntSetting.RENDERER_SCREEN_LAYOUT.getInt() == EmulationOrientation.Unspecified.int) {
            emulationActivity?.let {
                it.requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED
            }
        }
        NativeConfig.saveGlobalConfig()
    }

    @SuppressLint("SetTextI18n")
    private fun adjustOverlay() {
        val adjustBinding = DialogOverlayAdjustBinding.inflate(layoutInflater)
        adjustBinding.apply {
            inputScaleSlider.apply {
                valueTo = 150F
                value = IntSetting.OVERLAY_SCALE.getInt().toFloat()
                addOnChangeListener { _, value, _ ->
                    inputScaleValue.text = "${value.toInt()}%"
                }
                addOnSliderTouchListener(object : Slider.OnSliderTouchListener {
                    override fun onStartTrackingTouch(slider: Slider) {}
                    override fun onStopTrackingTouch(slider: Slider) {
                        setControlScale(slider.value.toInt())
                    }
                })
            }
            inputOpacitySlider.apply {
                valueTo = 100F
                value = IntSetting.OVERLAY_OPACITY.getInt().toFloat()
                addOnChangeListener { _, value, _ ->
                    inputOpacityValue.text = "${value.toInt()}%"
                    binding.surfaceInputOverlay.setLiveOpacity(value.toInt())
                }
                addOnSliderTouchListener(object : Slider.OnSliderTouchListener {
                    override fun onStartTrackingTouch(slider: Slider) {}
                    override fun onStopTrackingTouch(slider: Slider) {
                        setControlOpacity(slider.value.toInt())
                    }
                })
            }
            inputScaleValue.text = "${inputScaleSlider.value.toInt()}%"
            inputOpacityValue.text = "${inputOpacitySlider.value.toInt()}%"
        }

        MaterialAlertDialogBuilder(requireContext())
            .setTitle(R.string.emulation_control_adjust)
            .setView(adjustBinding.root)
            .setPositiveButton(android.R.string.ok) { _: DialogInterface?, _: Int ->
                NativeConfig.saveGlobalConfig()
            }
            .setNeutralButton(R.string.slider_default) { _: DialogInterface?, _: Int ->
                setControlScale(50)
                setControlOpacity(100)
                binding.surfaceInputOverlay.resetIndividualControlScale()
            }
            .show()
    }

    private fun setControlScale(scale: Int) {
        IntSetting.OVERLAY_SCALE.setInt(scale)
        binding.surfaceInputOverlay.refreshControls()
    }

    private fun setControlOpacity(opacity: Int) {
        IntSetting.OVERLAY_OPACITY.setInt(opacity)
        binding.surfaceInputOverlay.refreshControls()
    }

    private fun setInsets() {
        ViewCompat.setOnApplyWindowInsetsListener(
            binding.inGameMenu
        ) { v: View, windowInsets: WindowInsetsCompat ->
            val cutInsets: Insets = windowInsets.getInsets(WindowInsetsCompat.Type.displayCutout())
            var left = 0
            var right = 0
            if (v.layoutDirection == View.LAYOUT_DIRECTION_LTR) {
                left = cutInsets.left
            } else {
                right = cutInsets.right
            }

            v.setPadding(left, cutInsets.top, right, 0)

            windowInsets
        }

        val initialQuickSettingsPaddingTop = binding.quickSettingsSheet.paddingTop
        ViewCompat.setOnApplyWindowInsetsListener(binding.quickSettingsSheet) { v, insets ->
            val navInsets = insets.getInsetsIgnoringVisibility(WindowInsetsCompat.Type.navigationBars())
            val systemBars = insets.getInsetsIgnoringVisibility(WindowInsetsCompat.Type.systemBars())
            if (v.layoutDirection == View.LAYOUT_DIRECTION_LTR) {
                v.setPadding(
                    systemBars.left,
                    initialQuickSettingsPaddingTop,
                    0,
                    navInsets.bottom
                )
            } else {
                v.setPadding(
                    0,
                    initialQuickSettingsPaddingTop,
                    systemBars.right,
                    navInsets.bottom
                )
            }
            insets
        }
    }

    private class EmulationState(
        private val gamePath: String,
        private val emulationCanStart: () -> Boolean
    ) {
        private var state: State
        private var surface: Surface? = null
        private var surfaceWidth: Int = 0
        private var surfaceHeight: Int = 0
        lateinit var emulationThread: Thread

        init {
            state = State.STOPPED
        }

        @get:Synchronized
        val isStopped: Boolean
            get() = state == State.STOPPED

        @get:Synchronized
        val isPaused: Boolean
            get() = state == State.PAUSED

        @get:Synchronized
        val isRunning: Boolean
            get() = state == State.RUNNING

        @Synchronized
        fun stop() {
            if (state != State.STOPPED) {
                Log.debug("[EmulationFragment] Stopping emulation.")
                NativeLibrary.stopEmulation()
                state = State.STOPPED
            } else {
                Log.warning("[EmulationFragment] Stop called while already stopped.")
                NativeLibrary.stopEmulation()
            }
        }

        @Synchronized
        fun pause() {
            if (state != State.PAUSED) {
                Log.debug("[EmulationFragment] Pausing emulation.")

                NativeLibrary.pauseEmulation()
                NativeLibrary.playTimeManagerStop()

                state = State.PAUSED
            } else {
                Log.warning("[EmulationFragment] Pause called while already paused.")
            }
        }

        @Synchronized
        fun run(isActivityRecreated: Boolean, programIndex: Int = 0) {
            if (isActivityRecreated) {
                if (NativeLibrary.isRunning()) {
                    state = State.PAUSED
                }
            } else {
                Log.debug("[EmulationFragment] activity resumed or fresh start")
            }

            // If the surface is set, run now. Otherwise, wait for it to get set.
            if (surface != null) {
                runWithValidSurface(programIndex)
            }
        }

        @Synchronized
        fun resume() {
            if (state != State.PAUSED) {
                Log.warning("[EmulationFragment] Resume called while emulation is not paused.")
                return
            }
            if (!emulationCanStart.invoke()) {
                Log.warning("[EmulationFragment] Resume blocked by emulationCanStart check.")
                return
            }
            val currentSurface = surface
            if (currentSurface == null || !currentSurface.isValid) {
                Log.debug("[EmulationFragment] Resume requested with invalid surface.")
                return
            }

            NativeLibrary.surfaceChanged(currentSurface, surfaceWidth, surfaceHeight)
            Log.debug("[EmulationFragment] Resuming emulation.")
            NativeLibrary.unpauseEmulation()
            NativeLibrary.playTimeManagerStart()
            state = State.RUNNING
        }

        @Synchronized
        fun changeProgram(programIndex: Int) {
            emulationThread.join()
            emulationThread = Thread({
                try {
                    kotlinx.coroutines.runBlocking { YuzuApplication.driverInitDeferred.await() }
                } catch (_: Throwable) {}
                Log.debug("[EmulationFragment] Starting emulation thread.")
                NativeLibrary.run(gamePath, programIndex, false)
            }, "NativeEmulation")
            emulationThread.start()
        }

        // Surface callbacks
        @Synchronized
        fun newSurface(surface: Surface?, width: Int = 0, height: Int = 0) {
            this.surface = surface
            if (width > 0 && height > 0) {
                this.surfaceWidth = width
                this.surfaceHeight = height
            }
            if (this.surface != null) {
                runWithValidSurface()
            }
        }

        @Synchronized
        fun updateSurface(width: Int = 0, height: Int = 0) {
            if (width > 0 && height > 0) {
                this.surfaceWidth = width
                this.surfaceHeight = height
            }
            if (surface != null && state == State.RUNNING) {
                NativeLibrary.surfaceChanged(surface, surfaceWidth, surfaceHeight)
            }
        }

        @Synchronized
        fun updateSurfaceReference(surface: Surface?, width: Int = 0, height: Int = 0) {
            this.surface = surface
            if (width > 0 && height > 0) {
                this.surfaceWidth = width
                this.surfaceHeight = height
            }
            if (this.surface != null && state == State.RUNNING) {
                NativeLibrary.surfaceChanged(this.surface, surfaceWidth, surfaceHeight)
            }
        }

        @Synchronized
        fun clearSurface() {
            if (surface == null) {
                Log.debug("[EmulationFragment] clearSurface called, but surface already null.")
            } else {
                if (state == State.RUNNING) {
                    pause()
                }
                NativeLibrary.surfaceDestroyed()
                surface = null
                Log.debug("[EmulationFragment] Surface destroyed.")
                when (state) {
                    State.PAUSED -> Log.debug(
                        "[EmulationFragment] Surface cleared while emulation paused."
                    )

                    else -> Log.debug(
                        "[EmulationFragment] Surface cleared while emulation stopped."
                    )
                }
            }
        }

        private fun runWithValidSurface(programIndex: Int = 0) {
            if (!emulationCanStart.invoke()) {
                return
            }
            val currentSurface = surface
            if (currentSurface == null || !currentSurface.isValid) {
                Log.debug("[EmulationFragment] runWithValidSurface called with invalid surface.")
                return
            }

            when (state) {
                State.STOPPED -> {
                    NativeLibrary.surfaceChanged(currentSurface, surfaceWidth, surfaceHeight)
                    emulationThread = Thread({
                        try {
                            kotlinx.coroutines.runBlocking { YuzuApplication.driverInitDeferred.await() }
                        } catch (_: Throwable) {}
                        Log.debug("[EmulationFragment] Starting emulation thread.")
                        NativeLibrary.run(gamePath, programIndex, true)
                    }, "NativeEmulation")
                    emulationThread.start()
                    state = State.RUNNING
                }

                State.PAUSED -> {
                    NativeLibrary.surfaceChanged(currentSurface, surfaceWidth, surfaceHeight)
                    Log.debug(
                        "[EmulationFragment] Surface restored while emulation paused; " +
                            "native surface updated, waiting for explicit resume."
                    )
                }

                else -> Log.debug("[EmulationFragment] Bug, run called while already running.")
            }
        }

        private enum class State {
            STOPPED, RUNNING, PAUSED
        }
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

    private enum class AmiiboLoadResult(val value: Int) {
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
        private var sWarnedExperimentalLoad = false
        private val AMIIBO_MIME_TYPES =
            arrayOf("application/octet-stream", "application/x-binary", "*/*")
        private val perfStatsUpdateHandler = Handler(Looper.myLooper()!!)
        private val socUpdateHandler = Handler(Looper.myLooper()!!)
        private val loadStatsUpdateHandler = Handler(Looper.myLooper()!!)
    }

    private fun handleOverlayCustomAction(controlId: String) {
        when (controlId) {
            OverlayControl.BUTTON_QUICK_SAVE.id -> {
                quickSaveSlot(1)
            }
            OverlayControl.BUTTON_QUICK_LOAD.id -> {
                quickLoadSlot(1)
            }
            OverlayControl.BUTTON_FAST_FORWARD.id -> {
                toggleFastForward()
            }
            OverlayControl.BUTTON_REWIND.id -> {
                quickLoadSlot(1)
            }
            OverlayControl.BUTTON_FRAME_STEP.id -> {
                if (this::emulationState.isInitialized) {
                    if (emulationState.isPaused) {
                        resumeEmulationFromUi()
                        perfStatsUpdateHandler.postDelayed({
                            if (isAdded && this::emulationState.isInitialized && !emulationState.isPaused) {
                                pauseEmulationAndCaptureFrame()
                            }
                        }, 16L)
                    } else {
                        pauseEmulationAndCaptureFrame()
                    }
                }
            }
            OverlayControl.BUTTON_AI_TRANSLATOR.id -> {
                binding.buttonFloatingTranslate.let { it.visibility = View.VISIBLE; it.performClick() }
            }
            OverlayControl.BUTTON_AUTO_FIX.id -> {
                val currentGame = game ?: args.game
                if (currentGame != null) {
                    AutoCorrectionDialogFragment.newInstance(currentGame)
                        .show(childFragmentManager, AutoCorrectionDialogFragment.TAG)
                }
            }
            OverlayControl.BUTTON_TURBO_HOLD.id -> {
                toggleFastForward()
            }
            OverlayControl.BUTTON_PAUSE_COOLING.id -> {
                if (emulationState.isPaused) {
                    resumeEmulationFromUi()
                } else {
                    pauseEmulationAndCaptureFrame()
                }
            }
            OverlayControl.BUTTON_HIDE_HUD.id -> {
                val current = BooleanSetting.SHOW_PERFORMANCE_OVERLAY.getBoolean()
                BooleanSetting.SHOW_PERFORMANCE_OVERLAY.setBoolean(!current)
                NativeConfig.saveGlobalConfig()
            }
            OverlayControl.BUTTON_GYRO_TOGGLE.id -> {
                val motion = !BooleanSetting.USE_DEVICE_SENSORS.getBoolean()
                BooleanSetting.USE_DEVICE_SENSORS.setBoolean(motion)
                NativeConfig.saveGlobalConfig()
                showEdenSnackbar(getString(if (motion) R.string.storm_gyro_on else R.string.storm_gyro_off), true)
            }
            OverlayControl.BUTTON_MOUSE_MODE.id -> {
                val touchEnabled = !BooleanSetting.TOUCHSCREEN.getBoolean()
                BooleanSetting.TOUCHSCREEN.setBoolean(touchEnabled)
                NativeConfig.saveGlobalConfig()
                showEdenSnackbar(getString(if (touchEnabled) R.string.storm_touchscreen_on else R.string.storm_touchscreen_off), true)
            }
            OverlayControl.BUTTON_MACRO_M1.id -> {
                toggleQuickSpeedLimit()
            }
            OverlayControl.BUTTON_GAME_CHAT.id -> {
                (activity as? EmulationActivity)?.displayMultiplayerDialog()
            }
        }
    }

    private fun showQuickResolutionDialog() {
        val resChoices = if (BooleanSetting.USE_DOCKED_MODE.getBoolean()) {
            R.array.rendererResolutionNamesDocked
        } else {
            R.array.rendererResolutionNamesHandheld
        }
        val names = resources.getStringArray(resChoices)
        val values = resources.getIntArray(R.array.rendererResolutionValues)
        val currentVal = IntSetting.RENDERER_RESOLUTION.getInt(needsGlobal = false)
        val currentIndex = values.indexOf(currentVal).coerceAtLeast(0)

        com.google.android.material.dialog.MaterialAlertDialogBuilder(requireContext())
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
                } catch (_: Throwable) {}
                dialog.dismiss()
            }
            .setNegativeButton(android.R.string.cancel, null)
            .show()
    }

    private fun showQuickScalingFilterDialog() {
        val names = resources.getStringArray(R.array.rendererScalingFilterNames)
        val values = resources.getIntArray(R.array.rendererScalingFilterValues)
        val currentVal = IntSetting.RENDERER_SCALING_FILTER.getInt(needsGlobal = false)
        val currentIndex = values.indexOf(currentVal).coerceAtLeast(0)

        com.google.android.material.dialog.MaterialAlertDialogBuilder(requireContext())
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
                } catch (_: Throwable) {}
                dialog.dismiss()
            }
            .setNegativeButton(android.R.string.cancel, null)
            .show()
    }

    private fun toggleQuickSpeedLimit() {
        val isTurbo = NativeLibrary.isTurboMode()
        NativeLibrary.setTurboSpeedLimit(!isTurbo)
        val msg = getString(if (!isTurbo) R.string.speed_limit_turbo_on else R.string.speed_limit_normal)
        showEdenSnackbar(msg, true)
    }

    private fun startOverlayAutoHideTimer(seconds: Int) {
        handler.removeCallbacksAndMessages(null)
        val showInputOverlay = BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean()

        handler.postDelayed({
            if (showInputOverlay && isAdded && _binding != null) {
                if (overlayTouchActive) {
                    startOverlayAutoHideTimer(seconds)
                } else {
                    autoHideOverlay()
                }
            }
        }, seconds * 1000L)
    }

    fun handleScreenTap(isLongTap: Boolean) {
        if (!isAdded || _binding == null) return
        if (binding.surfaceInputOverlay.isGamelessMode()) return
        val showInputOverlay = BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean()
        if (!showInputOverlay) return

        if (wasInputOverlayAutoHidden || overlayHiddenByPhysicalController) {
            wasInputOverlayAutoHidden = false
            overlayHiddenByPhysicalController = false
            binding.surfaceInputOverlay.visibility = View.VISIBLE
        }

        if (!BooleanSetting.ENABLE_INPUT_OVERLAY_AUTO_HIDE.getBoolean()) return
        val autoHideSeconds = IntSetting.INPUT_OVERLAY_AUTO_HIDE.getInt()
        if (autoHideSeconds > 0) {
            startOverlayAutoHideTimer(autoHideSeconds)
        }
    }

    private fun initializeOverlayAutoHide() {
        if (!isAdded || _binding == null) return
        if (binding.surfaceInputOverlay.isGamelessMode()) return

        val autoHideSeconds = IntSetting.INPUT_OVERLAY_AUTO_HIDE.getInt()
        val autoHideEnabled = BooleanSetting.ENABLE_INPUT_OVERLAY_AUTO_HIDE.getBoolean()
        val showInputOverlay = BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean()
        if (autoHideEnabled && showInputOverlay) {
            binding.surfaceInputOverlay.visibility = View.VISIBLE
            startOverlayAutoHideTimer(autoHideSeconds)
        }

        binding.surfaceInputOverlay.touchEventListener = { event ->
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                    overlayTouchActive = true
                    handler.removeCallbacksAndMessages(null)
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                    overlayTouchActive = event.pointerCount > 1
                    if (!overlayTouchActive) handleScreenTap(isLongTap = false)
                }
                MotionEvent.ACTION_CANCEL -> {
                    overlayTouchActive = false
                    handleScreenTap(isLongTap = false)
                }
                MotionEvent.ACTION_MOVE -> {
                    overlayTouchActive = true
                }
            }
        }
    }

    private fun autoHideOverlay() {
        if (!isAdded || _binding == null) return
        binding.surfaceInputOverlay.visibility = View.INVISIBLE
        wasInputOverlayAutoHidden = true
    }

    fun toggleOverlay(enable: Boolean) {
        if (!isAdded || _binding == null) return
        if (enable == !BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean()) {
            // Reset controller input flag so controller can hide overlay again
            if (!enable) {
                controllerInputReceived = false
            }
            if (enable) {
                wasInputOverlayAutoHidden = false
                overlayHiddenByPhysicalController = false
            }
            BooleanSetting.SHOW_INPUT_OVERLAY.setBoolean(enable)
            updateQuickOverlayMenuEntry(enable)
            binding.surfaceInputOverlay.visibility = if (enable) View.VISIBLE else View.INVISIBLE
            binding.surfaceInputOverlay.refreshControls()
        }
    }

    fun onControllerInputDetected() {
        if (!BooleanSetting.HIDE_OVERLAY_ON_CONTROLLER_INPUT.getBoolean()) return
        if (!BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean()) return
        if (controllerInputReceived) return
        controllerInputReceived = true
        autoHideOverlay()
    }

    fun onControllerConnected() {
        onPhysicalControllerStateChanged(InputHandler.androidControllers.isNotEmpty())
    }

    fun onControllerDisconnected() {
        onPhysicalControllerStateChanged(InputHandler.androidControllers.isNotEmpty())
    }

    fun onPhysicalControllerStateChanged(hasConnectedControllers: Boolean) {
        hasPhysicalControllerConnected = hasConnectedControllers
        controllerInputReceived = false
        if (!isAdded || _binding == null) return
        if (binding.surfaceInputOverlay.isGamelessMode()) return

        if (hasConnectedControllers) {
            if (BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean() &&
                BooleanSetting.HIDE_OVERLAY_ON_CONTROLLER_INPUT.getBoolean()) {
                overlayHiddenByPhysicalController = true
                binding.surfaceInputOverlay.visibility = View.INVISIBLE
            }
            return
        }

        if (overlayHiddenByPhysicalController) {
            overlayHiddenByPhysicalController = false
            if (BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean()) {
                binding.surfaceInputOverlay.visibility = View.VISIBLE
            }
        }
    }
}
