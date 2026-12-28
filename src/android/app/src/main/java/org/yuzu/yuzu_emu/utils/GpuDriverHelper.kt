// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package org.yuzu.yuzu_emu.utils

import android.content.Context
import android.graphics.SurfaceTexture
import android.net.Uri
import android.os.Build
import android.view.Surface
import java.io.File
import java.io.IOException
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.features.settings.model.StringSetting
import org.yuzu.yuzu_emu.model.Game

object GpuDriverHelper {
    internal const val META_JSON_FILENAME = "meta.json"
    internal const val ACTIVE_DRIVER_MARKER = "active_driver_zip.txt"
    const val PREF_USER_EXPLICIT_SYSTEM_DRIVER = "storm_user_explicit_system_driver"
    internal val driverLock = Any()

    @Volatile
    var activeGameProgramId: String = ""

    @Volatile
    var activeGameTitle: String = ""

    @Volatile
    internal var lastNativeDriverInitSignature: String? = null
    private var fileRedirectionPath: String? = null

    @Volatile
    private var cachedGpuModel: String? = null

    @Volatile
    private var cachedSystemDriverInfo: Array<String>? = null

    private val gpuProbeLock = Any()

    var driverInstallationPath: String? = null
        get() {
            if (field == null) {
                try {
                    field = YuzuApplication.appContext.filesDir.canonicalPath + "/gpu_driver/"
                } catch (e: IOException) {
                    Log.warning("[GpuDriverHelper] Failed resolving driverInstallationPath: ${e.message}")
                } catch (e: IllegalStateException) {
                    Log.warning("[GpuDriverHelper] AppContext unavailable for driverInstallationPath: ${e.message}")
                }
            }
            return field
        }

    internal var hookLibPath: String? = null
        get() {
            if (field == null) {
                try {
                    field = YuzuApplication.appContext.applicationInfo.nativeLibraryDir + "/"
                } catch (e: IllegalStateException) {
                    Log.warning("[GpuDriverHelper] AppContext unavailable for hookLibPath: ${e.message}")
                }
            }
            return field
        }

    val driverStoragePath
        get() = (DirectoryInitialization.userDirectory ?: YuzuApplication.appContext.filesDir.absolutePath) + "/gpu_drivers/"

    internal fun readSelectedDriverPath(): String {
        return try {
            StringSetting.DRIVER_PATH.getString()
        } catch (e: Exception) {
            Log.warning("[GpuDriverHelper] Failed reading DRIVER_PATH setting: ${e.message}")
            ""
        }
    }

    internal fun wipeDriverInstallDir() {
        try {
            driverInstallationPath?.let { path ->
                val dir = File(path)
                if (dir.exists()) {
                    dir.deleteRecursively()
                }
                dir.mkdirs()
            }
        } catch (e: SecurityException) {
            Log.warning("[GpuDriverHelper] Failed wiping driver install dir: ${e.message}")
        }
    }

    private fun safeGetGpuModel(): String {
        return getGpuModel(hookLibPath = hookLibPath) ?: ""
    }

    private fun writeDrircFiles(dir: File, configBytes: ByteArray) {
        if (!dir.exists()) dir.mkdirs()
        File(dir, "drirc.xml").writeBytes(configBytes)
        File(dir, "drirc").writeBytes(configBytes)
        File(dir, "00-storm.conf").writeBytes(configBytes)
        File(dir, "drirc.conf").writeBytes(configBytes)
    }

    fun initializeFreedrenoConfigEarly() {
        NativeFreedrenoConfig.setFreedrenoBasePath(YuzuApplication.appContext.cacheDir.absolutePath)
        NativeFreedrenoConfig.initializeFreedrenoConfig()
        NativeFreedrenoConfig.reloadFreedrenoConfig()
    }

    fun isMaliGpu(): Boolean {
        if (File("/dev/kgsl-3d0").exists() || File("/sys/class/kgsl/kgsl-3d0/gpu_model").exists()) {
            return false
        }
        if (File("/dev/mali0").exists() || File("/dev/panfrost").exists() || File("/dev/panthor").exists()) {
            return true
        }
        val model = safeGetGpuModel().lowercase()
        return model.contains("mali") || model.contains("immortalis")
    }

    fun isXclipseGpu(): Boolean {
        val model = safeGetGpuModel().lowercase()
        if (model.contains("xclipse")) {
            return true
        }
        val hw = (Build.HARDWARE + " " + Build.BOARD + " " + (if (Build.VERSION.SDK_INT >= 31) Build.SOC_MODEL else "")).lowercase()
        return hw.contains("s5e9955") || hw.contains("s5e9945") || hw.contains("s5e9925") ||
            hw.contains("s5e8855") || hw.contains("s5e8845") || hw.contains("xclipse")
    }

    private fun isStormDriverVersionAtLeast(minMajor: Int): Boolean {
        val meta = installedCustomDriverData
        val name = meta.name ?: ""
        val ver = meta.version ?: ""
        val isStorm = name.contains("STORM", ignoreCase = true) || ver.contains("STORM", ignoreCase = true)
        if (!isStorm) return false
        val regex = Regex("""\d+(\.\d+)*""")
        val verNum = regex.find(ver)?.value ?: regex.find(name)?.value ?: "0"
        val major = verNum.split(".").firstOrNull()?.toIntOrNull() ?: 0
        return major >= minMajor
    }

