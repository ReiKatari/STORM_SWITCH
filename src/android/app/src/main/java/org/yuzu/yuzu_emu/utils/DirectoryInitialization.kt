// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.os.Environment
import androidx.preference.PreferenceManager
import java.io.File
import java.io.IOException
import kotlinx.coroutines.CompletableDeferred
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.features.settings.model.ShortSetting
import org.yuzu.yuzu_emu.features.settings.model.Settings
import org.yuzu.yuzu_emu.overlay.model.OverlayControlData
import org.yuzu.yuzu_emu.overlay.model.OverlayControl
import org.yuzu.yuzu_emu.overlay.model.OverlayLayout
import org.yuzu.yuzu_emu.utils.PreferenceUtil.migratePreference

object DirectoryInitialization {
    private const val PREF_LEGACY_SHARED_STORAGE_MIGRATED_V1 = "legacy_shared_storage_migrated_v1"
    private val LEGACY_APP_FILES_REGEX = Regex(
        """(?:dev\.storm_switch(?:\.legacy|\.sdk27|\.debug|\.nightly|\.profile|\.relWithDebInfo)?|com\.miHoYo\.Yuanshen(?:\.debug|\.nightly|\.profile|\.relWithDebInfo)?)/files""",
        RegexOption.IGNORE_CASE
    )
    private val LEGACY_ANDROID_DATA_REGEX = Regex(
        """Android/data/(?:dev\.storm_switch(?:\.[A-Za-z0-9_]+)?|com\.miHoYo\.Yuanshen(?:\.[A-Za-z0-9_]+)?)""",
        RegexOption.IGNORE_CASE
    )

    fun isLegacyAppPrivatePath(path: String?): Boolean {
        if (path.isNullOrBlank()) return false
        val pkg = runCatching { YuzuApplication.appContext.packageName }.getOrDefault("")
        if (pkg.isNotEmpty() &&
            (path.contains("$pkg/files", ignoreCase = true) ||
                path.contains("Android/data/$pkg", ignoreCase = true))
        ) {
            return true
        }
        return LEGACY_APP_FILES_REGEX.containsMatchIn(path) ||
            LEGACY_ANDROID_DATA_REGEX.containsMatchIn(path)
    }

    private var userPath: String? = null
    @Volatile
    private var isInitializing: Boolean = false

    @Volatile
    var areDirectoriesReady: Boolean = false

    @Volatile
    private var sharedStorageInitialized = false

    private val readyDeferred = CompletableDeferred<Unit>()

    suspend fun awaitReady() {
        if (!areDirectoriesReady) {
            readyDeferred.await()
        }
    }

    internal fun markReadyFallback() {
        areDirectoriesReady = true
        readyDeferred.complete(Unit)
    }

    val rawUserPath: String?
        get() = userPath

