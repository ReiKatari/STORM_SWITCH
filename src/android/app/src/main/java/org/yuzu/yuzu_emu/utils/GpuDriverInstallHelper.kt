// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.content.Context
import android.net.Uri
import android.os.Build
import java.io.File
import java.io.FileNotFoundException
import java.io.FileOutputStream
import java.io.IOException
import java.io.RandomAccessFile
import java.net.HttpURLConnection
import java.net.URL
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.security.MessageDigest
import java.util.zip.ZipException
import java.util.zip.ZipFile
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.features.settings.model.StringSetting
import org.yuzu.yuzu_emu.features.settings.utils.SettingsFile
import org.yuzu.yuzu_emu.model.Game

internal object GpuDriverInstallHelper {
    private const val PREF_DRIVER_MIGRATED_13_V1 = "storm_driver_migrated_13_v1"
    private const val PREF_LAST_GPU_DRIVER_FINGERPRINT = "storm_last_gpu_driver_fingerprint"
    private const val EXPECTED_VULKAN_PIPELINE_CACHE_VERSION = 40 // Matches vk_pipeline_cache.cpp CACHE_VERSION
    private const val EXPECTED_STATIC_PIPELINE_CACHE_VERSION = 7  // Matches vulkan_device.cpp STATIC_CACHE_VERSION
    private const val VK_PIPELINE_CACHE_HEADER_VERSION_ONE = 1
    private const val VULKAN_DRIVER_CACHE_HEADER_BYTES = 40 // 8 magic + 4 ver + 4 vendor + 4 device + 4 driver + 16 uuid
    private const val VK_PIPELINE_CACHE_HEADER_V1_BYTES = 32 // 4 size + 4 ver + 4 vendor + 4 device + 16 uuid
    private val VULKAN_PIPELINE_CACHE_MAGIC = byteArrayOf('y'.code.toByte(), 'u'.code.toByte(), 'z'.code.toByte(), 'u'.code.toByte(), 'v'.code.toByte(), 'k'.code.toByte(), 'c'.code.toByte(), 'h'.code.toByte())
    private val STATIC_PIPELINE_CACHE_MAGIC = byteArrayOf('e'.code.toByte(), 'd'.code.toByte(), 'e'.code.toByte(), 'n'.code.toByte(), 's'.code.toByte(), 't'.code.toByte(), 'p'.code.toByte(), 'c'.code.toByte())

    @Volatile
    private var driver13FetchStarted = false

    fun getDrivers(): MutableList<Pair<String, GpuDriverMetadata>> {
        val driverZips = File(GpuDriverHelper.driverStoragePath).listFiles()
        return driverZips
            ?.mapNotNull {
                val metadata = getMetadataFromZip(it)
                metadata.name?.let { _ -> Pair(it.path, metadata) }
            }
            ?.sortedByDescending { it: Pair<String, GpuDriverMetadata> -> it.second.name }
            ?.distinct()
            ?.toMutableList() ?: mutableListOf()
    }

    private fun resetDriverInstallDirOnly() {
        GpuDriverHelper.lastNativeDriverInitSignature = null
        GpuDriverHelper.wipeDriverInstallDir()
        clearVulkanPipelineCaches()
    }

    fun installDefaultDriver() = synchronized(GpuDriverHelper.driverLock) {
        resetDriverInstallDirOnly()
        GpuDriverHelper.initializeDriverParameters()
    }

    fun computeSha256(file: File): String {
        val digest = MessageDigest.getInstance("SHA-256")
        file.inputStream().buffered().use { inp ->
            val buf = ByteArray(16384)
            while (true) {
                val read = inp.read(buf)
                if (read <= 0) break
                digest.update(buf, 0, read)
            }
        }
        return digest.digest().joinToString("") { "%02x".format(it) }
    }

    private fun readExpectedSha256(driverFile: File): String? {
        val candidates = listOf(
            File("${driverFile.absolutePath}.sha256"),
            File(driverFile.parentFile, "${driverFile.nameWithoutExtension}.sha256")
        )
        for (shaFile in candidates) {
            if (!shaFile.exists() || !shaFile.isFile || shaFile.length() > 4096L) continue
            val token = runCatching { shaFile.readText(Charsets.UTF_8) }.getOrNull()
                ?.trim()
                ?.split(Regex("\\s+"))
                ?.firstOrNull()
                ?.lowercase()
            if (token != null && Regex("^[0-9a-f]{64}$").matches(token)) {
                return token
            }
        }
        return null
    }

    fun verifyDriverArchiveIntegrity(driverFile: File, expectedSha256: String? = null): Boolean {
        if (!driverFile.exists() || !driverFile.isFile || driverFile.length() <= 0L) {
            Log.warning("[GpuDriverInstallHelper] Driver archive missing or empty: ${driverFile.path}")
            return false
        }
        val expected = expectedSha256?.trim()?.lowercase()?.takeIf { Regex("^[0-9a-f]{64}$").matches(it) }
            ?: readExpectedSha256(driverFile)
        val actualSha = try {
            computeSha256(driverFile)
        } catch (e: Exception) {
            Log.warning("[GpuDriverInstallHelper] Failed computing SHA-256 for ${driverFile.name}: ${e.message}")
            return false
        }
        if (expected != null && !actualSha.equals(expected, ignoreCase = true)) {
            Log.error("[GpuDriverInstallHelper] Driver SHA-256 mismatch for ${driverFile.name}: expected=$expected actual=$actualSha")
            return false
        }

        // Verify ZIP structure, Zip-Slip safety on every entry, and valid meta.json + libraryName
        return try {
            var hasValidMeta = false
            var payloadEntries = 0
            val stagingCheckRoot = File("/tmp_zip_check").canonicalFile
            val stagingPrefix = stagingCheckRoot.path + File.separator
            ZipFile(driverFile).use { zf ->
                val entries = zf.entries()
                while (entries.hasMoreElements()) {
                    val entry = entries.nextElement()
                    val entryName = entry.name.replace('\\', '/')
                    if (entryName.startsWith("/") || entryName.contains("..")) {
                        Log.error("[GpuDriverInstallHelper] Rejected unsafe Zip-Slip entry path: ${entry.name}")
                        return false
                    }
                    val resolved = File(stagingCheckRoot, entryName).canonicalFile
                    if (!resolved.path.startsWith(stagingPrefix) && resolved != stagingCheckRoot) {
                        Log.error("[GpuDriverInstallHelper] Rejected escaping Zip entry: ${entry.name}")
                        return false
                    }
                    if (!entry.isDirectory) {
                        payloadEntries++
                        val baseName = entryName.substringAfterLast('/')
                        if (baseName.equals(GpuDriverHelper.META_JSON_FILENAME, ignoreCase = true)) {
                            zf.getInputStream(entry).use { ins ->
                                val meta = GpuDriverMetadata(ins, entry.size)
                                if (!meta.name.isNullOrBlank() && !meta.libraryName.isNullOrBlank()) {
                                    hasValidMeta = true
                                }
                            }
                        }
                    }
                }
            }
            if (!hasValidMeta || payloadEntries == 0) {
                Log.warning("[GpuDriverInstallHelper] Driver archive failed structural/meta.json validation: ${driverFile.name}")
                return false
            }
            true
        } catch (e: ZipException) {
            Log.warning("[GpuDriverInstallHelper] Corrupted driver zip ${driverFile.name}: ${e.message}")
            false
        } catch (e: IOException) {
            Log.warning("[GpuDriverInstallHelper] IO error verifying driver zip ${driverFile.name}: ${e.message}")
            false
        }
    }