    fun isStormDriver8OrNewer(): Boolean = isStormDriverVersionAtLeast(8)

    fun isStormDriver10OrNewer(): Boolean = isStormDriverVersionAtLeast(10)

    fun isStormDriver12OrNewer(): Boolean = isStormDriverVersionAtLeast(12)

    fun isStormDriver13OrNewer(): Boolean = isStormDriverVersionAtLeast(13)

    private fun isModernTurnip26OrNewer(metadata: GpuDriverMetadata): Boolean {
        if (isStormDriver13OrNewer()) {
            return true
        }
        val combinedMeta = "${metadata.name ?: ""} ${metadata.description ?: ""} ${metadata.packageVersion ?: ""} ${metadata.version ?: ""}"
        val modernMesaRegex = Regex("(?:^|[^0-9])(2[6-9]|[3-9][0-9])\\.\\d+")
        val modernMrPurpleRegex = Regex("(?i)(?:^|[^a-z0-9])T(?:2[6-9]|[3-9][0-9])")
        return modernMesaRegex.containsMatchIn(combinedMeta) ||
            modernMrPurpleRegex.containsMatchIn(combinedMeta)
    }

    fun isAdreno8xx(): Boolean {
        val soc = if (Build.VERSION.SDK_INT >= 31) Build.SOC_MODEL else ""
        if (soc.contains("7635", ignoreCase = true) || Build.HARDWARE.contains("volcano", ignoreCase = true)) {
            return false // Snapdragon 7s Gen 3 (Adreno 810) uses A7xx ISA/driver family
        }
        if (Build.MODEL.contains("S931", ignoreCase = true) ||
            Build.MODEL.contains("S936", ignoreCase = true) ||
            Build.MODEL.contains("S938", ignoreCase = true) ||
            Build.HARDWARE.contains("sun", ignoreCase = true) ||
            Build.HARDWARE.contains("pakala", ignoreCase = true) ||
            Build.BOARD.contains("sun", ignoreCase = true) ||
            Build.DEVICE.contains("sun", ignoreCase = true) ||
            Build.PRODUCT.contains("sun", ignoreCase = true) ||
            soc.contains("8850", ignoreCase = true) ||
            soc.contains("8835", ignoreCase = true) ||
            soc.contains("8750", ignoreCase = true) ||
            soc.contains("8735", ignoreCase = true)
        ) {
            return true
        }
        val model = safeGetGpuModel()
        if (model.contains("810")) {
            return false
        }
        if (model.contains("840") || model.contains("850") || model.contains("830") || model.contains("825") ||
            model.contains("Adreno (TM) 8", ignoreCase = true) || model.contains("Adreno 8", ignoreCase = true)
        ) {
            return true
        }
        return false
    }

    /**
     * Detects Snapdragon 8 Elite Gen 5+ (SM8850 / SM8835 - Adreno 840 / 850+).
     */
    fun isAdreno840OrNewer(): Boolean {
        val soc = if (Build.VERSION.SDK_INT >= 31) Build.SOC_MODEL else ""
        if (soc.contains("SM8850", ignoreCase = true) ||
            soc.contains("SM8845", ignoreCase = true) ||
            soc.contains("SM8835", ignoreCase = true) ||
            soc.equals("8850", ignoreCase = true) ||
            Build.HARDWARE.contains("canoe", ignoreCase = true)
        ) {
            return true
        }
        val model = safeGetGpuModel()
        if (model.contains("840") || model.contains("850") ||
            model.contains("Adreno (TM) 84", ignoreCase = true) || model.contains("Adreno 84", ignoreCase = true) ||
            model.contains("Adreno (TM) 85", ignoreCase = true) || model.contains("Adreno 85", ignoreCase = true) ||
            model.contains("Adreno (TM) 9", ignoreCase = true) || model.contains("Adreno 9", ignoreCase = true)
        ) {
            return true
        }
        return false
    }

    fun isTurnipMetadata(metadata: GpuDriverMetadata): Boolean {
        val libName = metadata.libraryName ?: ""
        val vendor = metadata.vendor ?: ""
        val name = metadata.name ?: ""
        val driverVersion = metadata.version ?: ""
        return vendor.contains("Freedreno", ignoreCase = true) ||
            vendor.contains("Mesa", ignoreCase = true) ||
            name.contains("Turnip", ignoreCase = true) ||
            name.contains("STORM", ignoreCase = true) ||
            name.contains("MrPurple", ignoreCase = true) ||
            driverVersion.contains("Turnip", ignoreCase = true) ||
            libName.contains("freedreno", ignoreCase = true) ||
            libName.contains("adreno", ignoreCase = true) ||
            libName.contains("purple", ignoreCase = true)
    }

    fun isTurnipDriverActive(): Boolean {
        val metadata = installedCustomDriverData
        if (metadata.libraryName.isNullOrEmpty()) {
            return false
        }
        return isTurnipMetadata(metadata)
    }

    fun isMalisx2Metadata(metadata: GpuDriverMetadata): Boolean {
        val libName = metadata.libraryName ?: ""
        val name = metadata.name ?: ""
        val vendor = metadata.vendor ?: ""
        return libName.contains("malisx2", ignoreCase = true) ||
            name.contains("malisx2", ignoreCase = true) ||
            vendor.contains("malisx2", ignoreCase = true)
    }

