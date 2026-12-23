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
        val normTitle = normalizeRuTagInTitle(title)
        val normFinal = normalizeRuTagInTitle(finalTitle)
        val normLangs = normalizeTextLangs(textLangs, normTitle, normFinal)
        val obj = JSONObject()
        obj.put("id", id)
        obj.put("title", normTitle)
        obj.put("finalTitle", normFinal)
        obj.put("version", version)
        obj.put("internalVersion", internalVersion)
        obj.put("serialId", serialId)
        obj.put("size", size)
        obj.put("cover", cover)
        obj.put("fileExists", fileExists)
        obj.put("hasFile", hasFile)
        obj.put("regions", JSONArray(regions))
        obj.put("textLangs", JSONArray(normLangs))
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

        private val BRACKET_ANY_REGEX = Regex("""\[([^\]\r\n]+)\]""")
        private val MOD_START_REGEX = Regex("""^mod\b""", RegexOption.IGNORE_CASE)
        private val MOD_WORD_REGEX = Regex("""\bmod\b""", RegexOption.IGNORE_CASE)
        private val MOD_EXACT_REGEX = Regex("""^mod$""", RegexOption.IGNORE_CASE)
        private val MOD_PREFIX_REGEX = Regex("""^mod(?:\s*-\s*|\s+)(.+)$""", RegexOption.IGNORE_CASE)
        private val RU_WORD_REGEX = Regex("""\bru\b""", RegexOption.IGNORE_CASE)
        private val RU_OR_RUS_WORD_REGEX = Regex("""\b(?:ru|rus)\b""", RegexOption.IGNORE_CASE)
        private val ENG_WORD_REGEX = Regex("""\beng\b""", RegexOption.IGNORE_CASE)
        private val M_PREFIX_REGEX = Regex("""\bm\.\s*(?=(?:RUS|ENG)\b)""", RegexOption.IGNORE_CASE)
        private val OFFICIAL_LANG_TAG_REGEX = Regex("""^(?:ru|rus|en|eng)$""", RegexOption.IGNORE_CASE)
        private val DASH_SPACING_REGEX = Regex("""\s*-\s*""")
        private val MULTI_SPACE_REGEX = Regex("""\s+""")
        private val LANG_FILTER_RUS_REGEX = Regex("""\b(?:ru|rus|russian)\b""", RegexOption.IGNORE_CASE)
        private val TITLE_FILTER_RUS_REGEX = Regex(
            """\[\s*ru(?:s)?\s*\]|\(\s*ru(?:s)?\s*\)|\bmod\s*-\s*(?:m\.\s*)?ru(?:s)?\b|рус|русификатор|озвучка""",
            RegexOption.IGNORE_CASE
        )
        private val LANG_FILTER_ENG_REGEX = Regex("""\b(?:en|eng|english)\b""", RegexOption.IGNORE_CASE)
        private val TITLE_FILTER_ENG_REGEX = Regex(
            """\[\s*en(?:g)?\s*\]|\(\s*en(?:g)?\s*\)|\benglish\b""",
            RegexOption.IGNORE_CASE
        )
        private val MOD_FILTER_REGEX = Regex("""\bmod\b|русификатор|озвучка""", RegexOption.IGNORE_CASE)

        fun normalizeDashesAscii(str: String): String =
            str.replace('\u2012', '-')
                .replace('\u2013', '-')
                .replace('\u2014', '-')
                .replace('\u2015', '-')
                .replace('\uA789', '-')

        fun normalizeRuTagInTitle(input: String): String {
            if (input.isEmpty()) return input
            return BRACKET_ANY_REGEX.replace(input) { m ->
                val innerTrim = m.groupValues[1].trim()
                when {
                    innerTrim.equals("RU", ignoreCase = true) -> "[RUS]"
                    MOD_WORD_REGEX.containsMatchIn(innerTrim) -> {
                        val inner = normalizeDashesAscii(innerTrim)
                            .replace(DASH_SPACING_REGEX, " - ")
                            .replace(MULTI_SPACE_REGEX, " ")
                            .replace(RU_WORD_REGEX, "RUS")
                            .trim()
                        "[$inner]"
                    }
                    else -> m.value
                }
            }
        }

        fun cleanModLangTag(raw: String): String {
            var s = normalizeDashesAscii(raw).trim()
            while (s.startsWith("[") && s.endsWith("]") && s.length >= 2) {
                s = s.substring(1, s.length - 1).trim()
            }
            s = s.replace("[", "").replace("]", "").replace(MULTI_SPACE_REGEX, " ").trim()
            if (s.isEmpty()) return ""
            if (MOD_EXACT_REGEX.matches(s)) return "MOD"
            val prefixMatch = MOD_PREFIX_REGEX.matchEntire(s)
            if (prefixMatch != null) {
                val body = prefixMatch.groupValues[1].trim()
                    .replace(DASH_SPACING_REGEX, " - ")
                    .replace(RU_OR_RUS_WORD_REGEX, "RUS")
                    .replace(ENG_WORD_REGEX, "ENG")
                    .replace(M_PREFIX_REGEX, "M. ")
                    .replace(MULTI_SPACE_REGEX, " ")
                    .trim()
                return if (body.isEmpty()) "MOD" else "MOD - $body"
            }
            if (MOD_WORD_REGEX.containsMatchIn(s) && s.contains("-")) {
                return s.replace(MOD_WORD_REGEX, "MOD")
                    .replace(DASH_SPACING_REGEX, " - ")
                    .replace(RU_OR_RUS_WORD_REGEX, "RUS")
                    .replace(ENG_WORD_REGEX, "ENG")
                    .replace(M_PREFIX_REGEX, "M. ")
                    .replace(MULTI_SPACE_REGEX, " ")
                    .trim()
            }
            return ""
        }

        fun isModLanguageTag(raw: String): Boolean = cleanModLangTag(raw).isNotEmpty()

        fun normalizeLanguageToken(raw: String): String {
            var s = normalizeDashesAscii(raw).trim()
            while (s.startsWith("[") && s.endsWith("]") && s.length >= 2) {
                s = s.substring(1, s.length - 1).trim()
            }
            s = s.replace("[", "").replace("]", "").replace(MULTI_SPACE_REGEX, " ").trim()
            if (s.isEmpty()) return ""
            val modClean = cleanModLangTag(s)
            if (modClean.isNotEmpty()) return modClean
            val upper = s.uppercase(Locale.ROOT)
            return when {
                upper == "RU" || upper == "RUS" -> "RUS"
                upper == "EN" || upper == "ENG" -> "ENG"
                upper == "MULTI" -> "Multi"
                s.length in 2..3 && s.all { it in 'a'..'z' || it in 'A'..'Z' } -> upper
                else -> s
            }
        }

        fun normalizeTextLangs(
            rawLangs: List<String>,
            title: String = "",
            finalTitle: String = "",
            fileName: String = ""
        ): List<String> {
            val officialLangs = mutableListOf<String>()
            val modLangs = mutableListOf<String>()
            var hasOfficialRus = false

            fun addToken(candidate: String) {
                val norm = normalizeLanguageToken(candidate)
                if (norm.isEmpty()) return
                if (isModLanguageTag(norm)) {
                    if (modLangs.none { it.equals(norm, ignoreCase = true) }) {
                        modLangs.add(norm)
                    }
                    return
                }
                if (norm.equals("RUS", ignoreCase = true)) {
                    hasOfficialRus = true
                }
                if (officialLangs.none { it.equals(norm, ignoreCase = true) }) {
                    officialLangs.add(norm)
                }
            }

            fun addStructuredSegment(seg: String, strictOfficialOnly: Boolean) {
                val trimmed = normalizeDashesAscii(seg).trim()
                if (trimmed.isEmpty()) return
                if (MOD_START_REGEX.containsMatchIn(trimmed)) {
                    addToken(trimmed)
                    return
                }
                if (trimmed.contains("+")) {
                    val parts = trimmed.split("+")
                    for (i in parts.indices) {
                        val p = parts[i].trim()
                        if (p.isEmpty()) continue
                        if (MOD_START_REGEX.containsMatchIn(p)) {
                            addToken(parts.subList(i, parts.size).joinToString(" + ") { it.trim() })
                            break
                        }
                        if (!strictOfficialOnly || OFFICIAL_LANG_TAG_REGEX.matches(p)) {
                            addToken(p)
                        }
                    }
                    return
                }
                if (!strictOfficialOnly || OFFICIAL_LANG_TAG_REGEX.matches(trimmed)) {
                    addToken(trimmed)
                }
            }

            for (raw in rawLangs) {
                val entry = raw.trim()
                if (entry.isEmpty()) continue
                if (entry.contains("[") && entry.contains("]")) {
                    var lastPos = 0
                    for (m in BRACKET_ANY_REGEX.findAll(entry)) {
                        val outside = entry.substring(lastPos, m.range.first)
                        outside.split(",").forEach { part ->
                            if (part.isNotBlank()) addStructuredSegment(part, false)
                        }
                        addStructuredSegment(m.groupValues[1], false)
                        lastPos = m.range.last + 1
                    }
                    val tail = entry.substring(lastPos)
                    tail.split(",").forEach { part ->
                        if (part.isNotBlank()) addStructuredSegment(part, false)
                    }
                } else if (entry.contains(",") && !MOD_START_REGEX.containsMatchIn(entry)) {
                    entry.split(",").forEach { part ->
                        if (part.isNotBlank()) addStructuredSegment(part, false)
                    }
                } else {
                    addStructuredSegment(entry, false)
                }
            }

            for (src in listOf(finalTitle, title, fileName)) {
                if (src.isEmpty()) continue
                for (m in BRACKET_ANY_REGEX.findAll(src)) {
                    addStructuredSegment(m.groupValues[1], true)
                }
            }

            val out = mutableListOf<String>()
            if (hasOfficialRus) {
                out.add("RUS")
                out.add("ENG")
                for (l in officialLangs) {
                    if (!l.equals("RUS", ignoreCase = true) && !l.equals("ENG", ignoreCase = true)) {
                        out.add(l)
                    }
                }
            } else {
                out.addAll(officialLangs)
            }
            for (m in modLangs) {
                if (out.none { it.equals(m, ignoreCase = true) }) {
                    out.add(m)
                }
            }
            return out
        }

        fun matchesRusFilter(
            textLangs: List<String>,
            title: String,
            finalTitle: String,
            description: String = ""
        ): Boolean {
            if (textLangs.any { LANG_FILTER_RUS_REGEX.containsMatchIn(it) || it.contains("рус", ignoreCase = true) }) {
                return true
            }
            if (TITLE_FILTER_RUS_REGEX.containsMatchIn(title) || TITLE_FILTER_RUS_REGEX.containsMatchIn(finalTitle)) {
                return true
            }
            val descLower = description.lowercase(Locale.ROOT)
            return descLower.contains("рус") || descLower.contains("русификатор") || descLower.contains("озвучка")
        }

        fun matchesEngFilter(
            textLangs: List<String>,
            title: String,
            finalTitle: String,
            regions: List<String> = emptyList()
        ): Boolean {
            if (textLangs.any { LANG_FILTER_ENG_REGEX.containsMatchIn(it) }) return true
            if (TITLE_FILTER_ENG_REGEX.containsMatchIn(title) || TITLE_FILTER_ENG_REGEX.containsMatchIn(finalTitle)) {
                return true
            }
            return regions.any { r ->
                val reg = r.uppercase(Locale.ROOT)
                reg == "US" || reg == "USA" || reg == "EUR"
            }
        }

        fun matchesModFilter(
            textLangs: List<String>,
            title: String,
            finalTitle: String,
            modCount: Int = 0
        ): Boolean {
            if (modCount > 0) return true
            if (textLangs.any { MOD_FILTER_REGEX.containsMatchIn(it) }) return true
            return MOD_FILTER_REGEX.containsMatchIn(title) || MOD_FILTER_REGEX.containsMatchIn(finalTitle)
        }

        fun matchesLanguageSearch(textLangs: List<String>, query: String): Boolean {
            var q = normalizeDashesAscii(query).trim().lowercase(Locale.ROOT)
            if (q.isEmpty()) return false
            while (q.startsWith("[") && q.endsWith("]") && q.length >= 2) {
                q = q.substring(1, q.length - 1).trim()
            }
            if (q == "ru") q = "rus"
            else if (q == "en") q = "eng"
            return textLangs.any { normalizeDashesAscii(it).lowercase(Locale.ROOT).contains(q) }
        }

        fun fromJson(obj: JSONObject): StormWorldGameItem {
            val regList = mutableListOf<String>()
            val regArr = obj.optJSONArray("regions")
            if (regArr != null) {
                for (r in 0 until regArr.length()) regList.add(regArr.optString(r))
            }
            val rawLangList = mutableListOf<String>()
            val langArr = obj.optJSONArray("textLangs")
            if (langArr != null) {
                for (l in 0 until langArr.length()) rawLangList.add(sanitizeEncoding(langArr.optString(l)))
            }
            val rawTitle = normalizeRuTagInTitle(sanitizeEncoding(obj.optString("title")))
            val finalTitle = normalizeRuTagInTitle(sanitizeEncoding(obj.optString("finalTitle")))
            val fileName = obj.optString("fileName").trim()
            val langList = normalizeTextLangs(rawLangList, rawTitle, finalTitle, fileName)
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
            if (modCount == 0 && matchesModFilter(langList, rawTitle, finalTitle, 0)) modCount = 1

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
