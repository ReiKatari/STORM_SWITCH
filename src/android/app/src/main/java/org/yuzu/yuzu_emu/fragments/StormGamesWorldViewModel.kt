// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import androidx.lifecycle.ViewModel
import java.util.Locale

/**
 * B-08: Holds catalog list, filter, sort, pagination, and selection state for
 * StormGamesWorldDialogFragment across configuration changes, decoupled from View references.
 */
class StormGamesWorldViewModel : ViewModel() {
    val allGames = mutableListOf<StormWorldGameItem>()
    val filteredAndSortedGames = mutableListOf<StormWorldGameItem>()
    val pagedGames = mutableListOf<StormWorldGameItem>()

    var currentSortMode = StormGamesWorldDialogFragment.SortMode.TITLE_ASC
    var selectedPlatformFilter = StormGamesWorldDialogFragment.PlatformFilter.ALL
    var selectedLanguageFilter = StormGamesWorldDialogFragment.LanguageFilter.ALL
    var selectedFormatFilter = StormGamesWorldDialogFragment.FormatFilter.ALL
    var currentPage = 1
    val pageSize = 25
    var selectedGame: StormWorldGameItem? = null

    fun matchesLanguage(
        g: StormWorldGameItem,
        filter: StormGamesWorldDialogFragment.LanguageFilter
    ): Boolean {
        return when (filter) {
            StormGamesWorldDialogFragment.LanguageFilter.ALL -> true
            StormGamesWorldDialogFragment.LanguageFilter.RUS -> {
                val full = "${g.title} ${g.finalTitle} ${g.description}".lowercase(Locale.ROOT)
                val hasTextLang = g.textLangs.any {
                    val l = it.lowercase(Locale.ROOT).trim()
                    l == "ru" || l == "rus" || l == "russian" || l.startsWith("ru-")
                }
                hasTextLang || full.contains("rus") || full.contains("рус") ||
                    full.contains("русификатор") || full.contains("озвучка")
            }
            StormGamesWorldDialogFragment.LanguageFilter.ENG -> {
                val full = "${g.title} ${g.finalTitle}".lowercase(Locale.ROOT)
                val hasTextLang = g.textLangs.any {
                    val l = it.lowercase(Locale.ROOT).trim()
                    l == "en" || l == "eng" || l == "english" || l.startsWith("en-")
                }
                hasTextLang || full.contains("eng") || full.contains("english") || g.regions.any { r ->
                    val reg = r.uppercase(Locale.ROOT)
                    reg == "US" || reg == "USA" || reg == "EUR"
                }
            }
            StormGamesWorldDialogFragment.LanguageFilter.MULTI -> {
                g.textLangs.size >= 2 || g.textLangs.any {
                    val l = it.lowercase(Locale.ROOT).trim()
                    l == "multi" || l.contains(",")
                }
            }
            StormGamesWorldDialogFragment.LanguageFilter.INSTALLED -> {
                g.isDownloaded
            }
            StormGamesWorldDialogFragment.LanguageFilter.DLC_OR_MODS -> {
                val full = "${g.title} ${g.finalTitle}".lowercase(Locale.ROOT)
                g.dlcCount > 0 || g.modCount > 0 || g.dlcs.isNotEmpty() ||
                    full.contains("dlc") || full.contains("mod") || full.contains("мод") ||
                    full.contains("дополнение") || full.contains("update") || full.contains("обновление")
            }
        }
    }

    fun matchesFormat(
        game: StormWorldGameItem,
        filter: StormGamesWorldDialogFragment.FormatFilter
    ): Boolean {
        return when (filter) {
            StormGamesWorldDialogFragment.FormatFilter.ALL -> true
            StormGamesWorldDialogFragment.FormatFilter.NSP ->
                game.extensionClean.equals("NSP", ignoreCase = true)
            StormGamesWorldDialogFragment.FormatFilter.NSZ ->
                game.extensionClean.equals("NSZ", ignoreCase = true)
            StormGamesWorldDialogFragment.FormatFilter.XCI ->
                game.extensionClean.equals("XCI", ignoreCase = true)
            StormGamesWorldDialogFragment.FormatFilter.XCZ ->
                game.extensionClean.equals("XCZ", ignoreCase = true)
        }
    }

