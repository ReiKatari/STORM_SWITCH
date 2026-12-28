// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package org.yuzu.yuzu_emu.activities

import android.annotation.SuppressLint
import android.app.Activity
import android.app.PendingIntent
import android.app.PictureInPictureParams
import android.app.RemoteAction
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.res.Configuration
import android.graphics.Rect
import android.graphics.drawable.Icon
import android.app.GameManager
import android.app.GameState
import android.os.BatteryManager
import android.os.PowerManager
import android.hardware.input.InputManager
import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import androidx.navigation.NavOptions
import org.yuzu.yuzu_emu.fragments.EmulationFragment
import org.yuzu.yuzu_emu.utils.CrashHandler
import org.yuzu.yuzu_emu.utils.CustomSettingsHandler
import android.util.Rational
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.Surface
import android.view.View
import android.view.WindowManager
import android.view.inputmethod.InputMethodManager
import android.widget.Toast
import androidx.activity.viewModels
import androidx.appcompat.app.AppCompatActivity
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.navigation.fragment.NavHostFragment
import androidx.preference.PreferenceManager
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.applets.keyboard.SoftwareKeyboard
import org.yuzu.yuzu_emu.databinding.ActivityEmulationBinding
import org.yuzu.yuzu_emu.dialogs.NetPlayDialog
import org.yuzu.yuzu_emu.features.input.NativeInput
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.features.settings.model.Settings
import org.yuzu.yuzu_emu.model.EmulationViewModel
import org.yuzu.yuzu_emu.model.Game
import org.yuzu.yuzu_emu.network.NetPlayManager
import org.yuzu.yuzu_emu.utils.InputHandler
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.MemoryUtil
import org.yuzu.yuzu_emu.utils.NativeConfig
import org.yuzu.yuzu_emu.utils.NfcReader
import org.yuzu.yuzu_emu.utils.ParamPackage
import org.yuzu.yuzu_emu.utils.ThemeHelper
import java.text.NumberFormat
import kotlin.math.roundToInt
import org.yuzu.yuzu_emu.utils.ForegroundService
import androidx.core.os.BundleCompat
import kotlinx.coroutines.*
import androidx.lifecycle.lifecycleScope
import java.io.File

class EmulationActivity : AppCompatActivity(), SensorEventListener, InputManager.InputDeviceListener {
    private lateinit var binding: ActivityEmulationBinding

    var isActivityRecreated = false
    private lateinit var nfcReader: NfcReader
    private lateinit var inputManager: InputManager

    private var thermalJob: Job? = null
    private var thermalListener: Any? = null
    private var thermalListenerRegistered = false
    private var savedSpeedLimitBeforePause: Boolean? = null
    private var isThermalThrottled = false
    private var isSelectPressed = false
    private var isL1Pressed = false
    private var isR1Pressed = false

    private var touchDownTime: Long = 0
    private val maxTapDuration = 500L

    private val gyro = FloatArray(3)
    private val accel = FloatArray(3)
    private var motionTimestamp: Long = 0
    private var flipMotionOrientation: Boolean = false

    private val gyroFiltered = floatArrayOf(0f, 0f, 0f)
    private val gyroBias = floatArrayOf(0f, 0f, 0f)
    private var gyroCalibSamples = 0
    private val gyroBiasAccum = floatArrayOf(0f, 0f, 0f)
    private var gyroStillFrames = 0

    private val actionPause = "ACTION_EMULATOR_PAUSE"
    private val actionPlay = "ACTION_EMULATOR_PLAY"
    private val actionMute = "ACTION_EMULATOR_MUTE"
    private val actionUnmute = "ACTION_EMULATOR_UNMUTE"

    private val emulationViewModel: EmulationViewModel by viewModels()

    private var foregroundService: Intent? = null
    private val mainHandler = Handler(Looper.getMainLooper())
    private var pendingRomSwapIntent: Intent? = null
    private var isWaitingForRomSwapStop = false
    private var romSwapNativeStopped = false
    private var romSwapThreadStopped = false
    private var romSwapGeneration = 0
    private var romSwapStopRetryCount = 0
    private var hasEmulationSession = processHasEmulationSession
    private var pointerCaptureReleasedByEscape = false
    private val romSwapStopTimeoutRunnable = Runnable { onRomSwapStopTimeout() }

