// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.model
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication

import android.content.Context
import androidx.preference.PreferenceManager
import org.yuzu.yuzu_emu.utils.DirectoryInitialization
import org.yuzu.yuzu_emu.utils.GameMetadata
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.NativeConfig
import org.yuzu.yuzu_emu.features.settings.utils.SettingsFile
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import java.io.File
import kotlinx.serialization.SerialName
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json

@Serializable
private data class GameFixProfileAssetDto(
    @SerialName("title_id") val titleId: String,
    @SerialName("game_name") val gameName: String = "",
    @SerialName("issues_ru") val issuesRu: String = "",
    @SerialName("issues_en") val issuesEn: String = "",
    @SerialName("issues_de") val issuesDe: String = "",
    @SerialName("issues_fr") val issuesFr: String = "",
    @SerialName("issues_ja") val issuesJa: String = "",
    @SerialName("issues_zh") val issuesZh: String = "",
    @SerialName("fixes_ru") val fixesRu: String = "",
    @SerialName("fixes_en") val fixesEn: String = "",
    @SerialName("fixes_de") val fixesDe: String = "",
    @SerialName("fixes_fr") val fixesFr: String = "",
    @SerialName("fixes_ja") val fixesJa: String = "",
    @SerialName("fixes_zh") val fixesZh: String = "",
    @SerialName("ini_settings") val iniSettings: Map<String, String> = emptyMap(),
    @SerialName("alt_title_ids") val altTitleIds: List<String> = emptyList(),
    @SerialName("vendor_overrides") val vendorOverrides: Map<String, Map<String, String>> = emptyMap()
)

@Serializable
private data class GameFixProfilesAssetRootDto(
    @SerialName("schema_version") val schemaVersion: Int = 1,
    val profiles: List<GameFixProfileAssetDto> = emptyList()
)

data class AppliedProfileOverride(
    val key: String,
    val value: String,
    val source: String // "base" or vendor key ("nvidia", "amd", "intel", "adreno", "mali", "xclipse", "other")
)

data class GameFixProfile(
    val titleId: Long,
    val gameName: String,
    val issuesRu: String,
    val issuesEn: String,
    val fixesRu: String,
    val fixesEn: String,
    val settingsMap: Map<String, String>,
    val altTitleIds: List<Long> = emptyList(),
    val vendorOverrides: Map<String, Map<String, String>> = emptyMap(),
    val issuesDe: String = "",
    val issuesFr: String = "",
    val issuesJa: String = "",
    val issuesZh: String = "",
    val fixesDe: String = "",
    val fixesFr: String = "",
    val fixesJa: String = "",
    val fixesZh: String = ""
) {
    // J-10: Read language from in-app settings instead of Locale.getDefault().
    val isRussian: Boolean
        get() {
            val lang = YuzuApplication.getActiveAppLanguageCode()
            return lang == "ru" || lang == "uk" || lang == "be"
        }

    fun localizedIssues(langCode: String = YuzuApplication.getActiveAppLanguageCode()): String {
        val lang = langCode.substringBefore('-').substringBefore('_').lowercase(java.util.Locale.ROOT)
        val preferred = when (lang) {
            "ru", "uk", "be" -> issuesRu
            "de" -> issuesDe
            "fr" -> issuesFr
            "ja" -> issuesJa
            "zh" -> issuesZh
            else -> issuesEn
        }
        return preferred.ifEmpty { issuesEn.ifEmpty { issuesRu } }
    }

    fun localizedFixes(langCode: String = YuzuApplication.getActiveAppLanguageCode()): String {
        val lang = langCode.substringBefore('-').substringBefore('_').lowercase(java.util.Locale.ROOT)
        val preferred = when (lang) {
            "ru", "uk", "be" -> fixesRu
            "de" -> fixesDe
            "fr" -> fixesFr
            "ja" -> fixesJa
            "zh" -> fixesZh
            else -> fixesEn
        }
        return preferred.ifEmpty { fixesEn.ifEmpty { fixesRu } }
    }

    val knownIssues: String
        get() = localizedIssues()

    val notes: String
        get() = localizedFixes()

    val issues: String
        get() = knownIssues

    val fixes: String
        get() = notes
}

object GameFixSessionState {
    val temporaryFixGames: MutableSet<String> = java.util.Collections.synchronizedSet(mutableSetOf<String>())
    @Volatile
    var activeSessionProgramIdHex: String? = null
    @Volatile
    var activeSessionFix: GameFixProfile? = null
    var selectedLaunchMode: GameFixDatabase.LaunchMode? = null

    fun cleanupAllTemporaryFixes() {
        try {
            temporaryFixGames.clear()
            activeSessionProgramIdHex = null
            activeSessionFix = null
            selectedLaunchMode = null
        } catch (e: Exception) {
            Log.error("[GameFixSessionState] Error cleaning up temporary fixes: ${e.message}")
        }
    }
}

object GameFixDatabase {

    @Volatile
    private var detectedGpuVendor: String = ""

    fun setDetectedGpuVendor(vendor: String) {
        val v = vendor.lowercase()
        detectedGpuVendor = when {
            v.contains("nvidia") || v.contains("tegra") -> "nvidia"
            v.contains("amd") || v.contains("radeon") -> "amd"
            v.contains("intel") || v.contains("arc") -> "intel"
            v.contains("adreno") || v.contains("qualcomm") || v.contains("freedreno") || v.contains("turnip") -> "adreno"
            v == "arm" || v.startsWith("arm ") || v.contains("arm ltd") || v.contains("mali") || v.contains("immortalis") || v.contains("panfrost") || v.contains("panvk") -> "mali"
            v.contains("xclipse") || v.contains("samsung") -> "xclipse"
            else -> "other"
        }
        Log.info("[GameFixDatabase] Detected GPU vendor set to: $detectedGpuVendor (raw: $vendor)")
    }

    fun getDetectedGpuVendor(): String {
        val cur = detectedGpuVendor
        if (cur.isNotEmpty()) return cur
        val autoVendor = try {
            when {
                org.yuzu.yuzu_emu.utils.GpuDriverHelper.isXclipseGpu() -> "xclipse"
                org.yuzu.yuzu_emu.utils.GpuDriverHelper.isMaliGpu() -> "mali"
                org.yuzu.yuzu_emu.utils.GpuDriverHelper.isAdrenoGpu() -> "adreno"
                else -> "other"
            }
        } catch (_: Throwable) {
            "adreno"
        }
        detectedGpuVendor = autoVendor
        return autoVendor
    }

    fun getAppliedOverrides(titleId: Long): List<AppliedProfileOverride> {
        val baseId = if (titleId >= 0x0100000000010000L) (titleId and 0x1FFFL.inv()) else titleId
        val fix = profileByIdMap[titleId] ?: profileByIdMap[baseId] ?: return emptyList()
        val activeVendor = getDetectedGpuVendor()
        val result = mutableMapOf<String, AppliedProfileOverride>()
        for ((k, v) in fix.settingsMap) {
            result[k] = AppliedProfileOverride(k, v, "base")
        }
        val vendorMap = fix.vendorOverrides[activeVendor]
        if (vendorMap != null) {
            for ((k, v) in vendorMap) {
                result[k] = AppliedProfileOverride(k, v, activeVendor)
            }
        }
        return result.values.toList()
    }


    private const val PROFILES_ASSET_PATH = "game_fix_profiles.json"

    private val profilesAssetJson = Json {
        ignoreUnknownKeys = true
    }

    private fun parseAssetHexId(raw: String): Long {
        val clean = raw.trim().removePrefix("0x").removePrefix("0X")
        if (clean.isEmpty()) return 0L
        return try {
            java.lang.Long.parseUnsignedLong(clean, 16)
        } catch (_: Exception) {
            0L
        }
    }

    private fun decodeProfilesJson(rawJson: String): List<GameFixProfile> {
        val root = profilesAssetJson.decodeFromString<GameFixProfilesAssetRootDto>(rawJson)
        val loaded = ArrayList<GameFixProfile>(root.profiles.size)
        for (dto in root.profiles) {
            val tid = parseAssetHexId(dto.titleId)
            if (tid == 0L) continue
            val alts = if (dto.altTitleIds.isEmpty()) {
                emptyList()
            } else {
                dto.altTitleIds.mapNotNull { altStr ->
                    val altId = parseAssetHexId(altStr)
                    if (altId != 0L) altId else null
                }
            }
            loaded.add(
                GameFixProfile(
                    titleId = tid,
                    gameName = dto.gameName,
                    issuesRu = dto.issuesRu,
                    issuesEn = dto.issuesEn,
                    fixesRu = dto.fixesRu,
                    fixesEn = dto.fixesEn,
                    settingsMap = dto.iniSettings,
                    altTitleIds = alts,
                    vendorOverrides = dto.vendorOverrides,
                    issuesDe = dto.issuesDe,
                    issuesFr = dto.issuesFr,
                    issuesJa = dto.issuesJa,
                    issuesZh = dto.issuesZh,
                    fixesDe = dto.fixesDe,
                    fixesFr = dto.fixesFr,
                    fixesJa = dto.fixesJa,
                    fixesZh = dto.fixesZh
                )
            )
        }
        return loaded
    }

    /**
     * B-07: Lazily loads the unified GameFix profile database from the shared JSON asset
     * (or an optional user override in config/game_fix_profiles.json) on first access,
     * avoiding DEX bloat and cold-start static initialization overhead.
     */
    private fun loadProfilesFromAssets(): List<GameFixProfile> {
        try {
            val userDir = DirectoryInitialization.userDirectory
            if (!userDir.isNullOrEmpty()) {
                val overrideFile = File(userDir, "config/$PROFILES_ASSET_PATH")
                if (overrideFile.exists() && overrideFile.isFile && overrideFile.length() > 0L) {
                    val overrideLoaded = decodeProfilesJson(overrideFile.readText(Charsets.UTF_8))
                    if (overrideLoaded.isNotEmpty()) {
                        Log.info("[GameFixDatabase] Lazily loaded ${overrideLoaded.size} profiles from user override")
                        return overrideLoaded
                    }
                }
            }
        } catch (e: Exception) {
            Log.warning("[GameFixDatabase] External $PROFILES_ASSET_PATH override failed: ${e.message}")
        }

        return try {
            val rawJson = YuzuApplication.appContext.assets.open(PROFILES_ASSET_PATH)
                .bufferedReader(Charsets.UTF_8)
                .use { it.readText() }
            val loaded = decodeProfilesJson(rawJson)
            Log.info("[GameFixDatabase] Lazily loaded ${loaded.size} profiles from asset $PROFILES_ASSET_PATH")
            loaded
        } catch (e: Exception) {
            Log.error("[GameFixDatabase] Failed to load $PROFILES_ASSET_PATH: ${e.message}")
            emptyList()
        }
    }

