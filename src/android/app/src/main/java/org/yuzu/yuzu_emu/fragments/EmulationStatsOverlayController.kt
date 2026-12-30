// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import android.annotation.SuppressLint
import android.app.ActivityManager
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.BatteryManager
import android.os.BatteryManager.*
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.system.Os
import android.system.OsConstants
import android.view.Gravity
import android.view.View
import android.widget.FrameLayout
import android.widget.Toast
import androidx.annotation.StringRes
import com.google.android.material.color.MaterialColors
import com.google.android.material.textview.MaterialTextView
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.model.Game
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.LosslessScalingHelper
import org.yuzu.yuzu_emu.utils.NativeConfig
import org.yuzu.yuzu_emu.utils.ViewUtils.setVisible
import java.io.File
import java.util.concurrent.Executors
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.TimeUnit
import kotlin.or

/**
 * B-08: Dedicated controller for performance, SoC, device-load, and pause-cooling overlays.
 * Owns its own main-thread Handlers and Runnables and tears them down cleanly in destroy().
 */
internal class EmulationStatsOverlayController(
    private val fragment: EmulationFragment
) {
    private val perfStatsUpdateHandler = Handler(Looper.getMainLooper())
    private val socUpdateHandler = Handler(Looper.getMainLooper())
    private val loadStatsUpdateHandler = Handler(Looper.getMainLooper())

    private var perfStatsUpdater: (() -> Unit)? = null
    private var socUpdater: (() -> Unit)? = null
    private var loadStatsUpdater: (() -> Unit)? = null
    private var perfStatsRunnable: Runnable? = null
    private var socRunnable: Runnable? = null
    private var loadStatsRunnable: Runnable? = null

    private var prevCpuTotal = 0L
    private var prevCpuIdle = 0L
    private var prevCpuProcessTime = 0L
    private var prevCpuWallTime = 0L

    private var lastSocTextSizeSp = -1f
    private var lastSocBgRes = -1
    private var lastLoadTextSizeSp = -1f
    private var lastLoadBgRes = -1
    private var lastPerfBgRes = -1
    private var sessionStartTime: Long = 0L

    private val pageSizeBytes: Long by lazy {
        try {
            Os.sysconf(OsConstants._SC_PAGESIZE).takeIf { it > 0L } ?: 4096L
        } catch (e: Exception) {
            Log.warning("[EmulationStatsOverlay] Failed to query _SC_PAGESIZE: ${e.message}")
            4096L
        }
    }

    @Volatile private var cachedBatteryTempC: Float = 0.0f
    @Volatile private var cachedBatteryLevel: Int = -1
    @Volatile private var cachedBatteryStatus: Int = -1
    @Volatile private var batteryReceiverRegistered: Boolean = false
    private var registeredBatteryContext: Context? = null

    @Volatile private var cachedAppRamMb: Long = 0L
    @Volatile private var cachedSysUsedRamMb: Long = 0L
    @Volatile private var cachedCpuUsagePercent: Int = 0
    @Volatile private var cachedGpuUsagePercent: Int = -1
    @Volatile private var cachedRamText: String = ""
    @Volatile private var cachedSysRamUsedPct: Int = 0
    private var lastLoadTopMargin: Int = -1
    private var metricsExecutor: ScheduledExecutorService? = null
    private var metricsFuture: ScheduledFuture<*>? = null

    private fun startMetricsPolling() {
        val appCtx = context?.applicationContext ?: return
        if (metricsExecutor == null || metricsExecutor?.isShutdown == true) {
            metricsExecutor = Executors.newSingleThreadScheduledExecutor { r ->
                Thread(r, "StormOverlayMetrics").apply { isDaemon = true }
            }
        }
        if (metricsFuture?.isCancelled == false && metricsFuture?.isDone == false) return
        metricsFuture = metricsExecutor?.scheduleWithFixedDelay({
            sampleMetricsBackground(appCtx)
        }, 0L, 1000L, TimeUnit.MILLISECONDS)
    }

    private fun stopMetricsPolling() {
        metricsFuture?.cancel(false)
        metricsFuture = null
    }

    private fun sampleMetricsBackground(appCtx: Context) {
        val needPerfAppRam = BooleanSetting.SHOW_APP_RAM_USAGE.getBoolean(true)
        val needPerfSysRam = BooleanSetting.SHOW_SYSTEM_RAM_USAGE.getBoolean(true)
        val needLoad = BooleanSetting.SHOW_DEVICE_LOAD_OVERLAY.getBoolean()
        if (!needPerfAppRam && !needPerfSysRam && !needLoad) return

        if (needPerfAppRam) {
            cachedAppRamMb = try {
                File("/proc/self/statm").bufferedReader().use { it.readLine() }
                    ?.split(' ')?.getOrNull(1)?.toLongOrNull()
                    ?.let { it * pageSizeBytes / 1048576L } ?: 0L
            } catch (e: Exception) {
                Log.warning("[EmulationStatsOverlay] Failed to read /proc/self/statm: ${e.message}")
                0L
            }
        }

        val memInfo = if (needPerfSysRam || needLoad) {
            try {
                val am = appCtx.getSystemService(Context.ACTIVITY_SERVICE) as ActivityManager
                ActivityManager.MemoryInfo().also { am.getMemoryInfo(it) }
            } catch (e: Exception) {
                Log.warning("[EmulationStatsOverlay] MemoryInfo failed: ${e.message}")
                null
            }
        } else null

        if (needPerfSysRam && memInfo != null) {
            cachedSysUsedRamMb = (memInfo.totalMem - memInfo.availMem) / 1048576L
        }

        if (needLoad) {
            var cpuUsagePercent = 0
            val curProcessCpuTime = android.os.Process.getElapsedCpuTime()
            val curWallTime = SystemClock.elapsedRealtime()
            val numCores = Runtime.getRuntime().availableProcessors().coerceAtLeast(1)
            if (prevCpuWallTime > 0L && curWallTime > prevCpuWallTime) {
                val deltaCpu = curProcessCpuTime - prevCpuProcessTime
                val deltaWall = curWallTime - prevCpuWallTime
                val maxCpu = deltaWall * numCores
                if (maxCpu > 0) {
                    cpuUsagePercent = ((deltaCpu * 100.0) / maxCpu).toInt().coerceIn(0, 100)
                }
            }
            prevCpuProcessTime = curProcessCpuTime
            prevCpuWallTime = curWallTime

            try {
                val statFile = File("/proc/stat")
                if (statFile.exists() && statFile.canRead()) {
                    val statLine = statFile.bufferedReader().use { it.readLine() }
                    if (statLine != null && statLine.startsWith("cpu ")) {
                        val parts = statLine.split("\\s+".toRegex()).drop(1).mapNotNull { it.toLongOrNull() }
                        if (parts.size >= 4) {
                            val currentIdle = parts[3] + if (parts.size > 4) parts[4] else 0L
                            val irq = if (parts.size > 5) parts[5] else 0L
                            val softirq = if (parts.size > 6) parts[6] else 0L
                            val steal = if (parts.size > 7) parts[7] else 0L
                            val currentTotal = parts[0] + parts[1] + parts[2] + currentIdle + irq + softirq + steal
                            val deltaTotal = currentTotal - prevCpuTotal
                            val deltaIdle = currentIdle - prevCpuIdle
                            if (prevCpuTotal > 0 && deltaTotal > 0) {
                                cpuUsagePercent = (((deltaTotal - deltaIdle) * 100.0) / deltaTotal).toInt().coerceIn(0, 100)
                            }
                            prevCpuTotal = currentTotal
                            prevCpuIdle = currentIdle
                        }
                    }
                }
            } catch (e: Exception) {
                Log.warning("[EmulationStatsOverlay] /proc/stat read failed: ${e.message}")
            }
            cachedCpuUsagePercent = cpuUsagePercent

            var gpuUsagePercent = -1
            try {
                val kgslBusy = File("/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage")
                if (kgslBusy.exists() && kgslBusy.canRead()) {
                    gpuUsagePercent = kgslBusy.readText().trim().replace("%", "").trim().toIntOrNull() ?: -1
                }
                if (gpuUsagePercent < 0) {
                    val maliBusy = File("/sys/class/misc/mali0/device/utilization")
                    if (maliBusy.exists() && maliBusy.canRead()) {
                        gpuUsagePercent = (maliBusy.readText().trim().toIntOrNull() ?: -1).coerceIn(0, 100)
                    }
                }
            } catch (_: Exception) {
                gpuUsagePercent = -1
            }
            cachedGpuUsagePercent = gpuUsagePercent

            var appRssGb = -1.0
            try {
                val statusFile = File("/proc/self/status")
                if (statusFile.exists() && statusFile.canRead()) {
                    statusFile.bufferedReader().use { reader ->
                        var line = reader.readLine()
                        while (line != null) {
                            if (line.startsWith("VmRSS:")) {
                                val kb = line.replace(Regex("[^0-9]"), "").toLongOrNull()
                                if (kb != null && kb > 0L) appRssGb = kb / (1024.0 * 1024.0)
                                break
                            }
                            line = reader.readLine()
                        }
                    }
                }
            } catch (e: Exception) {
                Log.warning("[EmulationStatsOverlay] /proc/self/status read failed: ${e.message}")
            }
            if (memInfo != null) {
                val sysUsedGb = (memInfo.totalMem - memInfo.availMem) / (1024.0 * 1024.0 * 1024.0)
                val sysTotalGb = memInfo.totalMem / (1024.0 * 1024.0 * 1024.0)
                cachedSysRamUsedPct = if (memInfo.totalMem > 0L) {
                    (((memInfo.totalMem - memInfo.availMem) * 100L) / memInfo.totalMem).toInt().coerceIn(0, 100)
                } else 0
                val gbUnit = appCtx.getString(R.string.memory_gigabyte)
                cachedRamText = if (appRssGb >= 0.0) {
                    String.format(java.util.Locale.US, "%.2f %s (%.1f/%.1f)", appRssGb, gbUnit, sysUsedGb, sysTotalGb)
                } else {
                    String.format(java.util.Locale.US, "%.1f/%.1f %s", sysUsedGb, sysTotalGb, gbUnit)
                }
            }
        }
    }

    private val batteryReceiver = object : BroadcastReceiver() {
        override fun onReceive(ctx: Context?, intent: Intent?) {
            if (intent != null) updateBatteryStateFromIntent(intent)
        }
    }

    private fun updateBatteryStateFromIntent(intent: Intent) {
        val rawTemp = intent.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, Int.MIN_VALUE)
        if (rawTemp != Int.MIN_VALUE) cachedBatteryTempC = rawTemp / 10.0f
        val level = intent.getIntExtra(BatteryManager.EXTRA_LEVEL, -1)
        val scale = intent.getIntExtra(BatteryManager.EXTRA_SCALE, -1)
        if (level >= 0 && scale > 0) cachedBatteryLevel = (level * 100) / scale
        val status = intent.getIntExtra(BatteryManager.EXTRA_STATUS, -1)
        if (status != -1) cachedBatteryStatus = status
    }

    private fun ensureBatteryReceiverRegistered() {
        if (batteryReceiverRegistered) return
        val ctx = context?.applicationContext ?: return
        try {
            val filter = IntentFilter(Intent.ACTION_BATTERY_CHANGED)
            val sticky = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                ctx.registerReceiver(batteryReceiver, filter, Context.RECEIVER_NOT_EXPORTED)
            } else {
                @Suppress("UnspecifiedRegisterReceiverFlag")
                ctx.registerReceiver(batteryReceiver, filter)
            }
            if (sticky != null) updateBatteryStateFromIntent(sticky)
            registeredBatteryContext = ctx
            batteryReceiverRegistered = true
        } catch (e: Exception) {
            Log.warning("[EmulationStatsOverlay] Failed to register battery receiver: ${e.message}")
        }
    }

    private fun unregisterBatteryReceiver() {
        if (!batteryReceiverRegistered) return
        val ctx = registeredBatteryContext ?: context?.applicationContext
        try {
            ctx?.unregisterReceiver(batteryReceiver)
        } catch (_: IllegalArgumentException) {
            // Receiver was not registered or already unregistered
        } catch (e: Exception) {
            Log.warning("[EmulationStatsOverlay] Failed to unregister battery receiver: ${e.message}")
        } finally {
            batteryReceiverRegistered = false
            registeredBatteryContext = null
        }
    }

    private val _binding get() = fragment.bindingOrNull
    private val binding get() = fragment.bindingOrNull!!
    private val context get() = fragment.context
    private val resources get() = fragment.resources
    private fun requireContext() = fragment.requireContext()
    private fun getString(@StringRes resId: Int) = fragment.getString(resId)
    private fun getString(@StringRes resId: Int, vararg formatArgs: Any) =
        fragment.getString(resId, *formatArgs)

    private val handler get() = fragment.handler
    private val emulationState get() = fragment.emulationState
    private val emulationViewModel get() = fragment.emulationViewModel
    private val gpuModel get() = fragment.gpuModel
    private val fwVersion get() = fragment.fwVersion
    private val buildId get() = fragment.buildId
    private val driverInUse get() = fragment.driverInUse
    private fun pauseEmulationAndCaptureFrame() = fragment.pauseEmulationAndCaptureFrame()

    fun pausePolling() {
        perfStatsRunnable?.let { perfStatsUpdateHandler.removeCallbacks(it) }
        socRunnable?.let { socUpdateHandler.removeCallbacks(it) }
        loadStatsRunnable?.let { loadStatsUpdateHandler.removeCallbacks(it) }
        stopMetricsPolling()
        unregisterBatteryReceiver()
    }

    fun resumePolling() {
        if (!emulationViewModel.emulationStarted.value || emulationViewModel.isEmulationStopping.value) {
            return
        }
        ensureBatteryReceiverRegistered()
        startMetricsPolling()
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

    fun resetSessionTimer() {
        sessionStartTime = 0L
    }

    fun destroy() {
        perfStatsUpdateHandler.removeCallbacksAndMessages(null)
        socUpdateHandler.removeCallbacksAndMessages(null)
        loadStatsUpdateHandler.removeCallbacksAndMessages(null)
        stopMetricsPolling()
        metricsExecutor?.shutdownNow()
        metricsExecutor = null
        stopCoolingTimer()
        unregisterBatteryReceiver()
        perfStatsRunnable = null
        socRunnable = null
        loadStatsRunnable = null
        perfStatsUpdater = null
        socUpdater = null
        loadStatsUpdater = null
    }

    fun sanitizeDriverForHud(raw: String): String {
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

    private var coolingTimerRunnable: Runnable? = null

    fun startCoolingTimer() {
        stopCoolingTimer()
        ensureBatteryReceiverRegistered()
        val runnable = object : Runnable {
            override fun run() {
                if (_binding != null && fragment.isEmulationStateInitialized && emulationState.isPaused) {
                    updateCoolingTemperatureText()
                    handler.postDelayed(this, 1000L)
                }
            }
        }
        coolingTimerRunnable = runnable
        updateCoolingTemperatureText()
        handler.postDelayed(runnable, 1000L)
    }

    fun stopCoolingTimer() {
        coolingTimerRunnable?.let { handler.removeCallbacks(it) }
        coolingTimerRunnable = null
    }

    fun updateCoolingTemperatureText(tempC: Float = getBatteryTemperature()) {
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
        } catch (e: Exception) {
            Log.warning("[EmulationStatsOverlay] Cooling temp update failed: ${e.message}")
            b.pausedCoolingTemp.text = getString(R.string.emulation_cooling_in_progress)
        }
    }

    @SuppressLint("DefaultLocale")
    fun updateShowStatsOverlay() {
        ensureBatteryReceiverRegistered()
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
                val isFrameGen = BooleanSetting.RENDERER_FRAME_GEN.getBoolean(needsGlobal)

                val currentShowPerfOverlay = BooleanSetting.SHOW_PERFORMANCE_OVERLAY.getBoolean(needsGlobal)
                binding.showStatsOverlayText.setVisible(currentShowPerfOverlay)
                if (currentShowPerfOverlay) {
                    sb.setLength(0)

                    if (BooleanSetting.SHOW_FPS.getBoolean(needsGlobal)) {
                        val fpsText = if (isFrameGen && systemFps > 0.0) {
                            val mult = IntSetting.RENDERER_FRAME_GEN_MULTIPLIER.getInt(needsGlobal).coerceIn(2, 4)
                            val tag = if (LosslessScalingHelper.isInstalled()) "LSFG ${mult}X" else "FG ${mult}X"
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
                        startMetricsPolling()
                        sb.append(getString(R.string.process_ram, cachedAppRamMb))
                    }

                    if (BooleanSetting.SHOW_SYSTEM_RAM_USAGE.getBoolean(needsGlobal)) {
                        if (sb.isNotEmpty()) sb.append(" | ")
                        startMetricsPolling()
                        context?.let { ctx ->
                            val ramLabel = ctx.getString(R.string.overlay_ram_label)
                            val mbUnit = ctx.getString(R.string.memory_megabyte)
                            sb.append("$ramLabel: $cachedSysUsedRamMb $mbUnit")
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
                        val thermalBadge = when (org.yuzu.yuzu_emu.activities.EmulationActivity.currentThermalLevel) {
                            2 -> "SEV"
                            1 -> "MOD"
                            else -> "NORM"
                        }
                        val headroom = org.yuzu.yuzu_emu.activities.EmulationActivity.currentThermalHeadroom
                        if (!headroom.isNaN() && headroom > 0f) {
                            sb.append(String.format(java.util.Locale.US, " [%s %.0f%%]", thermalBadge, (headroom * 100f).coerceIn(0f, 100f)))
                        } else {
                            sb.append(" [$thermalBadge]")
                        }
                    }

                    if (BooleanSetting.SHOW_POWER_INFO.getBoolean(needsGlobal)) {
                        if (sb.isNotEmpty()) sb.append(" | ")
                        ensureBatteryReceiverRegistered()
                        val battery = context?.getSystemService(Context.BATTERY_SERVICE) as? BatteryManager
                        val capacity = battery?.getIntProperty(BATTERY_PROPERTY_CAPACITY)
                            ?.takeIf { it >= 0 } ?: cachedBatteryLevel.coerceAtLeast(0)
                        val nowUAmps = battery?.getIntProperty(BATTERY_PROPERTY_CURRENT_NOW) ?: 0

                        sb.append(String.format("%.1fA (%d%%)", nowUAmps / 1000000.0, capacity))

                        val status = cachedBatteryStatus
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

                // Auto-correction floating button: show on thermal slowdowns OR severe FPS/RAM pressure (<22 FPS & >=85% RAM)
                val currentBatteryTemp = getBatteryTemperature()
                val highRamPressure = cachedSysRamUsedPct >= 85
                val shouldShowAutoCorrection = actualFps > 0.0 && (
                    (actualFps < 30.0 && currentBatteryTemp >= 40.0f) ||
                    (actualFps < 22.0 && highRamPressure)
                )
                val targetVisibility = if (shouldShowAutoCorrection) View.VISIBLE else View.GONE
                if (binding.buttonFloatingAutoCorrection.visibility != targetVisibility) {
                    binding.buttonFloatingAutoCorrection.visibility = targetVisibility
                }

                // Emergency thermal protection: if enabled and battery/chipset reaches user-configured threshold,
                // trigger forced pause to allow the hardware to cool down safely.
                val thermalProtectionEnabled = BooleanSetting.THERMAL_EMERGENCY_PROTECTION.getBoolean(needsGlobal)
                val thermalLimit = IntSetting.THERMAL_EMERGENCY_LIMIT.getInt(needsGlobal).toFloat().coerceIn(44.0f, 60.0f)
                if (thermalProtectionEnabled && currentBatteryTemp >= thermalLimit && fragment.isEmulationStateInitialized && !emulationState.isPaused) {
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
                val dynamicTargetFps = when (IntSetting.FRAME_PACING_MODE.getInt(needsGlobal)) {
                    1 -> 30f
                    2 -> 60f
                    3 -> 90f
                    4 -> 120f
                    else -> when {
                        systemFps >= 95.0 -> 120f
                        systemFps in 1.0..34.0 -> 30f
                        else -> 60f
                    }
                }
                if (!org.yuzu.yuzu_emu.utils.AdpfManager.isSessionActive() && !NativeLibrary.isPaused()) {
                    context?.let { org.yuzu.yuzu_emu.utils.AdpfManager.initSession(it, dynamicTargetFps) }
                } else {
                    org.yuzu.yuzu_emu.utils.AdpfManager.updateTargetFps(dynamicTargetFps)
                }
                if (frametimeSec > 0.0) {
                    org.yuzu.yuzu_emu.utils.AdpfManager.reportActualWorkDuration((frametimeSec * 1_000_000_000.0).toLong())
                }
            }
            perfStatsUpdateHandler.postDelayed(perfStatsRunnable!!, 1000)
        }
        perfStatsRunnable?.let { perfStatsUpdateHandler.removeCallbacks(it) }
        perfStatsRunnable = Runnable { perfStatsUpdater?.invoke() }
        perfStatsUpdateHandler.post(perfStatsRunnable!!)
    }

    private var statsLayoutListenerRegistered = false

    fun updateStatsPosition(position: Int) {
        updateOverlayPosition(binding.showStatsOverlayText, position)
        if (!statsLayoutListenerRegistered) {
            statsLayoutListenerRegistered = true
            binding.showStatsOverlayText.addOnLayoutChangeListener { _, _, top, _, bottom, _, oldTop, _, oldBottom ->
                if ((bottom - top) != (oldBottom - oldTop)) {
                    binding.showStatsOverlayText.post {
                        if (_binding != null) {
                            updateSocPosition(IntSetting.SOC_OVERLAY_POSITION.getInt())
                        }
                    }
                }
            }
        }
        updateSocPosition(IntSetting.SOC_OVERLAY_POSITION.getInt())
    }

    fun updateSocPosition(position: Int) {
        val params = binding.showSocOverlayText.layoutParams as FrameLayout.LayoutParams
        val statsPos = IntSetting.PERF_OVERLAY_POSITION.getInt()
        val isSamePos = position == statsPos
        val clearancePx = (8f * resources.displayMetrics.density).toInt().coerceAtLeast(1)
        val offset = if (isSamePos && BooleanSetting.SHOW_PERFORMANCE_OVERLAY.getBoolean()) {
            val measuredStatsH = binding.showStatsOverlayText.height
            if (measuredStatsH > 0) {
                measuredStatsH + clearancePx
            } else {
                val fallbackH = binding.showStatsOverlayText.lineHeight.takeIf { it > 0 }
                    ?: resources.getDimensionPixelSize(R.dimen.spacing_xtralarge)
                fallbackH + clearancePx
            }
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
        binding.showSocOverlayText.layoutParams = params
        if (BooleanSetting.SHOW_DEVICE_LOAD_OVERLAY.getBoolean()) {
            updateLoadOverlayPosition()
        }
    }

    private fun updateLoadOverlayPosition() {
        val b = _binding ?: return
        val clearancePx = (8f * resources.displayMetrics.density).toInt().coerceAtLeast(1)
        val showSoc = BooleanSetting.SHOW_SOC_OVERLAY.getBoolean()
        val showPerf = BooleanSetting.SHOW_PERFORMANCE_OVERLAY.getBoolean()
        val perfAtTopRight = showPerf && IntSetting.PERF_OVERLAY_POSITION.getInt() == 2
        val socAtTopRight = showSoc && IntSetting.SOC_OVERLAY_POSITION.getInt() == 2

        val topMargin = when {
            socAtTopRight -> {
                val socLp = b.showSocOverlayText.layoutParams as? FrameLayout.LayoutParams
                val socTopMargin = socLp?.topMargin ?: 0
                val socHeight = b.showSocOverlayText.height.takeIf { it > 0 }
                    ?: (b.showSocOverlayText.lineHeight.takeIf { it > 0 } ?: 24)
                socTopMargin + socHeight + clearancePx
            }
            perfAtTopRight -> {
                val statsHeight = b.showStatsOverlayText.height.takeIf { it > 0 }
                    ?: (b.showStatsOverlayText.lineHeight.takeIf { it > 0 } ?: 24)
                statsHeight + clearancePx
            }
            else -> 2
        }
        if (lastLoadTopMargin != topMargin) {
            lastLoadTopMargin = topMargin
            val params = b.showLoadOverlayText.layoutParams as FrameLayout.LayoutParams
            params.gravity = Gravity.TOP or Gravity.END
            params.setMargins(0, topMargin, resources.getDimensionPixelSize(R.dimen.spacing_large), 0)
            b.showLoadOverlayText.layoutParams = params
            b.showLoadOverlayText.setShadowLayer(2.5f, 1.0f, 1.0f, android.graphics.Color.BLACK)
            b.showSocOverlayText.setShadowLayer(2.5f, 1.0f, 1.0f, android.graphics.Color.BLACK)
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
        ensureBatteryReceiverRegistered()
        return cachedBatteryTempC
    }

    private fun celsiusToFahrenheit(celsius: Float): Float {
        return (celsius * 9 / 5) + 32
    }

    fun updateSocOverlay() {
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
                        val existingHud = sb.toString()
                        val cleanGpu = gpuModel.trim()
                        if (cleanGpu.isNotEmpty() &&
                            !cleanGpu.equals("Unknown", ignoreCase = true) &&
                            !existingHud.contains(cleanGpu.replace(' ', '\u00A0'), ignoreCase = true)
                        ) {
                            appendWithPipe(cleanGpu)
                        }
                    }

                    if (Build.VERSION.SDK_INT >= 31) {
                        if (BooleanSetting.SHOW_SOC_MODEL.getBoolean()) {
                            val soc = Build.SOC_MODEL.trim()
                            if (soc.isNotEmpty() && !soc.equals("Unknown", ignoreCase = true)) {
                                appendWithPipe(soc)
                            }
                        }
                    }

                    if (BooleanSetting.SHOW_FW_VERSION.getBoolean()) {
                        val cleanFw = fwVersion.trim()
                        if (cleanFw.isNotEmpty() &&
                            !cleanFw.equals("N/A", ignoreCase = true) &&
                            !cleanFw.equals("Unknown", ignoreCase = true)
                        ) {
                            appendWithPipe(cleanFw)
                        }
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

    fun updateDeviceLoadOverlay() {
        val showLoadOverlay = BooleanSetting.SHOW_DEVICE_LOAD_OVERLAY.getBoolean()
        if (showLoadOverlay) ensureBatteryReceiverRegistered()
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
            startMetricsPolling()
            val sb = StringBuilder()
            loadStatsUpdater = {
                if (emulationViewModel.emulationStarted.value &&
                    !emulationViewModel.isEmulationStopping.value
                ) {
                    sb.setLength(0)

                    val cpuUsagePercent = cachedCpuUsagePercent
                    val gpuUsagePercent = cachedGpuUsagePercent
                    val ramText = cachedRamText

                    // 4. Device Temperature
                    val temp = getBatteryTemperature()
                    val tempStr = String.format(java.util.Locale.US, "%.1f°C", temp)

                    // 5. Game Resolution
                    val isDocked = BooleanSetting.USE_DOCKED_MODE.getBoolean()
                    val resSetting = IntSetting.RENDERER_RESOLUTION.getInt()
                    val (baseW, baseH) = if (isDocked) Pair(1920, 1080) else Pair(1280, 720)
                    // Exact match to Settings::ResolutionSetup (settings_enums.h:161)
                    val scale = when (resSetting) {
                        0 -> 0.25f
                        1 -> 0.50f
                        2 -> 0.75f
                        3 -> 1.0f
                        4 -> 1.25f
                        5 -> 1.5f
                        6 -> 2.0f
                        7 -> 3.0f
                        8 -> 4.0f
                        9 -> 5.0f
                        10 -> 6.0f
                        11 -> 7.0f
                        12 -> 8.0f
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
                    try {
                        val bn = org.yuzu.yuzu_emu.NativeLibrary.getBottleneckTelemetry()
                        if (bn.size >= 7) {
                            val code = when (bn[6].toInt()) {
                                1 -> "CPU"
                                2 -> "GPU"
                                3 -> "SHD"
                                4 -> "RBK"
                                5 -> "VRAM"
                                else -> "OK"
                            }
                            sb.append("\u00A0|\u00A0$code")
                        }
                    } catch (_: Throwable) {
                    }

                    // Non-overlapping top-right stacking beneath SoC / perf stats with >= 8dp clearance
                    updateLoadOverlayPosition()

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
}