    fun copyDriverToInternalStorage(driverUri: Uri): Boolean {
        GpuDriverHelper.initializeDirectories()

        val copiedFile =
            FileUtil.copyUriToInternalStorage(driverUri, GpuDriverHelper.driverStoragePath) ?: return false

        if (!verifyDriverArchiveIntegrity(copiedFile)) {
            copiedFile.delete()
            return false
        }

        val metadata = getMetadataFromZip(copiedFile)
        if (metadata.name == null) {
            copiedFile.delete()
            return false
        }

        if (metadata.minApi > Build.VERSION.SDK_INT) {
            copiedFile.delete()
            return false
        }
        return true
    }

    fun installCustomDriver(driverUri: Uri): Boolean = synchronized(GpuDriverHelper.driverLock) {
        GpuDriverHelper.initializeDirectories()
        resetDriverInstallDirOnly()

        val copiedFile =
            FileUtil.copyUriToInternalStorage(driverUri, GpuDriverHelper.driverStoragePath)
                ?: return@synchronized false

        if (!verifyDriverArchiveIntegrity(copiedFile)) {
            copiedFile.delete()
            return@synchronized false
        }

        val metadata = getMetadataFromZip(copiedFile)
        if (metadata.name == null) {
            copiedFile.delete()
            return@synchronized false
        }

        if (metadata.minApi > Build.VERSION.SDK_INT) {
            copiedFile.delete()
            return@synchronized false
        }

        try {
            FileUtil.unzipToInternalStorage(
                copiedFile.path,
                File(GpuDriverHelper.driverInstallationPath!!)
            )
            extractAllDriverFiles(copiedFile, File(GpuDriverHelper.driverInstallationPath!!))
            writeActiveDriverMarker(copiedFile.absolutePath)
            clearInflightDriverMarker()
            clearVulkanPipelineCaches()
        } catch (e: SecurityException) {
            Log.warning("[GpuDriverHelper] SecurityException installing custom driver URI: ${e.message}")
            return@synchronized false
        }

        GpuDriverHelper.initializeDriverParameters()
        return@synchronized true
    }

    fun installCustomDriver(driver: File): Boolean = synchronized(GpuDriverHelper.driverLock) {
        if (!verifyDriverArchiveIntegrity(driver)) {
            return@synchronized false
        }
        val metadata = getMetadataFromZip(driver)
        if (metadata.name == null) {
            driver.delete()
            return@synchronized false
        }

        if (metadata.minApi > Build.VERSION.SDK_INT) {
            Log.warning("[GpuDriverHelper] Driver '${metadata.name}' requires Android API ${metadata.minApi}, device is API ${Build.VERSION.SDK_INT}")
            return@synchronized false
        }

        GpuDriverHelper.initializeDirectories()
        resetDriverInstallDirOnly()

        try {
            FileUtil.unzipToInternalStorage(
                driver.path,
                File(GpuDriverHelper.driverInstallationPath!!)
            )
            extractAllDriverFiles(driver, File(GpuDriverHelper.driverInstallationPath!!))
            writeActiveDriverMarker(driver.absolutePath)
            clearInflightDriverMarker()
            clearVulkanPipelineCaches()
        } catch (e: SecurityException) {
            Log.warning("[GpuDriverHelper] SecurityException installing custom driver file: ${e.message}")
            return@synchronized false
        }

        GpuDriverHelper.initializeDriverParameters()
        return@synchronized true
    }

    private fun isDriverPayloadFile(baseName: String): Boolean {
        return baseName.endsWith(".so", ignoreCase = true) ||
            baseName.endsWith(".conf", ignoreCase = true) ||
            baseName.endsWith(".xml", ignoreCase = true) ||
            baseName.equals(GpuDriverHelper.META_JSON_FILENAME, ignoreCase = true) ||
            baseName.startsWith("drirc", ignoreCase = true)
    }

    fun extractAllDriverFiles(zipFile: File, destDir: File) {
        if (!destDir.exists()) destDir.mkdirs()
        val destCanonical = destDir.canonicalFile
        val destPrefix = destCanonical.path + File.separator
        try {
            destDir.walkTopDown().forEach { file ->
                if (file.isFile && file.parentFile != destDir && isDriverPayloadFile(file.name)) {
                    val outFile = File(destDir, file.name).canonicalFile
                    if (!outFile.path.startsWith(destPrefix)) {
                        throw SecurityException("Blocked path traversal flattening ${file.name}")
                    }
                    if (!outFile.exists() || outFile.length() != file.length()) {
                        try {
                            file.copyTo(outFile, overwrite = true)
                        } catch (e: IOException) {
                            Log.warning("[GpuDriverHelper] Failed to flatten driver file ${file.name}: ${e.message}")
                        }
                    }
                }
            }

            ZipFile(zipFile).use { zf ->
                val entries = zf.entries()
                while (entries.hasMoreElements()) {
                    val entry = entries.nextElement()
                    if (entry.isDirectory) continue
                    val normalizedEntry = entry.name.replace('\\', '/')
                    if (normalizedEntry.startsWith("/") || normalizedEntry.contains("..")) {
                        throw SecurityException("Blocked Zip-Slip entry path: ${entry.name}")
                    }
                    val baseName = normalizedEntry.substringAfterLast('/')
                    if (baseName.isEmpty() || baseName == "." || baseName == "..") {
                        continue
                    }
                    if (isDriverPayloadFile(baseName)) {
                        val outFile = File(destCanonical, baseName).canonicalFile
                        if (!outFile.path.startsWith(destPrefix)) {
                            throw SecurityException("Blocked Zip-Slip target path: $baseName")
                        }
                        if (!outFile.exists() || outFile.length() != entry.size) {
                            zf.getInputStream(entry).use { inStream ->
                                FileOutputStream(outFile).use { outStream ->
                                    inStream.copyTo(outStream)
                                }
                            }
                        }
                    }
                }
            }
        } catch (e: IOException) {
            Log.warning("[GpuDriverHelper] extractAllDriverFiles IO failed for ${zipFile.name}: ${e.message}")
        } catch (e: ZipException) {
            Log.warning("[GpuDriverHelper] extractAllDriverFiles Zip failed for ${zipFile.name}: ${e.message}")
        }
    }

