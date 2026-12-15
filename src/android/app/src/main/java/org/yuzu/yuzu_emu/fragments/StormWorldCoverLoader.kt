// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import android.net.Uri
import android.widget.ImageView
import coil.load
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
    private val activeJobs = ConcurrentHashMap<Int, Job>()

    fun loadCoverForGame(item: StormWorldGameItem, imageView: ImageView) {
        val localGame = localGamesProvider().firstOrNull {
            it.programIdHex.equals(item.serialId, ignoreCase = true)
        }
        if (localGame != null) {
            GameIconUtils.loadGameIcon(localGame, imageView)
            return
        }
        val tid = item.serialId.uppercase(Locale.ROOT)
        val localCoverRes = when (tid) {
            "058E630A38C70000" -> R.drawable.cover_diablo_hellfire
            "9B485EB8" -> R.drawable.cover_gta_v
            "010034B00E14C000" -> R.drawable.cover_tokyo_2020
            else -> null
        }
        if (localCoverRes != null) {
            imageView.setImageResource(localCoverRes)
            return
        }

        val rawCover = when {
            item.cover.isNotBlank() && item.cover.startsWith("http") -> item.cover
            item.cover.isNotBlank() && item.cover.startsWith("/") ->
                "https://stormgamesworld.ru" + item.cover
            else -> StormWorldCatalogRepository.SWITCH_CDN_ICONS[tid]
                ?: StormWorldCatalogRepository.dynamicCoverCache[tid]
        }
        val url = rawCover?.replace(" ", "%20")
        if (!url.isNullOrBlank()) {
            imageView.load(url) {
                crossfade(true)
                placeholder(R.drawable.default_icon)
                error(R.drawable.default_icon)
            }
            return
        }

        imageView.setImageResource(R.drawable.default_icon)
        val isHomebrew = item.finalTitle.contains("Homebrew", ignoreCase = true) ||
            item.title.contains("Homebrew", ignoreCase = true)
        if (isHomebrew) {
            return
        }

        val gameId = item.id
        imageView.tag = gameId
        val imageViewRef = WeakReference(imageView)

        val job = scope.launch(Dispatchers.IO) {
            try {
                var foundImgUrl: String? = null
                // 1. Strict priority: search by exact Title ID on Nintendo eShop
                if (tid.length == 16) {
                    val searchByTidUrl =
                        "https://search.nintendo-europe.com/en/select?q=*&fq=application_id_s:${tid.lowercase(Locale.ROOT)}&wt=json"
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

                val resolvedUrl = foundImgUrl
                if (!resolvedUrl.isNullOrEmpty() && resolvedUrl.startsWith("http")) {
                    if (tid.isNotEmpty()) {
                        StormWorldCatalogRepository.dynamicCoverCache[tid] = resolvedUrl
                    }
                    withContext(Dispatchers.Main) {
                        val targetView = imageViewRef.get() ?: return@withContext
                        if (targetView.isAttachedToWindow && targetView.tag == gameId) {
                            targetView.load(resolvedUrl) {
                                crossfade(true)
                                placeholder(R.drawable.default_icon)
                                error(R.drawable.default_icon)
                            }
                        }
                    }
                }
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormWorldCoverLoader] ${err.message ?: "error"}")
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
