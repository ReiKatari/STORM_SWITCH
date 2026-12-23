// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.content.Context
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import okhttp3.OkHttpClient
import okhttp3.Request
import org.json.JSONArray
import org.json.JSONObject
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.YuzuApplication
import java.io.File
import java.io.FileOutputStream
import java.util.concurrent.TimeUnit
import kotlin.random.Random

data class AmiiboEntry(
    val name: String,
    val character: String,
    val gameSeries: String,
    val amiiboSeries: String,
    val type: String,
    val head: String,
    val tail: String,
    val imageUrl: String,
    val switchGames: List<String> = emptyList()
) {
    val fullId: String get() = "${head}${tail}".uppercase()
}

object AmiiboHelper {
    private val USER_AGENT: String
        get() = StormNetwork.BROWSER_USER_AGENT

    private const val DATABASE_CACHE_FILE = "amiibo_cache.json"
    private const val LEGACY_CACHE_FILE = "amiibo_database.json"
    private const val BUNDLED_ASSET_FILE = "amiibo_database.json"
    private const val CACHE_TTL_MS = 24L * 60L * 60L * 1000L

    private val httpClient: OkHttpClient by lazy {
        StormNetwork.sharedClient.newBuilder()
            .connectTimeout(4, TimeUnit.SECONDS)
            .readTimeout(6, TimeUnit.SECONDS)
            .callTimeout(8, TimeUnit.SECONDS)
            .build()
    }

    @Volatile
    private var cachedAmiibos: List<AmiiboEntry> = emptyList()
    var activeAmiiboName: String? = null

    private fun writeCacheAtomically(cacheFile: File, content: String) {
        try {
            cacheFile.parentFile?.mkdirs()
            val tmpFile = File(cacheFile.parentFile, "${cacheFile.name}.tmp")
            tmpFile.writeText(content)
            if (!tmpFile.renameTo(cacheFile)) {
                cacheFile.delete()
                tmpFile.renameTo(cacheFile)
            }
        } catch (err: Exception) {
            org.yuzu.yuzu_emu.utils.Log.warning("[AmiiboHelper] Atomic cache write failed: ${err.message ?: "error"}")
        }
    }

    fun isDatabaseCacheStale(): Boolean {
        val cacheFile = File(YuzuApplication.appContext.cacheDir, DATABASE_CACHE_FILE)
        if (!cacheFile.exists() || cacheFile.length() == 0L) return true
        return (System.currentTimeMillis() - cacheFile.lastModified()) > CACHE_TTL_MS
    }

    suspend fun getCachedOrBundledAmiiboDatabase(): List<AmiiboEntry> =
        withContext(Dispatchers.IO) {
            if (cachedAmiibos.isNotEmpty()) {
                return@withContext cachedAmiibos
            }
            val ctx = YuzuApplication.appContext
            val candidates = listOf(
                File(ctx.cacheDir, DATABASE_CACHE_FILE),
                File(ctx.cacheDir, LEGACY_CACHE_FILE)
            )
            for (file in candidates) {
                if (file.exists() && file.length() > 0L) {
                    try {
                        val parsed = parseAmiiboJson(file.readText())
                        if (parsed.isNotEmpty()) {
                            cachedAmiibos = parsed
                            return@withContext parsed
                        }
                    } catch (err: Exception) {
                        org.yuzu.yuzu_emu.utils.Log.warning("[AmiiboHelper] Cache parse failed for ${file.name}: ${err.message ?: "error"}")
                    }
                }
            }
            try {
                val assetJson = ctx.assets.open(BUNDLED_ASSET_FILE).bufferedReader().use { it.readText() }
                val parsed = parseAmiiboJson(assetJson)
                if (parsed.isNotEmpty()) {
                    cachedAmiibos = parsed
                    return@withContext parsed
                }
            } catch (err: Exception) {
                org.yuzu.yuzu_emu.utils.Log.warning("[AmiiboHelper] Bundled asset parse failed: ${err.message ?: "error"}")
            }
            emptyList()
        }

    suspend fun revalidateAmiiboDatabase(forceRefresh: Boolean = false): Result<List<AmiiboEntry>> =
        withContext(Dispatchers.IO) {
            if (!forceRefresh && cachedAmiibos.isNotEmpty() && !isDatabaseCacheStale()) {
                return@withContext Result.success(cachedAmiibos)
            }
            val cacheFile = File(YuzuApplication.appContext.cacheDir, DATABASE_CACHE_FILE)
            val urls = listOf(
                "https://cdn.jsdelivr.net/gh/N3evin/AmiiboAPI@master/database/amiibo.json",
                "https://raw.githubusercontent.com/N3evin/AmiiboAPI/master/database/amiibo.json",
                "https://www.amiiboapi.org/api/amiibo/"
            )
            var lastError: Exception? = null
            for (url in urls) {
                try {
                    val request = Request.Builder()
                        .url(url)
                        .header("User-Agent", USER_AGENT)
                        .header("Accept", "application/json, text/plain, */*")
                        .build()

                    httpClient.newCall(request).execute().use { response ->
                        if (response.isSuccessful) {
                            val bodyString = response.body?.string()
                            if (!bodyString.isNullOrEmpty()) {
                                val parsed = parseAmiiboJson(bodyString)
                                if (parsed.isNotEmpty()) {
                                    writeCacheAtomically(cacheFile, bodyString)
                                    cachedAmiibos = parsed
                                    return@withContext Result.success(parsed)
                                }
                            }
                        } else {
                            lastError = java.io.IOException("HTTP ${response.code} from $url")
                        }
                    }
                } catch (e: Exception) {
                    lastError = e
                    org.yuzu.yuzu_emu.utils.Log.warning("[AmiiboHelper] Mirror failed ($url): ${e.message ?: "error"}")
                }
            }
            Result.failure(lastError ?: java.io.IOException("All Amiibo mirrors failed"))
        }

    suspend fun getAmiiboDatabase(forceRefresh: Boolean = false): List<AmiiboEntry> =
        withContext(Dispatchers.IO) {
            val local = getCachedOrBundledAmiiboDatabase()
            if (local.isNotEmpty() && !forceRefresh && !isDatabaseCacheStale()) {
                return@withContext local
            }
            val refreshed = revalidateAmiiboDatabase(forceRefresh)
            refreshed.getOrNull()?.takeIf { it.isNotEmpty() } ?: local
        }

    private fun parseAmiiboJson(jsonText: String): List<AmiiboEntry> {
        val list = mutableListOf<AmiiboEntry>()
        try {
            val root = JSONObject(jsonText)
            val amiiboSeriesMap = root.optJSONObject("amiibo_series")
            val gameSeriesMap = root.optJSONObject("game_series")
            val typesMap = root.optJSONObject("types")
            val charactersMap = root.optJSONObject("characters")

            if (root.has("amiibo")) {
                val array = root.optJSONArray("amiibo") ?: JSONArray()
                for (i in 0 until array.length()) {
                    val obj = array.optJSONObject(i) ?: continue
                    parseAmiiboObject(obj, "", amiiboSeriesMap, gameSeriesMap, typesMap, charactersMap)?.let { list.add(it) }
                }
            } else if (root.has("amiibos")) {
                val amiibosObj = root.optJSONObject("amiibos")
                if (amiibosObj != null) {
                    val keys = amiibosObj.keys()
                    while (keys.hasNext()) {
                        val key = keys.next()
                        val obj = amiibosObj.optJSONObject(key) ?: continue
                        val entry = parseAmiiboObject(obj, key, amiiboSeriesMap, gameSeriesMap, typesMap, charactersMap)
                        if (entry != null) list.add(entry)
                    }
                } else {
                    val arr = root.optJSONArray("amiibos") ?: JSONArray()
                    for (i in 0 until arr.length()) {
                        val obj = arr.optJSONObject(i) ?: continue
                        parseAmiiboObject(obj, "", amiiboSeriesMap, gameSeriesMap, typesMap, charactersMap)?.let { list.add(it) }
                    }
                }
            }
        } catch (e: Exception) {
            e.printStackTrace()
        }
        return list
    }

