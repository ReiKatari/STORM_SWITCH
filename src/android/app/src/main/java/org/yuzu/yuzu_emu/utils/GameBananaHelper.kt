// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import androidx.documentfile.provider.DocumentFile
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import okhttp3.OkHttpClient
import okhttp3.Request
import org.json.JSONArray
import org.json.JSONObject
import org.yuzu.yuzu_emu.model.Game
import org.yuzu.yuzu_emu.utils.FileUtil.copyFilesTo
import org.apache.commons.compress.archivers.sevenz.SevenZFile
import com.github.junrar.Junrar
import net.sf.sevenzipjbinding.SevenZip
import net.sf.sevenzipjbinding.impl.RandomAccessFileInStream
import java.io.File
import java.io.FileOutputStream
import java.io.RandomAccessFile
import java.net.URLEncoder
import java.util.concurrent.TimeUnit

data class GameBananaMod(
    val id: Int,
    val name: String,
    val submitter: String,
    val category: String,
    val downloads: Int,
    val likes: Int,
    val views: Int,
    val date: String,
    val description: String = ""
)

data class GameBananaFile(
    val id: Int,
    val filename: String,
    val downloadUrl: String,
    val filesize: Long,
    val description: String
)

object GameBananaHelper {
    private const val USER_AGENT =
        "Mozilla/5.0 (Linux; Android 14; Mobile) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0.0.0 Mobile Safari/537.36 StormSwitch/4.8.8"

    private val httpClient: OkHttpClient by lazy {
        OkHttpClient.Builder()
            .followRedirects(true)
            .followSslRedirects(true)
            .connectTimeout(25, TimeUnit.SECONDS)
            .readTimeout(35, TimeUnit.SECONDS)
            .writeTimeout(35, TimeUnit.SECONDS)
            .build()
    }

