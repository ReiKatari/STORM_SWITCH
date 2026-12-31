// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.content.Context
import android.net.Uri
import androidx.preference.PreferenceManager
import java.util.Locale

/**
 * Folder-aware Nintendo Switch vs Nintendo Switch 2 platform detector and override store.
 * Handles typos such as "Nintendo Swich 2" and dual-edition titles sharing 0400... TitleIDs.
 */
object SwitchPlatformDetector {
    private const val PREF_PREFIX = "storm_platform_override_"

    enum class FolderHint {
        AMBIGUOUS,
        SWITCH_1,
        SWITCH_2
    }

    data class Resolution(
        val folderHint: FolderHint,
        val isSwitch2: Boolean,
        val recommendedSwitch2: Boolean,
        val needsUserPrompt: Boolean
    )

    private fun extractDecodedSegments(rawPath: String): List<String> {
        val decoded = runCatching { Uri.decode(rawPath) }.getOrDefault(rawPath)
        val normalized = decoded.replace('\\', '/').lowercase(Locale.ROOT)
        // SAF document URIs encode tree/document paths with ':' delimiters after '/tree/' or '/document/'.
        val afterColon = if (normalized.contains(':')) {
            normalized.substringAfterLast(':')
        } else {
            normalized
        }
        val dirOnly = afterColon.substringBeforeLast('/', missingDelimiterValue = "")
        if (dirOnly.isEmpty()) return emptyList()
        return dirOnly.split('/').filter { it.isNotBlank() }.reversed()
    }

    fun detectFolderHint(rawPath: String): FolderHint {
        for (seg in extractDecodedSegments(rawPath)) {
            if (seg.contains("nintendo switch 2") ||
                seg.contains("nintendo swich 2") ||
                seg.contains("nintendo_switch_2") ||
                seg.contains("nintendo-switch-2") ||
                seg.contains("switch 2") ||
                seg.contains("swich 2") ||
                seg.contains("switch2") ||
                seg.contains("swich2") ||
                seg.contains("ounce") ||
                seg == "ns2" || seg == "nx2" || seg == "nsw2"
            ) {
                return FolderHint.SWITCH_2
            }
            if (seg.contains("nintendo switch 1") ||
                seg.contains("nintendo swich 1") ||
                seg.contains("switch 1") ||
                seg.contains("swich 1") ||
                seg.contains("switch1") ||
                seg.contains("swich1") ||
                seg == "ns1" || seg == "nx1" || seg == "nsw1" || seg == "hac" ||
                seg == "nintendo switch" || seg == "nintendo swich" ||
                seg == "nintendo_switch" || seg == "nintendo-switch" ||
                seg == "switch" || seg == "swich"
            ) {
                return FolderHint.SWITCH_1
            }
        }
        return FolderHint.AMBIGUOUS
    }

    fun detectFromPathAndMetadata(rawPath: String, titleIdHex: String, metadataIsSwitch2: Boolean): Boolean {
        return when (detectFolderHint(rawPath)) {
            FolderHint.SWITCH_2 -> true
            FolderHint.SWITCH_1 -> false
            FolderHint.AMBIGUOUS -> metadataIsSwitch2 ||
                titleIdHex.startsWith("0400", ignoreCase = true) ||
                rawPath.endsWith(".nup", ignoreCase = true)
        }
    }

    private fun prefKey(rawPath: String): String =
        PREF_PREFIX + rawPath.hashCode().toUInt().toString(16)

    fun getSavedOverride(context: Context, rawPath: String): Int {
        return runCatching {
            PreferenceManager.getDefaultSharedPreferences(context).getInt(prefKey(rawPath), -1)
        }.getOrDefault(-1)
    }

    fun saveOverride(context: Context, rawPath: String, isSwitch2: Boolean) {
        runCatching {
            PreferenceManager.getDefaultSharedPreferences(context).edit()
                .putInt(prefKey(rawPath), if (isSwitch2) 1 else 0)
                .apply()
        }
    }

    fun evaluateLaunch(
        context: Context,
        rawPath: String,
        titleIdHex: String,
        metadataIsSwitch2: Boolean
    ): Resolution {
        val hint = detectFolderHint(rawPath)
        val recommended = metadataIsSwitch2 ||
            titleIdHex.startsWith("0400", ignoreCase = true) ||
            rawPath.endsWith(".nup", ignoreCase = true)
        val saved = getSavedOverride(context, rawPath)
        if (saved == 0 || saved == 1) {
            return Resolution(hint, saved == 1, recommended, needsUserPrompt = false)
        }
        return when (hint) {
            FolderHint.SWITCH_2 -> Resolution(hint, true, recommended, needsUserPrompt = false)
            FolderHint.SWITCH_1 -> Resolution(hint, false, recommended, needsUserPrompt = false)
            FolderHint.AMBIGUOUS -> Resolution(hint, recommended, recommended, needsUserPrompt = true)
        }
    }
}