    private fun parseAmiiboObject(
        obj: JSONObject,
        keyFallback: String = "",
        amiiboSeriesMap: JSONObject? = null,
        gameSeriesMap: JSONObject? = null,
        typesMap: JSONObject? = null,
        charactersMap: JSONObject? = null
    ): AmiiboEntry? {
        val name = obj.optString("name", "").ifEmpty { obj.optString("character", "") }
        if (name.isEmpty()) return null

        var head = obj.optString("head", "")
        var tail = obj.optString("tail", "")

        var cleanKey = keyFallback.trim()
        if (cleanKey.startsWith("0x", ignoreCase = true)) {
            cleanKey = cleanKey.substring(2)
        }
        if (head.isEmpty() && cleanKey.length >= 16) {
            head = cleanKey.substring(0, 8)
            tail = cleanKey.substring(8, 16)
        }

        var amiiboSeries = obj.optString("amiiboSeries", "")
        if (amiiboSeries.isEmpty() && tail.length >= 4 && amiiboSeriesMap != null) {
            val seriesId = "0x" + tail.substring(2, 4).lowercase()
            amiiboSeries = amiiboSeriesMap.optString(seriesId, "")
        }
        if (amiiboSeries.isEmpty()) amiiboSeries = "Others"

        var type = obj.optString("type", "")
        if (type.isEmpty() && tail.length >= 8 && typesMap != null) {
            val typeId = "0x" + tail.substring(6, 8).lowercase()
            type = typesMap.optString(typeId, "")
        }
        if (type.isEmpty()) type = "Figure"

        var gameSeries = obj.optString("gameSeries", "")
        if (gameSeries.isEmpty() && head.length >= 3 && gameSeriesMap != null) {
            val gId = "0x" + head.substring(0, 3).lowercase()
            gameSeries = gameSeriesMap.optString(gId, "")
        }
        if (gameSeries.isEmpty()) gameSeries = "Nintendo"

        var character = obj.optString("character", "")
        if (character.isEmpty() && head.length >= 4 && charactersMap != null) {
            val cId = "0x" + head.substring(0, 4).lowercase()
            character = charactersMap.optString(cId, "")
        }
        if (character.isEmpty()) character = name

        var image = obj.optString("image", "")
        if (image.isEmpty() && head.isNotEmpty() && tail.isNotEmpty()) {
            image = "https://cdn.jsdelivr.net/gh/N3evin/AmiiboAPI@master/images/icon_${head.lowercase()}-${tail.lowercase()}.png"
        }

        val switchGamesList = mutableListOf<String>()
        val gamesSwitch = obj.optJSONArray("gamesSwitch")
        if (gamesSwitch != null && gamesSwitch.length() > 0) {
            for (i in 0 until gamesSwitch.length()) {
                val g = gamesSwitch.optJSONObject(i) ?: continue
                val gName = g.optString("gameName", "")
                if (gName.isNotEmpty()) {
                    val usages = g.optJSONArray("amiiboUsage")
                    val usageText = StringBuilder()
                    if (usages != null) {
                        for (j in 0 until usages.length()) {
                            val u = usages.optJSONObject(j) ?: continue
                            val uStr = u.optString("Usage", "")
                            if (uStr.isNotEmpty()) {
                                if (usageText.isNotEmpty()) usageText.append("; ")
                                usageText.append(uStr)
                            }
                        }
                    }
                    if (usageText.isNotEmpty()) {
                        switchGamesList.add("• $gName: $usageText")
                    } else {
                        switchGamesList.add("• $gName")
                    }
                }
            }
        }

        if (switchGamesList.isEmpty()) {
            val isRu = java.util.Locale.getDefault().language in setOf("ru", "uk", "be")
            if (gameSeries.contains("Zelda", ignoreCase = true) || amiiboSeries.contains("Zelda", ignoreCase = true)) {
                switchGamesList.add(if (isRu) "• The Legend of Zelda: Tears of the Kingdom: Эксклюзивная ткань параплана, оружие, ресурсы" else "• The Legend of Zelda: Tears of the Kingdom: Exclusive Paraglider fabric, weapons, materials")
                switchGamesList.add(if (isRu) "• The Legend of Zelda: Breath of the Wild: Доспехи, оружие, призыв Эпоны / Волка Линка, сундуки" else "• The Legend of Zelda: Breath of the Wild: Armor, weapons, summon Epona / Wolf Link, chests")
                switchGamesList.add(if (isRu) "• The Legend of Zelda: Echoes of Wisdom: Уникальные костюмы, аксессуары и ресурсы" else "• The Legend of Zelda: Echoes of Wisdom: Unique outfits, accessories, and materials")
                switchGamesList.add(if (isRu) "• Super Smash Bros. Ultimate: Обучаемый боец FP (Figure Player)" else "• Super Smash Bros. Ultimate: Trainable FP (Figure Player) fighter")
                switchGamesList.add(if (isRu) "• Mario Kart 8 Deluxe: Гоночный костюм Mii" else "• Mario Kart 8 Deluxe: Mii Racing Suit")
            } else if (gameSeries.contains("Mario", ignoreCase = true) || amiiboSeries.contains("Mario", ignoreCase = true)) {
                switchGamesList.add(if (isRu) "• Super Mario Odyssey: Уникальные костюмы для Марио и подсказки Лун энергии" else "• Super Mario Odyssey: Special Mario outfits and Power Moon hints")
                switchGamesList.add(if (isRu) "• Super Mario 3D World + Bowser's Fury: Костюм Белого Тануки Неуязвимости, бонусы" else "• Super Mario 3D World + Bowser's Fury: White Tanooki Invincibility power-ups and bonuses")
                switchGamesList.add(if (isRu) "• Super Smash Bros. Ultimate: Боец FP с прокачкой 1-50 ур." else "• Super Smash Bros. Ultimate: FP fighter with Lv. 1-50 progression")
                switchGamesList.add(if (isRu) "• Mario Kart 8 Deluxe: Специальный гоночный костюм Mii" else "• Mario Kart 8 Deluxe: Special Mii Racing Suit")
            } else if (gameSeries.contains("Splatoon", ignoreCase = true) || amiiboSeries.contains("Splatoon", ignoreCase = true)) {
                switchGamesList.add(if (isRu) "• Splatoon 3 / 2: Эксклюзивные наборы экипировки и совместные фотосессии" else "• Splatoon 3 / 2: Exclusive gear sets and photo shoots")
            } else if (gameSeries.contains("Metroid", ignoreCase = true) || amiiboSeries.contains("Metroid", ignoreCase = true)) {
                switchGamesList.add(if (isRu) "• Metroid Dread: Дополнительный контейнер энергии (Energy Tank) и ракеты" else "• Metroid Dread: Extra Energy Tank and Missile+ Tank")
            } else if (gameSeries.contains("Animal Crossing", ignoreCase = true) || amiiboSeries.contains("Animal Crossing", ignoreCase = true)) {
                switchGamesList.add(if (isRu) "• Animal Crossing: New Horizons: Плакаты, визит жителя на кемпинг, фотостудия" else "• Animal Crossing: New Horizons: Posters, campsite visitor, Photopia studio")
            } else if (gameSeries.contains("Monster Hunter", ignoreCase = true) || amiiboSeries.contains("Monster Hunter", ignoreCase = true)) {
                switchGamesList.add(if (isRu) "• Monster Hunter Rise: Многослойная броня и ежедневная лотерея Кагари" else "• Monster Hunter Rise: Layered Armor and daily Kagero lottery")
            } else if (gameSeries.contains("Xenoblade", ignoreCase = true) || amiiboSeries.contains("Xenoblade", ignoreCase = true)) {
                switchGamesList.add(if (isRu) "• Xenoblade Chronicles 3: Облик Меча Монадо и ресурсы" else "• Xenoblade Chronicles 3: Monado weapon skin and collectibles")
            } else {
                switchGamesList.add(if (isRu) "• Super Smash Bros. Ultimate: Обучаемый боец FP или бонусы" else "• Super Smash Bros. Ultimate: Trainable FP fighter or Spirit bonuses")
                switchGamesList.add(if (isRu) "• Mario Kart 8 Deluxe: Гоночный костюм Mii" else "• Mario Kart 8 Deluxe: Mii Racing Suit")
                switchGamesList.add(if (isRu) "• Универсальная поддержка: Совместимо со всеми Switch играми с поддержкой Amiibo" else "• Universal Support: Compatible with all Amiibo-enabled Nintendo Switch games")
            }
        }

        return AmiiboEntry(
            name = name,
            character = character,
            gameSeries = gameSeries,
            amiiboSeries = amiiboSeries,
            type = type,
            head = head,
            tail = tail,
            imageUrl = image,
            switchGames = switchGamesList
        )
    }