    fun isPanVkMetadata(metadata: GpuDriverMetadata): Boolean {
        if (isMalisx2Metadata(metadata)) return false
        val libName = metadata.libraryName ?: ""
        val name = metadata.name ?: ""
        return libName.contains("panvk", ignoreCase = true) ||
            libName.contains("panfrost", ignoreCase = true) ||
            name.contains("PanVK", ignoreCase = true)
    }

    fun isMalisx2DriverActive(): Boolean {
        if (File("/sys/class/kgsl/kgsl-3d0/gpu_model").exists()) {
            return false
        }
        return isMalisx2Metadata(installedCustomDriverData)
    }

    fun isPanVkDriverActive(): Boolean {
        if (File("/sys/class/kgsl/kgsl-3d0/gpu_model").exists()) {
            return false
        }
        return isPanVkMetadata(installedCustomDriverData)
    }

    fun isMaliCompatibleCustomMetadata(metadata: GpuDriverMetadata): Boolean {
        if (metadata.name == null || metadata.libraryName.isNullOrEmpty()) return false
        if (isMalisx2Metadata(metadata)) {
            return Build.VERSION.SDK_INT >= 29
        }
        if (isPanVkMetadata(metadata)) return true
        val name = metadata.name ?: ""
        val ver = metadata.version ?: ""
        val isStorm = name.contains("STORM", ignoreCase = true) || ver.contains("STORM", ignoreCase = true)
        if (isStorm) {
            val regex = Regex("""\d+(\.\d+)*""")
            val verNum = regex.find(ver)?.value ?: regex.find(name)?.value ?: "0"
            val major = verNum.split(".").firstOrNull()?.toIntOrNull() ?: 0
            return major >= 8
        }
        return false
    }

    fun isDriverCompatibleWithAdreno8xx(metadata: GpuDriverMetadata): Boolean {
        if (metadata.name == null) {
            return true
        }
        val desc = metadata.description ?: ""
        val name = metadata.name ?: ""
        val version = metadata.packageVersion ?: ""
        val drvVer = metadata.version ?: ""
        val combinedMeta = "$name $desc $version $drvVer"

        if (isAdreno840OrNewer()) {
            if (combinedMeta.contains("840", ignoreCase = true) ||
                combinedMeta.contains("8850", ignoreCase = true) ||
                combinedMeta.contains("Gen 5", ignoreCase = true) ||
                combinedMeta.contains("A840", ignoreCase = true) ||
                isTurnipMetadata(metadata)
            ) {
                return true
            }
        }

        if (name.contains("STORM", ignoreCase = true)) {
            val verNum = version.replace("[^0-9.]".toRegex(), "")
            if (verNum.isNotEmpty()) {
                val parts = verNum.split(".").mapNotNull { it.toIntOrNull() }
                if (parts.isNotEmpty() && (parts[0] > 3 || (parts[0] == 3 && parts.getOrElse(1) { 0 } >= 2))) {
                    return true
                }
            }
        }

        if (combinedMeta.contains("Adreno 8", ignoreCase = true) ||
            combinedMeta.contains("830", ignoreCase = true) ||
            combinedMeta.contains("825", ignoreCase = true) ||
            combinedMeta.contains("842", ignoreCase = true) ||
            combinedMeta.contains("A8xx", ignoreCase = true) ||
            combinedMeta.contains("Gen8", ignoreCase = true) ||
            combinedMeta.contains("Gen 8", ignoreCase = true) ||
            combinedMeta.contains("8Elite", ignoreCase = true) ||
            combinedMeta.contains("8 Elite", ignoreCase = true) ||
            combinedMeta.contains("Unified", ignoreCase = true)
        ) {
            return true
        }

        if (isTurnipMetadata(metadata)) {
            val modernMesaRegex = Regex("(?:^|[^0-9])(2[6-9]|[3-9][0-9])\\.\\d+")
            val modernMrPurpleRegex = Regex("(?i)(?:^|[^a-z0-9])T(?:2[0-9]|[3-9][0-9])")
            if (modernMesaRegex.containsMatchIn(combinedMeta) ||
                modernMrPurpleRegex.containsMatchIn(combinedMeta)
            ) {
                return true
            }
        }

        return false
    }