    @Synchronized
    fun start() {
        if (!areDirectoriesReady && !isInitializing) {
            isInitializing = true
            try {
            initializeInternalStorage()
            try {
                NativeConfig.initializeGlobalConfig()
                val stormExternalDir = File(Environment.getExternalStorageDirectory(), "STORM SWITCH").canonicalPath
                val defaultNand = "$stormExternalDir/nand"
                val defaultSdmc = "$stormExternalDir/sdmc"
                var pathsUpdated = false
                val curNand = NativeConfig.getNandDir()
                if (curNand.isBlank() || isLegacyAppPrivatePath(curNand)) {
                    NativeConfig.setNandDir(defaultNand)
                    pathsUpdated = true
                }
                val curSdmc = NativeConfig.getSdmcDir()
                if (curSdmc.isBlank() || isLegacyAppPrivatePath(curSdmc)) {
                    NativeConfig.setSdmcDir(defaultSdmc)
                    pathsUpdated = true
                }
                val curSave = NativeConfig.getSaveDir()
                if (isLegacyAppPrivatePath(curSave)) {
                    NativeConfig.setSaveDir(defaultNand)
                    pathsUpdated = true
                }
                if (pathsUpdated) {
                    NativeConfig.saveGlobalConfig()
                }
            } catch (e: UnsatisfiedLinkError) {
                android.util.Log.e("STORM_SWITCH", "NativeConfig JNI unavailable: ${e.message}")
            } catch (e: Exception) {
                android.util.Log.e("STORM_SWITCH", "Failed NativeConfig.initializeGlobalConfig: ${e.message}")
            }
            migrateSettings()
            try {
                ThemeHelper.cacheThemeMode(IntSetting.THEME_MODE.getInt())
            } catch (e: UnsatisfiedLinkError) {
                android.util.Log.w("STORM_SWITCH", "ThemeMode JNI unavailable: ${e.message}")
            } catch (e: Exception) {
                android.util.Log.w("STORM_SWITCH", "Failed to cache theme mode: ${e.message}")
            }
            try {
                val rootExternal = File(Environment.getExternalStorageDirectory(), "STORM SWITCH")
                val prefs = PreferenceManager.getDefaultSharedPreferences(YuzuApplication.appContext)
                if (prefs.getBoolean(PREF_LEGACY_SHARED_STORAGE_MIGRATED_V1, false) &&
                    rootExternal.exists() && userPath == rootExternal.canonicalPath
                ) {
                    sharedStorageInitialized = true
                } else {
                    val internalBaseDir =
                        YuzuApplication.appContext.getExternalFilesDir(null) ?: YuzuApplication.appContext.filesDir
                    val needsLegacyMigration = internalBaseDir != null &&
                        internalBaseDir.exists() &&
                        internalBaseDir.canonicalPath != rootExternal.canonicalPath &&
                        (File(internalBaseDir, "keys").exists() ||
                            File(internalBaseDir, "config").exists() ||
                            File(internalBaseDir, "nand").exists())
                    if (rootExternal.exists() && userPath == rootExternal.canonicalPath && !needsLegacyMigration) {
                        sharedStorageInitialized = true
                    }
                }
            } catch (e: Exception) {
                android.util.Log.w("STORM_SWITCH", "Legacy shared storage check failed: ${e.message}")
            }
            areDirectoriesReady = true
            readyDeferred.complete(Unit)
            } finally {
                isInitializing = false
            }
        }
    }

    val userDirectory: String?
        get() {
            if (!areDirectoriesReady && !isInitializing) {
                start()
            }
            return userPath ?: (File(Environment.getExternalStorageDirectory(), "STORM SWITCH").canonicalPath)
        }

    @Synchronized
    fun initializeSharedStorage() {
        try {
            val rootExternal = File(Environment.getExternalStorageDirectory(), "STORM SWITCH")
            val prefs = PreferenceManager.getDefaultSharedPreferences(YuzuApplication.appContext)
            val alreadyMigrated = prefs.getBoolean(PREF_LEGACY_SHARED_STORAGE_MIGRATED_V1, false)
            if ((sharedStorageInitialized || alreadyMigrated) &&
                areDirectoriesReady && rootExternal.exists() && userPath == rootExternal.canonicalPath
            ) {
                sharedStorageInitialized = true
                return
            }
            if (rootExternal.exists() || rootExternal.mkdirs()) {
                val subdirs = arrayOf(
                    "config",
                    "config/custom",
                    "load",
                    "nand",
                    "nand/user/save",
                    "sdmc",
                    "cache",
                    "amiibo",
                    "cheats",
                    "gpu_drivers",
                    "crash_reports",
                    "screenshots",
                    "profiles",
                    "keys",
                    "lossless"
                )
                for (subdir in subdirs) {
                    File(rootExternal, subdir).mkdirs()
                }

                // Migrate files from internal storage if they were initialized there previously
                val internalBaseDir = YuzuApplication.appContext.getExternalFilesDir(null) ?: YuzuApplication.appContext.filesDir
                migrateDirectoryIfMissing(internalBaseDir, rootExternal)

                userPath = rootExternal.canonicalPath
                NativeLibrary.setAppDirectory(userPath!!)
                areDirectoriesReady = true
                readyDeferred.complete(Unit)
                NativeConfig.initializeGlobalConfig()
                org.yuzu.yuzu_emu.features.settings.utils.SettingsFile.sanitizePoisonedConfigs(YuzuApplication.appContext)
                GpuDriverHelper.checkAndAutoUpgradeStormDriver(YuzuApplication.appContext)

                val defaultNand = "${userPath}/nand"
                val defaultSdmc = "${userPath}/sdmc"
                var pathsUpdated = false
                val curNand = NativeConfig.getNandDir()
                if (curNand.isBlank() || isLegacyAppPrivatePath(curNand)) {
                    NativeConfig.setNandDir(defaultNand)
                    pathsUpdated = true
                }
                val curSdmc = NativeConfig.getSdmcDir()
                if (curSdmc.isBlank() || isLegacyAppPrivatePath(curSdmc)) {
                    NativeConfig.setSdmcDir(defaultSdmc)
                    pathsUpdated = true
                }
                val curSave = NativeConfig.getSaveDir()
                if (isLegacyAppPrivatePath(curSave)) {
                    NativeConfig.setSaveDir(defaultNand)
                    pathsUpdated = true
                }
                if (pathsUpdated) {
                    NativeConfig.saveGlobalConfig()
                }

                NativeLibrary.reloadProfiles()
                LosslessScalingHelper.invalidateCache()
                prefs.edit().putBoolean(PREF_LEGACY_SHARED_STORAGE_MIGRATED_V1, true).apply()
                sharedStorageInitialized = true
            }
        } catch (e: UnsatisfiedLinkError) {
            android.util.Log.e("STORM_SWITCH", "JNI unavailable in initializeSharedStorage: ${e.message}")
        } catch (e: Exception) {
            android.util.Log.e("STORM_SWITCH", "Failed to initializeSharedStorage: ${e.message}")
        }
    }

