// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import android.net.Uri
import android.widget.ImageView
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import okhttp3.Request
import org.json.JSONObject
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.model.Game
import org.yuzu.yuzu_emu.utils.GameIconUtils
import java.lang.ref.WeakReference
import java.util.Locale
import java.util.concurrent.ConcurrentHashMap

/**
 * B-08: Lifecycle-bound cover loader for StormGamesWorldDialogFragment.
 * Uses WeakReference<ImageView> and tracks active lookup jobs so recycled
 * RecyclerView items or destroyed Fragments never leak views or activities.
 */
internal class StormWorldCoverLoader(
    private val scope: CoroutineScope,
    private val localGamesProvider: () -> List<Game>
) {
    companion object {
        private val activeLoaders = java.util.Collections.synchronizedSet(
            java.util.Collections.newSetFromMap(java.util.WeakHashMap<StormWorldCoverLoader, Boolean>())
        )

        fun clearCoverCache() {
            runCatching { StormWorldCatalogRepository.dynamicCoverCache.clear() }
            runCatching { GameIconUtils.clearMemoryCache() }
            val snapshot = synchronized(activeLoaders) { activeLoaders.toList() }
            for (loader in snapshot) {
                runCatching { loader.cancelAll() }
            }
        }
    }

    init {
        activeLoaders.add(this)
    }

    private val activeJobs = ConcurrentHashMap<Int, Job>()

    private fun normalizeTid(raw: String): String {
        val trimmed = raw.trim()
            .removePrefix("0x")
            .removePrefix("0X")
            .uppercase(Locale.ROOT)
        val parsed = trimmed.toULongOrNull(16)
        return if (parsed != null && parsed != 0uL) {
            String.format(Locale.ROOT, "%016X", parsed.toLong())
        } else {
            trimmed
        }
    }

    private fun baseTid(tid: String): String {
        val parsed = tid.toULongOrNull(16) ?: return tid
        if (parsed == 0uL) return tid
        val base = parsed and 0xFFFFFFFFFFFFE000uL
        return String.format(Locale.ROOT, "%016X", base.toLong())
    }

    private fun normalizeTitle(raw: String): String {
        return raw
            .replace(Regex("""\([^\)]*\)"""), " ")
            .replace(Regex("""\[[^\]]*\]"""), " ")
            .replace(Regex("""\{[^\}]*\}"""), " ")
            .replace("MOD", " ", ignoreCase = true)
            .replace(Regex("""[^\p{L}\p{N}]+"""), " ")
            .trim()
            .lowercase(Locale.ROOT)
    }

    private fun encodeUrlSafe(raw: String): String {
        val trimmed = raw.trim()
        if (trimmed.isEmpty()) return ""
        return if (trimmed.startsWith("/")) {
            "https://stormgamesworld.ru" + Uri.encode(trimmed, "/:@-._~")
        } else {
            Uri.encode(trimmed, "/:@-._~?=&")
        }
    }

    fun loadCoverForGame(item: StormWorldGameItem, imageView: ImageView) {
        val tid = normalizeTid(item.serialId)
        val itemBaseTid = baseTid(tid)
        val normalizedItemTitle = normalizeTitle(item.title.ifBlank { item.finalTitle })

        val localGames = localGamesProvider()
        val localGame = localGames.firstOrNull { g ->
            val gTid = normalizeTid(g.programIdHex)
            gTid.isNotEmpty() && gTid != "0" && (gTid == tid || baseTid(gTid) == itemBaseTid)
        } ?: if (normalizedItemTitle.length >= 3) {
            localGames.firstOrNull { g ->
                val gTitle = normalizeTitle(g.title)
                gTitle.isNotEmpty() && (gTitle == normalizedItemTitle ||
                    gTitle.contains(normalizedItemTitle) ||
                    normalizedItemTitle.contains(gTitle))
            }
        } else {
            null
        }

        if (localGame != null) {
            GameIconUtils.loadGameIcon(localGame, imageView)
            return
        }

        val localCoverRes = when (tid) {
            "058E630A38C70000" -> R.drawable.cover_diablo_hellfire
            "000000009B485EB8", "9B485EB8" -> R.drawable.cover_gta_v
            "010034B00E14C000" -> R.drawable.cover_tokyo_2020
            else -> null
        }
        if (localCoverRes != null) {
            imageView.setImageResource(localCoverRes)
            return
        }

        val gameId = item.id
        imageView.tag = gameId

        val isHomebrew = item.finalTitle.contains("Homebrew", ignoreCase = true) ||
            item.title.contains("Homebrew", ignoreCase = true)

        val candidates = linkedSetOf<String>()
        if (item.cover.isNotBlank()) {
            val encodedSgw = encodeUrlSafe(item.cover)
            if (encodedSgw.startsWith("http")) {
                candidates.add(encodedSgw)
            }
        }
        StormWorldCatalogRepository.SWITCH_CDN_ICONS[tid]?.let { candidates.add(encodeUrlSafe(it)) }
        StormWorldCatalogRepository.SWITCH_CDN_ICONS[itemBaseTid]?.let { candidates.add(encodeUrlSafe(it)) }
        StormWorldCatalogRepository.dynamicCoverCache[tid]?.let { candidates.add(encodeUrlSafe(it)) }
        StormWorldCatalogRepository.dynamicCoverCache[itemBaseTid]?.let { candidates.add(encodeUrlSafe(it)) }

        if (itemBaseTid.length == 16 && !isHomebrew) {
            candidates.add("https://tinfoil.media/repo/db/icons/${itemBaseTid}.jpg")
            candidates.add("https://art.gametdb.com/switch/coverM/US/${itemBaseTid}.jpg")
        }

        val candidateList = candidates.filter { it.startsWith("http") }
        if (candidateList.isNotEmpty()) {
            GameIconUtils.loadRemoteCoverChain(
                urls = candidateList,
                imageView = imageView,
                expectedTag = gameId,
                onExhausted = {
                    if (!isHomebrew) {
                        launchNintendoEuropeFallback(item, tid, itemBaseTid, imageView)
                    }
                }
            )
            return
        }

        imageView.setImageResource(R.drawable.default_icon)
        if (!isHomebrew) {
            launchNintendoEuropeFallback(item, tid, itemBaseTid, imageView)
        }
    }

    private fun launchNintendoEuropeFallback(
        item: StormWorldGameItem,
        tid: String,
        itemBaseTid: String,
        imageView: ImageView
    ) {
        val gameId = item.id
        val imageViewRef = WeakReference(imageView)

        val job = scope.launch(Dispatchers.IO) {
            try {
                var foundImgUrl: String? = null
                // 1. Search by exact Title ID / base TID on Nintendo eShop
                val searchTids = listOf(tid, itemBaseTid).distinct().filter { it.length == 16 }
                for (qTid in searchTids) {
                    if (!foundImgUrl.isNullOrEmpty()) break
                    val searchByTidUrl =
                        "https://search.nintendo-europe.com/en/select?q=*&fq=application_id_s:${qTid.lowercase(Locale.ROOT)}&wt=json"
                    val req = Request.Builder()
                        .url(searchByTidUrl)
                        .header("User-Agent", "Mozilla/5.0")
                        .build()
                    StormWorldCatalogRepository.sharedHttpClient.newCall(req).execute().use { resp ->
                        val body = resp.body?.string().orEmpty()
                        if (body.isNotEmpty()) {
                            val json = JSONObject(org.json.JSONTokener(body))
                            val docs = json.optJSONObject("response")?.optJSONArray("docs")
                            if (docs != null && docs.length() > 0) {
                                val doc = docs.getJSONObject(0)
                                foundImgUrl = doc.optString("image_url_sq_s").ifEmpty {
                                    doc.optString("image_url").ifEmpty {
                                        doc.optString("image_url_h2x1_s")
                                    }
                                }
                            }
                        }
                    }
                }

                // 2. Fallback: search by clean title with strict title verification
                if (foundImgUrl.isNullOrEmpty()) {
                    val cleanTitle = (item.title.ifEmpty { item.finalTitle })
                        .replace(Regex("""\([^\)]*\)"""), "")
                        .replace(Regex("""\[[^\]]*\]"""), "")
                        .replace(Regex("""\{[^\}]*\}"""), "")
                        .replace("MOD", "", ignoreCase = true)
                        .trim()
                    if (cleanTitle.length >= 3) {
                        val searchByTitleUrl =
                            "https://search.nintendo-europe.com/en/select?q=${Uri.encode(cleanTitle)}&fq=type:GAME&rows=3&wt=json"
                        val req = Request.Builder()
                            .url(searchByTitleUrl)
                            .header("User-Agent", "Mozilla/5.0")
                            .build()
                        StormWorldCatalogRepository.sharedHttpClient.newCall(req).execute().use { resp ->
                            val body = resp.body?.string().orEmpty()
                            if (body.isNotEmpty()) {
                                val json = JSONObject(org.json.JSONTokener(body))
                                val docs = json.optJSONObject("response")?.optJSONArray("docs")
                                if (docs != null) {
                                    for (dIdx in 0 until docs.length()) {
                                        val doc = docs.getJSONObject(dIdx)
                                        val docTitle = doc.optString("title", "")
                                        val match = docTitle.contains(cleanTitle, ignoreCase = true) ||
                                            cleanTitle.contains(docTitle, ignoreCase = true)
                                        if (match) {
                                            foundImgUrl = doc.optString("image_url_sq_s").ifEmpty {
                                                doc.optString("image_url").ifEmpty {
                                                    doc.optString("image_url_h2x1_s")
                                                }
                                            }
                                            if (!foundImgUrl.isNullOrEmpty()) break
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                val resolvedUrl = foundImgUrl?.let { encodeUrlSafe(it) }
                if (!resolvedUrl.isNullOrEmpty() && resolvedUrl.startsWith("http")) {
                    if (tid.isNotEmpty()) {
                        StormWorldCatalogRepository.dynamicCoverCache[tid] = resolvedUrl
                    }
                    withContext(Dispatchers.Main) {
                        val targetView = imageViewRef.get() ?: return@withContext
                        if (targetView.isAttachedToWindow && targetView.tag == gameId) {
                            GameIconUtils.loadRemoteCoverChain(
                                urls = listOf(resolvedUrl),
                                imageView = targetView,
                                expectedTag = gameId
                            )
                        }
                    }
                }
            } catch (err: Exception) {
                org.yuzu.yuzu_emu.utils.Log.warning("[StormWorldCoverLoader] ${err.message ?: "error"}")
            } finally {
                activeJobs.remove(gameId)
            }
        }
        activeJobs.put(gameId, job)?.cancel()
    }

    fun cancelAll() {
        for (job in activeJobs.values) {
            job.cancel()
        }
        activeJobs.clear()
    }
}