    private val profiles: List<GameFixProfile> by lazy {
        loadProfilesFromAssets()
    }

    fun parseProgramId(programIdStr: String): Long {
        val str = programIdStr.trim()
        if (str.isEmpty()) return 0L

        // 1. If explicit Hex format (starts with 0x/0X or has A-F characters)
        if (str.startsWith("0x", ignoreCase = true)) {
            try {
                val hex = java.lang.Long.parseUnsignedLong(str.substring(2), 16)
                if (hex != 0L) return hex
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameFixDatabase] ${err.message ?: "error"}") }
        }

        if (str.any { it in 'a'..'f' || it in 'A'..'F' }) {
            try {
                val hex = java.lang.Long.parseUnsignedLong(str, 16)
                if (hex != 0L) return hex
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameFixDatabase] ${err.message ?: "error"}") }
        }

        // 2. If it's a 16-character hex string starting with 0100
        if (str.length == 16 && str.startsWith("0100", ignoreCase = true)) {
            try {
                val hex = java.lang.Long.parseUnsignedLong(str, 16)
                if (hex != 0L) return hex
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameFixDatabase] ${err.message ?: "error"}") }
        }

        // 3. Try parsing decimal representation (from std::to_string(u64))
        try {
            val dec = java.lang.Long.parseUnsignedLong(str, 10)
            if (dec != 0L && ((dec ushr 48) == 0x0100L || (dec ushr 48) == 0x0101L || dec > 0x1000000000000L)) {
                return dec
            }
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameFixDatabase] ${err.message ?: "error"}") }

        // 4. Fallback to hexadecimal representation
        try {
            val hex = java.lang.Long.parseUnsignedLong(str, 16)
            if (hex != 0L) return hex
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameFixDatabase] ${err.message ?: "error"}") }

        return 0L
    }

    fun resolveTitleId(game: Game): Long {
        var id = parseProgramId(game.programId)
        if (id != 0L) return id

        // Extract 16-hex Title ID from filename e.g. "Game [0100916014D8C000].nsp"
        try {
            val regex = Regex("\\[([0-9a-fA-F]{16})\\]")
            val match = regex.find(game.path)
            if (match != null) {
                val hex = match.groupValues[1]
                id = java.lang.Long.parseUnsignedLong(hex, 16)
                if (id != 0L) return id
            }
        } catch (e: Exception) {
            Log.error("[GameFixDatabase] Failed to extract title ID from filename: ${e.message}")
        }

        // Try reading metadata via GameMetadata JNI
        try {
            if (game.path.isNotEmpty()) {
                val progId = GameMetadata.getProgramId(game.path)
                if (progId.isNotEmpty()) {
                    id = parseProgramId(progId)
                    if (id != 0L) return id
                }
            }
        } catch (e: Exception) {
            Log.error("[GameFixDatabase] Failed to read program ID via JNI: ${e.message}")
        }

        return 0L
    }

    fun getProgramIdHex(programIdStr: String): String {
        val idLong = parseProgramId(programIdStr)
        return if (idLong != 0L) String.format("%016X", idLong) else ""
    }

    fun getProgramIdHex(game: Game): String {
        val idLong = resolveTitleId(game)
        if (idLong != 0L) return String.format("%016X", idLong)
        val profile = getSpecificFix(game)
        if (profile != null && profile.titleId != 0L) return String.format("%016X", profile.titleId)
        // Stable deterministic fallback key derived from path/filename hash for homebrew (.nro / homebrew .nsp)
        val key = if (game.path.isNotEmpty()) game.path else game.title ?: ""
        if (key.isNotEmpty()) {
            val hash = (key.hashCode().toLong() and 0xFFFFFFFFL) or 0x01FF000000000000L
            return String.format("%016X", hash)
        }
        return ""
    }

    private fun mergeProfiles(base: GameFixProfile, next: GameFixProfile): GameFixProfile {
        val mergedSettings = LinkedHashMap<String, String>(base.settingsMap.size + next.settingsMap.size)
        mergedSettings.putAll(base.settingsMap)
        mergedSettings.putAll(next.settingsMap)

        val mergedAlts = ArrayList<Long>(base.altTitleIds.size + next.altTitleIds.size)
        mergedAlts.addAll(base.altTitleIds)
        for (alt in next.altTitleIds) {
            if (!mergedAlts.contains(alt)) {
                mergedAlts.add(alt)
            }
        }

        val mergedVendors = if (base.vendorOverrides.isEmpty() && next.vendorOverrides.isEmpty()) {
            emptyMap()
        } else {
            val map = LinkedHashMap<String, Map<String, String>>()
            for ((vendor, kv) in base.vendorOverrides) {
                map[vendor] = LinkedHashMap(kv)
            }
            for ((vendor, kv) in next.vendorOverrides) {
                val existing = map[vendor]
                if (existing == null) {
                    map[vendor] = LinkedHashMap(kv)
                } else {
                    val combined = LinkedHashMap<String, String>(existing.size + kv.size)
                    combined.putAll(existing)
                    combined.putAll(kv)
                    map[vendor] = combined
                }
            }
            map
        }

        return GameFixProfile(
            titleId = base.titleId,
            gameName = if (next.gameName.isNotEmpty()) next.gameName else base.gameName,
            issuesRu = if (next.issuesRu.isNotEmpty()) next.issuesRu else base.issuesRu,
            issuesEn = if (next.issuesEn.isNotEmpty()) next.issuesEn else base.issuesEn,
            fixesRu = if (next.fixesRu.isNotEmpty()) next.fixesRu else base.fixesRu,
            fixesEn = if (next.fixesEn.isNotEmpty()) next.fixesEn else base.fixesEn,
            settingsMap = mergedSettings,
            altTitleIds = mergedAlts,
            vendorOverrides = mergedVendors,
            issuesDe = if (next.issuesDe.isNotEmpty()) next.issuesDe else base.issuesDe,
            issuesFr = if (next.issuesFr.isNotEmpty()) next.issuesFr else base.issuesFr,
            issuesJa = if (next.issuesJa.isNotEmpty()) next.issuesJa else base.issuesJa,
            issuesZh = if (next.issuesZh.isNotEmpty()) next.issuesZh else base.issuesZh,
            fixesDe = if (next.fixesDe.isNotEmpty()) next.fixesDe else base.fixesDe,
            fixesFr = if (next.fixesFr.isNotEmpty()) next.fixesFr else base.fixesFr,
            fixesJa = if (next.fixesJa.isNotEmpty()) next.fixesJa else base.fixesJa,
            fixesZh = if (next.fixesZh.isNotEmpty()) next.fixesZh else base.fixesZh
        )
    }

    private val profileByIdMap: Map<Long, GameFixProfile> by lazy {
        val map = HashMap<Long, GameFixProfile>(profiles.size * 4)
        for (p in profiles) {
            val keysForEntry = LinkedHashSet<Long>(4)
            keysForEntry.add(p.titleId)
            keysForEntry.add(p.titleId and 0x1FFFL.inv())
            for (alt in p.altTitleIds) {
                keysForEntry.add(alt)
                keysForEntry.add(alt and 0x1FFFL.inv())
            }
            for (key in keysForEntry) {
                val existing = map[key]
                map[key] = if (existing == null) p else mergeProfiles(existing, p)
            }
        }
        map
    }

    fun getFix(programIdStr: String): GameFixProfile? {
        val idLong = parseProgramId(programIdStr)
        if (idLong == 0L) return null
        val baseId = idLong and 0x1FFFL.inv()
        return profileByIdMap[idLong] ?: profileByIdMap[baseId]
    }