    fun initializeDriverParameters() = synchronized(driverLock) {
        try {
            val extDir = YuzuApplication.appContext.getExternalFilesDir(null)
            val baseDir = extDir ?: YuzuApplication.appContext.filesDir
            fileRedirectionPath = baseDir.canonicalPath + "/gpu/vk_file_redirect/"
            driverInstallationPath = YuzuApplication.appContext.filesDir.canonicalPath + "/gpu_driver/"
        } catch (e: IOException) {
            Log.warning("[GpuDriverHelper] External files dir canonicalPath failed, using filesDir: ${e.message}")
            fileRedirectionPath = YuzuApplication.appContext.filesDir.canonicalPath + "/gpu/vk_file_redirect/"
            driverInstallationPath = YuzuApplication.appContext.filesDir.canonicalPath + "/gpu_driver/"
        }

        initializeDirectories()
        hookLibPath = YuzuApplication.appContext.applicationInfo.nativeLibraryDir + "/"

        val activeDriverZipPath = readSelectedDriverPath()
        val activeZipMetadata = if (activeDriverZipPath.isNotEmpty()) {
            val f = File(activeDriverZipPath)
            if (f.exists()) getMetadataFromZip(f) else GpuDriverMetadata()
        } else {
            GpuDriverMetadata()
        }
        val isNonAdrenoAllowed = isMalisx2DriverActive() ||
            isPanVkDriverActive() ||
            (isMaliGpu() && isStormDriver8OrNewer()) ||
            (isMaliGpu() && isMaliCompatibleCustomMetadata(activeZipMetadata)) ||
            (!isAdrenoGpu() && (isMalisx2Metadata(activeZipMetadata) && Build.VERSION.SDK_INT >= 29 || isPanVkMetadata(activeZipMetadata)))

        if (!isAdrenoGpu() && !isNonAdrenoAllowed) {
            wipeDriverInstallDir()
            NativeLibrary.initializeGpuDriver(
                hookLibPath,
                driverInstallationPath,
                null,
                fileRedirectionPath
            )
            return@synchronized
        }

        NativeFreedrenoConfig.reloadFreedrenoConfig()

        val installDir = File(driverInstallationPath!!)
        val markerFile = File(installDir, ACTIVE_DRIVER_MARKER)
        val recordedZip = if (markerFile.exists()) {
            try {
                markerFile.readText(Charsets.UTF_8).trim()
            } catch (e: IOException) {
                Log.warning("[GpuDriverHelper] Failed reading active driver marker: ${e.message}")
                ""
            }
        } else {
            ""
        }

        if (activeDriverZipPath.isEmpty()) {
            if (!installedCustomDriverData.libraryName.isNullOrEmpty() ||
                markerFile.exists() ||
                File(installDir, META_JSON_FILENAME).exists()
            ) {
                wipeDriverInstallDir()
            }
        } else {
            val activeDriverFile = File(activeDriverZipPath)
            val currentInstalled = installedCustomDriverData
            val needsSync = when {
                currentInstalled.libraryName.isNullOrEmpty() -> true
                recordedZip.isNotEmpty() -> !recordedZip.equals(activeDriverZipPath, ignoreCase = true)
                activeDriverFile.exists() -> {
                    val targetMeta = getMetadataFromZip(activeDriverFile)
                    val mismatch = targetMeta.name != null &&
                        (currentInstalled.name != targetMeta.name ||
                            currentInstalled.version != targetMeta.version ||
                            currentInstalled.libraryName != targetMeta.libraryName)
                    if (!mismatch && targetMeta.name != null) {
                        GpuDriverInstallHelper.writeActiveDriverMarker(activeDriverFile.absolutePath)
                    }
                    mismatch
                }
                else -> false
            }

            if (needsSync && activeDriverFile.exists()) {
                val metadata = getMetadataFromZip(activeDriverFile)
                if (metadata.name != null && metadata.minApi <= Build.VERSION.SDK_INT) {
                    if (isAdreno8xx() && !isDriverCompatibleWithAdreno8xx(metadata)) {
                        Log.warning("[GpuDriverHelper] Driver '${metadata.name}' has no explicit Adreno 8xx tag in meta.json; keeping user selection.")
                    }
                    try {
                        installDir.deleteRecursively()
                        installDir.mkdirs()
                        FileUtil.unzipToInternalStorage(
                            activeDriverFile.path,
                            installDir
                        )
                        extractAllDriverFiles(activeDriverFile, installDir)
                        GpuDriverInstallHelper.writeActiveDriverMarker(activeDriverFile.absolutePath)
                    } catch (e: Exception) {
                        Log.warning("[GpuDriverHelper] Failed syncing active driver zip: ${e.message}")
                    }
                }
            }
        }

        if (isAdrenoGpu() && (isMalisx2Metadata(installedCustomDriverData) || isPanVkMetadata(installedCustomDriverData))) {
            Log.warning("[GpuDriverHelper] Auto-fallback: Mali-only driver '${installedCustomDriverData.name}' cannot run on Adreno; clearing install dir.")
            wipeDriverInstallDir()
        }

        if (!isAdrenoGpu() && !installedCustomDriverData.libraryName.isNullOrEmpty() &&
            !isMaliCompatibleCustomMetadata(installedCustomDriverData)
        ) {
            Log.warning("[GpuDriverHelper] Auto-fallback: Driver '${installedCustomDriverData.name}' is incompatible with this Mali GPU/API; clearing install dir.")
            wipeDriverInstallDir()
        }

        if (isAdreno8xx() && !installedCustomDriverData.libraryName.isNullOrEmpty() &&
            !isDriverCompatibleWithAdreno8xx(installedCustomDriverData)
        ) {
            Log.warning("[GpuDriverHelper] Custom driver '${installedCustomDriverData.name}' is not explicitly tagged for Adreno 8xx; keeping installed driver.")
        }

        val customLib = installedCustomDriverData.libraryName
        val malisx2Active = isMalisx2DriverActive()
        if (!customLib.isNullOrEmpty() && malisx2Active) {
            NativeFreedrenoConfig.clearFreedrenoEnv("DRIRC_CONFIGDIR")
            NativeFreedrenoConfig.clearFreedrenoEnv("MESA_DRIRC_DIR")
            NativeFreedrenoConfig.clearFreedrenoEnv("MESA_DRIRC_FILE")
            NativeFreedrenoConfig.clearFreedrenoEnv("TU_DEBUG")
            NativeFreedrenoConfig.clearFreedrenoEnv("PAN_MESA_DEBUG")
            NativeFreedrenoConfig.clearFreedrenoEnv("PAN_I_WANT_A_BROKEN_VULKAN_DRIVER")
            NativeFreedrenoConfig.clearFreedrenoEnv("MESA_NO_ERROR")
            NativeFreedrenoConfig.setFreedrenoEnv("MESA_SHADER_CACHE_MAX_SIZE", "128M")
            NativeFreedrenoConfig.clearFreedrenoEnv("MESA_DISK_CACHE_SINGLE_FILE")
        } else if (!customLib.isNullOrEmpty() && (isTurnipDriverActive() || isPanVkDriverActive())) {
            val isStorm8 = isStormDriver8OrNewer()
            val panVkActive = isPanVkDriverActive()
            val turnipActive = isTurnipDriverActive()

            if (panVkActive && !turnipActive) {
                // PanVK is not Mesa Turnip: never generate Turnip driconf for PanVK
                NativeFreedrenoConfig.clearFreedrenoEnv("DRIRC_CONFIGDIR")
                NativeFreedrenoConfig.clearFreedrenoEnv("MESA_DRIRC_DIR")
                NativeFreedrenoConfig.clearFreedrenoEnv("MESA_DRIRC_FILE")
                NativeFreedrenoConfig.clearFreedrenoEnv("TU_DEBUG")
            } else if (turnipActive && isStorm8) {
                val generatedFile = PerGameDrircGenerator.generateForGame(activeGameProgramId, activeGameTitle)
                val configBytes = generatedFile.readBytes()
                try {
                    writeDrircFiles(File(fileRedirectionPath!!), configBytes)
                    writeDrircFiles(installDir, configBytes)
                    File(YuzuApplication.appContext.filesDir, ".drirc").writeBytes(configBytes)
                } catch (e: IOException) {
                    Log.warning("[GpuDriverHelper] Failed writing generated drirc bundle: ${e.message}")
                }

                val targetDrircDir = if (activeGameProgramId.isNotBlank()) {
                    generatedFile.parentFile ?: installDir
                } else {
                    installDir
                }
                val drircXmlFile = if (activeGameProgramId.isNotBlank()) {
                    generatedFile
                } else {
                    File(installDir, "drirc.xml")
                }
                NativeFreedrenoConfig.setFreedrenoEnv("DRIRC_CONFIGDIR", targetDrircDir.absolutePath)
                NativeFreedrenoConfig.setFreedrenoEnv("MESA_DRIRC_DIR", targetDrircDir.absolutePath)
                NativeFreedrenoConfig.setFreedrenoEnv("MESA_DRIRC_FILE", drircXmlFile.absolutePath)
                NativeFreedrenoConfig.setFreedrenoEnv("HOME", YuzuApplication.appContext.filesDir.absolutePath)
            } else if (turnipActive) {
                NativeFreedrenoConfig.setFreedrenoEnv("DRIRC_CONFIGDIR", installDir.absolutePath)
                NativeFreedrenoConfig.setFreedrenoEnv("MESA_DRIRC_DIR", installDir.absolutePath)
                NativeFreedrenoConfig.clearFreedrenoEnv("MESA_DRIRC_FILE")
                NativeFreedrenoConfig.setFreedrenoEnv("HOME", YuzuApplication.appContext.filesDir.absolutePath)

                val staleDrirc = File(YuzuApplication.appContext.filesDir, ".drirc")
                if (staleDrirc.exists() && isStormDriver8OrNewer()) {
                    try {
                        staleDrirc.delete()
                    } catch (e: SecurityException) {
                        Log.warning("[GpuDriverHelper] Failed deleting stale .drirc: ${e.message}")
                    }
                }
            }

            NativeFreedrenoConfig.setFreedrenoEnv("MESA_SHADER_CACHE_MAX_SIZE", "128M")
            NativeFreedrenoConfig.clearFreedrenoEnv("MESA_DISK_CACHE_SINGLE_FILE")

            val model = safeGetGpuModel()
            if (isPanVkDriverActive() || model.contains("Mali", ignoreCase = true)) {
                // Issue #117/#118: Do not force PAN_MESA_DEBUG=nocrc,noafbc unconditionally so
                // PanVK preserves AFBC/AFRC compact BCn shadow paths unless overridden in config.
                NativeFreedrenoConfig.setFreedrenoEnv("PAN_I_WANT_A_BROKEN_VULKAN_DRIVER", "1")
                NativeFreedrenoConfig.setFreedrenoEnv("MESA_NO_ERROR", "1")
            }
        } else {
            NativeFreedrenoConfig.clearFreedrenoEnv("DRIRC_CONFIGDIR")
            NativeFreedrenoConfig.clearFreedrenoEnv("MESA_DRIRC_DIR")
            NativeFreedrenoConfig.clearFreedrenoEnv("MESA_DRIRC_FILE")
            NativeFreedrenoConfig.clearFreedrenoEnv("TU_DEBUG")
            NativeFreedrenoConfig.clearFreedrenoEnv("PAN_MESA_DEBUG")
            NativeFreedrenoConfig.clearFreedrenoEnv("PAN_I_WANT_A_BROKEN_VULKAN_DRIVER")
            NativeFreedrenoConfig.clearFreedrenoEnv("MESA_NO_ERROR")
        }

        if (!customLib.isNullOrEmpty() && (isTurnipDriverActive() || isPanVkDriverActive()) &&
            activeGameProgramId.isNotBlank()
        ) {
            applyPerGameDriverConfig(activeGameProgramId, activeGameTitle)
        }

        val initSignature = listOf(
            hookLibPath ?: "",
            driverInstallationPath ?: "",
            customLib ?: "",
            fileRedirectionPath ?: ""
        ).joinToString("|")
        if (initSignature != lastNativeDriverInitSignature) {
            lastNativeDriverInitSignature = initSignature
            NativeLibrary.initializeGpuDriver(
                hookLibPath,
                driverInstallationPath,
                customLib,
                fileRedirectionPath
            )
        }
    }