    fun generateAmiiboBin(entry: AmiiboEntry): ByteArray {
        val bin = ByteArray(540)

        // NTAG215 Header (UID + CRC checks conforming to ISO/IEC 14443-3)
        bin[0] = 0x04.toByte()
        bin[1] = Random.nextInt(0x01, 0xFE).toByte()
        bin[2] = Random.nextInt(0x01, 0xFE).toByte()
        bin[3] = (0x88 xor bin[0].toInt() xor bin[1].toInt() xor bin[2].toInt()).toByte()
        bin[4] = Random.nextInt(0x01, 0xFE).toByte()
        bin[5] = Random.nextInt(0x01, 0xFE).toByte()
        bin[6] = Random.nextInt(0x01, 0xFE).toByte()
        bin[7] = 0x00.toByte() // Nintendo ID
        bin[8] = (bin[4].toInt() xor bin[5].toInt() xor bin[6].toInt() xor bin[7].toInt()).toByte()

        // Internal bytes
        bin[9] = 0x48.toByte()

        // Static Lock: 0xE00F (little-endian)
        bin[10] = 0x0F.toByte()
        bin[11] = 0xE0.toByte()

        // Capability Container (CC): 0xEEFF10F1 (little-endian)
        bin[12] = 0xF1.toByte()
        bin[13] = 0x10.toByte()
        bin[14] = 0xFF.toByte()
        bin[15] = 0xEE.toByte()

        // User memory: EncryptedAmiiboFile at offset 0x10
        bin[0x10] = 0xA5.toByte() // Constant value required by Nintendo Amiibo (0xA5)
        bin[0x11] = 0x00.toByte() // Write counter high
        bin[0x12] = 0x01.toByte() // Write counter low
        bin[0x13] = 0x00.toByte() // Amiibo version
        bin[0x14] = 0x10.toByte() // Settings: amiibo_initialized = 1 (bit 4)

        // Nickname UTF-16BE at offset 0x20 (up to 10 characters)
        val cleanName = entry.name.take(10)
        for (i in cleanName.indices) {
            val code = cleanName[i].code
            bin[0x20 + i * 2] = ((code ushr 8) and 0xFF).toByte()
            bin[0x20 + i * 2 + 1] = (code and 0xFF).toByte()
        }

        // Model info at offset 0x54 (12 bytes)
        try {
            val headHex = entry.head.padStart(8, '0')
            val tailHex = entry.tail.padStart(8, '0')

            bin[0x54] = headHex.substring(0, 2).toInt(16).toByte()
            bin[0x55] = headHex.substring(2, 4).toInt(16).toByte()
            bin[0x56] = headHex.substring(4, 6).toInt(16).toByte()
            bin[0x57] = headHex.substring(6, 8).toInt(16).toByte()

            bin[0x58] = tailHex.substring(0, 2).toInt(16).toByte()
            bin[0x59] = tailHex.substring(2, 4).toInt(16).toByte()
            bin[0x5A] = tailHex.substring(4, 6).toInt(16).toByte()
            bin[0x5B] = 0x02.toByte() // tag_type: PackedTagType::Type2 (0x02) required by IsAmiiboValid
        } catch (_: Exception) {
            bin[0x5B] = 0x02.toByte()
        }

        // Dynamic Lock at offset 0x208: 0x0F0001 (little-endian)
        bin[0x208] = 0x01.toByte()
        bin[0x209] = 0x00.toByte()
        bin[0x20A] = 0x0F.toByte()
        bin[0x20B] = 0x00.toByte()

        // CFG0 at offset 0x20C: 0x04000000 (little-endian)
        bin[0x20C] = 0x00.toByte()
        bin[0x20D] = 0x00.toByte()
        bin[0x20E] = 0x00.toByte()
        bin[0x20F] = 0x04.toByte()

        // CFG1 at offset 0x210: 0x5F (little-endian)
        bin[0x210] = 0x5F.toByte()
        bin[0x211] = 0x00.toByte()
        bin[0x212] = 0x00.toByte()
        bin[0x213] = 0x00.toByte()

        return bin
    }

    fun saveAmiiboToStorage(entry: AmiiboEntry): File {
        val userDir = File(DirectoryInitialization.userDirectory, "amiibo")
        userDir.mkdirs()

        val safeName = entry.name.replace(Regex("[^a-zA-Z0-9._ -]"), "_").trim()
        val fileName = if (safeName.isNotEmpty()) "$safeName.bin" else "Amiibo_${entry.fullId}.bin"
        val targetFile = File(userDir, fileName)

        val bytes = generateAmiiboBin(entry)
        FileOutputStream(targetFile).use { it.write(bytes) }
        return targetFile
    }

    data class AmiiboRewardInfo(
        val category: String,
        val icon: String,
        val title: String,
        val description: String
    ) {
        val fullFormatted: String get() = "[$icon $category] $title"
    }