    fun getSpecificFix(game: Game): GameFixProfile? {
        val idLong = resolveTitleId(game)
        if (idLong != 0L) {
            // Avoid masking homebrew IDs (< 0x0100000000010000) into 0x0100000000000000
            val baseId = if (idLong >= 0x0100000000010000L) (idLong and 0x1FFFL.inv()) else idLong
            val byId = profileByIdMap[idLong] ?: profileByIdMap[baseId]
            if (byId != null) return byId
        }

        // 100% Robust fallback: match by game title keywords & path
        val cleanTitle = (game.title ?: "").lowercase(java.util.Locale.ROOT)
        val cleanPath = (game.path ?: "").lowercase(java.util.Locale.ROOT)
        if ((cleanTitle.contains("castlevania") && (cleanTitle.contains("belmont") || cleanTitle.contains("curse"))) ||
            (cleanPath.contains("castlevania") && (cleanPath.contains("belmont") || cleanPath.contains("curse"))) ||
            cleanTitle.contains("belmont's curse") || cleanPath.contains("belmont")
        ) {
            val p = profileByIdMap[0x01FF434243555253L]
            if (p != null) return p
        }
        return profiles.firstOrNull { profile ->
            val nameLower = profile.gameName.lowercase(java.util.Locale.ROOT)
            val keywords = when {
                nameLower.contains("pokopia") -> listOf("pokopia", "pokemon pokopia", "0400a3a01ee4c000")
                nameLower.contains("duskblood") -> listOf("duskblood", "the duskbloods", "0400db000c0de000", "0400db100c300000")
                nameLower.contains("wonder") && (nameLower.contains("switch 2") || nameLower.contains("edition")) -> listOf("wonder switch 2", "040015100b514000")
                nameLower.contains("kirby") && (nameLower.contains("switch 2") || nameLower.contains("edition") || nameLower.contains("native")) -> listOf("kirby switch 2", "kirby native", "04004d300c5ae000")
                nameLower.contains("mysterious book") -> listOf("mysterious book", "yoshi mysterious", "04006000040c2000")
                nameLower.contains("crypt custodian") -> listOf("crypt custodian", "0100a4601eca8000", "0100a4601eca8800")
                nameLower.contains("diablo ii") -> listOf("diablo ii", "diablo 2", "resurrected", "01002a801458a000", "0100916014d8c000", "0100726014352000")
                nameLower.contains("unravel") -> listOf("unravel", "01008c3005a32000", "0100e5d00cc0c000", "010099900b22e000")
                nameLower.contains("kingdom hearts") || nameLower.contains("kh ") -> listOf("kingdom hearts", "kh", "010090c022978000", "010067b01cd68000", "0100826003994000", "01001b301cd6a000", "010045801cd6c000")
                nameLower.contains("belmont") || (nameLower.contains("castlevania") && nameLower.contains("curse")) -> listOf("belmont", "curse", "01ff434243555253")
                nameLower.contains("disco elysium") -> listOf("disco elysium", "elysium", "0100c88011246000", "01008c300f7f0000", "0100e26014466000")
                nameLower.contains("xenoblade") && nameLower.contains("x") -> listOf("xenoblade", "xenoblade x", "0100453019aa8000")
                nameLower.contains("definitive edition") && nameLower.contains("xenoblade") -> listOf("xenoblade", "definitive", "0100ff500e34a000", "0100453019aa8000")
                nameLower.contains("xenoblade chronicles 2") -> listOf("xenoblade 2", "0100e95004038000")
                nameLower.contains("xenoblade") -> listOf("xenoblade", "0100ff500e34a000", "0100e95004038000", "010074f013262000", "0100453019aa8000")
                nameLower.contains("witcher") -> listOf("witcher", "wild hunt", "0100e67012924000", "01003d100e9c6000")
                nameLower.contains("arkham city") -> listOf("arkham city", "01003ae017db0000")
                nameLower.contains("arkham knight") -> listOf("arkham knight", "010023a017e94000")
                nameLower.contains("batman") || nameLower.contains("arkham") -> listOf("batman", "arkham", "010039b0182da000")
                nameLower.contains("breath of the wild") -> listOf("breath of the wild", "botw", "01007ef00011e000")
                nameLower.contains("tears of the kingdom") -> listOf("tears of the kingdom", "totk", "0100f2c0115b6000")
                nameLower.contains("paper mario") -> listOf("paper mario", "thousand-year", "01004d701742a000")
                nameLower.contains("hogwarts legacy") -> listOf("hogwarts", "0100bcb0176d0000", "0100b5b0112f8000", "0100d1801648e000")
                nameLower.contains("mechanicus") -> listOf("mechanicus", "warhammer", "0100c6000eea8000")
                nameLower.contains("skywalker saga") -> listOf("skywalker saga", "lego star wars", "0100923008c54000")
                nameLower.contains("bayonetta 3") -> listOf("bayonetta 3", "01004a4010fea000")
                nameLower.contains("bayonetta") -> listOf("bayonetta", "0100778006e88000", "01007a5004656000")
                nameLower.contains("shin megami tensei") -> listOf("vengeance", "shin megami", "megami tensei", "smt v", "smt5", "smtv", "01006f801bc4c000", "01007e3019808000")
                nameLower.contains("luigi's mansion 3") || nameLower.contains("lm3") -> listOf("luigi's mansion 3", "luigis mansion", "lm3", "0100d7c000b02000", "0100dca0064a6000")
                nameLower.contains("mansion 2") -> listOf("mansion 2", "dark moon", "0100c8901844a000")
                nameLower.contains("scarlet") -> listOf("scarlet", "0100a3d008c5c000")
                nameLower.contains("violet") -> listOf("violet", "01008f6008c5e000")
                nameLower.contains("doom eternal") -> listOf("doom eternal", "0100bb600dc30000")
                nameLower.contains("animal well") -> listOf("animal well", "animal_well", "01002d001ad24000", "010020d01ad24000", "010092c01d9f8000", "0100650017170000", "0100c9e01b854000")
                nameLower.contains("mortal kombat 1") || nameLower.contains("mk1") -> listOf("mortal kombat 1", "mk1", "01006560184e6000", "0100d2800d5c2000", "010066b019e0e000")
                nameLower.contains("mortal kombat") -> listOf("mortal kombat", "mk11", "0100b1100c4d0000", "0100f2200c984000")
                nameLower.contains("hot pursuit") || nameLower.contains("need for speed") -> listOf("need for speed", "hot pursuit", "nfs", "010074600ee26000", "0100b9000d000000")
                nameLower.contains("kingdom battle") -> listOf("kingdom battle", "mario + rabbids", "mario rabbids", "010067300059a000", "010067300b762000")
                nameLower.contains("sparks of hope") -> listOf("sparks of hope", "01005ca00f966000")
                nameLower.contains("splintered fate") || nameLower.contains("tmnt") -> listOf("splintered fate", "tmnt", "ninja turtles", "01005cf01e784000")
                nameLower.contains("mario odyssey") -> listOf("odyssey", "mario odyssey", "0100000000010000")
                nameLower.contains("wonder") -> listOf("wonder", "mario wonder", "010015100b5b4000")
                nameLower.contains("metroid prime") -> listOf("metroid prime", "prime remastered", "remastered", "0100121014688000")
                nameLower.contains("animal crossing") -> listOf("animal crossing", "horizons", "01006f8002326000")
                nameLower.contains("persona 5") -> listOf("persona 5", "p5r", "01000a10041ea000", "01005ca0157ca000")
                nameLower.contains("smash bros") -> listOf("smash bros", "smash", "ssbu", "01006a800016e000")
                nameLower.contains("fc 24") || nameLower.contains("fifa") -> listOf("ea sports fc", "fc 24", "fifa", "0100a38018d5a000", "0100346016ee8000")
                nameLower.contains("sonic frontiers") -> listOf("sonic frontiers", "frontiers", "01004c90141a4000", "0100508013ae0000")
                nameLower.contains("legends: arceus") || nameLower.contains("arceus") -> listOf("legends: arceus", "arceus", "01001f5010dfa000")
                nameLower.contains("sword") || nameLower.contains("shield") -> listOf("sword", "shield", "0100abf008968000", "01008db008c2c000")
                nameLower.contains("kirby") -> listOf("kirby", "forgotten land", "01004d300c5ae000")
                nameLower.contains("tokyo 2020") || nameLower.contains("olympic") -> listOf("tokyo 2020", "olympic", "010034b00e14c000", "0100c60010228000", "01008f400e75a000", "0100ba700e340000")
                nameLower.contains("three houses") -> listOf("three houses", "fe3h", "010055d009f78000", "01005fa00bafa000")
                nameLower.contains("engage") -> listOf("engage", "0100a6301214e000")
                nameLower.contains("astral chain") -> listOf("astral chain", "astral_chain", "01007300020fa000")
                nameLower.contains("dragon quest") -> listOf("dragon quest", "dq xi", "dq11", "01006c300e9f0000", "01004c00000ce000")
                nameLower.contains("triangle strategy") -> listOf("triangle strategy", "0100cc80140f8000")
                nameLower.contains("red dead") -> listOf("red dead", "rdr", "01007820195a6000")
                nameLower.contains("crash") -> listOf("crash bandicoot", "crash 4", "010071700f8ba000")
                nameLower.contains("spyro") -> listOf("spyro", "reignited", "0100b6e00b360000")
                nameLower.contains("monster hunter") -> listOf("monster hunter", "mhgu", "gen ultimate", "mhr", "sunbreak", "0100770008dd8000", "0100b04011742000", "0100830007780000")
                nameLower.contains("crisis core") -> listOf("crisis core", "ffvii reunion", "ffvii", "reunion", "010034501659e000", "01005e3017b46000")
                nameLower.contains("pikmin") -> listOf("pikmin", "010069200e60e000")
                nameLower.contains("showtime") || nameLower.contains("peach") -> listOf("princess peach", "showtime", "0100fa701a7ca000", "010006701b4b2000")
                nameLower.contains("hollow knight") -> listOf("hollow knight", "01000bc0000a0000")
                nameLower.contains("hades") -> listOf("hades", "0100735010b46000")
                nameLower.contains("dead cells") -> listOf("dead cells", "01003d200baa2000")
                nameLower.contains("outer wilds") -> listOf("outer wilds", "01001b60133a2000")
                nameLower.contains("subnautica") -> listOf("subnautica", "010067600df2a000")
                nameLower.contains("alien") -> listOf("alien", "isolation", "01000cd00de1e000")
                nameLower.contains("wisps") || nameLower.contains("ori") -> listOf("ori", "wisps", "01009850119bc000")
                nameLower.contains("sea of stars") -> listOf("sea of stars", "010041b01211e000")
                nameLower.contains("octopath") -> listOf("octopath", "octopath2", "0100656017e9c000", "0100d15017d3e000")
                nameLower.contains("bravely") -> listOf("bravely default", "010052c00bab8000")
                nameLower.contains("super mario rpg") || nameLower.contains("mario rpg") -> listOf("mario rpg", "0100bc0018138000", "01008d3017b4c000")
                nameLower.contains("metroid dread") -> listOf("metroid dread", "dread", "01005af00ba7a000")
                nameLower.contains("tropical freeze") -> listOf("tropical freeze", "donkey kong", "010077200889e000")
                nameLower.contains("dream land") -> listOf("dream land", "0100483017770000")
                nameLower.contains("captain toad") -> listOf("captain toad", "treasure tracker", "010085c0084fa000")
                nameLower.contains("crafted world") -> listOf("crafted world", "yoshi", "01006000040c2000")
                nameLower.contains("strikers") -> listOf("strikers", "battle league", "010019401051c000")
                nameLower.contains("bomberman") -> listOf("bomberman", "0100e2b017dae000")
                nameLower.contains("advance wars") -> listOf("advance wars", "re-boot", "01002390146ac000")
                nameLower.contains("warioware") -> listOf("warioware", "move it", "01002d801a1de000")
                nameLower.contains("no man's sky") || nameLower.contains("nms") -> listOf("no man's sky", "no man", "nms", "0100d6f015f70000", "0100de801648e000")
                nameLower.contains("portal") -> listOf("portal", "01000bd016550000")
                nameLower.contains("persona 4") -> listOf("persona 4", "p4g", "010058c01570e000")
                nameLower.contains("persona 3") -> listOf("persona 3", "p3p", "010072001570a000")
                nameLower.contains("tunic") -> listOf("tunic", "01004c80170a6000")
                nameLower.contains("dave the diver") -> listOf("dave the diver", "dave_the_diver", "0100ddf01a03a000")
                nameLower.contains("cult of the lamb") -> listOf("cult of the lamb", "cult_of_the_lamb", "01002be01584e000")
                nameLower.contains("unicorn overlord") -> listOf("unicorn overlord", "unicorn_overlord", "0100913018f08000")
                nameLower.contains("skyward sword") -> listOf("skyward sword", "skyward_sword", "01002da013484000")
                nameLower.contains("bowser's fury") -> listOf("bowser", "3d world", "010028600ebda000")
                nameLower.contains("jamboree") -> listOf("jamboree", "010036601d380000")
                nameLower.contains("brothership") -> listOf("brothership", "mario & luigi", "010091801e8b2000")
                nameLower.contains("splatoon 2") -> listOf("splatoon 2", "01003c700009c000")
                nameLower.contains("splatoon 3") -> listOf("splatoon 3", "0100c2500fc20000")
                nameLower.contains("origami king") -> listOf("origami", "01004d300c5ae000")
                nameLower.contains("age of calamity") -> listOf("calamity", "01002b00111a2000")
                nameLower.contains("cuphead") -> listOf("cuphead", "010065b00ae8e000")
                nameLower.contains("blind forest") -> listOf("blind forest", "0100d5700dc34000")
                nameLower.contains("slay the spire") -> listOf("slay the spire", "slay_the_spire", "0100216008e88000")
                nameLower.contains("into the breach") -> listOf("into the breach", "into_the_breach", "01008c300b4d2000")
                nameLower.contains("tales of") -> listOf("tales", "berseria", "symphonia", "vesperia", "graces", "0100c4d01d026000", "010049401732a000", "010060900b976000")
                nameLower.contains("nier") -> listOf("nier", "automata", "01007d401662a000")
                nameLower.contains("live a live") -> listOf("live a live", "live_a_live", "0100780016140000")
                nameLower.contains("tony hawk") -> listOf("tony hawk", "thps", "01000bd00e756000")
                nameLower.contains("nitro-fueled") -> listOf("nitro", "ctr", "0100f7a00b704000")
                nameLower.contains("gothic") -> listOf("gothic", "010041201a5ec000", "01007e101bb46000")
                nameLower.contains("prince of persia") || nameLower.contains("lost crown") -> listOf("prince of persia", "lost crown", "0100210019428000", "0100ef101d0ee000", "010034b01314c000", "0100bb70144f8000", "01008c1019972000", "0100ae801659c000")
                nameLower.contains("souldiers") -> listOf("souldiers", "0100439016ff6000")
                nameLower.contains("echoes of wisdom") -> listOf("echoes of wisdom", "wisdom", "01008cf01ba04000")
                nameLower.contains("kingdom come") || nameLower.contains("kcd") -> listOf("kingdom come", "kcd", "010062c015792000")
                nameLower.contains("tomb raider") -> listOf("tomb raider", "0100c4d018a0e000")
                nameLower.contains("borderlands") -> listOf("borderlands", "01007e300b70c000")
                nameLower.contains("demon slayer") -> listOf("demon slayer", "hinokami", "01005e4017c7a000")
                nameLower.contains("gta v") || nameLower.contains("gta 5") || nameLower.contains("gtav") -> listOf("gta v", "gta 5", "grand theft auto v", "0100000000000055", "0100b00b51230000")
                nameLower.contains("re3-sa") -> listOf("re3-sa", "san andreas", "gtasa", "0100671000000000")
                nameLower.contains("revc") -> listOf("revc", "vice city", "gtavc", "0100672000000000")
                nameLower.contains("re3") -> listOf("re3", "gta 3", "gta iii", "gta3", "0100673000000000")
                nameLower.contains("gta") || nameLower.contains("grand theft auto") -> listOf("gta", "grand theft auto", "san andreas", "vice city", "re3", "revc", "0100000000000034")
                nameLower.contains("burnout paradise") -> listOf("burnout", "paradise", "010052900fa62000")
                nameLower.contains("overcooked") -> listOf("overcooked", "0100650012270000")
                nameLower.contains("neighborville") -> listOf("neighborville", "pvz", "01001fb012014000")
                nameLower.contains("risk of rain") -> listOf("risk of rain", "ror2", "0100d5600de44000")
                nameLower.contains("minecraft dungeons") -> listOf("dungeons", "mcd", "0100e2600ae5c000")
                nameLower.contains("dragon ball fighterz") -> listOf("fighterz", "dbfz", "01006b4009b74000")
                nameLower.contains("xenoverse 2") -> listOf("xenoverse", "dbxv2", "010077c000b90000")
                nameLower.contains("nba 2k") -> listOf("nba 2k", "0100b1a01b20a000")
                nameLower.contains("just dance") -> listOf("just dance", "0100827018dee000")
                nameLower.contains("51 worldwide") -> listOf("clubhouse", "51 worldwide", "01005b900c09a000")
                nameLower.contains("tennis aces") -> listOf("tennis aces", "mario tennis", "0100bde00862a000")
                nameLower.contains("super rush") -> listOf("super rush", "mario golf", "0100874011ee6000")
                nameLower.contains("tactics ogre") -> listOf("tactics ogre", "reborn", "0100570017106000")
                nameLower.contains("dragon's dogma") -> listOf("dragon's dogma", "dragons dogma", "dark arisen", "0100ae600ba12000")
                nameLower.contains("warframe") -> listOf("warframe", "01000b300b250000")
                nameLower.contains("brotato") -> listOf("brotato", "010077001a8d4000")
                nameLower.contains("vampire survivors") -> listOf("vampire survivors", "vampire", "survivors", "010085c019864000")
                nameLower.contains("f-zero") -> listOf("f-zero", "fzero", "0100b9301a4a0000")
                nameLower.contains("3d all-stars") -> listOf("3d all-stars", "all stars", "sunshine", "galaxy", "0100427010476000")
                nameLower.contains("devilutionx") -> listOf("devilutionx", "diablo", "hellfire", "diabdat", "0100d1ab10000000")
                nameLower.contains("xash3d") -> listOf("xash3d", "half-life", "halflife", "valve.wad", "0100000000000018")
                nameLower.contains("gzdoom") -> listOf("gzdoom", "prboom", "crispy", "doom.wad", "doom2.wad", "sigil", "plutonia", "0100d00100000000")
                nameLower.contains("dhewm3") -> listOf("dhewm3", "doom 3", "doom3", "0100d00300000000")
                nameLower.contains("quakespasm") -> listOf("quake", "quakespasm", "yamagi", "ioquake3", "0100000000000071")
                nameLower.contains("eduke32") -> listOf("duke", "duke3d", "voidsw", "shadow warrior", "nblood", "blood.rff", "010000000000003d")
                nameLower.contains("iortcw") -> listOf("iortcw", "ecwolf", "wolfenstein", "wolf3d", "0100000000000077")
                nameLower.contains("fallout-ce") -> listOf("fallout", "fallout-ce", "fallout2-ce", "01000000000000f1")
                nameLower.contains("fheroes2") -> listOf("heroes", "fheroes2", "vcmi", "homm", "0100000000000030")
                nameLower.contains("max payne") -> listOf("max payne", "maxpayne", "010000000000004d")
                nameLower.contains("openmw") -> listOf("openmw", "morrowind", "010000000000006d")
                nameLower.contains("openjk") -> listOf("openjk", "jedi outcast", "jedi academy", "010000000000004a")
                nameLower.contains("openxray") -> listOf("openxray", "stalker", "s.t.a.l.k.e.r", "0100000000000053")
                nameLower.contains("rsdk") -> listOf("rsdk", "sonic cd", "data.rsdk", "010000000000005c")
                nameLower.contains("sm64-nx") -> listOf("sm64", "render96", "0100000000000064")
                nameLower.contains("ship of harkinian") -> listOf("harkinian", "soh", "2s2h", "ocarina of time", "majora", "0100000000000074")
                nameLower.contains("nxengine") -> listOf("nxengine", "cave story", "am2r", "0100000000000022")
                nameLower.contains("corsixth") -> listOf("corsixth", "theme hospital", "julius", "augustus", "caesar", "0100000000000068")
                nameLower.contains("openra") -> listOf("openra", "dune legacy", "command & conquer", "red alert", "0100000000000091")
                nameLower.contains("retroarch") -> listOf("retroarch", "ppsspp", "flycast", "scummvm", "melonds", "mgba", "duckstation", "0100000000001000")
                nameLower.contains("homebrew utilities") -> listOf("nx-shell", "dbi", "goldleaf", "jksv", "checkpoint", "edizon", "awoo", "tesla", "0100000000003000")
                nameLower.contains("defender of the crown") -> listOf("defender of the crown", "defender_of_the_crown", "0100b11027658000")
                nameLower.contains("marvel cosmic invasion") -> listOf("marvel cosmic invasion", "cosmic invasion", "010059d020c26000")
                nameLower.contains("underling uprising") -> listOf("underling uprising", "underling", "010057901e9e6000")
                nameLower.contains("scott pilgrim") -> listOf("scott pilgrim", "scott_pilgrim", "0100d59022590000")
                nameLower.contains("necrodancer") -> listOf("necrodancer", "01000b900d8b0000", "0100cea007d08000", "0100bda01aabc000")
                nameLower.contains("little nightmares") -> listOf("little nightmares", "little_nightmares", "01002fc00412c000", "010097100edd6000", "010066101a55a000")
                else -> listOf(nameLower)
            }
            keywords.any { cleanTitle.contains(it) || cleanPath.contains(it) }
        }
    }