    private fun resolvePerTidTurnipHints(programIdHex: String, isStorm8: Boolean): List<String> {
        if (!isStorm8 && CompatRegistry.hasQuirk(programIdHex, "AndroidBotwStorm8DriverGuard")) {
            return emptyList()
        }
        val baseFlags = CompatRegistry.getTurnipDebugHints(programIdHex)
        if (baseFlags.isEmpty()) {
            return emptyList()
        }
        if (!isAdreno8xx()) {
            return listOf("nolrz")
        }
        return baseFlags
    }

    fun applyPerGameDriverConfig(programIdHex: String, gameTitle: String) = synchronized(driverLock) {
        activeGameProgramId = programIdHex
        activeGameTitle = gameTitle
        val customLib = installedCustomDriverData.libraryName
        val turnipActive = isTurnipDriverActive()
        val panVkActive = isPanVkDriverActive()
        if (customLib.isNullOrEmpty() || driverInstallationPath.isNullOrEmpty() || (!turnipActive && !panVkActive)) {
            NativeFreedrenoConfig.clearFreedrenoEnv("DRIRC_CONFIGDIR")
            NativeFreedrenoConfig.clearFreedrenoEnv("MESA_DRIRC_DIR")
            NativeFreedrenoConfig.clearFreedrenoEnv("MESA_DRIRC_FILE")
            return@synchronized
        }

        try {
            val installDir = File(driverInstallationPath!!)
            val isStorm8 = isStormDriver8OrNewer()

            if (panVkActive && !turnipActive) {
                NativeFreedrenoConfig.clearFreedrenoEnv("DRIRC_CONFIGDIR")
                NativeFreedrenoConfig.clearFreedrenoEnv("MESA_DRIRC_DIR")
                NativeFreedrenoConfig.clearFreedrenoEnv("MESA_DRIRC_FILE")
                NativeFreedrenoConfig.clearFreedrenoEnv("TU_DEBUG")
            } else if (turnipActive && isStorm8) {
                val profileType = PerGameDrircGenerator.detectProfileType(programIdHex, gameTitle)
                val isMarioRabbids = profileType == PerGameDrircGenerator.GameProfileType.MARIO_RABBIDS ||
                    CompatRegistry.hasQuirk(programIdHex, "AndroidMrStormConfFlag") ||
                    gameTitle.contains("rabbids", ignoreCase = true)
                val generatedConfigFile = PerGameDrircGenerator.generateForGame(programIdHex, gameTitle)
                val configBytes = generatedConfigFile.readBytes()

                val perGameDir = File(installDir, "per_game_drirc")
                writeDrircFiles(perGameDir, configBytes)
                writeDrircFiles(installDir, configBytes)

                val redirPath = fileRedirectionPath
                if (!redirPath.isNullOrEmpty()) {
                    writeDrircFiles(File(redirPath), configBytes)
                }

                File(YuzuApplication.appContext.filesDir, ".drirc").writeBytes(configBytes)

                val perGameDrircFile = File(perGameDir, "drirc.xml")
                NativeFreedrenoConfig.setFreedrenoEnv("DRIRC_CONFIGDIR", perGameDir.absolutePath)
                NativeFreedrenoConfig.setFreedrenoEnv("MESA_DRIRC_DIR", perGameDir.absolutePath)
                NativeFreedrenoConfig.setFreedrenoEnv("MESA_DRIRC_FILE", perGameDrircFile.absolutePath)
                NativeFreedrenoConfig.setFreedrenoEnv("HOME", YuzuApplication.appContext.filesDir.absolutePath)

                if (NativeFreedrenoConfig.isFreedrenoEnvSet("MESA_VK_DYNAMIC_ATTACHMENT_FEEDBACK_LOOP_ENABLE")) {
                    NativeFreedrenoConfig.clearFreedrenoEnv("MESA_VK_DYNAMIC_ATTACHMENT_FEEDBACK_LOOP_ENABLE")
                }
                Log.info("[GpuDriverHelper] Successfully applied per-game driver config for $gameTitle ($programIdHex, mrStormConf=$isMarioRabbids) -> ${perGameDrircFile.absolutePath}")
            } else {
                NativeFreedrenoConfig.setFreedrenoEnv("DRIRC_CONFIGDIR", installDir.absolutePath)
                NativeFreedrenoConfig.setFreedrenoEnv("MESA_DRIRC_DIR", installDir.absolutePath)
                NativeFreedrenoConfig.clearFreedrenoEnv("MESA_DRIRC_FILE")
                NativeFreedrenoConfig.setFreedrenoEnv("HOME", YuzuApplication.appContext.filesDir.absolutePath)

                val staleDrirc = File(YuzuApplication.appContext.filesDir, ".drirc")
                if (staleDrirc.exists() && isStormDriver8OrNewer()) {
                    try {
                        staleDrirc.delete()
                    } catch (e: SecurityException) {
                        Log.warning("[GpuDriverHelper] Failed deleting stale .drirc: ${e.message}")
                    }
                }
                if (NativeFreedrenoConfig.isFreedrenoEnvSet("MESA_VK_DYNAMIC_ATTACHMENT_FEEDBACK_LOOP_ENABLE")) {
                    NativeFreedrenoConfig.clearFreedrenoEnv("MESA_VK_DYNAMIC_ATTACHMENT_FEEDBACK_LOOP_ENABLE")
                }
                Log.info("[GpuDriverHelper] Preserved third-party Turnip driver native config for $gameTitle ($programIdHex) in ${installDir.absolutePath}")
            }

            val detectedVendor = when {
                panVkActive || isMaliGpu() -> "mali"
                isXclipseGpu() -> "xclipse"
                isAdrenoGpu() -> "adreno"
                else -> safeGetGpuModel().ifBlank { "other" }
            }
            org.yuzu.yuzu_emu.model.GameFixDatabase.setDetectedGpuVendor(detectedVendor)
            if (!turnipActive) {
                return@synchronized
            }

            val normalizedTid = programIdHex.uppercase()
            val perTidHints = resolvePerTidTurnipHints(normalizedTid, isStorm8)
            val flags = linkedSetOf<String>()
            val existingTuDebug = if (NativeFreedrenoConfig.isFreedrenoEnvSet("TU_DEBUG")) {
                NativeFreedrenoConfig.getFreedrenoEnv("TU_DEBUG")
            } else {
                ""
            }
            val userTokens = existingTuDebug
                .split(',')
                .map { it.trim() }
                .filter { it.isNotEmpty() }
            val activeMeta = installedCustomDriverData
            val isModernTurnip = isModernTurnip26OrNewer(activeMeta)
            if (isAdreno840OrNewer() && !isModernTurnip) {
                flags.add("noubwc")
            }
            flags.addAll(perTidHints)
            flags.addAll(userTokens)

            if (flags.isNotEmpty()) {
                val tuDebugStr = flags.joinToString(",")
                NativeFreedrenoConfig.setFreedrenoEnv("TU_DEBUG", tuDebugStr)
                Log.info("[GpuDriverHelper] Applied merged per-TID Turnip TU_DEBUG for $normalizedTid ($gameTitle): TU_DEBUG=$tuDebugStr")
            } else if (userTokens.isEmpty()) {
                NativeFreedrenoConfig.clearFreedrenoEnv("TU_DEBUG")
                Log.info("[GpuDriverHelper] Cleared TU_DEBUG for $normalizedTid ($gameTitle)")
            }
        } catch (e: Exception) {
            Log.error("[GpuDriverHelper] Failed to apply per-game driver config: ${e.message}")
        }
    }