    fun writeActiveDriverMarker(zipPath: String) {
        try {
            val installPath = GpuDriverHelper.driverInstallationPath ?: return
            val installDir = File(installPath)
            if (!installDir.exists()) installDir.mkdirs()
            File(installDir, GpuDriverHelper.ACTIVE_DRIVER_MARKER).writeText(zipPath, Charsets.UTF_8)
        } catch (e: IOException) {
            Log.warning("[GpuDriverHelper] Failed to write active driver marker: ${e.message}")
        }
    }

    fun isDriverBlacklisted(driverNameOrPath: String): Boolean {
        if (driverNameOrPath.isBlank()) return false
        return try {
            val installPath = GpuDriverHelper.driverInstallationPath ?: return false
            val blacklistFile = File(installPath, ".driver_blacklisted")
            if (!blacklistFile.exists()) return false
            val recorded = blacklistFile.readText(Charsets.UTF_8)
            val baseName = File(driverNameOrPath).name
            recorded.contains(driverNameOrPath, ignoreCase = true) ||
                (baseName.isNotEmpty() && recorded.contains(baseName, ignoreCase = true))
        } catch (e: IOException) {
            Log.warning("[GpuDriverHelper] Failed to read driver blacklist: ${e.message}")
            false
        }
    }

    fun clearDriverBlacklist() {
        try {
            val installPath = GpuDriverHelper.driverInstallationPath ?: return
            File(installPath, ".driver_blacklisted").delete()
            File(installPath, ".driver_inflight").delete()
            File(installPath, ".driver_inflight_dlopen").delete()
            File(installPath, ".driver_inflight_vkinit").delete()
        } catch (e: SecurityException) {
            Log.warning("[GpuDriverHelper] Failed to clear driver blacklist: ${e.message}")
        }
    }

    fun prepareInflightDriverMarker(): File? {
        return try {
            val installPath = GpuDriverHelper.driverInstallationPath ?: return null
            val activePath = GpuDriverHelper.readSelectedDriverPath()
            if (activePath.isBlank()) return null
            val installDir = File(installPath)
            if (!installDir.exists()) installDir.mkdirs()
            val marker = File(installDir, ".driver_inflight")
            val libName = GpuDriverHelper.installedCustomDriverData.libraryName ?: ""
            marker.writeText("$activePath\n$libName\n", Charsets.UTF_8)
            marker
        } catch (e: IOException) {
            Log.warning("[GpuDriverHelper] Failed to write inflight driver marker: ${e.message}")
            null
        }
    }

    fun clearInflightDriverMarker() {
        try {
            val installPath = GpuDriverHelper.driverInstallationPath ?: return
            File(installPath, ".driver_inflight").delete()
            File(installPath, ".driver_inflight_dlopen").delete()
            File(installPath, ".driver_inflight_vkinit").delete()
        } catch (e: SecurityException) {
            Log.warning("[GpuDriverHelper] Failed to clear inflight driver marker: ${e.message}")
        }
    }

    fun recoverFromInflightDriverCrashIfNeeded(context: Context = YuzuApplication.appContext): Boolean = synchronized(GpuDriverHelper.driverLock) {
        return@synchronized try {
            val installPath = GpuDriverHelper.driverInstallationPath ?: return@synchronized false
            val installDir = File(installPath)
            val legacyMarker = File(installDir, ".driver_inflight")
            if (legacyMarker.exists()) {
                runCatching { legacyMarker.delete() }
            }
            val mDlopen = File(installDir, ".driver_inflight_dlopen")
            val mVkInit = File(installDir, ".driver_inflight_vkinit")
            if (!mDlopen.exists() && !mVkInit.exists()) return@synchronized false

            val failedInfo = buildString {
                if (mDlopen.exists()) appendLine(runCatching { mDlopen.readText(Charsets.UTF_8) }.getOrDefault(""))
                if (mVkInit.exists()) appendLine(runCatching { mVkInit.readText(Charsets.UTF_8) }.getOrDefault(""))
                val currentPath = runCatching { StringSetting.DRIVER_PATH.getString() }.getOrDefault("")
                if (currentPath.isNotBlank()) appendLine(currentPath)
            }.trim()

            mDlopen.delete()
            mVkInit.delete()
            Log.warning("[GpuDriverHelper] Detected previous custom driver init crash; blacklisting failing driver and falling back to System Vulkan: $failedInfo")
            StringSetting.DRIVER_PATH.global = true
            StringSetting.DRIVER_PATH.setString("")
            NativeConfig.saveGlobalConfig()
            installDefaultDriver()
            if (!installDir.exists()) installDir.mkdirs()
            val blacklistFile = File(installDir, ".driver_blacklisted")
            if (failedInfo.isNotEmpty()) {
                blacklistFile.writeText(failedInfo, Charsets.UTF_8)
            } else {
                blacklistFile.writeText("crashed_custom_driver", Charsets.UTF_8)
            }
            true
        } catch (e: Exception) {
            Log.warning("[GpuDriverHelper] recoverFromInflightDriverCrashIfNeeded failed: ${e.message}")
            false
        }
    }

    fun clearVulkanPipelineCaches(context: Context = YuzuApplication.appContext) {
        val targets = linkedSetOf<File>()
        val roots = listOfNotNull(
            DirectoryInitialization.rawUserPath?.let { File(it) },
            DirectoryInitialization.userDirectory?.let { File(it) },
            context.getExternalFilesDir(null),
            context.cacheDir,
            context.filesDir
        ).distinct()

        for (root in roots) {
            targets.add(File(root, "vulkan_pipelines.bin"))
            targets.add(File(root, "vulkan_static_pipelines.bin"))
            targets.add(File(root, "cache/vulkan_pipelines.bin"))
            targets.add(File(root, "cache/vulkan_static_pipelines.bin"))
            targets.add(File(root, "shader/vulkan_static_pipelines.bin"))
            targets.add(File(root, "cache/shader/vulkan_static_pipelines.bin"))
            for (shaderBase in listOf(File(root, "shader"), File(root, "cache/shader"))) {
                if (shaderBase.exists() && shaderBase.isDirectory) {
                    shaderBase.listFiles()?.forEach { sub ->
                        if (sub.isDirectory) {
                            targets.add(File(sub, "vulkan_pipelines.bin"))
                        }
                    }
                }
            }
        }

        for (target in targets) {
            try {
                if (target.exists() && target.isFile) {
                    target.delete()
                }
            } catch (e: SecurityException) {
                Log.warning("[GpuDriverHelper] Failed to delete pipeline cache ${target.name}: ${e.message}")
            }
        }
    }

