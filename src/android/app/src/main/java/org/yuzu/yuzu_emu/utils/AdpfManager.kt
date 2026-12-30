// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.content.Context
import android.os.Build
import android.os.PerformanceHintManager
import android.os.Process
import org.yuzu.yuzu_emu.NativeLibrary
import kotlin.math.abs

/**
 * Android Dynamic Performance Framework (ADPF) manager.
 * Uses PerformanceHintManager HintSession (API 31+) with dynamic 30/60/120 Hz targets,
 * and Process.setThreadPriority fallback on API 26-30 (LEGACY / SDK27).
 */
object AdpfManager {
    private val sessionLock = Any()
    private var hintSession: Any? = null
    @Volatile
    private var currentTargetNanos: Long = 16_666_666L // Default 60 FPS target
    @Volatile
    private var isInitialized = false
    @Volatile
    private var lastTidCount = 0

    fun isSessionActive(): Boolean = isInitialized

    private fun snapTargetFps(rawFps: Float): Float {
        return when {
            rawFps >= 105f -> 120f
            rawFps >= 75f -> 90f
            rawFps >= 45f -> 60f
            else -> 30f
        }
    }

    private fun applyLegacyThreadPriorityBoost(tids: IntArray) {
        for (tid in tids) {
            if (tid <= 0) continue
            runCatching {
                Process.setThreadPriority(tid, Process.THREAD_PRIORITY_URGENT_DISPLAY)
            }.onFailure {
                runCatching { Process.setThreadPriority(tid, Process.THREAD_PRIORITY_DISPLAY) }
            }
        }
    }

    fun initSession(context: Context, targetFps: Float = 60f) {
        synchronized(sessionLock) {
            try {
                val tids = runCatching { NativeLibrary.getEmulationTids() }.getOrDefault(IntArray(0))
                if (tids.isEmpty()) {
                    Log.info("[ADPF] No emulation TIDs available yet, deferring session creation")
                    return
                }
                if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S) {
                    applyLegacyThreadPriorityBoost(tids)
                    lastTidCount = tids.size
                    isInitialized = true
                    Log.info("[ADPF] Applied API 26-30 Process.setThreadPriority boost for ${tids.size} threads")
                    return
                }
                closeLocked()
                val phm = context.getSystemService(PerformanceHintManager::class.java) ?: return
                val fps = snapTargetFps(targetFps.coerceIn(30f, 120f))
                val targetNanos = 1_000_000_000L / fps.toLong()
                currentTargetNanos = targetNanos
                val session = phm.createHintSession(tids, targetNanos)
                hintSession = session
                lastTidCount = tids.size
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
            if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S) return
            val session = hintSession as? PerformanceHintManager.Session ?: return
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
            if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S) return
            val session = hintSession as? PerformanceHintManager.Session ?: return
            try {
                val fps = snapTargetFps(targetFps.coerceIn(30f, 120f))
                val targetNanos = 1_000_000_000L / fps.toLong()
                if (abs(targetNanos - currentTargetNanos) < 200_000L) {
                    return
                }
                currentTargetNanos = targetNanos
                session.updateTargetWorkDuration(targetNanos)
            } catch (e: Exception) {
                Log.warning("[ADPF] Failed to update target work duration: ${e.message}")
            }
        }
    }

    fun close() {
        synchronized(sessionLock) {
            closeLocked()
        }
    }

    private fun closeLocked() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            try {
                (hintSession as? PerformanceHintManager.Session)?.close()
            } catch (e: Exception) {
                Log.warning("[ADPF] Failed to close HintSession: ${e.message}")
            } finally {
                hintSession = null
                isInitialized = false
                lastTidCount = 0
            }
        } else {
            hintSession = null
            isInitialized = false
            lastTidCount = 0
        }
    }
}