    fun filterGames(query: String) {
        val q = query.trim().lowercase(Locale.ROOT)
        filteredAndSortedGames.clear()
        for (g in allGames) {
            if (selectedPlatformFilter == StormGamesWorldDialogFragment.PlatformFilter.SWITCH_1 && g.isSwitch2) {
                continue
            }
            if (selectedPlatformFilter == StormGamesWorldDialogFragment.PlatformFilter.SWITCH_2 && !g.isSwitch2) {
                continue
            }
            if (!matchesLanguage(g, selectedLanguageFilter)) continue
            if (!matchesFormat(g, selectedFormatFilter)) continue
            if (q.isNotEmpty()) {
                val matchTitle = g.title.lowercase(Locale.ROOT).contains(q)
                val matchFinal = g.finalTitle.lowercase(Locale.ROOT).contains(q)
                val matchTid = g.serialId.lowercase(Locale.ROOT).contains(q)
                val matchPlat = g.platformName.lowercase(Locale.ROOT).contains(q)
                val matchExt = g.extensionClean.lowercase(Locale.ROOT) == q ||
                    g.realExtension.lowercase(Locale.ROOT) == q
                if (!matchTitle && !matchFinal && !matchTid && !matchExt && !matchPlat) continue
            }
            filteredAndSortedGames.add(g)
        }
    }

    /**
     * Sorts [filteredAndSortedGames], clamps [currentPage], updates [pagedGames],
     * and returns Pair(totalPages, totalItems).
     */
    fun applySortAndPagination(resetPage: Boolean = false): Pair<Int, Int> {
        when (currentSortMode) {
            StormGamesWorldDialogFragment.SortMode.TITLE_ASC ->
                filteredAndSortedGames.sortBy {
                    (if (it.title.isNotBlank()) it.title else it.finalTitle).lowercase(Locale.ROOT)
                }
            StormGamesWorldDialogFragment.SortMode.TITLE_DESC ->
                filteredAndSortedGames.sortByDescending {
                    (if (it.title.isNotBlank()) it.title else it.finalTitle).lowercase(Locale.ROOT)
                }
            StormGamesWorldDialogFragment.SortMode.SWITCH2_FIRST ->
                filteredAndSortedGames.sortWith(
                    compareByDescending<StormWorldGameItem> { it.isSwitch2 }
                        .thenBy {
                            (if (it.title.isNotBlank()) it.title else it.finalTitle).lowercase(Locale.ROOT)
                        }
                )
            StormGamesWorldDialogFragment.SortMode.SIZE_DESC ->
                filteredAndSortedGames.sortByDescending {
                    StormWorldCatalogRepository.parseSizeToBytes(it.size)
                }
            StormGamesWorldDialogFragment.SortMode.SIZE_ASC ->
                filteredAndSortedGames.sortBy {
                    StormWorldCatalogRepository.parseSizeToBytes(it.size)
                }
            StormGamesWorldDialogFragment.SortMode.RECOMMENDED ->
                filteredAndSortedGames.sortByDescending { (it.dlcCount * 2 + it.modCount * 3) }
        }

        val totalItems = filteredAndSortedGames.size
        val totalPages = if (totalItems > 0) ((totalItems - 1) / pageSize) + 1 else 1
        currentPage = if (resetPage) 1 else currentPage.coerceIn(1, totalPages)

        val startIndex = (currentPage - 1) * pageSize
        val endIndex = minOf(startIndex + pageSize, totalItems)

        pagedGames.clear()
        if (startIndex < totalItems) {
            pagedGames.addAll(filteredAndSortedGames.subList(startIndex, endIndex))
        }
        return Pair(totalPages, totalItems)
    }
}
