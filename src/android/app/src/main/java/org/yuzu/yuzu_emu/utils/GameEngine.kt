// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.provider.DocumentsContract
import androidx.preference.PreferenceManager
import org.yuzu.yuzu_emu.model.Game

object GameEngine {
    const val ENGINE_STANDARD = 0
    const val ENGINE_BANANA_NATIVE = 1
    private const val PREF_PREFIX = "storm_game_engine_"
    private const val BANANA_PACKAGE = "dev.nxnative.android"

    fun getGameEngine(context: Context, programIdHex: String): Int {
        if (programIdHex.isBlank()) return ENGINE_STANDARD
        return PreferenceManager.getDefaultSharedPreferences(context)
            .getInt(PREF_PREFIX + programIdHex.lowercase(), ENGINE_STANDARD)
    }

    fun setGameEngine(context: Context, programIdHex: String, mode: Int) {
        if (programIdHex.isBlank()) return
        PreferenceManager.getDefaultSharedPreferences(context).edit()
            .putInt(PREF_PREFIX + programIdHex.lowercase(), mode)
            .apply()
    }

    fun isBananaNativeInstalled(context: Context): Boolean {
        return runCatching {
            context.packageManager.getPackageInfo(BANANA_PACKAGE, 0)
            true
        }.getOrDefault(false)
    }

    fun resolveReadablePath(context: Context, game: Game): String? {
        val raw = game.path
        if (raw.startsWith("/")) return raw
        val uri = runCatching { Uri.parse(raw) }.getOrNull() ?: return null
        if (uri.scheme == "file") return uri.path
        if (DocumentsContract.isDocumentUri(context, uri)) {
            val docId = runCatching { DocumentsContract.getDocumentId(uri) }.getOrNull() ?: ""
            val split = docId.split(":")
            if (split.size == 2 && split[0].equals("primary", ignoreCase = true)) {
                return "/storage/emulated/0/" + split[1]
            }
        }
        return null
    }

    fun launchWithBananaNative(context: Context, game: Game): Boolean {
        if (!isBananaNativeInstalled(context)) return false
        val path = resolveReadablePath(context, game) ?: return false
        val launchIntent = context.packageManager.getLaunchIntentForPackage(BANANA_PACKAGE)
            ?.apply {
                addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                putExtra("rom_path", path)
                putExtra("game_title", game.title)
                putExtra("program_id", game.programIdHex)
                putExtra("save_dir", game.saveDir)
            } ?: return false
        return runCatching {
            context.startActivity(launchIntent)
            true
        }.getOrDefault(false)
    }
}
