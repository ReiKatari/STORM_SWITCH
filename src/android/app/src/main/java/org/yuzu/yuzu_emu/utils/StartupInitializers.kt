// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.content.Context
import androidx.preference.PreferenceManager
import androidx.startup.Initializer
import org.yuzu.yuzu_emu.BuildConfig
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.features.input.NativeInput
import org.yuzu.yuzu_emu.model.GameFixSessionState

/**
 * B-02: Jetpack App Startup lazy initializer for core storage, global config, and native
 * runtime initialization. Invoked off the main thread on Dispatchers.IO behind SplashScreen API.
 */
class CoreRuntimeInitializer : Initializer<Unit> {
    override fun create(context: Context) {
        try {
            DirectoryInitialization.start()
        } catch (e: UnsatisfiedLinkError) {
            DirectoryInitialization.markReadyFallback()
            CrashHandler.logError(context, "CoreRuntimeInitializer", e)
        } catch (e: Exception) {
            DirectoryInitialization.markReadyFallback()
            CrashHandler.logError(context, "CoreRuntimeInitializer", e)
        }
    }

    override fun dependencies(): List<Class<out Initializer<*>>> = emptyList()
}

/**
 * B-02: Jetpack App Startup lazy initializer for secondary services that do not need to block
 * the first frame or SplashScreen dismissal (playtime, input scan, notification channels,
 * power state monitor, GPU driver setup, B-01 pipeline cache validation, and device info logs).
 */
class PostStartupServicesInitializer : Initializer<Unit> {
    override fun create(context: Context) {
        val appContext = context.applicationContext
        try {
            try {
                org.yuzu.yuzu_emu.features.settings.utils.SettingsFile.sanitizePoisonedConfigs(appContext)
            } catch (e: Exception) {
                CrashHandler.logError(appContext, "SettingsFile.sanitizePoisonedConfigs", e)
            }

            try {
                GpuDriverHelper.checkAndAutoUpgradeStormDriver(appContext)
            } catch (e: Exception) {
                CrashHandler.logError(appContext, "GpuDriverHelper.checkAndAutoUpgradeStormDriver", e)
            }

            try {
                StormHardwareCalibrator.autoCalibrate(appContext)
            } catch (e: Exception) {
                CrashHandler.logError(appContext, "StormHardwareCalibrator.autoCalibrate", e)
            }

            try {
                NativeLibrary.initializeSystem(false)
            } catch (e: UnsatisfiedLinkError) {
                CrashHandler.logError(appContext, "NativeLibrary.initializeSystem", e)
            } catch (e: Exception) {
                CrashHandler.logError(appContext, "NativeLibrary.initializeSystem", e)
            }

            try {
                NativeLibrary.reloadProfiles()
            } catch (e: UnsatisfiedLinkError) {
                CrashHandler.logError(appContext, "NativeLibrary.reloadProfiles", e)
            } catch (e: Exception) {
                CrashHandler.logError(appContext, "NativeLibrary.reloadProfiles", e)
            }

            try {
                LosslessScalingHelper.invalidateCache()
            } catch (e: Exception) {
                CrashHandler.logError(appContext, "LosslessScalingHelper.invalidateCache", e)
            }

            try {
                NativeLibrary.playTimeManagerInit()
            } catch (e: UnsatisfiedLinkError) {
                CrashHandler.logError(appContext, "NativeLibrary.playTimeManagerInit", e)
            } catch (e: Exception) {
                CrashHandler.logError(appContext, "NativeLibrary.playTimeManagerInit", e)
            }

            try {
                NativeInput.reloadInputDevices()
            } catch (e: UnsatisfiedLinkError) {
                CrashHandler.logError(appContext, "NativeInput.reloadInputDevices", e)
            } catch (e: Exception) {
                CrashHandler.logError(appContext, "NativeInput.reloadInputDevices", e)
            }

            try {
                (appContext as? YuzuApplication)?.createNotificationChannels()
            } catch (e: Exception) {
                CrashHandler.logError(appContext, "createNotificationChannels", e)
            }

            // P0-RED-07: PowerStateUpdater is started/resumed exclusively by YuzuApplication
            // onActivityStarted() when an activity enters the foreground, avoiding background 1 Hz drain.

            try {
                GameFixSessionState.cleanupAllTemporaryFixes()
            } catch (e: Exception) {
                Log.error("[PostStartupServicesInitializer] cleanupAllTemporaryFixes error: ${e.message}")
            }

            try {
                GpuDriverHelper.initializeFreedrenoConfigEarly()
                GpuDriverHelper.initializeDriverParameters()
            } catch (e: UnsatisfiedLinkError) {
                Log.error("[PostStartupServicesInitializer] GpuDriverHelper JNI error: ${e.message}")
            } catch (e: Exception) {
                Log.error("[PostStartupServicesInitializer] GpuDriverHelper async init error: ${e.message}")
            }

            try {
                // B-01: Never wipe transferable guest vulkan.bin shader caches on APK updates.
                // Only validate driver pipeline cache headers (CACHE_VERSION / UUID) and
                // prune incompatible vulkan_pipelines.bin files when APK version changes.
                val prefs = PreferenceManager.getDefaultSharedPreferences(appContext)
                val prefVersionKey = "storm_last_apk_version_code"
                val currentVersionCode = BuildConfig.VERSION_CODE
                if (prefs.getInt(prefVersionKey, -1) != currentVersionCode) {
                    GpuDriverHelper.validateAndPruneDriverPipelineCaches(appContext)
                    prefs.edit().putInt(prefVersionKey, currentVersionCode).apply()
                }
            } catch (e: Exception) {
                Log.error("[PostStartupServicesInitializer] APK upgrade pipeline cache validation error: ${e.message}")
            }
        } finally {
            YuzuApplication.driverInitDeferred.complete(Unit)
        }

        // Non-critical diagnostic logging runs last after driverInitDeferred is already unblocked.
        try {
            NativeLibrary.logDeviceInfo()
        } catch (e: UnsatisfiedLinkError) {
            CrashHandler.logError(appContext, "NativeLibrary.logDeviceInfo", e)
        } catch (e: Exception) {
            CrashHandler.logError(appContext, "NativeLibrary.logDeviceInfo", e)
        }

        try {
            Log.logDeviceInfo()
        } catch (e: UnsatisfiedLinkError) {
            CrashHandler.logError(appContext, "Log.logDeviceInfo", e)
        } catch (e: Exception) {
            CrashHandler.logError(appContext, "Log.logDeviceInfo", e)
        }
    }

    override fun dependencies(): List<Class<out Initializer<*>>> =
        listOf(CoreRuntimeInitializer::class.java)
}