    fun getDefaultProfile(game: Game): GameFixProfile {
        val idLong = resolveTitleId(game)
        return GameFixProfile(
            titleId = idLong,
            gameName = game.title ?: "Nintendo Switch Game",
            issuesRu = "• Повышенная задержка ввода и рассинхронизация кадров при неоптимальных барьерах ГПУ\n• Просадки кадровой частоты при синхронной компиляции шейдеров\n• Риск графических артефактов и сбоев видеопамяти при стандартном профиле",
            issuesEn = "• Increased input lag and frame pacing stuttering with unoptimized GPU fences\n• Framerate drops during synchronous shader compilation\n• Risk of visual glitches and memory pressure with uncalibrated settings",
            fixesRu = "✓ Оптимальный профиль STORM SWITCH для архитектуры Nintendo Switch\n✓ 24 калиброванных параметра графики, видео, процессора и памяти",
            fixesEn = "✓ Optimal STORM SWITCH hardware-calibrated profile for Nintendo Switch\n✓ 24 calibrated settings for graphics, video, CPU, and memory",
            settingsMap = emptyMap(),
            issuesDe = "• Erhöhte Eingabeverzögerung und ungleichmäßiges Frame-Pacing bei nicht optimierten GPU-Fences\n• Einbrüche der Bildrate bei synchroner Shader-Kompilierung\n• Risiko von Grafikfehlern und Speicherdruck bei unkalibrierten Einstellungen",
            issuesFr = "• Latence d'entrée accrue et saccades de cadence d'images avec des barrières GPU non optimisées\n• Chutes de fréquence d'images lors de la compilation synchrone des shaders\n• Risque d'artefacts visuels et de pression mémoire avec des paramètres non calibrés",
            issuesJa = "• GPU フェンス未最適化による入力遅延の増加とフレームペーシングの乱れ\n• 同期シェーダーコンパイル時のフレームレート低下\n• 未調整設定による描画不具合およびメモリ圧迫のリスク",
            issuesZh = "• 未优化 GPU 栅栏导致输入延迟增加和帧节奏卡顿\n• 同步着色器编译期间帧率下降\n• 未校准设置可能引发画面异常和显存压力",
            fixesDe = "✓ Optimal kalibriertes STORM SWITCH Hardware-Profil für Nintendo Switch\n✓ 24 kalibrierte Einstellungen für Grafik, Video, CPU und Speicher",
            fixesFr = "✓ Profil matériel STORM SWITCH calibré de manière optimale pour Nintendo Switch\n✓ 24 paramètres calibrés pour les graphismes, la vidéo, le CPU et la mémoire",
            fixesJa = "✓ Nintendo Switch 向け STORM SWITCH ハードウェア最適化プロファイル\n✓ グラフィックス、動画、CPU、メモリ向けに調整された 24 項目",
            fixesZh = "✓ 面向 Nintendo Switch 的 STORM SWITCH 硬件校准优化配置\n✓ 针对图形、视频、CPU 和内存校准的 24 项参数"
        )
    }