    private fun migrateDirectoryIfMissing(sourceDir: File, targetDir: File) {
        try {
            if (!sourceDir.exists() || sourceDir.canonicalPath == targetDir.canonicalPath) {
                return
            }
            val subdirs = listOf("keys", "config", "load", "nand", "sdmc", "amiibo", "cheats", "gpu_drivers", "profiles")
            for (sub in subdirs) {
                val srcSub = File(sourceDir, sub)
                val dstSub = File(targetDir, sub)
                if (srcSub.exists() && srcSub.isDirectory) {
                    dstSub.mkdirs()
                    srcSub.listFiles()?.forEach { file ->
                        val targetFile = File(dstSub, file.name)
                        if (!targetFile.exists()) {
                            try {
                                if (file.isDirectory) {
                                    file.copyRecursively(targetFile, overwrite = false)
                                } else {
                                    file.copyTo(targetFile, overwrite = false)
                                }
                            } catch (e: Exception) {
                                android.util.Log.w("STORM_SWITCH", "Failed migrating ${file.name}: ${e.message}")
                            }
                        }
                    }
                }
            }
            if (isLegacyAppPrivatePath(sourceDir.canonicalPath)) {
                try {
                    sourceDir.deleteRecursively()
                } catch (e: Exception) {
                    android.util.Log.w("STORM_SWITCH", "Failed cleanup of legacy dir: ${e.message}")
                }
            }
        } catch (e: Exception) {
            android.util.Log.w("STORM_SWITCH", "migrateDirectoryIfMissing failed: ${e.message}")
        }
    }

    private fun initializeInternalStorage() {
        val stormExternalDir = File(Environment.getExternalStorageDirectory(), "STORM SWITCH")
        try {
            if (!stormExternalDir.exists()) {
                stormExternalDir.mkdirs()
            }
            val subdirs = arrayOf(
                "config",
                "config/custom",
                "load",
                "nand",
                "nand/user/save",
                "sdmc",
                "cache",
                "amiibo",
                "cheats",
                "gpu_drivers",
                "crash_reports",
                "screenshots",
                "profiles",
                "keys",
                "lossless"
            )
            for (subdir in subdirs) {
                File(stormExternalDir, subdir).mkdirs()
            }
        } catch (e: Exception) {
            android.util.Log.e("STORM_SWITCH", "Failed to initialize /sdcard/STORM SWITCH/: ${e.message}")
        }

        userPath = stormExternalDir.canonicalPath
        NativeLibrary.setAppDirectory(userPath!!)
    }

