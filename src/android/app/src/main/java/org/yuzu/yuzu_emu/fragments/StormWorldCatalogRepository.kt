// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import android.content.Context
import android.net.Uri
import android.os.Environment
import androidx.documentfile.provider.DocumentFile
import androidx.preference.PreferenceManager
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import okhttp3.Call
import okhttp3.ConnectionPool
import okhttp3.Dispatcher
import okhttp3.OkHttpClient
import okhttp3.Protocol
import okhttp3.Request
import org.json.JSONArray
import org.json.JSONObject
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.services.StormDownloadManager
import org.yuzu.yuzu_emu.utils.FileUtil
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.NativeConfig
import java.io.File
import java.util.Locale
import java.util.concurrent.TimeUnit

/**
 * B-08: Backend catalog repository, disk cache, CDN metadata, and installed-library indexer
 * extracted from StormGamesWorldDialogFragment.companion object.
 */
object StormWorldCatalogRepository {
    private const val CATALOG_CACHE_FILE = "storm_world_catalog_cache.json"
    private const val LOCAL_INDEX_CACHE_FILE = "sgw_local_index_v2.json"

    data class LocalGameFile(
        val name: String = "",
        val stem: String = "",
        val extension: String = "",
        val tid: String = "",
        val baseTid: String = "",
        val version: String = "",
        val internalVersion: String = "",
        val modCount: Int = 0,
        val dlcCount: Int = 0,
        val hasRus: Boolean = false,
        val cleanTitle: String = "",
        val addonCount: Int = 0
    )

    data class InstalledLibraryIndex(
        val allFiles: List<LocalGameFile> = emptyList(),
        val installedFormatsByTitleId: Map<String, Set<String>> = emptyMap(),
        val installedFormatsByTitle: Map<String, Set<String>> = emptyMap()
    )

    @Volatile
    var cachedInstalledLibraryIndex: InstalledLibraryIndex? = null
    private val cachedParsedFiles = java.util.concurrent.ConcurrentHashMap<String, LocalGameFile>()