    fun getDrivers(): MutableList<Pair<String, GpuDriverMetadata>> =
        GpuDriverInstallHelper.getDrivers()

    fun installDefaultDriver() = GpuDriverInstallHelper.installDefaultDriver()

    fun copyDriverToInternalStorage(driverUri: Uri): Boolean =
        GpuDriverInstallHelper.copyDriverToInternalStorage(driverUri)

    fun installCustomDriver(driverUri: Uri): Boolean =
        GpuDriverInstallHelper.installCustomDriver(driverUri)

    fun installCustomDriver(driver: File): Boolean =
        GpuDriverInstallHelper.installCustomDriver(driver)

    fun extractAllDriverFiles(zipFile: File, destDir: File) =
        GpuDriverInstallHelper.extractAllDriverFiles(zipFile, destDir)

    fun isDriverBlacklisted(driverNameOrPath: String): Boolean =
        GpuDriverInstallHelper.isDriverBlacklisted(driverNameOrPath)

    fun clearDriverBlacklist() = GpuDriverInstallHelper.clearDriverBlacklist()

    fun prepareInflightDriverMarker(): File? =
        GpuDriverInstallHelper.prepareInflightDriverMarker()

    fun clearInflightDriverMarker() = GpuDriverInstallHelper.clearInflightDriverMarker()