    private fun migrateSettings() {
        val preferences = PreferenceManager.getDefaultSharedPreferences(YuzuApplication.appContext)
        var saveConfig = false
        val theme = preferences.migratePreference<Int>(Settings.PREF_THEME)
        if (theme != null) {
            IntSetting.THEME.setInt(theme)
            saveConfig = true
        }

        val themeMode = preferences.migratePreference<Int>(Settings.PREF_THEME_MODE)
        if (themeMode != null) {
            IntSetting.THEME_MODE.setInt(themeMode)
            saveConfig = true
        }

        val staticThemeColor = preferences.migratePreference<Int>(Settings.PREF_STATIC_THEME_COLOR)
        if (staticThemeColor != null) {
            IntSetting.STATIC_THEME_COLOR.setInt(staticThemeColor)
            saveConfig = true
        }

        if (BooleanSetting.BLACK_BACKGROUNDS.getBoolean()) {
            BooleanSetting.BLACK_BACKGROUNDS.setBoolean(false)
            saveConfig = true
        }

        val joystickRelCenter =
            preferences.migratePreference<Boolean>(Settings.PREF_MENU_SETTINGS_JOYSTICK_REL_CENTER)
        if (joystickRelCenter != null) {
            BooleanSetting.JOYSTICK_REL_CENTER.setBoolean(joystickRelCenter)
            saveConfig = true
        }

        val dpadSlide =
            preferences.migratePreference<Boolean>(Settings.PREF_MENU_SETTINGS_DPAD_SLIDE)
        if (dpadSlide != null) {
            BooleanSetting.DPAD_SLIDE.setBoolean(dpadSlide)
            saveConfig = true
        }

        val hapticFeedback =
            preferences.migratePreference<Boolean>(Settings.PREF_MENU_SETTINGS_HAPTICS)
        if (hapticFeedback != null) {
            BooleanSetting.HAPTIC_FEEDBACK.setBoolean(hapticFeedback)
            saveConfig = true
        }

        val hasMigratedDefaultLocale = preferences.getBoolean("migrated_system_locale_default_18411", false)
        if (!hasMigratedDefaultLocale) {
            if (preferences.getBoolean("migrated_system_locale_language_850", false)) {
                IntSetting.LANGUAGE_INDEX.reset()
                IntSetting.REGION_INDEX.reset()
                saveConfig = true
            }
            preferences.edit()
                .putBoolean("migrated_system_locale_default_18411", true)
                .apply()
        }



        val showPerformanceOverlay =
            preferences.migratePreference<Boolean>(Settings.PREF_MENU_SETTINGS_SHOW_FPS)
        if (showPerformanceOverlay != null) {
            BooleanSetting.SHOW_PERFORMANCE_OVERLAY.setBoolean(showPerformanceOverlay)
            saveConfig = true
        }

        val showInputOverlay =
            preferences.migratePreference<Boolean>(Settings.PREF_MENU_SETTINGS_SHOW_OVERLAY)
        if (showInputOverlay != null) {
            BooleanSetting.SHOW_INPUT_OVERLAY.setBoolean(showInputOverlay)
            saveConfig = true
        }

        val overlayOpacity = preferences.migratePreference<Int>(Settings.PREF_CONTROL_OPACITY)
        if (overlayOpacity != null) {
            IntSetting.OVERLAY_OPACITY.setInt(overlayOpacity)
            saveConfig = true
        }

        val overlayScale = preferences.migratePreference<Int>(Settings.PREF_CONTROL_SCALE)
        if (overlayScale != null) {
            IntSetting.OVERLAY_SCALE.setInt(overlayScale)
            saveConfig = true
        }

        var setOverlayData = false
        val overlayControlData = NativeConfig.getOverlayControlData()
        if (overlayControlData.isEmpty()) {
            val overlayControlDataMap =
                NativeConfig.getOverlayControlData().associateBy { it.id }.toMutableMap()
            for (button in Settings.overlayPreferences) {
                val buttonId = convertButtonId(button)
                var buttonEnabled = preferences.migratePreference<Boolean>(button)
                if (buttonEnabled == null) {
                    buttonEnabled = OverlayControl.map[buttonId]?.defaultVisibility == true
                }

                var landscapeXPosition = preferences.migratePreference<Float>(
                    "$button-X${Settings.PREF_LANDSCAPE_SUFFIX}"
                )?.toDouble()
                var landscapeYPosition = preferences.migratePreference<Float>(
                    "$button-Y${Settings.PREF_LANDSCAPE_SUFFIX}"
                )?.toDouble()
                if (landscapeXPosition == null || landscapeYPosition == null) {
                    val landscapePosition = OverlayControl.map[buttonId]
                        ?.getDefaultPositionForLayout(OverlayLayout.Landscape) ?: Pair(0.0, 0.0)
                    landscapeXPosition = landscapePosition.first
                    landscapeYPosition = landscapePosition.second
                }

                var portraitXPosition = preferences.migratePreference<Float>(
                    "$button-X${Settings.PREF_PORTRAIT_SUFFIX}"
                )?.toDouble()
                var portraitYPosition = preferences.migratePreference<Float>(
                    "$button-Y${Settings.PREF_PORTRAIT_SUFFIX}"
                )?.toDouble()
                if (portraitXPosition == null || portraitYPosition == null) {
                    val portraitPosition = OverlayControl.map[buttonId]
                        ?.getDefaultPositionForLayout(OverlayLayout.Portrait) ?: Pair(0.0, 0.0)
                    portraitXPosition = portraitPosition.first
                    portraitYPosition = portraitPosition.second
                }

                var foldableXPosition = preferences.migratePreference<Float>(
                    "$button-X${Settings.PREF_FOLDABLE_SUFFIX}"
                )?.toDouble()
                var foldableYPosition = preferences.migratePreference<Float>(
                    "$button-Y${Settings.PREF_FOLDABLE_SUFFIX}"
                )?.toDouble()
                if (foldableXPosition == null || foldableYPosition == null) {
                    val foldablePosition = OverlayControl.map[buttonId]
                        ?.getDefaultPositionForLayout(OverlayLayout.Foldable) ?: Pair(0.0, 0.0)
                    foldableXPosition = foldablePosition.first
                    foldableYPosition = foldablePosition.second
                }

                val controlData = OverlayControlData(
                    buttonId,
                    buttonEnabled,
                    Pair(landscapeXPosition, landscapeYPosition),
                    Pair(portraitXPosition, portraitYPosition),
                    Pair(foldableXPosition, foldableYPosition),
                    OverlayControl.map[buttonId]?.defaultIndividualScaleResource ?: 1.0f
                )
                overlayControlDataMap[buttonId] = controlData
                setOverlayData = true
            }

            if (setOverlayData) {
                NativeConfig.setOverlayControlData(
                    overlayControlDataMap.map { it.value }.toTypedArray()
                )
                saveConfig = true
            }
        }

        if (saveConfig) {
            NativeConfig.saveGlobalConfig()
        }
    }