    fun getFix(game: Game): GameFixProfile {
        return getSpecificFix(game) ?: getDefaultProfile(game)
    }

    fun hasFix(programIdStr: String): Boolean {
        return getFix(programIdStr) != null
    }

    fun hasFix(game: Game): Boolean {
        return getSpecificFix(game) != null
    }

    fun isDontAskAgain(context: Context, programIdStr: String): Boolean {
        val hex = getProgramIdHex(programIdStr)
        if (hex.isEmpty()) return false
        val prefs = PreferenceManager.getDefaultSharedPreferences(context)
        return prefs.getBoolean("storm_fix_dont_ask_$hex", false)
    }

    fun isDontAskAgain(context: Context, game: Game): Boolean {
        val hex = getProgramIdHex(game)
        if (hex.isEmpty()) return false
        val prefs = PreferenceManager.getDefaultSharedPreferences(context)
        return prefs.getBoolean("storm_fix_dont_ask_$hex", false)
    }

    fun setDontAskAgain(context: Context, programIdStr: String, value: Boolean = true) {
        val hex = getProgramIdHex(programIdStr)
        if (hex.isNotEmpty()) {
            val prefs = PreferenceManager.getDefaultSharedPreferences(context)
            prefs.edit().putBoolean("storm_fix_dont_ask_$hex", value).apply()
        }
    }

    fun setDontAskAgain(context: Context, game: Game, value: Boolean = true) {
        val hex = getProgramIdHex(game)
        if (hex.isNotEmpty()) {
            val prefs = PreferenceManager.getDefaultSharedPreferences(context)
            prefs.edit().putBoolean("storm_fix_dont_ask_$hex", value).apply()
        }
    }

    fun getPreferredLaunchMode(context: Context, programIdStr: String): String {
        val hex = getProgramIdHex(programIdStr)
        if (hex.isEmpty()) return "autofix"
        val prefs = PreferenceManager.getDefaultSharedPreferences(context)
        return prefs.getString("storm_fix_launch_mode_$hex", "autofix") ?: "autofix"
    }

    fun getPreferredLaunchMode(context: Context, game: Game): String {
        val hex = getProgramIdHex(game)
        if (hex.isEmpty()) return "autofix"
        val prefs = PreferenceManager.getDefaultSharedPreferences(context)
        return prefs.getString("storm_fix_launch_mode_$hex", "autofix") ?: "autofix"
    }

    fun setPreferredLaunchMode(context: Context, programIdStr: String, mode: String) {
        val hex = getProgramIdHex(programIdStr)
        if (hex.isNotEmpty()) {
            val prefs = PreferenceManager.getDefaultSharedPreferences(context)
            prefs.edit().putString("storm_fix_launch_mode_$hex", mode).apply()
        }
    }

    fun setPreferredLaunchMode(context: Context, game: Game, mode: String) {
        val hex = getProgramIdHex(game)
        if (hex.isNotEmpty()) {
            val prefs = PreferenceManager.getDefaultSharedPreferences(context)
            prefs.edit().putString("storm_fix_launch_mode_$hex", mode).apply()
        }
    }

    const val TEMPORARY_FIX_HEADER = "# STORM_AUTO_GAME_FIX_TEMPORARY"

    val temporaryFixGames get() = GameFixSessionState.temporaryFixGames

    var activeSessionProgramIdHex: String?
        get() = GameFixSessionState.activeSessionProgramIdHex
        set(value) { GameFixSessionState.activeSessionProgramIdHex = value }

    var activeSessionFix: GameFixProfile?
        get() = GameFixSessionState.activeSessionFix
        set(value) { GameFixSessionState.activeSessionFix = value }

    fun isTemporaryFixFile(file: java.io.File): Boolean {
        if (!file.exists() || !file.isFile) return false
        return try {
            file.bufferedReader().use { reader ->
                val firstLine = reader.readLine()
                if (firstLine != null && firstLine.startsWith(TEMPORARY_FIX_HEADER)) {
                    return true
                }
            }
            val text = file.readText()
            text.contains("storm_fix_applied = true", ignoreCase = true) || text.contains("storm_fix_applied=true", ignoreCase = true)
        } catch (_: Exception) {
            false
        }
    }

    fun isUserCustomConfig(file: java.io.File): Boolean {
        return try {
            if (!file.exists() || file.length() == 0L) {
                return false
            }
            val text = file.readText()
            // 1. Explicit user_manual_edit tag takes top priority (immune to legacy SaveAndroidValues auto-save bug)
            if (text.contains("user_manual_edit = true", ignoreCase = true) || text.contains("user_manual_edit=true", ignoreCase = true)) {
                return true
            }
            if (text.contains("user_manual_edit = false", ignoreCase = true) || text.contains("user_manual_edit=false", ignoreCase = true)) {
                return false
            }
            if (text.contains("user_custom = false", ignoreCase = true) || text.contains("user_custom=false", ignoreCase = true)) {
                return false
            }
            // 2. Pure auto-fix files or legacy auto-saved files
            if (text.startsWith(TEMPORARY_FIX_HEADER)) {
                return false
            }
            if (text.contains("storm_fix_applied = true", ignoreCase = true) || text.contains("storm_fix_applied=true", ignoreCase = true)) {
                return false
            }
            false
        } catch (_: Exception) {
            false
        }
    }

    fun isUserCustomConfig(game: Game): Boolean {
        return try {
            val file = SettingsFile.getCustomSettingsFile(game)
            isUserCustomConfig(file)
        } catch (_: Exception) {
            false
        }
    }

    fun activateSessionFix(game: Game) {
        val fix = getFix(game)
        val hex = getProgramIdHex(game)
        activeSessionProgramIdHex = hex
        activeSessionFix = fix
        if (hex.isNotEmpty()) {
            temporaryFixGames.add(hex.uppercase())
        }
        Log.info("[GameFixDatabase] Activated session fix for ${game.title} ($hex)")
    }

    fun clearActiveSessionFix(game: Game? = null) {
        try {
            if (game != null) {
                val hex = getProgramIdHex(game)
                if (hex.isNotEmpty()) {
                    temporaryFixGames.remove(hex.uppercase())
                }
            }
            activeSessionProgramIdHex = null
            activeSessionFix = null
            Log.info("[GameFixDatabase] Cleared active fix session")
        } catch (e: Exception) {
            Log.error("[GameFixDatabase] Error clearing active fix session: ${e.message}")
        }
    }

    fun cleanupSession(game: Game? = null) {
        clearActiveSessionFix(game)
        // Per-game configs on disk must NEVER be deleted during session cleanup!
    }

    fun isSessionFixActive(game: Game): Boolean {
        val hex = getProgramIdHex(game)
        if (hex.isNotEmpty() && temporaryFixGames.contains(hex.uppercase())) {
            return true
        }
        return try {
            val file = SettingsFile.getCustomSettingsFile(game)
            file.exists() && isTemporaryFixFile(file)
        } catch (_: Exception) {
            false
        }
    }

    fun isFixApplied(game: Game): Boolean {
        return isSessionFixActive(game)
    }

    fun getActiveSessionFix(game: Game): GameFixProfile? {
        val hex = getProgramIdHex(game)
        if (hex.isNotEmpty() && hex.equals(activeSessionProgramIdHex, ignoreCase = true)) {
            return activeSessionFix
        }
        return null
    }

    fun markConfigAsUserCustom(game: Game) {
        try {
            val file = SettingsFile.getCustomSettingsFile(game)
            if (!file.exists() || !file.isFile) return
            val lines = file.readLines().toMutableList()
            val filtered = lines.filterNot {
                it.startsWith(TEMPORARY_FIX_HEADER) ||
                it.contains("Auto-generated by STORM SWITCH GameFix")
            }.toMutableList()

            var stormHeaderIdx = -1
            for (i in filtered.indices) {
                val t = filtered[i].trim()
                if (t.equals("[StormSwitch]", ignoreCase = true) || t.equals("[StormEden]", ignoreCase = true)) {
                    stormHeaderIdx = i
                    break
                }
            }
            if (stormHeaderIdx >= 0) {
                filtered[stormHeaderIdx] = "[StormSwitch]"
                var endIdx = stormHeaderIdx + 1
                var foundUserCustom = false
                var foundUserManual = false
                var foundFixApplied = false
                while (endIdx < filtered.size && !filtered[endIdx].trim().startsWith("[")) {
                    val trimmed = filtered[endIdx].trim()
                    if (trimmed.startsWith("user_custom", ignoreCase = true)) {
                        filtered[endIdx] = "user_custom = true"
                        foundUserCustom = true
                    } else if (trimmed.startsWith("user_manual_edit", ignoreCase = true)) {
                        filtered[endIdx] = "user_manual_edit = true"
                        foundUserManual = true
                    } else if (trimmed.startsWith("storm_fix_applied", ignoreCase = true)) {
                        filtered[endIdx] = "storm_fix_applied = false"
                        foundFixApplied = true
                    }
                    endIdx++
                }
                if (!foundFixApplied) {
                    filtered.add(endIdx, "storm_fix_applied = false")
                    endIdx++
                }
                if (!foundUserCustom) {
                    filtered.add(endIdx, "user_custom = true")
                    endIdx++
                }
                if (!foundUserManual) {
                    filtered.add(endIdx, "user_manual_edit = true")
                }
            } else {
                filtered.add(0, "[StormSwitch]\nuser_custom = true\nuser_manual_edit = true\nstorm_fix_applied = false\n")
            }
            file.writeText(filtered.joinToString("\n"))
            val hex = getProgramIdHex(game)
            if (hex.isNotEmpty()) {
                temporaryFixGames.remove(hex.uppercase())
            }
            Log.info("[GameFixDatabase] Marked config as user custom for ${game.title}")
        } catch (e: Exception) {
            Log.error("[GameFixDatabase] Failed to mark config as user custom: ${e.message}")
        }
    }