    private fun isValidDriverPipelineCacheFile(
        file: File,
        expectedMagic: ByteArray,
        expectedVersion: Int
    ): Boolean {
        val minBytes = (VULKAN_DRIVER_CACHE_HEADER_BYTES + VK_PIPELINE_CACHE_HEADER_V1_BYTES).toLong()
        if (!file.exists() || !file.isFile || file.length() < minBytes) {
            return false
        }
        return try {
            val header = ByteArray(minBytes.toInt())
            RandomAccessFile(file, "r").use { raf ->
                raf.readFully(header)
            }
            for (i in expectedMagic.indices) {
                if (header[i] != expectedMagic[i]) {
                    return false
                }
            }
            val bb = ByteBuffer.wrap(header).order(ByteOrder.LITTLE_ENDIAN)
            val cacheVersion = bb.getInt(8)
            if (cacheVersion != expectedVersion) {
                return false
            }
            val vendorId = bb.getInt(12)
            val deviceId = bb.getInt(16)
            if (vendorId == 0 || deviceId == 0) {
                return false
            }
            var uuidNonZero = false
            for (i in 24 until 40) {
                if (header[i].toInt() != 0) {
                    uuidNonZero = true
                    break
                }
            }
            if (!uuidNonZero) {
                return false
            }

            val vkHeaderSize = bb.getInt(40)
            val vkHeaderVersion = bb.getInt(44)
            val vkVendorId = bb.getInt(48)
            val vkDeviceId = bb.getInt(52)
            if (vkHeaderSize < VK_PIPELINE_CACHE_HEADER_V1_BYTES ||
                vkHeaderVersion != VK_PIPELINE_CACHE_HEADER_VERSION_ONE ||
                vkVendorId != vendorId ||
                vkDeviceId != deviceId
            ) {
                return false
            }
            for (i in 0 until 16) {
                if (header[24 + i] != header[56 + i]) {
                    return false
                }
            }
            true
        } catch (e: IOException) {
            Log.warning("[GpuDriverHelper] Pipeline cache header check failed for ${file.name}: ${e.message}")
            false
        }
    }

    fun validateAndPruneDriverPipelineCaches(context: Context = YuzuApplication.appContext) {
        val roots = listOfNotNull(
            DirectoryInitialization.rawUserPath?.let { File(it) },
            DirectoryInitialization.userDirectory?.let { File(it) },
            context.getExternalFilesDir(null),
            context.cacheDir,
            context.filesDir
        ).distinct()

        val pipelineCacheFiles = linkedSetOf<File>()
        val staticCacheFiles = linkedSetOf<File>()
        val mesaCacheDirs = linkedSetOf<File>()

        for (root in roots) {
            pipelineCacheFiles.add(File(root, "vulkan_pipelines.bin"))
            pipelineCacheFiles.add(File(root, "cache/vulkan_pipelines.bin"))
            staticCacheFiles.add(File(root, "vulkan_static_pipelines.bin"))
            staticCacheFiles.add(File(root, "cache/vulkan_static_pipelines.bin"))
            staticCacheFiles.add(File(root, "shader/vulkan_static_pipelines.bin"))
            staticCacheFiles.add(File(root, "cache/shader/vulkan_static_pipelines.bin"))
            mesaCacheDirs.add(File(root, "mesa_shader_cache"))
            mesaCacheDirs.add(File(root, "cache/mesa_shader_cache"))
            mesaCacheDirs.add(File(root, "gpu/vk_file_redirect/mesa_shader_cache"))

            for (shaderBase in listOf(File(root, "shader"), File(root, "cache/shader"))) {
                if (shaderBase.exists() && shaderBase.isDirectory) {
                    shaderBase.listFiles()?.forEach { sub ->
                        if (sub.isDirectory) {
                            pipelineCacheFiles.add(File(sub, "vulkan_pipelines.bin"))
                        }
                    }
                }
            }
        }

        val activeDriverPath = runCatching { StringSetting.DRIVER_PATH.getString() }.getOrDefault("")
        val driverFile = if (activeDriverPath.isNotEmpty()) File(activeDriverPath) else null
        val driverStamp = if (driverFile != null && driverFile.exists()) {
            "${driverFile.lastModified()}:${driverFile.length()}"
        } else {
            "system"
        }
        val currentFingerprint = "${Build.FINGERPRINT}|$activeDriverPath|$driverStamp"

        val prefs = androidx.preference.PreferenceManager.getDefaultSharedPreferences(context)
        val previousFingerprint = prefs.getString(PREF_LAST_GPU_DRIVER_FINGERPRINT, null)
        val driverOrOsChanged = previousFingerprint != null && previousFingerprint != currentFingerprint

        var prunedCount = 0
        var keptCount = 0

        for (file in pipelineCacheFiles) {
            if (!file.exists() || !file.isFile) continue
            val valid = !driverOrOsChanged && isValidDriverPipelineCacheFile(
                file,
                VULKAN_PIPELINE_CACHE_MAGIC,
                EXPECTED_VULKAN_PIPELINE_CACHE_VERSION
            )
            if (!valid) {
                try {
                    if (file.delete()) {
                        prunedCount++
                    }
                } catch (e: SecurityException) {
                    Log.warning("[GpuDriverHelper] Failed to prune pipeline cache ${file.name}: ${e.message}")
                }
            } else {
                keptCount++
            }
        }

        for (file in staticCacheFiles) {
            if (!file.exists() || !file.isFile) continue
            val valid = !driverOrOsChanged && isValidDriverPipelineCacheFile(
                file,
                STATIC_PIPELINE_CACHE_MAGIC,
                EXPECTED_STATIC_PIPELINE_CACHE_VERSION
            )
            if (!valid) {
                try {
                    if (file.delete()) {
                        prunedCount++
                    }
                } catch (e: SecurityException) {
                    Log.warning("[GpuDriverHelper] Failed to prune static cache ${file.name}: ${e.message}")
                }
            } else {
                keptCount++
            }
        }

        if (driverOrOsChanged) {
            for (mesaDir in mesaCacheDirs) {
                try {
                    if (mesaDir.exists() && mesaDir.isDirectory) {
                        mesaDir.deleteRecursively()
                    }
                } catch (e: SecurityException) {
                    Log.warning("[GpuDriverHelper] Failed to clear mesa shader cache ${mesaDir.name}: ${e.message}")
                }
            }
        }

        prefs.edit().putString(PREF_LAST_GPU_DRIVER_FINGERPRINT, currentFingerprint).apply()
        Log.info(
            "[GpuDriverHelper] Driver pipeline cache validation complete " +
                "(driverOrOsChanged=$driverOrOsChanged, kept=$keptCount, pruned=$prunedCount; guest vulkan.bin preserved)"
        )
    }

