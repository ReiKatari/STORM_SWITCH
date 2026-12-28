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
    private val USER_AGENT: String
        get() = StormNetwork.BROWSER_USER_AGENT

    private val httpClient: OkHttpClient by lazy {
        OkHttpClient.Builder()
            .followRedirects(true)
            .followSslRedirects(true)
            .connectTimeout(25, TimeUnit.SECONDS)
            .readTimeout(35, TimeUnit.SECONDS)
            .writeTimeout(35, TimeUnit.SECONDS)
            .build()
    }

    // Live-verified against GameBanana API v11 (Switch 1 & Switch 2, 2026)
    fun resolveGameBananaGameId(titleIdLong: Long, gameName: String): Int {
        when (titleIdLong) {
            0x0400C3F00006E000L, 0x0400C3F00895E000L -> return 22152 // Mario Kart World
            0x040074A01BF12000L, 0x040074A018F32000L -> return 23092 // Donkey Kong Bananza
            0x040015100B514000L, 0x040015100B5B4000L -> return 18604 // Super Mario Bros. Wonder (Switch 2)
            0x04004D300C5AE000L, 0x04004D300C5AF000L -> return 15908 // Kirby and the Forgotten Land (Switch 2)
            0x040036601D380000L, 0x0400965017338000L, 0x0400C9D013F0E000L -> return 20512 // Super Mario Party Jamboree (Switch 2)
            0x0400486024DEC000L -> return 7060  // The Legend of Zelda: Ocarina of Time
            0x01007EF00011E000L -> return 6386  // The Legend of Zelda: Breath of the Wild (Switch)
            0x0100F2C0115B6000L -> return 7617  // The Legend of Zelda: Tears of the Kingdom
            0x01008CF01BAAC000L, 0x01008CF01BAEC000L -> return 20511 // The Legend of Zelda: Echoes of Wisdom
            0x01006BB00C6F0000L -> return 7562  // The Legend of Zelda: Link's Awakening (Switch)
            0x01002DA013484000L -> return 12657 // The Legend of Zelda: Skyward Sword HD
            0x01002B00111A2000L -> return 8483  // Hyrule Warriors: Age of Calamity
            0x01006A800016E000L -> return 6498  // Super Smash Bros. Ultimate
            0x0100000000010000L -> return 6376  // Super Mario Odyssey
            0x0100152000022000L -> return 6507  // Mario Kart 8 Deluxe
            0x010015100B514000L -> return 18604 // Super Mario Bros. Wonder
            0x010028600EBDA000L -> return 8482  // Super Mario 3D World + Bowser's Fury
            0x010049900F546000L, 0x0100427010476000L -> return 8481 // Super Mario 3D All-Stars
            0x0100EA80032EA000L -> return 6886  // New Super Mario Bros. U Deluxe
            0x01009B90006DC000L -> return 7348  // Super Mario Maker 2
            0x0100BC0018138000L, 0x01008D3017B4C000L -> return 18647 // Super Mario RPG (2023)
            0x010019401051C000L -> return 16585 // Mario Strikers: Battle League
            0x010036B0034E4000L -> return 6712  // Super Mario Party
            0x01006FE013472000L -> return 14332 // Mario Party Superstars
            0x010036601D380000L, 0x0100C9D013F0E000L, 0x0100965017338000L -> return 20512 // Super Mario Party Jamboree
            0x010091801E8B2000L, 0x01006D0017F7A000L, 0x0100600017F7A000L -> return 20508 // Mario & Luigi: Brothership
            0x0100ECD018EBE000L, 0x01004D701742A000L -> return 19143 // Paper Mario: The Thousand-Year Door
            0x0100A3900C3E2000L -> return 8318  // Paper Mario: The Origami King
            0x0100DCA0064A6000L, 0x0100D870045B6000L -> return 7659 // Luigi's Mansion 3
            0x0100C2A01A03A000L, 0x0100C8901844A000L, 0x0100EB501BB68000L -> return 19208 // Luigi's Mansion 2 HD
            0x0100FA701A7CA000L, 0x010006701B4B2000L -> return 19206 // Princess Peach: Showtime!
            0x01006F8002326000L -> return 7923  // Animal Crossing: New Horizons
            0x0100F43008C44000L -> return 23582 // Pokemon Legends: Z-A
            0x0100A3D008C5C000L, 0x01008F6008C5E000L, 0x01008C30086E0000L, 0x0100A3D0086EE000L -> return 17220 // Pokemon Scarlet & Violet
            0x0100ABF008968000L, 0x01008DB008C2C000L -> return 7676 // Pokemon Sword & Shield
            0x01001F5010DFA000L -> return 15053 // Pokemon Legends: Arceus
            0x0100000011D90000L, 0x010018E011D92000L -> return 14783 // Pokemon Brilliant Diamond & Shining Pearl
            0x010003F003A34000L, 0x0100151003A36000L -> return 6773 // Pokemon Let's Go!
            0x010093801237C000L, 0x01005AF00BA7A000L -> return 14275 // Metroid Dread
            0x0100121014688000L, 0x010012101468C000L -> return 17936 // Metroid Prime Remastered
            0x01005CA01580E000L, 0x01005CA0157CA000L, 0x010053201F9B4000L -> return 17354 // Persona 5 Royal (Switch)
            0x010074F013262000L -> return 16871 // Xenoblade Chronicles 3
            0x0100E95004038000L -> return 7242  // Xenoblade Chronicles 2
            0x0100FF500E34A000L -> return 8221  // Xenoblade Chronicles: Definitive Edition
            0x0100453019AA8000L -> return 22078 // Xenoblade Chronicles X: Definitive Edition
            0x0100C2500FC20000L -> return 15056 // Splatoon 3
            0x01003C700009C000L, 0x01003BC0000A0000L -> return 6383 // Splatoon 2
            0x0100A6301214E000L, 0x0100C9A00ECE6000L -> return 17832 // Fire Emblem Engage
            0x010055D009F78000L, 0x01005FA00BAFA000L -> return 7492 // Fire Emblem: Three Houses
            0x01007E3015C3E000L -> return 16735 // Fire Emblem Warriors: Three Hopes
            0x01004A4010F22000L, 0x01004A4010FEA000L, 0x01004A4010FE8000L -> return 17404 // Bayonetta 3
            0x01004D300C5AE000L -> return 15908 // Kirby and the Forgotten Land
            0x0100483017770000L -> return 17438 // Kirby's Return to Dream Land Deluxe
            0x01007E3006DDA000L -> return 6623  // Kirby Star Allies
            0x010069200E60E000L, 0x0100AA80194B0000L -> return 18712 // Pikmin 4
            0x010056D015DB6000L, 0x01004C90141A4000L, 0x0100508013AE0000L, 0x010003200D166000L -> return 17497 // Sonic Frontiers (Switch)
            0x0100B04011742000L, 0x0100830007780000L -> return 8898 // Monster Hunter Rise
            0x01007300020FA000L -> return 7629  // Astral Chain
            0x010077200889E000L, 0x0100C1F0051B2000L -> return 19071 // Donkey Kong Country: Tropical Freeze
            0x0100B870097D6000L -> return 14768 // Shin Megami Tensei V
            0x01000B901C46E000L, 0x01006F801BC4C000L, 0x01007E3019808000L -> return 19905 // Shin Megami Tensei V: Vengeance
            0x01000BC0000A0000L -> return 8609  // Hollow Knight
            0x0100735010B46000L, 0x0100535012974000L -> return 8720 // Hades
        }

        val lower = gameName.lowercase()
        return when {
            lower.contains("mario kart world") -> 22152
            lower.contains("donkey kong bananza") -> 23092
            lower.contains("legends: z-a") || lower.contains("legends z-a") -> 23582
            lower.contains("metroid prime 4") -> 23873
            lower.contains("echoes of wisdom") -> 20511
            lower.contains("brothership") -> 20508
            lower.contains("jamboree") -> 20512
            lower.contains("thousand-year door") || lower.contains("thousand year door") -> 19143
            lower.contains("xenoblade chronicles x") -> 22078
            lower.contains("princess peach") -> 19206
            lower.contains("silksong") -> 23332
            lower.contains("shadow generations") -> 19886
            lower.contains("luigi's mansion 2") || lower.contains("luigis mansion 2") -> 19208
            lower.contains("breath of the wild") || lower.contains("botw") -> 6386
            lower.contains("tears of the kingdom") || lower.contains("totk") -> 7617
            lower.contains("link's awakening") -> 7562
            lower.contains("skyward sword") -> 12657
            lower.contains("ocarina of time") -> 7060
            lower.contains("age of calamity") -> 8483
            lower.contains("smash bros") || lower.contains("smash ultimate") -> 6498
            lower.contains("mario odyssey") -> 6376
            lower.contains("mario kart 8") -> 6507
            lower.contains("mario wonder") || lower.contains("mario bros. wonder") -> 18604
            lower.contains("bowser's fury") || lower.contains("3d world") -> 8482
            lower.contains("3d all-stars") -> 8481
            lower.contains("u deluxe") -> 6886
            lower.contains("mario maker 2") -> 7348
            lower.contains("super mario rpg") -> 18647
            lower.contains("battle league") -> 16585
            lower.contains("mario party superstars") -> 14332
            lower.contains("super mario party") -> 6712
            lower.contains("origami king") -> 8318
            lower.contains("luigi's mansion 3") -> 7659
            lower.contains("animal crossing") -> 7923
            lower.contains("scarlet") || lower.contains("violet") -> 17220
            lower.contains("sword") || lower.contains("shield") -> 7676
            lower.contains("arceus") -> 15053
            lower.contains("brilliant diamond") || lower.contains("shining pearl") -> 14783
            lower.contains("let's go") -> 6773
            lower.contains("metroid dread") -> 14275
            lower.contains("metroid prime remastered") -> 17936
            lower.contains("persona 5") -> 17354
            lower.contains("persona 4 golden") -> 17433
            lower.contains("xenoblade 3") || lower.contains("xenoblade chronicles 3") -> 16871
            lower.contains("xenoblade 2") || lower.contains("xenoblade chronicles 2") -> 7242
            lower.contains("xenoblade") -> 8221
            lower.contains("splatoon 3") -> 15056
            lower.contains("splatoon 2") -> 6383
            lower.contains("fire emblem engage") -> 17832
            lower.contains("three houses") -> 7492
            lower.contains("three hopes") -> 16735
            lower.contains("bayonetta 3") -> 17404
            lower.contains("forgotten land") -> 15908
            lower.contains("return to dream land") -> 17438
            lower.contains("star allies") -> 6623
            lower.contains("pikmin 4") -> 18712
            lower.contains("sonic frontiers") -> 17497
            lower.contains("sonic superstars") -> 18552
            lower.contains("monster hunter rise") -> 8898
            lower.contains("astral chain") -> 7629
            lower.contains("tropical freeze") -> 19071
            lower.contains("vengeance") -> 19905
            lower.contains("megami tensei v") -> 14768
            lower.contains("hollow knight") -> 8609
            lower.contains("hades ii") -> 23434
            lower.contains("hades") -> 8720
            else -> 0
        }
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

        if (lowerName.endsWith(".7z") || lowerName.endsWith(".rar")) {
            try {
                extract7z(archiveFile, destDir)
                extracted = true
            } catch (e: Exception) {
                Log.error("[GameBananaHelper] 7-Zip/RAR extraction failed: ${e.message}")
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

    private fun resolveSafeArchiveTarget(destDir: File, rawPath: String): File {
        val canonicalBase = destDir.canonicalPath + File.separator
        val outFile = File(destDir, rawPath)
        val canonicalOut = outFile.canonicalPath
        if (!canonicalOut.startsWith(canonicalBase) && canonicalOut != destDir.canonicalPath) {
            throw SecurityException("Blocked Zip-Slip archive entry: $rawPath")
        }
        return outFile
    }

    private fun extract7z(archiveFile: File, destDir: File) {
        destDir.mkdirs()
        ensureSevenZipInit()
        if (sevenZipInitialized) {
            try {
                RandomAccessFile(archiveFile, "r").use { raf ->
                    RandomAccessFileInStream(raf).use { inStream ->
                        SevenZip.openInArchive(null, inStream).use { inArchive ->
                            val simpleArchive = inArchive.simpleInterface
                            for (item in simpleArchive.archiveItems) {
                                val rawPath = item.path?.replace('\\', '/')?.trimStart('/') ?: continue
                                if (rawPath.isEmpty()) continue
                                val outFile = resolveSafeArchiveTarget(destDir, rawPath)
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
                        }
                    }
                }
                return
            } catch (e: SecurityException) {
                throw e
            } catch (e: Exception) {
                Log.error("[GameBananaHelper] SevenZip-JBinding failed, falling back to SevenZFile: ${e.message}")
            }
        }

        SevenZFile(archiveFile).use { sevenZ ->
            var entry = sevenZ.nextEntry
            while (entry != null) {
                val cleanName = entry.name.replace('\\', '/').trimStart('/')
                if (cleanName.isNotEmpty()) {
                    val outFile = resolveSafeArchiveTarget(destDir, cleanName)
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
