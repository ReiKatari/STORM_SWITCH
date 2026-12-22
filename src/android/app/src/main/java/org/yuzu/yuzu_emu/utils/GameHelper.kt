// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package org.yuzu.yuzu_emu.utils

import android.content.Context
import android.content.SharedPreferences
import android.net.Uri
import android.provider.DocumentsContract
import androidx.preference.PreferenceManager
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json
import java.io.File
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.model.Game
import org.yuzu.yuzu_emu.model.GameDir
import org.yuzu.yuzu_emu.model.MinimalDocumentFile
import androidx.core.content.edit
import androidx.core.net.toUri
import java.util.Locale
import java.util.concurrent.Callable
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Future
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.ThreadPoolExecutor
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting

object GameHelper {
    private const val KEY_OLD_GAME_PATH = "game_path"
    const val KEY_GAMES = "Games"
    private const val GAMES_CACHE_FILENAME = "games_cache.json"
    private val cacheFileLock = Any()
    private val cacheJson = Json {
        ignoreUnknownKeys = true
        encodeDefaults = false
    }

    private val mountedGameFolderStamps = ConcurrentHashMap<String, Long>()
    private val mountedGamePaths = ConcurrentHashMap.newKeySet<String>()
    private val mountedProviderUris = ConcurrentHashMap.newKeySet<String>()
    @Volatile private var lastMountedContentEnvStamp: Long = 0L
    @Volatile private var lastMountedExternalEnvStamp: Long = 0L
    @Volatile private var lastMountedExternalDirsKey: String = ""

    private fun resetMountedContentTracking() {
        lastMountedContentEnvStamp = 0L; lastMountedExternalEnvStamp = 0L; lastMountedExternalDirsKey = ""
        mountedGameFolderStamps.clear(); mountedGamePaths.clear(); mountedProviderUris.clear()
    }

    private fun getGameFolderKey(gameUri: Uri): String? =
        if (gameUri.scheme == "content") getParentDocumentUri(gameUri)?.toString()
        else File(gameUri.path ?: gameUri.toString()).parentFile?.absolutePath

    fun reinitializeSystem() { resetMountedContentTracking(); NativeLibrary.initializeSystem(true) }

    private val ignoredDirectoryNames: Set<String> = setOf(
        "work", "romfs", "cheats", "mods", "load", "atmosphere",
        ".git", "cache", "shaders", "screenshots", "backup", "textures",
        "android", "dcim", "pictures", "movies", "music", "podcasts",
        "ringtones", "alarms", "notifications", "whatsapp", "telegram",
        ".thumbnails", ".trash", "\$recycle.bin", "system volume information",
        "lost.dir"
    )

    fun isIgnoredDirectory(name: String): Boolean {
        val clean = name.trim().lowercase(Locale.ROOT)
        return ignoredDirectoryNames.contains(clean) || clean.startsWith(".")
    }

    private fun getDirectoryKey(uri: Uri): String {
        return try {
            if (uri.scheme == "file" || !uri.toString().startsWith("content://")) {
                val path = if (uri.scheme == "file") uri.path ?: "" else uri.toString()
                File(path).canonicalPath
            } else {
                val realPath = PathUtil.getPathFromUri(uri)
                if (!realPath.isNullOrEmpty()) {
                    File(realPath).canonicalPath
                } else {
                    uri.toString()
                }
            }
        } catch (_: Exception) {
            uri.toString()
        }
    }

    private fun extractFastFilename(rawPath: String): String {
        if (rawPath.isEmpty()) return ""
        if (!rawPath.startsWith("content://")) {
            val clean = if (rawPath.startsWith("file://")) {
                runCatching { rawPath.toUri().path }.getOrNull() ?: Uri.decode(rawPath.substring(7))
            } else {
                rawPath
            }
            return File(clean).name
        }
        val uri = rawPath.toUri()
        val docId = runCatching { DocumentsContract.getDocumentId(uri) }.getOrNull()
        if (!docId.isNullOrEmpty()) {
            val leaf = docId.substringAfterLast('/').substringAfterLast(':')
            if (leaf.isNotEmpty() && leaf.contains('.')) {
                return leaf
            }
        }
        val realPath = PathUtil.getPathFromUri(uri)
        if (!realPath.isNullOrEmpty()) {
            val leaf = File(realPath).name
            if (leaf.isNotEmpty() && leaf.contains('.')) {
                return leaf
            }
        }
        return try {
            FileUtil.getFilename(uri)
        } catch (e: Exception) {
            Log.error("[GameHelper] Error extracting filename for $rawPath: ${e.message}")
            ""
        }
    }

    private fun getExtensionFast(item: MinimalDocumentFile): String {
        val name = item.filename
        if (name.isNotEmpty()) {
            val dot = name.lastIndexOf('.')
            return if (dot >= 0 && dot < name.length - 1) {
                name.substring(dot + 1).lowercase(Locale.ROOT)
            } else {
                ""
            }
        }
        return FileUtil.getExtension(item.uri).lowercase(Locale.ROOT)
    }

    private data class ScanRoot(
        val uri: Uri,
        val externalDepth: Int,
        val gameDepth: Int
    )

    data class DirectoryScanDiagnostics(
        val configuredDirs: Int = 0,
        val unreadableSafDirs: Int = 0,
        val totalFilesFound: Int = 0,
        val archiveFilesCount: Int = 0,
        val unsupportedFilesCount: Int = 0,
        val unsupportedExtensions: List<String> = emptyList(),
        val missingKeysFilesCount: Int = 0,
        val updateDlcOnlyCount: Int = 0,
        val hasProdKeys: Boolean = false
    )

    @Volatile
    var lastScanDiagnostics: DirectoryScanDiagnostics = DirectoryScanDiagnostics()

    private val archiveExtensions = setOf("zip", "rar", "7z", "tar", "gz")
    private val switchEncryptedExtensions = setOf("nsp", "nsz", "xci", "xcz")

    private enum class SkipReason {
        MISSING_KEYS_OR_INVALID,
        UPDATE_OR_DLC_ONLY
    }

    private class ScanStats(
        var unreadableRoots: Int = 0,
        var totalFilesFound: Int = 0,
        var archiveFilesCount: Int = 0,
        var unsupportedFilesCount: Int = 0,
        val unsupportedExtCounts: HashMap<String, Int> = HashMap()
    ) {
        fun mergeFrom(other: ScanStats) {
            unreadableRoots += other.unreadableRoots
            totalFilesFound += other.totalFilesFound
            archiveFilesCount += other.archiveFilesCount
            unsupportedFilesCount += other.unsupportedFilesCount
            for ((ext, cnt) in other.unsupportedExtCounts) {
                unsupportedExtCounts[ext] = (unsupportedExtCounts[ext] ?: 0) + cnt
            }
        }
    }

    private fun checkProdKeysPresent(context: Context): Boolean {
        val fileExists = listOfNotNull(
            DirectoryInitialization.rawUserPath?.let { File(it, "keys/prod.keys") },
            DirectoryInitialization.userDirectory?.let { File(it, "keys/prod.keys") },
            File(android.os.Environment.getExternalStorageDirectory(), "STORM SWITCH/keys/prod.keys"),
            context.getExternalFilesDir(null)?.let { File(it, "keys/prod.keys") },
            File(context.filesDir, "keys/prod.keys")
        ).any { it.isFile && it.length() > 0L }
        if (!fileExists) {
            return runCatching { NativeLibrary.isNativeLoaded && NativeLibrary.areKeysPresent() }.getOrDefault(false)
        }
        return if (NativeLibrary.isNativeLoaded) {
            runCatching { NativeLibrary.areKeysPresent() }.getOrDefault(true)
        } else {
            true
        }
    }

    private data class SinglePassScanResult(
        val externalContainers: List<MinimalDocumentFile>,
        val gameDirContainers: List<MinimalDocumentFile>,
        val gameCandidates: List<Pair<MinimalDocumentFile, String>>,
        val stats: ScanStats = ScanStats()
    )

    private val scanExecutor: ThreadPoolExecutor by lazy {
        val workers = minOf(4, maxOf(2, Runtime.getRuntime().availableProcessors() / 2))
        val threadIndex = AtomicInteger(1)
        ThreadPoolExecutor(
            workers,
            workers,
            15L,
            TimeUnit.SECONDS,
            LinkedBlockingQueue()
        ) { runnable ->
            Thread(runnable, "StormSafScanner-${threadIndex.getAndIncrement()}").apply {
                isDaemon = true
            }
        }.apply {
            allowCoreThreadTimeOut(true)
        }
    }

    var cachedGameList = mutableListOf<Game>()

    private lateinit var preferences: SharedPreferences