    /**
     * Called right before opening Per-Game Settings or Per-Game Driver Manager in UI.
     * If the existing per-game .ini file is a temporary Auto-Fix file (not user_custom = true),
     * strip the temporary Auto-Fix settings (preserving only [GpuDriver] if present) so that
     * C++ NativeConfig does not load all 26 temporary Auto-Fix overrides as use_global = false
     * and bake them permanently into the user's custom settings!
     */
    fun prepareForUserCustomEdit(game: Game) {
        try {
            val file = SettingsFile.getCustomSettingsFile(game)
            if (!file.exists() || !file.isFile) return
            if (isUserCustomConfig(file)) return

            val gpuDriverLines = mutableListOf<String>()
            var inGpuDriver = false
            var driverUseGlobal = true
            for (line in file.readLines()) {
                val trimmed = line.trim()
                if (trimmed.startsWith("[") && trimmed.endsWith("]")) {
                    inGpuDriver = trimmed.equals("[GpuDriver]", ignoreCase = true)
                    if (inGpuDriver) {
                        gpuDriverLines.add(line)
                    }
                    continue
                }
                if (inGpuDriver) {
                    gpuDriverLines.add(line)
                    if (trimmed.startsWith("driver_path\\use_global", ignoreCase = true) &&
                        (trimmed.endsWith("=false", ignoreCase = true) || trimmed.endsWith("= false", ignoreCase = true))) {
                        driverUseGlobal = false
                    }
                }
            }

            if (!driverUseGlobal && gpuDriverLines.isNotEmpty()) {
                val sb = StringBuilder()
                sb.append("[StormSwitch]\nuser_custom = true\nstorm_fix_applied = false\n\n")
                for (dLine in gpuDriverLines) {
                    sb.append(dLine).append("\n")
                }
                file.writeText(sb.toString())
            } else {
                file.delete()
            }
            Log.info("[GameFixDatabase] Cleared temporary Auto-Fix file before opening per-game editor for ${game.title}")
        } catch (e: Exception) {
            Log.error("[GameFixDatabase] Error in prepareForUserCustomEdit: ${e.message}")
        }
    }

    private fun mergeFixIntoExistingConfig(file: java.io.File, fix: GameFixProfile) {
        try {
            val lines = file.readLines()
            val sections = mutableMapOf<String, MutableMap<String, String>>()
            var currentSection = "Core"

            for (line in lines) {
                val trimmed = line.trim()
                if (trimmed.isEmpty() || trimmed.startsWith("#") || trimmed.startsWith(";")) {
                    continue
                }
                if (trimmed.startsWith("[") && trimmed.endsWith("]")) {
                    currentSection = trimmed.substring(1, trimmed.length - 1).trim()
                    sections.getOrPut(currentSection) { mutableMapOf() }
                } else if (trimmed.contains("=")) {
                    val k = trimmed.substringBefore("=").trim()
                    val v = trimmed.substringAfter("=").trim()
                    sections.getOrPut(currentSection) { mutableMapOf() }[k] = v
                }
            }

            val isFileCustom = isUserCustomConfig(file)

            // If this is a user's custom per-game file (user_custom = true), DO NOT overwrite
            // any setting where the user explicitly set use_global = false, and DO NOT inject
            // all 26 default keys as use_global = false into their custom file on disk!
            if (isFileCustom) {
                val customSettings = fix.settingsMap.toMutableMap()
                val activeVendor = getDetectedGpuVendor()
                fix.vendorOverrides[activeVendor]?.let { customSettings.putAll(it) }
                org.yuzu.yuzu_emu.utils.StormHardwareCalibrator.sanitizeFixMapForHardware(customSettings)
                for ((fullKey, value) in customSettings) {
                    if (fullKey == "Renderer\\aspect_ratio" || fullKey.endsWith("aspect_ratio") ||
                        fullKey == "Renderer\\resolution_setup" || fullKey.endsWith("resolution_setup") ||
                        fullKey == "System\\use_docked_mode" || fullKey.endsWith("use_docked_mode")) {
                        continue
                    }
                    val keyName = if (fullKey.contains("\\")) fullKey.substringAfterLast("\\") else fullKey
                    val rawSection = if (fullKey.contains("\\")) fullKey.substringBefore("\\") else "Core"
                    val sectionName = when (keyName) {
                        "airplane_mode" -> "Services"
                        "memory_layout_mode" -> "Core"
                        else -> rawSection
                    }
                    if (keyName == "airplane_mode") sections["System"]?.remove("airplane_mode")
                    if (keyName == "memory_layout_mode") sections["System"]?.remove("memory_layout_mode")
                    val section = sections.getOrPut(sectionName) { mutableMapOf() }
                    val userExplicitlyConfigured = section["$keyName\\use_global"]?.trim()?.equals("false", ignoreCase = true) == true
                    val isCriticalFixKey = keyName == "nvdec_emulation" || keyName == "gpu_accuracy" || keyName == "astc_recompression" || keyName == "barrier_feedback_loops"
                    if (userExplicitlyConfigured && section.containsKey(keyName) && !isCriticalFixKey) {
                        Log.info("[GameFixDatabase] Preserving user custom per-game setting $fullKey = ${section[keyName]}")
                        continue
                    }
                    if (isCriticalFixKey && userExplicitlyConfigured && section.containsKey(keyName)) {
                        Log.info("[GameFixDatabase] Overriding conflicting custom setting $fullKey: ${section[keyName]} -> $value for stability")
                    }
                    section[keyName] = value
                    section["$keyName\\use_global"] = "false"
                    section["$keyName\\default"] = "false"
                }

                val legacyEden = sections.remove("StormEden")
                val stormSwitchSec = sections.getOrPut("StormSwitch") { mutableMapOf() }
                if (legacyEden != null) {
                    for ((k, v) in legacyEden) {
                        stormSwitchSec.putIfAbsent(k, v)
                    }
                }
                stormSwitchSec["storm_fix_applied"] = "false"
                stormSwitchSec["user_custom"] = "true"

                val sb = StringBuilder()
                for ((sectionName, map) in sections) {
                    sb.append("[$sectionName]\n")
                    for ((k, v) in map) {
                        sb.append("$k = $v\n")
                    }
                    sb.append("\n")
                }
                file.writeText(sb.toString())
                return
            }

            // Keys that must NEVER overwrite user manual settings unless explicitly specified in the profile
            val protectedUserKeys = setOf(
                "resolution_setup", "custom_driver_name", "driver_path", "aspect_ratio",
                "audio_sink_id", "vsync_mode", "use_docked_mode",
                "cpu_accuracy", "renderer_backend", "anti_aliasing", "scaling_filter",
                "fsr_sharpening_slider", "max_anisotropy", "audio_volume",
                "gpu_accuracy", "async_presentation", "sync_memory_operations",
                "astc_recompression", "nvdec_emulation", "vram_garbage_collection",
                "gpu_fence_behavior", "dma_accuracy"
            )

            val settings = (if (fix.settingsMap.isNotEmpty()) fix.settingsMap else getFullSettingsMap(fix)).toMutableMap()
            val activeVendor = getDetectedGpuVendor()
            val vendorMap = fix.vendorOverrides[activeVendor]
            if (vendorMap != null) {
                settings.putAll(vendorMap)
                Log.info("[GameFixDatabase] Merged ${vendorMap.size} vendor overrides for '$activeVendor' into clean settings")
            }
            org.yuzu.yuzu_emu.utils.StormHardwareCalibrator.sanitizeFixMapForHardware(settings)
            for ((fullKey, value) in settings) {
                if (fullKey == "Renderer\\aspect_ratio" || fullKey.endsWith("aspect_ratio") ||
                    fullKey == "Renderer\\resolution_setup" || fullKey.endsWith("resolution_setup") ||
                    fullKey == "System\\use_docked_mode" || fullKey.endsWith("use_docked_mode")) {
                    continue
                }
                val keyName = if (fullKey.contains("\\")) fullKey.substringAfterLast("\\") else fullKey
                val rawSection = if (fullKey.contains("\\")) fullKey.substringBefore("\\") else "Core"
                val sectionName = when (keyName) {
                    "airplane_mode" -> "Services"
                    "memory_layout_mode" -> "Core"
                    else -> rawSection
                }
                if (keyName == "airplane_mode") sections["System"]?.remove("airplane_mode")
                if (keyName == "memory_layout_mode") sections["System"]?.remove("memory_layout_mode")

                val section = sections.getOrPut(sectionName) { mutableMapOf() }

                val isExplicitUserOverride = section["$keyName\\use_global"]?.trim()?.equals("false", ignoreCase = true) == true &&
                        section.containsKey(keyName) && keyName in protectedUserKeys
                if (isExplicitUserOverride) {
                    val existingVal = section[keyName]?.trim()
                    if (existingVal != null && !existingVal.equals(value.trim(), ignoreCase = true)) {
                        Log.info("[GameFixDatabase] Preserving user manual override for $fullKey = $existingVal (auto-fix $value skipped)")
                        continue
                    }
                }

                section[keyName] = value
                section["$keyName\\use_global"] = "false"
                section["$keyName\\default"] = "false"
            }

            val legacyEden = sections.remove("StormEden")
            val stormSwitchSec = sections.getOrPut("StormSwitch") { mutableMapOf() }
            if (legacyEden != null) {
                for ((k, v) in legacyEden) {
                    stormSwitchSec.putIfAbsent(k, v)
                }
            }
            stormSwitchSec["storm_fix_applied"] = "true"
            stormSwitchSec["user_custom"] = "false"

            val sb = StringBuilder()
            for ((sectionName, map) in sections) {
                sb.append("[$sectionName]\n")
                for ((k, v) in map) {
                    sb.append("$k = $v\n")
                }
                sb.append("\n")
            }

            file.writeText(sb.toString())
        } catch (e: Exception) {
            Log.error("[GameFixDatabase] Error merging config: ${e.message}")
        }
    }