    fun resolveGameBananaGameId(titleIdLong: Long, gameName: String): Int {
        when (titleIdLong) {
            0x01007EF00011E000L -> return 5866   // The Legend of Zelda: Breath of the Wild (Switch)
            0x0100F2C0115B6000L -> return 17654  // The Legend of Zelda: Tears of the Kingdom
            0x01006A800016E000L -> return 6686   // Super Smash Bros. Ultimate
            0x0100000000010000L -> return 6150   // Super Mario Odyssey
            0x0100152000022000L -> return 6507   // Mario Kart 8 Deluxe
            0x01006F8002326000L -> return 8282   // Animal Crossing: New Horizons
            0x0100A3D008C5C000L -> return 16871  // Pokemon Scarlet
            0x01008F6008C5E000L -> return 16871  // Pokemon Violet
            0x0100ABF008968000L -> return 7616   // Pokemon Sword
            0x01008DB008C2C000L -> return 7616   // Pokemon Shield
            0x01001F5010DFA000L -> return 12845  // Pokemon Legends: Arceus
            0x0100000011D90000L -> return 18365  // Pokemon Legends: Z-A
            0x0100000000014000L -> return 7018   // Pokemon: Let's Go, Pikachu!
            0x0100000000015000L -> return 7018   // Pokemon: Let's Go, Eevee!
            0x0100000011DE8000L -> return 12844  // Pokemon Brilliant Diamond / Shining Pearl
            0x01002DA013484000L -> return 11394  // Metroid Dread
            0x0100121014688000L -> return 14457  // Metroid Prime Remastered
            0x01000A10041EA000L -> return 16777  // Persona 5 Royal (Switch)
            0x010074F013262000L -> return 16781  // Xenoblade Chronicles 3
            0x0100E95004038000L -> return 6927   // Xenoblade Chronicles 2
            0x0100FF500E34A000L -> return 8449   // Xenoblade Chronicles: Definitive Edition
            0x0100C2500FC20000L -> return 15797  // Splatoon 3
            0x01003BC0000A0000L -> return 5956   // Splatoon 2
            0x0100C9A00ECE6000L -> return 17462  // Fire Emblem Engage
            0x010055D009F78000L -> return 7460   // Fire Emblem: Three Houses
            0x01004A4010FE8000L -> return 17088  // Bayonetta 3
            0x01004D300C5AE000L -> return 15206  // Kirby and the Forgotten Land
            0x010003200D166000L -> return 17497  // Sonic Frontiers (Switch)
            0x010028600EBDA000L -> return 17655  // Super Mario Bros. Wonder
            0x01009B90006DC000L -> return 6848   // Super Mario Party
            0x0100D8701267E000L -> return 12797  // Mario Party Superstars
            0x01002B4019BCA000L -> return 18980  // Super Mario Party Jamboree
            0x01009AA000FAA000L -> return 6853   // Luigi's Mansion 3
            0x0100B04011742000L -> return 12836  // Super Mario 3D World + Bowser's Fury
            0x01004BC0000AA000L -> return 6554   // Super Mario Maker 2
            0x01004A5013054000L -> return 18600  // The Legend of Zelda: Echoes of Wisdom
            0x01006BB00C6F0000L -> return 7433   // The Legend of Zelda: Link's Awakening
            0x010065800002A000L -> return 6168   // The Legend of Zelda: Skyward Sword HD
        }

        val lower = gameName.lowercase()
        if (lower.contains("breath of the wild") || lower.contains("botw")) return 5866
        if (lower.contains("tears of the kingdom") || lower.contains("totk")) return 17654
        if (lower.contains("smash bros") || lower.contains("smash ultimate")) return 6686
        if (lower.contains("mario odyssey")) return 6150
        if (lower.contains("mario kart 8")) return 6507
        if (lower.contains("animal crossing")) return 8282
        if (lower.contains("metroid dread")) return 11394
        if (lower.contains("metroid prime")) return 14457
        if (lower.contains("splatoon 3")) return 15797
        if (lower.contains("splatoon 2")) return 5956
        if (lower.contains("persona 5")) return 16777
        if (lower.contains("xenoblade 3")) return 16781
        if (lower.contains("xenoblade 2")) return 6927
        if (lower.contains("sonic frontiers")) return 17497
        if (lower.contains("mario wonder")) return 17655
        if (lower.contains("echoes of wisdom")) return 18600
        if (lower.contains("jamboree")) return 18980

        return 0
    }

    fun cleanTitle(rawTitle: String): String {
        var clean = rawTitle
        clean = clean.replace(Regex("\\.(nsp|nsz|xci|xcz|zip|rar|7z)$", RegexOption.IGNORE_CASE), "")
        clean = clean.replace(Regex("\\[.*?\\]"), " ")
        clean = clean.replace(Regex("\\(.*?\\)"), " ")
        clean = clean.replace(Regex("\\{.*?\\}"), " ")
        clean = clean.replace("™", "").replace("®", "").replace(":", " ").replace("_", " ").replace("-", " ")
        return clean.replace(Regex("\\s+"), " ").trim()
    }

    private fun fetchJson(url: String): String? {
        return try {
            val request = Request.Builder()
                .url(url)
                .header("User-Agent", USER_AGENT)
                .header("Accept", "application/json, text/plain, */*")
                .build()

            val response = httpClient.newCall(request).execute()
            if (response.isSuccessful) {
                response.body?.string()
            } else {
                null
            }
        } catch (e: Exception) {
            e.printStackTrace()
            null
        }
    }

    private fun parseModObject(obj: JSONObject): GameBananaMod? {
        val id = obj.optInt("_idRow", 0)
        val name = obj.optString("_sName", "").ifEmpty { obj.optString("name", "") }
        if (id <= 0 || name.isEmpty()) return null

        val submitterObj = obj.optJSONObject("_aSubmitter")
        val submitter = submitterObj?.optString("_sName", "")
            ?: obj.optString("submitter", "")

        val rootCatObj = obj.optJSONObject("_aRootCategory")
        val category = rootCatObj?.optString("_sName", "")
            ?: obj.optString("category", "")

        val downloads = obj.optInt("_nDownloadCount", 0)
        val likes = obj.optInt("_nLikeCount", 0)
        val views = obj.optInt("_nViewCount", 0)
        val description = obj.optString("_sDescription", "").ifEmpty { obj.optString("_sText", "") }

        return GameBananaMod(
            id = id,
            name = name,
            submitter = submitter,
            category = category,
            downloads = downloads,
            likes = likes,
            views = views,
            date = "",
            description = description
        )
    }