    private fun computeModsDirStamp(programIdHex: String): Long {
        val basePid = getBaseProgramIdHex(programIdHex)
        if (basePid == "0" || basePid.length != 16) {
            return 0L
        }
        val userDir = DirectoryInitialization.rawUserPath ?: DirectoryInitialization.userDirectory
        if (userDir.isNullOrEmpty()) {
            return 0L
        }
        return try {
            val modDir = File(userDir, "load/$basePid")
            if (!modDir.exists() || !modDir.isDirectory) {
                0L
            } else {
                var stamp = modDir.lastModified() * 31L
                val children = modDir.listFiles()
                if (children != null) {
                    stamp = stamp * 31L + children.size.toLong()
                    for (child in children) {
                        stamp = stamp xor
                            (child.name.hashCode().toLong() * 1315423911L + child.lastModified())
                    }
                }
                if (stamp == 0L) 1L else stamp
            }
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameHelper] ${err.message ?: "error"}")
            0L
        }
    }

    private fun computeContentEnvStamp(containerStamps: Collection<String>): Long {
        var h = 1125899906842597L
        val sorted = containerStamps.sorted()
        for (entry in sorted) {
            h = h * 31L + entry.hashCode().toLong()
        }
        val userDir = DirectoryInitialization.rawUserPath ?: DirectoryInitialization.userDirectory
        if (!userDir.isNullOrEmpty()) {
            for (rel in arrayOf("nand/user/Contents/registered", "sdmc/Nintendo/Contents/registered")) {
                try {
                    val dir = File(userDir, rel)
                    if (dir.exists() && dir.isDirectory) {
                        val files = dir.listFiles()
                        h = h * 31L + dir.lastModified()
                        h = h * 31L + (files?.size?.toLong() ?: 0L)
                        if (files != null) {
                            var maxChildMtime = 0L
                            for (f in files) {
                                val m = f.lastModified()
                                if (m > maxChildMtime) {
                                    maxChildMtime = m
                                }
                            }
                            h = h * 31L + maxChildMtime
                        }
                    }
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameHelper] ${err.message ?: "error"}") }
            }
        }
        return if (h == 0L) 1L else h
    }

    fun invalidateMetadataCache(programIdHex: String? = null) {
        resetMountedContentTracking()
        val targetBasePid = programIdHex?.let { getBaseProgramIdHex(it) }
        for (game in cachedGameList) {
            if (targetBasePid == null || getBaseProgramIdHex(game.programIdHex) == targetBasePid) {
                game.modsStamp = -1L
                game.metadataEnvStamp = 0L
            }
        }
    }

    private fun getGamesCacheFile(context: Context = YuzuApplication.appContext): File =
        File(context.filesDir, GAMES_CACHE_FILENAME)

    /**
     * B-05: Loads cached games from a dedicated JSON file in filesDir (always called on
     * Dispatchers.IO). On first run after upgrade, seamlessly migrates and purges the legacy
     * SharedPreferences KEY_GAMES StringSet so default SharedPreferences XML stays small.
     */
    fun loadCachedGamesFromDisk(context: Context = YuzuApplication.appContext): List<Game> =
        synchronized(cacheFileLock) {
            val cacheFile = getGamesCacheFile(context)
            if (cacheFile.exists() && cacheFile.isFile && cacheFile.length() > 0L) {
                try {
                    val decoded = cacheJson.decodeFromString<List<Game>>(
                        cacheFile.readText(Charsets.UTF_8)
                    )
                    return@synchronized decoded.mapNotNull { game ->
                        if (!isUpdateOrDlcPath(game.path) && !isUpdateOrDlcPath(game.title)) {
                            upgradeGameVersionIfNeeded(game, allowNativeQuery = false)
                        } else {
                            null
                        }
                    }
                } catch (e: Exception) {
                    Log.error("[GameHelper] Failed to read $GAMES_CACHE_FILENAME: ${e.message}")
                }
            }

            // One-time migration from legacy SharedPreferences StringSet
            val prefs = PreferenceManager.getDefaultSharedPreferences(context)
            val legacySet = prefs.getStringSet(KEY_GAMES, null)
            if (legacySet.isNullOrEmpty()) {
                return@synchronized emptyList()
            }

            val migrated = ArrayList<Game>(legacySet.size)
            for (item in legacySet) {
                try {
                    val game = cacheJson.decodeFromString<Game>(item)
                    if (!isUpdateOrDlcPath(game.path) && !isUpdateOrDlcPath(game.title)) {
                        migrated.add(upgradeGameVersionIfNeeded(game, allowNativeQuery = false))
                    }
                } catch (e: Exception) {
                    Log.error("[GameHelper] Error migrating legacy cached game: ${e.message}")
                }
            }
            if (migrated.isNotEmpty()) {
                saveCachedGamesToDisk(migrated, context)
            } else {
                prefs.edit().remove(KEY_GAMES).apply()
            }
            migrated
        }

    fun saveCachedGamesToDisk(games: List<Game>, context: Context = YuzuApplication.appContext) =
        synchronized(cacheFileLock) {
            val cacheFile = getGamesCacheFile(context)
            val tmpFile = File(context.filesDir, "$GAMES_CACHE_FILENAME.tmp")
            try {
                cacheFile.parentFile?.mkdirs()
                val encoded = cacheJson.encodeToString(games)
                tmpFile.writeText(encoded, Charsets.UTF_8)
                if (!tmpFile.renameTo(cacheFile)) {
                    cacheFile.delete()
                    if (!tmpFile.renameTo(cacheFile)) {
                        cacheFile.writeText(encoded, Charsets.UTF_8)
                        tmpFile.delete()
                    }
                }
            } catch (e: Exception) {
                Log.error("[GameHelper] Failed to write $GAMES_CACHE_FILENAME: ${e.message}")
                try {
                    tmpFile.delete()
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameHelper] ${err.message ?: "error"}") }
            }
            try {
                val prefs = PreferenceManager.getDefaultSharedPreferences(context)
                if (prefs.contains(KEY_GAMES)) {
                    prefs.edit().remove(KEY_GAMES).apply()
                }
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameHelper] ${err.message ?: "error"}") }
        }

    fun clearCachedGamesOnDisk(context: Context = YuzuApplication.appContext) =
        synchronized(cacheFileLock) {
            try {
                getGamesCacheFile(context).delete()
                File(context.filesDir, "$GAMES_CACHE_FILENAME.tmp").delete()
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameHelper] ${err.message ?: "error"}") }
            try {
                val prefs = PreferenceManager.getDefaultSharedPreferences(context)
                if (prefs.contains(KEY_GAMES)) {
                    prefs.edit().remove(KEY_GAMES).apply()
                }
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameHelper] ${err.message ?: "error"}") }
            cachedGameList.clear()
        }

    fun getGames(): List<Game> {
        val games = mutableListOf<Game>()
        val context = YuzuApplication.appContext
        preferences = PreferenceManager.getDefaultSharedPreferences(context)

        val gameDirs = mutableListOf<GameDir>()
        val seenDirUris = HashSet<String>()
        val oldGamesDir = preferences.getString(KEY_OLD_GAME_PATH, "") ?: ""
        if (oldGamesDir.isNotEmpty()) {
            gameDirs.add(GameDir(oldGamesDir, true))
            seenDirUris.add(oldGamesDir)
            preferences.edit() { remove(KEY_OLD_GAME_PATH) }
        }
        var unreadableSafDirs = 0
        NativeConfig.getGameDirs().forEach { dir ->
            if (dir.uriString.isNotBlank() && seenDirUris.add(dir.uriString)) {
                val parsedUri = runCatching { Uri.parse(dir.uriString) }.getOrNull()
                if (parsedUri != null && parsedUri.scheme == "content" && !FileUtil.isSafUriReadable(parsedUri)) {
                    unreadableSafDirs++
                    Log.warning("[GameHelper] Filtering stale/unpermitted SAF game directory: ${dir.uriString}")
                } else {
                    gameDirs.add(dir)
                }
            }
        }

        // Restore from backup if NativeConfig has no directories loaded yet
        val backupDirs = preferences.getStringSet("game_directories_backup", emptySet()) ?: emptySet()
        if (gameDirs.isEmpty() && backupDirs.isNotEmpty()) {
            backupDirs.forEach { uriStr ->
                if (uriStr.isNotBlank() && seenDirUris.add(uriStr)) {
                    val parsedUri = runCatching { Uri.parse(uriStr) }.getOrNull()
                    if (parsedUri == null || parsedUri.scheme != "content" || FileUtil.isSafUriReadable(parsedUri)) {
                        gameDirs.add(GameDir(uriStr, true))
                    } else if (parsedUri.scheme == "content") {
                        unreadableSafDirs++
                    }
                }
            }
            if (gameDirs.isNotEmpty()) {
                NativeConfig.setGameDirs(gameDirs.toTypedArray())
                NativeConfig.saveGlobalConfig()
            }
        }

        if (gameDirs.isEmpty()) {
            lastScanDiagnostics = DirectoryScanDiagnostics(
                configuredDirs = unreadableSafDirs,
                unreadableSafDirs = unreadableSafDirs,
                hasProdKeys = checkProdKeysPresent(context)
            )
            // NEVER clear persistent cache or cachedGameList when directories are temporarily empty
            if (cachedGameList.isEmpty()) {
                cachedGameList.addAll(loadCachedGamesFromDisk(context))
            }
            return cachedGameList.toList()
        } else {
            val dirSet = gameDirs.map { it.uriString }.toSet()
            preferences.edit().putStringSet("game_directories_backup", dirSet).apply()
        }

        if (cachedGameList.isEmpty()) {
            cachedGameList.addAll(loadCachedGamesFromDisk(context))
        }

        // Ensure keys are loaded so that ROM metadata can be decrypted.
        NativeLibrary.reloadKeys()
        val hasProdKeys = checkProdKeysPresent(context)

        // Reset metadata so we don't use stale information only when cache is empty
        if (cachedGameList.isEmpty()) {
            GameMetadata.resetMetadata()
            NativeLibrary.clearFilesystemProvider()
            resetMountedContentTracking()
        }

        val mountedContainerUris = ConcurrentHashMap.newKeySet<String>()
        val containerStamps = ConcurrentHashMap.newKeySet<String>()

        val discoveredUpdateVersionsByPid = mutableMapOf<String, Pair<String, String>>()
        val discoveredUpdateVersionsByTitle = mutableMapOf<String, Pair<String, String>>()

        fun recordDiscoveredVersion(rawName: String, rawPath: String) {
            val (ver, intVer) = resolveVersionFromNames(listOf(rawName, rawPath), "1.0.0", "0")
            if (isBaseVersion(ver) && (intVer.toLongOrNull() ?: 0L) <= 0L) return
            val idMatch = Regex("(?:0100|0400)[0-9a-fA-F]{12}").find(rawName) ?: Regex("(?:0100|0400)[0-9a-fA-F]{12}").find(rawPath)
            if (idMatch != null) {
                val parsed = idMatch.value.toULongOrNull(16)
                if (parsed != null && parsed != 0uL) {
                    val baseHex = String.format(Locale.ROOT, "%016X", (parsed and 0xFFFFFFFFFFFFE000uL).toLong())
                    val prev = discoveredUpdateVersionsByPid[baseHex]
                    if (prev == null || compareVersionStrings(ver, intVer, prev.first, prev.second) > 0) {
                        discoveredUpdateVersionsByPid[baseHex] = Pair(ver, intVer)
                    }
                }
            }
            val cleanT = cleanGameTitle(rawName).lowercase(Locale.ROOT).trim()
            if (cleanT.isNotEmpty()) {
                val prevT = discoveredUpdateVersionsByTitle[cleanT]
                if (prevT == null || compareVersionStrings(ver, intVer, prevT.first, prevT.second) > 0) {
                    discoveredUpdateVersionsByTitle[cleanT] = Pair(ver, intVer)
                }
            }
        }

        // Also harvest any versions from previously cached entries before filtering out standalone updates/DLCs
        cachedGameList.forEach { cg ->
            recordDiscoveredVersion(cg.title, cg.path)
            val pid = getBaseProgramIdHex(cg.programIdHex)
            if (pid != "0") {
                val prev = discoveredUpdateVersionsByPid[pid]
                if (prev == null || compareVersionStrings(cg.version, cg.internalVersion, prev.first, prev.second) > 0) {
                    discoveredUpdateVersionsByPid[pid] = Pair(cg.version, cg.internalVersion)
                }
            }
        }

        // B-06: Perform ONE unified single-pass SAF/filesystem traversal across both external
        // content directories and game directories, with parallel top-level directory scanning.
        val rootsByUri = LinkedHashMap<String, ScanRoot>()
        NativeConfig.getExternalContentDirs().forEach { externalDir ->
            if (externalDir.isNotEmpty()) {
                val existing = rootsByUri[externalDir]
                if (existing == null) {
                    rootsByUri[externalDir] = ScanRoot(externalDir.toUri(), externalDepth = 3, gameDepth = 0)
                } else {
                    rootsByUri[externalDir] = existing.copy(externalDepth = maxOf(existing.externalDepth, 3))
                }
            }
        }
        gameDirs.forEach { gameDir ->
            val scanDepth = if (gameDir.deepScan) 7 else 5
            val existing = rootsByUri[gameDir.uriString]
            if (existing == null) {
                rootsByUri[gameDir.uriString] = ScanRoot(gameDir.uriString.toUri(), externalDepth = 0, gameDepth = scanDepth)
            } else {
                rootsByUri[gameDir.uriString] = existing.copy(gameDepth = maxOf(existing.gameDepth, scanDepth))
            }
        }

        val scanResult = scanDirectoryTreesSinglePass(rootsByUri.values.toList())

        // Mount all external and game-folder content containers FIRST (zero extra SAF queries)
        // so ContentProvider knows about 100% of Updates and DLCs before querying GameMetadata!
        for (containerFile in scanResult.externalContainers) {
            val containerUri = containerFile.uri.toString()
            containerStamps.add("$containerUri|${containerFile.fileSize}|${containerFile.lastModified}")
            if (mountedContainerUris.add(containerUri)) {
                try {
                    mountedProviderUris.add(containerUri)
                    NativeLibrary.addFileToFilesystemProvider(containerUri)
                } catch (e: Exception) {
                    Log.error("[GameHelper] Failed to mount external container ${containerFile.filename}: ${e.message}")
                }
            }
        }
        for (containerFile in scanResult.gameDirContainers) {
            val containerUri = containerFile.uri.toString()
            recordDiscoveredVersion(containerFile.filename, containerUri)
            containerStamps.add("$containerUri|${containerFile.fileSize}|${containerFile.lastModified}")
            if (mountedContainerUris.add(containerUri)) {
                try {
                    mountedProviderUris.add(containerUri)
                    NativeLibrary.addGameFolderFileToFilesystemProvider(containerUri)
                } catch (e: Exception) {
                    Log.error("[GameHelper] Failed to mount container ${containerFile.filename}: ${e.message}")
                }
            }
        }

        val cachedMapByPath = cachedGameList.associateBy { it.path }
        val cachedMapByName = cachedGameList.groupBy {
            extractFastFilename(it.path)
        }.filter { it.key.isNotEmpty() && it.value.size == 1 }
         .mapValues { it.value.first() }

        // Resolve bootable base games sequentially on the caller's Dispatchers.IO thread
        // from the already-collected single-pass file list (zero extra SAF queries).
        val reusedFromCachePaths = mutableSetOf<String>()
        val missingKeysFilesCounter = AtomicInteger(0)
        val updateDlcOnlyCounter = AtomicInteger(0)
        resolveScannedGames(
            games = games,
            gameCandidates = scanResult.gameCandidates,
            cachedMapByPath = cachedMapByPath,
            cachedMapByName = cachedMapByName,
            reusedFromCachePaths = reusedFromCachePaths,
            missingKeysFilesCounter = missingKeysFilesCounter,
            updateDlcOnlyCounter = updateDlcOnlyCounter
        )

        val finalGames = deduplicateGames(games)
        val dedupFilteredOut = if (finalGames.isEmpty() && games.isNotEmpty()) {
            (games.size - finalGames.size).coerceAtLeast(0)
        } else {
            0
        }
        val topUnsupportedExts = scanResult.stats.unsupportedExtCounts.entries
            .sortedWith(compareByDescending<Map.Entry<String, Int>> { it.value }.thenBy { it.key })
            .take(5)
            .map { ".${it.key}" }
        lastScanDiagnostics = DirectoryScanDiagnostics(
            configuredDirs = gameDirs.size + unreadableSafDirs,
            unreadableSafDirs = unreadableSafDirs + scanResult.stats.unreadableRoots,
            totalFilesFound = scanResult.stats.totalFilesFound,
            archiveFilesCount = scanResult.stats.archiveFilesCount,
            unsupportedFilesCount = scanResult.stats.unsupportedFilesCount,
            unsupportedExtensions = topUnsupportedExts,
            missingKeysFilesCount = missingKeysFilesCounter.get(),
            updateDlcOnlyCount = updateDlcOnlyCounter.get() + dedupFilteredOut,
            hasProdKeys = hasProdKeys
        )
        val contentEnvStamp = computeContentEnvStamp(containerStamps)
        val extDirsKey = NativeConfig.getExternalContentDirs().joinToString("|")
        val extFromGameDirs = BooleanSetting.EXT_CONTENT_FROM_GAME_DIRS.getBoolean()
        lastMountedContentEnvStamp = contentEnvStamp
        lastMountedExternalEnvStamp = contentEnvStamp
        lastMountedExternalDirsKey = extDirsKey
        if (extFromGameDirs) {
            for (containerFile in scanResult.gameDirContainers) {
                val uri = containerFile.uri
                mountedGamePaths.add(uri.toString())
                getGameFolderKey(uri)?.let { mountedGameFolderStamps[it] = contentEnvStamp }
            }
        }

        // B-04 / M-17: Query mod counts per-game when load/<TID> changed, and batch-refresh
        // contentEnvChanged games in a single JNI pass under one s_metadata_mutex lock.
        val envChangedGames = mutableListOf<Game>()
        finalGames.forEach { game ->
            val reusedFromCache = reusedFromCachePaths.contains(game.path)
            val currentModsStamp = computeModsDirStamp(game.programIdHex)
            if (reusedFromCache && game.modsStamp != currentModsStamp) {
                val freshMods = runCatching { GameMetadata.getModCount(game.path) }.getOrDefault(0)
                if (freshMods != game.modCount) game.modCount = freshMods
            }
            game.modsStamp = currentModsStamp
            if (reusedFromCache && game.metadataEnvStamp != contentEnvStamp) {
                envChangedGames.add(game)
            }
            game.metadataEnvStamp = contentEnvStamp
        }
        fun mergeHigherVersion(game: Game, ver: String, intVer: String) {
            if (compareVersionStrings(ver, intVer, game.version, game.internalVersion) > 0) {
                if (!isBaseVersion(ver)) game.version = ver
                if ((intVer.toLongOrNull() ?: 0L) > (game.internalVersion.toLongOrNull() ?: 0L)) {
                    game.internalVersion = intVer
                }
            }
        }
        if (envChangedGames.isNotEmpty()) {
            val batch = runCatching {
                NativeLibrary.refreshGamesMetadataBatch(
                    envChangedGames.map { it.path }.toTypedArray(),
                    envChangedGames.map { it.programIdHex }.toTypedArray()
                )
            }.getOrNull()
            if (batch != null && batch.size >= envChangedGames.size * 3) {
                for (i in envChangedGames.indices) {
                    val game = envChangedGames[i]
                    val freshAddons = batch[i * 3 + 2].toIntOrNull() ?: -1
                    if (freshAddons >= 0 && freshAddons != game.addonCount) game.addonCount = freshAddons
                    mergeHigherVersion(game, batch[i * 3], batch[i * 3 + 1])
                    upgradeGameVersionIfNeeded(game, allowNativeQuery = false)
                }
            }
        }
        finalGames.forEach { game ->
            val basePid = getBaseProgramIdHex(game.programIdHex)
            discoveredUpdateVersionsByPid[basePid]?.let { mergeHigherVersion(game, it.first, it.second) }
            val cleanT = cleanGameTitle(game.title).lowercase(Locale.ROOT).trim()
            discoveredUpdateVersionsByTitle[cleanT]?.let { mergeHigherVersion(game, it.first, it.second) }
        }
        runCatching { NativeLibrary.flushRomMetadataCache() }

        // Preserve higher addon counts and versions from cached metadata across any same-ProgramID entry (O(1) lookup)
        if (cachedGameList.isNotEmpty()) {
            val cachedByBasePid = HashMap<String, Game>(cachedGameList.size)
            for (cached in cachedGameList) {
                val pid = getBaseProgramIdHex(cached.programIdHex)
                if (pid != "0") {
                    val prev = cachedByBasePid[pid]
                    if (prev == null) {
                        cachedByBasePid[pid] = cached
                    } else {
                        if (cached.addonCount > prev.addonCount) prev.addonCount = cached.addonCount
                        mergeHigherVersion(prev, cached.version, cached.internalVersion)
                    }
                }
            }
            finalGames.forEach { game ->
                val basePid = getBaseProgramIdHex(game.programIdHex)
                if (basePid != "0") {
                    cachedByBasePid[basePid]?.let { cached ->
                        if (cached.addonCount > game.addonCount) game.addonCount = cached.addonCount
                        mergeHigherVersion(game, cached.version, cached.internalVersion)
                    }
                }
            }
        }

        if (finalGames.isNotEmpty()) {
            // B-05: Persist game list atomically to filesDir JSON instead of SharedPreferences XML
            saveCachedGamesToDisk(finalGames, context)
            cachedGameList = finalGames.toMutableList()
            return finalGames
        } else {
            // Verify whether any previously cached games still actually exist on disk
            val verified = cachedGameList.filter { game ->
                try {
                    FileUtil.exists(game.path, suppressLog = true)
                } catch (_: Exception) {
                    false
                }
            }

            if (verified.isEmpty()) {
                // All games were deleted from the folder! Purge cache and clear the list
                clearCachedGamesOnDisk(context)
                return emptyList()
            }

            cachedGameList = verified.toMutableList()
            return verified
        }
    }

    fun getBaseProgramIdHex(rawHex: String): String {
        val clean = rawHex.trim().uppercase(Locale.ROOT)
        if (clean.isEmpty() || clean == "0" || clean == "0000000000000000") return "0"
        val parsed = clean.toULongOrNull(16)
        return if (parsed != null && parsed != 0uL) {
            String.format(Locale.ROOT, "%016X", (parsed and 0xFFFFFFFFFFFFE000uL).toLong())
        } else {
            clean
        }
    }

    fun compareVersionStrings(verA: String, intVerA: String, verB: String, intVerB: String): Int {
        val ivA = intVerA.trim().toLongOrNull() ?: 0L
        val ivB = intVerB.trim().toLongOrNull() ?: 0L
        if (ivA != ivB && (ivA >= 65536L || ivB >= 65536L)) {
            return ivA.compareTo(ivB)
        }
        val cleanA = verA.trim().removePrefix("v").removePrefix("V").trim()
        val cleanB = verB.trim().removePrefix("v").removePrefix("V").trim()
        val baseA = isBaseVersion(cleanA)
        val baseB = isBaseVersion(cleanB)
        if (!baseA && baseB) return 1
        if (baseA && !baseB) return -1
        val partsA = Regex("\\d+").findAll(cleanA).map { it.value.toIntOrNull() ?: 0 }.toList()
        val partsB = Regex("\\d+").findAll(cleanB).map { it.value.toIntOrNull() ?: 0 }.toList()
        val maxLen = maxOf(partsA.size, partsB.size)
        for (i in 0 until maxLen) {
            val a = if (i < partsA.size) partsA[i] else 0
            val b = if (i < partsB.size) partsB[i] else 0
            if (a != b) return a.compareTo(b)
        }
        return ivA.compareTo(ivB)
    }

    private val modTagRegex = Regex("\\[\\s*((?:MOD|PATCH|RUS PATCH|TRANSLAT|HACK|CUSTOM|UNOFFICIAL)[^\\]]*)\\]", RegexOption.IGNORE_CASE)
    private val bundleModRegex = Regex("\\+([0-9]+M)(?:[^A-Z0-9]|$)", RegexOption.IGNORE_CASE)

    private fun extractModVariantSuffix(path: String): String {
        val decoded = runCatching { Uri.decode(path) }.getOrDefault(path)
        val fname = decoded.substringAfterLast('/').substringAfterLast('\\').substringAfterLast(':')
        val tagMatch = modTagRegex.find(fname)
        if (tagMatch != null) {
            val tag = tagMatch.groupValues[1].trim().uppercase(Locale.ROOT)
            if (tag.isNotEmpty()) return "_VAR_${tag}"
        }
        val bundleMatch = bundleModRegex.find(fname)
        if (bundleMatch != null) {
            val tag = bundleMatch.groupValues[1].trim().uppercase(Locale.ROOT)
            if (tag.isNotEmpty()) return "_VAR_BUNDLE_${tag}"
        }
        return ""
    }

    fun getGameDeduplicationKey(game: Game): String {
        val ext = game.extension.uppercase(Locale.ROOT).ifEmpty { "NSP" }
        val variant = extractModVariantSuffix(game.path)
        val basePid = getBaseProgramIdHex(game.programIdHex)
        val plat = Switch2GameHelper.buildPlatformDedupPrefix(game, basePid)
        if (basePid != "0" && basePid.isNotEmpty()) {
            return "${plat}_PID_${basePid}_FMT_${ext}${variant}"
        }
        val cleanTitle = cleanGameTitle(game.title).lowercase(Locale.ROOT).trim()
        if (cleanTitle.isNotEmpty() && cleanTitle != "homebrew") {
            return "${plat}_TITLE_${cleanTitle}_FMT_${ext}${variant}"
        }
        return "${plat}_${game.path}_FMT_${ext}"
    }

    fun selectBetterGame(existing: Game, candidate: Game): Game {
        // Compute the highest version, internalVersion, and addonCount across both entries
        val bestVerPair = if (compareVersionStrings(candidate.version, candidate.internalVersion, existing.version, existing.internalVersion) > 0) {
            Pair(
                if (!isBaseVersion(candidate.version)) candidate.version else existing.version,
                if ((candidate.internalVersion.toLongOrNull() ?: 0L) >= (existing.internalVersion.toLongOrNull() ?: 0L)) candidate.internalVersion else existing.internalVersion
            )
        } else {
            Pair(
                if (!isBaseVersion(existing.version)) existing.version else candidate.version,
                if ((existing.internalVersion.toLongOrNull() ?: 0L) >= (candidate.internalVersion.toLongOrNull() ?: 0L)) existing.internalVersion else candidate.internalVersion
            )
        }
        val bestAddonCount = maxOf(existing.addonCount, candidate.addonCount)

        // Choose which entry provides the bootable base game path
        val existingIsUpdate = isUpdateOrDlcPath(existing.path) || isUpdateOrDlcPath(existing.title)
        val candidateIsUpdate = isUpdateOrDlcPath(candidate.path) || isUpdateOrDlcPath(candidate.title)

        val winner = when {
            existingIsUpdate && !candidateIsUpdate -> candidate
            !existingIsUpdate && candidateIsUpdate -> existing
            else -> {
                val cmp = compareVersionStrings(candidate.version, candidate.internalVersion, existing.version, existing.internalVersion)
                if (cmp > 0) candidate else existing
            }
        }

        winner.version = bestVerPair.first
        winner.internalVersion = bestVerPair.second
        winner.addonCount = bestAddonCount
        return winner
    }

    fun deduplicateGames(games: List<Game>): List<Game> {
        val uniqueByPidMap = linkedMapOf<String, Game>()
        games.forEach { game ->
            val key = getGameDeduplicationKey(game)
            val existing = uniqueByPidMap[key]
            if (existing == null) {
                uniqueByPidMap[key] = game
            } else {
                uniqueByPidMap[key] = selectBetterGame(existing, game)
            }
        }
        val uniqueByTitleAndFormat = linkedMapOf<String, Game>()
        uniqueByPidMap.values.forEach { game ->
            val ext = game.extension.uppercase(Locale.ROOT).ifEmpty { "NSP" }
            val variant = extractModVariantSuffix(game.path)
            val cleanTitle = cleanGameTitle(game.title).lowercase(Locale.ROOT).trim()
            val plat = Switch2GameHelper.buildPlatformDedupPrefix(game, getBaseProgramIdHex(game.programIdHex))
            val titleKey = if (cleanTitle.isNotEmpty() && cleanTitle != "homebrew") {
                "${plat}_TITLE_${cleanTitle}_FMT_${ext}${variant}"
            } else {
                getGameDeduplicationKey(game)
            }
            val existing = uniqueByTitleAndFormat[titleKey]
            if (existing == null) {
                uniqueByTitleAndFormat[titleKey] = game
            } else {
                uniqueByTitleAndFormat[titleKey] = selectBetterGame(existing, game)
            }
        }
        return uniqueByTitleAndFormat.values.filterNot { g ->
            val ext = g.extension.lowercase(Locale.ROOT)
            val isCart = ext == "xci" || ext == "xcz"
            if (isCart) return@filterNot false
            if (isUpdateOrDlcPath(g.path) || isUpdateOrDlcPath(g.title)) {
                val basePid = getBaseProgramIdHex(g.programIdHex)
                if (basePid.equals(g.programIdHex, ignoreCase = true) && g.programIdHex != "0") {
                    return@filterNot false
                }
                return@filterNot !runCatching { GameMetadata.isBaseGame(g.path) }.getOrDefault(false)
            }
            false
        }
    }

    fun restoreContentForGame(game: Game) {
        NativeLibrary.reloadKeys()
        val gameUri = Uri.parse(game.path)
        val envStamp = game.metadataEnvStamp
        val extDirsKey = NativeConfig.getExternalContentDirs().joinToString("|")
        val extEnabled = BooleanSetting.EXT_CONTENT_FROM_GAME_DIRS.getBoolean()
        val folderKey = getGameFolderKey(gameUri)
        val externalMounted = envStamp != 0L && lastMountedExternalEnvStamp == envStamp &&
            lastMountedExternalDirsKey == extDirsKey
        val folderMounted = envStamp != 0L && envStamp == lastMountedContentEnvStamp &&
            folderKey != null && mountedGameFolderStamps[folderKey] == envStamp
        if (externalMounted && (folderMounted || !extEnabled) && mountedGamePaths.contains(game.path)) return
        val mountedContainerUris = mutableSetOf<String>()
        if (!externalMounted) {
            mountExternalContentDirectories(mountedContainerUris)
            if (envStamp != 0L) {
                lastMountedExternalEnvStamp = envStamp
                lastMountedExternalDirsKey = extDirsKey
            }
        }
        if (!folderMounted) {
            mountGameFolderContent(gameUri, mountedContainerUris, force = false)
            if (extEnabled && folderKey != null && envStamp != 0L) mountedGameFolderStamps[folderKey] = envStamp
        }
        if (mountedGamePaths.add(game.path)) NativeLibrary.addFileToFilesystemProvider(game.path)
    }

    // File extensions considered as external content, buuut should
    // be done better imo.
    private val externalContentExtensions = setOf("nsp", "xci", "nsz", "xcz", "nup")

    private fun claimDepth(map: ConcurrentHashMap<String, Int>, key: String, depth: Int): Boolean {
        if (depth <= 0) return false
        while (true) {
            val prev = map[key]
            if (prev != null && prev >= depth) return false
            if (prev == null) {
                if (map.putIfAbsent(key, depth) == null) return true
            } else {
                if (map.replace(key, prev, depth)) return true
            }
        }
    }

    private fun listDirectoryCached(
        uri: Uri,
        dirCache: ConcurrentHashMap<String, Array<MinimalDocumentFile>>
    ): Array<MinimalDocumentFile>? {
        val key = getDirectoryKey(uri)
        dirCache[key]?.let { return it }
        val listed = FileUtil.listFilesOrNull(uri) ?: return null
        val prev = dirCache.putIfAbsent(key, listed)
        return prev ?: listed
    }

    private fun processDirectoryEntries(
        dirKey: String,
        entries: Array<MinimalDocumentFile>,
        extDepth: Int,
        gameDepth: Int,
        dirCache: ConcurrentHashMap<String, Array<MinimalDocumentFile>>,
        visitedExtDepth: ConcurrentHashMap<String, Int>,
        visitedGameDepth: ConcurrentHashMap<String, Int>,
        emittedExtDirs: MutableSet<String>,
        emittedGameDirs: MutableSet<String>,
        outExternalContainers: MutableList<MinimalDocumentFile>,
        outGameDirContainers: MutableList<MinimalDocumentFile>,
        outGameCandidates: MutableList<Pair<MinimalDocumentFile, String>>,
        stats: ScanStats,
        collectSubdirsInto: MutableList<ScanRoot>? = null
    ) {
        val emitExtFiles = extDepth > 0 && emittedExtDirs.add(dirKey)
        val emitGameFiles = gameDepth > 0 && emittedGameDirs.add(dirKey)
        val nextExt = if (extDepth > 1) extDepth - 1 else 0
        val nextGame = if (gameDepth > 1) gameDepth - 1 else 0

        for (item in entries) {
            runCatching {
                if (item.isDirectory) {
                    if (nextExt <= 0 && nextGame <= 0) {
                        return@runCatching
                    }
                    if (isIgnoredDirectory(item.filename)) {
                        return@runCatching
                    }
                    val childKey = getDirectoryKey(item.uri)
                    val needExt = claimDepth(visitedExtDepth, childKey, nextExt)
                    val needGame = claimDepth(visitedGameDepth, childKey, nextGame)
                    val childExtDepth = if (needExt) nextExt else 0
                    val childGameDepth = if (needGame) nextGame else 0
                    if (childExtDepth <= 0 && childGameDepth <= 0) {
                        return@runCatching
                    }
                    if (collectSubdirsInto != null) {
                        collectSubdirsInto.add(ScanRoot(item.uri, childExtDepth, childGameDepth))
                    } else {
                        val childEntries = listDirectoryCached(item.uri, dirCache) ?: return@runCatching
                        processDirectoryEntries(
                            dirKey = childKey,
                            entries = childEntries,
                            extDepth = childExtDepth,
                            gameDepth = childGameDepth,
                            dirCache = dirCache,
                            visitedExtDepth = visitedExtDepth,
                            visitedGameDepth = visitedGameDepth,
                            emittedExtDirs = emittedExtDirs,
                            emittedGameDirs = emittedGameDirs,
                            outExternalContainers = outExternalContainers,
                            outGameDirContainers = outGameDirContainers,
                            outGameCandidates = outGameCandidates,
                            stats = stats,
                            collectSubdirsInto = null
                        )
                    }
                } else {
                    if (!emitExtFiles && !emitGameFiles) {
                        return@runCatching
                    }
                    val extension = getExtensionFast(item)
                    if (emitExtFiles && externalContentExtensions.contains(extension)) {
                        outExternalContainers.add(item)
                    }
                    if (emitGameFiles) {
                        stats.totalFilesFound++
                        if (externalContentExtensions.contains(extension)) {
                            outGameDirContainers.add(item)
                        }
                        if (Game.extensions.contains(extension)) {
                            if (extension == "npdm" && !item.filename.equals("main.npdm", ignoreCase = true)) {
                                return@runCatching
                            }
                            outGameCandidates.add(Pair(item, extension))
                        } else if (archiveExtensions.contains(extension)) {
                            stats.archiveFilesCount++
                        } else if (extension.isNotEmpty() && !item.filename.startsWith(".")) {
                            stats.unsupportedFilesCount++
                            stats.unsupportedExtCounts[extension] =
                                (stats.unsupportedExtCounts[extension] ?: 0) + 1
                        }
                    }
                }
            }.onFailure { e ->
                Log.error("[GameHelper] Failed to inspect entry ${item.filename}: ${e.message}")
            }
        }
    }

    /**
     * B-06: Single-pass SAF/filesystem directory traversal with shared directory cache
     * and parallel top-level directory scanning across a bounded daemon thread pool.
     */
    private fun scanDirectoryTreesSinglePass(roots: List<ScanRoot>): SinglePassScanResult {
        if (roots.isEmpty()) {
            return SinglePassScanResult(emptyList(), emptyList(), emptyList())
        }

        val dirCache = ConcurrentHashMap<String, Array<MinimalDocumentFile>>()
        val visitedExtDepth = ConcurrentHashMap<String, Int>()
        val visitedGameDepth = ConcurrentHashMap<String, Int>()
        val emittedExtDirs = ConcurrentHashMap.newKeySet<String>()
        val emittedGameDirs = ConcurrentHashMap.newKeySet<String>()

        val externalContainers = ArrayList<MinimalDocumentFile>()
        val gameDirContainers = ArrayList<MinimalDocumentFile>()
        val gameCandidates = ArrayList<Pair<MinimalDocumentFile, String>>()
        val totalStats = ScanStats()

        // Step 1: List top-level roots once (in parallel if multiple roots) - no separate isTreeUriValid call.
        val rootListings: List<Pair<ScanRoot, Array<MinimalDocumentFile>?>> = if (roots.size >= 2) {
            val futures = roots.map { root ->
                scanExecutor.submit(Callable {
                    root to runCatching { listDirectoryCached(root.uri, dirCache) }.getOrNull()
                })
            }
            futures.mapNotNull { future ->
                runCatching { future.get() }.onFailure { e ->
                    Log.error("[GameHelper] Failed to list root directory: ${e.message}")
                }.getOrNull()
            }
        } else {
            val root = roots[0]
            listOf(root to runCatching { listDirectoryCached(root.uri, dirCache) }.getOrNull())
        }

        // Step 2: Inspect root-level entries and queue top-level subdirectories for parallel traversal.
        val queuedTopSubdirs = ArrayList<ScanRoot>()
        for ((root, topEntries) in rootListings) {
            if (topEntries == null) {
                if (root.gameDepth > 0) {
                    totalStats.unreadableRoots++
                }
                continue
            }
            val rootKey = getDirectoryKey(root.uri)
            val needExt = claimDepth(visitedExtDepth, rootKey, root.externalDepth)
            val needGame = claimDepth(visitedGameDepth, rootKey, root.gameDepth)
            val effExt = if (needExt) root.externalDepth else 0
            val effGame = if (needGame) root.gameDepth else 0
            if (effExt <= 0 && effGame <= 0) continue

            processDirectoryEntries(
                dirKey = rootKey,
                entries = topEntries,
                extDepth = effExt,
                gameDepth = effGame,
                dirCache = dirCache,
                visitedExtDepth = visitedExtDepth,
                visitedGameDepth = visitedGameDepth,
                emittedExtDirs = emittedExtDirs,
                emittedGameDirs = emittedGameDirs,
                outExternalContainers = externalContainers,
                outGameDirContainers = gameDirContainers,
                outGameCandidates = gameCandidates,
                stats = totalStats,
                collectSubdirsInto = queuedTopSubdirs
            )
        }

        if (queuedTopSubdirs.isEmpty()) {
            return SinglePassScanResult(externalContainers, gameDirContainers, gameCandidates, totalStats)
        }

        // Merge overlapping top-level subdirectories that share the same canonical directory key
        val mergedTopSubdirs = LinkedHashMap<String, ScanRoot>(queuedTopSubdirs.size)
        for (sub in queuedTopSubdirs) {
            val key = getDirectoryKey(sub.uri)
            val existing = mergedTopSubdirs[key]
            if (existing == null) {
                mergedTopSubdirs[key] = sub
            } else {
                mergedTopSubdirs[key] = existing.copy(
                    externalDepth = maxOf(existing.externalDepth, sub.externalDepth),
                    gameDepth = maxOf(existing.gameDepth, sub.gameDepth)
                )
            }
        }

        val tasks = mergedTopSubdirs.values.toList()
        if (tasks.size == 1) {
            val sub = tasks[0]
            runCatching {
                val subEntries = listDirectoryCached(sub.uri, dirCache)
                if (subEntries != null) {
                    processDirectoryEntries(
                        dirKey = getDirectoryKey(sub.uri),
                        entries = subEntries,
                        extDepth = sub.externalDepth,
                        gameDepth = sub.gameDepth,
                        dirCache = dirCache,
                        visitedExtDepth = visitedExtDepth,
                        visitedGameDepth = visitedGameDepth,
                        emittedExtDirs = emittedExtDirs,
                        emittedGameDirs = emittedGameDirs,
                        outExternalContainers = externalContainers,
                        outGameDirContainers = gameDirContainers,
                        outGameCandidates = gameCandidates,
                        stats = totalStats,
                        collectSubdirsInto = null
                    )
                }
            }.onFailure { e ->
                Log.error("[GameHelper] Error scanning directory ${sub.uri}: ${e.message}")
            }
        } else {
            // Step 3: Fan out top-level subdirectories in parallel with thread-local result lists,
            // then merge in deterministic submission order.
            val futures: List<Future<SinglePassScanResult>> = tasks.map { sub ->
                scanExecutor.submit(Callable {
                    val localExt = ArrayList<MinimalDocumentFile>()
                    val localGameContainers = ArrayList<MinimalDocumentFile>()
                    val localGameCandidates = ArrayList<Pair<MinimalDocumentFile, String>>()
                    val localStats = ScanStats()
                    runCatching {
                        val subEntries = listDirectoryCached(sub.uri, dirCache)
                        if (subEntries != null) {
                            processDirectoryEntries(
                                dirKey = getDirectoryKey(sub.uri),
                                entries = subEntries,
                                extDepth = sub.externalDepth,
                                gameDepth = sub.gameDepth,
                                dirCache = dirCache,
                                visitedExtDepth = visitedExtDepth,
                                visitedGameDepth = visitedGameDepth,
                                emittedExtDirs = emittedExtDirs,
                                emittedGameDirs = emittedGameDirs,
                                outExternalContainers = localExt,
                                outGameDirContainers = localGameContainers,
                                outGameCandidates = localGameCandidates,
                                stats = localStats,
                                collectSubdirsInto = null
                            )
                        }
                    }.onFailure { e ->
                        Log.error("[GameHelper] Error scanning directory ${sub.uri}: ${e.message}")
                    }
                    SinglePassScanResult(localExt, localGameContainers, localGameCandidates, localStats)
                })
            }

            for (future in futures) {
                runCatching { future.get() }.onSuccess { partial ->
                    externalContainers.addAll(partial.externalContainers)
                    gameDirContainers.addAll(partial.gameDirContainers)
                    gameCandidates.addAll(partial.gameCandidates)
                    totalStats.mergeFrom(partial.stats)
                }.onFailure { e ->
                    Log.error("[GameHelper] Error collecting parallel directory scan result: ${e.message}")
                }
            }
        }

        return SinglePassScanResult(externalContainers, gameDirContainers, gameCandidates, totalStats)
    }

    private fun resolveScannedGames(
        games: MutableList<Game>,
        gameCandidates: List<Pair<MinimalDocumentFile, String>>,
        cachedMapByPath: Map<String, Game>,
        cachedMapByName: Map<String, Game>,
        reusedFromCachePaths: MutableSet<String>,
        missingKeysFilesCounter: AtomicInteger,
        updateDlcOnlyCounter: AtomicInteger
    ) {
        val uncached = ArrayList<Pair<MinimalDocumentFile, String>>()
        for (candidate in gameCandidates) {
            val (it, extension) = candidate
            runCatching {
                val filePath = it.uri.toString()
                val cached = cachedMapByPath[filePath] ?: cachedMapByName[it.filename]?.let { old ->
                    if (old.path != filePath) {
                        Game(
                            title = old.title, path = filePath, programId = old.programId,
                            developer = old.developer, version = old.version,
                            internalVersion = old.internalVersion, isHomebrew = old.isHomebrew,
                            addonCount = old.addonCount, modCount = old.modCount,
                            modLabel = old.modLabel.ifBlank { Game.extractModTag(filePath, old.path, old.title) },
                            lastModified = old.lastModified, fileSize = old.fileSize,
                            modsStamp = old.modsStamp, metadataEnvStamp = old.metadataEnvStamp,
                            platformFlags = old.platformFlags
                        )
                    } else old
                }
                val isCartridge = extension == "xci" || extension == "xcz"
                val matchesSize = cached != null && (cached.fileSize <= 0L || it.fileSize <= 0L || cached.fileSize == it.fileSize)
                val matchesMtime = cached != null && (cached.lastModified <= 0L || it.lastModified <= 0L || cached.lastModified == it.lastModified)
                if (cached != null && matchesSize && matchesMtime) {
                    if (cached.fileSize <= 0L && it.fileSize > 0L) cached.fileSize = it.fileSize
                    if (cached.lastModified <= 0L && it.lastModified > 0L) cached.lastModified = it.lastModified
                    if (isCartridge || (!isUpdateOrDlcPath(filePath) && !isUpdateOrDlcPath(it.filename))) {
                        reusedFromCachePaths.add(filePath)
                        games.add(cached)
                    } else {
                        updateDlcOnlyCounter.incrementAndGet()
                    }
                    Unit
                } else {
                    uncached.add(candidate)
                    Unit
                }
            }.onFailure { e ->
                Log.error("[GameHelper] Failed to parse game ${it.filename}: ${e.message}")
            }
        }
        if (uncached.isNotEmpty()) {
            games.addAll(
                Switch2GameHelper.resolveUncachedCandidatesParallel(uncached) { doc ->
                    getGameInternal(
                        uri = doc.uri, addedToLibrary = true, registerFilesystemProvider = false,
                        lastModified = doc.lastModified, fileSize = doc.fileSize, knownFilename = doc.filename,
                        onSkipReason = { reason ->
                            when (reason) {
                                SkipReason.MISSING_KEYS_OR_INVALID -> missingKeysFilesCounter.incrementAndGet()
                                SkipReason.UPDATE_OR_DLC_ONLY -> updateDlcOnlyCounter.incrementAndGet()
                            }
                        }
                    )
                }
            )
        }
    }

    private fun mountExternalContentDirectories(
        mountedContainerUris: MutableSet<String>,
        containerStamps: MutableSet<String>? = null
    ) {
        val externalRoots = LinkedHashMap<String, ScanRoot>()
        NativeConfig.getExternalContentDirs().forEach { externalDir ->
            if (externalDir.isNotEmpty() && !externalRoots.containsKey(externalDir)) {
                externalRoots[externalDir] = ScanRoot(externalDir.toUri(), externalDepth = 3, gameDepth = 0)
            }
        }
        if (externalRoots.isEmpty()) {
            return
        }

        val scanResult = scanDirectoryTreesSinglePass(externalRoots.values.toList())
        for (containerFile in scanResult.externalContainers) {
            val containerUri = containerFile.uri.toString()
            containerStamps?.add("$containerUri|${containerFile.fileSize}|${containerFile.lastModified}")
            if (mountedContainerUris.add(containerUri)) {
                try {
                    mountedProviderUris.add(containerUri)
                    NativeLibrary.addFileToFilesystemProvider(containerUri)
                } catch (e: Exception) {
                    Log.error("[GameHelper] Failed to mount external container ${containerFile.filename}: ${e.message}")
                }
            }
        }
    }

    private fun mountGameFolderContent(gameUri: Uri, mountedContainerUris: MutableSet<String>, force: Boolean = false) {
        if (!force && !BooleanSetting.EXT_CONTENT_FROM_GAME_DIRS.getBoolean()) return
        if (gameUri.scheme == "content") {
            val parentUri = getParentDocumentUri(gameUri) ?: return
            for (item in FileUtil.listFiles(parentUri)) {
                if (item.isDirectory || !externalContentExtensions.contains(getExtensionFast(item))) continue
                val containerUri = item.uri.toString()
                if (mountedContainerUris.add(containerUri)) {
                    runCatching {
                        mountedProviderUris.add(containerUri)
                        NativeLibrary.addGameFolderFileToFilesystemProvider(containerUri)
                        mountedGamePaths.add(containerUri)
                    }.onFailure { Log.error("[GameHelper] Failed to mount container ${item.filename}: ${it.message}") }
                }
            }
            return
        }
        val parentDir = File(gameUri.path ?: gameUri.toString()).parentFile ?: return
        parentDir.listFiles()?.forEach { sibling ->
            if (!sibling.isFile || !externalContentExtensions.contains(sibling.extension.lowercase())) return@forEach
            val containerUri = Uri.fromFile(sibling).toString()
            if (mountedContainerUris.add(containerUri)) {
                mountedProviderUris.add(containerUri)
                NativeLibrary.addGameFolderFileToFilesystemProvider(containerUri)
                mountedGamePaths.add(containerUri)
            }
        }
    }

    private fun getParentDocumentUri(uri: Uri): Uri? = try {
        val documentId = DocumentsContract.getDocumentId(uri)
        val separatorIndex = documentId.lastIndexOf('/')
        if (separatorIndex == -1) {
            val colonIndex = documentId.indexOf(':')
            if (colonIndex != -1 && colonIndex < documentId.length - 1) {
                DocumentsContract.buildDocumentUriUsingTree(uri, documentId.substring(0, colonIndex + 1))
            } else null
        } else {
            DocumentsContract.buildDocumentUriUsingTree(uri, documentId.substring(0, separatorIndex))
        }
    } catch (_: Exception) { null }

    fun cleanGameTitle(rawTitle: String): String {
        var clean = rawTitle.trim()
        clean = clean.replace(Regex("\\.(nsp|nsz|xci|xcz|zip|7z)$", RegexOption.IGNORE_CASE), "").trim()
        val firstBracket = clean.indexOfAny(charArrayOf('[', '('))
        if (firstBracket > 0) {
            clean = clean.substring(0, firstBracket).trim()
        } else if (firstBracket == 0) {
            clean = clean.replace(Regex("\\[.*?\\]"), " ").replace(Regex("\\(.*?\\)"), " ").trim()
        }
        clean = clean.replace(Regex("[-_:]+$"), "").trim()
        return clean.ifEmpty { rawTitle }
    }

    fun isUpdateOrDlcPath(str: String): Boolean {
        val lower = str.lowercase(Locale.ROOT)
        // Cartridge dumps (.xci, .xcz) and Switch 2 / ExeFS packages (.nup, .npdm) are always full games, never standalone updates/DLCs
        if (lower.endsWith(".xci") || lower.endsWith(".xcz") || lower.endsWith(".nup") || lower.endsWith(".nx") || lower.endsWith(".npdm") || lower.endsWith("main.npdm")) {
            return false
        }
        val leaf = lower.substringAfterLast('/').substringAfterLast('\\')
        if (leaf.contains("[upd") || leaf.contains("(upd") ||
            leaf.contains("[update") || leaf.contains("(update") ||
            leaf.contains("[dlc") || leaf.contains("(dlc") ||
            leaf.contains("[patch") || leaf.contains("(patch")) {
            return true
        }
        // Any 16-hex Switch Title ID in the leaf filename whose last 3 hex digits are NOT 000
        // is an Update (800) or DLC (001..7FF), unless the filename explicitly marks a merged bundle (1G+)
        if (!leaf.contains("1g+")) {
            val tidMatches = Regex("""(?:0100|0400)[0-9a-fA-F]{12}""").findAll(leaf).toList()
            if (tidMatches.isNotEmpty() && tidMatches.none { it.value.endsWith("000") }) {
                return true
            }
        }
        return false
    }

    fun getGame(
        uri: Uri,
        addedToLibrary: Boolean = false,
        registerFilesystemProvider: Boolean = true,
        lastModified: Long = 0L,
        fileSize: Long = 0L,
        knownFilename: String? = null
    ): Game? = getGameInternal(
        uri = uri,
        addedToLibrary = addedToLibrary,
        registerFilesystemProvider = registerFilesystemProvider,
        lastModified = lastModified,
        fileSize = fileSize,
        knownFilename = knownFilename,
        onSkipReason = null
    )

    private fun getGameInternal(
        uri: Uri,
        addedToLibrary: Boolean = false,
        registerFilesystemProvider: Boolean = true,
        lastModified: Long = 0L,
        fileSize: Long = 0L,
        knownFilename: String? = null,
        onSkipReason: ((SkipReason) -> Unit)? = null
    ): Game? {
        val filePath = if (uri.scheme == "file") (android.net.Uri.decode(uri.path ?: uri.toString())) else uri.toString()
        val filename = if (!knownFilename.isNullOrEmpty()) knownFilename else FileUtil.getFilename(uri)
        val isCartridge = filename.endsWith(".xci", ignoreCase = true) || filename.endsWith(".xcz", ignoreCase = true) || filename.endsWith(".nup", ignoreCase = true) || filename.endsWith(".nx", ignoreCase = true) || filename.equals("main.npdm", ignoreCase = true)

        if (addedToLibrary && isUpdateOrDlcPath(filename)) {
            // If the filename clearly designates an update/DLC, double-check if it has base content
            if (!isCartridge && !GameMetadata.isBaseGame(filePath)) {
                onSkipReason?.invoke(SkipReason.UPDATE_OR_DLC_ONLY)
                return null
            }
        }
        if (!GameMetadata.getIsValid(filePath)) {
            val ext = filename.substringAfterLast('.', "").lowercase(Locale.ROOT)
            if (switchEncryptedExtensions.contains(ext)) {
                onSkipReason?.invoke(SkipReason.MISSING_KEYS_OR_INVALID)
            }
            return null
        }

        val uriKey = uri.toString()
        if (registerFilesystemProvider &&
            !mountedProviderUris.contains(filePath) &&
            !mountedProviderUris.contains(uriKey)
        ) {
            mountedProviderUris.add(filePath)
            mountedProviderUris.add(uriKey)
            NativeLibrary.addFileToFilesystemProvider(filePath)
        }

        val nacpTitle = GameMetadata.getTitle(filePath).trim()
        val useFilename = BooleanSetting.SHOW_FILENAME_AS_TITLE.getBoolean()
        val name = if (useFilename) {
            cleanGameTitle(filename)
        } else {
            if (nacpTitle.isNotEmpty()) nacpTitle else cleanGameTitle(filename)
        }

        var programId = GameMetadata.getProgramId(filePath)

        val pIdLong = programId.toULongOrNull(16)
        if (!isCartridge && pIdLong != null && pIdLong != 0uL && (pIdLong and 0xFFFuL) != 0uL) {
            onSkipReason?.invoke(SkipReason.UPDATE_OR_DLC_ONLY)
            return null // Exclude standalone Updates and DLCs from game list
        }

        // If the game's ID field is empty or zero, extract from filename or use filename without extension
        if (programId.isEmpty() || programId == "0000000000000000" || programId == "0") {
            val idMatch = Regex("""(?:0100|0400)[0-9a-fA-F]{12}""").find(filename)
            programId = if (idMatch != null) {
                idMatch.value.uppercase(Locale.ROOT)
            } else if (filename.contains(".")) {
                filename.substring(0, filename.lastIndexOf("."))
            } else {
                filename
            }
        }

        val rawVersion = GameMetadata.getVersion(filePath, false)
        val rawInternalVersion = GameMetadata.getInternalVersion(filePath)

        val decodedFilename = runCatching { Uri.decode(filename) }.getOrDefault(filename)
        val decodedFilePath = runCatching { Uri.decode(filePath) }.getOrDefault(filePath)
        val candidateNames = listOf(filename, decodedFilename, decodedFilePath, filePath)

        val (cleanVersion, cleanInternalVersion) = resolveVersionFromNames(
            candidateNames,
            rawVersion,
            rawInternalVersion
        )

        val addonCount = GameMetadata.getAddonCount(filePath)
        val finalAddonCount = if (addonCount > 0) {
            addonCount
        } else {
            cachedGameList.firstOrNull { it.path == filePath || it.programId == programId }?.addonCount ?: 0
        }

        val resolvedModCount = runCatching { GameMetadata.getModCount(filePath) }.getOrDefault(0)
        var resolvedModLabel = Game.extractModTag(decodedFilename, filename, decodedFilePath, filePath, name)
        if (resolvedModLabel.isEmpty() && resolvedModCount > 0) {
            resolvedModLabel = runCatching {
                val userDir = DirectoryInitialization.userDirectory
                val cleanTid = programId.trim().uppercase(Locale.ROOT)
                if (!userDir.isNullOrEmpty() && cleanTid.length == 16) {
                    val modParent = File("$userDir/load/$cleanTid")
                    val firstModDir = modParent.listFiles { f -> f.isDirectory && !f.name.startsWith(".") }
                        ?.sortedBy { it.name.lowercase(Locale.ROOT) }
                        ?.firstOrNull()
                    val dirName = Game.normalizeDashAscii(firstModDir?.name.orEmpty())
                    when {
                        dirName.isEmpty() -> ""
                        dirName.contains("MOD", ignoreCase = true) -> dirName.take(28)
                        else -> "MOD - $dirName".take(28)
                    }
                } else {
                    ""
                }
            }.getOrDefault("")
        }

        val actualFileSize = if (fileSize > 0L) fileSize else FileUtil.getFileSize(filePath)
        val newGame = Game(
            title = name,
            path = filePath,
            programId = programId,
            developer = GameMetadata.getDeveloper(filePath),
            version = cleanVersion,
            internalVersion = cleanInternalVersion,
            isHomebrew = GameMetadata.getIsHomebrew(filePath),
            addonCount = finalAddonCount,
            modCount = resolvedModCount,
            modLabel = resolvedModLabel,
            lastModified = lastModified,
            fileSize = actualFileSize,
            platformFlags = runCatching { GameMetadata.getPlatformFlags(filePath) }.getOrDefault(0)
        )


        if (addedToLibrary) {
            val addedTime = preferences.getLong(newGame.keyAddedToLibraryTime, 0L)
            if (addedTime == 0L) {
                preferences.edit()
                    .putLong(newGame.keyAddedToLibraryTime, System.currentTimeMillis())
                    .apply()
            }
        }

        return newGame
    }

    fun isBaseVersion(ver: String): Boolean {
        val v = ver.trim().removePrefix("v").removePrefix("V").trim()
        return v.isEmpty() || v == "0" || v == "1.0" || v == "1.0.0" || v == "1.0.0.0" || v.startsWith("0.")
    }

    fun resolveVersionFromNames(
        names: List<String>,
        currentVersion: String,
        currentInternalVersion: String
    ): Pair<String, String> {
        var cleanVersion = currentVersion.trim().removePrefix("v").removePrefix("V").trim()
        var cleanInternalVersion = currentInternalVersion.trim().removePrefix("v").removePrefix("V").trim()
        val parsedIntVer = cleanInternalVersion.toLongOrNull() ?: 0L

        // If version is base OR internal version is missing / corrupted (< 65536 for non-base), search filenames
        if (isBaseVersion(cleanVersion) || parsedIntVer < 65536L) {
            for (rawName in names) {
                if (rawName.isEmpty()) continue
                val name = rawName.substringAfterLast('/').substringAfterLast('\\')
                // 1. Paired version: e.g. "(1.0.9 - 458752 - 0100EC9010258000)" or "(4.2.1-b5628 - 0 - 01000B900D270000)" or "[1.0.9 - 458752]"
                val pairMatches = Regex("""[\[\(]([0-9]+(?:\.[0-9]+)+(?:[-_][a-zA-Z0-9_\.]+)*)\s*-\s*([0-9]+)(?:\s*-\s*[0-9A-Fa-f]+)?[\)\]]""", RegexOption.IGNORE_CASE).findAll(name)
                var foundPair = false
                for (pairMatch in pairMatches) {
                    val pVer = pairMatch.groupValues[1].trim()
                    val pIntVer = pairMatch.groupValues[2].trim()
                    if (pVer.isNotEmpty() && !isBaseVersion(pVer)) {
                        cleanVersion = pVer
                    }
                    if (pIntVer.isNotEmpty() && (cleanInternalVersion == "0" || cleanInternalVersion.isEmpty() || (cleanInternalVersion.toLongOrNull() ?: 0L) < 65536L)) {
                        val num = pIntVer.toLongOrNull() ?: 0L
                        if (num in 1..4294967295L) {
                            cleanInternalVersion = pIntVer
                        }
                    }
                    if (!isBaseVersion(cleanVersion) && (cleanInternalVersion.toLongOrNull() ?: 0L) >= 65536L) {
                        foundPair = true
                        break
                    }
                }
                if (foundPair) break

                // 2. Bracketed version: e.g. "[1.0.9]" or "(v4.2.1-b5628)" or "[Update 1.29.0]" or "[UPD 1.29.0]"
                if (isBaseVersion(cleanVersion)) {
                    val bracketMatches = Regex("""[\[\(](?:v|ver|upd|update)?\s*([0-9]+(?:\.[0-9]+)+(?:[-_][a-zA-Z0-9_\.]+)*)[\]\)]""", RegexOption.IGNORE_CASE).findAll(name)
                    for (bm in bracketMatches) {
                        val parsedVer = bm.groupValues[1].trim()
                        if (!isBaseVersion(parsedVer)) {
                            cleanVersion = parsedVer
                            break
                        }
                    }
                }

                // 3. Fallback standalone version pattern in filename
                if (isBaseVersion(cleanVersion)) {
                    val standaloneMatches = Regex("""(?:^|[-\s_\[\(])(?:v|ver|upd|update)?([0-9]+(?:\.[0-9]+)+(?:[-_][a-zA-Z0-9_\.]+)*)(?:[-\s_\]\)]|$)""", RegexOption.IGNORE_CASE).findAll(name)
                    for (sm in standaloneMatches) {
                        val parsedVer = sm.groupValues[1].trim()
                        if (!isBaseVersion(parsedVer)) {
                            cleanVersion = parsedVer
                            break
                        }
                    }
                }
            }
        }

        val currInt = cleanInternalVersion.toLongOrNull() ?: 0L
        if (currInt < 65536L) {
            for (rawName in names) {
                if (rawName.isEmpty()) continue
                val name = rawName.substringAfterLast('/').substringAfterLast('\\')
                // Require 5-9 digits to prevent matching 16-hex Title IDs!
                val intMatches = Regex("""[\[\(](?:v|ver|upd|update)?\s*(\d{5,9})[\]\)]""", RegexOption.IGNORE_CASE).findAll(name)
                for (match in intMatches) {
                    val num = match.groupValues[1].toLongOrNull() ?: 0L
                    if (num in 1..4294967295L) {
                        cleanInternalVersion = match.groupValues[1]
                        break
                    }
                }
                if ((cleanInternalVersion.toLongOrNull() ?: 0L) >= 65536L) break
            }
        }

        if (isBaseVersion(cleanVersion) && cleanInternalVersion.isNotEmpty() && cleanInternalVersion != "0") {
            val numVer = cleanInternalVersion.toLongOrNull() ?: 0L
            if (numVer > 0L) {
                val upd = numVer / 65536L
                if (upd > 0L) {
                    cleanVersion = "1.0.$upd"
                }
            }
        }

        val currentNum = cleanInternalVersion.toLongOrNull() ?: 0L
        if ((currentNum == 0L || currentNum < 65536L) && !isBaseVersion(cleanVersion)) {
            val parts = cleanVersion.split('.').mapNotNull { it.filter { c -> c.isDigit() }.toIntOrNull() }
            if (parts.size >= 4 && parts[0] == 1 && parts[1] == 0 && parts[2] == 0 && parts[3] > 0) {
                cleanInternalVersion = (parts[3] * 65536).toString()
            } else if (parts.size >= 3 && parts[0] == 1 && parts[1] == 0 && parts[2] > 0) {
                cleanInternalVersion = (parts[2] * 65536).toString()
            } else if (parts.size >= 2 && parts[0] == 1 && parts[1] > 0) {
                cleanInternalVersion = (parts[1] * 65536).toString()
            } else if (parts.isNotEmpty()) {
                val lastVal = parts.last()
                if (lastVal > 0) {
                    cleanInternalVersion = (lastVal * 65536).toString()
                }
            }
        }

        if (cleanVersion.isEmpty()) {
            cleanVersion = "1.0.0"
        }
        if (cleanInternalVersion.isEmpty()) {
            cleanInternalVersion = "0"
        }

        return Pair(cleanVersion, cleanInternalVersion)
    }

    fun upgradeGameVersionIfNeeded(game: Game, allowNativeQuery: Boolean = true): Game {
        val intVer = game.internalVersion.toLongOrNull() ?: 0L
        // Only skip if game has a real non-base internal version (>= 65536) and a valid non-base display version
        if (!isBaseVersion(game.version) && intVer >= 65536L) {
            return game
        }
        val filename = extractFastFilename(game.path)
        val decodedFilename = runCatching { Uri.decode(filename) }.getOrDefault(filename)
        val decodedFilePath = runCatching { Uri.decode(game.path) }.getOrDefault(game.path)
        val candidateNames = listOf(filename, decodedFilename, decodedFilePath, game.path)

        // Try getting fresh internal version from native metadata only when explicitly allowed
        val rawNativeInternal = if (allowNativeQuery && intVer < 65536L) {
            runCatching { GameMetadata.getInternalVersion(game.path) }.getOrDefault("")
        } else {
            game.internalVersion
        }

        val (upgradedVersion, upgradedInternalVersion) = resolveVersionFromNames(
            candidateNames,
            game.version,
            rawNativeInternal
        )

        game.version = upgradedVersion
        game.internalVersion = upgradedInternalVersion
        return game
    }
}