    fun clearShaderAndPipelineCaches(context: Context = YuzuApplication.appContext) {
        val targets = linkedSetOf<File>()
        val userDir = DirectoryInitialization.rawUserPath ?: DirectoryInitialization.userDirectory
        if (!userDir.isNullOrEmpty()) {
            targets.add(File(userDir, "cache/shader"))
            targets.add(File(userDir, "shader"))
            targets.add(File(userDir, "cache/mesa_shader_cache"))
            targets.add(File(userDir, "mesa_shader_cache"))
            targets.add(File(userDir, "cache/vulkan_pipelines.bin"))
            targets.add(File(userDir, "cache/vulkan_static_pipelines.bin"))
        }
        val extFiles = context.getExternalFilesDir(null)
        if (extFiles != null) {
            targets.add(File(extFiles, "shader"))
            targets.add(File(extFiles, "cache/shader"))
            targets.add(File(extFiles, "mesa_shader_cache"))
            targets.add(File(extFiles, "cache/mesa_shader_cache"))
            targets.add(File(extFiles, "vulkan_pipelines.bin"))
            targets.add(File(extFiles, "vulkan_static_pipelines.bin"))
        }
        val cacheDir = context.cacheDir
        if (cacheDir != null) {
            targets.add(File(cacheDir, "shader"))
            targets.add(File(cacheDir, "mesa_shader_cache"))
            targets.add(File(cacheDir, "vulkan_pipelines.bin"))
            targets.add(File(cacheDir, "vulkan_static_pipelines.bin"))
        }
        val filesDir = context.filesDir
        if (filesDir != null) {
            targets.add(File(filesDir, "shader"))
            targets.add(File(filesDir, "cache/shader"))
            targets.add(File(filesDir, "mesa_shader_cache"))
            targets.add(File(filesDir, "gpu/vk_file_redirect/mesa_shader_cache"))
            targets.add(File(filesDir, "vulkan_pipelines.bin"))
            targets.add(File(filesDir, "vulkan_static_pipelines.bin"))
        }

        for (target in targets) {
            try {
                if (target.exists()) {
                    if (target.isDirectory) {
                        target.deleteRecursively()
                    } else {
                        target.delete()
                    }
                    Log.info("[GpuDriverHelper] Deleted shader cache target: ${target.absolutePath}")
                }
            } catch (e: Exception) {
                Log.error("[GpuDriverHelper] Failed to delete shader cache target ${target.absolutePath}: ${e.message}")
            }
        }
    }

