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
    internal lateinit var emulationState: EmulationState
    internal val isEmulationStateInitialized: Boolean
        get() = this::emulationState.isInitialized
    internal var emulationActivity: EmulationActivity? = null

    val handler = Handler(Looper.getMainLooper())

    internal var _binding: FragmentEmulationBinding? = null
    internal val bindingOrNull: FragmentEmulationBinding?
        get() = _binding
    internal val binding get() = _binding!!

    internal val args by navArgs<EmulationFragmentArgs>()

    var game: Game? = null

    internal val emulationViewModel: EmulationViewModel by activityViewModels()
    internal val driverViewModel: DriverViewModel by activityViewModels()

    internal lateinit var gpuModel: String
    internal lateinit var fwVersion: String
    internal lateinit var buildId: String
    internal lateinit var driverInUse: String

    internal var intentGame: Game? = null
    internal var isCustomSettingsIntent = false
    internal var isStoppingForRomSwap = false
    internal var deferGameSetupUntilStopCompletes = false
    private var pausedFrameBitmap: Bitmap? = null
    internal var configPrepJob: Job? = null
    internal var contentRestoreJob: Job? = null
    private var surfaceChangeJob: Job? = null

    var shouldUseCustom = false

    // B-08: Dedicated controllers for stats overlays, touch overlay/layout, and in-game menus
    internal val statsOverlayController by lazy { EmulationStatsOverlayController(this) }
    private val overlayController by lazy { EmulationOverlayController(this) }
    private val menuController by lazy { EmulationMenuController(this) }

    private val hasPhysicalControllerConnected get() = overlayController.hasPhysicalControllerConnected
    private val isInFoldableLayout get() = overlayController.isInFoldableLayout
    internal var gameTranslatorManager: org.yuzu.yuzu_emu.translator.GameTranslatorManager?
        get() = menuController.gameTranslatorManager
        set(value) { menuController.gameTranslatorManager = value }
    private var isAmiiboPickerOpen: Boolean
        get() = menuController.isAmiiboPickerOpen
        set(value) { menuController.isAmiiboPickerOpen = value }
    private var amiiboLoadJob: Job?
        get() = menuController.amiiboLoadJob
        set(value) { menuController.amiiboLoadJob = value }
    internal var isQuickSettingsMenuOpen: Boolean
        get() = menuController.isQuickSettingsMenuOpen
        set(value) { menuController.isQuickSettingsMenuOpen = value }

    internal val loadAmiiboLauncher =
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
                        EmulationMenuController.AmiiboLoadResult.WrongDeviceState.value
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
    internal fun finishGameSetup() {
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
                getString(R.string.setup_error_fmt, e.message?.take(30) ?: getString(R.string.unknown)),
                Toast.LENGTH_SHORT
            ).show()
            requireActivity().finish()
            return
        }
    }

    private fun continueGameSetupAfterFix() {
        val gameToUse = game ?: return
        val launchMode = GameFixDatabase.selectedLaunchMode
        GameFixDatabase.selectedLaunchMode = null
        if (launchMode == GameFixDatabase.LaunchMode.CANCEL) {
            Log.info("[EmulationFragment] Launch cancelled by user for ${gameToUse.title}")
            requireActivity().finish()
            return
        }
        val appCtx = requireContext().applicationContext
        shouldUseCustom = when (launchMode) {
            GameFixDatabase.LaunchMode.AUTO_FIX,
            GameFixDatabase.LaunchMode.AUTO_FIX_WITH_CUSTOM,
            GameFixDatabase.LaunchMode.CUSTOM -> true
            GameFixDatabase.LaunchMode.GLOBAL -> false
            null -> GameFixDatabase.isUserCustomConfig(gameToUse) ||
                GameFixDatabase.hasFix(gameToUse) ||
                (gameToUse == args.game && args.custom) ||
                GameFixDatabase.isSessionFixActive(gameToUse)
            GameFixDatabase.LaunchMode.CANCEL -> false
        }

        // N-01: Restore external content / keys on Dispatchers.IO in parallel with config & GPU driver prep.
        contentRestoreJob?.cancel()
        contentRestoreJob = lifecycleScope.launch(Dispatchers.IO) {
            runCatching { GameHelper.restoreContentForGame(gameToUse) }
                .onFailure { Log.warning("[EmulationFragment] Failed to restore content for game: ${it.message}") }
        }

        // N-02: Move reloadGlobalConfig(), .ini regex sanitization, and hardware calibration onto Dispatchers.IO.
        configPrepJob?.cancel()
        configPrepJob = lifecycleScope.launch {
            withContext(Dispatchers.IO) {
                try {
                    when (launchMode) {
                        GameFixDatabase.LaunchMode.AUTO_FIX -> {
                            NativeLibrary.setGameFixesEnabled(true)
                            if (GameFixDatabase.isUserCustomConfig(gameToUse)) {
                                GameFixDatabase.applyFixWithCustomOverrides(gameToUse)
                            } else {
                                GameFixDatabase.applyCleanFix(gameToUse)
                            }
                            SettingsFile.loadCustomConfig(gameToUse)
                        }
                        GameFixDatabase.LaunchMode.AUTO_FIX_WITH_CUSTOM -> {
                            NativeLibrary.setGameFixesEnabled(true)
                            GameFixDatabase.applyFixWithCustomOverrides(gameToUse)
                            SettingsFile.loadCustomConfig(gameToUse)
                        }
                        GameFixDatabase.LaunchMode.CUSTOM -> {
                            NativeLibrary.setGameFixesEnabled(false)
                            GameFixDatabase.prepareCustomLaunch(gameToUse)
                            SettingsFile.loadCustomConfig(gameToUse)
                        }
                        GameFixDatabase.LaunchMode.GLOBAL -> {
                            NativeLibrary.setGameFixesEnabled(false)
                            GameFixDatabase.prepareGlobalLaunch(gameToUse)
                            NativeConfig.unloadPerGameConfig()
                            NativeConfig.reloadGlobalConfig()
                        }
                        null -> {
                            if (GameFixDatabase.isUserCustomConfig(gameToUse) && GameFixDatabase.hasFix(gameToUse)) {
                                NativeLibrary.setGameFixesEnabled(true)
                                GameFixDatabase.applyFixWithCustomOverrides(gameToUse)
                                SettingsFile.loadCustomConfig(gameToUse)
                            } else if (GameFixDatabase.isUserCustomConfig(gameToUse)) {
                                NativeLibrary.setGameFixesEnabled(false)
                                GameFixDatabase.prepareCustomLaunch(gameToUse)
                                SettingsFile.loadCustomConfig(gameToUse)
                            } else if (shouldUseCustom) {
                                NativeLibrary.setGameFixesEnabled(true)
                                GameFixDatabase.applyFix(gameToUse)
                                SettingsFile.loadCustomConfig(gameToUse)
                            } else {
                                NativeLibrary.setGameFixesEnabled(false)
                                GameFixDatabase.cleanupSession(gameToUse)
                                NativeConfig.unloadPerGameConfig()
                                NativeConfig.reloadGlobalConfig()
                            }
                        }
                        GameFixDatabase.LaunchMode.CANCEL -> Unit
                    }
                    org.yuzu.yuzu_emu.utils.StormHardwareCalibrator.sanitizeSettingsForHardware(appCtx)
                } catch (e: Exception) {
                    Log.error("[EmulationFragment] Error loading configuration: ${e.message}")
                    runCatching { NativeConfig.reloadGlobalConfig() }
                }
                try {
                    val programIdHex = gameToUse.programIdHex
                    GpuDriverHelper.activeGameProgramId = programIdHex
                    GpuDriverHelper.activeGameTitle = gameToUse.title
                    if (GpuDriverHelper.isAdrenoGpu()) {
                        NativeFreedrenoConfig.loadPerGameConfigWithGlobalFallback(programIdHex)
                    }
                    GpuDriverHelper.applyPerGameDriverConfig(programIdHex, gameToUse.title)
                } catch (e: Exception) {
                    Log.warning("[EmulationFragment] Failed to configure Freedreno/Turnip driver: ${e.message}")
                }
            }
            if (isAdded) {
                driverViewModel.onLaunchGame(gameToUse)
                if (_binding != null) {
                    updateQuickOverlayMenuEntry(BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean())
                }
            }
        }

        emulationState = EmulationState(gameToUse.path, gameToUse.programIdHex, gameToUse.title) {
            driverViewModel.isInteractionAllowed.value &&
                YuzuApplication.driverInitDeferred.isCompleted &&
                !isStoppingForRomSwap &&
                configPrepJob?.isCompleted != false &&
                contentRestoreJob?.isCompleted != false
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


    internal fun completeViewSetup() {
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

        setupInGameMenuAndDrawer()
        bindEmulationViewModelObservers()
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

    internal fun updateGameTitle() {
        game?.let {
            binding.inGameMenu.getHeaderView(0).apply {
                val titleView = findViewById<TextView>(R.id.text_game_title)
                titleView.text = it.title
            }
        }
    }

    internal fun pauseEmulationAndCaptureFrame() {
        emulationState.pause()
        updatePauseMenuEntry(true)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            try {
                val gameManager = context?.getSystemService(GameManager::class.java)
                gameManager?.setGameState(GameState(false, GameState.MODE_NONE))
            } catch (e: Exception) { Log.warning("[EmulationFragment] GameManager pause failed: ${e.message}") }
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

    private fun updatePausedFrameVisibility() {
        val b = _binding ?: return
        val showPausedUi = this::emulationState.isInitialized && emulationState.isPaused
        b.pausedCoolingContainer.setVisible(showPausedUi)
        if (showPausedUi) {
            try {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
                    activity?.window?.setSustainedPerformanceMode(false)
                }
            } catch (e: Exception) { Log.warning("[EmulationFragment] SustainedPerf pause failed: ${e.message}") }
            startCoolingTimer()
        } else {
            stopCoolingTimer()
        }

        val bitmap = if (showPausedUi) pausedFrameBitmap else null
        if (bitmap != null) {
            val isStretch = try {
                IntSetting.RENDERER_ASPECT_RATIO.getInt() == 4
            } catch (e: Exception) { Log.warning("[EmulationFragment] AspectRatio read failed: ${e.message}"); false }
            b.pausedFrameImage.scaleType = if (isStretch) {
                ImageView.ScaleType.FIT_XY
            } else {
                ImageView.ScaleType.FIT_CENTER
            }
        }
        b.pausedFrameImage.setImageBitmap(bitmap)
        b.pausedFrameImage.setVisible(bitmap != null)
    }

    internal fun resumeEmulationFromUi() {
        stopCoolingTimer()
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
                val keepSustained = BooleanSetting.ECO_THERMAL_MODE.getBoolean() ||
                    EmulationActivity.currentThermalLevel >= 1
                activity?.window?.setSustainedPerformanceMode(keepSustained)
            }
        } catch (e: Exception) { Log.warning("[EmulationFragment] SustainedPerf resume failed: ${e.message}") }
        clearPausedFrame()
        emulationState.resume()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            try {
                val gameManager = context?.getSystemService(GameManager::class.java)
                gameManager?.setGameState(GameState(false, GameState.MODE_GAMEPLAY_UNINTERRUPTIBLE))
            } catch (e: Exception) { Log.warning("[EmulationFragment] GameManager resume failed: ${e.message}") }
        }
        updatePauseMenuEntry(emulationState.isPaused)
        updatePausedFrameVisibility()
    }

    internal fun clearPausedFrame() {
        val b = _binding
        b?.pausedFrameImage?.setVisible(false)
        b?.pausedFrameImage?.setImageDrawable(null)
        pausedFrameBitmap?.recycle()
        pausedFrameBitmap = null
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

    private var isFastForwardActive = false
    private var savedUseSpeedLimitBeforeFf: Boolean? = null
    private var savedSpeedLimitPctBeforeFf: Short? = null

    fun toggleFastForward() {
        val nextFastForward = !isFastForwardActive
        val needsGlobal = !NativeConfig.isPerGameConfigLoaded()
        if (nextFastForward) {
            if (savedUseSpeedLimitBeforeFf == null) {
                savedUseSpeedLimitBeforeFf = BooleanSetting.RENDERER_USE_SPEED_LIMIT.getBoolean(needsGlobal)
                savedSpeedLimitPctBeforeFf = ShortSetting.RENDERER_SPEED_LIMIT.getShort(needsGlobal)
            }
            isFastForwardActive = true
            BooleanSetting.RENDERER_USE_SPEED_LIMIT.setBoolean(true)
            ShortSetting.RENDERER_SPEED_LIMIT.setShort(200)
            if (!NativeLibrary.isTurboMode()) {
                NativeLibrary.setStandardSpeedLimit(true)
            }
            runCatching { NativeLibrary.applySettings() }
            showEdenSnackbar(getString(R.string.fast_forward_on), true)
        } else {
            isFastForwardActive = false
            val restoreUseLimit = savedUseSpeedLimitBeforeFf ?: true
            val restoreLimitPct = savedSpeedLimitPctBeforeFf ?: 100.toShort()
            savedUseSpeedLimitBeforeFf = null
            savedSpeedLimitPctBeforeFf = null
            ShortSetting.RENDERER_SPEED_LIMIT.setShort(restoreLimitPct)
            BooleanSetting.RENDERER_USE_SPEED_LIMIT.setBoolean(restoreUseLimit)
            if (!NativeLibrary.isTurboMode()) {
                NativeLibrary.setStandardSpeedLimit(restoreUseLimit)
            }
            runCatching { NativeLibrary.applySettings() }
            showEdenSnackbar(getString(R.string.fast_forward_off), true)
        }
    }

    private fun captureAppletBitmap(): Bitmap? {
        val frameData = NativeLibrary.getAppletCaptureBuffer()
        val width = NativeLibrary.getAppletCaptureWidth()
        val height = NativeLibrary.getAppletCaptureHeight()
        val requiredBytes = width.toLong() * height.toLong() * 4L
        if (width <= 0 || height <= 0 || requiredBytes > Int.MAX_VALUE || frameData.size.toLong() < requiredBytes) return null
        return Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888).apply {
            copyPixelsFromBuffer(ByteBuffer.wrap(frameData, 0, requiredBytes.toInt()))
        }
    }

    fun captureScreenshotToGallery() {
        lifecycleScope.launch(Dispatchers.IO) {
            try {
                val bitmap = captureAppletBitmap() ?: run {
                    withContext(Dispatchers.Main) { if (isAdded) showEdenSnackbar(getString(R.string.emulation_screenshot_err_fmt, "Invalid buffer"), false) }
                    return@launch
                }
                val fileName = "Screenshot_${System.currentTimeMillis()}.png"
                try {
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                        val resolver = requireContext().applicationContext.contentResolver
                        val values = android.content.ContentValues().apply {
                            put(android.provider.MediaStore.Images.Media.DISPLAY_NAME, fileName)
                            put(android.provider.MediaStore.Images.Media.MIME_TYPE, "image/png")
                            put(android.provider.MediaStore.Images.Media.RELATIVE_PATH, "${android.os.Environment.DIRECTORY_PICTURES}/STORM SWITCH")
                            put(android.provider.MediaStore.Images.Media.IS_PENDING, 1)
                        }
                        val uri = resolver.insert(android.provider.MediaStore.Images.Media.EXTERNAL_CONTENT_URI, values) ?: throw java.io.IOException("MediaStore insert failed")
                        try {
                            resolver.openOutputStream(uri)?.use { out ->
                                if (!bitmap.compress(Bitmap.CompressFormat.PNG, 100, out)) throw java.io.IOException("PNG compress failed")
                            } ?: throw java.io.IOException("MediaStore stream null")
                            values.clear(); values.put(android.provider.MediaStore.Images.Media.IS_PENDING, 0)
                            resolver.update(uri, values, null, null)
                        } catch (e: Exception) { runCatching { resolver.delete(uri, null, null) }; throw e }
                    } else {
                        @Suppress("DEPRECATION")
                        val switchDir = File(android.os.Environment.getExternalStoragePublicDirectory(android.os.Environment.DIRECTORY_PICTURES), "STORM SWITCH").apply { mkdirs() }
                        java.io.FileOutputStream(File(switchDir, fileName)).use { out ->
                            if (!bitmap.compress(Bitmap.CompressFormat.PNG, 100, out)) throw java.io.IOException("PNG compress failed")
                        }
                    }
                } finally { bitmap.recycle() }
                withContext(Dispatchers.Main) { if (isAdded) showEdenSnackbar(getString(R.string.emulation_screenshot_saved_fmt, fileName), true) }
            } catch (e: Exception) {
                withContext(Dispatchers.Main) { if (isAdded) showEdenSnackbar(getString(R.string.emulation_screenshot_err_fmt, e.localizedMessage ?: ""), false) }
            }
        }
    }

    fun captureSaveStateScreenshot(targetPath: String): Boolean {
        if (targetPath.isEmpty()) return false
        return try {
            val bitmap = captureAppletBitmap() ?: return false
            try {
                val targetFile = File(targetPath).apply { parentFile?.mkdirs() }
                java.io.FileOutputStream(targetFile).use { bitmap.compress(Bitmap.CompressFormat.PNG, 90, it) }
            } finally { bitmap.recycle() }
            true
        } catch (e: Exception) {
            Log.error("[EmulationFragment] Failed to capture save state screenshot: ${e.message}")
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
                    captureSaveStateScreenshot(previewPath)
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
                        } catch (e: Exception) { Log.warning("[EmulationFragment] Save slot $s probe failed: ${e.message}") }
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
        } catch (e: Exception) {
            Log.warning("[EmulationFragment] ProgramId parse fallback: ${e.message}")
            if (game.programId.isNotEmpty()) game.programId.uppercase() else "DEFAULT"
        }
    }

    override fun onPause() {
        gameTranslatorManager?.pauseTranslation()
        if (emulationActivity?.isInPictureInPictureMode != true) {
            statsOverlayController.pausePolling()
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
            statsOverlayController.pausePolling()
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
        if (activeFragmentRef.get() === this) {
            activeFragmentRef.clear()
        }
        statsOverlayController.destroy()
        overlayController.destroy()
        menuController.destroy()
        handler.removeCallbacksAndMessages(null)
        clearPausedFrame()
        _binding = null
        if (!hasNewerEmulationFragment()) {
            emulationState.awaitStopBriefly(1500L)
            GameFixDatabase.cleanupSession(game)
            try {
                NativeConfig.unloadPerGameConfig()
                NativeConfig.reloadGlobalConfig()
            } catch (e: Exception) { Log.warning("[EmulationFragment] Config reload onDestroyView failed: ${e.message}") }
        }
    }

    override fun onDetach() {
        if (!hasNewerEmulationFragment()) {
            GameFixDatabase.cleanupSession(game)
            try {
                NativeConfig.unloadPerGameConfig()
                NativeConfig.reloadGlobalConfig()
            } catch (e: Exception) { Log.warning("[EmulationFragment] Config reload onDetach failed: ${e.message}") }
            NativeLibrary.clearEmulationActivity()
        }
        emulationActivity = null
        super.onDetach()
    }

    override fun onResume() {
        super.onResume()
        activeFragmentRef = java.lang.ref.WeakReference(this)
        gameTranslatorManager?.resumeTranslation()
        NativeLibrary.refreshThreadPolicies()
        val currentGame = game ?: args.game
        if (currentGame != null) {
            val needCustomReload = configPrepJob?.isActive != true &&
                (GameFixDatabase.isUserCustomConfig(currentGame) || shouldUseCustom) &&
                !NativeConfig.isPerGameConfigLoaded()
            if (needCustomReload) {
                viewLifecycleOwner.lifecycleScope.launch {
                    withContext(Dispatchers.IO) { SettingsFile.loadCustomConfig(currentGame) }
                    if (isAdded) NativeLibrary.applySettings()
                }
            } else if (configPrepJob?.isActive != true) {
                NativeLibrary.applySettings()
            }
        }
        val b = _binding ?: return
        updateStatsPosition(IntSetting.PERF_OVERLAY_POSITION.getInt())
        updateSocPosition(IntSetting.SOC_OVERLAY_POSITION.getInt())

        statsOverlayController.resumePolling()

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

    private fun resolveTargetSurfaceFrameRate(): Float {
        if (BooleanSetting.RENDERER_FRAME_GEN.getBoolean()) {
            return IntSetting.RENDERER_FRAME_GEN_TARGET_RATE.getInt().toFloat().let { if (it > 0f) it else 120.0f }
        }
        val maxDisplayHz = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            runCatching {
                requireContext().display?.supportedModes?.maxOfOrNull { it.refreshRate } ?: 60.0f
            }.getOrDefault(60.0f)
        } else {
            60.0f
        }
        val nx2Refresh = runCatching { IntSetting.NX2_REFRESH_RATE.getInt() }.getOrDefault(0)
        val requested = when (nx2Refresh) {
            1 -> 60.0f
            2 -> 120.0f
            else -> when (runCatching { IntSetting.FRAME_PACING_MODE.getInt() }.getOrDefault(0)) {
                1 -> 30.0f
                2 -> 60.0f
                3 -> 90.0f
                4 -> 120.0f
                else -> if (game?.isSwitch2 == true) {
                    when {
                        maxDisplayHz >= 115.0f -> 120.0f
                        maxDisplayHz >= 85.0f -> 90.0f
                        else -> 60.0f
                    }
                } else {
                    60.0f
                }
            }
        }
        return if (requested > 60.0f && maxDisplayHz >= 59.0f) {
            requested.coerceAtMost(maxDisplayHz)
        } else {
            requested
        }
    }

    private fun applySurfaceFrameRate(holder: SurfaceHolder, logLock: Boolean) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R || !holder.surface.isValid) {
            return
        }
        try {
            val targetRate = resolveTargetSurfaceFrameRate()
            val vrrEnabled = runCatching { BooleanSetting.ENABLE_VRR.getBoolean() }.getOrDefault(false)
            val compatibility = if (vrrEnabled) {
                Surface.FRAME_RATE_COMPATIBILITY_DEFAULT
            } else {
                Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE
            }
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                holder.surface.setFrameRate(targetRate, compatibility, Surface.CHANGE_FRAME_RATE_ONLY_IF_SEAMLESS)
            } else {
                holder.surface.setFrameRate(targetRate, compatibility)
            }
            if (logLock) {
                Log.info("[EmulationFragment] Surface frame rate set to $targetRate FPS (vrr=$vrrEnabled)")
            }
        } catch (e: Exception) {
            Log.warning("[EmulationFragment] Failed to configure surface frame rate: ${e.message}")
        }
    }

    override fun surfaceCreated(holder: SurfaceHolder) {
        applySurfaceFrameRate(holder, logLock = true)
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
        Log.debug("[EmulationFragment] Surface changed. Resolution: " + width + "x" + height)
        applySurfaceFrameRate(holder, logLock = false)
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
        surfaceChangeJob?.cancel()
        surfaceChangeJob = lifecycleScope.launch {
            configPrepJob?.join()
            driverViewModel.isInteractionAllowed.first { it }
            contentRestoreJob?.join()
            if (holder.surface.isValid && this@EmulationFragment::emulationState.isInitialized) {
                if (emulationState.isRunning) {
                    emulationState.updateSurfaceReference(holder.surface, width, height)
                } else {
                    emulationState.newSurface(holder.surface, width, height)
                }
            }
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
        statsOverlayController.resetSessionTimer()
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
        } catch (e: Exception) {
            Log.warning("[EmulationFragment] hasNewerEmulationFragment check failed: ${e.message}")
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
        if (isFastForwardActive) {
            toggleFastForward()
        }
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
        lifecycleScope.launch(Dispatchers.IO) { NativeConfig.reloadGlobalConfig() }
    }

    // --- Delegating facades to dedicated B-08 controllers (preserving all external/internal APIs) ---

    private fun sanitizeDriverForHud(raw: String): String =
        statsOverlayController.sanitizeDriverForHud(raw)

    private fun startCoolingTimer() = statsOverlayController.startCoolingTimer()
    private fun stopCoolingTimer() = statsOverlayController.stopCoolingTimer()
    internal fun updateShowStatsOverlay() = statsOverlayController.updateShowStatsOverlay()
    internal fun updateStatsPosition(position: Int) = statsOverlayController.updateStatsPosition(position)
    internal fun updateSocPosition(position: Int) = statsOverlayController.updateSocPosition(position)
    internal fun updateSocOverlay() = statsOverlayController.updateSocOverlay()
    internal fun updateDeviceLoadOverlay() = statsOverlayController.updateDeviceLoadOverlay()

    private fun setupOverlayGamelessEditMode() = overlayController.setupOverlayGamelessEditMode()
    internal fun updateOrientation() = overlayController.updateOrientation()
    fun updateScreenLayout() = overlayController.updateScreenLayout()
    fun onAspectRatioChanged() = overlayController.onAspectRatioChanged()
    internal fun updateFoldableLayout(emulationActivity: EmulationActivity, newLayoutInfo: WindowLayoutInfo) =
        overlayController.updateFoldableLayout(emulationActivity, newLayoutInfo)
    internal fun showOverlayOptions() = overlayController.showOverlayOptions()
    private fun stopConfiguringControls() = overlayController.stopConfiguringControls()
    internal fun setInsets() = overlayController.setInsets()
    private fun handleOverlayCustomAction(controlId: String) =
        overlayController.handleOverlayCustomAction(controlId)
    fun handleScreenTap(isLongTap: Boolean) = overlayController.handleScreenTap(isLongTap)
    internal fun initializeOverlayAutoHide() = overlayController.initializeOverlayAutoHide()
    fun toggleOverlay(enable: Boolean) = overlayController.toggleOverlay(enable)
    fun onControllerInputDetected() = overlayController.onControllerInputDetected()
    fun onControllerConnected() = overlayController.onControllerConnected()
    fun onControllerDisconnected() = overlayController.onControllerDisconnected()
    fun onPhysicalControllerStateChanged(hasConnectedControllers: Boolean) =
        overlayController.onPhysicalControllerStateChanged(hasConnectedControllers)

    internal fun showRuntimeCheatDialog() = menuController.showRuntimeCheatDialog()
    internal fun addQuickSettings() {
        menuController.addQuickSettings()
    }
    fun openPostProcessingDialog() = menuController.openPostProcessingDialog()
    fun triggerFlushMemory() = menuController.triggerFlushMemory()
    fun isFlushMemoryButtonVisible(): Boolean = menuController.isFlushMemoryButtonVisible()
    fun isQuickSettingsOpen(): Boolean = menuController.isQuickSettingsOpen()
    fun openQuickSettingsMenu() = menuController.openQuickSettingsMenu()
    fun closeDrawers() = menuController.closeDrawers()
    internal fun updateQuickOverlayMenuEntry(isVisible: Boolean) =
        menuController.updateQuickOverlayMenuEntry(isVisible)
    internal fun updatePauseMenuEntry(isPaused: Boolean) = menuController.updatePauseMenuEntry(isPaused)
    internal fun setupFloatingTranslateButton() = menuController.setupFloatingTranslateButton()
    internal fun showEdenSnackbar(text: String, isSuccess: Boolean = true) =
        menuController.showEdenSnackbar(text, isSuccess)
    internal fun handleLoadAmiiboSelection(): Boolean = menuController.handleLoadAmiiboSelection()
    private fun handleAmiiboLoadResult(result: Int) = menuController.handleAmiiboLoadResult(result)
    private fun showAmiiboDialog(@StringRes messageRes: Int) = menuController.showAmiiboDialog(messageRes)
    private suspend fun readAmiiboFile(uri: Uri): ByteArray? = menuController.readAmiiboFile(uri)
    internal fun toggleQuickSpeedLimit() = menuController.toggleQuickSpeedLimit()

    companion object {
        private var sWarnedExperimentalLoad = false
        @Volatile
        private var activeFragmentRef: java.lang.ref.WeakReference<EmulationFragment> =
            java.lang.ref.WeakReference(null)

        fun trimMemoryCaches() {
            val frag = activeFragmentRef.get() ?: return
            frag.handler.post {
                runCatching { frag.clearPausedFrame() }
            }
        }
    }
}
