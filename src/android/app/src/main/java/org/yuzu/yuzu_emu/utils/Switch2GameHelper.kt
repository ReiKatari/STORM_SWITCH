// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import java.util.concurrent.Callable
import java.util.concurrent.Future
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.ThreadPoolExecutor
import java.util.concurrent.TimeUnit
import org.yuzu.yuzu_emu.model.Game
import org.yuzu.yuzu_emu.model.MinimalDocumentFile

/**
 * Switch 2 library scan parallelization and platform-aware deduplication helpers.
 */
object Switch2GameHelper {
    fun buildPlatformDedupPrefix(game: Game, basePid: String): String {
        val hint = SwitchPlatformDetector.detectFolderHint(game.path)
        val platform = when (hint) {
            SwitchPlatformDetector.FolderHint.SWITCH_2 -> "SW2"
            SwitchPlatformDetector.FolderHint.SWITCH_1 -> "SW1"
            SwitchPlatformDetector.FolderHint.AMBIGUOUS -> if (game.isSwitch2) "SW2" else "SW1"
        }
        val family = when {
            basePid.startsWith("0400", ignoreCase = true) -> "0400"
            basePid.startsWith("0100", ignoreCase = true) -> "0100"
            else -> platform
        }
        return "${platform}_${family}"
    }

    fun resolveUncachedCandidatesParallel(
        uncachedCandidates: List<Pair<MinimalDocumentFile, String>>,
        resolver: (MinimalDocumentFile) -> Game?
    ): List<Game> {
        if (uncachedCandidates.isEmpty()) {
            return emptyList()
        }
        if (uncachedCandidates.size == 1) {
            val item = uncachedCandidates[0].first
            return runCatching { resolver(item) }
                .onFailure { e -> Log.error("[GameHelper] Failed to parse game ${item.filename}: ${e.message}") }
                .getOrNull()
                ?.let { listOf(it) }
                ?: emptyList()
        }

        val workers = Runtime.getRuntime().availableProcessors().coerceIn(2, 4)
        val pool = ThreadPoolExecutor(
            workers,
            workers,
            0L,
            TimeUnit.MILLISECONDS,
            LinkedBlockingQueue()
        )
        return try {
            val futures: List<Pair<MinimalDocumentFile, Future<Game?>>> =
                uncachedCandidates.map { (doc, _) ->
                    doc to pool.submit(Callable { resolver(doc) })
                }
            val resolved = ArrayList<Game>(futures.size)
            for ((doc, future) in futures) {
                runCatching { future.get() }
                    .onFailure { e -> Log.error("[GameHelper] Failed to parse game ${doc.filename}: ${e.message}") }
                    .getOrNull()
                    ?.let { resolved.add(it) }
            }
            resolved
        } finally {
            pool.shutdownNow()
        }
    }
}