    private val CATEGORY_TRANSLATIONS: Map<String, Map<String, String>> = mapOf(
        "Paraglider fabric and weapons" to mapOf(
            "en" to "Paraglider fabric and weapons", "ru" to "Ткань параплана и оружие", "de" to "Gleiterstoff und Waffen",
            "fr" to "Tissu de paravoile et armes", "es" to "Tela de paravela y armas", "it" to "Tessuto per paravela e armi",
            "pt" to "Tecido do paravela e armas", "zh" to "滑翔伞织物与武器", "ja" to "パラセールの生地＆武器",
            "ko" to "패러글라이더 원단 및 무기", "hi" to "पैराग्लाइडर कपड़ा और हथियार"
        ),
        "Weapons, armor and fabric" to mapOf(
            "en" to "Weapons, armor and fabric", "ru" to "Оружие, броня и ткань", "de" to "Waffen, Rüstung und Stoff",
            "fr" to "Armes, armure et tissu", "es" to "Armas, armadura y tela", "it" to "Armi, armatura e tessuto",
            "pt" to "Armas, armadura e tecido", "zh" to "武器、防具与织物", "ja" to "武器・防具＆生地",
            "ko" to "무기, 방어구 및 원단", "hi" to "हथियार, कवच और कपड़ा"
        ),
        "Mount, armor and fabric" to mapOf(
            "en" to "Mount, armor and fabric", "ru" to "Скакун, броня и ткань", "de" to "Reittier, Rüstung und Stoff",
            "fr" to "Monture, armure et tissu", "es" to "Montura, armadura y tela", "it" to "Cavalcatura, armatura e tessuto",
            "pt" to "Montaria, armadura e tecido", "zh" to "坐骑、防具与织物", "ja" to "馬・防具＆生地",
            "ko" to "탈것, 방어구 및 원단", "hi" to "सवारी, कवच और कपड़ा"
        ),
        "Armor and fabric" to mapOf(
            "en" to "Armor and fabric", "ru" to "Броня и ткань", "de" to "Rüstung und Stoff",
            "fr" to "Armure et tissu", "es" to "Armadura y tela", "it" to "Armatura e tessuto",
            "pt" to "Armadura e tecido", "zh" to "防具与织物", "ja" to "防具＆生地",
            "ko" to "방어구 및 원단", "hi" to "कवच और कपड़ा"
        ),
        "Weapons and fabric" to mapOf(
            "en" to "Weapons and fabric", "ru" to "Оружие и ткань", "de" to "Waffen und Stoff",
            "fr" to "Armes et tissu", "es" to "Armas y tela", "it" to "Armi e tessuto",
            "pt" to "Armas e tecido", "zh" to "武器与织物", "ja" to "武器＆生地",
            "ko" to "무기 및 원단", "hi" to "हथियार और कपड़ा"
        ),
        "Fabric and gear" to mapOf(
            "en" to "Fabric and gear", "ru" to "Ткань и снаряжение", "de" to "Stoff und Ausrüstung",
            "fr" to "Tissu et équipement", "es" to "Tela y equipo", "it" to "Tessuto ed equipaggiamento",
            "pt" to "Tecido e equipamento", "zh" to "织物与装备", "ja" to "生地＆装備",
            "ko" to "원단 및 장비", "hi" to "कपड़ा और गियर"
        ),
        "Hunting Supplies" to mapOf(
            "en" to "Hunting Supplies", "ru" to "Охотничьи ресурсы", "de" to "Jagdvorräte",
            "fr" to "Ressources de chasse", "es" to "Suministros de caza", "it" to "Provviste da caccia",
            "pt" to "Suprimentos de caça", "zh" to "狩猎补给", "ja" to "狩猟物資",
            "ko" to "사냥 보급품", "hi" to "शिकार आपूर्ति"
        ),
        "Fabric and weapons" to mapOf(
            "en" to "Fabric and weapons", "ru" to "Ткань и оружие", "de" to "Stoff und Waffen",
            "fr" to "Tissu et armes", "es" to "Tela y armas", "it" to "Tessuto e armi",
            "pt" to "Tecido e armas", "zh" to "织物与武器", "ja" to "生地＆武器",
            "ko" to "원단 및 무기", "hi" to "कपड़ा और हथियार"
        ),
        "Fabric and ancient parts" to mapOf(
            "en" to "Fabric and ancient parts", "ru" to "Ткань и механизмы", "de" to "Stoff und antike Teile",
            "fr" to "Tissu et pièces antiques", "es" to "Tela y piezas ancestrales", "it" to "Tessuto e parti antiche",
            "pt" to "Tecido e peças ancestrais", "zh" to "织物与古代核心", "ja" to "生地＆古代素材",
            "ko" to "원단 및 고대 부품", "hi" to "कपड़ा और प्राचीन पुर्जे"
        ),
        "Divine helm and fabric" to mapOf(
            "en" to "Divine helm and fabric", "ru" to "Божественный шлем и ткань", "de" to "Titanenhelm und Stoff",
            "fr" to "Casque divin et tissu", "es" to "Casco divino y tela", "it" to "Elmo divino e tessuto",
            "pt" to "Elmo divino e tecido", "zh" to "神兽兵装与织物", "ja" to "神獣の兜＆生地",
            "ko" to "신수 투구 및 원단", "hi" to "दिव्य हेलमेट और कपड़ा"
        ),
        "Universal Supplies" to mapOf(
            "en" to "Universal Supplies", "ru" to "Универсальные ресурсы", "de" to "Universelle Vorräte",
            "fr" to "Ressources universelles", "es" to "Suministros universales", "it" to "Provviste universali",
            "pt" to "Suprimentos universais", "zh" to "通用补给", "ja" to "汎用物資",
            "ko" to "범용 보급품", "hi" to "सार्वभौमिक आपूर्ति"
        ),
        "Companion" to mapOf(
            "en" to "Companion", "ru" to "Компаньон", "de" to "Gefährte",
            "fr" to "Compagnon", "es" to "Compañero", "it" to "Compagno",
            "pt" to "Companheiro", "zh" to "伙伴", "ja" to "相棒・仲間",
            "ko" to "동료", "hi" to "साथी"
        ),
        "Mount and armor" to mapOf(
            "en" to "Mount and armor", "ru" to "Скакун и броня", "de" to "Reittier und Rüstung",
            "fr" to "Monture et armure", "es" to "Montura y armadura", "it" to "Cavalcatura e armatura",
            "pt" to "Montaria e armadura", "zh" to "坐骑与防具", "ja" to "馬＆防具",
            "ko" to "탈것 및 방어구", "hi" to "सवारी और कवच"
        ),
        "Weapons and armor" to mapOf(
            "en" to "Weapons and armor", "ru" to "Оружие и броня", "de" to "Waffen und Rüstung",
            "fr" to "Armes et armures", "es" to "Armas y armadura", "it" to "Armi e armature",
            "pt" to "Armas e armadura", "zh" to "武器与防具", "ja" to "武器＆防具",
            "ko" to "무기 및 방어구", "hi" to "हथियार और कवच"
        ),
        "Weapons" to mapOf(
            "en" to "Weapons", "ru" to "Оружие", "de" to "Waffen",
            "fr" to "Armes", "es" to "Armas", "it" to "Armi",
            "pt" to "Armas", "zh" to "武器", "ja" to "武器",
            "ko" to "무기", "hi" to "हथियार"
        ),
        "Shield and gems" to mapOf(
            "en" to "Shield and gems", "ru" to "Щит и самоцветы", "de" to "Schild und Edelsteine",
            "fr" to "Bouclier et gemmes", "es" to "Escudo y gemas", "it" to "Scudo e gemme",
            "pt" to "Escudo e gemas", "zh" to "盾牌与宝石", "ja" to "盾＆宝石",
            "ko" to "방패 및 보석", "hi" to "ढाल और रत्न"
        ),
        "Armor" to mapOf(
            "en" to "Armor", "ru" to "Броня", "de" to "Rüstung",
            "fr" to "Armure", "es" to "Armadura", "it" to "Armatura",
            "pt" to "Armadura", "zh" to "防具", "ja" to "防具",
            "ko" to "방어구", "hi" to "कवच"
        ),
        "Weapon and chest" to mapOf(
            "en" to "Weapon and chest", "ru" to "Оружие и сундук", "de" to "Waffe und Truhe",
            "fr" to "Arme et coffre", "es" to "Arma y cofre", "it" to "Arma e baule",
            "pt" to "Arma e baú", "zh" to "武器与宝箱", "ja" to "武器＆宝箱",
            "ko" to "무기 및 상자", "hi" to "हथियार और संदूक"
        ),
        "Supplies" to mapOf(
            "en" to "Supplies", "ru" to "Ресурсы", "de" to "Vorräte",
            "fr" to "Ressources", "es" to "Suministros", "it" to "Provviste",
            "pt" to "Suprimentos", "zh" to "补给物资", "ja" to "物資",
            "ko" to "보급품", "hi" to "आपूर्ति"
        ),
        "Outfit" to mapOf(
            "en" to "Outfit", "ru" to "Костюм", "de" to "Outfit",
            "fr" to "Tenue", "es" to "Atuendo", "it" to "Costume",
            "pt" to "Traje", "zh" to "服装", "ja" to "コスチューム",
            "ko" to "의상", "hi" to "पोशाक"
        ),
        "Outfit and power-up" to mapOf(
            "en" to "Outfit and power-up", "ru" to "Костюм и усиление", "de" to "Outfit and power-up",
            "fr" to "Tenue et bonus", "es" to "Atuendo y potenciador", "it" to "Costume e potenziamento",
            "pt" to "Traje e poder", "zh" to "服装与强化道具", "ja" to "コスチューム＆強化",
            "ko" to "의상 및 파워업", "hi" to "पोशाक और पावर-अप"
        ),
        "Outfit and radar" to mapOf(
            "en" to "Outfit and radar", "ru" to "Костюм и подсказки", "de" to "Outfit and radar",
            "fr" to "Tenue et radar", "es" to "Atuendo y radar", "it" to "Costume e radar",
            "pt" to "Traje e radar", "zh" to "服装与雷达", "ja" to "コスチューム＆レーダー",
            "ko" to "의상 및 레이더", "hi" to "पोशाक और रडार"
        ),
        "Outfit and life-up" to mapOf(
            "en" to "Outfit and life-up", "ru" to "Костюм и здоровье", "de" to "Outfit und Leben",
            "fr" to "Tenue et vie", "es" to "Atuendo y vida", "it" to "Costume e vita",
            "pt" to "Traje e vida", "zh" to "服装与生命恢复", "ja" to "コスチューム＆ライフUP",
            "ko" to "의상 및 라이프업", "hi" to "पोशाक और जीवन"
        ),
        "Uncle amiibo Hint" to mapOf(
            "en" to "Uncle amiibo Hint", "ru" to "Подсказка дяди Амибо", "de" to "Onkel amiibo Tipp",
            "fr" to "Indice d'Oncle amiibo", "es" to "Pista del tío amiibo", "it" to "Indizio di Zio amiibo",
            "pt" to "Dica do Tio amiibo", "zh" to "amiibo 叔叔提示", "ja" to "おじさんamiiboのヒント",
            "ko" to "아미보 아저씨 힌트", "hi" to "अंकल amiibo संकेत"
        ),
        "Power-Up" to mapOf(
            "en" to "Power-Up", "ru" to "Усилитель", "de" to "Power-Up",
            "fr" to "Bonus", "es" to "Potenciador", "it" to "Potenziamento",
            "pt" to "Poder", "zh" to "强化道具", "ja" to "パワーアップ",
            "ko" to "파워업", "hi" to "पावर-अप"
        ),
        "Event" to mapOf(
            "en" to "Event", "ru" to "Событие", "de" to "Event",
            "fr" to "Événement", "es" to "Evento", "it" to "Evento",
            "pt" to "Evento", "zh" to "事件触发", "ja" to "イベント",
            "ko" to "이벤트", "hi" to "घटना"
        ),
        "Shockwave" to mapOf(
            "en" to "Shockwave", "ru" to "Ударная волна", "de" to "Schockwelle",
            "fr" to "Onde de choc", "es" to "Onda expansiva", "it" to "Onda d'urto",
            "pt" to "Onda de choque", "zh" to "冲击波", "ja" to "ショックウェーブ",
            "ko" to "충격파", "hi" to "शॉकवेव"
        ),
        "Bonus" to mapOf(
            "en" to "Bonus", "ru" to "Бонус", "de" to "Bonus",
            "fr" to "Bonus", "es" to "Bonificación", "it" to "Bonus",
            "pt" to "Bônus", "zh" to "特别奖励", "ja" to "ボーナス",
            "ko" to "보너스", "hi" to "बोनस"
        ),
        "Energy Tank" to mapOf(
            "en" to "Energy Tank", "ru" to "Контейнер энергии", "de" to "Energie-Tank",
            "fr" to "Réserve d'énergie", "es" to "Tanque de energía", "it" to "Serbatoio d'energia",
            "pt" to "Tanque de energia", "zh" to "能量罐", "ja" to "エネルギータンク",
            "ko" to "에너지 탱크", "hi" to "ऊर्जा टैंक"
        ),
        "Missile+ Tank" to mapOf(
            "en" to "Missile+ Tank", "ru" to "Ракетный комплекс", "de" to "Raketen-Tank+",
            "fr" to "Réserve de missiles+", "es" to "Tanque de misiles+", "it" to "Serbatoio missili+",
            "pt" to "Tanque de mísseis+", "zh" to "导弹罐+", "ja" to "ミサイルタンク+",
            "ko" to "미사일 탱크+", "hi" to "मिसाइल+ टैंक"
        ),
        "Replenish" to mapOf(
            "en" to "Replenish", "ru" to "Пополнение", "de" to "Auffüllung",
            "fr" to "Ravitaillement", "es" to "Reabastecimiento", "it" to "Rifornimento",
            "pt" to "Reabastecimento", "zh" to "状态回复", "ja" to "補給・回復",
            "ko" to "보충", "hi" to "पुनः भरना"
        ),
        "Exclusive Gear" to mapOf(
            "en" to "Exclusive Gear", "ru" to "Экипировка", "de" to "Exklusive Ausrüstung",
            "fr" to "Équipement exclusif", "es" to "Equipo exclusivo", "it" to "Equipaggiamento esclusivo",
            "pt" to "Equipamento exclusivo", "zh" to "专属装备", "ja" to "限定ギア",
            "ko" to "전용 기어", "hi" to "विशेष गियर"
        ),
        "Layered Armor" to mapOf(
            "en" to "Layered Armor", "ru" to "Многослойная броня", "de" to "Dekorrüstung",
            "fr" to "Armure spéciale", "es" to "Armadura superpuesta", "it" to "Armatura stile",
            "pt" to "Armadura em camadas", "zh" to "外观装备", "ja" to "重ね着装備",
            "ko" to "덧입는 장비", "hi" to "परतदार कवच"
        ),
        "Lottery" to mapOf(
            "en" to "Lottery", "ru" to "Лотерея", "de" to "Lotterie",
            "fr" to "Loterie", "es" to "Lotería", "it" to "Lotteria",
            "pt" to "Loteria", "zh" to "抽奖", "ja" to "福引",
            "ko" to "추첨", "hi" to "लॉटरी"
        ),
        "Weapon Skin" to mapOf(
            "en" to "Weapon Skin", "ru" to "Облик оружия", "de" to "Waffen-Skin",
            "fr" to "Apparence d'arme", "es" to "Diseño de arma", "it" to "Skin per arma",
            "pt" to "Visual de arma", "zh" to "武器外观", "ja" to "武器スキン",
            "ko" to "무기 외형", "hi" to "हथियार स्किन"
        ),
        "Collectibles" to mapOf(
            "en" to "Collectibles", "ru" to "Предметы", "de" to "Sammelobjekte",
            "fr" to "Objets de collection", "es" to "Coleccionables", "it" to "Collezionabili",
            "pt" to "Colecionáveis", "zh" to "收集品", "ja" to "コレクティブル",
            "ko" to "수집품", "hi" to "संग्रहणीय वस्तुएं"
        ),
        "FP Fighter" to mapOf(
            "en" to "FP Fighter", "ru" to "Боец FP", "de" to "FP-Kämpfer",
            "fr" to "Combattant FP", "es" to "Luchador FP", "it" to "Lottatore FP",
            "pt" to "Lutador FP", "zh" to "FP 斗士", "ja" to "FPファイター",
            "ko" to "FP 파이터", "hi" to "FP फाइटर"
        ),
        "Racing Suit" to mapOf(
            "en" to "Racing Suit", "ru" to "Гоночный костюм", "de" to "Rennanzug",
            "fr" to "Combinaison de course", "es" to "Traje de carreras", "it" to "Tuta da corsa",
            "pt" to "Traje de corrida", "zh" to "赛车服", "ja" to "レーシングスーツ",
            "ko" to "레이싱 슈트", "hi" to "रेसिंग सूट"
        ),
        "Campsite and photo" to mapOf(
            "en" to "Campsite and photo", "ru" to "Кемпинг и фото", "de" to "Zeltplatz und Foto",
            "fr" to "Camping et photo", "es" to "Zona de acampada y fotos", "it" to "Campeggio e foto",
            "pt" to "Acampamento e foto", "zh" to "露营地与写真", "ja" to "キャンプ場＆写真",
            "ko" to "캠핑장 및 사진", "hi" to "कैम्पसाइट और फोटो"
        ),
        "Music and outfit" to mapOf(
            "en" to "Music and outfit", "ru" to "Музыка и костюм", "de" to "Musik und Outfit",
            "fr" to "Musique et tenue", "es" to "Música y atuendo", "it" to "Musica e costume",
            "pt" to "Música e traje", "zh" to "音乐与服装", "ja" to "楽曲＆衣装",
            "ko" to "음악 및 의상", "hi" to "संगीत और पोशाक"
        ),
        "Boost" to mapOf(
            "en" to "Boost", "ru" to "Усилитель", "de" to "Verstärkung",
            "fr" to "Amélioration", "es" to "Mejora", "it" to "Potenziamento",
            "pt" to "Impulso", "zh" to "状态增益", "ja" to "ブースト",
            "ko" to "부스트", "hi" to "बूस्ट"
        ),
        "Reward" to mapOf(
            "en" to "Reward", "ru" to "Награда", "de" to "Belohnung",
            "fr" to "Récompense", "es" to "Recompensa", "it" to "Ricompensa",
            "pt" to "Recompensa", "zh" to "奖励", "ja" to "報酬",
            "ko" to "보상", "hi" to "पुरस्कार"
        )
    )

