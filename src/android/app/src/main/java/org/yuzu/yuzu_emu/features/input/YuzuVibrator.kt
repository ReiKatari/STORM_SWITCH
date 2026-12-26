// SPDX-FileCopyrightText: 2024 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package org.yuzu.yuzu_emu.features.input

import android.content.Context
import android.os.Build
import android.os.CombinedVibration
import android.os.SystemClock
import android.os.VibrationEffect
import android.os.Vibrator
import android.os.VibratorManager
import android.view.InputDevice
import androidx.annotation.Keep
import androidx.annotation.RequiresApi
import org.yuzu.yuzu_emu.YuzuApplication
import kotlin.math.abs

@Keep
@Suppress("DEPRECATION")
interface YuzuVibrator {
    fun supportsVibration(): Boolean

    fun vibrate(intensity: Float)

    companion object {
        private const val MIN_RUMBLE_INTERVAL_MS = 35L
        private const val MIN_INTENSITY_DELTA = 0.08f

        fun getControllerVibrator(device: InputDevice): YuzuVibrator =
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                YuzuVibratorManager(device.vibratorManager)
            } else {
                YuzuVibratorManagerCompat(device.vibrator)
            }

        fun getSystemVibrator(): YuzuVibrator =
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                val vibratorManager = YuzuApplication.appContext
                    .getSystemService(Context.VIBRATOR_MANAGER_SERVICE) as VibratorManager
                YuzuVibratorManager(vibratorManager)
            } else {
                val vibrator = YuzuApplication.appContext
                    .getSystemService(Context.VIBRATOR_SERVICE) as Vibrator
                YuzuVibratorManagerCompat(vibrator)
            }

        fun getVibrationEffect(intensity: Float): VibrationEffect? {
            if (intensity > 0f) {
                return VibrationEffect.createOneShot(
                    50,
                    (255.0 * intensity).toInt().coerceIn(1, 255)
                )
            }
            return null
        }

        internal fun shouldEmit(
            nowMs: Long,
            lastMs: Long,
            intensity: Float,
            lastIntensity: Float
        ): Boolean {
            if (intensity <= 0f) {
                return lastIntensity > 0f
            }
            if (nowMs - lastMs >= MIN_RUMBLE_INTERVAL_MS) {
                return true
            }
            return abs(intensity - lastIntensity) >= MIN_INTENSITY_DELTA
        }
    }
}

@RequiresApi(Build.VERSION_CODES.S)
class YuzuVibratorManager(private val vibratorManager: VibratorManager) : YuzuVibrator {
    @Volatile
    private var lastVibrateMs: Long = 0L

    @Volatile
    private var lastIntensity: Float = 0f

    override fun supportsVibration(): Boolean {
        return try {
            vibratorManager.vibratorIds.isNotEmpty()
        } catch (_: Throwable) {
            false
        }
    }

    override fun vibrate(intensity: Float) {
        val clamped = intensity.coerceIn(0f, 1f)
        val nowMs = SystemClock.elapsedRealtime()
        if (!YuzuVibrator.shouldEmit(nowMs, lastVibrateMs, clamped, lastIntensity)) {
            return
        }
        lastVibrateMs = nowMs
        lastIntensity = clamped
        try {
            if (clamped <= 0f) {
                vibratorManager.cancel()
                return
            }
            val vibration = YuzuVibrator.getVibrationEffect(clamped) ?: return
            vibratorManager.vibrate(CombinedVibration.createParallel(vibration))
        } catch (_: Throwable) {
            // Prevent faulty Bluetooth HID vibrator drivers from stalling InputFlinger or crashing.
        }
    }
}

class YuzuVibratorManagerCompat(private val vibrator: Vibrator) : YuzuVibrator {
    @Volatile
    private var lastVibrateMs: Long = 0L

    @Volatile
    private var lastIntensity: Float = 0f

    override fun supportsVibration(): Boolean {
        return try {
            vibrator.hasVibrator()
        } catch (_: Throwable) {
            false
        }
    }

    override fun vibrate(intensity: Float) {
        val clamped = intensity.coerceIn(0f, 1f)
        val nowMs = SystemClock.elapsedRealtime()
        if (!YuzuVibrator.shouldEmit(nowMs, lastVibrateMs, clamped, lastIntensity)) {
            return
        }
        lastVibrateMs = nowMs
        lastIntensity = clamped
        try {
            if (clamped <= 0f) {
                vibrator.cancel()
                return
            }
            val vibration = YuzuVibrator.getVibrationEffect(clamped) ?: return
            vibrator.vibrate(vibration)
        } catch (_: Throwable) {
            // Prevent faulty Bluetooth HID vibrator drivers from stalling InputFlinger or crashing.
        }
    }
}
