// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.os.Handler
import android.os.Looper
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.YuzuApplication

object PowerStateUpdater {

    private var handler: Handler? = null
    private var runnable: Runnable? = null
    private const val UPDATE_INTERVAL_MS = 1000L
    @Volatile
    private var isStarted = false
    @Volatile
    private var isPaused = false

    @Synchronized
    fun start() {
        isPaused = false
        if (isStarted) {
            return
        }

        val context = YuzuApplication.appContext
        val h = handler ?: Handler(Looper.getMainLooper()).also { handler = it }
        val r = object : Runnable {
            override fun run() {
                if (!isStarted || isPaused) {
                    return
                }
                val info = PowerStateUtils.getBatteryInfo(context)
                if (NativeLibrary.isNativeLoaded) {
                    runCatching {
                        NativeLibrary.updatePowerState(info[0], info[1] == 1, info[2] == 1)
                    }
                }
                h.postDelayed(this, UPDATE_INTERVAL_MS)
            }
        }
        runnable = r
        isStarted = true
        h.post(r)
    }

    @Synchronized
    fun pause() {
        isPaused = true
        runnable?.let { handler?.removeCallbacks(it) }
    }

    @Synchronized
    fun resume() {
        if (!isStarted) {
            start()
            return
        }
        if (!isPaused) {
            return
        }
        isPaused = false
        runnable?.let { r ->
            handler?.removeCallbacks(r)
            handler?.post(r)
        }
    }

    @Synchronized
    fun stop() {
        isPaused = false
        if (!isStarted) {
            return
        }
        runnable?.let { handler?.removeCallbacks(it) }
        runnable = null
        isStarted = false
    }
}