    fun checkAndAutoUpgradeStormDriver(context: Context = YuzuApplication.appContext) = synchronized(GpuDriverHelper.driverLock) {
        try {
            GpuDriverHelper.initializeDirectories()
            if (recoverFromInflightDriverCrashIfNeeded(context)) {
                return@synchronized
            }
            val prefs = androidx.preference.PreferenceManager.getDefaultSharedPreferences(context)
            val migratedV13 = prefs.getBoolean(PREF_DRIVER_MIGRATED_13_V1, false)
            if (!migratedV13 && !GpuDriverHelper.isMaliGpu() && !GpuDriverHelper.isXclipseGpu()) {
                val storageDirCheck = File(GpuDriverHelper.driverStoragePath)
                val driver13Present = listOf(
                    File("/storage/emulated/0/STORM SWITCH/gpu_drivers", DriverRepositoryCatalog.CURRENT_STORM_DRIVER_FILENAME),
                    File("/sdcard/STORM SWITCH/gpu_drivers", DriverRepositoryCatalog.CURRENT_STORM_DRIVER_FILENAME),
                    File(storageDirCheck, DriverRepositoryCatalog.CURRENT_STORM_DRIVER_FILENAME)
                ).any { it.exists() && it.length() > 1024L }
                if (driver13Present) {
                    clearDriverBlacklist()
                    prefs.edit().putBoolean(GpuDriverHelper.PREF_USER_EXPLICIT_SYSTEM_DRIVER, false).apply()
                }
            }
            if (prefs.getBoolean(GpuDriverHelper.PREF_USER_EXPLICIT_SYSTEM_DRIVER, false)) {
                return@synchronized
            }
            if (migratedV13) {
                return@synchronized
            }

            if (GpuDriverHelper.isMaliGpu() || GpuDriverHelper.isXclipseGpu()) {
                Log.info("[GpuDriverHelper] Mali or Samsung Xclipse GPU detected; skipping Turnip custom driver auto-upgrade.")
                prefs.edit().putBoolean(PREF_DRIVER_MIGRATED_13_V1, true).apply()
                return
            }

            GpuDriverHelper.initializeDirectories()
            val storageDir = File(GpuDriverHelper.driverStoragePath)
            val driver13FileName = DriverRepositoryCatalog.CURRENT_STORM_DRIVER_FILENAME
            val targetDriver13 = File(storageDir, driver13FileName)

            val currentSelectedPath = GpuDriverHelper.readSelectedDriverPath()
            val hadOlderStormSelected = currentSelectedPath.contains("10.0.0", ignoreCase = true) ||
                currentSelectedPath.contains("11.0.0", ignoreCase = true) ||
                currentSelectedPath.contains("12.0.0", ignoreCase = true) ||
                currentSelectedPath.contains("STORM_DRIVER_10", ignoreCase = true) ||
                currentSelectedPath.contains("STORM_DRIVER_11", ignoreCase = true) ||
                currentSelectedPath.contains("STORM_DRIVER_12", ignoreCase = true)

            val kgslExists = File("/sys/class/kgsl/kgsl-3d0/gpu_model").exists()
            val hardwareQcom = Build.HARDWARE.contains("qcom", ignoreCase = true) ||
                Build.BOARD.contains("qcom", ignoreCase = true) ||
                Build.MANUFACTURER.contains("qualcomm", ignoreCase = true)
            val socQcom = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                try {
                    Build.SOC_MANUFACTURER.contains("qualcomm", ignoreCase = true)
                } catch (e: Exception) {
                    Log.warning("[GpuDriverHelper] SOC_MANUFACTURER check failed: ${e.message}")
                    false
                }
            } else {
                false
            }
            val adrenoGpu = try {
                GpuDriverHelper.isAdrenoGpu()
            } catch (e: Exception) {
                Log.warning("[GpuDriverHelper] isAdrenoGpu probe failed: ${e.message}")
                false
            }
            val hadStormInstalled = hadOlderStormSelected ||
                currentSelectedPath.contains("STORM_DRIVER", ignoreCase = true) ||
                try {
                    val meta = GpuDriverHelper.installedCustomDriverData
                    meta.name?.contains("STORM", ignoreCase = true) == true ||
                        meta.version?.contains("STORM", ignoreCase = true) == true
                } catch (e: Exception) {
                    Log.warning("[GpuDriverHelper] Installed metadata check failed: ${e.message}")
                    false
                }

            val isEligible = kgslExists || hardwareQcom || socQcom || adrenoGpu || hadStormInstalled
            if (!isEligible) {
                return@synchronized
            }

            val primaryExternalDir = File("/storage/emulated/0/STORM SWITCH/gpu_drivers")
            val primaryDriver13 = File(primaryExternalDir, driver13FileName)

            if (!targetDriver13.exists() || targetDriver13.length() < 1024L) {
                if (primaryDriver13.exists() && primaryDriver13.length() > 1024L) {
                    try {
                        if (!storageDir.exists()) storageDir.mkdirs()
                        primaryDriver13.copyTo(targetDriver13, overwrite = true)
                        Log.info("[GpuDriverHelper] Synced existing $driver13FileName from external storage to internal storage")
                    } catch (e: IOException) {
                        Log.warning("[GpuDriverHelper] Failed to sync external driver 13: ${e.message}")
                    }
                }
            }

            val candidateDirs = listOfNotNull(
                storageDir,
                DirectoryInitialization.userDirectory?.let { File(it, "gpu_drivers") },
                primaryExternalDir,
                File("/sdcard/STORM SWITCH/gpu_drivers")
            ).distinct()

            var foundDriver13: File? = null
            for (dir in candidateDirs) {
                if (!dir.exists() || !dir.isDirectory) continue
                val candidate = File(dir, driver13FileName)
                if (candidate.exists() && candidate.length() > 1024L) {
                    foundDriver13 = candidate
                    break
                }
                val any13 = dir.listFiles { f -> f.isFile && f.name.startsWith("STORM_DRIVER_13", ignoreCase = true) && f.name.endsWith(".zip", ignoreCase = true) }
                if (!any13.isNullOrEmpty()) {
                    foundDriver13 = any13.first()
                    break
                }
            }

            val isSystemDefault = currentSelectedPath.isEmpty() || !File(currentSelectedPath).exists()
            val installedMeta = GpuDriverHelper.installedCustomDriverData
            val is13Installed = (installedMeta.version?.contains("13.0") == true || installedMeta.name?.contains("13.0") == true) &&
                File(GpuDriverHelper.driverInstallationPath!!, "meta.json").exists()

            if (foundDriver13 != null) {
                if (isDriverBlacklisted(foundDriver13.absolutePath) ||
                    isDriverBlacklisted("STORM_DRIVER_13") ||
                    isDriverBlacklisted("vulkan.adreno_gen8.so")
                ) {
                    Log.warning("[GpuDriverHelper] Skipping auto-upgrade to STORM DRIVER 13.0.0 because it previously crashed and is blacklisted")
                    return@synchronized
                }
                val isCustomThirdPartySelected = !isSystemDefault &&
                    !hadOlderStormSelected &&
                    !currentSelectedPath.contains("STORM_DRIVER", ignoreCase = true) &&
                    installedMeta.name?.contains("STORM", ignoreCase = true) != true &&
                    installedMeta.version?.contains("STORM", ignoreCase = true) != true
                val shouldActivate = hadOlderStormSelected || isSystemDefault ||
                    (!is13Installed && !isCustomThirdPartySelected)
                if (shouldActivate) {
                    val finalDriverFile = if (foundDriver13.canonicalPath == targetDriver13.canonicalPath) {
                        foundDriver13
                    } else {
                        try {
                            foundDriver13.copyTo(targetDriver13, overwrite = true)
                            targetDriver13
                        } catch (e: IOException) {
                            Log.warning("[GpuDriverHelper] Failed to copy found driver 13 to target: ${e.message}")
                            foundDriver13
                        }
                    }

                    if (installCustomDriver(finalDriverFile)) {
                        val destDir = File(GpuDriverHelper.driverInstallationPath!!)
                        extractAllDriverFiles(finalDriverFile, destDir)
                        writeActiveDriverMarker(finalDriverFile.absolutePath)
                        StringSetting.DRIVER_PATH.global = true
                        StringSetting.DRIVER_PATH.setString(finalDriverFile.absolutePath)
                        NativeConfig.saveGlobalConfig()
                        try {
                            prefs
                                .edit()
                                .putString("driver_path", finalDriverFile.absolutePath)
                                .putString("driver_data", finalDriverFile.absolutePath)
                                .putBoolean(PREF_DRIVER_MIGRATED_13_V1, true)
                                .apply()
                        } catch (e: Exception) {
                            Log.warning("[GpuDriverHelper] Failed to persist driver 13 prefs: ${e.message}")
                        }
                        Log.info("[GpuDriverHelper] Auto-upgraded to STORM DRIVER 13.0.0 at ${finalDriverFile.absolutePath}")
                    }
                } else if (is13Installed && !isSystemDefault) {
                    prefs.edit().putBoolean(PREF_DRIVER_MIGRATED_13_V1, true).apply()
                }
            } else if ((hadOlderStormSelected || hadStormInstalled) &&
                !isDriverBlacklisted("STORM_DRIVER_13") &&
                !isDriverBlacklisted("vulkan.adreno_gen8.so")
            ) {
                triggerAsyncStormDriver13Fetch(context, targetDriver13)
            }
        } catch (e: Exception) {
            Log.warning("[GpuDriverHelper] checkAndAutoUpgradeStormDriver failed: ${e.message}")
        }
    }

    private fun triggerAsyncStormDriver13Fetch(context: Context, targetDriver13: File) {
        if (driver13FetchStarted) return
        driver13FetchStarted = true
        Thread {
            try {
                val urls = listOf(
                    "https://stormgamesworld.ru/uploads/programs/STORM_DRIVER/${DriverRepositoryCatalog.CURRENT_STORM_DRIVER_FILENAME}",
                    "https://github.com/ReiKatari/STORM_DRIVER/releases/download/${DriverRepositoryCatalog.CURRENT_STORM_DRIVER_VERSION}/${DriverRepositoryCatalog.CURRENT_STORM_DRIVER_FILENAME}"
                )
                targetDriver13.parentFile?.mkdirs()
                val tmpFile = File(targetDriver13.parentFile, "${DriverRepositoryCatalog.CURRENT_STORM_DRIVER_FILENAME}.tmp")
                var fetched = false
                for (urlStr in urls) {
                    try {
                        val conn = URL(urlStr).openConnection() as HttpURLConnection
                        conn.connectTimeout = 8000
                        conn.readTimeout = 25000
                        conn.instanceFollowRedirects = true
                        conn.setRequestProperty("User-Agent", StormNetwork.USER_AGENT)
                        if (conn.responseCode in 200..299) {
                            val headerSha = conn.getHeaderField("X-Checksum-Sha256")
                            conn.inputStream.use { inp ->
                                tmpFile.outputStream().use { out -> inp.copyTo(out) }
                            }
                            if (tmpFile.exists() && tmpFile.length() > 1_000_000L &&
                                verifyDriverArchiveIntegrity(tmpFile, headerSha)
                            ) {
                                fetched = true
                            }
                        }
                        conn.disconnect()
                        if (fetched) break
                    } catch (e: Exception) {
                        Log.warning("[GpuDriverHelper] Driver 13 fetch attempt failed for $urlStr: ${e.message}")
                    }
                }
                if (fetched) {
                    if (targetDriver13.exists()) targetDriver13.delete()
                    val moved = tmpFile.renameTo(targetDriver13) || try {
                        tmpFile.copyTo(targetDriver13, overwrite = true)
                        tmpFile.delete()
                        true
                    } catch (e: IOException) {
                        Log.warning("[GpuDriverHelper] Driver 13 move/copy failed: ${e.message}")
                        false
                    }
                    if (moved) {
                        Log.info("[GpuDriverHelper] Background fetched STORM_DRIVER_13.0.0.zip; activating...")
                        checkAndAutoUpgradeStormDriver(context)
                    }
                } else {
                    tmpFile.delete()
                }
            } catch (e: Exception) {
                Log.warning("[GpuDriverHelper] Background driver 13 fetch failed: ${e.message}")
            }
        }.apply {
            name = "StormDriver13Fetch"
            isDaemon = true
            start()
        }
    }

    fun ensureStormDriverReadyForLaunch(context: Context = YuzuApplication.appContext): Boolean = synchronized(GpuDriverHelper.driverLock) {
        return@synchronized try {
            GpuDriverHelper.initializeDirectories()
            if (recoverFromInflightDriverCrashIfNeeded(context)) {
                return@synchronized false
            }

            val prefs = androidx.preference.PreferenceManager.getDefaultSharedPreferences(context)
            var currentPath = GpuDriverHelper.readSelectedDriverPath()
            if (currentPath.isBlank() &&
                (!prefs.getBoolean(GpuDriverHelper.PREF_USER_EXPLICIT_SYSTEM_DRIVER, false) ||
                    !prefs.getBoolean(PREF_DRIVER_MIGRATED_13_V1, false)) &&
                !GpuDriverHelper.isMaliGpu() && !GpuDriverHelper.isXclipseGpu()
            ) {
                checkAndAutoUpgradeStormDriver(context)
                currentPath = GpuDriverHelper.readSelectedDriverPath()
            }

            if (currentPath.isBlank()) {
                GpuDriverHelper.initializeDriverParameters()
                return@synchronized false
            }

            if (isDriverBlacklisted(currentPath)) {
                Log.warning("[GpuDriverHelper] Active driver is blacklisted after previous crash; falling back to System Vulkan")
                StringSetting.DRIVER_PATH.global = true
                StringSetting.DRIVER_PATH.setString("")
                NativeConfig.saveGlobalConfig()
                installDefaultDriver()
                return@synchronized false
            }

            val driverFile = File(currentPath)
            if (!driverFile.exists()) {
                GpuDriverHelper.initializeDriverParameters()
                return@synchronized false
            }

            val installDir = GpuDriverHelper.driverInstallationPath?.let { File(it) }
            val hasSo = installDir?.listFiles()?.any { f -> f.isFile && f.name.endsWith(".so", ignoreCase = true) } == true
            val markerMatches = installDir?.let {
                val m = File(it, GpuDriverHelper.ACTIVE_DRIVER_MARKER)
                m.exists() && runCatching { m.readText(Charsets.UTF_8).trim().equals(driverFile.absolutePath, ignoreCase = true) }.getOrDefault(false)
            } == true

            if (!hasSo || !markerMatches || GpuDriverHelper.installedCustomDriverData.libraryName.isNullOrEmpty()) {
                installCustomDriver(driverFile)
            } else {
                GpuDriverHelper.initializeDriverParameters()
            }
            true
        } catch (e: Exception) {
            Log.warning("[GpuDriverHelper] ensureStormDriverReadyForLaunch failed: ${e.message}")
            false
        }
    }

    fun getMetadataFromZip(driver: File): GpuDriverMetadata {
        if (!driver.exists()) {
            return GpuDriverMetadata()
        }

        try {
            ZipFile(driver).use { zf ->
                val entries = zf.entries()
                while (entries.hasMoreElements()) {
                    val entry = entries.nextElement()
                    val entryName = entry.name.substringAfterLast('/')
                    if (!entry.isDirectory && (entryName.equals("meta.json", ignoreCase = true) || (entryName.endsWith(".json", ignoreCase = true) && !entryName.contains(".metadata.")))) {
                        zf.getInputStream(entry).use {
                            val meta = GpuDriverMetadata(it, entry.size)
                            if (meta.name != null) {
                                return meta
                            }
                        }
                    }
                }
            }
        } catch (e: ZipException) {
            Log.warning("[GpuDriverHelper] Invalid driver zip ${driver.name}: ${e.message}")
        } catch (e: FileNotFoundException) {
            Log.warning("[GpuDriverHelper] Driver zip not found ${driver.name}: ${e.message}")
        } catch (e: IOException) {
            Log.warning("[GpuDriverHelper] Failed reading driver zip ${driver.name}: ${e.message}")
        }
        return GpuDriverMetadata()
    }

    fun isDriverZipInstalledByName(fileName: String): Boolean {
        val baseName = fileName.substringAfterLast('/')
            .substringAfterLast('\\')
        val candidate = File("${GpuDriverHelper.driverStoragePath}$baseName")
        if (!candidate.exists() || candidate.length() == 0L) return false
        val metadata = getMetadataFromZip(candidate)
        return metadata.name != null
    }

    fun applyDriverGloballyToAllCustomConfigs(driverPath: String? = null) {
        val userDir = DirectoryInitialization.userDirectory ?: return
        val customDir = File(userDir, "config/custom")
        if (!customDir.exists() || !customDir.isDirectory) return

        val iniFiles = customDir.listFiles { file -> file.isFile && file.extension.equals("ini", ignoreCase = true) } ?: return
        for (iniFile in iniFiles) {
            try {
                val lines = iniFile.readLines()
                val newLines = mutableListOf<String>()
                var inGpuDriverSection = false
                var hasGpuDriverSection = false

                for (line in lines) {
                    val trimmed = line.trim()
                    if (trimmed.startsWith("[") && trimmed.endsWith("]")) {
                        if (inGpuDriverSection) {
                            newLines.add("driver_path\\use_global=true")
                            inGpuDriverSection = false
                        }
                        val isGpuDriver = trimmed.equals("[GpuDriver]", ignoreCase = true)
                        if (isGpuDriver) {
                            hasGpuDriverSection = true
                            inGpuDriverSection = true
                            newLines.add("[GpuDriver]")
                            continue
                        }
                    }

                    if (trimmed.startsWith("driver_path", ignoreCase = true)) {
                        continue
                    }

                    newLines.add(line)
                }

                if (inGpuDriverSection) {
                    newLines.add("driver_path\\use_global=true")
                } else if (!hasGpuDriverSection) {
                    newLines.add("")
                    newLines.add("[GpuDriver]")
                    newLines.add("driver_path\\use_global=true")
                }

                iniFile.writeText(newLines.joinToString("\n"))
            } catch (e: IOException) {
                Log.warning("[GpuDriverHelper] Failed updating global driver in ${iniFile.name}: ${e.message}")
            }
        }
    }

    fun savePerGameDriver(game: Game, driverPath: String) {
        try {
            val iniFile = SettingsFile.getCustomSettingsFile(game)
            if (!iniFile.exists()) {
                iniFile.parentFile?.mkdirs()
                iniFile.createNewFile()
            }
            val lines = if (iniFile.length() > 0) iniFile.readLines() else emptyList()
            val newLines = mutableListOf<String>()
            var inGpuDriverSection = false
            var hasGpuDriverSection = false

            for (line in lines) {
                val trimmed = line.trim()
                if (trimmed.startsWith("# STORM_AUTO_GAME_FIX_TEMPORARY") ||
                    trimmed.contains("Auto-generated by STORM SWITCH GameFix")) {
                    continue
                }

                if (trimmed.startsWith("[") && trimmed.endsWith("]")) {
                    if (inGpuDriverSection) {
                        newLines.add("driver_path = $driverPath")
                        newLines.add("driver_path\\use_global = false")
                        newLines.add("driver_path\\default = false")
                        inGpuDriverSection = false
                    }
                    val isGpuDriver = trimmed.equals("[GpuDriver]", ignoreCase = true)
                    if (isGpuDriver) {
                        hasGpuDriverSection = true
                        inGpuDriverSection = true
                        newLines.add("[GpuDriver]")
                        continue
                    }
                }

                if (inGpuDriverSection && trimmed.startsWith("driver_path", ignoreCase = true)) {
                    continue
                }

                newLines.add(line)
            }

            if (inGpuDriverSection) {
                newLines.add("driver_path = $driverPath")
                newLines.add("driver_path\\use_global = false")
                newLines.add("driver_path\\default = false")
            } else if (!hasGpuDriverSection) {
                if (newLines.isNotEmpty() && newLines.last().isNotBlank()) {
                    newLines.add("")
                }
                newLines.add("[GpuDriver]")
                newLines.add("driver_path = $driverPath")
                newLines.add("driver_path\\use_global = false")
                newLines.add("driver_path\\default = false")
            }

            iniFile.writeText(newLines.joinToString("\n"))
            Log.info("[GpuDriverHelper] Explicitly saved per-game driver for ${game.title}: $driverPath")
        } catch (e: Exception) {
            Log.error("[GpuDriverHelper] Failed to save per-game driver for ${game.title}: ${e.message}")
        }
    }

    fun resetPerGameDriverToGlobal(game: Game) {
        try {
            val iniFile = SettingsFile.getCustomSettingsFile(game)
            if (!iniFile.exists() || iniFile.length() == 0L) return
            val lines = iniFile.readLines()
            val newLines = mutableListOf<String>()
            var inGpuDriverSection = false
            var hasGpuDriverSection = false

            for (line in lines) {
                val trimmed = line.trim()
                if (trimmed.startsWith("[") && trimmed.endsWith("]")) {
                    if (inGpuDriverSection) {
                        newLines.add("driver_path\\use_global = true")
                        inGpuDriverSection = false
                    }
                    val isGpuDriver = trimmed.equals("[GpuDriver]", ignoreCase = true)
                    if (isGpuDriver) {
                        hasGpuDriverSection = true
                        inGpuDriverSection = true
                        newLines.add("[GpuDriver]")
                        continue
                    }
                }

                if (inGpuDriverSection && trimmed.startsWith("driver_path", ignoreCase = true)) {
                    continue
                }

                newLines.add(line)
            }

            if (inGpuDriverSection) {
                newLines.add("driver_path\\use_global = true")
            } else if (!hasGpuDriverSection) {
                if (newLines.isNotEmpty() && newLines.last().isNotBlank()) {
                    newLines.add("")
                }
                newLines.add("[GpuDriver]")
                newLines.add("driver_path\\use_global = true")
            }

            iniFile.writeText(newLines.joinToString("\n"))
            Log.info("[GpuDriverHelper] Explicitly reset per-game driver to global for ${game.title}")
        } catch (e: Exception) {
            Log.error("[GpuDriverHelper] Failed to reset per-game driver for ${game.title}: ${e.message}")
        }
    }

    fun getPerGameDriver(game: Game): Pair<Boolean, String?> {
        try {
            val iniFile = SettingsFile.getCustomSettingsFile(game)
            if (!iniFile.exists() || iniFile.length() == 0L) {
                return Pair(true, null)
            }
            var inGpuDriver = false
            var useGlobal = true
            var pathInIni: String? = null
            for (line in iniFile.readLines()) {
                val trimmed = line.trim()
                if (trimmed.isEmpty() || trimmed.startsWith("#") || trimmed.startsWith(";")) {
                    continue
                }
                if (trimmed.startsWith("[") && trimmed.endsWith("]")) {
                    inGpuDriver = trimmed.equals("[GpuDriver]", ignoreCase = true)
                    continue
                }
                if (inGpuDriver && trimmed.contains("=")) {
                    val key = trimmed.substringBefore("=").trim()
                    val value = trimmed.substringAfter("=").trim().removeSurrounding("\"", "\"")
                    if (key.equals("driver_path\\use_global", ignoreCase = true)) {
                        useGlobal = value.equals("true", ignoreCase = true)
                    } else if (key.equals("driver_path", ignoreCase = true)) {
                        pathInIni = value
                    }
                }
            }
            return Pair(useGlobal, pathInIni)
        } catch (e: Exception) {
            Log.error("[GpuDriverHelper] Failed to read per-game driver for ${game.title}: ${e.message}")
            return Pair(true, null)
        }
    }
}