    private fun convertButtonId(buttonId: String): String =
        when (buttonId) {
            Settings.PREF_BUTTON_A -> OverlayControl.BUTTON_A.id
            Settings.PREF_BUTTON_B -> OverlayControl.BUTTON_B.id
            Settings.PREF_BUTTON_X -> OverlayControl.BUTTON_X.id
            Settings.PREF_BUTTON_Y -> OverlayControl.BUTTON_Y.id
            Settings.PREF_BUTTON_L -> OverlayControl.BUTTON_L.id
            Settings.PREF_BUTTON_R -> OverlayControl.BUTTON_R.id
            Settings.PREF_BUTTON_ZL -> OverlayControl.BUTTON_ZL.id
            Settings.PREF_BUTTON_ZR -> OverlayControl.BUTTON_ZR.id
            Settings.PREF_BUTTON_PLUS -> OverlayControl.BUTTON_PLUS.id
            Settings.PREF_BUTTON_MINUS -> OverlayControl.BUTTON_MINUS.id
            Settings.PREF_BUTTON_DPAD -> OverlayControl.COMBINED_DPAD.id
            Settings.PREF_STICK_L -> OverlayControl.STICK_L.id
            Settings.PREF_STICK_R -> OverlayControl.STICK_R.id
            Settings.PREF_BUTTON_HOME -> OverlayControl.BUTTON_HOME.id
            Settings.PREF_BUTTON_SCREENSHOT -> OverlayControl.BUTTON_CAPTURE.id
            Settings.PREF_BUTTON_STICK_L -> OverlayControl.BUTTON_STICK_L.id
            Settings.PREF_BUTTON_STICK_R -> OverlayControl.BUTTON_STICK_R.id
            else -> ""
        }
}
