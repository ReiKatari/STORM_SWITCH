// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import org.json.JSONArray
import org.json.JSONObject
import java.util.Locale

data class StormWorldDlcItem(
    val id: String,
    val name: String,
    val description: String = ""
)

data class StormWorldGameItem(
    val id: Int,
    val title: String,
    val finalTitle: String,
    val version: String,
    val internalVersion: String,
    val serialId: String,
    val size: String,
    val cover: String,
    val fileExists: Boolean,
    val hasFile: Boolean,
    val regions: List<String>,
    val textLangs: List<String>,
    var description: String = "",
    var fileSizeBytes: Long = 0L,
    var realExtension: String = ".nsp",
    var extensionVerified: Boolean = false,
    var isDownloaded: Boolean = false,
    var dlcCount: Int = 0,
    var modCount: Int = 0,
    var isRecommended: Boolean = false,
    val dlcs: MutableList<StormWorldDlcItem> = mutableListOf(),
    val platformName: String = "Nintendo Switch"
) {
    val isSwitch2: Boolean
        get() = platformName.equals("Nintendo Switch 2", ignoreCase = true) ||
                serialId.trim().startsWith("0400", ignoreCase = true)
    val extensionClean: String
        get() = realExtension.removePrefix(".").trim().uppercase(Locale.ROOT).ifEmpty { "NSP" }

    val rawGameId: Int
        get() = if (id >= 10000000) id % 10000000 else if (id < 0) -id else id

    val catalogKey: String
        get() = "${rawGameId}_$extensionClean"

    fun toJson(): JSONObject {
        val obj = JSONObject()
        obj.put("id", id)
        obj.put("title", title)
        obj.put("finalTitle", finalTitle)
        obj.put("version", version)
        obj.put("internalVersion", internalVersion)
        obj.put("serialId", serialId)
        obj.put("size", size)
        obj.put("cover", cover)
        obj.put("fileExists", fileExists)
        obj.put("hasFile", hasFile)
        obj.put("regions", JSONArray(regions))
        obj.put("textLangs", JSONArray(textLangs))
        obj.put("description", description)
        obj.put("fileSizeBytes", fileSizeBytes)
        obj.put("realExtension", realExtension)
        obj.put("extensionVerified", extensionVerified)
        obj.put("dlcCount", dlcCount)
        obj.put("modCount", modCount)
        obj.put("isRecommended", isRecommended)
        obj.put("platformName", platformName)
        return obj
    }

    companion object {
        fun sanitizeEncoding(str: String): String {
            if (str.isEmpty()) return str
            if (!str.contains('Р') && !str.contains('С') && !str.contains('р') && !str.contains("вЂ")) return str
            return try {
                val cp1251 = java.nio.charset.Charset.forName("windows-1251")
                val bytes = str.toByteArray(cp1251)
                val decoded = String(bytes, java.nio.charset.StandardCharsets.UTF_8)
                if (decoded.contains('\uFFFD')) str else decoded
            } catch (_: Exception) {
                str
            }
        }

        private val TITLE_INFO_REGEX = Regex("""\(([0-9][0-9A-Za-z._-]*)\s*-\s*([0-9]{4,})\s*-\s*([0-9A-Fa-f]{16})\)""")
        private val TITLE_INFO_FALLBACK_REGEX = Regex("""\(([0-9][0-9A-Za-z._-]*)\s*-\s*([0-9A-Fa-f]{16})\)""")
        private val MOD_COUNT_REGEX = Regex("""(?:[+(\[{\s]|^)(\d+)m(?:[+)\]}\s]|$)""", RegexOption.IGNORE_CASE)
        private val RUS_MOD_REGEX = Regex("""(?:\bmod\b)|(?:\bмод\b)|русификатор|озвучка""", RegexOption.IGNORE_CASE)
        private val DLC_COUNT_REGEX = Regex("""(?:[+(\[{\s]|^)(\d+)d(?:[+)\]}\s]|$)""", RegexOption.IGNORE_CASE)

        fun extractModCount(str: String): Int {
            return try {
                val m = MOD_COUNT_REGEX.find(str)
                m?.groupValues?.get(1)?.toIntOrNull() ?: if (RUS_MOD_REGEX.containsMatchIn(str)) 1 else 0
            } catch (_: Exception) {
                0
            }
        }

        fun extractDlcCount(str: String): Int {
            return try {
                val m = DLC_COUNT_REGEX.find(str)
                m?.groupValues?.get(1)?.toIntOrNull() ?: if (str.contains("dlc", ignoreCase = true)) 1 else 0
            } catch (_: Exception) {
                0
            }
        }

        fun fromJson(obj: JSONObject): StormWorldGameItem {
            val regList = mutableListOf<String>()
            val regArr = obj.optJSONArray("regions")
            if (regArr != null) {
                for (r in 0 until regArr.length()) regList.add(regArr.optString(r))
            }
            val langList = mutableListOf<String>()
            val langArr = obj.optJSONArray("textLangs")
            if (langArr != null) {
                for (l in 0 until langArr.length()) langList.add(sanitizeEncoding(langArr.optString(l)))
            }
            val rawTitle = sanitizeEncoding(obj.optString("title"))
            val finalTitle = sanitizeEncoding(obj.optString("finalTitle"))
            var version = obj.optString("version").trim().removePrefix("v").removePrefix("V").removePrefix("v.").removePrefix("V.").trim()
            var internalVersion = obj.optString("internalVersion")
            var serialId = obj.optString("serialId")
            var dlcCount = obj.optInt("dlcCount")
            var modCount = obj.optInt("modCount")

            val titleToSearch = if (finalTitle.isNotEmpty()) finalTitle else rawTitle
            val match = TITLE_INFO_REGEX.find(titleToSearch) ?: TITLE_INFO_REGEX.find(rawTitle)
            if (match != null) {
                val gVer = match.groupValues[1].trim()
                val gIntVer = match.groupValues[2].trim()
                val gSerial = match.groupValues[3].trim()
                if (version.isEmpty() || version == "1.0.0") version = gVer
                if (internalVersion.isEmpty() || internalVersion == "0") internalVersion = gIntVer
                if (serialId.isEmpty() || serialId == "-" || serialId == "-") serialId = gSerial
            } else {
                val fallbackMatch = TITLE_INFO_FALLBACK_REGEX.find(titleToSearch) ?: TITLE_INFO_FALLBACK_REGEX.find(rawTitle)
                if (fallbackMatch != null) {
                    val gVer = fallbackMatch.groupValues[1].trim()
                    val gSerial = fallbackMatch.groupValues[2].trim()
                    if (version.isEmpty() || version == "1.0.0") version = gVer
                    if (serialId.isEmpty() || serialId == "-" || serialId == "-") serialId = gSerial
                }
            }

            val lowerSearch = titleToSearch.lowercase(Locale.ROOT)
            if (dlcCount == 0) dlcCount = extractDlcCount(lowerSearch)
            if (modCount == 0) modCount = extractModCount(lowerSearch)

            return StormWorldGameItem(
                id = obj.optInt("id"),
                title = rawTitle,
                finalTitle = finalTitle,
                version = version,
                internalVersion = internalVersion,
                serialId = serialId,
                size = obj.optString("size"),
                cover = obj.optString("cover"),
                fileExists = obj.optBoolean("fileExists", true),
                hasFile = obj.optBoolean("hasFile", true),
                regions = regList,
                textLangs = langList,
                description = let {
                    val d = sanitizeEncoding(obj.optString("description"))
                    if (d == "null" || d.isBlank()) "" else d
                },
                fileSizeBytes = obj.optLong("fileSizeBytes"),
                realExtension = obj.optString("realExtension", ".nsp"),
                extensionVerified = obj.optBoolean("extensionVerified", false),
                dlcCount = dlcCount,
                modCount = modCount,
                isRecommended = obj.optBoolean("isRecommended", false),
                platformName = obj.optString("platformName", "").ifBlank {
                    if (serialId.trim().startsWith("0400", ignoreCase = true)) "Nintendo Switch 2" else "Nintendo Switch"
                }
            )
        }
    }
}
