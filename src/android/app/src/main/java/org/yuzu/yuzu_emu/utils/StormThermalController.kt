// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.app.Activity
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.BatteryManager
import android.os.Build
import android.os.Handler
import android.os.PowerManager
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting

/**
 * Unified API 26-35 thermal monitor and sustained performance controller for EmulationActivity.
 * - API 29+: PowerManager.OnThermalStatusChangedListener
 * - API 30+: PowerManager.getThermalHeadroom(10) predictive throttling (>= 0.80 MOD, >= 0.92 SEV)
 * - API 26-28 (LEGACY / SDK27): BatteryManager.EXTRA_TEMPERATURE fallback (>= 41.0 C MOD, >= 44.0 C SEV)
 */
class StormThermalController(
    private val activity: Activity,
    private val scope: CoroutineScope,
    private val mainHandler: Handler,
    private val onTelemetryChanged: (level: Int, headroom: Float) -> Unit
) {
    private var thermalJob: Job? = null
    private var thermalListener: Any? = null
    private var thermalListenerRegistered = false

    var level: Int = 0
        private set

    var headroom: Float = Float.NaN
        private set

    fun updateSustainedPerformance(enable: Boolean) {
        try {
            val powerManager = activity.getSystemService(Context.POWER_SERVICE) as? PowerManager
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N && powerManager?.isSustainedPerformanceModeSupported == true) {
                activity.window.setSustainedPerformanceMode(enable)
                Log.info("[ThermalMonitor] Sustained Performance Mode set to $enable")
            }
        } catch (e: Exception) {
            Log.warning("[ThermalMonitor] Sustained Performance Mode error: ${e.message}")
        }
    }

    private fun applyThermalLevel(newLevel: Int, source: String) {
        val clamped = newLevel.coerceIn(0, 2)
        onTelemetryChanged(clamped, headroom)
        if (level == clamped) {
            return
        }
        level = clamped
        when (clamped) {
            2 -> {
                runCatching { NativeLibrary.setThermalLevel(2) }
                // Keep SustainedPerformanceMode ON during SEVERE to stabilize clocks and avoid thermal spikes
                updateSustainedPerformance(true)
                Log.info("[ThermalMonitor] Graduated thermal throttle: SEVERE ($source). Eco mode ON, sustained perf ON")
            }
            1 -> {
                runCatching { NativeLibrary.setThermalLevel(1) }
                updateSustainedPerformance(true)
                Log.info("[ThermalMonitor] Graduated thermal throttle: MODERATE ($source). Sustained perf ON")
            }
            else -> {
                runCatching { NativeLibrary.setThermalLevel(0) }
                val keepSustained = runCatching { BooleanSetting.ECO_THERMAL_MODE.getBoolean() }.getOrDefault(false)
                updateSustainedPerformance(keepSustained)
                Log.info("[ThermalMonitor] Thermal back-off: NORM ($source). Sustained perf=$keepSustained")
            }
        }
    }

    private fun handleThermalStatus(status: Int) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            val mappedLevel = when {
                status >= PowerManager.THERMAL_STATUS_SEVERE -> 2
                status == PowerManager.THERMAL_STATUS_MODERATE -> 1
                else -> 0
            }
            applyThermalLevel(mappedLevel, "PowerManager.status=$status")
        }
    }

    private fun readBatteryTemperatureTenthsC(): Int {
        return try {
            val batteryIntent = activity.registerReceiver(null, IntentFilter(Intent.ACTION_BATTERY_CHANGED))
            batteryIntent?.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, Int.MIN_VALUE) ?: Int.MIN_VALUE
        } catch (_: Exception) {
            Int.MIN_VALUE
        }
    }

    fun start() {
        val powerManager = activity.getSystemService(Context.POWER_SERVICE) as? PowerManager
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q && !thermalListenerRegistered && powerManager != null) {
            try {
                val listener = (thermalListener as? PowerManager.OnThermalStatusChangedListener)
                    ?: PowerManager.OnThermalStatusChangedListener { status ->
                        mainHandler.post { handleThermalStatus(status) }
                    }.also { thermalListener = it }
                powerManager.addThermalStatusListener(listener)
                thermalListenerRegistered = true
                handleThermalStatus(powerManager.currentThermalStatus)
                Log.info("[ThermalMonitor] Registered PowerManager OnThermalStatusChangedListener (API 29+)")
            } catch (e: Exception) {
                Log.warning("[ThermalMonitor] Failed to register PowerManager thermal listener: ${e.message}")
            }
        }

        thermalJob?.cancel()
        thermalJob = scope.launch {
            while (isActive) {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R && powerManager != null) {
                    headroom = runCatching { powerManager.getThermalHeadroom(10) }.getOrDefault(Float.NaN)
                    onTelemetryChanged(level, headroom)
                    if (!headroom.isNaN() && headroom > 0f) {
                        val osLevel = when {
                            powerManager.currentThermalStatus >= PowerManager.THERMAL_STATUS_SEVERE -> 2
                            powerManager.currentThermalStatus == PowerManager.THERMAL_STATUS_MODERATE -> 1
                            else -> 0
                        }
                        val predictiveLevel = when {
                            headroom >= 0.92f -> 2
                            headroom >= 0.80f -> 1
                            else -> 0
                        }
                        applyThermalLevel(maxOf(osLevel, predictiveLevel), "headroom=${"%.2f".format(headroom)}")
                    }
                } else if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
                    val tempTenths = readBatteryTemperatureTenthsC()
                    if (tempTenths != Int.MIN_VALUE) {
                        headroom = Float.NaN
                        val fallbackLevel = when {
                            tempTenths >= 440 -> 2 // >= 44.0 C SEVERE
                            tempTenths >= 410 -> 1 // >= 41.0 C MODERATE
                            tempTenths <= 395 -> 0 // <= 39.5 C hysteresis cool
                            else -> level
                        }
                        applyThermalLevel(fallbackLevel, "battery=${tempTenths / 10.0}C")
                    }
                }
                delay(5000L)
            }
        }
    }

    fun stop() {
        thermalJob?.cancel()
        thermalJob = null
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q && thermalListenerRegistered) {
            try {
                (thermalListener as? PowerManager.OnThermalStatusChangedListener)?.let {
                    (activity.getSystemService(Context.POWER_SERVICE) as? PowerManager)?.removeThermalStatusListener(it)
                }
            } catch (e: Exception) {
                Log.warning("[ThermalMonitor] Failed to remove PowerManager thermal listener: ${e.message}")
            } finally {
                thermalListenerRegistered = false
            }
        }
    }

    fun destroy() {
        stop()
        thermalListener = null
        level = 0
        headroom = Float.NaN
        onTelemetryChanged(0, Float.NaN)
    }
}
