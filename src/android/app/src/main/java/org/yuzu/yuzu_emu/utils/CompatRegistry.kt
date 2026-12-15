// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import org.json.JSONObject
import org.yuzu.yuzu_emu.StormApplication
import java.util.Locale

/**
 * Data-driven compatibility quirk registry loaded from assets/compat_registry.json
 * (synced from src/common/compat_registry.json by tools/generate_compat_registry.py).
 */
object CompatRegistry {
    data class Profile(
        val baseTitleId: String,
        val name: String,
        val platform: String,
        val quirks: Set<String>,
        val turnipDebugHints: List<String>,
        val iniSanitizeGroup: String?,
        val deleteStaleIni: Boolean
    )

    @Volatile
    private var cachedProfiles: Map<String, Profile>? = null
    private val loadLock = Any()

    fun normalizeBaseTitleId(rawId: String): String {
        var clean = rawId.trim().uppercase(Locale.ROOT)
        if (clean.startsWith("0X")) {
            clean = clean.substring(2)
        }
        if (clean.length < 13) {
            return clean
        }
        val prefix13 = clean.substring(0, 13)
        if (!prefix13.all { it in '0'..'9' || it in 'A'..'F' }) {
            return clean
        }
        val parsed = (prefix13 + "000").toULongOrNull(16) ?: return clean
        val masked = parsed and 0x1FFFUL.inv()
        return masked.toString(16).uppercase(Locale.ROOT).padStart(16, '0')
    }

    private fun loadProfiles(): Map<String, Profile> {
        cachedProfiles?.let { return it }
        synchronized(loadLock) {
            cachedProfiles?.let { return it }
            val result = HashMap<String, Profile>()
            try {
                val jsonText = StormApplication.appContext.assets
                    .open("compat_registry.json")
                    .bufferedReader(Charsets.UTF_8)
                    .use { it.readText() }
                val root = JSONObject(jsonText)
                val profilesArray = root.optJSONArray("profiles")
                if (profilesArray != null) {
                    for (i in 0 until profilesArray.length()) {
                        val obj = profilesArray.optJSONObject(i) ?: continue
                        val primaryTid = normalizeBaseTitleId(obj.optString("title_id", ""))
                        if (primaryTid.length != 16) continue
                        val name = obj.optString("name", "")
                        val platform = obj.optString("platform", "switch1")

                        val quirks = HashSet<String>()
                        val qArr = obj.optJSONArray("quirks")
                        if (qArr != null) {
                            for (j in 0 until qArr.length()) {
                                val q = qArr.optString(j, "")
                                if (q.isNotEmpty()) quirks.add(q)
                            }
                        }

                        val hints = ArrayList<String>()
                        val hArr = obj.optJSONArray("turnip_debug_hints")
                        if (hArr != null) {
                            for (j in 0 until hArr.length()) {
                                val h = hArr.optString(j, "")
                                if (h.isNotEmpty()) hints.add(h)
                            }
                        }

                        val iniGroup = if (obj.has("ini_sanitize_group") && !obj.isNull("ini_sanitize_group")) {
                            obj.optString("ini_sanitize_group", "").ifEmpty { null }
                        } else {
                            null
                        }
                        val deleteStale = obj.optBoolean("delete_stale_ini", false)

                        val allTids = ArrayList<String>()
                        allTids.add(primaryTid)
                        val altArr = obj.optJSONArray("alt_title_ids")
                        if (altArr != null) {
                            for (j in 0 until altArr.length()) {
                                val alt = normalizeBaseTitleId(altArr.optString(j, ""))
                                if (alt.length == 16) allTids.add(alt)
                            }
                        }

                        for (tid in allTids) {
                            result[tid] = Profile(
                                baseTitleId = tid,
                                name = name,
                                platform = platform,
                                quirks = quirks,
                                turnipDebugHints = hints,
                                iniSanitizeGroup = iniGroup,
                                deleteStaleIni = deleteStale
                            )
                        }
                    }
                }
            } catch (e: Exception) {
                Log.error("[CompatRegistry] Failed to load assets/compat_registry.json: ${e.message}")
            }
            cachedProfiles = result
            return result
        }
    }

    fun getProfile(programIdHex: String): Profile? {
        val baseId = normalizeBaseTitleId(programIdHex)
        if (baseId.length != 16) return null
        return loadProfiles()[baseId]
    }

    fun hasQuirk(programIdHex: String, quirk: String): Boolean {
        return getProfile(programIdHex)?.quirks?.contains(quirk) == true
    }

    fun getTurnipDebugHints(programIdHex: String): List<String> {
        return getProfile(programIdHex)?.turnipDebugHints ?: emptyList()
    }

    fun getIniSanitizeGroup(programIdHex: String): String? {
        return getProfile(programIdHex)?.iniSanitizeGroup
    }

    fun getStaleDeleteTargetIdsLowercase(): Set<String> {
        return loadProfiles().values
            .asSequence()
            .filter { it.deleteStaleIni }
            .map { it.baseTitleId.lowercase(Locale.ROOT) }
            .toSet()
    }

    fun getIniSanitizePrefixesLowercase(group: String): Set<String> {
        return loadProfiles().values
            .asSequence()
            .filter { it.iniSanitizeGroup == group }
            .map { it.baseTitleId.substring(0, 13).lowercase(Locale.ROOT) }
            .toSet()
    }
}
