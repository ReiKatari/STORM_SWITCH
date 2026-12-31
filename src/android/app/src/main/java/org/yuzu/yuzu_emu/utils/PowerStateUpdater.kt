// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.YuzuApplication

/**
 * Event-driven battery/power updater (replaces 1 Hz MainLooper polling).
 */
object PowerStateUpdater {
    @Volatile
    private var isStarted = false
    @Volatile
    private var isPaused = false
    @Volatile
    private var receiverRegistered = false

    private val batteryReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            if (!isStarted || isPaused) return
            pushBatteryInfo(context)
        }
    }

    private fun pushBatteryInfo(context: Context) {
        val info = PowerStateUtils.getBatteryInfo(context)
        if (NativeLibrary.isNativeLoaded) {
            runCatching {
                NativeLibrary.updatePowerState(info[0], info[1] == 1, info[2] == 1)
            }.onFailure { err ->
                Log.warning("[PowerStateUpdater] updatePowerState failed: ${err.message}")
            }
        }
    }

    private fun register(context: Context) {
        if (receiverRegistered) return
        runCatching {
            val filter = IntentFilter(Intent.ACTION_BATTERY_CHANGED)
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.TIRAMISU) {
                context.registerReceiver(batteryReceiver, filter, Context.RECEIVER_NOT_EXPORTED)
            } else {
                context.registerReceiver(batteryReceiver, filter)
            }
            receiverRegistered = true
        }.onFailure { err ->
            Log.warning("[PowerStateUpdater] registerReceiver failed: ${err.message}")
        }
    }

    private fun unregister(context: Context) {
        if (!receiverRegistered) return
        runCatching {
            context.unregisterReceiver(batteryReceiver)
        }.onFailure { err ->
            Log.warning("[PowerStateUpdater] unregisterReceiver failed: ${err.message}")
        }
        receiverRegistered = false
    }

    @Synchronized
    fun start() {
        isPaused = false
        val context = YuzuApplication.appContext
        isStarted = true
        register(context)
        pushBatteryInfo(context)
    }

    @Synchronized
    fun pause() {
        isPaused = true
        unregister(YuzuApplication.appContext)
    }

    @Synchronized
    fun resume() {
        if (!isStarted) {
            start()
            return
        }
        if (!isPaused) return
        isPaused = false
        val context = YuzuApplication.appContext
        register(context)
        pushBatteryInfo(context)
    }

    @Synchronized
    fun stop() {
        isPaused = false
        isStarted = false
        unregister(YuzuApplication.appContext)
    }
}
