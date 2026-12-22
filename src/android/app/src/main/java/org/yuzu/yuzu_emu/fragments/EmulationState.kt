// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import android.view.Surface
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.utils.Log
import kotlin.coroutines.resume
import kotlin.or

/**
 * B-08: Emulation thread and surface lifecycle state machine extracted from EmulationFragment.
 */
internal class EmulationState(
    private val gamePath: String,
    private val programId: String = "",
    private val gameTitle: String = "",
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

    fun awaitStopBriefly(timeoutMs: Long = 1500L) {
        if (!::emulationThread.isInitialized) return
        if (Thread.currentThread() === emulationThread) return
        try {
            if (emulationThread.isAlive) {
                emulationThread.join(timeoutMs)
            }
        } catch (_: InterruptedException) {
            Thread.currentThread().interrupt()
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

    fun joinPreviousThreadIfNeeded() {
        val prev = synchronized(this) {
            if (::emulationThread.isInitialized) emulationThread else null
        }
        if (prev != null && prev !== Thread.currentThread()) {
            try {
                prev.join()
            } catch (e: InterruptedException) {
                Thread.currentThread().interrupt()
                Log.warning("[EmulationState] Interrupted joining emulation thread: ${e.message}")
            }
        }
    }

    @Synchronized
    fun startProgram(programIndex: Int) {
        emulationThread = Thread({
            Log.debug("[EmulationFragment] Starting emulation thread.")
            NativeLibrary.runWithMetadata(gamePath, programIndex, false, programId, gameTitle)
        }, "NativeEmulation")
        emulationThread.start()
    }

    @Synchronized
    fun changeProgram(programIndex: Int) {
        if (::emulationThread.isInitialized) {
            emulationThread.join()
        }
        startProgram(programIndex)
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
                    Log.debug("[EmulationFragment] Starting emulation thread.")
                    NativeLibrary.runWithMetadata(gamePath, programIndex, true, programId, gameTitle)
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