    private fun setupPointerCapture() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            binding.root.setOnCapturedPointerListener { _, event ->
                if (emulationViewModel.drawerOpen.value) {
                    releaseEmulationPointerCapture()
                    false
                } else {
                    InputHandler.handleMouseEvent(event, binding.root.width, binding.root.height)
                }
            }
        }
        lifecycleScope.launch {
            emulationViewModel.drawerOpen.collect { isOpen ->
                if (isOpen) releaseEmulationPointerCapture() else maybeRequestPointerCapture()
            }
        }
    }

    private fun maybeRequestPointerCapture() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return
        if (isFinishing || isDestroyed || !hasWindowFocus() || isInPictureInPictureMode ||
            emulationViewModel.drawerOpen.value || pointerCaptureReleasedByEscape ||
            !NativeLibrary.isRunning() || NativeLibrary.isPaused()
        ) {
            return
        }
        if (NativeInput.isMouseModeActive() && !binding.root.hasPointerCapture()) {
            binding.root.requestPointerCapture()
        }
    }

    private fun releaseEmulationPointerCapture(byEscape: Boolean = false) {
        if (byEscape) pointerCaptureReleasedByEscape = true
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O &&
            this::binding.isInitialized && binding.root.hasPointerCapture()
        ) {
            binding.root.releasePointerCapture()
        }
        InputHandler.resetMouseTracking()
        NativeInput.resetMouseAxes()
    }

    private fun resetRomSwapState() {
        pendingRomSwapIntent = null
        isWaitingForRomSwapStop = false
        romSwapNativeStopped = false
        romSwapThreadStopped = false
        romSwapStopRetryCount = 0
        mainHandler.removeCallbacks(romSwapStopTimeoutRunnable)
    }

    private fun onRomSwapStopTimeout() {
        if (!isWaitingForRomSwapStop) return
        romSwapStopRetryCount += 1
        if (romSwapStopRetryCount >= MAX_ROM_SWAP_STOP_RETRIES) {
            Log.warning("[EmulationActivity] ROM swap stop exceeded $MAX_ROM_SWAP_STOP_RETRIES retries; aborting swap")
            resetRomSwapState()
            emulationViewModel.setIsEmulationStopping(false)
            return
        }
        Log.warning("[EmulationActivity] ROM swap stop timed out (attempt $romSwapStopRetryCount/$MAX_ROM_SWAP_STOP_RETRIES); retrying native stop")
        NativeLibrary.stopEmulation()
        scheduleRomSwapStopTimeout()
    }

    private var thermalLevel = 0 // 0: None/Light, 1: Moderate, 2: Severe+

    private fun updateSustainedPerformance(enable: Boolean) {
        try {
            val powerManager = getSystemService(Context.POWER_SERVICE) as? PowerManager
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N && powerManager?.isSustainedPerformanceModeSupported == true) {
                window.setSustainedPerformanceMode(enable)
                Log.info("[ThermalMonitor] Sustained Performance Mode set to $enable")
            }
        } catch (e: Exception) {
            Log.warning("[ThermalMonitor] Sustained Performance Mode error: ${e.message}")
        }
    }

    private fun handleThermalStatus(status: Int) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            when {
                status >= PowerManager.THERMAL_STATUS_SEVERE -> {
                    if (thermalLevel != 2) {
                        thermalLevel = 2
                        isThermalThrottled = true
                        NativeLibrary.setThermalThrottle(true)
                        updateSustainedPerformance(false)
                        Log.info("[ThermalMonitor] Graduated thermal throttle: SEVERE (status=$status). Eco mode ON, sustained perf OFF")
                    }
                }
                status == PowerManager.THERMAL_STATUS_MODERATE -> {
                    if (thermalLevel != 1) {
                        thermalLevel = 1
                        isThermalThrottled = false
                        NativeLibrary.setThermalThrottle(false)
                        updateSustainedPerformance(true)
                        Log.info("[ThermalMonitor] Graduated thermal throttle: MODERATE (status=$status). Sustained perf ON to stabilize clocks/heat")
                    }
                }
                else -> {
                    if (thermalLevel != 0) {
                        thermalLevel = 0
                        isThermalThrottled = false
                        NativeLibrary.setThermalThrottle(false)
                        updateSustainedPerformance(false)
                        Log.info("[ThermalMonitor] Thermal back-off: Cool state restored (status=$status). Sustained perf OFF")
                    }
                }
            }
        }
    }

    private fun startThermalMonitor() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q && !thermalListenerRegistered) {
            try {
                val powerManager = getSystemService(Context.POWER_SERVICE) as? PowerManager ?: return
                val listener = (thermalListener as? PowerManager.OnThermalStatusChangedListener)
                    ?: PowerManager.OnThermalStatusChangedListener { status -> handleThermalStatus(status) }.also { thermalListener = it }
                powerManager.addThermalStatusListener(listener)
                thermalListenerRegistered = true
                Log.info("[ThermalMonitor] Registered PowerManager OnThermalStatusChangedListener (graduated)")
            } catch (e: Exception) {
                Log.warning("[ThermalMonitor] Failed to register PowerManager thermal listener: ${e.message}")
            }
        }
    }

    private fun stopThermalMonitor() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q && thermalListenerRegistered) {
            try {
                (thermalListener as? PowerManager.OnThermalStatusChangedListener)?.let {
                    (getSystemService(Context.POWER_SERVICE) as? PowerManager)?.removeThermalStatusListener(it)
                }
            } catch (e: Exception) {
                Log.warning("[ThermalMonitor] Failed to remove PowerManager thermal listener: ${e.message}")
            } finally {
                thermalListenerRegistered = false
            }
        }
    }

    private fun scheduleRomSwapStopTimeout() {
        mainHandler.removeCallbacks(romSwapStopTimeoutRunnable)
        mainHandler.postDelayed(romSwapStopTimeoutRunnable, ROM_SWAP_STOP_TIMEOUT_MS)
    }

    override fun attachBaseContext(base: Context) {
        super.attachBaseContext(YuzuApplication.applyLanguage(base))
    }

    private fun getLaunchGame(): Game? {
        return try {
            intent.extras?.classLoader = Game::class.java.classLoader
            BundleCompat.getParcelable(intent.extras ?: Bundle(), "game", Game::class.java)
                ?: BundleCompat.getParcelable(intent.extras ?: Bundle(), EXTRA_SELECTED_GAME, Game::class.java)
                ?: processSessionGame
        } catch (e: Exception) { Log.warning("[EmulationActivity] getLaunchGame failed: ${e.message}"); null }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        try {
            intent.extras?.classLoader = Game::class.java.classLoader
        } catch (e: Exception) { Log.warning("[EmulationActivity] extras classLoader failed: ${e.message}") }
        Log.gameLaunched = true
        CrashHandler.exportLiveLog(this)
        ThemeHelper.setTheme(this)

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            window.attributes.layoutInDisplayCutoutMode =
                WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
        }

        super.onCreate(savedInstanceState)

        binding = ActivityEmulationBinding.inflate(layoutInflater)
        setContentView(binding.root)
        org.yuzu.yuzu_emu.utils.StormWordIntegrity.enforce(binding.root)
        setupPointerCapture()

        isActivityRecreated = savedInstanceState != null

        // Set these options now so that the SurfaceView the game renders into is the right size.
        enableFullscreenImmersive()

        window.decorView.setBackgroundColor(getColor(android.R.color.black))

        nfcReader = NfcReader(this)
        nfcReader.initialize()

        inputManager = getSystemService(INPUT_SERVICE) as InputManager
        inputManager.registerInputDeviceListener(this, null)

        foregroundService = Intent(this, ForegroundService::class.java)
        startForegroundService(foregroundService)

        // B-03: Never block the main thread with runBlocking waiting for driver/cache initialization.
        // If background driver initialization is still running, show the progress overlay and
        // complete launch setup asynchronously once driverInitDeferred finishes.
        if (YuzuApplication.driverInitDeferred.isCompleted) {
            completeEmulationLaunch()
        } else {
            binding.driverInitProgressOverlay.visibility = View.VISIBLE
            lifecycleScope.launch {
                withContext(Dispatchers.IO) {
                    runCatching { YuzuApplication.driverInitDeferred.await() }
                }
                if (isFinishing || isDestroyed) {
                    return@launch
                }
                binding.driverInitProgressOverlay.visibility = View.GONE
                completeEmulationLaunch()
            }
        }

        // Android 12+ (API 31+) GameManager API: declare GAMEPLAY mode
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            try {
                val gameManager = getSystemService(GameManager::class.java)
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                    gameManager?.setGameState(GameState(false, GameState.MODE_GAMEPLAY_UNINTERRUPTIBLE))
                }
                val mode = gameManager?.gameMode ?: 0
                Log.info("[EmulationActivity] Android OS Game Mode active: $mode")
            } catch (e: Exception) {
                Log.warning("[EmulationActivity] GameManager API error: ${e.message}")
            }
        }

        // Set minimal post processing for lowest display latency (Gaming Mode)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            window.setPreferMinimalPostProcessing(true)
            try {
                window.attributes?.let { lp ->
                    val activeMode = display?.mode ?: @Suppress("DEPRECATION") windowManager.defaultDisplay.mode
                    val modes = display?.supportedModes ?: @Suppress("DEPRECATION") windowManager.defaultDisplay.supportedModes
                    // Filter STRICTLY by physical dimensions to prevent Vivo OriginOS / WQHD+ 2/3 screen bug (Issue #76)
                    val matchingModes = modes?.filter { mode ->
                        mode.physicalWidth == activeMode.physicalWidth &&
                        mode.physicalHeight == activeMode.physicalHeight &&
                        mode.refreshRate in 59.9f..120.5f
                    }
                    val targetMode = matchingModes?.maxByOrNull { it.refreshRate }
                    if (targetMode != null &&
                        targetMode.physicalWidth == activeMode.physicalWidth &&
                        targetMode.physicalHeight == activeMode.physicalHeight
                    ) {
                        lp.preferredDisplayModeId = targetMode.modeId
                        Log.info("[EmulationActivity] Set preferred display mode to ${targetMode.refreshRate} Hz (${targetMode.physicalWidth}x${targetMode.physicalHeight}, id=${targetMode.modeId})")
                    } else {
                        val bestRefresh = modes?.filter { it.refreshRate in 59.9f..120.5f }
                            ?.maxByOrNull { it.refreshRate }?.refreshRate ?: 60.0f
                        lp.preferredRefreshRate = bestRefresh
                        Log.info("[EmulationActivity] Set preferred refresh rate to $bestRefresh Hz without altering display resolution (${activeMode.physicalWidth}x${activeMode.physicalHeight})")
                    }
                    window.attributes = lp
                }
            } catch (e: Exception) {
                Log.warning("[EmulationActivity] Failed to set preferred display mode: ${e.message}")
            }
        }

        // Only enable Android SustainedPerformanceMode when eco thermal mode or thermal throttling is active;
        // forcing it unconditionally at boot caps CPU/GPU clocks on Mali-G57 / budget SoCs.
        val enableSustained = BooleanSetting.ECO_THERMAL_MODE.getBoolean() || thermalLevel == 1
        updateSustainedPerformance(enableSustained)

        val preferences = PreferenceManager.getDefaultSharedPreferences(YuzuApplication.appContext)
        if (!preferences.getBoolean(Settings.PREF_MEMORY_WARNING_SHOWN, false)) {
            if (MemoryUtil.isLessThan(MemoryUtil.REQUIRED_MEMORY, MemoryUtil.totalMemory)) {
                Toast.makeText(
                    this,
                    getString(
                        R.string.device_memory_inadequate,
                        MemoryUtil.getDeviceRAM(),
                        getString(
                            R.string.memory_formatted,
                            NumberFormat.getInstance().format(MemoryUtil.REQUIRED_MEMORY),
                            getString(R.string.memory_gigabyte)
                        )
                    ),
                    Toast.LENGTH_LONG
                ).show()
                preferences.edit()
                    .putBoolean(Settings.PREF_MEMORY_WARNING_SHOWN, true)
                    .apply()
            }
        }
    }

    private fun completeEmulationLaunch() {
        InputHandler.updateControllerData()
        val players = NativeConfig.getInputSettings(true)
        var hasConfiguredControllers = false
        players.forEach {
            if (it.hasMapping()) {
                hasConfiguredControllers = true
            }
        }
        if (!hasConfiguredControllers && InputHandler.androidControllers.isNotEmpty()) {
            var params: ParamPackage? = null
            for (controller in InputHandler.registeredControllers) {
                if (controller.get("port", -1) == 0) {
                    params = controller
                    break
                }
            }

            if (params != null) {
                NativeInput.updateMappingsWithDefault(
                    0,
                    params,
                    params.get("display", getString(R.string.unknown))
                )
                NativeConfig.saveGlobalConfig()
            }
        }

        val launchIntent = Intent(intent)
        val shouldDeferLaunchForSwap = hasEmulationSession && isSwapIntent(launchIntent)
        if (shouldDeferLaunchForSwap) {
            Log.info("[EmulationActivity] onCreate detected existing session; deferring new game setup for swap")
            emulationViewModel.setIsEmulationStopping(true)
            emulationViewModel.setEmulationStopped(false)
        }

        val navHostFragment =
            supportFragmentManager.findFragmentById(R.id.fragment_container) as? NavHostFragment
                ?: return
        val initialArgs = if (shouldDeferLaunchForSwap) {
            Bundle(intent.extras ?: Bundle()).apply {
                processSessionGame?.let { putParcelable("game", it) }
            }
        } else {
            intent.extras
        }
        navHostFragment.navController.setGraph(R.navigation.emulation_navigation, initialArgs)
        if (shouldDeferLaunchForSwap) {
            mainHandler.post {
                handleSwapIntent(launchIntent)
            }
        }
    }

    private fun isInlineKeyboardActive(): Boolean {
        if (SoftwareKeyboard.isInlineKeyboardActive()) {
            return true
        }
        val targetView = findViewById<View>(R.id.surface_input_overlay) ?: window?.decorView ?: return false
        val insets = ViewCompat.getRootWindowInsets(targetView)
        return insets?.isVisible(WindowInsetsCompat.Type.ime()) == true
    }

    override fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean {
        if (isInlineKeyboardActive() && event.action == KeyEvent.ACTION_DOWN) {
            if (keyCode == KeyEvent.KEYCODE_ENTER) {
                // Special case, we do not support multiline input, dismiss the keyboard.
                val overlayView: View =
                    this.findViewById(R.id.surface_input_overlay)
                val im =
                    overlayView.context.getSystemService(INPUT_METHOD_SERVICE) as InputMethodManager
                im.hideSoftInputFromWindow(overlayView.windowToken, 0)
                SoftwareKeyboard.markInlineKeyboardInactive()
                NativeLibrary.submitInlineKeyboardInput(KeyEvent.KEYCODE_ENTER)
                return true
            } else {
                val textChar = event.unicodeChar
                if (textChar == 0) {
                    // No text, button input.
                    NativeLibrary.submitInlineKeyboardInput(keyCode)
                } else {
                    // Text submitted.
                    NativeLibrary.submitInlineKeyboardText(textChar.toChar().toString())
                }
                return true
            }
        }
        return super.onKeyDown(keyCode, event)
    }

    override fun onResume() {
        super.onResume()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            try {
                val gameManager = getSystemService(GameManager::class.java)
                gameManager?.setGameState(GameState(false, GameState.MODE_GAMEPLAY_UNINTERRUPTIBLE))
                val mode = gameManager?.gameMode ?: 0
                Log.info("[EmulationActivity] Resumed - Android OS Game Mode: $mode")
            } catch (e: Exception) {
                Log.warning("[EmulationActivity] GameManager setGameState error: ${e.message}")
            }
        }
        savedSpeedLimitBeforePause?.let { originalSpeedLimit ->
            savedSpeedLimitBeforePause = null
            NativeLibrary.setStandardSpeedLimit(originalSpeedLimit)
        }
        startThermalMonitor()
        // Only enable Android SustainedPerformanceMode when eco thermal mode or thermal throttling is active;
        // forcing it unconditionally at 35C artificially caps CPU/GPU clocks on Mali-G57 / budget SoCs.
        val enableSustained = BooleanSetting.ECO_THERMAL_MODE.getBoolean() || thermalLevel == 1
        updateSustainedPerformance(enableSustained)
        nfcReader.startScanning()
        startMotionSensorListener()
        InputHandler.updateControllerData()
        notifyPhysicalControllerState()
        pointerCaptureReleasedByEscape = false
        maybeRequestPointerCapture()

        val targetRefreshRate = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            display?.refreshRate?.coerceIn(60f, 120f) ?: 60f
        } else {
            @Suppress("DEPRECATION")
            windowManager.defaultDisplay?.refreshRate?.coerceIn(60f, 120f) ?: 60f
        }
        org.yuzu.yuzu_emu.utils.AdpfManager.initSession(this, targetRefreshRate)

        buildPictureInPictureParams()
    }

    override fun onPause() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            try {
                val gameManager = getSystemService(GameManager::class.java)
                gameManager?.setGameState(GameState(false, GameState.MODE_NONE))
            } catch (e: Exception) { Log.warning("[EmulationActivity] GameManager pause error: ${e.message}") }
        }
        stopThermalMonitor()
        thermalJob?.cancel()
        if (thermalLevel != 0 || isThermalThrottled) {
            thermalLevel = 0
            isThermalThrottled = false
            NativeLibrary.setThermalThrottle(false)
            if (savedSpeedLimitBeforePause == null) {
                savedSpeedLimitBeforePause = runCatching { BooleanSetting.RENDERER_USE_SPEED_LIMIT.getBoolean(false) }.getOrNull()
            }
            NativeLibrary.setStandardSpeedLimit(true)
        }
        updateSustainedPerformance(false)
        org.yuzu.yuzu_emu.utils.AdpfManager.close()
        nfcReader.stopScanning()
        stopMotionSensorListener()
        InputHandler.resetPhysicalKeyboardState()
        releaseEmulationPointerCapture()
        super.onPause()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) maybeRequestPointerCapture() else releaseEmulationPointerCapture()
    }

    override fun onPointerCaptureChanged(hasCapture: Boolean) {
        super.onPointerCaptureChanged(hasCapture)
        if (!hasCapture) {
            InputHandler.resetMouseTracking()
            NativeInput.resetMouseAxes()
        }
    }

    override fun onDestroy() {
        mainHandler.removeCallbacks(romSwapStopTimeoutRunnable)
        stopThermalMonitor()
        thermalListener = null
        savedSpeedLimitBeforePause = null
        try {
            val game = getLaunchGame()
            org.yuzu.yuzu_emu.model.GameFixDatabase.cleanupSession(game)
        } catch (e: Exception) { Log.warning("[EmulationActivity] cleanupSession error: ${e.message}") }
        super.onDestroy()
        try {
            inputManager.unregisterInputDeviceListener(this)
            stopForegroundService(this)
            NativeLibrary.playTimeManagerStop()
            CrashHandler.exportLiveLog(this)
        } catch (e: Exception) { Log.warning("[EmulationActivity] onDestroy cleanup error: ${e.message}") }
    }

    override fun onUserLeaveHint() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S) {
            if (BooleanSetting.PICTURE_IN_PICTURE.getBoolean() && !isInPictureInPictureMode) {
                val pictureInPictureParamsBuilder = PictureInPictureParams.Builder()
                    .getPictureInPictureActionsBuilder().getPictureInPictureAspectBuilder()
                enterPictureInPictureMode(pictureInPictureParamsBuilder.build())
            }
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        handleSwapIntent(intent)
        nfcReader.onNewIntent(intent)
        InputHandler.updateControllerData()
    }

    private fun isSwapIntent(intent: Intent): Boolean {
        return when {
            intent.getBooleanExtra(EXTRA_OVERLAY_GAMELESS_EDIT_MODE, false) -> false
            intent.action == CustomSettingsHandler.CUSTOM_CONFIG_ACTION -> true
            intent.data != null -> true
            else -> {
                val extras = intent.extras
                extras != null &&
                    BundleCompat.getParcelable(extras, EXTRA_SELECTED_GAME, Game::class.java) != null
            }
        }
    }

    private fun handleSwapIntent(intent: Intent) {
        if (!isSwapIntent(intent)) {
            return
        }

            pendingRomSwapIntent = Intent(intent)

            if (!isWaitingForRomSwapStop) {
                Log.info("[EmulationActivity] Begin ROM swap: data=${intent.data}")
                isWaitingForRomSwapStop = true
                romSwapNativeStopped = false
                romSwapThreadStopped = false
                romSwapStopRetryCount = 0
                romSwapGeneration += 1
                val thisSwapGeneration = romSwapGeneration
                emulationViewModel.setIsEmulationStopping(true)
                emulationViewModel.setEmulationStopped(false)
                val navHostFragment =
                    supportFragmentManager.findFragmentById(R.id.fragment_container) as? NavHostFragment
                val childFragmentManager = navHostFragment?.childFragmentManager
                val stoppingFragmentForSwap =
                    (childFragmentManager?.primaryNavigationFragment as? EmulationFragment) ?:
                    childFragmentManager
                        ?.fragments
                        ?.asReversed()
                        ?.firstOrNull {
                            it is EmulationFragment &&
                                it.isAdded &&
                            it.view != null &&
                            !it.isRemoving
                        } as? EmulationFragment

                val hasSessionForSwap = hasEmulationSession || stoppingFragmentForSwap != null

                if (!hasSessionForSwap) {
                    romSwapNativeStopped = true
                    romSwapThreadStopped = true
                } else {
                    if (stoppingFragmentForSwap != null) {
                        stoppingFragmentForSwap.stopForRomSwap()
                        stoppingFragmentForSwap.notifyWhenEmulationThreadStops {
                            if (!isWaitingForRomSwapStop || romSwapGeneration != thisSwapGeneration) {
                                return@notifyWhenEmulationThreadStops
                            }
                            romSwapThreadStopped = true
                            Log.info("[EmulationActivity] ROM swap thread stop acknowledged")
                            launchPendingRomSwap(force = false)
                        }
                    } else {
                        Log.warning("[EmulationActivity] ROM swap stop target fragment not found; requesting native stop")
                        romSwapThreadStopped = true
                        NativeLibrary.stopEmulation()
                    }

                    scheduleRomSwapStopTimeout()
                }
            }

            launchPendingRomSwap(force = false)
    }

    private fun launchPendingRomSwap(force: Boolean) {
        if (!isWaitingForRomSwapStop) {
            return
        }
        if (!force && (!romSwapNativeStopped || !romSwapThreadStopped)) {
            return
        }
        val swapIntent = pendingRomSwapIntent ?: return
        Log.info("[EmulationActivity] Launching pending ROM swap: data=${swapIntent.data}")
        resetRomSwapState()
        applyGameLaunchIntent(swapIntent)
    }

    private fun applyGameLaunchIntent(intent: Intent) {
        hasEmulationSession = true
        processHasEmulationSession = true
        emulationViewModel.setIsEmulationStopping(false)
        emulationViewModel.setEmulationStopped(false)
        setIntent(Intent(intent))
        val navHostFragment =
            supportFragmentManager.findFragmentById(R.id.fragment_container) as NavHostFragment
        val navController = navHostFragment.navController
        val startArgs = intent.extras?.let { Bundle(it) } ?: Bundle()
        val navOptions = NavOptions.Builder()
            .setPopUpTo(R.id.emulationFragment, true)
            .build()

        runCatching {
            navController.navigate(R.id.emulationFragment, startArgs, navOptions)
        }.onFailure {
            Log.warning("[EmulationActivity] ROM swap navigate fallback to setGraph: ${it.message}")
            navController.setGraph(R.navigation.emulation_navigation, startArgs)
        }
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {

        if (event.keyCode == KeyEvent.KEYCODE_VOLUME_UP ||
            event.keyCode == KeyEvent.KEYCODE_VOLUME_DOWN) {
            return super.dispatchKeyEvent(event)
        }

        if (event.keyCode == KeyEvent.KEYCODE_ESCAPE && event.action == KeyEvent.ACTION_DOWN &&
            Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && binding.root.hasPointerCapture()
        ) {
            releaseEmulationPointerCapture(byEscape = true)
            return true
        }

        val isPhysicalKeyboard = InputHandler.isPhysicalKeyboardEvent(event)

        val isControllerInput = InputHandler.isPhysicalGameController(event.device)

        if (!isControllerInput &&
            event.source and InputDevice.SOURCE_MOUSE != InputDevice.SOURCE_MOUSE &&
            !isPhysicalKeyboard
        ) {
            return super.dispatchKeyEvent(event)
        }

        if (emulationViewModel.drawerOpen.value) {
            return super.dispatchKeyEvent(event)
        }

        if (isPhysicalKeyboard && isInlineKeyboardActive()) {
            return super.dispatchKeyEvent(event)
        }

        if (isControllerInput && event.action == KeyEvent.ACTION_DOWN) {
            notifyControllerInput()
        }

        if (event.keyCode == KeyEvent.KEYCODE_BUTTON_SELECT) {
            isSelectPressed = (event.action == KeyEvent.ACTION_DOWN)
        } else if (event.keyCode == KeyEvent.KEYCODE_BUTTON_L1) {
            if (event.action == KeyEvent.ACTION_DOWN) {
                isL1Pressed = true
            } else if (event.action == KeyEvent.ACTION_UP) {
                isL1Pressed = false
            }
        } else if (event.keyCode == KeyEvent.KEYCODE_BUTTON_R1) {
            if (event.action == KeyEvent.ACTION_DOWN) {
                isR1Pressed = true
            } else if (event.action == KeyEvent.ACTION_UP) {
                isR1Pressed = false
            }
        }

        if (event.action == KeyEvent.ACTION_DOWN) {
            val navHostFragment = supportFragmentManager.findFragmentById(R.id.fragment_container) as? NavHostFragment
            val emulationFragment = navHostFragment?.childFragmentManager?.fragments?.firstOrNull { it is EmulationFragment } as? EmulationFragment

            if (event.keyCode == KeyEvent.KEYCODE_F5 || (isSelectPressed && event.keyCode == KeyEvent.KEYCODE_BUTTON_R1)) {
                emulationFragment?.quickSaveSlot(1)
                return true
            }
            if (event.keyCode == KeyEvent.KEYCODE_F7 || (isSelectPressed && event.keyCode == KeyEvent.KEYCODE_BUTTON_L1)) {
                emulationFragment?.quickLoadSlot(1)
                return true
            }
            if (isL1Pressed && isR1Pressed &&
                (event.keyCode == KeyEvent.KEYCODE_BUTTON_START || event.keyCode == KeyEvent.KEYCODE_BUTTON_THUMBR)) {
                if (emulationFragment != null && !emulationViewModel.drawerOpen.value &&
                    BooleanSetting.ENABLE_QUICK_SETTINGS.getBoolean()) {
                    emulationFragment.openQuickSettingsMenu()
                    return true
                }
            }
        }

        if (event.action == KeyEvent.ACTION_DOWN && checkAndTriggerHotkey(event)) {
            return true
        }

        if ((isControllerInput || isPhysicalKeyboard) && InputHandler.dispatchKeyEvent(event)) {
            return true
        }
        return super.dispatchKeyEvent(event)
    }

    private fun checkAndTriggerHotkey(event: KeyEvent): Boolean {
        val buttonId = InputHandler.getButtonIdFromEvent(event)
        if (buttonId == 0) return false

        val controllerData = InputHandler.getControllerForDevice(event.device)
        val guid = controllerData?.getGUID() ?: ""
        val port = controllerData?.getPort() ?: 0

        val prefs = PreferenceManager.getDefaultSharedPreferences(this)
        for (hotkey in org.yuzu.yuzu_emu.features.input.model.NativeHotkey.values()) {
            for (playerIdx in 0..7) {
                val prefKey = "player_${playerIdx}_${hotkey.configKey}"
                val raw = prefs.getString(prefKey, null) ?: continue
                if (raw.isEmpty()) continue
                val params = org.yuzu.yuzu_emu.utils.ParamPackage(raw)
                val paramButton = params.get("button", -1)
                val paramGuid = params.get("guid", "")
                val paramPort = params.get("port", -1)

                val buttonMatches = (paramButton == buttonId)
                val guidMatches = paramGuid.isEmpty() || guid.isEmpty() || paramGuid == guid
                val portMatches = (paramPort == -1 || paramPort == port || port == 0)

                if (buttonMatches && guidMatches && portMatches) {
                    executeHotkey(hotkey)
                    return true
                }
            }
        }
        return false
    }

    private fun executeHotkey(hotkey: org.yuzu.yuzu_emu.features.input.model.NativeHotkey) {
        val navHostFragment = supportFragmentManager.findFragmentById(R.id.fragment_container) as? NavHostFragment
        val emulationFragment = navHostFragment?.childFragmentManager?.fragments?.firstOrNull { it is EmulationFragment } as? EmulationFragment

        when (hotkey) {
            org.yuzu.yuzu_emu.features.input.model.NativeHotkey.TranslateScreen -> {
                emulationFragment?.triggerScreenTranslation()
            }
            org.yuzu.yuzu_emu.features.input.model.NativeHotkey.PauseEmulation -> {
                emulationFragment?.togglePauseEmulation()
            }
            org.yuzu.yuzu_emu.features.input.model.NativeHotkey.ToggleFastForward -> {
                emulationFragment?.toggleFastForward()
            }
            org.yuzu.yuzu_emu.features.input.model.NativeHotkey.Screenshot -> {
                emulationFragment?.captureScreenshotToGallery()
            }
            org.yuzu.yuzu_emu.features.input.model.NativeHotkey.QuickSave -> {
                emulationFragment?.quickSaveSlot(1)
            }
            org.yuzu.yuzu_emu.features.input.model.NativeHotkey.QuickLoad -> {
                emulationFragment?.quickLoadSlot(1)
            }
        }
    }

    fun restartEmulation() {
        val currentIntent = Intent(intent)
        runOnUiThread {
            try {
                val navHostFragment =
                    supportFragmentManager.findFragmentById(R.id.fragment_container) as? androidx.navigation.fragment.NavHostFragment
                val emulationFrag =
                    navHostFragment?.childFragmentManager?.primaryNavigationFragment as? EmulationFragment
                emulationFrag?.closeDrawers()
            } catch (e: Exception) { Log.warning("[EmulationActivity] closeDrawers on restart failed: ${e.message}") }

            startActivity(currentIntent)
            finish()
            overridePendingTransition(0, 0)
        }
    }

    override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean {
        val isMouseInput = InputHandler.isMouseEvent(event)
        val isControllerInput = InputHandler.isPhysicalGameController(event.device)

        if (!isControllerInput &&
            !isMouseInput &&
            event.source and InputDevice.SOURCE_KEYBOARD != InputDevice.SOURCE_KEYBOARD
        ) {
            return super.dispatchGenericMotionEvent(event)
        }

        if (emulationViewModel.drawerOpen.value) {
            return super.dispatchGenericMotionEvent(event)
        }

        // Don't attempt to do anything if we are disconnecting a device.
        if (event.actionMasked == MotionEvent.ACTION_CANCEL) {
            if (isMouseInput) InputHandler.resetMouseTracking()
            return true
        }

        if (isMouseInput) {
            maybeRequestPointerCapture()
            return InputHandler.handleMouseEvent(event, binding.root.width, binding.root.height)
        }

        if (isControllerInput) {
            notifyControllerInput()
        }

        return InputHandler.dispatchGenericMotionEvent(event, binding.root.width, binding.root.height)
    }

    private fun notifyControllerInput() {
        val navHostFragment =
            supportFragmentManager.findFragmentById(R.id.fragment_container) as? NavHostFragment
        val emulationFragment =
            navHostFragment?.childFragmentManager?.fragments?.firstOrNull() as? org.yuzu.yuzu_emu.fragments.EmulationFragment
        emulationFragment?.onControllerInputDetected()
    }

    private fun isGameController(deviceId: Int): Boolean {
        return InputHandler.isPhysicalGameController(InputDevice.getDevice(deviceId))
    }

    override fun onInputDeviceAdded(deviceId: Int) {
        if (isGameController(deviceId)) {
            InputHandler.updateControllerData()
            notifyPhysicalControllerState()
        }
    }

    override fun onInputDeviceRemoved(deviceId: Int) {
        InputHandler.updateControllerData()
        notifyPhysicalControllerState()
        pointerCaptureReleasedByEscape = false
        maybeRequestPointerCapture()
    }

    override fun onInputDeviceChanged(deviceId: Int) {
        if (isGameController(deviceId)) {
            InputHandler.updateControllerData()
            notifyPhysicalControllerState()
        }
    }

    private fun notifyPhysicalControllerState() {
        val navHostFragment =
            supportFragmentManager.findFragmentById(R.id.fragment_container) as? NavHostFragment
        val emulationFragment =
            navHostFragment?.childFragmentManager?.fragments?.firstOrNull() as? org.yuzu.yuzu_emu.fragments.EmulationFragment
        emulationFragment?.onPhysicalControllerStateChanged(InputHandler.androidControllers.isNotEmpty())
    }

    override fun onSensorChanged(event: SensorEvent) {
        if (!NativeLibrary.isRunning() || NativeLibrary.isPaused()) {
            return
        }
        val depth3dGyroActive = org.yuzu.yuzu_emu.features.settings.model.IntSetting.RENDERER_DEPTH_3D_MODE.getInt() == 1
        val useDeviceSensors = BooleanSetting.USE_DEVICE_SENSORS.getBoolean()
        if (!useDeviceSensors && !depth3dGyroActive) {
            return
        }

        val rotation = this.display?.rotation
        if (rotation == Surface.ROTATION_90) {
            flipMotionOrientation = true
        }
        if (rotation == Surface.ROTATION_270) {
            flipMotionOrientation = false
        }

        if (event.sensor.type == Sensor.TYPE_ACCELEROMETER) {
            if (flipMotionOrientation) {
                accel[0] = event.values[1] / SensorManager.GRAVITY_EARTH
                accel[1] = -event.values[0] / SensorManager.GRAVITY_EARTH
            } else {
                accel[0] = -event.values[1] / SensorManager.GRAVITY_EARTH
                accel[1] = event.values[0] / SensorManager.GRAVITY_EARTH
            }
            accel[2] = -event.values[2] / SensorManager.GRAVITY_EARTH
        }
        if (event.sensor.type == Sensor.TYPE_GYROSCOPE) {
            // Investigate why sensor value is off by 6x
            if (flipMotionOrientation) {
                gyro[0] = -event.values[1] / 6.0f
                gyro[1] = event.values[0] / 6.0f
            } else {
                gyro[0] = event.values[1] / 6.0f
                gyro[1] = -event.values[0] / 6.0f
            }
            gyro[2] = event.values[2] / 6.0f

            // Auto-calibration: detect stillness
            if (Math.abs(gyro[0]) < GYRO_STILL_THRESHOLD &&
                Math.abs(gyro[1]) < GYRO_STILL_THRESHOLD &&
                Math.abs(gyro[2]) < GYRO_STILL_THRESHOLD) {
                gyroStillFrames++
                if (gyroStillFrames > GYRO_CALIB_FRAMES) {
                    gyroBiasAccum[0] += gyro[0]
                    gyroBiasAccum[1] += gyro[1]
                    gyroBiasAccum[2] += gyro[2]
                    gyroCalibSamples++
                    if (gyroCalibSamples >= 50) {
                        gyroBias[0] = gyroBiasAccum[0] / gyroCalibSamples
                        gyroBias[1] = gyroBiasAccum[1] / gyroCalibSamples
                        gyroBias[2] = gyroBiasAccum[2] / gyroCalibSamples
                        gyroBiasAccum[0] = 0f; gyroBiasAccum[1] = 0f; gyroBiasAccum[2] = 0f
                        gyroCalibSamples = 0
                    }
                }
            } else {
                gyroStillFrames = 0
            }

            // Remove bias
            gyro[0] -= gyroBias[0]
            gyro[1] -= gyroBias[1]
            gyro[2] -= gyroBias[2]

            // Low-pass filter
            gyroFiltered[0] = GYRO_LPF_ALPHA * gyro[0] + (1f - GYRO_LPF_ALPHA) * gyroFiltered[0]
            gyroFiltered[1] = GYRO_LPF_ALPHA * gyro[1] + (1f - GYRO_LPF_ALPHA) * gyroFiltered[1]
            gyroFiltered[2] = GYRO_LPF_ALPHA * gyro[2] + (1f - GYRO_LPF_ALPHA) * gyroFiltered[2]
            gyro[0] = gyroFiltered[0]
            gyro[1] = gyroFiltered[1]
            gyro[2] = gyroFiltered[2]
        }

        // Only update state on accelerometer data
        if (event.sensor.type != Sensor.TYPE_ACCELEROMETER) {
            return
        }
        if (depth3dGyroActive) {
            val ax = if (flipMotionOrientation) event.values[1] else -event.values[1]
            val ay = if (flipMotionOrientation) -event.values[0] else event.values[0]
            if (!depth3dCenterInit) {
                depth3dCenterX = ax
                depth3dCenterY = ay
                depth3dCenterInit = true
            } else {
                depth3dCenterX += (ax - depth3dCenterX) * 0.004f
                depth3dCenterY += (ay - depth3dCenterY) * 0.004f
            }
            val targetX = ((ax - depth3dCenterX) / 4.5f).coerceIn(-1f, 1f)
            val targetY = ((ay - depth3dCenterY) / 4.5f).coerceIn(-1f, 1f)
            depth3dSmoothX = depth3dSmoothX * 0.78f + targetX * 0.22f
            depth3dSmoothY = depth3dSmoothY * 0.78f + targetY * 0.22f
            NativeLibrary.setDepth3DTilt(depth3dSmoothX, depth3dSmoothY)
        }
        if (!useDeviceSensors) {
            return
        }
        val deltaTimestamp = (event.timestamp - motionTimestamp) / 1000
        motionTimestamp = event.timestamp
        NativeInput.onDeviceMotionEvent(
            NativeInput.Player1Device,
            deltaTimestamp,
            gyro[0],
            gyro[1],
            gyro[2],
            accel[0],
            accel[1],
            accel[2]
        )
        NativeInput.onDeviceMotionEvent(
            NativeInput.ConsoleDevice,
            deltaTimestamp,
            gyro[0],
            gyro[1],
            gyro[2],
            accel[0],
            accel[1],
            accel[2]
        )

        val prefs = PreferenceManager.getDefaultSharedPreferences(this)
        if (prefs.getBoolean("gyro_to_right_stick", false)) {
            val sensitivity = prefs.getFloat("gyro_aiming_sensitivity", 1.2f)
            val stickX = (gyro[1] * sensitivity).coerceIn(-1.0f, 1.0f)
            val stickY = (-gyro[0] * sensitivity).coerceIn(-1.0f, 1.0f)
            if (kotlin.math.abs(stickX) > 0.04f || kotlin.math.abs(stickY) > 0.04f) {
                org.yuzu.yuzu_emu.features.input.NativeInput.onOverlayJoystickEvent(
                    org.yuzu.yuzu_emu.features.input.NativeInput.Player1Device,
                    org.yuzu.yuzu_emu.features.input.model.NativeAnalog.RStick,
                    stickX,
                    stickY
                )
            }
        }
    }

    override fun onAccuracyChanged(sensor: Sensor, i: Int) {}

    private fun enableFullscreenImmersive() {
        WindowCompat.setDecorFitsSystemWindows(window, false)

        @Suppress("DEPRECATION")
        window.decorView.systemUiVisibility =
            View.SYSTEM_UI_FLAG_FULLSCREEN or
                View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or
                View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN or
                View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION or
                View.SYSTEM_UI_FLAG_LAYOUT_STABLE

        WindowInsetsControllerCompat(window, window.decorView).let { controller ->
            controller.hide(WindowInsetsCompat.Type.systemBars())
            controller.systemBarsBehavior =
                WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
    }

    private fun PictureInPictureParams.Builder.getPictureInPictureAspectBuilder():
        PictureInPictureParams.Builder {
        val aspectRatio = when (IntSetting.RENDERER_ASPECT_RATIO.getInt()) {
            0 -> Rational(16, 9)
            1 -> Rational(4, 3)
            2 -> Rational(21, 9)
            3 -> Rational(16, 10)
            else -> null // Best fit
        }
        return this.apply { aspectRatio?.let { setAspectRatio(it) } }
    }

    private fun PictureInPictureParams.Builder.getPictureInPictureActionsBuilder():
        PictureInPictureParams.Builder {
        val pendingFlags = PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
        fun pipAction(iconRes: Int, action: String, labelRes: Int): RemoteAction {
            val pi = PendingIntent.getBroadcast(this@EmulationActivity, iconRes, Intent(action), pendingFlags)
            val label = getString(labelRes)
            return RemoteAction(Icon.createWithResource(this@EmulationActivity, iconRes), label, label, pi)
        }
        val actions = listOf(
            if (NativeLibrary.isPaused()) pipAction(R.drawable.ic_pip_play, actionPlay, R.string.play)
            else pipAction(R.drawable.ic_pip_pause, actionPause, R.string.pause),
            if (BooleanSetting.AUDIO_MUTED.getBoolean()) pipAction(R.drawable.ic_pip_unmute, actionUnmute, R.string.unmute)
            else pipAction(R.drawable.ic_pip_mute, actionMute, R.string.mute)
        )
        return this.apply { setActions(actions) }
    }

    fun buildPictureInPictureParams() {
        val pictureInPictureParamsBuilder = PictureInPictureParams.Builder()
            .getPictureInPictureActionsBuilder().getPictureInPictureAspectBuilder()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            val isEmulationActive = emulationViewModel.emulationStarted.value &&
                !emulationViewModel.isEmulationStopping.value
            pictureInPictureParamsBuilder.setAutoEnterEnabled(
                BooleanSetting.PICTURE_IN_PICTURE.getBoolean() && isEmulationActive
            )
        }
        setPictureInPictureParams(pictureInPictureParamsBuilder.build())
    }

    fun displayMultiplayerDialog() {
        val dialog = NetPlayDialog(this)
        dialog.show()
    }

    fun addNetPlayMessages(type: Int, msg: String) {
        NetPlayManager.addNetPlayMessage(type, msg)
    }

    private var pictureInPictureReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context?, intent: Intent) {
            if (intent.action == actionPlay) {
                if (NativeLibrary.isPaused()) NativeLibrary.unpauseEmulation()
            } else if (intent.action == actionPause) {
                if (!NativeLibrary.isPaused()) NativeLibrary.pauseEmulation()
            }
            if (intent.action == actionUnmute) {
                if (BooleanSetting.AUDIO_MUTED.getBoolean()) {
                    BooleanSetting.AUDIO_MUTED.setBoolean(false)
                }
            } else if (intent.action == actionMute) {
                if (!BooleanSetting.AUDIO_MUTED.getBoolean()) {
                    BooleanSetting.AUDIO_MUTED.setBoolean(true)
                }
            }
            buildPictureInPictureParams()
        }
    }

    @SuppressLint("UnspecifiedRegisterReceiverFlag")
    override fun onPictureInPictureModeChanged(
        isInPictureInPictureMode: Boolean,
        newConfig: Configuration
    ) {
        super.onPictureInPictureModeChanged(isInPictureInPictureMode, newConfig)
        if (isInPictureInPictureMode) {
            releaseEmulationPointerCapture()
            IntentFilter().apply {
                addAction(actionPause)
                addAction(actionPlay)
                addAction(actionMute)
                addAction(actionUnmute)
            }.also {
                androidx.core.content.ContextCompat.registerReceiver(
                    this,
                    pictureInPictureReceiver,
                    it,
                    androidx.core.content.ContextCompat.RECEIVER_NOT_EXPORTED
                )
            }
        } else {
            try {
                unregisterReceiver(pictureInPictureReceiver)
            } catch (e: Exception) { Log.warning("[EmulationActivity] unregister PiP receiver failed: ${e.message}") }
            // Always resume audio, since there is no UI button
            if (BooleanSetting.AUDIO_MUTED.getBoolean()) {
                BooleanSetting.AUDIO_MUTED.setBoolean(false)
            }
        }
    }

    private var threeFingerStartY0 = 0f
    private var threeFingerStartY1 = 0f
    private var threeFingerStartY2 = 0f
    private var threeFingerStartX0 = 0f
    private var threeFingerStartX1 = 0f
    private var threeFingerStartX2 = 0f
    private var threeFingerStartTime = 0L
    private var isThreeFingerGestureCandidate = false
    private var cachedEmulationFragment: java.lang.ref.WeakReference<org.yuzu.yuzu_emu.fragments.EmulationFragment>? = null
    private var lastTouchDecorHeight = -1
    private var cachedMinSwipeDistance = 0f
    private var cachedMaxHorizontalDrift = 0f

    override fun dispatchTouchEvent(event: MotionEvent): Boolean {
        if (InputHandler.isMouseEvent(event) && !emulationViewModel.drawerOpen.value) {
            if (NativeInput.isMouseModeActive()) {
                if (event.actionMasked == MotionEvent.ACTION_DOWN) {
                    pointerCaptureReleasedByEscape = false
                    maybeRequestPointerCapture()
                }
                return InputHandler.handleMouseEvent(event, binding.root.width, binding.root.height)
            } else if (event.actionMasked == MotionEvent.ACTION_MOVE ||
                event.actionMasked == MotionEvent.ACTION_BUTTON_PRESS ||
                event.actionMasked == MotionEvent.ACTION_BUTTON_RELEASE
            ) {
                InputHandler.handleMouseEvent(event, binding.root.width, binding.root.height)
            }
        }
        val emulationFragment = cachedEmulationFragment?.get()?.takeIf { it.isAdded } ?: (
            (supportFragmentManager.findFragmentById(R.id.fragment_container) as? NavHostFragment)
                ?.childFragmentManager?.fragments?.firstOrNull() as? org.yuzu.yuzu_emu.fragments.EmulationFragment
            )?.also { cachedEmulationFragment = java.lang.ref.WeakReference(it) }

        emulationFragment?.let { fragment ->
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    touchDownTime = System.currentTimeMillis()
                    isThreeFingerGestureCandidate = false

                    // show overlay immediately on touch and cancel timer when auto-hide is enabled
                    if (!emulationViewModel.drawerOpen.value &&
                        BooleanSetting.ENABLE_INPUT_OVERLAY_AUTO_HIDE.getBoolean()) {
                        fragment.handler.removeCallbacksAndMessages(null)
                        fragment.handleScreenTap(false)
                    }
                }
                MotionEvent.ACTION_POINTER_DOWN -> {
                    if (event.pointerCount >= 3 && BooleanSetting.ENABLE_QUICK_SETTINGS.getBoolean()) {
                        threeFingerStartY0 = event.getY(0)
                        threeFingerStartY1 = event.getY(1)
                        threeFingerStartY2 = event.getY(2)
                        threeFingerStartX0 = event.getX(0)
                        threeFingerStartX1 = event.getX(1)
                        threeFingerStartX2 = event.getX(2)
                        threeFingerStartTime = System.currentTimeMillis()
                        isThreeFingerGestureCandidate = true
                    }
                }
                MotionEvent.ACTION_MOVE -> {
                    if (event.pointerCount >= 3 && BooleanSetting.ENABLE_QUICK_SETTINGS.getBoolean()) {
                        if (!isThreeFingerGestureCandidate || threeFingerStartTime == 0L) {
                            threeFingerStartY0 = event.getY(0)
                            threeFingerStartY1 = event.getY(1)
                            threeFingerStartY2 = event.getY(2)
                            threeFingerStartX0 = event.getX(0)
                            threeFingerStartX1 = event.getX(1)
                            threeFingerStartX2 = event.getX(2)
                            threeFingerStartTime = System.currentTimeMillis()
                            isThreeFingerGestureCandidate = true
                        } else {
                            val deltaY0 = threeFingerStartY0 - event.getY(0)
                            val deltaY1 = threeFingerStartY1 - event.getY(1)
                            val deltaY2 = threeFingerStartY2 - event.getY(2)
                            val deltaX0 = Math.abs(event.getX(0) - threeFingerStartX0)
                            val deltaX1 = Math.abs(event.getX(1) - threeFingerStartX1)
                            val deltaX2 = Math.abs(event.getX(2) - threeFingerStartX2)
                            val elapsed = System.currentTimeMillis() - threeFingerStartTime

                            // Upward swipe requiring all 3 fingers to swipe up
                            val decorHeight = window.decorView.height
                            if (decorHeight != lastTouchDecorHeight || cachedMinSwipeDistance <= 0f) {
                                lastTouchDecorHeight = decorHeight
                                val density = resources.displayMetrics.density
                                cachedMinSwipeDistance = 28 * density
                                cachedMaxHorizontalDrift = 180 * density
                            }

                            if (deltaY0 > cachedMinSwipeDistance && deltaY1 > cachedMinSwipeDistance && deltaY2 > cachedMinSwipeDistance &&
                                deltaX0 < cachedMaxHorizontalDrift && deltaX1 < cachedMaxHorizontalDrift && deltaX2 < cachedMaxHorizontalDrift &&
                                elapsed in 50..1500) {
                                if (!fragment.isQuickSettingsOpen() && !emulationViewModel.drawerOpen.value) {
                                    fragment.openQuickSettingsMenu()
                                    isThreeFingerGestureCandidate = false
                                    threeFingerStartTime = 0L
                                    return true
                                }
                            }
                        }
                    }
                }
                MotionEvent.ACTION_POINTER_UP -> {
                    if (event.pointerCount <= 3) {
                        isThreeFingerGestureCandidate = false
                        threeFingerStartTime = 0L
                    }
                }
                MotionEvent.ACTION_UP -> {
                    isThreeFingerGestureCandidate = false
                    threeFingerStartTime = 0L
                    if (!emulationViewModel.drawerOpen.value) {
                        val touchDuration = System.currentTimeMillis() - touchDownTime

                        if (touchDuration <= maxTapDuration) {
                            fragment.handleScreenTap(false)
                        } else {
                            // just start the auto-hide timer without toggling visibility
                            fragment.handleScreenTap(true)
                        }
                    }
                }
                MotionEvent.ACTION_CANCEL -> {
                    isThreeFingerGestureCandidate = false
                }
            }
        }

        return super.dispatchTouchEvent(event)
    }

    fun onEmulationStarted() {
        if (Looper.myLooper() != Looper.getMainLooper()) {
            mainHandler.post { onEmulationStarted() }
            return
        }
        hasEmulationSession = true
        processHasEmulationSession = true
        emulationViewModel.setEmulationStarted(true)
        emulationViewModel.setIsEmulationStopping(false)
        emulationViewModel.setEmulationStopped(false)
        NativeLibrary.playTimeManagerStart()
        pointerCaptureReleasedByEscape = false
        maybeRequestPointerCapture()

    }

    fun onEmulationStopped(status: Int) {
        if (Looper.myLooper() != Looper.getMainLooper()) {
            mainHandler.post { onEmulationStopped(status) }
            return
        }
        hasEmulationSession = false
        processHasEmulationSession = false
        if (isWaitingForRomSwapStop) {
            romSwapNativeStopped = true
            Log.info("[EmulationActivity] ROM swap native stop acknowledged")
            launchPendingRomSwap(force = false)
        } else if (status == 0 && emulationViewModel.programChanged.value == -1) {
            processSessionGame = null
            finish()
        } else if (!isWaitingForRomSwapStop) {
            processSessionGame = null
        }
        emulationViewModel.setEmulationStopped(true)
    }

    fun updateSessionGame(game: Game?) {
        processSessionGame = game
    }

    fun onProgramChanged(programIndex: Int) {
        if (Looper.myLooper() != Looper.getMainLooper()) {
            mainHandler.post { onProgramChanged(programIndex) }
            return
        }
        emulationViewModel.setProgramChanged(programIndex)
    }

    private fun startMotionSensorListener() {
        val sensorManager = this.getSystemService(Context.SENSOR_SERVICE) as SensorManager
        val gyroSensor = sensorManager.getDefaultSensor(Sensor.TYPE_GYROSCOPE)
        val accelSensor = sensorManager.getDefaultSensor(Sensor.TYPE_ACCELEROMETER)
        sensorManager.registerListener(this, gyroSensor, SensorManager.SENSOR_DELAY_GAME)
        sensorManager.registerListener(this, accelSensor, SensorManager.SENSOR_DELAY_GAME)
    }

    private fun stopMotionSensorListener() {
        val sensorManager = this.getSystemService(Context.SENSOR_SERVICE) as SensorManager
        val gyroSensor = sensorManager.getDefaultSensor(Sensor.TYPE_GYROSCOPE)
        val accelSensor = sensorManager.getDefaultSensor(Sensor.TYPE_ACCELEROMETER)

        sensorManager.unregisterListener(this, gyroSensor)
        sensorManager.unregisterListener(this, accelSensor)
    }

    companion object {
        const val EXTRA_SELECTED_GAME = "SelectedGame"
        const val EXTRA_OVERLAY_GAMELESS_EDIT_MODE = "overlayGamelessEditMode"
        private const val ROM_SWAP_STOP_TIMEOUT_MS = 5000L
        private const val MAX_ROM_SWAP_STOP_RETRIES = 6
        private var depth3dCenterX = 0f
        private var depth3dCenterY = 0f
        private var depth3dSmoothX = 0f
        private var depth3dSmoothY = 0f
        private var depth3dCenterInit = false

        private const val GYRO_LPF_ALPHA = 0.3f
        private const val GYRO_STILL_THRESHOLD = 0.01f
        private const val GYRO_CALIB_FRAMES = 100
        @Volatile
        private var processHasEmulationSession = false
        @Volatile
        private var processSessionGame: Game? = null

        val isEmulationRunning: Boolean
            get() = processHasEmulationSession

        fun stopForegroundService(activity: Activity) {
            val startIntent = Intent(activity, ForegroundService::class.java)
            startIntent.action = ForegroundService.ACTION_STOP
            activity.startForegroundService(startIntent)
        }

        fun launch(activity: AppCompatActivity, game: Game) {
            val launcher = Intent(activity, EmulationActivity::class.java)
            launcher.putExtra(EXTRA_SELECTED_GAME, game)
            activity.startActivity(launcher)
        }

        fun launchForOverlayEdit(context: Context): Intent {
            return Intent(context, EmulationActivity::class.java).apply {
                putExtra(EXTRA_OVERLAY_GAMELESS_EDIT_MODE, true)
            }
        }

        private fun areCoordinatesOutside(view: View?, x: Float, y: Float): Boolean {
            if (view == null) {
                return true
            }
            val viewBounds = Rect()
            view.getGlobalVisibleRect(viewBounds)
            return !viewBounds.contains(x.roundToInt(), y.roundToInt())
        }
    }
}
