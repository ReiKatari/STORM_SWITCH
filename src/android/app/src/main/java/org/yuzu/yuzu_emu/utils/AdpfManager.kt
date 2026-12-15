// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.content.Context
import android.os.Build
import android.os.PerformanceHintManager
import org.yuzu.yuzu_emu.NativeLibrary

/**
 * Android Dynamic Performance Framework (ADPF) manager.
 * Uses PerformanceHintManager HintSession (API 31+) to inform the Android OS scheduler
 * of CPU/GPU work targets for emulation and render threads.
 */
object AdpfManager {
    private val sessionLock = Any()
    private var hintSession: PerformanceHintManager.Session? = null
    @Volatile
    private var currentTargetNanos: Long = 16_666_666L // Default 60 FPS target
    @Volatile
    private var isInitialized = false

    fun isSessionActive(): Boolean = isInitialized

    fun initSession(context: Context, targetFps: Float = 60f) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S) {
            return
        }
        synchronized(sessionLock) {
            try {
                closeLocked()
                val phm = context.getSystemService(PerformanceHintManager::class.java) ?: return
                val tids = NativeLibrary.getEmulationTids()
                if (tids.isEmpty()) {
                    Log.info("[ADPF] No emulation TIDs available yet, deferring session creation")
                    return
                }
                val fps = targetFps.coerceIn(15f, 120f)
                val targetNanos = 1_000_000_000L / fps.toLong()
                currentTargetNanos = targetNanos
                val session = phm.createHintSession(tids, targetNanos)
                hintSession = session
                isInitialized = (session != null)
                if (session != null) {
                    Log.info("[ADPF] Created PerformanceHintManager HintSession for ${tids.size} threads (target: ${targetNanos}ns, $fps FPS)")
                } else {
                    Log.warning("[ADPF] PerformanceHintManager.createHintSession returned null")
                }
            } catch (e: Exception) {
                hintSession = null
                isInitialized = false
                Log.warning("[ADPF] Failed to create HintSession: ${e.message}")
            }
        }
    }

    fun reportActualWorkDuration(actualDurationNanos: Long) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S || !isInitialized || actualDurationNanos <= 0L) {
            return
        }
        synchronized(sessionLock) {
            val session = hintSession ?: return
            try {
                // Bound the reported duration to at most 4x target to prevent scheduler over-reaction
                val clamped = actualDurationNanos.coerceAtMost(currentTargetNanos * 4)
                session.reportActualWorkDuration(clamped)
            } catch (e: Exception) {
                Log.warning("[ADPF] Failed to report work duration: ${e.message}")
            }
        }
    }

    fun updateTargetFps(targetFps: Float) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S || !isInitialized) {
            return
        }
        synchronized(sessionLock) {
            val session = hintSession ?: return
            try {
                val fps = targetFps.coerceIn(15f, 120f)
                val targetNanos = 1_000_000_000L / fps.toLong()
                currentTargetNanos = targetNanos
                session.updateTargetWorkDuration(targetNanos)
            } catch (e: Exception) {
                Log.warning("[ADPF] Failed to update target work duration: ${e.message}")
            }
        }
    }

    fun close() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            synchronized(sessionLock) {
                closeLocked()
            }
        }
    }

    private fun closeLocked() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            try {
                hintSession?.close()
            } catch (e: Exception) {
                Log.warning("[ADPF] Failed to close HintSession: ${e.message}")
            } finally {
                hintSession = null
                isInitialized = false
            }
        }
    }
}