    private fun getLocalizedCategory(catEn: String, lang: String): String {
        val trans = CATEGORY_TRANSLATIONS[catEn] ?: return catEn
        return trans[lang] ?: trans["en"] ?: catEn
    }

    private fun biReward(
        isRu: Boolean,
        catRu: String,
        catEn: String,
        icon: String,
        titleRu: String,
        titleEn: String,
        descRu: String,
        descEn: String
    ): AmiiboRewardInfo {
        val lang = java.util.Locale.getDefault().language.lowercase()
        val resolvedCategory = if (isRu) catRu else getLocalizedCategory(catEn, lang)
        return AmiiboRewardInfo(
            category = resolvedCategory,
            icon = icon,
            title = if (isRu) titleRu else titleEn,
            description = if (isRu) descRu else descEn
        )
    }

    fun getRewardForGame(entry: AmiiboEntry, gameTitle: String): AmiiboRewardInfo {
        val isRu = java.util.Locale.getDefault().language in setOf("ru", "uk", "be")
        val n = entry.name.lowercase()
        val c = entry.character.lowercase()
        val gs = entry.gameSeries.lowercase()
        val aser = entry.amiiboSeries.lowercase()
        val gn = gameTitle.lowercase()

        // 1. Zelda: Tears of the Kingdom
        if (gn.contains("tears") || gn.contains("totk")) {
            if (n.contains("tears") || (c.contains("link") && n.contains("totk"))) {
                return biReward(isRu, "Ткань параплана и оружие", "Paraglider fabric and weapons", "🪂", "Новая ткань чемпионов и Меч рыцаря", "New Champion's Fabric and Knight's Broadsword", "Эксклюзивная ткань для параплана «Новая туника чемпионов», крепкий Меч рыцаря, целебные травы и мясо", "Exclusive New Champion's Tunic paraglider fabric, sturdy Knight's Broadsword, herbs, and meat")
            }
            if (n.contains("ocarina") || n.contains("time")) {
                return biReward(isRu, "Оружие, броня и ткань", "Weapons, armor and fabric", "🗡️", "Меч Большого Горона и Сет Времени", "Biggoron's Sword and Armor of Time", "Двуручный Меч Большого Горона, Шапка/Туника/Штаны Времени, Ткань маски Лони-Лони", "Two-handed Biggoron's Sword, Cap/Tunic/Trousers of Time, Lon Lon Ranch Fabric")
            }
            if (n.contains("majora")) {
                return biReward(isRu, "Оружие, броня и ткань", "Weapons, armor and fabric", "🗡️", "Двуручник и Сет Свирепого Божества", "Fierce Deity Sword and Set", "Маска, Нагрудник и Поножи Свирепого Божества, Двуручник Свирепого Божества, Ткань маски Маджоры", "Fierce Deity Mask/Armor/Boots, Fierce Deity Sword, Majora's Mask Fabric")
            }
            if (n.contains("twilight") || (c.contains("link") && aser.contains("smash"))) {
                return biReward(isRu, "Скакун, броня и ткань", "Mount, armor and fabric", "🐺", "Легендарная кобыла Эпона и Сет Сумерек", "Legendary Horse Epona and Twilight Set", "Призыв легендарной лошади Эпоны (максимальные характеристики), Шапка/Туника/Штаны Сумерек, Сумеречная ткань", "Summon legendary horse Epona (max stats), Cap/Tunic/Trousers of Twilight, Mirror of Twilight Fabric")
            }
            if (n.contains("skyward")) {
                return biReward(isRu, "Оружие, броня и ткань", "Weapons, armor and fabric", "🗡️", "Белый меч Небес и Сет Неба", "White Sword of the Sky and Sky Set", "Белый меч Богини, Шапка/Туника/Штаны Неба, ткань Меча Небес", "White Sword of the Sky, Cap/Tunic/Trousers of the Sky, Sword-Spirit Fabric")
            }
            if (n.contains("awakening")) {
                return biReward(isRu, "Броня и ткань", "Armor and fabric", "🛡️", "Сет Пробуждения и Ткань Яйца", "Awakening Set and Egg Fabric", "Мультяшная маска и туника Пробуждения, эксклюзивная ткань Яйца Ветрорыба, солдатские стрелы", "Mask/Tunic/Trousers of Awakening, exclusive Egg Fabric, and arrows")
            }
            if (n.contains("archer")) {
                return biReward(isRu, "Оружие и ткань", "Weapons and fabric", "🏹", "Ткань капюшона лучника и Королевский лук", "Tunic of Memories Fabric and Royal Bow", "Эксклюзивная ткань лучника, Королевский лук, сырая дичь и редкая рыба", "Exclusive archer fabric, Royal/Soldier's Bow, raw meat, and rare fish")
            }
            if (n.contains("rider")) {
                return biReward(isRu, "Ткань и снаряжение", "Fabric and gear", "🪂", "Ткань капюшона всадника и Солдатский палаш", "Hylian Hood Fabric and Soldier's Broadsword", "Ткань всадника, оружие всадника, целебные грибы", "Hylian Hood fabric, weapons, and healing mushrooms")
            }
            if (c.contains("wolf link") || n.contains("wolf")) {
                return biReward(isRu, "Охотничьи ресурсы", "Hunting Supplies", "📦", "Охотничий провиант Линка", "Link's Hunting Provisions", "Огромный запас свежего мяса, птицы и дичи для кулинарии", "Large supply of fresh prime and gourmet meat for cooking")
            }
            if (c.contains("zelda")) {
                return biReward(isRu, "Ткань и оружие", "Fabric and weapons", "🪂", "Ткань принцессы Зельды и Королевский лук", "Princess Zelda Fabric and Royal Bow", "Эксклюзивная ткань принцессы Зельды, древний или королевский лук, драгоценные камни и травы", "Exclusive Princess Zelda fabric, bow, gems, and herbs")
            }
            if (c.contains("ganondorf") || n.contains("ganon")) {
                return biReward(isRu, "Оружие и ткань", "Weapons and fabric", "🗡️", "Меч и Ткань Демонического Короля", "Demon King Fabric and Dusk Claymore", "Эксклюзивная ткань Демонического Короля, Меч Демонического Короля / Меч сумерек, запеченное мясо и самоцветы", "Exclusive Demon King fabric, Dusk Claymore / Gerudo weapons, meat, and gems")
            }
            if (c.contains("sheik")) {
                return biReward(isRu, "Броня и ткань", "Armor and fabric", "🛡️", "Маска Шейха и Ткань клана Шеика", "Sheik's Mask and Sheikah Fabric", "Маска Шейха (бонус к скрытности), Ткань клана Шеика, ножи и щиты", "Sheik's Mask (Stealth Up), Sheikah Fabric, Eightfold Blades, and shields")
            }
            if (c.contains("guardian")) {
                return biReward(isRu, "Ткань и механизмы", "Fabric and ancient parts", "🪂", "Древняя ткань Шеика и Древние стрелы", "Ancient Sheikah Fabric and Ancient Blades", "Древняя ткань стража, металлические ящики, древние механизмы и древние клинки", "Ancient Sheikah Fabric, metal crates, and Ancient Blades")
            }
            if (c.contains("bokoblin")) {
                return biReward(isRu, "Ткань и оружие", "Fabric and weapons", "🪂", "Ткань Бокоблина и Боко-щиты", "Bokoblin Fabric and Boko Shields", "Ткань Бокоблина, шипастый боко-щит, дубина и сырое мясо", "Bokoblin Fabric, Boko shields, clubs, and raw meat")
            }
            if (c.contains("daruk") || c.contains("mipha") || c.contains("revali") || c.contains("urbosa")) {
                return biReward(isRu, "Божественный шлем и ткань", "Divine helm and fabric", "🛡️", "Шлем Божественного чудища и Ткань чемпиона", "Vah Divine Beast Helm and Champion Fabric", "Уникальный Божественный шлем со стихийной защитой и персональная ткань чемпиона", "Unique Divine Beast Helm with elemental resistance and Champion's Fabric")
            }
            if (gs.contains("zelda") || aser.contains("zelda")) {
                return biReward(isRu, "Оружие и ткань", "Weapons and fabric", "🗡️", "Тематическая ткань параплана и оружие", "Themed Paraglider Fabric and Weapons", "Эксклюзивная ткань параплана, сундук с высокоуровневым оружием и самоцветами", "Exclusive paraglider fabric, chest with high-tier weapons, and gems")
            }
            return biReward(isRu, "Универсальные ресурсы", "Universal Supplies", "📦", "Припасы путешественника", "Traveler's Provisions", "Сундук со случайным оружием, стрелы, целебные травы, яблоки, мясо и рыба", "Chest with random weapons, arrows, herbs, apples, meat, and fish")
        }

        // 2. Zelda: Breath of the Wild
        if (gn.contains("breath") || gn.contains("botw")) {
            if (c.contains("wolf link") || n.contains("wolf")) {
                return biReward(isRu, "Компаньон", "Companion", "🐺", "Призыв Волка Линка (Wolf Link)", "Summon Wolf Link Companion", "Волк Линк появляется в мире и сражается на вашей стороне с 20 сердцами здоровья!", "Wolf Link spawns in the world and fights alongside you with 20 hearts!")
            }
            if (n.contains("twilight") || (c.contains("link") && aser.contains("smash"))) {
                return biReward(isRu, "Скакун и броня", "Mount and armor", "🐺", "Кобыла Эпона и Сет Сумерек", "Legendary Horse Epona and Twilight Set", "Призыв легендарной лошади Эпоны с максимальными характеристиками и Набор Сумерек", "Summon legendary horse Epona with max stats and Armor of Twilight")
            }
            if (n.contains("majora")) {
                return biReward(isRu, "Оружие и броня", "Weapons and armor", "🗡️", "Двуручник и Сет Свирепого Божества", "Fierce Deity Sword and Armor Set", "Маска, Доспех и Поножи Свирепого Божества, Двуручник Свирепого Божества", "Fierce Deity Mask, Armor, Boots, and Fierce Deity Sword")
            }
            if (n.contains("ocarina") || n.contains("time")) {
                return biReward(isRu, "Оружие и броня", "Weapons and armor", "🗡️", "Меч Большого Горона и Сет Времени", "Biggoron's Sword and Armor of Time", "Шапка/Туника/Штаны Времени, Меч Большого Горона", "Cap, Tunic, and Trousers of Time, plus Biggoron's Sword")
            }
            if (n.contains("archer")) {
                return biReward(isRu, "Оружие", "Weapons", "🏹", "Лук Путешественника и особые стрелы", "Falcon/Royal Bow and Elemental Arrows", "Древние, ледяные, огненные и электрические стрелы, редкое мясо", "Ancient, Ice, Fire, and Shock Arrows, plus rare meat")
            }
            if (c.contains("zelda")) {
                return biReward(isRu, "Щит и самоцветы", "Shield and gems", "🛡️", "Щит Бригадира и Звездный осколок", "Hylian/Royal Shield and Star Fragment", "Щит Бригадира, редкие рубины, сапфиры, алмазы и целебные травы", "Royal Shield, Star Fragments, Rubies, Sapphires, Diamonds, and herbs")
            }
            if (c.contains("daruk") || c.contains("mipha") || c.contains("revali") || c.contains("urbosa")) {
                return biReward(isRu, "Броня", "Armor", "🛡️", "Шлем Божественного чудища", "Vah Divine Beast Helm", "Шлемы Ва-Рудания, Ва-Рута, Ва-Медо или Ва-Наборис со стихийной защитой", "Vah Rudania, Vah Ruta, Vah Medoh, or Vah Naboris Divine Helms")
            }
            if (gs.contains("zelda") || aser.contains("zelda")) {
                return biReward(isRu, "Оружие и сундук", "Weapon and chest", "🗡️", "Уникальный сундук Хайрула", "Unique Hyrule Treasure Chest", "Сундук с редким оружием, стрелами и драгоценными металлами", "Treasure chest with rare weapons, arrows, and precious gems")
            }
            return biReward(isRu, "Ресурсы", "Supplies", "📦", "Припасы и сырье", "Provisions and Materials", "Сундук с базовым оружием, мясо, грибы, травы и овощи", "Chest with weapons, meat, mushrooms, herbs, and vegetables")
        }

        // 3. Zelda: Echoes of Wisdom
        if (gn.contains("echoes of wisdom") || gn.contains("wisdom")) {
            if (c.contains("zelda") || n.contains("zelda")) {
                return biReward(isRu, "Костюм", "Outfit", "👗", "Особое платье принцессы Зельды", "Blue Attire and Smoothie Ingredients", "Эксклюзивный наряд принцессы для путешествия по Хайрулу, Камни Силы и редкие смузи ингредиенты", "Exclusive Blue Attire for Zelda, Might Crystals, and rare smoothie ingredients")
            }
            if (c.contains("link") || n.contains("link")) {
                return biReward(isRu, "Костюм", "Outfit", "👕", "Одеяния Героя", "Red Tunic and Smoothie Ingredients", "Эксклюзивный зелёный наряд Героя Мечника, целебные травы и ценные кристаллы эхо", "Exclusive Tunic variant, herbs, and rare smoothie ingredients")
            }
            if (c.contains("cat") || n.contains("cat") || n.contains("mario")) {
                return biReward(isRu, "Костюм", "Outfit", "🐱", "Костюм Чёрной кошки", "Black Cat Clothes", "Уникальный наряд Чёрной кошки, позволяющий общаться с котиками Хайрула!", "Unique Black Cat Clothes that let you talk to cats across Hyrule!")
            }
            return biReward(isRu, "Ресурсы", "Supplies", "📦", "Набор кристаллов и смузи", "Smoothie Ingredients Pack", "Набор редких ингредиентов для приготовления смузи, яблоки, масло и Камни Силы", "Pack of rare smoothie ingredients, Golden Eggs, Chilly/Warm Peppers, and Monster Stones")
        }

        // 4. Super Mario Odyssey
        if (gn.contains("odyssey") || gn.contains("mario odyssey")) {
            if (n.contains("wedding") && c.contains("mario")) {
                return biReward(isRu, "Костюм и усиление", "Outfit and power-up", "👕", "Свадебный смокинг Марио и Неуязвимость", "Mario's Wedding Tuxedo and Invincibility", "Свадебный цилиндр и смокинг; Неуязвимость Марио ко всем видам урона на 30 секунд!", "Mario's Wedding Top Hat and Tuxedo; grants temporary Invincibility!")
            }
            if (n.contains("wedding") && c.contains("bowser")) {
                return biReward(isRu, "Костюм и подсказки", "Outfit and radar", "👕", "Свадебный смокинг Боузера и Локатор монет", "Bowser's Wedding Tuxedo and Coin Radar", "Свадебный цилиндр Боузера; Подсветка всех региональных фиолетовых монет на карте!", "Bowser's Wedding Outfit; reveals nearby Purple Regional Coins!")
            }
            if (n.contains("wedding") && c.contains("peach")) {
                return biReward(isRu, "Костюм и здоровье", "Outfit and life-up", "👗", "Свадебное платье Пич и Сердце жизни", "Wedding Dress and Life-Up Heart", "Свадебная фата и платье Пич; Полное восстановление здоровья и Сердце Жизни (+3 HP)", "Peach's Wedding Veil and Dress; grants a Life-Up Heart (6 HP)")
            }
            if (c.contains("mario")) {
                return biReward(isRu, "Костюм", "Outfit", "👕", "Классический костюм Марио", "Classic Mario Suit and Invincibility", "Классическая кепка и комбинезон Марио, временная неуязвимость", "Classic Mario Cap and Suit, plus temporary invincibility")
            }
            if (c.contains("luigi")) {
                return biReward(isRu, "Костюм", "Outfit", "👕", "Костюм Луиджи", "Luigi Cap and Suit", "Кепка и комбинезон Луиджи для Марио", "Luigi Cap and Suit for Mario")
            }
            if (c.contains("wario") || c.contains("waluigi")) {
                return biReward(isRu, "Костюм", "Outfit", "👕", "Костюм Варио / Валуиджи", "Wario / Waluigi Cap and Suit", "Костюмы Варио и Валуиджи со шляпами", "Wario and Waluigi Caps and Suits")
            }
            return biReward(isRu, "Подсказка дяди Амибо", "Uncle amiibo Hint", "⭐", "Поиск Луны энергии", "Power Moon Location Hint", "Дядя Амибо отмечает на карте точное местоположение скрытой Луны энергии!", "Uncle amiibo marks the exact location of a hidden Power Moon on your map!")
        }

        // 5. Super Mario 3D World / Bowser's Fury
        if (gn.contains("3d world") || gn.contains("bowser's fury") || gn.contains("bowsers fury")) {
            if (n.contains("cat mario") || (c.contains("mario") && n.contains("cat"))) {
                return biReward(isRu, "Усилитель", "Power-Up", "🌟", "Белый Кот Марио (Неуязвимость)", "White Cat Mario (Invincibility Bell)", "Превращает Марио в Белого Кота Марио с постоянной неуязвимостью к врагам!", "Grants an Invincibility Bell that transforms Mario into White Cat Mario!")
            }
            if (n.contains("cat peach") || (c.contains("peach") && n.contains("cat"))) {
                return biReward(isRu, "Бонус", "Power-Up", "🐱", "Случайный супер-усилитель", "Random Super Power-Up", "Дарует случайный редкий бонус: Супер-Колокольчик, Бумеранг или Лист Тануки", "Spawns a random rare power-up: Super Bell, Boomerang Flower, or Super Leaf")
            }
            if (c.contains("bowser")) {
                return biReward(isRu, "Событие", "Event", "🔥", "Мгновенное пробуждение Яростного Боузера", "Summon Fury Bowser", "Немедленно активирует Ярость Боузера и шторм на озере Кошачьих Лап", "Immediately summons Fury Bowser in Lake Lapcat")
            }
            if (c.contains("bowser jr")) {
                return biReward(isRu, "Ударная волна", "Shockwave", "💥", "Мощная взрывная волна Боузера-младшего", "Bowser Jr. Shockwave Blast", "Уничтожает всех ближайших врагов и открывает секретные блоки", "Unleashes a powerful shockwave that defeats nearby enemies and breaks blocks")
            }
            return biReward(isRu, "Бонус", "Bonus", "🍄", "Гриб 1-Up или Супер-Гриб", "1-Up Mushroom or Super Star", "Дарует дополнительную жизнь или увеличение персонажа", "Grants a 1-Up Mushroom or Super Star")
        }

        // 6. Metroid Dread
        if (gn.contains("metroid") || gn.contains("dread")) {
            if (c.contains("samus") && (n.contains("dread") || aser.contains("metroid"))) {
                return biReward(isRu, "Контейнер энергии", "Energy Tank", "🔋", "Дополнительный бак энергии (+100 HP)", "Extra Energy Tank (+100 HP)", "Навсегда увеличивает максимальный запас здоровья Самус на один бак (+100 HP) и восстанавливает энергию раз в день", "Permanently increases Samus's max health by one Energy Tank (+100 HP) and restores energy daily")
            }
            if (c.contains("emmi") || n.contains("e.m.m.i") || n.contains("emmi")) {
                return biReward(isRu, "Ракетный комплекс", "Missile+ Tank", "🚀", "Дополнительный контейнер ракет (+10)", "Extra Missile+ Tank (+10)", "Навсегда увеличивает максимальный боезапас ракет Самус на +10 и восполняет ракеты раз в день", "Permanently increases Samus's max missile capacity by +10 and replenishes missiles daily")
            }
            return biReward(isRu, "Пополнение", "Replenish", "⚡", "Восстановление ресурсов Самус", "Daily Energy and Missile Replenishment", "Экстренное пополнение запаса здоровья или ракет во время миссии", "Replenishes health and missiles once per day")
        }

        // 7. Splatoon 3 / Splatoon 2
        if (gn.contains("splatoon")) {
            if (aser.contains("splatoon") || gs.contains("splatoon")) {
                return biReward(isRu, "Экипировка", "Exclusive Gear", "👕", "Эксклюзивный комплект одежды и обуви", "3-Piece Exclusive Gear Set", "Уникальный 3-предметный набор брендовой экипировки с эксклюзивными способностями и фотосессия", "Unlocks a 3-piece exclusive gear set (Headgear, Clothing, Shoes) and photo mode poses")
            }
            return biReward(isRu, "Бонус", "Bonus", "🎨", "Специальные сувениры и снимки", "Special Souvenirs and Photos", "Совместные снимки в фотобудке Инкополиса", "Take photos together in Splatsville / Inkopolis")
        }

        // 8. Monster Hunter Rise
        if (gn.contains("monster hunter") || gn.contains("rise") || gn.contains("sunbreak")) {
            if (gs.contains("monster hunter") || n.contains("magnamalo") || n.contains("palamute") || n.contains("palico") || n.contains("malzeno")) {
                return biReward(isRu, "Многослойная броня", "Layered Armor", "🛡️", "Особая броня Синра / Малзено", "Sinister Seal / Formal Dragon Layered Armor", "Эксклюзивный комплект многослойной брони охотника, Палико или Паламута, а также участие в лотерее Кагари", "Unlocks exclusive Layered Armor for Hunter, Palamute, or Palico, plus daily lottery entry")
            }
            return biReward(isRu, "Лотерея", "Lottery", "🎲", "Ежедневный лотерейный билет Кагари", "Daily Kagero Lottery Ticket", "Бесплатная лотерея у торговца Кагари с ценными зельями, ловушками и сферами доспехов", "Free daily lottery spin with Kagero the Merchant for potions, traps, and armor spheres")
        }

        // 9. Xenoblade Chronicles 3
        if (gn.contains("xenoblade")) {
            if (c.contains("shulk")) {
                return biReward(isRu, "Облик оружия", "Weapon Skin", "⚔️", "Легендарный меч Монадо", "Legendary Monado Sword Skin", "Разблокирует легендарный внешний облик клинка Меч Монадо для мечника Ноа!", "Unlocks the legendary Monado blade attachment skin for Swordfighter!")
            }
            if (n.contains("noah") || n.contains("mio")) {
                return biReward(isRu, "Костюм", "Outfit", "👕", "Особый наряд для спутников", "Special Leisure Time Outfits", "Уникальная куртка Ноа или наряд Мио для всех членов отряда", "Unlocks Noah's and Mio's special outfits for party members")
            }
            return biReward(isRu, "Предметы", "Collectibles", "📦", "Коллекционные предметы и монеты Нопонов", "Collectibles and Nopon Coins", "Набор редких коллекционных предметов и золотые/серебряные монеты Нопонов", "Pack of rare collectibles and Silver/Gold Nopon Coins")
        }

        // 10. Super Smash Bros. Ultimate
        if (gn.contains("smash") || gn.contains("ssbu")) {
            return biReward(isRu, "Боец FP", "FP Fighter", "🥊", "Figure Player: Обучаемый боец FP", "Figure Player: Trainable FP Fighter", "Создает уникального бойца FP (1-50 ур.), обучающегося вашему боевому стилю и тактике!", "Creates a trainable Figure Player (Lv. 1-50) that learns from your playstyle, or grants a Spirit!")
        }

        // 11. Mario Kart 8 Deluxe
        if (gn.contains("mario kart") || gn.contains("mk8")) {
            return biReward(isRu, "Гоночный костюм", "Racing Suit", "🏎️", "Гоночный костюм Mii", "Mii Racing Suit", "Разблокирует уникальный тематический комбинезон и гоночный шлем персонажа для гонщика Mii!", "Unlocks a themed character racing suit and helmet for your Mii driver!")
        }

        // 12. Animal Crossing: New Horizons
        if (gn.contains("animal crossing") || gn.contains("horizons")) {
            return biReward(isRu, "Кемпинг и фото", "Campsite and photo", "🏕️", "Визит на кемпинг и постер жителя", "Campsite Visitor and Character Poster", "Приглашает жителя на кемпинг острова, разблокирует памятный постер и фотосессию на острове Харви", "Invite the character to your Campsite, Roost cafe, or Harv's Island Photopia and unlock their poster")
        }

        // 13. Fire Emblem
        if (gn.contains("fire emblem") || gn.contains("engage") || gn.contains("three houses")) {
            return biReward(isRu, "Музыка и костюм", "Music and outfit", "🎶", "Саундтрек персонажа и билеты беседки", "Legacy Music Track and Fashion Tickets", "Разблокирует классический музыкальный трек персонажа, купоны нарядов и ценные печати призыва", "Unlocks a classic Fire Emblem music track, fashion tickets, and Relay Tickets at the Amiibo Gazebo")
        }

        // 14. Kirby
        if (gn.contains("kirby")) {
            return biReward(isRu, "Усилитель", "Boost", "⭐", "Особая способность и здоровье", "Healing Items and Star Coins", "Дарует мощную способность копирования, звездочки и восстанавливает шкалу здоровья Кирби", "Grants healing items, Star Coins, and Rare Stones")
        }

        // 15. Pokemon
        if (gn.contains("pokemon") || gn.contains("pokémon")) {
            return biReward(isRu, "Награда", "Reward", "🎒", "Припасы тренера и ягоды", "Trainer Supplies and Berries", "Набор полезных ягод, покеболов и предметов для тренировки покемонов", "Bundle of useful Berries, Poké Balls, and training items")
        }

        // Universal Fallback
        return biReward(isRu, "Награда", "Reward", "🎁", "Ежедневный подарочный набор", "Daily In-Game Gift Pack", "Ежедневный набор полезных внутриигровых ресурсов, монет и расходных материалов", "Daily bundle of useful in-game materials, coins, and consumables")
    }