    fun getManualOverrides(game: Game): List<String> {
        val fix = getFix(game) ?: return emptyList()
        val file = SettingsFile.getCustomSettingsFile(game)
        if (!file.exists() || file.length() == 0L) {
            return emptyList()
        }

        val overrides = mutableListOf<String>()
        try {
            val sections = mutableMapOf<String, MutableMap<String, String>>()
            var currentSection = "Core"
            for (line in file.readLines()) {
                val trimmed = line.trim()
                if (trimmed.isEmpty() || trimmed.startsWith("#") || trimmed.startsWith(";")) continue
                if (trimmed.startsWith("[") && trimmed.endsWith("]")) {
                    currentSection = trimmed.substring(1, trimmed.length - 1).trim()
                    sections.getOrPut(currentSection) { mutableMapOf() }
                } else if (trimmed.contains("=")) {
                    val k = trimmed.substringBefore("=").trim()
                    val v = trimmed.substringAfter("=").trim()
                    sections.getOrPut(currentSection) { mutableMapOf() }[k] = v
                }
            }
            for ((fullKey, fixValue) in fix.settingsMap) {
                val keyName = if (fullKey.contains("\\")) fullKey.substringAfterLast("\\") else fullKey
                val rawSection = if (fullKey.contains("\\")) fullKey.substringBefore("\\") else "Core"
                val sectionName = when (keyName) {
                    "airplane_mode" -> "Services"
                    "memory_layout_mode" -> "Core"
                    else -> rawSection
                }
                val section = sections[sectionName] ?: sections[rawSection] ?: continue
                val userVal = section[keyName]?.trim()
                if (userVal != null && !userVal.equals(fixValue.trim(), ignoreCase = true)) {
                    overrides.add(keyName)
                }
            }
        } catch (e: Exception) {
            Log.error("[GameFixDatabase] Error checking custom overrides: ${e.message}")
        }
        return overrides
    }

    fun getFullSettingsMap(profile: GameFixProfile): Map<String, String> {
        val isDynarmic = try {
            org.yuzu.yuzu_emu.features.settings.model.IntSetting.CPU_BACKEND.getInt() == 0
        } catch (_: Exception) {
            false
        }
        val targetCpuBackend = if (isDynarmic) "0" else "1"
        val hwProfile = try {
            org.yuzu.yuzu_emu.utils.StormHardwareCalibrator.detectHardware(org.yuzu.yuzu_emu.YuzuApplication.appContext)
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameFixDatabase] ${err.message ?: "error"}")
            null
        }
        val canUseEds1 = if (hwProfile != null) {
            org.yuzu.yuzu_emu.utils.StormHardwareCalibrator.isEds1WhitelistedForHardware(hwProfile)
        } else {
            org.yuzu.yuzu_emu.utils.GpuDriverHelper.isTurnipDriverActive() ||
                org.yuzu.yuzu_emu.utils.GpuDriverHelper.isMalisx2DriverActive()
        }
        val defaultDynaState = if (canUseEds1) "1" else "0"