    fun loadDiskInstalledLibraryIndex(context: Context): InstalledLibraryIndex? {
        return try {
            val file = File(context.cacheDir, LOCAL_INDEX_CACHE_FILE)
            if (!file.exists() || file.length() == 0L) return null
            val jsonStr = file.readText(Charsets.UTF_8)
            val root = JSONObject(jsonStr)
            val filesArr = root.optJSONArray("files") ?: return null
            val filesList = ArrayList<LocalGameFile>(filesArr.length())
            for (i in 0 until filesArr.length()) {
                val obj = filesArr.optJSONObject(i) ?: continue
                filesList.add(LocalGameFile(
                    name = obj.optString("name"),
                    stem = obj.optString("stem"),
                    extension = obj.optString("ext"),
                    tid = obj.optString("tid"),
                    baseTid = obj.optString("baseTid"),
                    version = obj.optString("ver"),
                    internalVersion = obj.optString("intVer"),
                    modCount = obj.optInt("mod", 0),
                    dlcCount = obj.optInt("dlc", 0),
                    hasRus = obj.optBoolean("rus", false),
                    cleanTitle = obj.optString("title"),
                    addonCount = obj.optInt("addons", 0)
                ))
            }
            val formatsTid = HashMap<String, HashSet<String>>()
            val formatsTidObj = root.optJSONObject("formatsByTid")
            if (formatsTidObj != null) {
                val keys = formatsTidObj.keys()
                while (keys.hasNext()) {
                    val k = keys.next()
                    val arr = formatsTidObj.optJSONArray(k)
                    if (arr != null) {
                        val set = HashSet<String>()
                        for (j in 0 until arr.length()) set.add(arr.optString(j))
                        formatsTid[k] = set
                    }
                }
            }
            val formatsTitle = HashMap<String, HashSet<String>>()
            val formatsTitleObj = root.optJSONObject("formatsByTitle")
            if (formatsTitleObj != null) {
                val keys = formatsTitleObj.keys()
                while (keys.hasNext()) {
                    val k = keys.next()
                    val arr = formatsTitleObj.optJSONArray(k)
                    if (arr != null) {
                        val set = HashSet<String>()
                        for (j in 0 until arr.length()) set.add(arr.optString(j))
                        formatsTitle[k] = set
                    }
                }
            }
            val idx = InstalledLibraryIndex(filesList, formatsTid, formatsTitle)
            cachedInstalledLibraryIndex = idx
            idx
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormWorldCatalogRepository] ${err.message ?: "error"}")
            null
        }
    }

    fun saveDiskInstalledLibraryIndex(context: Context, index: InstalledLibraryIndex) {
        try {
            val root = JSONObject()
            val filesArr = JSONArray()
            index.allFiles.forEach { f ->
                val obj = JSONObject()
                obj.put("name", f.name)
                obj.put("stem", f.stem)
                obj.put("ext", f.extension)
                obj.put("tid", f.tid)
                obj.put("baseTid", f.baseTid)
                obj.put("ver", f.version)
                obj.put("intVer", f.internalVersion)
                obj.put("mod", f.modCount)
                obj.put("dlc", f.dlcCount)
                obj.put("rus", f.hasRus)
                obj.put("title", f.cleanTitle)
                obj.put("addons", f.addonCount)
                filesArr.put(obj)
            }
            root.put("files", filesArr)

            val formatsTidObj = JSONObject()
            index.installedFormatsByTitleId.forEach { (k, set) ->
                val arr = JSONArray()
                set.forEach { arr.put(it) }
                formatsTidObj.put(k, arr)
            }
            root.put("formatsByTid", formatsTidObj)

            val formatsTitleObj = JSONObject()
            index.installedFormatsByTitle.forEach { (k, set) ->
                val arr = JSONArray()
                set.forEach { arr.put(it) }
                formatsTitleObj.put(k, arr)
            }
            root.put("formatsByTitle", formatsTitleObj)

            val file = File(context.cacheDir, LOCAL_INDEX_CACHE_FILE)
            val tempFile = File(context.cacheDir, "$LOCAL_INDEX_CACHE_FILE.tmp")
            tempFile.writeText(root.toString(), Charsets.UTF_8)
            tempFile.renameTo(file)
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormWorldCatalogRepository] ${err.message ?: "error"}") }
    }

    fun buildInstalledLibraryIndex(ctx: Context): InstalledLibraryIndex {
        val gameDirs = NativeConfig.getGameDirs()
        val allFiles = mutableListOf<LocalGameFile>()
        val installedFormatsByTitleId = HashMap<String, HashSet<String>>()
        val installedFormatsByTitle = HashMap<String, HashSet<String>>()

        fun extractVer(str: String): String {
            return try {
                val m = Regex("""(?:v|\-|\b)([0-9]+\.[0-9]+(?:\.[0-9]+)*)(?:\b|\]|\))""").find(str)
                m?.groupValues?.get(1)?.lowercase(Locale.ROOT) ?: ""
            } catch (_: Exception) { "" }
        }

        fun extractInternalVer(str: String): String {
            return try {
                val m = Regex("""(?:\[v?|\(v?|\bv)([0-9]{4,8})(?:\]|\)|\b)""").find(str)
                m?.groupValues?.get(1) ?: ""
            } catch (_: Exception) { "" }
        }

        fun recordInstalledFormat(tid: String, baseTid: String, title: String, cleanTitle: String, ext: String) {
            val formatClean = ext.lowercase(Locale.ROOT).removePrefix(".").trim()
            if (formatClean.isNotEmpty()) {
                if (tid.isNotEmpty() && tid != "0" && tid != "-" && tid != "-") {
                    installedFormatsByTitleId.getOrPut(tid) { HashSet() }.add(formatClean)
                }
                if (baseTid.isNotEmpty()) {
                    installedFormatsByTitleId.getOrPut(baseTid) { HashSet() }.add(formatClean)
                }
                if (title.isNotEmpty()) {
                    val norm = title.replace(Regex("""[\/:*?"<>|]"""), " ").trim().lowercase(Locale.ROOT)
                    installedFormatsByTitle.getOrPut(norm) { HashSet() }.add(formatClean)
                }
                if (cleanTitle.isNotEmpty()) {
                    val normClean = cleanTitle.replace(Regex("""[\/:*?"<>|]"""), " ").trim().lowercase(Locale.ROOT)
                    installedFormatsByTitle.getOrPut(normClean) { HashSet() }.add(formatClean)
                }
            }
        }

        val installedGames = mutableListOf<org.yuzu.yuzu_emu.model.Game>()
        try {
            if (org.yuzu.yuzu_emu.utils.GameHelper.cachedGameList.isNotEmpty()) {
                installedGames.addAll(org.yuzu.yuzu_emu.utils.GameHelper.cachedGameList)
            } else {
                installedGames.addAll(
                    org.yuzu.yuzu_emu.utils.GameHelper.loadCachedGamesFromDisk(ctx.applicationContext)
                )
            }
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormWorldCatalogRepository] ${err.message ?: "error"}") }

        installedGames.forEach { gm ->
            val uri = Uri.parse(gm.path)
            val fileName = FileUtil.getFilename(uri).lowercase(Locale.ROOT)
            val ext = (FileUtil.getExtension(uri).ifEmpty { gm.extension }).lowercase(Locale.ROOT).removePrefix(".")
            val rawTid = gm.programIdHex.trim().lowercase(Locale.ROOT)
            val num = rawTid.toULongOrNull(16) ?: 0uL
            val baseTid = if (num != 0uL) (num and 0xFFFFFFFFFFFFE000uL).toString(16).padStart(16, '0').lowercase(Locale.ROOT) else ""
            val cleanName = gm.title.replace(Regex("""[\\/:*?"<>|]"""), " ").trim().lowercase(Locale.ROOT)
            val fullCandidateStr = "$fileName ${gm.title.lowercase(Locale.ROOT)}"
            val modCount = StormWorldGameItem.extractModCount(fullCandidateStr)
            val dlcCount = StormWorldGameItem.extractDlcCount(fullCandidateStr)
            val hasRus = fullCandidateStr.contains("rus") || fullCandidateStr.contains("рус") ||
                Regex("""\[\s*ru\s*\]""").containsMatchIn(fullCandidateStr)
            val gmVerClean = gm.version.trim().lowercase(Locale.ROOT).removePrefix("v").trim()
            val gmIntVer = gm.internalVersion.trim().removePrefix("v").trim()
            val finalIntVer = if (gmIntVer.isNotEmpty() && gmIntVer != "0") {
                gmIntVer
            } else if (gmVerClean.all { it.isDigit() } && gmVerClean.length >= 4) {
                gmVerClean
            } else {
                ""
            }
            allFiles.add(
                LocalGameFile(
                    name = fileName,
                    stem = fileName.substringBeforeLast('.', fileName),
                    extension = ext,
                    tid = rawTid,
                    baseTid = baseTid,
                    version = gmVerClean,
                    internalVersion = finalIntVer,
                    modCount = modCount,
                    dlcCount = dlcCount,
                    hasRus = hasRus,
                    cleanTitle = cleanName,
                    addonCount = gm.addonCount
                )
            )
            recordInstalledFormat(rawTid, baseTid, gm.title, cleanName, ext)
        }

        fun scanDoc(doc: DocumentFile?, depth: Int) {
            if (doc == null || depth > 2) return
            doc.listFiles()?.forEach { f ->
                val entryNameLower = f.name.orEmpty().lowercase(Locale.ROOT)
                if (entryNameLower.contains("rutracker_downloads")) return@forEach
                if (f.isDirectory) {
                    scanDoc(f, depth + 1)
                } else if (f.isFile) {
                    val lower = f.name.orEmpty().lowercase(Locale.ROOT)
                    if (lower.endsWith(".nsp") || lower.endsWith(".xci") || lower.endsWith(".nsz") || lower.endsWith(".xcz")) {
                        val cacheKey = "${f.uri}|${f.length()}|${f.lastModified()}"
                        val cached = cachedParsedFiles[cacheKey]
                        if (cached != null) {
                            allFiles.add(cached)
                            recordInstalledFormat(cached.tid, cached.baseTid, cached.cleanTitle, cached.cleanTitle, cached.extension)
                            return@forEach
                        }

                        val ext = lower.substringAfterLast('.', "")
                        val stem = lower.substringBeforeLast('.')
                        val modCount = StormWorldGameItem.extractModCount(lower)
                        val dlcCount = StormWorldGameItem.extractDlcCount(lower)
                        val hasRus = lower.contains("rus") || lower.contains("рус") ||
                            Regex("""\[\s*ru\s*\]""").containsMatchIn(lower)
                        val tidMatch = Regex("""\b(01[0-9a-f]{14})\b""").find(lower) ?: Regex("""\[([0-9a-f]{16})\]""").find(lower)
                        val rawTid = tidMatch?.groupValues?.get(1)?.lowercase(Locale.ROOT) ?: ""
                        val num = rawTid.toULongOrNull(16) ?: 0uL
                        var baseTid = if (num != 0uL) (num and 0xFFFFFFFFFFFFE000uL).toString(16).padStart(16, '0').lowercase(Locale.ROOT) else ""
                        val (resolvedDispVer, resolvedIntVer) = org.yuzu.yuzu_emu.utils.GameHelper.resolveVersionFromNames(listOf(lower), extractVer(lower), extractInternalVer(lower))
                        var fileVer = resolvedDispVer
                        var fileIntVer = resolvedIntVer
                        var fileTid = rawTid
                        var fileAddonCount = 0

                        val cleanTitleStr = stem.replace(Regex("""[\\/:*?"<>|]"""), " ").trim()
                        val matchingGm = installedGames.firstOrNull { gm ->
                            val gmName = try { File(Uri.decode(gm.path)).name } catch (_: Exception) { "" }
                            gmName.equals(lower, ignoreCase = true) || (cleanTitleStr.length >= 4 && gm.title.contains(cleanTitleStr, ignoreCase = true))
                        }
                        if (matchingGm != null) {
                            if (fileTid.isEmpty()) fileTid = matchingGm.programIdHex.trim().lowercase(Locale.ROOT)
                            if (baseTid.isEmpty()) {
                                val n = fileTid.toULongOrNull(16) ?: 0uL
                                if (n != 0uL) baseTid = (n and 0xFFFFFFFFFFFFE000uL).toString(16).padStart(16, '0').lowercase(Locale.ROOT)
                            }
                            if (fileVer.isEmpty() || fileVer == "1.0.0") fileVer = matchingGm.version.trim().lowercase(Locale.ROOT).removePrefix("v").trim()
                            if (fileIntVer.isEmpty()) fileIntVer = matchingGm.internalVersion.trim().removePrefix("v").trim()
                            fileAddonCount = matchingGm.addonCount
                        }

                        val parsed = LocalGameFile(
                            name = lower,
                            stem = stem,
                            extension = ext,
                            tid = fileTid,
                            baseTid = baseTid,
                            version = fileVer,
                            internalVersion = fileIntVer,
                            modCount = modCount,
                            dlcCount = dlcCount,
                            hasRus = hasRus,
                            cleanTitle = cleanTitleStr,
                            addonCount = fileAddonCount
                        )
                        cachedParsedFiles[cacheKey] = parsed
                        allFiles.add(parsed)
                        recordInstalledFormat(fileTid, baseTid, matchingGm?.title ?: cleanTitleStr, cleanTitleStr, ext)
                    }
                }
            }
        }

        fun scanFile(dir: File, depth: Int) {
            if (depth > 2) return
            dir.listFiles()?.forEach { f ->
                if (f.name.lowercase(Locale.ROOT).contains("rutracker_downloads") ||
                    f.absolutePath.lowercase(Locale.ROOT).contains("rutracker_downloads")) return@forEach
                if (f.isDirectory) {
                    scanFile(f, depth + 1)
                } else if (f.isFile) {
                    val lower = f.name.lowercase(Locale.ROOT)
                    if (lower.endsWith(".nsp") || lower.endsWith(".xci") || lower.endsWith(".nsz") || lower.endsWith(".xcz")) {
                        val cacheKey = "${f.absolutePath}|${f.length()}|${f.lastModified()}"
                        val cached = cachedParsedFiles[cacheKey]
                        if (cached != null) {
                            allFiles.add(cached)
                            recordInstalledFormat(cached.tid, cached.baseTid, cached.cleanTitle, cached.cleanTitle, cached.extension)
                            return@forEach
                        }

                        val ext = lower.substringAfterLast('.', "")
                        val stem = lower.substringBeforeLast('.')
                        val modCount = StormWorldGameItem.extractModCount(lower)
                        val dlcCount = StormWorldGameItem.extractDlcCount(lower)
                        val hasRus = lower.contains("rus") || lower.contains("рус") ||
                            Regex("""\[\s*ru\s*\]""").containsMatchIn(lower)
                        val tidMatch = Regex("""\b(01[0-9a-f]{14})\b""").find(lower) ?: Regex("""\[([0-9a-f]{16})\]""").find(lower)
                        val rawTid = tidMatch?.groupValues?.get(1)?.lowercase(Locale.ROOT) ?: ""
                        val num = rawTid.toULongOrNull(16) ?: 0uL
                        var baseTid = if (num != 0uL) (num and 0xFFFFFFFFFFFFE000uL).toString(16).padStart(16, '0').lowercase(Locale.ROOT) else ""
                        val (resolvedDispVer, resolvedIntVer) = org.yuzu.yuzu_emu.utils.GameHelper.resolveVersionFromNames(listOf(lower), extractVer(lower), extractInternalVer(lower))
                        var fileVer = resolvedDispVer
                        var fileIntVer = resolvedIntVer
                        var fileTid = rawTid
                        var fileAddonCount = 0

                        val cleanTitleStr = stem.replace(Regex("""[\\/:*?"<>|]"""), " ").trim()
                        val matchingGm = installedGames.firstOrNull { gm ->
                            val gmName = try { File(Uri.decode(gm.path)).name } catch (_: Exception) { "" }
                            gmName.equals(lower, ignoreCase = true) || (cleanTitleStr.length >= 4 && gm.title.contains(cleanTitleStr, ignoreCase = true))
                        }
                        if (matchingGm != null) {
                            if (fileTid.isEmpty()) fileTid = matchingGm.programIdHex.trim().lowercase(Locale.ROOT)
                            if (baseTid.isEmpty()) {
                                val n = fileTid.toULongOrNull(16) ?: 0uL
                                if (n != 0uL) baseTid = (n and 0xFFFFFFFFFFFFE000uL).toString(16).padStart(16, '0').lowercase(Locale.ROOT)
                            }
                            if (fileVer.isEmpty() || fileVer == "1.0.0") fileVer = matchingGm.version.trim().lowercase(Locale.ROOT).removePrefix("v").trim()
                            if (fileIntVer.isEmpty()) fileIntVer = matchingGm.internalVersion.trim().removePrefix("v").trim()
                            fileAddonCount = matchingGm.addonCount
                        } else if ((baseTid.isEmpty() || fileVer.isEmpty()) && f.canRead()) {
                            try {
                                if (fileTid.isEmpty()) {
                                    fileTid = org.yuzu.yuzu_emu.utils.GameMetadata.getProgramId(f.absolutePath).trim().lowercase(Locale.ROOT)
                                    val n = fileTid.toULongOrNull(16) ?: 0uL
                                    if (n != 0uL) baseTid = (n and 0xFFFFFFFFFFFFE000uL).toString(16).padStart(16, '0').lowercase(Locale.ROOT)
                                }
                                if (fileVer.isEmpty() || fileVer == "1.0.0") {
                                    val mVer = org.yuzu.yuzu_emu.utils.GameMetadata.getVersion(f.absolutePath, false).trim().lowercase(Locale.ROOT).removePrefix("v").trim()
                                    if (mVer.isNotEmpty()) fileVer = mVer
                                }
                                if (fileIntVer.isEmpty()) {
                                    val mIntVer = org.yuzu.yuzu_emu.utils.GameMetadata.getInternalVersion(f.absolutePath).trim().removePrefix("v").trim()
                                    if (mIntVer.isNotEmpty() && mIntVer != "0") fileIntVer = mIntVer
                                }
                                fileAddonCount = org.yuzu.yuzu_emu.utils.GameMetadata.getAddonCount(f.absolutePath)
                            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormWorldCatalogRepository] ${err.message ?: "error"}") }
                        }

                        val parsed = LocalGameFile(
                            name = lower,
                            stem = stem,
                            extension = ext,
                            tid = fileTid,
                            baseTid = baseTid,
                            version = fileVer,
                            internalVersion = fileIntVer,
                            modCount = modCount,
                            dlcCount = dlcCount,
                            hasRus = hasRus,
                            cleanTitle = cleanTitleStr,
                            addonCount = fileAddonCount
                        )
                        cachedParsedFiles[cacheKey] = parsed
                        allFiles.add(parsed)
                        recordInstalledFormat(fileTid, baseTid, matchingGm?.title ?: cleanTitleStr, cleanTitleStr, ext)
                    }
                }
            }
        }

        for (dir in gameDirs) {
            try {
                val uri = Uri.parse(dir.uriString)
                if (uri.scheme == "content") {
                    val rootDoc = DocumentFile.fromTreeUri(ctx, uri)
                    scanDoc(rootDoc, 0)
                } else {
                    val path = uri.path ?: dir.uriString
                    scanFile(File(path), 0)
                }
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormWorldCatalogRepository] ${err.message ?: "error"}") }
        }

        return InstalledLibraryIndex(allFiles, installedFormatsByTitleId, installedFormatsByTitle)
    }

    fun prewarmInstalledLibraryIndex(context: Context): InstalledLibraryIndex {
        val existing = cachedInstalledLibraryIndex
        if (existing != null && existing.allFiles.isNotEmpty()) {
            return existing
        }
        val disk = loadDiskInstalledLibraryIndex(context)
        if (disk != null && disk.allFiles.isNotEmpty()) {
            cachedInstalledLibraryIndex = disk
            catalogSyncScope.launch {
                try {
                    val fresh = buildInstalledLibraryIndex(context)
                    cachedInstalledLibraryIndex = fresh
                    saveDiskInstalledLibraryIndex(context, fresh)
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormWorldCatalogRepository] ${err.message ?: "error"}") }
            }
            return disk
        }
        val fresh = buildInstalledLibraryIndex(context)
        cachedInstalledLibraryIndex = fresh
        saveDiskInstalledLibraryIndex(context, fresh)
        return fresh
    }

    fun applyDownloadedStatus(
        games: List<StormWorldGameItem>,
        index: InstalledLibraryIndex,
        installedGamesList: List<org.yuzu.yuzu_emu.model.Game> = emptyList()
    ) {
        val allFiles = index.allFiles
        val installedFormatsByTitleId = index.installedFormatsByTitleId
        val installedFormatsByTitle = index.installedFormatsByTitle

        games.forEach { g ->
            val expectedExt = g.extensionClean.lowercase(Locale.ROOT)
            val tid = g.serialId.trim().lowercase(Locale.ROOT)
            val tidNum = tid.toULongOrNull(16) ?: 0uL
            val baseTid = if (tidNum != 0uL) (tidNum and 0xFFFFFFFFFFFFE000uL).toString(16).padStart(16, '0').lowercase(Locale.ROOT) else ""
            val cleanTitle = g.title.replace(Regex("""[\\/:*?"<>|]"""), "_").trim().lowercase(Locale.ROOT)
            val cleanFinal = (if (g.finalTitle.isNotEmpty()) g.finalTitle else g.title).replace(Regex("""[\\/:*?"<>|]"""), "_").trim().lowercase(Locale.ROOT)
            val normTitle = g.title.replace(Regex("""[\\/:*?"<>|]"""), " ").trim().lowercase(Locale.ROOT)
            val normFinal = (if (g.finalTitle.isNotEmpty()) g.finalTitle else g.title).replace(Regex("""[\\/:*?"<>|]"""), " ").trim().lowercase(Locale.ROOT)

            val rawVer = g.version.trim().lowercase(Locale.ROOT).removePrefix("v").trim()
            val rawIntVer = g.internalVersion.trim().lowercase(Locale.ROOT).removePrefix("v").trim()
            val (resolvedVer, resolvedIntVer) = org.yuzu.yuzu_emu.utils.GameHelper.resolveVersionFromNames(listOf(g.finalTitle, g.title), rawVer, rawIntVer)

            val fullTitle = "${g.finalTitle} ${g.title}".lowercase(Locale.ROOT)
            val gameIsRus = fullTitle.contains("rus") || fullTitle.contains("рус")
            val gameModCount = maxOf(g.modCount, StormWorldGameItem.extractModCount(fullTitle))
            val gameDlcCount = maxOf(g.dlcCount, StormWorldGameItem.extractDlcCount(fullTitle))
            val gameIsMod = gameModCount > 0
            val gameHasDlc = gameDlcCount > 0

            val entryFormat = (g.realExtension.ifEmpty { g.extensionClean })
                .removePrefix(".")
                .trim()
                .lowercase(Locale.ROOT)

            val formatsForTid = if (tid.isNotEmpty() && tid != "0" && tid != "-" && tid != "-") installedFormatsByTitleId[tid] else null
            val formatsForBaseTid = if (baseTid.isNotEmpty()) installedFormatsByTitleId[baseTid] else null
            val formatsForTitle = if (normTitle.isNotEmpty()) installedFormatsByTitle[normTitle] else null
            val formatsForFinal = if (normFinal.isNotEmpty()) installedFormatsByTitle[normFinal] else null
            val hasExactFormatInstalled = if (entryFormat.isNotEmpty()) {
                (formatsForTid?.contains(entryFormat) == true) ||
                (formatsForBaseTid?.contains(entryFormat) == true) ||
                (formatsForTitle?.contains(entryFormat) == true) ||
                (formatsForFinal?.contains(entryFormat) == true)
            } else {
                true
            }

            val installedInModel = installedGamesList.any { ig ->
                val igUri = Uri.parse(ig.path)
                val igExt = (FileUtil.getExtension(igUri).ifEmpty { ig.extension }).lowercase(Locale.ROOT).removePrefix(".")
                if (entryFormat.isNotEmpty() && igExt.isNotEmpty() && igExt != entryFormat) {
                    return@any false
                }
                val igPid = ig.programIdHex.lowercase(Locale.ROOT)
                val igTitleNorm = ig.title.replace(Regex("""[\/:*?"<>|]"""), " ").trim().lowercase(Locale.ROOT)
                (tid.isNotEmpty() && tid != "0" && tid != "-" && tid != "-" && igPid == tid) ||
                (baseTid.isNotEmpty() && igPid.startsWith(baseTid.take(13))) ||
                (cleanTitle.length >= 4 && (igTitleNorm == normTitle || igTitleNorm.contains(normTitle) || normTitle.contains(igTitleNorm)))
            }

            g.isDownloaded = hasExactFormatInstalled && (installedInModel || allFiles.any { cand ->
                if (entryFormat.isNotEmpty() && cand.extension.isNotEmpty() && cand.extension != entryFormat) {
                    return@any false
                }
                val idMatch = (tid.isNotEmpty() && tid != "-" && tid != "-" && (cand.tid == tid || cand.name.contains(tid))) ||
                              (baseTid.isNotEmpty() && (cand.baseTid == baseTid || (cand.tid.isNotEmpty() && cand.tid.startsWith(baseTid.take(13))))) ||
                              (cleanFinal.isNotEmpty() && (cand.stem == cleanFinal || cand.name.contains(cleanFinal))) ||
                              (normFinal.isNotEmpty() && (cand.cleanTitle == normFinal || cand.cleanTitle.contains(normFinal))) ||
                              (cleanTitle.isNotEmpty() && cleanTitle.length >= 4 && (cand.stem == cleanTitle || cand.name.contains(cleanTitle)))

                if (!idMatch) {
                    return@any false
                }

                if (gameIsMod != (cand.modCount > 0)) {
                    return@any false
                }
                if (gameIsMod && gameModCount > 0 && cand.modCount > 0 && cand.modCount < gameModCount) {
                    return@any false
                }

                if (cand.dlcCount > 0) {
                    if (cand.dlcCount != gameDlcCount) {
                        return@any false
                    }
                } else if (gameHasDlc) {
                    val dlcCoveredByNand = (cand.addonCount >= gameDlcCount)
                    val isLooseNonCatalogFilename = !cand.name.contains("(1g")
                    if (!dlcCoveredByNand && !isLooseNonCatalogFilename) {
                        return@any false
                    }
                }

                if (gameIsMod && gameIsRus != cand.hasRus) {
                    return@any false
                }

                val hasSpecificVer = resolvedVer.isNotEmpty() && resolvedVer != "1.0.0" && resolvedVer != "-" && resolvedVer != "-"
                val hasSpecificIntVer = resolvedIntVer.isNotEmpty() && resolvedIntVer != "0"
                if (hasSpecificVer || hasSpecificIntVer) {
                    var verMatched = false
                    if (cand.version.isNotEmpty() && (cand.version == resolvedVer || cand.version == resolvedIntVer)) {
                        verMatched = true
                    }
                    if (hasSpecificIntVer && cand.internalVersion.isNotEmpty() && cand.internalVersion == resolvedIntVer) {
                        verMatched = true
                    }
                    if (cand.name.contains(resolvedVer) || cand.name.contains("v$resolvedVer")) {
                        verMatched = true
                    }
                    if (hasSpecificIntVer && (cand.name.contains(resolvedIntVer) || cand.name.contains("v$resolvedIntVer"))) {
                        verMatched = true
                    }
                    if (cand.version.isEmpty() || (cand.version == "1.0.0" && !cand.name.contains("(1g"))) {
                        verMatched = true
                    }
                    if (!verMatched) {
                        return@any false
                    }
                } else if (resolvedVer == "1.0.0" || resolvedIntVer == "0") {
                    if (cand.version.isNotEmpty() && cand.version != "1.0.0" && cand.version != "0" && cand.name.contains("(1g")) {
                        return@any false
                    }
                }

                true
            })
        }
    }

    val dynamicCoverCache = java.util.concurrent.ConcurrentHashMap<String, String>()

    val EMOJI_CLEAN_REGEX = Regex("""[\uD83C-\uDBFF\uDC00-\uDFFF\u2600-\u27BF\u2300-\u23FF\u2B50-\u2B55\u203C-\u2049\u25AA-\u25FE\uFE00-\uFE0F]""")

    @JvmStatic
    fun cleanEmoji(text: String): String = text.replace(EMOJI_CLEAN_REGEX, "").trim()

    @JvmStatic
    fun formatSizeBytes(bytes: Long, context: Context? = null): String {
        val ctx = context ?: try { org.yuzu.yuzu_emu.YuzuApplication.appContext } catch (_: Exception) { null }
        val isRu = try {
            val loc = ctx?.resources?.configuration?.locales?.get(0) ?: Locale.getDefault()
            loc.language.equals("ru", ignoreCase = true)
        } catch (_: Exception) {
            Locale.getDefault().language.equals("ru", ignoreCase = true)
        }

        val uB = if (isRu) "Б" else "B"
        val uKb = if (isRu) "КБ" else "KB"
        val uMb = if (isRu) "МБ" else "MB"
        val uGb = if (isRu) "ГБ" else "GB"

        val locale = if (isRu) Locale("ru", "RU") else Locale.US

        return when {
            bytes <= 0L -> "0 $uB"
            bytes < 1024L -> "$bytes $uB"
            bytes < 1024L * 1024L -> {
                val kb = bytes / 1024.0
                String.format(locale, "%.1f %s", kb, uKb)
            }
            bytes < 1024L * 1024L * 1024L -> {
                val mb = bytes / (1024.0 * 1024.0)
                String.format(locale, "%.2f %s", mb, uMb)
            }
            else -> {
                val gb = bytes / (1024.0 * 1024.0 * 1024.0)
                String.format(locale, "%.2f %s", gb, uGb)
            }
        }
    }

    @JvmStatic
    fun parseSizeToBytes(sizeStr: String): Long {
        val trimmed = sizeStr.trim().uppercase(Locale.ROOT)
        val num = trimmed.replace(",", ".").replace(Regex("[^0-9.]"), "").toDoubleOrNull() ?: 0.0
        return when {
            trimmed.endsWith("ГБ") || trimmed.endsWith("GB") -> (num * 1024.0 * 1024.0 * 1024.0).toLong()
            trimmed.endsWith("МБ") || trimmed.endsWith("MB") -> (num * 1024.0 * 1024.0).toLong()
            trimmed.endsWith("КБ") || trimmed.endsWith("KB") -> (num * 1024.0).toLong()
            else -> num.toLong()
        }
    }

    @JvmStatic
    fun localizeSizeString(sizeStr: String): String {
        if (sizeStr.isBlank() || sizeStr == "-" || sizeStr == "-") return sizeStr
        val bytes = parseSizeToBytes(sizeStr)
        return if (bytes > 0L) {
            formatSizeBytes(bytes)
        } else {
            val ctx = try { org.yuzu.yuzu_emu.YuzuApplication.appContext } catch (_: Exception) { null }
            val isRu = try {
                val loc = ctx?.resources?.configuration?.locales?.get(0) ?: Locale.getDefault()
                loc.language.equals("ru", ignoreCase = true)
            } catch (_: Exception) {
                Locale.getDefault().language.equals("ru", ignoreCase = true)
            }
            val gb = if (isRu) "ГБ" else "GB"
            val mb = if (isRu) "МБ" else "MB"
            val kb = if (isRu) "КБ" else "KB"
            val b = if (isRu) "Б" else "B"
            val s = sizeStr
                .replace(Regex("(?i)\\b(?:GB|ГБ)\\b"), gb)
                .replace(Regex("(?i)\\b(?:MB|МБ)\\b"), mb)
                .replace(Regex("(?i)\\b(?:KB|КБ)\\b"), kb)
                .replace(Regex("(?i)\\b(?:B|Б)\\b"), b)
            if (isRu) s.replace(".", ",") else s.replace(",", ".")
        }
    }

    data class CloudFormatVariant(
        val extension: String,
        val size: String,
        val fileSizeBytes: Long
    )

    val KNOWN_CLOUD_FORMAT_VARIANTS: Map<String, List<CloudFormatVariant>> = emptyMap()

    val SWITCH_CDN_ICONS = mapOf(
        "01007F600B134000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_AssassinsCreedIIIDefinitiveEdition_image500w.jpg",
        "01009B90006DC000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_SuperMarioMaker2_image500w.jpg",
        "0100F3E024DFC000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/pnikpcs0uhydw9lw8672",
        "0100FD8022DAA000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/supermariogalaxy2/1x1_NSwitch_SuperMarioGalaxy2_image500w.jpg",
        "058E630A38C70000" to "https://upload.wikimedia.org/wikipedia/en/d/d9/HellfireCoverSmall.jpg",
        "0100C69018E4A000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_TheLastFaith_image500w.jpg",
        "0100CEA007D08000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_CryptOfTheNecroDancerNintendoSwitchEdition_image500w.jpg",
        "0100B36008F90000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/inazumaelevenvictoryroad/1x1_InazumaElevenVictoryRoad_EN_image500w.jpg",
        "0100CA400E300000" to "https://img-eshop.cdn.nintendo.net/i/77cf808ec79894dca98a64d9c0b281f3b513992f84897967f8e115891d4cd91f.jpg",
        "0100000000010000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_SuperMarioOdyssey_Alt01_image500w.jpg",
        "01008CF01BAAC000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_TheLegendofZeldaEchoesOfWisdom_image500w.jpg",
        "01005EC01E6A4000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_DaveTheDiver_image500w.jpg",
        "01001BB01E8E2000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/fantasianneodimension/1x1_FantasianNeoDimension_image500w.jpg",
        "010042D00D900000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_LegoStarWarsTheSkywalkerSaga_image500w.jpg",
        "01007EF00011E000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/wii_u_20/SQ_WiiU_TheLegendOfZeldaBreathOfTheWild_image500w.jpg",
        "0100E65002BB8000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_StardewValley_image500w.jpg",
        "0100EAE010560000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_CaptainTsubasaRiseOfNewChampions_image500w.jpg",
        "0100152000022000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioKart8Deluxe_image500w.jpg",
        "010013F009B88000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_XenoCrisis_image500w.jpg",
        "010075D026910000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/poppyplaytimechapter5/1x1_PoppyPlaytimeChapter5_image500w.jpg",
        "0100BC0018138000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_SuperMarioRPG_image500w.jpg",
        "0100F7901971C000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/dungeons4nintendoswitchedition/1x1_Dungeons4NintendoSwitchEdition_image500w.jpg",
        "01009D6022DC2000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/reus2/1x1_Reus2_image500w.jpg",
        "019232F2781D0000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/virtual_console_nintendo_3ds_8/SQ_3DSVC_DrMario_image500w.jpg",
        "01008E20257E0000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/zcxmw0qbm6ytnvgf69ey",
        "010015100B514000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_SuperMarioBrosWonder_image500w.jpg",
        "0100F8F00C4F2000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_DCSuperHeroGirlsTeenPower_image500w.jpg",
        "010093801237C000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MetroidDread_image500w.jpg",
        "0100F2200C984000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MortalKombat11_image500w.jpg",
        "0100C2801F22C000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/talesofberseriaremastered/1x1_TalesOfBerseriaRemastered_image500w.jpg",
        "01006560184E6000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_MortalKombat1_image500w.jpg",
        "010034B00E14C000" to "https://upload.wikimedia.org/wikipedia/en/8/80/Tokyo_2020_game_cover.png",
        "010092A0172E4000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_ItTakesTwo_image500w.jpg",
        "010022201229A000" to "https://img-eshop.cdn.nintendo.net/i/2035f3f0fc956dc61d691a2d3234974d6416f8175a9fc0989bfb8e6cf9477c92.jpg",
        "01002FC00412C000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_LittleNightmaresCompleteEdition_image500w.jpg",
        "0100BDA01AABC000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/riftofthenecrodancer/1x1_RiftOfTheNecroDancer_image500w.jpg",
        "0100ECD018EBE000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_PaperMarioTheThousandYearDoor_GB_en_image500w.jpg",
        "0100FA501AF90000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_CastlevaniaDominusCollection_image500w.jpg",
        "010033100691A000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_TheComaRecut_image500w.jpg",
        "01849C8CA8080000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_9/SQ_N64_MarioKart64_image500w.jpg",
        "0100FF100FB68000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_FindingTeddyTwoDefinitiveEdition_image500w.jpg",
        "01001AA022B66000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/tentacletango/1x1_TentacleTango_image500w.jpg",
        "0100A31020078000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/thecoma2bcatacomb/1x1_TheComa2BCatacomb_image500w.jpg",
        "0100F43008C44000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/pokemonlegendsza/1x1_NSwitch2_PokemonLegendsZA_KV_GB_en_image500w.jpg",
        "010003000E146000" to "https://upload.wikimedia.org/wikipedia/en/1/1a/Mario_%26_Sonic_at_the_Olympic_Games_Tokyo_2020_box_art.jpg",
        "0100C3801C786000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_PoppyPlaytimeChapter1_image500w.jpg",
        "010019401051C000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_MarioStrikersBattleLeagueFootball_image500w.jpg",
        "010033001F050000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/ysvstrailsintheskyalternativesaga/1x1_YsVsTrailsInTheSkyAlternativeSaga_image500w.jpg",
        "0100BDE00862A000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioTennisAces_image500w.jpg",
        "01006C900CC60000" to "https://img-eshop.cdn.nintendo.net/i/fc9a60cfb3a86cc0fbb45cc5377cd3d4ae1fa5dd05ebd8be991480992c809d46.jpg",
        "010028600EBDA000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_SuperMario3DWorldAndBowsersFury_image500w.jpg",
        "01000B900D8B0000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_CadenceOfHyruleCryptOfTheNecroDancerFeaturingTheLegendOfZelda_v2_image500w.jpg",
        "01006DD02868A000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/mv8kxcjjajbjx536qx0q",
        "0100FC001ACE0000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/anvilsaga/1x1_AnvilSaga_image500w.jpg",
        "01008F1008DA6000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_DarkestDungeon_image500w.jpg",
        "010020D01AD24000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_AnimalWell_V3_image500w.jpg",
        "010059D020C26000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/marvelcosmicinvasion_1/1x1_MarvelCosmicInvasion_image500w.jpg",
        "01007A2027548000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/fg0htmfgjrnu87m4m9oo",
        "0100E1C0252F8000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/fj3inknfvf8hvgfjerci",
        "0100EC9010258000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_StreetsOfRage4_image500w.jpg",
        "010040502453E000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/vampirecrawlerstheturbowildcardfromvampiresurvivors/1x1_VampireCrawlersTheTurboWildcardFromVampireSurvivors_image500w.jpg",
        "0100BB901FA12000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/littlebigadventuretwinsensquest/1x1_LittleBigAdventureTwinsensQuest_image500w.jpg",
        "01007DE013A48000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_GoldenForce_image500w.jpg",
        "01052BA7AC450000" to "https://www.nintendo.com/eu/media/images/03_teaser_module_1_square/games_3/wiiu_download_software_1/TM_WiiUDS_DuckTalesRemastered_image500w.png",
        "01542031DCEC0000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/virtual_console_nintendo_3ds_8/SQ_3DSVC_SuperMarioBros_image500w.jpg",
        "01006BB00C6F0000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_TheLegendOfZeldaLinksAwakening_image500w.jpg",
        "0100217023F6C000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/wk30tmoq2t6mvfhlo4ee",
        "0100317013770000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioAndRabbidsSparksOfHope_enGB_image500w.jpg",
        "010036B0034E4000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_SuperMarioParty_image500w.jpg",
        "0100D3801E6CE000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/poppyplaytimechapter2/1x1_PoppyPlaytimeChapter2_image500w.jpg",
        "01001B300B9BE000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_DiabloIIIEternalCollection_image500w.jpg",
        "010026800E304000" to "https://img-eshop.cdn.nintendo.net/i/7a48b73ce4dbcacbf25a4103ffad0f4414bcefc0a39d94ebcdc28f66e2e09f7d.jpg",
        "010099C022B96000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/supermariogalaxy/1x1_NSwitch_SuperMarioGalaxy_image500w.jpg",
        "0100BAC01E57E000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_YsXNordics_image500w.jpg",
        "010094D023A28000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/drillcore/1x1_DrillCore_image500w.jpg",
        "0100B7C01169C000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_TheComa2ViciousSisters_image500w.jpg",
        "0100307018934000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_Signalis_image500w.jpg",
        "01009720213B0000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/captaintsubasa2worldfighters/1x1_CaptainTsubasa2WorldFighters_image500w.jpg",
        "01005CF01E784000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_TeenageMutantNinjaTurtlesSplinteredFate_new_image500w.jpg",
        "01006D0017F7A000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_MarioLuigiBrothership_Base_GB_en_image500w.jpg",
        "010063301BD50000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/superrobotwarsy/1x1_SuperRobotWarsY_image500w.jpg",
        "0132B3143DF50000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/virtual_console_nintendo_3ds_8/SQ_3DSVC_SuperMarioBros_image500w.jpg",
        "01002C0008E52000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_TalesOfVesperiaDefinitiveEdition_image500w.jpg",
        "0100A3900C3E2000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_PaperMarioTheOrigamiKing_image500w.jpg",
        "0100FBE015910000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_TheLegendOfHeroesTrailsToAzure_image500w.jpg",
        "0100C6A0235D4000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/deviljam/1x1_DevilJam_image500w.jpg",
        "0100EA80032EA000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_NewSuperMarioBrosUDeluxe_image500w.jpg",
        "0100A4601ECA8000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_CryptCustodian_image500w.jpg",
        "01005E701D168000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/talesofgracesfremastered/1x1_TalesOfGracesFRemastered_image500w.jpg",
        "010044700DEB0000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_AssassinsCreedTheRebelCollection_image500w.jpg",
        "010066101A55A000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/littlenightmaresiii_1/1x1_LittleNightmaresIII_image500w.jpg",
        "01008BA02525A000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_2_games/dispatchns2e/1x1_DispatchNS2E_image500w.jpg",
        "9B485EB8" to "https://upload.wikimedia.org/wikipedia/en/a/a5/Grand_Theft_Auto_V.png",
        "0100852026502000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/pgsmphppjax0yb5aydgk",
        "010097100EDD6000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_LittleNightmaresII_image500w.jpg",
        "0100622020F5A000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/ufxlo3aficvsyiamjzg7",
        "0100E5E01C098000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_DarkestDungeonII_image500w.jpg",
        "01006FE013472000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioPartySuperStars_image500w.jpg",
        "010057901E9E6000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/underlinguprising/1x1_UnderlingUprising_image500w.jpg",
        "0100304027592000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/urbanjungle/1x1_UrbanJungle_image500w.jpg",
        "0100B11027658000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/xnznx3wpdmxfyrjxwfq6",
        "0100965017338000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_SuperMarioPartyJamboree_BASE_image500w.jpg",
        "0100646009FBE000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_DeadCells_image500w.jpg",
        "01009A5009A9E000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_ShiningResonanceRefrain_image500w.jpg",
        "010040F01EC60000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/uuov0vj1qffnjd27os5d",
        "0100726014352000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_DiabloIIResurrected_image500w.jpg",
        "010067300059A000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioAndRabbidsKingdomBattle_EU_image500w.jpg",
        "0100D59022590000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/scottpilgrimex/1x1_ScottPilgrimEx_image500w.jpg",
        "010004D00A9C0000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_Aggelos_image500w.jpg",
        "01002DA013484000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_TheLegendOfZeldaSkywardSwordHD_image500w.jpg",
        "0100BD601EC3E000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/poppyplaytimechapter3/1x1_PoppyPlaytimeChapter3_image500w.jpg",
        "010089A0197E4000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_VampireSurvivors_image500w.jpg",
        "01002EF01A316000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_Brotato_image500w.jpg",
        "010058C017024000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_Dungeon3NintendoSwitchEdition_image500w.jpg",
        "0100A2902051A000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/poppyplaytimechapter4/1x1_PoppyPlaytimeChapter4_image500w.jpg",
        "0100670014482000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_AssassinsCreedTheEzioCollection_image500w.jpg",
        "0100AC300919A000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_Firewatch_image500w.jpg",
        "0100F1101BB9E000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/talesofxilliaremastered/1x1_TalesOfXilliaRemastered_image500w.jpg",
        "0100919027DBE000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/thecoma3bloodlines/1x1_TheComa3Bloodlines_image500w.jpg",
        "0100B51020B68000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/terminator2dnofate/1x1_Terminator2DNoFate_image500w.jpg",
        "010097F018538000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_DaveTheDiver_image500w.jpg",
        "01001B90277BE000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/sm89rnvoxaacheso2a9b",
        "0100EB60202C8000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/kalanoro/1x1_Kalanoro_image500w.jpg",
        "01008970149B0000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_RabbidsPartyOfLegends_EN_image500w.jpg",
        "0100A410169A4000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_TalesOfSymphoniaRemastered_image500w.jpg",
        "0100F2C0115B6000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_TloZTearsOfTheKingdom_BASE_image500w.jpg",
        "010027901C89C000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/hellokittyislandadventure/1x1_HelloKittyIslandAdventure_image500w.jpg",
        "01000EB0276F2000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/garfieldescapefrommonday/1x1_GarfieldEscapeFromMonday_image500w.jpg",
        "0100B99019412000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_MarioVsDonkeyKong_image500w.jpg",
        "0100C9C00E25C000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioGolfSuperRush_image500w.jpg",
    )

    val sharedHttpClient: OkHttpClient by lazy {
        OkHttpClient.Builder()
            .dispatcher(Dispatcher().apply {
                maxRequests = 32
                maxRequestsPerHost = 16
            })
            .connectionPool(ConnectionPool(16, 5, TimeUnit.MINUTES))
            .connectTimeout(15, TimeUnit.SECONDS)
            .readTimeout(30, TimeUnit.SECONDS)
            .writeTimeout(30, TimeUnit.SECONDS)
            .retryOnConnectionFailure(true)
            .build()
    }


    @Volatile
    private var memoryCachedCatalog: List<StormWorldGameItem>? = null
    @Volatile
    private var catalogIndexBySerial: Map<String, StormWorldGameItem>? = null
    @Volatile
    private var isWarmingCatalog = false

    fun compareVersions(v1: String, v2: String): Int {
        val clean1 = v1.trim().removePrefix("v").removePrefix("V").split(" ").firstOrNull().orEmpty()
        val clean2 = v2.trim().removePrefix("v").removePrefix("V").split(" ").firstOrNull().orEmpty()
        val p1 = clean1.split(".").mapNotNull { it.takeWhile { c -> c.isDigit() }.toIntOrNull() }
        val p2 = clean2.split(".").mapNotNull { it.takeWhile { c -> c.isDigit() }.toIntOrNull() }
        for (idx in 0 until maxOf(p1.size, p2.size)) {
            val n1 = p1.getOrElse(idx) { 0 }
            val n2 = p2.getOrElse(idx) { 0 }
            if (n1 > n2) return 1
            if (n1 < n2) return -1
        }
        return 0
    }

    private fun buildCatalogSerialIndex(list: List<StormWorldGameItem>): Map<String, StormWorldGameItem> {
        val map = HashMap<String, StormWorldGameItem>(list.size * 2)
        fun putPreferred(key: String, item: StormWorldGameItem) {
            if (key.isEmpty()) return
            val existing = map[key]
            if (existing == null) {
                map[key] = item
                return
            }
            val cmp = compareVersions(item.version, existing.version)
            val takeNew = cmp > 0 || (cmp == 0 && (item.modCount > existing.modCount || item.dlcCount > existing.dlcCount))
            val mergedDlc = maxOf(existing.dlcCount, item.dlcCount)
            val mergedMod = maxOf(existing.modCount, item.modCount)
            val chosen = if (takeNew) item else existing
            val other = if (takeNew) existing else item
            val mergedLangs = if (chosen.textLangs.any { it.contains("MOD", ignoreCase = true) }) {
                chosen.textLangs
            } else {
                (chosen.textLangs + other.textLangs.filter { it.contains("MOD", ignoreCase = true) }).distinct()
            }
            val mergedFinalTitle = if (org.yuzu.yuzu_emu.model.Game.extractModTag(chosen.finalTitle).isNotEmpty()) {
                chosen.finalTitle
            } else if (org.yuzu.yuzu_emu.model.Game.extractModTag(other.finalTitle).isNotEmpty()) {
                other.finalTitle
            } else {
                chosen.finalTitle
            }
            map[key] = chosen.copy(dlcCount = mergedDlc, modCount = mergedMod, textLangs = mergedLangs, finalTitle = mergedFinalTitle)
        }
        for (item in list) {
            val k = item.serialId.trim().removePrefix("0x").removePrefix("0X").uppercase(Locale.ROOT)
            if (k.isNotEmpty() && k != "-") {
                putPreferred(k, item)
                val tidVal = k.toULongOrNull(16)
                if (tidVal != null && tidVal != 0uL) {
                    val baseTid = (tidVal and 0xFFFFFFFFFFFFF7FFuL).toString(16).padStart(16, '0').uppercase(Locale.ROOT)
                    if (baseTid != k) {
                        putPreferred(baseTid, item)
                    }
                }
            }
        }
        return map
    }

    fun prewarmCatalogCache(context: Context, onReady: (() -> Unit)? = null) {
        if (catalogIndexBySerial != null) {
            onReady?.invoke()
            return
        }
        if (isWarmingCatalog) return
        isWarmingCatalog = true
        catalogSyncScope.launch {
            try {
                val list = getCachedCatalog(context.applicationContext)
                catalogIndexBySerial = buildCatalogSerialIndex(list)
                if (onReady != null) {
                    kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.Main) {
                        onReady()
                    }
                }
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormWorldCatalogRepository] ${err.message ?: "error"}")
            } finally {
                isWarmingCatalog = false
            }
        }
    }

    fun getCachedCatalogItem(context: Context, serialIdHex: String): StormWorldGameItem? {
        val key = serialIdHex.trim().removePrefix("0x").removePrefix("0X").uppercase(Locale.ROOT)
        if (key.isEmpty()) return null
        var index = catalogIndexBySerial
        if (index == null) {
            prewarmCatalogCache(context)
            return null
        }
        index[key]?.let { return it }
        val tidVal = key.toULongOrNull(16)
        if (tidVal != null && tidVal != 0uL) {
            val baseTid = (tidVal and 0xFFFFFFFFFFFFF7FFuL).toString(16).padStart(16, '0').uppercase(Locale.ROOT)
            index[baseTid]?.let { return it }
        }
        return null
    }

    fun getCachedCatalog(context: Context): List<StormWorldGameItem> {
        memoryCachedCatalog?.let { return it }
        return try {
            // Baseline bundled assets catalog
            val assetList = mutableListOf<StormWorldGameItem>()
            try {
                val assetJson = context.assets.open(CATALOG_CACHE_FILE).bufferedReader().use { it.readText() }
                if (assetJson.isNotBlank()) {
                    val arr = JSONArray(assetJson)
                    for (i in 0 until arr.length()) {
                        val obj = arr.optJSONObject(i) ?: continue
                        assetList.add(StormWorldGameItem.fromJson(obj))
                    }
                }
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormWorldCatalogRepository] ${err.message ?: "error"}") }

            val file = File(context.filesDir, CATALOG_CACHE_FILE)
            // Preserve catalog cache across app updates so update badges appear immediately

            val jsonStr = if (file.exists() && file.length() > 0) {
                file.readText()
            } else {
                ""
            }

            val list = mutableListOf<StormWorldGameItem>()
            var cacheNeedsHeal = false
            if (jsonStr.isNotBlank()) {
                val jsonArr = JSONArray(jsonStr)
                for (i in 0 until jsonArr.length()) {
                    val obj = jsonArr.optJSONObject(i) ?: continue
                    val rawTitleBefore = obj.optString("title")
                    val rawFinalBefore = obj.optString("finalTitle")
                    val rawLangsArr = obj.optJSONArray("textLangs")
                    val rawLangsBefore = mutableListOf<String>()
                    if (rawLangsArr != null) {
                        for (li in 0 until rawLangsArr.length()) rawLangsBefore.add(rawLangsArr.optString(li))
                    }
                    val item = StormWorldGameItem.fromJson(obj)
                    if (item.title != rawTitleBefore || item.finalTitle != rawFinalBefore || item.textLangs != rawLangsBefore) {
                        cacheNeedsHeal = true
                    }
                    val resolvedCover = if (item.cover.isNotBlank() && item.cover.startsWith("http")) {
                        item.cover
                    } else {
                        SWITCH_CDN_ICONS[item.serialId.uppercase(Locale.ROOT)] ?: item.cover
                    }
                    list.add(item.copy(cover = resolvedCover))
                }
            }

            // Merge items from bundled assets that may be missing in filesDir cache
            val presentKeys = list.map { "${it.id}|${it.realExtension.lowercase(Locale.ROOT)}" }.toSet()
            for (ai in assetList) {
                val key = "${ai.id}|${ai.realExtension.lowercase(Locale.ROOT)}"
                if (key !in presentKeys) {
                    val resolvedCover = if (ai.cover.isNotBlank() && ai.cover.startsWith("http")) {
                        ai.cover
                    } else {
                        SWITCH_CDN_ICONS[ai.serialId.uppercase(Locale.ROOT)] ?: ai.cover
                    }
                    list.add(ai.copy(cover = resolvedCover))
                }
            }

            if (list.isEmpty()) {
                for (ai in assetList) {
                    val resolvedCover = if (ai.cover.isNotBlank() && ai.cover.startsWith("http")) {
                        ai.cover
                    } else {
                        SWITCH_CDN_ICONS[ai.serialId.uppercase(Locale.ROOT)] ?: ai.cover
                    }
                    list.add(ai.copy(cover = resolvedCover))
                }
            }

            // Ensure all KNOWN_CLOUD_FORMAT_VARIANTS are injected if missing
            for ((tid, variants) in KNOWN_CLOUD_FORMAT_VARIANTS) {
                val baseItem = list.firstOrNull { it.serialId.equals(tid, ignoreCase = true) } ?: continue
                for (v in variants) {
                    val isNsz = v.extension.equals(".nsz", ignoreCase = true)
                    val targetId = if (isNsz && variants.size > 1) 10000000 + baseItem.rawGameId else baseItem.rawGameId
                    val targetKey = "${targetId}|${v.extension.lowercase(Locale.ROOT)}"
                    val alreadyExists = list.any { "${it.id}|${it.realExtension.lowercase(Locale.ROOT)}" == targetKey }
                    if (!alreadyExists) {
                        val resolvedCover = if (baseItem.cover.isNotBlank() && baseItem.cover.startsWith("http")) {
                            baseItem.cover
                        } else {
                            SWITCH_CDN_ICONS[tid] ?: baseItem.cover
                        }
                        list.add(
                            baseItem.copy(
                                id = targetId,
                                realExtension = v.extension,
                                size = v.size,
                                fileSizeBytes = v.fileSizeBytes,
                                cover = resolvedCover
                            )
                        )
                    }
                }
            }

            val result = list.filterNot { item ->
                val t = "${item.finalTitle} ${item.title} ${item.version}".lowercase(Locale.ROOT)
                t.contains("копия") || t.contains("рљропрёсџ") || t.contains("(copy)")
            }.distinctBy { item ->
                val ext = item.extensionClean
                val normFt = StormWorldGameItem.normalizeRuTagInTitle(item.finalTitle.trim())
                    .replace(':', '-')
                    .replace('/', '-')
                    .replace('\\', '-')
                    .replace('\u2012', '-')
                    .replace('\u2013', '-')
                    .replace('\u2014', '-')
                    .replace('\u2015', '-')
                    .replace('\uA789', '-')
                    .replace(Regex("""\s*-\s*"""), " - ")
                    .replace(Regex("""\s+"""), " ")
                    .lowercase(Locale.ROOT)
                val k = (item.serialId.ifEmpty { item.title }).uppercase(Locale.ROOT)
                val cleanVer = item.version.split(" ").firstOrNull().orEmpty().removePrefix("v").removePrefix("V")
                val regs = item.regions.map { it.trim().uppercase(Locale.ROOT) }.sorted().joinToString(",")
                val langs = item.textLangs.map { StormWorldGameItem.normalizeLanguageToken(it).uppercase(Locale.ROOT) }.sorted().joinToString(",")
                if (normFt.isNotEmpty()) {
                    "ft:$normFt|$ext"
                } else {
                    "meta:$k|$cleanVer|${item.internalVersion}|$regs|$langs|${item.dlcCount}|${item.modCount}|$ext"
                }
            }
            if (cacheNeedsHeal && result.isNotEmpty()) {
                saveCatalogCache(context, result)
            } else {
                memoryCachedCatalog = result
                catalogIndexBySerial = buildCatalogSerialIndex(result)
            }
            result
        } catch (e: Exception) {
            Log.error("[StormGamesWorld] Failed to read cached catalog: ${e.message}")
            emptyList()
        }
    }

    fun saveCatalogCache(context: Context, games: List<StormWorldGameItem>) {
        memoryCachedCatalog = games
        catalogIndexBySerial = buildCatalogSerialIndex(games)
        try {
            val jsonArr = JSONArray()
            for (g in games) {
                jsonArr.put(g.toJson())
            }
            val file = File(context.filesDir, CATALOG_CACHE_FILE)
            file.writeText(jsonArr.toString())
        } catch (e: Exception) {
            Log.error("[StormGamesWorld] Failed to save cached catalog: ${e.message}")
        }
    }

    private val syncFlightLock = Any()
    private val catalogSyncScope = kotlinx.coroutines.CoroutineScope(kotlinx.coroutines.SupervisorJob() + Dispatchers.IO)
    @Volatile
    private var activeSyncDeferred: kotlinx.coroutines.Deferred<List<StormWorldGameItem>>? = null

    suspend fun syncCatalogInBackground(context: Context, forceRefresh: Boolean = false): List<StormWorldGameItem> {
        val appCtx = context.applicationContext ?: context
        if (forceRefresh) {
            memoryCachedCatalog = null
            catalogIndexBySerial = null
            runCatching { File(appCtx.filesDir, CATALOG_CACHE_FILE).delete() }
        }
        val deferred = synchronized(syncFlightLock) {
            val current = if (forceRefresh) null else activeSyncDeferred
            if (current != null && current.isActive) {
                current
            } else {
                val created = catalogSyncScope.async {
                    try {
                        syncCatalogInternal(appCtx, forceRefresh)
                    } finally {
                        synchronized(syncFlightLock) {
                            activeSyncDeferred = null
                        }
                    }
                }
                activeSyncDeferred = created
                created
            }
        }
        return deferred.await()
    }

    private suspend fun syncCatalogInternal(context: Context, forceRefresh: Boolean = false): List<StormWorldGameItem> = withContext(Dispatchers.IO) {
        // Prewarm installed library index in background so opening SGW is 0 ms instant
        try {
            prewarmInstalledLibraryIndex(context)
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormWorldCatalogRepository] ${err.message ?: "error"}") }

        try {
            val ts = System.currentTimeMillis()
            val formatsMap = HashMap<Int, JSONArray>()
            try {
                val fmtReq = Request.Builder()
                    .url("https://stormgamesworld.ru/uploads/switch-catalog-formats.json?t=$ts")
                    .header("User-Agent", org.yuzu.yuzu_emu.utils.StormNetwork.USER_AGENT)
                    .header("Cache-Control", "no-cache")
                    .build()
                val fmtResp = sharedHttpClient.newCall(fmtReq).execute()
                val fmtBody = if (fmtResp.isSuccessful) fmtResp.body?.string().orEmpty() else ""
                fmtResp.close()
                if (fmtBody.startsWith("{")) {
                    val fmtRoot = JSONObject(fmtBody)
                    val keys = fmtRoot.keys()
                    while (keys.hasNext()) {
                        val k = keys.next()
                        val gid = k.toIntOrNull() ?: continue
                        val arr = fmtRoot.optJSONArray(k) ?: continue
                        if (arr.length() > 0) formatsMap[gid] = arr
                    }
                }
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormWorldCatalogRepository] ${err.message ?: "error"}") }

            val req = Request.Builder()
                .url("https://stormgamesworld.ru/api/games/index?refresh=1&t=$ts")
                .header("User-Agent", org.yuzu.yuzu_emu.utils.StormNetwork.USER_AGENT)
                .header("Cache-Control", "no-cache")
                .build()

            val resp = sharedHttpClient.newCall(req).execute()
            val body = resp.body?.string().orEmpty()
            resp.close()

            val jsonArray = JSONArray(body)

            // Dynamically probe newly added Switch 1 games that are not yet listed in static
            // switch-catalog-formats.json via bounded parallel HEAD /api/games/{id}/download
            // requests so new games/MOD variants appear automatically while 404 ghosts stay hidden.
            if (formatsMap.isNotEmpty()) {
                val probeCacheFile = File(context.filesDir, "storm_world_probe_cache.json")
                val probeCache = try {
                    if (probeCacheFile.exists()) JSONObject(probeCacheFile.readText()) else JSONObject()
                } catch (_: Exception) {
                    JSONObject()
                }
                val okTtlMs = 24L * 3600L * 1000L
                val errTtlMs = 6L * 3600L * 1000L
                val toProbe = mutableListOf<Triple<Int, String, String>>()
                val excludedIds = setOf(1305, 1306, 1342, 1343, 1344, 1345, 1349)

                fun makeVariantArray(fmtIn: String, fileName: String, sizeBytes: Long, sizeFallback: String): JSONArray {
                    val fmt = fmtIn.ifEmpty { "nsz" }.lowercase(Locale.ROOT)
                    val vObj = JSONObject().apply {
                        put("format", fmt)
                        put("extension", ".$fmt")
                        if (fileName.isNotEmpty()) put("fileName", fileName)
                        if (sizeBytes > 0L) put("sizeBytes", sizeBytes)
                        if (sizeFallback.isNotEmpty()) put("size", sizeFallback)
                    }
                    return JSONArray().put(vObj)
                }

                for (i in 0 until jsonArray.length()) {
                    val obj = jsonArray.optJSONObject(i) ?: continue
                    if (obj.optString("platformName") != "Nintendo Switch") continue
                    if (obj.optString("platformTypeName") != "CONSOLES") continue
                    if (!obj.optBoolean("fileExists", false) || !obj.optBoolean("hasFile", false)) continue
                    val sz = localizeSizeString(obj.optString("size", "").trim())
                    if (sz.isEmpty() || sz == "-") continue
                    val gid = obj.optInt("id")
                    if (gid <= 0 || gid in excludedIds) continue
                    val existingVariants = obj.optJSONArray("variants")
                    if ((existingVariants != null && existingVariants.length() > 0) || formatsMap.containsKey(gid)) continue

                    val titleMeta = obj.optString("finalTitle")
                    val key = gid.toString()
                    val cached = if (!forceRefresh) probeCache.optJSONObject(key) else null
                    if (cached != null &&
                        cached.optString("title") == titleMeta &&
                        cached.optString("size") == sz
                    ) {
                        val st = cached.optInt("status", 0)
                        val cachedTs = cached.optLong("ts", 0L)
                        if (st == 200 && (ts - cachedTs) < okTtlMs) {
                            formatsMap[gid] = makeVariantArray(
                                cached.optString("format", "nsz"),
                                cached.optString("fileName", ""),
                                cached.optLong("sizeBytes", 0L),
                                sz
                            )
                            continue
                        } else if (st == 404 && (ts - cachedTs) < errTtlMs) {
                            continue
                        }
                    }
                    toProbe.add(Triple(gid, titleMeta, sz))
                }

                if (toProbe.isNotEmpty()) {
                    var probeDirty = false
                    val utf8Re = Regex("""filename\*\s*=\s*UTF-8''([^;]+)""", RegexOption.IGNORE_CASE)
                    val plainRe = Regex("""filename\s*=\s*"?([^";]+)"?""", RegexOption.IGNORE_CASE)
                    for (chunk in toProbe.chunked(8)) {
                        val results = coroutineScope {
                            chunk.map { (gid, titleMeta, sz) ->
                                async(Dispatchers.IO) {
                                    try {
                                        val headReq = Request.Builder()
                                            .url("https://stormgamesworld.ru/api/games/$gid/download")
                                            .head()
                                            .header("User-Agent", org.yuzu.yuzu_emu.utils.StormNetwork.USER_AGENT)
                                            .header("Cache-Control", "no-cache")
                                            .build()
                                        sharedHttpClient.newCall(headReq).execute().use { headResp ->
                                            val code = headResp.code
                                            if (code == 200) {
                                                val disp = headResp.header("Content-Disposition").orEmpty()
                                                val fileName = utf8Re.find(disp)?.groupValues?.get(1)?.trim()?.let {
                                                    try { java.net.URLDecoder.decode(it, "UTF-8") } catch (_: Exception) { it }
                                                } ?: plainRe.find(disp)?.groupValues?.get(1)?.trim().orEmpty()
                                                var fmt = headResp.header("X-Format").orEmpty().trim().removePrefix(".").lowercase(Locale.ROOT)
                                                if (fmt.isEmpty() && fileName.contains('.')) {
                                                    val extCand = fileName.substringAfterLast('.').lowercase(Locale.ROOT)
                                                    if (extCand == "nsz" || extCand == "nsp" || extCand == "xci" || extCand == "xcz") {
                                                        fmt = extCand
                                                    }
                                                }
                                                if (fmt.isEmpty()) fmt = "nsz"
                                                val sizeBytes = headResp.header("Content-Length")?.trim()?.toLongOrNull() ?: 0L
                                                Triple(gid, 200, Triple(fmt, fileName, sizeBytes))
                                            } else if (code == 404 || code == 410) {
                                                Triple(gid, 404, Triple("", "", 0L))
                                            } else {
                                                null
                                            }
                                        }
                                    } catch (_: Exception) {
                                        null
                                    }
                                }
                            }.awaitAll()
                        }
                        for (idxRes in results.indices) {
                            val res = results[idxRes] ?: continue
                            val (gid, code, meta) = res
                            val (_, titleMeta, sz) = chunk[idxRes]
                            if (code == 200) {
                                val (fmt, fileName, sizeBytes) = meta
                                formatsMap[gid] = makeVariantArray(fmt, fileName, sizeBytes, sz)
                                probeCache.put(gid.toString(), JSONObject().apply {
                                    put("status", 200)
                                    put("title", titleMeta)
                                    put("size", sz)
                                    put("format", fmt)
                                    put("fileName", fileName)
                                    put("sizeBytes", sizeBytes)
                                    put("ts", ts)
                                })
                                probeDirty = true
                            } else if (code == 404) {
                                probeCache.put(gid.toString(), JSONObject().apply {
                                    put("status", 404)
                                    put("title", titleMeta)
                                    put("size", sz)
                                    put("ts", ts)
                                })
                                probeDirty = true
                            }
                        }
                    }
                    if (probeDirty) {
                        try {
                            probeCacheFile.writeText(probeCache.toString())
                        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormWorldCatalogRepository] ${err.message ?: "error"}") }
                    }
                }
            }
            val candidateList = mutableListOf<StormWorldGameItem>()
            val cachedGames = if (forceRefresh) emptyList() else try {
                getCachedCatalog(context)
            } catch (_: Exception) {
                emptyList()
            }
            val cachedById = cachedGames.groupBy { it.rawGameId }

            for (i in 0 until jsonArray.length()) {
                val obj = jsonArray.optJSONObject(i) ?: continue
                val platform = obj.optString("platformName")
                val platformType = obj.optString("platformTypeName")
                val fileExists = obj.optBoolean("fileExists", false)
                val hasFile = obj.optBoolean("hasFile", false)
                val sizeStr = localizeSizeString(obj.optString("size", "").trim())

                val isSw1 = (platform == "Nintendo Switch")
                val isSw2 = (platform == "Nintendo Switch 2")
                val gameIdCheck = obj.optInt("id")
                val fmtVariants = formatsMap[gameIdCheck]
                val hasFmtVariant = fmtVariants != null && fmtVariants.length() > 0 && fmtVariants.optJSONObject(0)?.optLong("sizeBytes", 0L) ?: 0L > 0L
                val effectiveFileExists = fileExists || hasFmtVariant
                val effectiveHasFile = hasFile || hasFmtVariant
                val effectiveSizeStr = if (sizeStr.isNotEmpty() && sizeStr != "-") sizeStr else {
                    localizeSizeString(fmtVariants?.optJSONObject(0)?.optString("size", "").orEmpty().trim())
                }
                if ((isSw1 || isSw2) && platformType == "CONSOLES" && effectiveFileExists && effectiveHasFile && effectiveSizeStr.isNotEmpty() && effectiveSizeStr != "-") {
                    val regList = mutableListOf<String>()
                    val regArr = obj.optJSONArray("regions")
                    if (regArr != null) {
                        for (r in 0 until regArr.length()) regList.add(regArr.optString(r))
                    }

                    val rawLangList = mutableListOf<String>()
                    val langArr = obj.optJSONArray("textLangs")
                    if (langArr != null) {
                        for (l in 0 until langArr.length()) rawLangList.add(langArr.optString(l))
                    }

                    val rawTitle = StormWorldGameItem.normalizeRuTagInTitle(obj.optString("title"))
                    val rawFinalTitle = StormWorldGameItem.normalizeRuTagInTitle(obj.optString("finalTitle"))
                    val primaryFileNamePre = obj.optString("fileName", "").trim()
                    val langList = StormWorldGameItem.normalizeTextLangs(rawLangList, rawTitle, rawFinalTitle, primaryFileNamePre)
                    var rawVersion = obj.optString("version", "1.0.0").removePrefix("v").removePrefix("V").trim()
                    var internalVer = ""
                    var serialId = obj.optString("serialId").trim()

                    val versionRegex = Regex("""\(\s*([^-\)]+?)\s*-\s*(\d+)\s*-\s*([0-9A-Fa-f]{16})\s*\)""")
                    val match = versionRegex.find(rawFinalTitle) ?: versionRegex.find(rawTitle)
                    if (match != null) {
                        val vStr = match.groupValues[1].removePrefix("v").removePrefix("V").trim()
                        if (vStr.isNotEmpty()) rawVersion = vStr
                        internalVer = match.groupValues[2].trim()
                        if (serialId.isEmpty()) serialId = match.groupValues[3].trim()
                    }

                    val dlcMatch = Regex("""(?:\+|[\(\[])(\d+)D(?:\)|\]|\+)""", RegexOption.IGNORE_CASE).find(rawFinalTitle)
                    val dlcNum = dlcMatch?.groupValues?.get(1)?.toIntOrNull() ?: 0

                    val modMatch = Regex("""(?:\+|[\(\[])(\d+)M(?:\)|\]|\+)""", RegexOption.IGNORE_CASE).find(rawFinalTitle)
                    val modNumFromTitle = modMatch?.groupValues?.get(1)?.toIntOrNull() ?: 0
                    var modNum = modNumFromTitle
                    if (modNum == 0) {
                        if (StormWorldGameItem.matchesModFilter(langList, rawTitle, rawFinalTitle, 0)) {
                            modNum = 1
                        }
                    }

                    val gameId = obj.optInt("id")
                    if (gameId == 1305 || gameId == 1306 || gameId == 1342 || gameId == 1343 ||
                        gameId == 1344 || gameId == 1345 || gameId == 1349) {
                        continue
                    }
                    val cleanSerial = serialId.uppercase(Locale.ROOT)
                    val serverVariants = obj.optJSONArray("variants") ?: formatsMap[gameId]
                    if (!isSw2 && formatsMap.isNotEmpty() && (serverVariants == null || serverVariants.length() == 0) && !formatsMap.containsKey(gameId)) {
                        continue
                    }
                    val serverFormat = obj.optString("format", "").trim().removePrefix(".").lowercase(Locale.ROOT)
                    val serverExtField = obj.optString("extension", "").trim().removePrefix(".").lowercase(Locale.ROOT)
                    val resolvedServerFmt = serverFormat.ifEmpty { serverExtField }
                    val knownVariants = KNOWN_CLOUD_FORMAT_VARIANTS[cleanSerial]

                    val primaryFileName = obj.optString("fileName", "").trim()
                    val codeName = obj.optString("codeName", "").trim()
                    if (codeName.isNotEmpty() && codeName.all { it.isDigit() }) {
                        internalVer = codeName
                    }

                    fun normalizeStem(fn: String): String {
                        val base = StormWorldGameItem.normalizeRuTagInTitle(
                            fn.trim().substringAfterLast('/').substringAfterLast('\\')
                                .replace(Regex("""\.(nsz|nsp|xci|xcz)$""", RegexOption.IGNORE_CASE), "")
                                .replace(':', '-')
                                .replace('/', '-')
                                .replace('\\', '-')
                                .replace('\u2012', '-')
                                .replace('\u2013', '-')
                                .replace('\u2014', '-')
                                .replace('\u2015', '-')
                                .replace('\uA789', '-')
                        )
                            .replace(Regex("""\s*-\s*"""), " - ")
                            .replace(Regex("""\s+"""), " ")
                        return base.trim().lowercase(Locale.ROOT)
                    }

                    if (serverVariants != null && serverVariants.length() > 0) {
                        val primaryStem = normalizeStem(primaryFileName)
                        val bestByFmt = LinkedHashMap<String, JSONObject>()
                        for (vi in 0 until serverVariants.length()) {
                            val vObj = serverVariants.optJSONObject(vi) ?: continue
                            val vFmt = vObj.optString("format", "").trim().removePrefix(".").lowercase(Locale.ROOT)
                            if (vFmt.isEmpty()) continue
                            val existing = bestByFmt[vFmt]
                            if (existing == null) {
                                bestByFmt[vFmt] = vObj
                            } else {
                                val curStem = normalizeStem(existing.optString("fileName", ""))
                                val newStem = normalizeStem(vObj.optString("fileName", ""))
                                val curPrimary = primaryStem.isNotEmpty() && curStem == primaryStem
                                val newPrimary = primaryStem.isNotEmpty() && newStem == primaryStem
                                val curBytes = existing.optLong("sizeBytes", 0L)
                                val newBytes = vObj.optLong("sizeBytes", 0L)
                                if ((newPrimary && !curPrimary) || (newPrimary == curPrimary && newBytes > curBytes)) {
                                    bestByFmt[vFmt] = vObj
                                }
                            }
                        }
                        val vCount = bestByFmt.size
                        for ((vFmt, vObj) in bestByFmt) {
                            val vExt = ".$vFmt"
                            val vBytes = vObj.optLong("sizeBytes", 0L)
                            val vSize = localizeSizeString(vObj.optString("size", "").ifEmpty { effectiveSizeStr })
                            val isNsz = vFmt == "nsz"
                            val effectiveId = if (isNsz && vCount > 1) 10000000 + gameId else gameId
                            val vFileName = vObj.optString("fileName", "").trim().ifEmpty { primaryFileName }
                            val vFinalTitle = StormWorldGameItem.normalizeRuTagInTitle(
                                if (vFileName.isNotEmpty()) {
                                    val stem = vFileName.replace(Regex("""\.(nsz|nsp|xci|xcz)$""", RegexOption.IGNORE_CASE), "")
                                    if (rawFinalTitle.isEmpty() || (rawVersion.isNotEmpty() && !rawFinalTitle.contains(rawVersion))) stem else rawFinalTitle
                                } else {
                                    rawFinalTitle
                                }
                            )
                            val vTextLangs = StormWorldGameItem.normalizeTextLangs(rawLangList, rawTitle, vFinalTitle, vFileName)
                            val vModNum = if (modNumFromTitle > 0) modNumFromTitle else if (StormWorldGameItem.matchesModFilter(vTextLangs, rawTitle, vFinalTitle, 0)) 1 else 0
                            candidateList.add(
                                StormWorldGameItem(
                                    id = effectiveId,
                                    title = rawTitle,
                                    finalTitle = vFinalTitle,
                                    version = if (rawVersion.isNotEmpty()) rawVersion else "1.0.0",
                                    internalVersion = internalVer,
                                    serialId = serialId,
                                    size = vSize,
                                    fileSizeBytes = vBytes,
                                    cover = obj.optString("cover").ifEmpty {
                                        SWITCH_CDN_ICONS[cleanSerial] ?: ""
                                    },
                                    fileExists = effectiveFileExists,
                                    hasFile = effectiveHasFile,
                                    regions = regList,
                                    textLangs = vTextLangs,
                                    realExtension = vExt,
                                    extensionVerified = true,
                                    dlcCount = dlcNum,
                                    modCount = vModNum,
                                    platformName = platform
                                )
                            )
                        }
                    } else if (knownVariants != null && knownVariants.isNotEmpty()) {
                        // Known multiple formats or format override
                        for (v in knownVariants) {
                            val isNsz = v.extension.equals(".nsz", ignoreCase = true)
                            val effectiveId = if (isNsz && knownVariants.size > 1) 10000000 + gameId else gameId
                            candidateList.add(
                                StormWorldGameItem(
                                    id = effectiveId,
                                    title = rawTitle,
                                    finalTitle = rawFinalTitle,
                                    version = if (rawVersion.isNotEmpty()) rawVersion else "1.0.0",
                                    internalVersion = internalVer,
                                    serialId = serialId,
                                    size = v.size,
                                    fileSizeBytes = v.fileSizeBytes,
                                    cover = obj.optString("cover").ifEmpty {
                                        SWITCH_CDN_ICONS[cleanSerial] ?: ""
                                    },
                                    fileExists = effectiveFileExists,
                                    hasFile = effectiveHasFile,
                                    regions = regList,
                                    textLangs = langList,
                                    realExtension = v.extension,
                                    dlcCount = dlcNum,
                                    modCount = modNum,
                                    platformName = platform
                                )
                            )
                        }
                    } else {
                        val cachedVariants = if (forceRefresh || resolvedServerFmt.isNotEmpty()) emptyList() else cachedById[gameId].orEmpty().filter { it.extensionVerified }
                        if (cachedVariants.size > 1) {
                            for (cv in cachedVariants) {
                                val isNsz = cv.realExtension.equals(".nsz", ignoreCase = true)
                                val effectiveId = if (isNsz && cv.id >= 10000000) cv.id else if (isNsz) 10000000 + gameId else gameId
                                candidateList.add(
                                    StormWorldGameItem(
                                        id = effectiveId,
                                        title = rawTitle,
                                        finalTitle = rawFinalTitle,
                                        version = if (rawVersion.isNotEmpty()) rawVersion else "1.0.0",
                                        internalVersion = internalVer,
                                        serialId = serialId,
                                        size = cv.size.ifEmpty { effectiveSizeStr },
                                        fileSizeBytes = cv.fileSizeBytes,
                                        cover = obj.optString("cover").ifEmpty {
                                            SWITCH_CDN_ICONS[cleanSerial] ?: ""
                                        },
                                        fileExists = effectiveFileExists,
                                        hasFile = effectiveHasFile,
                                        regions = regList,
                                        textLangs = langList,
                                        realExtension = cv.realExtension,
                                        extensionVerified = true,
                                        dlcCount = dlcNum,
                                        modCount = modNum
                                    )
                                )
                            }
                        } else {
                            val fullTitleLower = "$rawFinalTitle $rawTitle".lowercase(Locale.ROOT)
                            val detectedExt = when {
                                resolvedServerFmt.isNotEmpty() -> ".$resolvedServerFmt"
                                fullTitleLower.contains(".nsz") || fullTitleLower.contains("[nsz]") || fullTitleLower.contains("(nsz)") -> ".nsz"
                                fullTitleLower.contains(".xcz") || fullTitleLower.contains("[xcz]") || fullTitleLower.contains("(xcz)") -> ".xcz"
                                fullTitleLower.contains(".xci") || fullTitleLower.contains("[xci]") || fullTitleLower.contains("(xci)") -> ".xci"
                                fullTitleLower.contains(".nsp") || fullTitleLower.contains("[nsp]") || fullTitleLower.contains("(nsp)") -> ".nsp"
                                cachedVariants.isNotEmpty() && cachedVariants[0].realExtension.isNotEmpty() -> cachedVariants[0].realExtension
                                else -> ".nsp"
                            }
                            val isVerified = resolvedServerFmt.isNotEmpty() || cachedVariants.isNotEmpty()

                            candidateList.add(
                                StormWorldGameItem(
                                    id = gameId,
                                    title = rawTitle,
                                    finalTitle = rawFinalTitle,
                                    version = if (rawVersion.isNotEmpty()) rawVersion else "1.0.0",
                                    internalVersion = internalVer,
                                    serialId = serialId,
                                    size = effectiveSizeStr,
                                    cover = obj.optString("cover").ifEmpty {
                                        SWITCH_CDN_ICONS[cleanSerial] ?: ""
                                    },
                                    fileExists = effectiveFileExists,
                                    hasFile = effectiveHasFile,
                                    regions = regList,
                                    textLangs = langList,
                                    realExtension = detectedExt,
                                    extensionVerified = isVerified,
                                    dlcCount = dlcNum,
                                    modCount = modNum,
                                    platformName = platform
                                )
                            )
                        }
                    }
                }
            }

            val verifiedGames = candidateList
                .filterNot { item ->
                    val t = "${item.finalTitle} ${item.title} ${item.version}".lowercase(Locale.ROOT)
                    t.contains("копия") || t.contains("рљропрёсџ") || t.contains("(copy)")
                }
                .distinctBy { item ->
                    val ext = item.extensionClean
                    val normFt = StormWorldGameItem.normalizeRuTagInTitle(item.finalTitle.trim())
                        .replace(':', '-')
                        .replace('/', '-')
                        .replace('\\', '-')
                        .replace('\u2012', '-')
                        .replace('\u2013', '-')
                        .replace('\u2014', '-')
                        .replace('\u2015', '-')
                        .replace('\uA789', '-')
                        .replace(Regex("""\s*-\s*"""), " - ")
                        .replace(Regex("""\s+"""), " ")
                        .lowercase(Locale.ROOT)
                    val k = (item.serialId.ifEmpty { item.title }).uppercase(Locale.ROOT)
                    val cleanVer = item.version.split(" ").firstOrNull().orEmpty().removePrefix("v").removePrefix("V")
                    val regs = item.regions.map { it.trim().uppercase(Locale.ROOT) }.sorted().joinToString(",")
                    val langs = item.textLangs.map { StormWorldGameItem.normalizeLanguageToken(it).uppercase(Locale.ROOT) }.sorted().joinToString(",")
                    if (normFt.isNotEmpty()) {
                        "ft:$normFt|$ext"
                    } else {
                        "meta:$k|$cleanVer|${item.internalVersion}|$regs|$langs|${item.dlcCount}|${item.modCount}|$ext"
                    }
                }

            fun compareVers(v1: String, v2: String): Int {
                val p1 = v1.removePrefix("v").removePrefix("V").split(".").mapNotNull { it.toIntOrNull() }
                val p2 = v2.removePrefix("v").removePrefix("V").split(".").mapNotNull { it.toIntOrNull() }
                for (idx in 0 until maxOf(p1.size, p2.size)) {
                    val n1 = p1.getOrElse(idx) { 0 }
                    val n2 = p2.getOrElse(idx) { 0 }
                    if (n1 > n2) return 1
                    if (n1 < n2) return -1
                }
                return 0
            }

            fun calcPriority(g: StormWorldGameItem): Int {
                val t = StormWorldGameItem.normalizeDashesAscii("${g.finalTitle} ${g.title}").uppercase(Locale.ROOT)
                if (t.contains("MOD - RUS") || t.contains("MOD - M. RUS") ||
                    t.contains("MOD-RUS") || t.contains("MOD - M.RUS")) {
                    return 300
                }
                for (l in g.textLangs) {
                    val lu = StormWorldGameItem.normalizeDashesAscii(l).uppercase(Locale.ROOT)
                    if (lu.contains("MOD - RUS") || lu.contains("MOD - M. RUS")) {
                        return 300
                    }
                }
                if (t.contains("[RUS]") || t.contains("(RUS)") ||
                    t.contains("[RU]") || t.contains("(RU)") ||
                    t.contains(" RUS ") || t.endsWith(" RUS")) {
                    return 200
                }
                for (l in g.textLangs) {
                    val lu = l.uppercase(Locale.ROOT)
                    if (lu == "RUS" || lu == "RU" || lu.contains("RUSSIAN") || lu.contains("РУССКИЙ")) {
                        return 200
                    }
                }
                return 100
            }

            val groups = mutableMapOf<String, MutableList<StormWorldGameItem>>()
            for (g in verifiedGames) {
                val key = g.serialId.ifEmpty { g.finalTitle.ifEmpty { g.title } }.uppercase(Locale.ROOT)
                groups.getOrPut(key) { mutableListOf() }.add(g)
            }

            for ((_, list) in groups) {
                if (list.size <= 1) {
                    for (g in list) g.isRecommended = false
                    continue
                }

                // If all items only differ by extension/format (same version, dlc, mod), don't show recommended star
                val distinctVersions = list.map { "${it.version}|${it.dlcCount}|${it.modCount}" }.distinct()
                if (distinctVersions.size <= 1) {
                    for (g in list) g.isRecommended = false
                    continue
                }

                var best: StormWorldGameItem? = null
                for (g in list) {
                    g.isRecommended = false
                    if (best == null) {
                        best = g
                        continue
                    }
                    val prioCur = calcPriority(g)
                    val prioBest = calcPriority(best)
                    if (prioCur > prioBest) {
                        best = g
                    } else if (prioCur == prioBest) {
                        val cmp = compareVers(g.version, best.version)
                        if (cmp > 0 || (cmp == 0 && g.id > best.id)) {
                            best = g
                        }
                    }
                }
                best?.isRecommended = true
            }

            val sortedGames = verifiedGames.sortedWith { a, b ->
                val keyA = a.serialId.ifEmpty { a.finalTitle.ifEmpty { a.title } }.uppercase(Locale.ROOT)
                val keyB = b.serialId.ifEmpty { b.finalTitle.ifEmpty { b.title } }.uppercase(Locale.ROOT)
                val keyCmp = keyA.compareTo(keyB)
                if (keyCmp != 0) {
                    keyCmp
                } else {
                    if (a.isRecommended != b.isRecommended) {
                        if (a.isRecommended) -1 else 1
                    } else {
                        val prioA = calcPriority(a)
                        val prioB = calcPriority(b)
                        if (prioA != prioB) {
                            prioB.compareTo(prioA)
                        } else {
                            val verCmp = compareVers(b.version, a.version)
                            if (verCmp != 0) verCmp else {
                                val extCmp = a.extensionClean.compareTo(b.extensionClean)
                                if (extCmp != 0) extCmp else a.id.compareTo(b.id)
                            }
                        }
                    }
                }
            }

            if (sortedGames.isNotEmpty()) {
                saveCatalogCache(context, sortedGames)
            }
            sortedGames
        } catch (e: kotlinx.coroutines.CancellationException) {
            throw e
        } catch (e: Exception) {
            Log.warning("[StormGamesWorld] Sync fallback to cache (${e.message})")
            getCachedCatalog(context)
        }
    }
}