    fun getAmiibosForGame(allAmiibos: List<AmiiboEntry>, titleId: String, gameTitle: String): List<AmiiboEntry> {
        val gameLower = gameTitle.lowercase()
        val cleanTid = titleId.uppercase()
        return allAmiibos.filter { a ->
            when {
                gameLower.contains("zelda") || gameLower.contains("hyrule") || cleanTid in setOf("01007EF00011E000", "0100F2C0115B6000", "01006BB00C6F0000", "01002DA013484000", "01008CF01BAAC000", "04003F40232DE000", "0400486024DEC000") ->
                    a.gameSeries.contains("zelda", ignoreCase = true) || a.amiiboSeries.contains("zelda", ignoreCase = true)
                gameLower.contains("mario") || cleanTid in setOf("0100000000010000", "0100152000022000", "010015100B514000", "040015100B514000", "010028600EBDA000", "0400C3F00006E000", "0400D4201C6EA000", "040036601D380000") ->
                    a.gameSeries.contains("mario", ignoreCase = true) || a.amiiboSeries.contains("mario", ignoreCase = true)
                gameLower.contains("donkey kong") || gameLower.contains("bananza") || cleanTid in setOf("040074A01BF12000", "010077200889E000") ->
                    a.gameSeries.contains("donkey kong", ignoreCase = true) || a.gameSeries.contains("mario", ignoreCase = true) || a.name.contains("Donkey Kong", ignoreCase = true)
                gameLower.contains("kirby") || cleanTid in setOf("01004D300C5AE000", "04004D300C5AE000", "0100483017770000") ->
                    a.gameSeries.contains("kirby", ignoreCase = true) || a.amiiboSeries.contains("kirby", ignoreCase = true)
                gameLower.contains("smash") || gameLower.contains("ssbu") || cleanTid in setOf("0100030003C60000", "01006A800016E000") ->
                    true
                gameLower.contains("splatoon") || cleanTid in setOf("01003C700009C000", "0100C2500FC20000") ->
                    a.gameSeries.contains("splatoon", ignoreCase = true) || a.amiiboSeries.contains("splatoon", ignoreCase = true)
                gameLower.contains("metroid") || cleanTid in setOf("010093801237C000", "01005AF00BA7A000", "0100121014688000") ->
                    a.gameSeries.contains("metroid", ignoreCase = true) || a.amiiboSeries.contains("metroid", ignoreCase = true)
                gameLower.contains("street fighter") ->
                    a.gameSeries.contains("street fighter", ignoreCase = true) || a.amiiboSeries.contains("street fighter", ignoreCase = true)
                gameLower.contains("resident evil") ->
                    a.gameSeries.contains("resident evil", ignoreCase = true) || a.amiiboSeries.contains("resident evil", ignoreCase = true)
                gameLower.contains("pokemon") || gameLower.contains("pokémon") || cleanTid in setOf("0100ABF008968000", "01008DB008C2C000", "01001F5010DFA000", "0100A3D008C5C000", "01008F6008C5E000", "0100F43008C44000") ->
                    a.gameSeries.contains("pokemon", ignoreCase = true) || a.amiiboSeries.contains("pokemon", ignoreCase = true)
                gameLower.contains("fire emblem") || cleanTid in setOf("010055D009F78000", "0100A6301214E000", "04007EF01F8AE000") ->
                    a.gameSeries.contains("fire emblem", ignoreCase = true) || a.amiiboSeries.contains("fire emblem", ignoreCase = true)
                gameLower.contains("xenoblade") || cleanTid in setOf("0100FF500E34A000", "0100E95004038000", "010074F013262000", "0100453019AA8000") ->
                    a.gameSeries.contains("xenoblade", ignoreCase = true) || a.amiiboSeries.contains("xenoblade", ignoreCase = true)
                gameLower.contains("monster hunter") || cleanTid in setOf("0100B04011742000", "0100830007780000", "0100559011740000") ->
                    a.gameSeries.contains("monster hunter", ignoreCase = true) || a.amiiboSeries.contains("monster hunter", ignoreCase = true)
                gameLower.contains("animal crossing") || cleanTid in setOf("01006F8002326000") ->
                    a.gameSeries.contains("animal crossing", ignoreCase = true) || a.amiiboSeries.contains("animal crossing", ignoreCase = true)
                else -> a.amiiboSeries.contains("Smash", ignoreCase = true) || a.amiiboSeries.contains("Zelda", ignoreCase = true) || a.amiiboSeries.contains("Mario", ignoreCase = true)
            }
        }
    }