    fun recoverFromInflightDriverCrashIfNeeded(context: Context = YuzuApplication.appContext): Boolean =
        GpuDriverInstallHelper.recoverFromInflightDriverCrashIfNeeded(context)

    fun clearVulkanPipelineCaches(context: Context = YuzuApplication.appContext) =
        GpuDriverInstallHelper.clearVulkanPipelineCaches(context)

    fun validateAndPruneDriverPipelineCaches(context: Context = YuzuApplication.appContext) =
        GpuDriverInstallHelper.validateAndPruneDriverPipelineCaches(context)

    fun clearShaderAndPipelineCaches(context: Context = YuzuApplication.appContext) =
        GpuDriverInstallHelper.clearShaderAndPipelineCaches(context)

    fun checkAndAutoUpgradeStormDriver(context: Context = YuzuApplication.appContext) =
        GpuDriverInstallHelper.checkAndAutoUpgradeStormDriver(context)

    fun ensureStormDriverReadyForLaunch(context: Context = YuzuApplication.appContext): Boolean =
        GpuDriverInstallHelper.ensureStormDriverReadyForLaunch(context)

    fun getMetadataFromZip(driver: File): GpuDriverMetadata =
        GpuDriverInstallHelper.getMetadataFromZip(driver)

    external fun supportsCustomDriverLoading(): Boolean

