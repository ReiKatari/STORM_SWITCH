// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package org.yuzu.yuzu_emu.model

import android.content.Intent
import android.net.Uri
import android.os.Parcelable
import java.util.HashSet
import kotlinx.parcelize.Parcelize
import kotlinx.serialization.Serializable
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.activities.EmulationActivity
import org.yuzu.yuzu_emu.utils.DirectoryInitialization
import org.yuzu.yuzu_emu.utils.FileUtil
import org.yuzu.yuzu_emu.utils.NativeConfig
import java.time.LocalDateTime
import org.yuzu.yuzu_emu.utils.StormDateFormat

@Parcelize
@Serializable
class Game(
    val title: String = "",
    val path: String,
    val programId: String = "",
    val developer: String = "",
    var version: String = "",
    var internalVersion: String = "",
    val isHomebrew: Boolean = false,
    var addonCount: Int = 0,
    var modCount: Int = 0,
    var modLabel: String = "",
    var lastModified: Long = 0L,
    var fileSize: Long = 0L,
    var modsStamp: Long = -1L,
    var metadataEnvStamp: Long = 0L,
    val platformFlags: Int = 0
) : Parcelable {
    val keyAddedToLibraryTime get() = "${path}_AddedToLibraryTime"
    val keyLastPlayedTime get() = "${path}_LastPlayed"

    val extension: String
        get() {
            val ext = FileUtil.getExtension(Uri.parse(path)).uppercase()
            return when (ext) {
                "NPDM" -> "EXEFS"
                "" -> "NSP"
                else -> ext
            }
        }

    val settingsName: String
        get() {
            val cleanId = programId.trim()
            val parsedHex = cleanId.toULongOrNull(16) ?: cleanId.toULongOrNull(10)
            return if (parsedHex != null && parsedHex != 0uL) {
                String.format(java.util.Locale.ROOT, "%016X", parsedHex.toLong())
            } else if (cleanId.isNotEmpty() && cleanId != "0" && cleanId != "0000000000000000") {
                cleanId
            } else {
                FileUtil.getFilename(Uri.parse(path))
            }
        }

    val programIdHex: String
        get() {
            val cleanId = programId.trim()
            val parsedHex = cleanId.toULongOrNull(16) ?: cleanId.toULongOrNull(10)
            return if (parsedHex != null && parsedHex != 0uL) {
                String.format(java.util.Locale.ROOT, "%016X", parsedHex.toLong())
            } else if (cleanId.isNotEmpty() && cleanId != "0" && cleanId != "0000000000000000") {
                cleanId
            } else {
                "0"
            }
        }

    val isSwitch2: Boolean
        get() {
            val folderHint = org.yuzu.yuzu_emu.utils.SwitchPlatformDetector.detectFolderHint(path)
            if (folderHint == org.yuzu.yuzu_emu.utils.SwitchPlatformDetector.FolderHint.SWITCH_2) {
                return true
            }
            if (folderHint == org.yuzu.yuzu_emu.utils.SwitchPlatformDetector.FolderHint.SWITCH_1) {
                return false
            }
            if ((platformFlags and PLATFORM_FLAG_SWITCH2_MASK) != 0) {
                return true
            }
            val parsed = programIdHex.toULongOrNull(16) ?: 0uL
            if (parsed != 0uL && (parsed shr 48) == 0x0400uL) {
                return true
            }
            if (extension.equals("NUP", ignoreCase = true) ||
                path.endsWith(".nup", ignoreCase = true)
            ) {
                return true
            }
            return if (NativeLibrary.isNativeLoaded) {
                runCatching { NativeLibrary.isSwitch2Program(programIdHex, path) }.getOrDefault(false)
            } else {
                false
            }
        }

    val saveZipName: String
        get() = "$title ${YuzuApplication.appContext.getString(R.string.save_data).lowercase()} - ${
        StormDateFormat.formatDateTime(LocalDateTime.now())
        }.zip"

    val saveDir: String
        get() = try {
            NativeConfig.getSaveDir() + NativeLibrary.getSavePath(programIdHex)
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[Game] ${err.message ?: "error"}")
            NativeConfig.getSaveDir()
        }

    val addonDir: String
        get() = DirectoryInitialization.userDirectory + "/load/" + programIdHex + "/"

    val launchIntent: Intent
        get() = Intent(YuzuApplication.appContext, EmulationActivity::class.java).apply {
            action = Intent.ACTION_VIEW
            data = Uri.parse(path)
        }

    override fun equals(other: Any?): Boolean {
        if (this === other) return true
        if (javaClass != other?.javaClass) return false

        other as Game

        if (title != other.title) return false
        if (path != other.path) return false
        if (programId != other.programId) return false
        if (developer != other.developer) return false
        if (version != other.version) return false
        if (internalVersion != other.internalVersion) return false
        if (isHomebrew != other.isHomebrew) return false
        if (addonCount != other.addonCount) return false
        if (modCount != other.modCount) return false
        if (modLabel != other.modLabel) return false
        if (platformFlags != other.platformFlags) return false

        return true
    }

    override fun hashCode(): Int {
        var result = title.hashCode()
        result = 31 * result + path.hashCode()
        result = 31 * result + programId.hashCode()
        result = 31 * result + developer.hashCode()
        result = 31 * result + version.hashCode()
        result = 31 * result + internalVersion.hashCode()
        result = 31 * result + isHomebrew.hashCode()
        result = 31 * result + addonCount.hashCode()
        result = 31 * result + modCount.hashCode()
        result = 31 * result + modLabel.hashCode()
        result = 31 * result + platformFlags
        return result
    }

    companion object {
        const val PLATFORM_FLAG_NATIVE_SWITCH2 = 1 shl 0
        const val PLATFORM_FLAG_SWITCH2_EDITION_UPGRADE = 1 shl 1
        const val PLATFORM_FLAG_SWITCH2_MASK =
            PLATFORM_FLAG_NATIVE_SWITCH2 or PLATFORM_FLAG_SWITCH2_EDITION_UPGRADE

        val extensions: Set<String> = HashSet(
            listOf("xci", "nsp", "nca", "nro", "nsz", "xcz", "nup", "nx", "npdm", "edenpack", "epk")
        )

        private val BRACKET_MOD_REGEX = Regex("""\[([^\]]*\bMOD\b[^\]]*)\]""", RegexOption.IGNORE_CASE)
        private val INLINE_MOD_REGEX = Regex("""\b(MOD\s*-\s*[^\[\]()]+)""", RegexOption.IGNORE_CASE)

        fun normalizeDashAscii(value: String): String =
            value.replace('\u2014', '-')
                .replace('\u2013', '-')
                .replace('\u2012', '-')
                .replace('\u2015', '-')
                .trim()

        fun extractModTag(vararg sources: String?): String {
            for (raw in sources) {
                if (raw.isNullOrBlank()) continue
                val decoded = runCatching { Uri.decode(raw) }.getOrDefault(raw)
                for (candidate in listOf(decoded, raw)) {
                    val norm = normalizeDashAscii(candidate)
                    val bracketMatch = BRACKET_MOD_REGEX.find(norm)
                    if (bracketMatch != null) {
                        return bracketMatch.groupValues[1].trim()
                    }
                    if (norm.startsWith("MOD", ignoreCase = true) &&
                        (norm.contains("-") || norm.length <= 32)
                    ) {
                        return norm
                    }
                    val inlineMatch = INLINE_MOD_REGEX.find(norm)
                    if (inlineMatch != null) {
                        return inlineMatch.groupValues[1].trim()
                    }
                }
            }
            return ""
        }
    }
}