    fun isAmiiboSaved(entry: AmiiboEntry): Boolean {
        val userDir = File(DirectoryInitialization.userDirectory, "amiibo")
        val safeName = entry.name.replace(Regex("[^a-zA-Z0-9._ -]"), "_").trim()
        val fileName = if (safeName.isNotEmpty()) "$safeName.bin" else "Amiibo_${entry.fullId}.bin"
        return File(userDir, fileName).exists()
    }

    fun loadAmiiboDirectly(entry: AmiiboEntry): Boolean {
        val bytes = generateAmiiboBin(entry)
        val result = NativeLibrary.loadAmiibo(bytes)
        return result == 0
    }

    val imageMemoryCache = androidx.collection.LruCache<String, android.graphics.Bitmap>(300)
    private val fastImageClient by lazy {
        StormNetwork.sharedClient.newBuilder()
            .connectTimeout(3, TimeUnit.SECONDS)
            .readTimeout(4, TimeUnit.SECONDS)
            .callTimeout(5, TimeUnit.SECONDS)
            .build()
    }

    suspend fun getAmiiboImage(url: String): android.graphics.Bitmap? = withContext(Dispatchers.IO) {
        if (url.isEmpty()) return@withContext null

        imageMemoryCache.get(url)?.let { return@withContext it }

        val cacheDir = File(YuzuApplication.appContext.cacheDir, "amiibo_images")
        if (!cacheDir.exists()) cacheDir.mkdirs()
        val filename = url.substringAfterLast("/", "img.png").ifEmpty { "img.png" }
        val localFile = File(cacheDir, filename)

        if (localFile.exists() && localFile.length() > 0) {
            try {
                val bmp = android.graphics.BitmapFactory.decodeFile(localFile.absolutePath)
                if (bmp != null) {
                    imageMemoryCache.put(url, bmp)
                    return@withContext bmp
                }
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[AmiiboHelper] ${err.message ?: "error"}") }
        }

        val normalized = url
            .replace("raw.githubusercontent.com/8bitDream/AmiiboAPI/master", "cdn.jsdelivr.net/gh/N3evin/AmiiboAPI@master")
            .replace("www.amiiboapi.org", "cdn.jsdelivr.net/gh/N3evin/AmiiboAPI@master")

        val mirrorUrls = listOf(
            normalized,
            normalized.replace("cdn.jsdelivr.net/gh/N3evin/AmiiboAPI@master", "fastly.jsdelivr.net/gh/N3evin/AmiiboAPI@master"),
            normalized.replace("cdn.jsdelivr.net/gh/N3evin/AmiiboAPI@master", "raw.githubusercontent.com/N3evin/AmiiboAPI/master"),
            normalized.replace("raw.githubusercontent.com/N3evin/AmiiboAPI/master", "fastly.jsdelivr.net/gh/N3evin/AmiiboAPI@master")
        ).distinct()

        for (mirror in mirrorUrls) {
            try {
                val req = Request.Builder()
                    .url(mirror)
                    .header("User-Agent", USER_AGENT)
                    .build()
                fastImageClient.newCall(req).execute().use { resp ->
                    if (resp.isSuccessful) {
                        val bytes = resp.body?.bytes()
                        if (bytes != null && bytes.isNotEmpty()) {
                            try { localFile.writeBytes(bytes) } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[AmiiboHelper] ${err.message ?: "error"}") }
                            val bmp = android.graphics.BitmapFactory.decodeByteArray(bytes, 0, bytes.size)
                            if (bmp != null) {
                                imageMemoryCache.put(url, bmp)
                                return@withContext bmp
                            }
                        }
                    }
                }
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[AmiiboHelper] ${err.message ?: "error"}") }
        }
        null
    }
}