    @JvmName("getSystemDriverInfoCached")
    fun getSystemDriverInfo(
        hookLibPath: String? = GpuDriverHelper.hookLibPath
    ): Array<String>? {
        cachedSystemDriverInfo?.let { return it }
        val resolvedHook = hookLibPath
            ?: runCatching { YuzuApplication.appContext.applicationInfo.nativeLibraryDir + "/" }
                .getOrNull()
            ?: return null
        return synchronized(gpuProbeLock) {
            cachedSystemDriverInfo?.let { return@synchronized it }
            val surfaceTexture = SurfaceTexture(true)
            val surface = Surface(surfaceTexture)
            try {
                getSystemDriverInfo(surface, resolvedHook)?.also { info ->
                    if (info.isNotEmpty()) {
                        cachedSystemDriverInfo = info
                    }
                }
            } catch (e: UnsatisfiedLinkError) {
                Log.warning("[GpuDriverHelper] Native getSystemDriverInfo unavailable: ${e.message}")
                null
            } catch (e: Exception) {
                Log.warning("[GpuDriverHelper] getSystemDriverInfo failed: ${e.message}")
                null
            } finally {
                runCatching { surface.release() }
                runCatching { surfaceTexture.release() }
            }
        }
    }

    @JvmName("getGpuModelCached")
    fun getGpuModel(
        hookLibPath: String? = GpuDriverHelper.hookLibPath
    ): String? {
        cachedGpuModel?.let { return it }
        val resolvedHook = hookLibPath
            ?: runCatching { YuzuApplication.appContext.applicationInfo.nativeLibraryDir + "/" }
                .getOrNull()
            ?: return null
        return synchronized(gpuProbeLock) {
            cachedGpuModel?.let { return@synchronized it }
            val surfaceTexture = SurfaceTexture(true)
            val surface = Surface(surfaceTexture)
            try {
                getGpuModel(surface, resolvedHook)?.takeIf { it.isNotBlank() }?.also { model ->
                    cachedGpuModel = model
                }
            } catch (e: UnsatisfiedLinkError) {
                Log.warning("[GpuDriverHelper] Native getGpuModel unavailable: ${e.message}")
                null
            } catch (e: Exception) {
                Log.warning("[GpuDriverHelper] getGpuModel failed: ${e.message}")
                null
            } finally {
                runCatching { surface.release() }
                runCatching { surfaceTexture.release() }
            }
        }
    }

    external fun getSystemDriverInfo(
        surface: Surface,
        hookLibPath: String
    ): Array<String>?

    external fun getGpuModel(
        surface: Surface,
        hookLibPath: String
    ): String?

    fun isAdrenoGpu(): Boolean {
        return try {
            if (File("/dev/kgsl-3d0").exists() || File("/sys/class/kgsl/kgsl-3d0/gpu_model").exists()) {
                return true
            }
            if (File("/dev/mali0").exists() || File("/dev/panfrost").exists() || File("/dev/panthor").exists()) {
                return false
            }
            val model = safeGetGpuModel().lowercase()
            model.contains("adreno")
        } catch (e: Exception) {
            Log.warning("[GpuDriverHelper] isAdrenoGpu check failed: ${e.message}")
            false
        }
    }

    val installedCustomDriverData: GpuDriverMetadata
        get() = GpuDriverMetadata(File(driverInstallationPath + META_JSON_FILENAME))

    val customDriverSettingData: GpuDriverMetadata
        get() = getMetadataFromZip(File(StringSetting.DRIVER_PATH.getString()))

    fun initializeDirectories() {
        try {
            fileRedirectionPath?.let { File(it).mkdirs() }
            driverInstallationPath?.let { File(it).mkdirs() }
            val storagePath = try {
                driverStoragePath
            } catch (e: Exception) {
                Log.warning("[GpuDriverHelper] driverStoragePath lookup failed: ${e.message}")
                null
            }
            storagePath?.let { File(it).mkdirs() }
        } catch (e: SecurityException) {
            Log.warning("[GpuDriverHelper] Failed initializing driver directories: ${e.message}")
        }
    }

    fun isDriverZipInstalledByName(fileName: String): Boolean =
        GpuDriverInstallHelper.isDriverZipInstalledByName(fileName)

    fun applyDriverGloballyToAllCustomConfigs(driverPath: String? = null) =
        GpuDriverInstallHelper.applyDriverGloballyToAllCustomConfigs(driverPath)

    fun savePerGameDriver(game: Game, driverPath: String) =
        GpuDriverInstallHelper.savePerGameDriver(game, driverPath)

    fun resetPerGameDriverToGlobal(game: Game) =
        GpuDriverInstallHelper.resetPerGameDriverToGlobal(game)

    fun getPerGameDriver(game: Game): Pair<Boolean, String?> =
        GpuDriverInstallHelper.getPerGameDriver(game)

    // S2-UI-39: Check whether current GPU driver supports Vulkan sparse residency well for Switch 2 titles
    fun supportsSwitch2SparseResidency(rendererName: String? = null): Boolean {
        if (isTurnipDriverActive()) return true
        val lower = (rendererName ?: "").lowercase()
        return lower.contains("adreno (tm) 7") || lower.contains("adreno (tm) 8") ||
            lower.contains("xclipse") || lower.contains("immortalis")
    }
}