    suspend fun searchMods(
        game: Game,
        query: String = "",
        page: Int = 1,
        sortIndex: Int = 0
    ): List<GameBananaMod> = withContext(Dispatchers.IO) {
        val programIdLong = try {
            game.programId.toULong(16).toLong()
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameBananaHelper] ${err.message ?: "error"}")
            try {
                game.programId.toLong()
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameBananaHelper] ${err.message ?: "error"}")
                0L
            }
        }

        val gameBananaGameId = resolveGameBananaGameId(programIdLong, game.title)
        val baseTitle = cleanTitle(game.title)
        val trimmedQuery = query.trim()

        val sortParam = when (sortIndex) {
            0 -> "Generic_MostDownloaded"
            1 -> "Generic_MostLiked"
            2 -> "Generic_MostViewed"
            3 -> "Generic_Latest"
            4 -> "Generic_Alphabetical"
            else -> "Generic_MostDownloaded"
        }

        val results = mutableListOf<GameBananaMod>()

        if (gameBananaGameId > 0 && trimmedQuery.isEmpty()) {
            val url = "https://gamebanana.com/apiv11/Mod/Index?_aFilters[Generic_Game]=$gameBananaGameId&_sSort=$sortParam&_nPage=$page&_nPerpage=40"
            val json = fetchJson(url)
            if (json != null) {
                try {
                    val root = JSONObject(json)
                    val records = root.optJSONArray("_aRecords") ?: JSONArray()
                    for (i in 0 until records.length()) {
                        val mod = parseModObject(records.getJSONObject(i))
                        if (mod != null) results.add(mod)
                    }
                } catch (e: Exception) {
                    e.printStackTrace()
                }
            }
        }

        if (results.isEmpty()) {
            val searchTerm = if (trimmedQuery.isNotEmpty()) {
                if (gameBananaGameId > 0) trimmedQuery else "$baseTitle $trimmedQuery Switch"
            } else {
                "$baseTitle Switch"
            }

            val encodedTerm = URLEncoder.encode(searchTerm, "UTF-8")
            val url = if (gameBananaGameId > 0 && trimmedQuery.isNotEmpty()) {
                "https://gamebanana.com/apiv11/Util/Search/Results?_sSearchString=$encodedTerm&_idGameRow=$gameBananaGameId&_sModelName=Mod&_nPage=$page&_nPerpage=40"
            } else {
                "https://gamebanana.com/apiv11/Util/Search/Results?_sSearchString=$encodedTerm&_sModelName=Mod&_nPage=$page&_nPerpage=40"
            }

            val json = fetchJson(url)
            if (json != null) {
                try {
                    val root = JSONObject(json)
                    val records = root.optJSONArray("_aRecords") ?: JSONArray()
                    for (i in 0 until records.length()) {
                        val mod = parseModObject(records.getJSONObject(i))
                        if (mod != null) results.add(mod)
                    }
                } catch (e: Exception) {
                    e.printStackTrace()
                }
            }
        }

        // Apply local sort if from search endpoint
        when (sortIndex) {
            0 -> results.sortByDescending { it.downloads }
            1 -> results.sortByDescending { it.likes }
            2 -> results.sortByDescending { it.views }
            3 -> results.sortByDescending { it.id }
            4 -> results.sortBy { it.name.lowercase() }
        }

        results
    }

    suspend fun getModFiles(modId: Int): Pair<String, List<GameBananaFile>> = withContext(Dispatchers.IO) {
        val files = mutableListOf<GameBananaFile>()
        var description = ""
        val urlString = "https://gamebanana.com/apiv11/Mod/$modId/ProfilePage"

        try {
            val jsonText = fetchJson(urlString) ?: return@withContext Pair(description, files)
            val root = JSONObject(jsonText)
            description = root.optString("_sDescription", "").ifEmpty { root.optString("_sText", "") }
            val filesArray = root.optJSONArray("_aFiles") ?: JSONArray()

            for (i in 0 until filesArray.length()) {
                val f = filesArray.getJSONObject(i)
                val fileId = f.optInt("_idRow", 0)
                val filename = f.optString("_sFile", "")
                val downloadUrl = f.optString("_sDownloadUrl", "")
                val filesize = f.optLong("_nFilesize", 0L)
                val desc = f.optString("_sDescription", "")

                if (downloadUrl.isNotEmpty()) {
                    files.add(
                        GameBananaFile(
                            id = fileId,
                            filename = filename,
                            downloadUrl = downloadUrl,
                            filesize = filesize,
                            description = desc
                        )
                    )
                }
            }
        } catch (e: Exception) {
            e.printStackTrace()
        }
        Pair(description, files)
    }

    private fun findSubdirIgnoreCase(dir: File, name: String): File? {
        if (!dir.exists() || !dir.isDirectory) return null
        if (dir.name.equals(name, ignoreCase = true)) return dir
        dir.listFiles()?.forEach { file ->
            if (file.isDirectory) {
                val found = findSubdirIgnoreCase(file, name)
                if (found != null) return found
            }
        }
        return null
    }

    private fun unwrapSingleFolder(dir: File): File {
        var current = dir
        while (true) {
            val children = current.listFiles() ?: break
            val subdirs = children.filter { it.isDirectory }
            val files = children.filter { it.isFile }
            // If there's exactly 1 directory and no files, or only metadata files (.txt, .md, .nfo), step into it
            if (subdirs.size == 1 && (files.isEmpty() || files.all { it.name.endsWith(".txt", true) || it.name.endsWith(".md", true) || it.name.endsWith(".nfo", true) })) {
                val subName = subdirs[0].name.lowercase()
                if (subName == "romfs" || subName == "exefs" || subName == "cheats" || subName == "romfslite" || subName == "romfs_ext") {
                    break
                }
                current = subdirs[0]
            } else {
                break
            }
        }
        return current
    }

    fun organizeModStructure(sourceDir: File, targetDir: File) {
        var organized = false

        // 1. Search for ANY romfs or romfslite or romfs_ext directory anywhere in sourceDir
        val romfsDirs = sourceDir.walkTopDown().filter {
            it.isDirectory && (it.name.equals("romfs", ignoreCase = true) ||
                it.name.equals("romfslite", ignoreCase = true) ||
                it.name.equals("romfs_ext", ignoreCase = true))
        }.toList()

        if (romfsDirs.isNotEmpty()) {
            val targetRomfs = File(targetDir, "romfs")
            targetRomfs.mkdirs()
            romfsDirs.forEach { rDir ->
                rDir.listFiles()?.forEach { child ->
                    if (child.isDirectory) {
                        child.copyRecursively(File(targetRomfs, child.name), overwrite = true)
                    } else if (child.isFile) {
                        child.copyTo(File(targetRomfs, child.name), overwrite = true)
                    }
                }
            }
            organized = true
        }

        // 2. Search for ANY exefs directory anywhere in sourceDir
        val exefsDirs = sourceDir.walkTopDown().filter {
            it.isDirectory && it.name.equals("exefs", ignoreCase = true)
        }.toList()

        if (exefsDirs.isNotEmpty()) {
            val targetExefs = File(targetDir, "exefs")
            targetExefs.mkdirs()
            exefsDirs.forEach { eDir ->
                eDir.listFiles()?.forEach { child ->
                    if (child.isDirectory) {
                        child.copyRecursively(File(targetExefs, child.name), overwrite = true)
                    } else if (child.isFile) {
                        child.copyTo(File(targetExefs, child.name), overwrite = true)
                    }
                }
            }
            organized = true
        }

        // 3. Search for ANY cheats directory anywhere in sourceDir
        val cheatsDirs = sourceDir.walkTopDown().filter {
            it.isDirectory && it.name.equals("cheats", ignoreCase = true)
        }.toList()

        if (cheatsDirs.isNotEmpty()) {
            val targetCheats = File(targetDir, "cheats")
            targetCheats.mkdirs()
            cheatsDirs.forEach { cDir ->
                cDir.listFiles()?.forEach { child ->
                    if (child.isDirectory) {
                        child.copyRecursively(File(targetCheats, child.name), overwrite = true)
                    } else if (child.isFile) {
                        child.copyTo(File(targetCheats, child.name), overwrite = true)
                    }
                }
            }
            organized = true
        }

        // 4. Search for .ips or .pchtxt patch files anywhere in sourceDir
        val patchFiles = sourceDir.walkTopDown().filter {
            it.isFile && (it.extension.equals("ips", ignoreCase = true) || it.extension.equals("pchtxt", ignoreCase = true))
        }.toList()

        if (patchFiles.isNotEmpty()) {
            val targetExefs = File(targetDir, "exefs")
            targetExefs.mkdirs()
            patchFiles.forEach { patch ->
                patch.copyTo(File(targetExefs, patch.name), overwrite = true)
            }
            organized = true
        }

        // 5. Search for cheat .txt files (16 hex character filename like 01007EF00011E000.txt or build ID)
        val cheatTxtFiles = sourceDir.walkTopDown().filter {
            it.isFile && it.extension.equals("txt", ignoreCase = true) &&
                (it.nameWithoutExtension.matches(Regex("^[0-9a-fA-F]{16}$")) || it.parentFile?.name.equals("cheats", ignoreCase = true))
        }.toList()

        if (cheatTxtFiles.isNotEmpty()) {
            val targetCheats = File(targetDir, "cheats")
            targetCheats.mkdirs()
            cheatTxtFiles.forEach { cheatFile ->
                cheatFile.copyTo(File(targetCheats, cheatFile.name), overwrite = true)
            }
            organized = true
        }

        // 6. If no standard directory structure was detected, unwrap root and wrap bare files/folders into romfs
        if (!organized) {
            val effectiveRoot = unwrapSingleFolder(sourceDir)
            val targetRomfs = File(targetDir, "romfs")
            targetRomfs.mkdirs()
            effectiveRoot.listFiles()?.forEach { child ->
                val isMeta = child.isFile && (child.name.startsWith("readme", true) ||
                    child.name.startsWith("license", true) ||
                    child.name.endsWith(".md", true) ||
                    child.name.endsWith(".txt", true) ||
                    child.name.endsWith(".nfo", true))
                if (!isMeta) {
                    if (child.isDirectory) {
                        child.copyRecursively(File(targetRomfs, child.name), overwrite = true)
                    } else if (child.isFile) {
                        child.copyTo(File(targetRomfs, child.name), overwrite = true)
                    }
                }
            }
        }
    }

    suspend fun downloadAndInstallMod(
        game: Game,
        modName: String,
        file: GameBananaFile,
        onProgress: (Int) -> Unit
    ): Boolean = withContext(Dispatchers.IO) {
        try {
            val request = Request.Builder()
                .url(file.downloadUrl)
                .header("User-Agent", USER_AGENT)
                .build()

            val response = httpClient.newCall(request).execute()
            if (!response.isSuccessful || response.body == null) {
                return@withContext false
            }

            val cleanModName = modName.replace(Regex("[^a-zA-Z0-9._ -]"), "_").trim()
            val finalModName = if (cleanModName.isEmpty()) "GameBananaMod" else cleanModName
            val targetDir = File(game.addonDir, finalModName)
            targetDir.mkdirs()

            val isZip = file.filename.endsWith(".zip", ignoreCase = true) ||
                file.filename.endsWith(".7z", ignoreCase = true) ||
                file.filename.endsWith(".rar", ignoreCase = true)

            val tempFile = File(game.addonDir, "temp_${System.currentTimeMillis()}_${file.filename}")
            val totalSize = if (file.filesize > 0) file.filesize else (response.body?.contentLength() ?: 0L)

            response.body!!.byteStream().use { input ->
                FileOutputStream(tempFile).use { output ->
                    val buffer = ByteArray(8192)
                    var bytesRead: Int
                    var totalRead = 0L
                    while (input.read(buffer).also { bytesRead = it } != -1) {
                        output.write(buffer, 0, bytesRead)
                        totalRead += bytesRead
                        if (totalSize > 0) {
                            val progress = ((totalRead * 100) / totalSize).toInt()
                            onProgress(progress.coerceIn(0, 100))
                        }
                    }
                }
            }

            if (isZip) {
                val tempExtractDir = File(game.addonDir, "temp_extract_${System.currentTimeMillis()}")
                tempExtractDir.mkdirs()
                try {
                    extractArchive(tempFile, tempExtractDir)
                    organizeModStructure(tempExtractDir, targetDir)
                } finally {
                    tempExtractDir.deleteRecursively()
                    tempFile.delete()
                }
            } else if (file.filename.endsWith(".ips", ignoreCase = true) || file.filename.endsWith(".pchtxt", ignoreCase = true)) {
                val exefs = File(targetDir, "exefs")
                exefs.mkdirs()
                tempFile.copyTo(File(exefs, file.filename), overwrite = true)
                tempFile.delete()
            } else if (file.filename.endsWith(".txt", ignoreCase = true) && file.filename.substringBeforeLast(".").matches(Regex("^[0-9a-fA-F]{16}$"))) {
                val cheats = File(targetDir, "cheats")
                cheats.mkdirs()
                tempFile.copyTo(File(cheats, file.filename), overwrite = true)
                tempFile.delete()
            } else {
                val romfs = File(targetDir, "romfs")
                romfs.mkdirs()
                tempFile.copyTo(File(romfs, file.filename), overwrite = true)
                tempFile.delete()
            }

            val hasFiles = targetDir.walkTopDown().any { it.isFile }
            if (!hasFiles) {
                targetDir.deleteRecursively()
                return@withContext false
            }
            true
        } catch (e: Exception) {
            e.printStackTrace()
            false
        }
    }

    fun extractArchive(archiveFile: File, destDir: File) {
        val lowerName = archiveFile.name.lowercase()
        var extracted = false

        if (lowerName.endsWith(".7z")) {
            try {
                extract7z(archiveFile, destDir)
                extracted = true
            } catch (e: Exception) {
                Log.error("[GameBananaHelper] 7z extraction failed: ${e.message}")
            }
        } else if (lowerName.endsWith(".rar")) {
            try {
                Junrar.extract(archiveFile, destDir)
                extracted = true
            } catch (e: Exception) {
                Log.error("[GameBananaHelper] RAR extraction failed: ${e.message}")
            }
        } else {
            try {
                FileUtil.unzipToInternalStorage(archiveFile.absolutePath, destDir)
                extracted = true
            } catch (e: Exception) {
                Log.error("[GameBananaHelper] Zip extraction failed: ${e.message}")
            }
        }

        if (!extracted) {
            try {
                extract7z(archiveFile, destDir)
                extracted = true
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameBananaHelper] ${err.message ?: "error"}") }
        }
        if (!extracted) {
            try {
                Junrar.extract(archiveFile, destDir)
                extracted = true
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameBananaHelper] ${err.message ?: "error"}") }
        }
        if (!extracted) {
            FileUtil.unzipToInternalStorage(archiveFile.absolutePath, destDir)
        }
    }

    @Volatile
    private var sevenZipInitialized = false

    private fun ensureSevenZipInit() {
        if (!sevenZipInitialized) {
            synchronized(this) {
                if (!sevenZipInitialized) {
                    try {
                        System.loadLibrary("7-Zip-JBinding")
                        SevenZip.initLoadedLibraries()
                        sevenZipInitialized = true
                    } catch (e: UnsatisfiedLinkError) {
                        Log.error("[GameBananaHelper] SevenZip native init failed: ${e.message}")
                    } catch (e: Exception) {
                        Log.error("[GameBananaHelper] SevenZip native init failed: ${e.message}")
                    }
                }
            }
        }
    }

    private fun extract7z(archiveFile: File, destDir: File) {
        ensureSevenZipInit()
        if (sevenZipInitialized) {
            try {
                val raf = RandomAccessFile(archiveFile, "r")
                val inStream = RandomAccessFileInStream(raf)
                val inArchive = SevenZip.openInArchive(null, inStream)
                val simpleArchive = inArchive.simpleInterface
                for (item in simpleArchive.archiveItems) {
                    val rawPath = item.path?.replace('\\', '/')?.trimStart('/') ?: continue
                    if (rawPath.isEmpty()) continue
                    val outFile = File(destDir, rawPath)
                    if (item.isFolder) {
                        outFile.mkdirs()
                    } else {
                        outFile.parentFile?.mkdirs()
                        FileOutputStream(outFile).use { fos ->
                            item.extractSlow { data ->
                                fos.write(data)
                                data.size
                            }
                        }
                    }
                }
                simpleArchive.close()
                inArchive.close()
                inStream.close()
                raf.close()
                return
            } catch (e: Exception) {
                Log.error("[GameBananaHelper] SevenZip-JBinding failed, falling back to SevenZFile: ${e.message}")
            }
        }

        SevenZFile(archiveFile).use { sevenZ ->
            var entry = sevenZ.nextEntry
            while (entry != null) {
                val cleanName = entry.name.replace('\\', '/').trimStart('/')
                if (cleanName.isNotEmpty()) {
                    val outFile = File(destDir, cleanName)
                    if (entry.isDirectory) {
                        outFile.mkdirs()
                    } else {
                        outFile.parentFile?.mkdirs()
                        FileOutputStream(outFile).use { fos ->
                            val buf = ByteArray(8192)
                            var len: Int
                            while (sevenZ.read(buf).also { len = it } > 0) {
                                fos.write(buf, 0, len)
                            }
                        }
                    }
                }
                entry = sevenZ.nextEntry
            }
        }
    }

    /**
     * Manually installs a mod from a selected file URI (ZIP archive or single patch/cheat/romfs file)
     * into load/<TitleID>/<ModName>/ with automatic directory structure organization.
     */
    suspend fun installManualMod(
        game: Game,
        uri: Uri,
        context: Context,
        customModName: String? = null,
        onProgress: (Int) -> Unit = {}
    ): Pair<Boolean, String> = withContext(Dispatchers.IO) {
        try {
            var fileName = "ManualMod"
            val cursor = context.contentResolver.query(uri, null, null, null, null)
            cursor?.use {
                if (it.moveToFirst()) {
                    val nameIndex = it.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                    if (nameIndex >= 0) {
                        val name = it.getString(nameIndex)
                        if (!name.isNullOrBlank()) {
                            fileName = name
                        }
                    }
                }
            }

            val modName = customModName?.takeIf { it.isNotBlank() }
                ?: fileName.substringBeforeLast(".").trim()
            val cleanModName = modName.replace(Regex("[^a-zA-Z0-9._ -]"), "_").trim()
            val finalModName = if (cleanModName.isEmpty()) "ManualMod_${System.currentTimeMillis()}" else cleanModName

            val targetDir = File(game.addonDir, finalModName)
            targetDir.mkdirs()

            val tempFile = File(game.addonDir, "temp_manual_${System.currentTimeMillis()}_$fileName")
            context.contentResolver.openInputStream(uri)?.use { input ->
                FileOutputStream(tempFile).use { output ->
                    input.copyTo(output)
                }
            } ?: return@withContext Pair(false, "Could not read source file")

            val isZip = fileName.endsWith(".zip", ignoreCase = true) ||
                fileName.endsWith(".7z", ignoreCase = true) ||
                fileName.endsWith(".rar", ignoreCase = true)

            if (isZip) {
                val tempExtractDir = File(game.addonDir, "temp_extract_manual_${System.currentTimeMillis()}")
                tempExtractDir.mkdirs()
                try {
                    extractArchive(tempFile, tempExtractDir)
                    organizeModStructure(tempExtractDir, targetDir)
                } finally {
                    tempExtractDir.deleteRecursively()
                    tempFile.delete()
                }
            } else if (fileName.endsWith(".ips", ignoreCase = true) || fileName.endsWith(".pchtxt", ignoreCase = true)) {
                val exefs = File(targetDir, "exefs")
                exefs.mkdirs()
                tempFile.copyTo(File(exefs, fileName), overwrite = true)
                tempFile.delete()
            } else if (fileName.endsWith(".txt", ignoreCase = true) && fileName.substringBeforeLast(".").matches(Regex("^[0-9a-fA-F]{16}$"))) {
                val cheats = File(targetDir, "cheats")
                cheats.mkdirs()
                tempFile.copyTo(File(cheats, fileName), overwrite = true)
                tempFile.delete()
            } else {
                val romfs = File(targetDir, "romfs")
                romfs.mkdirs()
                tempFile.copyTo(File(romfs, fileName), overwrite = true)
                tempFile.delete()
            }

            val hasFiles = targetDir.walkTopDown().any { it.isFile }
            if (!hasFiles) {
                targetDir.deleteRecursively()
                return@withContext Pair(false, "No valid mod files could be extracted")
            }

            Pair(true, finalModName)
        } catch (e: Exception) {
            e.printStackTrace()
            Pair(false, e.message ?: "Unknown error")
        }
    }

    /**
     * Manually installs a mod from a selected directory DocumentFile tree
     * into load/<TitleID>/<ModName>/ with automatic directory structure organization.
     */
    suspend fun installManualModDirectory(
        game: Game,
        treeUri: Uri,
        context: Context,
        onProgress: (Int) -> Unit = {}
    ): Pair<Boolean, String> = withContext(Dispatchers.IO) {
        try {
            if (treeUri.scheme == "file") {
                val srcDir = File(treeUri.path ?: return@withContext Pair(false, "Invalid directory"))
                if (!srcDir.exists() || !srcDir.isDirectory) {
                    return@withContext Pair(false, "Invalid directory")
                }
                val cleanModName = srcDir.name.replace(Regex("[^a-zA-Z0-9._ -]"), "_").trim()
                val finalModName = if (cleanModName.isEmpty()) "ManualMod_${System.currentTimeMillis()}" else cleanModName
                val targetDir = File(game.addonDir, finalModName).apply { mkdirs() }
                val tempDir = File(game.addonDir, "temp_tree_${System.currentTimeMillis()}").apply { mkdirs() }
                try {
                    srcDir.copyRecursively(tempDir, overwrite = true)
                    organizeModStructure(tempDir, targetDir)
                } finally {
                    tempDir.deleteRecursively()
                }
                return@withContext Pair(true, finalModName)
            }
            val docDir = DocumentFile.fromTreeUri(context, treeUri)
                ?: return@withContext Pair(false, "Invalid directory")
            val dirName = docDir.name ?: "ManualMod"
            val cleanModName = dirName.replace(Regex("[^a-zA-Z0-9._ -]"), "_").trim()
            val finalModName = if (cleanModName.isEmpty()) "ManualMod_${System.currentTimeMillis()}" else cleanModName
            val targetDir = File(game.addonDir, finalModName)
            targetDir.mkdirs()

            val tempDir = File(game.addonDir, "temp_tree_${System.currentTimeMillis()}")
            tempDir.mkdirs()
            try {
                docDir.copyFilesTo(tempDir) { _, _ -> false }
                organizeModStructure(tempDir, targetDir)
            } finally {
                tempDir.deleteRecursively()
            }

            Pair(true, finalModName)
        } catch (e: Exception) {
            e.printStackTrace()
            Pair(false, e.message ?: "Unknown error")
        }
    }
}