        val fullMap = mutableMapOf(
            "Renderer\\gpu_accuracy" to "1",
            "Renderer\\vram_garbage_collection" to "true",
            "Renderer\\gpu_fence_behavior" to "0",
            "Renderer\\dma_accuracy" to "0",
            "Renderer\\async_presentation" to "true",
            "Renderer\\drs_resolution_lock" to "false",
            "Renderer\\barrier_feedback_loops" to "true",
            "Renderer\\use_reactive_flushing" to "false",
            "Renderer\\use_asynchronous_shaders" to "true",
            "Renderer\\scaling_filter" to "1",
            "Renderer\\anti_aliasing" to "0",
            "Renderer\\dyna_state" to defaultDynaState,
            "Renderer\\enable_gpu_buffer_readback" to "false",
            "Renderer\\enable_compute_pipelines" to "true",
            "Renderer\\use_fast_gpu_time" to "false",
            "Renderer\\early_release_fences" to "false",
            "Renderer\\astc_recompression" to "0",
            "Renderer\\nvdec_emulation" to "3",
            "Cpu\\cpuopt_fastmem" to "true",
            "Cpu\\cpuopt_ignore_memory_aborts" to "true",
            "Cpu\\cpu_accuracy" to "0",
            "Cpu\\cpu_backend" to targetCpuBackend,
            "Services\\airplane_mode" to "false",
            "System\\memory_layout_mode" to "0"
        )
        fullMap.putAll(profile.settingsMap)
        if (fullMap["System\\airplane_mode"] == "true" || fullMap["Services\\airplane_mode"] == "true") {
            fullMap["System\\airplane_mode"] = "true"
            fullMap["Services\\airplane_mode"] = "true"
        }
        if (fullMap["Core\\memory_layout_mode"] != null && fullMap["Core\\memory_layout_mode"] != "0") {
            fullMap["System\\memory_layout_mode"] = fullMap["Core\\memory_layout_mode"]!!
        }
        if (!profile.settingsMap.containsKey("Renderer\\nvdec_emulation") &&
            (fullMap["Renderer\\nvdec_emulation"] == "2" || fullMap["Renderer\\nvdec_emulation"] == "1")) {
            fullMap["Renderer\\nvdec_emulation"] = "3"
        }
        if (!profile.settingsMap.containsKey("Renderer\\dyna_state")) {
            fullMap["Renderer\\dyna_state"] = defaultDynaState
        }
        org.yuzu.yuzu_emu.utils.StormHardwareCalibrator.sanitizeFixMapForHardware(fullMap)
        return fullMap
    }

    enum class LaunchMode {
        AUTO_FIX,
        AUTO_FIX_WITH_CUSTOM,
        CUSTOM,
        GLOBAL,
        CANCEL
    }

    var selectedLaunchMode: LaunchMode?
        get() = GameFixSessionState.selectedLaunchMode
        set(value) { GameFixSessionState.selectedLaunchMode = value }

    private val settingKeyResMap: Map<String, Int> = mapOf(
        "gpu_accuracy" to R.string.game_fix_key_gpu_accuracy,
        "use_disk_shader_cache" to R.string.game_fix_key_disk_shader_cache,
        "async_presentation" to R.string.game_fix_key_async_presentation,
        "sync_memory_operations" to R.string.game_fix_key_sync_memory_operations,
        "early_release_fences" to R.string.game_fix_key_early_release_fences,
        "use_asynchronous_gpu_emulation" to R.string.game_fix_key_async_gpu,
        "use_reactive_flushing" to R.string.game_fix_key_reactive_flushing,
        "nvdec_emulation" to R.string.game_fix_key_nvdec_emulation,
        "astc_recompression" to R.string.game_fix_key_astc_recompression,
        "barrier_feedback_loops" to R.string.game_fix_key_barrier_feedback_loops,
        "use_fast_gpu_time" to R.string.game_fix_key_fast_gpu_time,
        "use_asynchronous_shaders" to R.string.game_fix_key_async_shaders,
        "cpu_accuracy" to R.string.game_fix_key_cpu_accuracy,
        "resolution_setup" to R.string.game_fix_key_resolution_setup,
        "vram_usage_mode" to R.string.game_fix_key_vram_usage_mode,
        "max_anisotropy" to R.string.game_fix_key_max_anisotropy,
        "use_docked_mode" to R.string.game_fix_key_docked_mode,
        "force_max_gpu_clocks" to R.string.game_fix_key_force_max_clocks,
        "adreno_driver_mode" to R.string.game_fix_key_adreno_driver_mode,
        "dma_accuracy" to R.string.game_fix_key_dma_accuracy,
        "enable_compute_pipelines" to R.string.game_fix_key_compute_pipelines,
        "vram_garbage_collection" to R.string.game_fix_key_vram_gc,
        "rescale_hack" to R.string.game_fix_key_rescale_hack,
        "drs_resolution_lock" to R.string.game_fix_key_drs_lock,
        "scaling_filter" to R.string.game_fix_key_scaling_filter,
        "anti_aliasing" to R.string.game_fix_key_anti_aliasing,
        "memory_layout_mode" to R.string.game_fix_key_memory_layout,
        "airplane_mode" to R.string.game_fix_key_airplane_mode,
        "cpu_backend" to R.string.game_fix_key_cpu_backend,
        "cpuopt_fastmem" to R.string.game_fix_key_fastmem,
        "cpuopt_ignore_memory_aborts" to R.string.game_fix_key_ignore_mem_aborts,
        "dyna_state" to R.string.game_fix_key_dyna_state,
        "accelerate_astc" to R.string.game_fix_key_accelerate_astc,
        "vram_budget_governor" to R.string.game_fix_key_vram_budget_governor,
        "eco_frame_pacing" to R.string.game_fix_key_eco_frame_pacing,
        "frame_gen" to R.string.game_fix_key_frame_gen
    )

    private fun locStr(resId: Int): String = YuzuApplication.getLocalizedContext().getString(resId)

    fun formatSettingKey(key: String, @Suppress("UNUSED_PARAMETER") isRu: Boolean = false): String {
        val cleanK = key.substringAfterLast('\\').substringAfterLast('/')
        val resId = settingKeyResMap[cleanK]
        return if (resId != null) locStr(resId) else cleanK.replace('_', ' ').replaceFirstChar { it.uppercaseChar() }
    }

    fun formatSettingValue(key: String, rawVal: String, @Suppress("UNUSED_PARAMETER") isRu: Boolean = false): String {
        val cleanK = key.substringAfterLast('\\').substringAfterLast('/')
        val v = rawVal.trim().lowercase(java.util.Locale.ROOT)
        return when (cleanK) {
            "gpu_accuracy" -> when (v) {
                "0" -> locStr(R.string.game_fix_val_low)
                "1" -> locStr(R.string.game_fix_val_normal)
                "2" -> locStr(R.string.game_fix_val_high)
                "3" -> locStr(R.string.game_fix_val_extreme)
                else -> rawVal
            }
            "nvdec_emulation" -> when (v) {
                "0" -> locStr(R.string.game_fix_val_disabled)
                "1" -> locStr(R.string.game_fix_val_cpu_ffmpeg)
                "2" -> locStr(R.string.game_fix_val_gpu_hw)
                "3" -> locStr(R.string.game_fix_val_hybrid3)
                else -> rawVal
            }
            "astc_recompression" -> when (v) {
                "0" -> locStr(R.string.game_fix_val_uncompressed)
                "1" -> locStr(R.string.game_fix_val_bc1)
                "2" -> locStr(R.string.game_fix_val_bc3)
                "3" -> locStr(R.string.game_fix_val_bc5)
                else -> rawVal
            }
            "cpu_accuracy" -> when (v) {
                "0" -> locStr(R.string.game_fix_val_auto)
                "1" -> locStr(R.string.game_fix_val_accurate)
                "2" -> locStr(R.string.game_fix_val_unsafe)
                "3" -> locStr(R.string.game_fix_val_paranoid)
                else -> rawVal
            }
            "vram_usage_mode" -> when (v) {
                "0" -> locStr(R.string.game_fix_val_conservative)
                "1" -> locStr(R.string.game_fix_val_aggressive)
                else -> rawVal
            }
            "resolution_setup" -> when (v) {
                "0" -> "0.5X (360p / 540p)"
                "1" -> "0.75X (540p / 810p)"
                "2" -> "1X (720p / 1080p)"
                "3" -> "1.5X (1080p / 1620p)"
                "4" -> "2X (1440p / 2160p)"
                else -> rawVal
            }
            "max_anisotropy" -> when (v) {
                "0" -> locStr(R.string.game_fix_val_default)
                "1" -> "2x"
                "2" -> "4x"
                "3" -> "8x"
                "4" -> "16x"
                else -> rawVal
            }
            "cpu_backend" -> when (v) {
                "0" -> "Dynarmic (JIT)"
                "1" -> locStr(R.string.game_fix_val_nce)
                else -> rawVal
            }
            "memory_layout_mode" -> when (v) {
                "0" -> locStr(R.string.game_fix_val_dram_4gb)
                "1" -> locStr(R.string.game_fix_val_dram_6gb)
                "2" -> locStr(R.string.game_fix_val_dram_8gb)
                else -> rawVal
            }
            "dma_accuracy" -> when (v) {
                "0" -> locStr(R.string.game_fix_val_default_safe)
                "1" -> locStr(R.string.game_fix_val_normal)
                "2" -> locStr(R.string.game_fix_val_high)
                else -> rawVal
            }
            "dyna_state" -> when (v) {
                "0" -> locStr(R.string.game_fix_val_disabled)
                "1" -> locStr(R.string.game_fix_val_eds1)
                "2" -> locStr(R.string.game_fix_val_eds2)
                else -> rawVal
            }
            "scaling_filter" -> when (v) {
                "0" -> locStr(R.string.game_fix_val_nearest)
                "1" -> locStr(R.string.game_fix_val_bilinear)
                "2" -> "Bicubic"
                "3" -> "Gaussian"
                "4" -> "Lanczos"
                "5" -> "ScaleForce"
                "6" -> "AMD FidelityFX FSR"
                "7" -> "Area"
                "17" -> "AMD FSR 3"
                "18" -> "AMD FSR 3.1"
                else -> rawVal
            }
            "anti_aliasing" -> when (v) {
                "0" -> locStr(R.string.game_fix_val_disabled)
                "1" -> "FXAA"
                "2" -> "SMAA"
                else -> rawVal
            }
            "accelerate_astc" -> when (v) {
                "0" -> locStr(R.string.cpu)
                "1" -> locStr(R.string.gpu)
                "2" -> locStr(R.string.game_fix_val_cpu_async)
                else -> rawVal
            }
            else -> when (v) {
                "true", "1" -> locStr(R.string.game_fix_val_enabled)
                "false", "0" -> locStr(R.string.game_fix_val_disabled)
                else -> rawVal
            }
        }
    }

    fun getFormattedFixes(profile: GameFixProfile, isRu: Boolean): String {
        return getFormattedFixes(profile, if (isRu) "ru" else YuzuApplication.getActiveAppLanguageCode())
    }

    fun getFormattedFixes(
        profile: GameFixProfile,
        langCode: String = YuzuApplication.getActiveAppLanguageCode()
    ): String {
        val lines = mutableListOf<String>()
        val normLang = langCode.substringBefore('-').substringBefore('_').lowercase(java.util.Locale.ROOT)
        val customFixesText = profile.localizedFixes(normLang).trim()

        if (customFixesText.isNotEmpty()) {
            val rawLines = customFixesText.split("\n")
            for (line in rawLines) {
                val trimmed = line.trim()
                if (trimmed.isEmpty()) continue
                var formatted = trimmed.removePrefix("✓").removePrefix("•").removePrefix("-").trim()
                if (formatted.contains(":")) {
                    val pName = formatted.substringBefore(":").trim()
                    val pVal = formatted.substringAfter(":").trim()
                    lines.add("<font color='#00E676'>•</font> <b>$pName</b> → <b>$pVal</b>")
                } else {
                    lines.add("<font color='#00E676'>•</font> <b>$formatted</b>")
                }
            }
        } else {
            val map = getFullSettingsMap(profile)
            for ((key, value) in map) {
                val name = formatSettingKey(key)
                val displayVal = formatSettingValue(key, value)
                lines.add("<font color='#00E676'>•</font> <b>$name</b> → <b>$displayVal</b>")
            }
        }
        return lines.joinToString("<br/>")
    }

    fun applyCleanFix(game: Game): Boolean {
        val fix = getFix(game)
        activateSessionFix(game)

        try {
            val file = SettingsFile.getCustomSettingsFile(game)
            if (!file.parentFile.exists()) {
                file.parentFile.mkdirs()
            }
            val gpuDriverLines = mutableListOf<String>()
            if (file.exists() && file.length() > 0) {
                try {
                    val bak = java.io.File(file.parentFile, "${file.name}.bak")
                    file.copyTo(bak, overwrite = true)
                    Log.info("[GameFixDatabase] Backed up previous custom settings to ${bak.absolutePath}")

                    var inGpuDriver = false
                    for (line in file.readLines()) {
                        val trimmed = line.trim()
                        if (trimmed.startsWith("[") && trimmed.endsWith("]")) {
                            inGpuDriver = trimmed.equals("[GpuDriver]", ignoreCase = true)
                            if (inGpuDriver) {
                                gpuDriverLines.add(line)
                            }
                            continue
                        }
                        if (inGpuDriver) {
                            gpuDriverLines.add(line)
                        }
                    }
                } catch (e: Exception) {
                    Log.error("[GameFixDatabase] Failed to backup custom settings or read GpuDriver: ${e.message}")
                }
            }
            SettingsFile.sanitizeKnownBrokenCustomConfigs(game, file)
            val sb = StringBuilder()
            sb.append(TEMPORARY_FIX_HEADER).append(" - Auto-generated by STORM SWITCH GameFix\n\n")

            sb.append("[StormSwitch]\n")
            sb.append("storm_fix_applied = true\n")
            sb.append("user_custom = false\n\n")

            val settings = (if (fix.settingsMap.isNotEmpty()) fix.settingsMap else getFullSettingsMap(fix)).toMutableMap()
            val activeVendor = getDetectedGpuVendor()
            fix.vendorOverrides[activeVendor]?.let { vendorMap ->
                settings.putAll(vendorMap)
                Log.info("[GameFixDatabase] Merged ${vendorMap.size} vendor overrides for '$activeVendor' into clean GameFix")
            }
            org.yuzu.yuzu_emu.utils.StormHardwareCalibrator.sanitizeFixMapForHardware(settings)
            val sections = mutableMapOf<String, MutableMap<String, String>>()
            for ((fullKey, value) in settings) {
                if (fullKey == "Renderer\\aspect_ratio" || fullKey.endsWith("aspect_ratio") ||
                    fullKey == "Renderer\\resolution_setup" || fullKey.endsWith("resolution_setup") ||
                    fullKey == "System\\use_docked_mode" || fullKey.endsWith("use_docked_mode")) {
                    continue
                }
                val keyName = if (fullKey.contains("\\")) fullKey.substringAfterLast("\\") else fullKey
                val rawSection = if (fullKey.contains("\\")) fullKey.substringBefore("\\") else "Core"
                val sectionName = when (keyName) {
                    "airplane_mode" -> "Services"
                    "memory_layout_mode" -> "Core"
                    else -> rawSection
                }
                sections.getOrPut(sectionName) { mutableMapOf() }[keyName] = value
            }
            for ((sec, map) in sections) {
                sb.append("[$sec]\n")
                for ((k, v) in map) {
                    sb.append("$k = $v\n")
                    sb.append("$k\\use_global = false\n")
                    sb.append("$k\\default = false\n")
                }
                sb.append("\n")
            }
            if (gpuDriverLines.isNotEmpty()) {
                for (dLine in gpuDriverLines) {
                    sb.append(dLine).append("\n")
                }
                sb.append("\n")
            }
            file.writeText(sb.toString())
            Log.info("[GameFixDatabase] Clean GameFix applied for ${game.title} -> ${file.absolutePath}")
            return true
        } catch (e: Exception) {
            Log.error("[GameFixDatabase] Error writing clean GameFix: ${e.message}")
            return false
        }
    }


    fun applyFixWithCustomOverrides(game: Game): Boolean {
        val fix = getFix(game)
        activateSessionFix(game)

        try {
            val file = SettingsFile.getCustomSettingsFile(game)
            if (!file.parentFile.exists()) {
                file.parentFile.mkdirs()
            }
            if (file.exists() && file.length() > 0 && isUserCustomConfig(file)) {
                mergeFixIntoExistingConfig(file, fix)
            } else {
                applyCleanFix(game)
            }
            Log.info("[GameFixDatabase] GameFix with custom overrides applied for ${game.title} -> ${file.absolutePath}")
            return true
        } catch (e: Exception) {
            Log.error("[GameFixDatabase] Error applying hybrid GameFix: ${e.message}")
            return false
        }
    }

    fun prepareCustomLaunch(game: Game) {
        clearActiveSessionFix(game)
        markConfigAsUserCustom(game)
        Log.info("[GameFixDatabase] Custom launch prepared for ${game.title}")
    }

    fun prepareGlobalLaunch(game: Game) {
        clearActiveSessionFix(game)
        Log.info("[GameFixDatabase] Global launch prepared for ${game.title}")
    }

    fun resetAllPerGameConfigs(): Int {
        var count = 0
        try {
            cleanupAllTemporaryFixes()
            val customDirs = listOf(
                File("/sdcard/STORM SWITCH/config/custom"),
                File(DirectoryInitialization.userDirectory, "config/custom")
            )
            for (dir in customDirs) {
                if (dir.exists() && dir.isDirectory) {
                    val files = dir.listFiles { f -> f.isFile && f.name.endsWith(".ini", ignoreCase = true) }
                    files?.forEach { f ->
                        if (f.delete()) {
                            count++
                        }
                    }
                }
            }
            Log.info("[GameFixDatabase] Reset $count per-game config files to global defaults")
        } catch (e: Exception) {
            Log.error("[GameFixDatabase] Error resetting per-game configs: ${e.message}")
        }
        return count
    }

    fun applyFix(game: Game, forceOverwrite: Boolean = false): Boolean {
        return if (forceOverwrite) {
            applyCleanFix(game)
        } else {
            applyFixWithCustomOverrides(game)
        }
    }

    fun cleanupAllTemporaryFixes() {
        GameFixSessionState.cleanupAllTemporaryFixes()
    }
}
