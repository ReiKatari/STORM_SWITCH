// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.features.quickresume

import android.app.PendingIntent
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.os.Build
import android.service.quicksettings.Tile
import android.service.quicksettings.TileService
import androidx.annotation.RequiresApi
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.ui.main.MainActivity

/**
 * Quick Settings Tile Service for STORM SWITCH (Ported from STORM DS).
 *
 * Allows Android users to pull down the notification shade and tap the
 * "STORM SWITCH - Quick Resume" tile to jump straight back into their
 * last played Nintendo Switch game in 1 tap!
 */
@RequiresApi(Build.VERSION_CODES.N)
class QuickResumeTileService : TileService() {

    companion object {
        fun getTileLabel(context: Context = YuzuApplication.getLocalizedContext()): String =
            context.getString(R.string.quick_resume_tile_label)

        fun requestTileUpdate(context: Context) {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
                runCatching {
                    requestListeningState(
                        context,
                        ComponentName(context, QuickResumeTileService::class.java)
                    )
                }
            }
        }
    }

    override fun onStartListening() {
        super.onStartListening()
        updateTileState()
    }

    override fun onClick() {
        super.onClick()
        val launchRunnable = Runnable {
            val lastGame = QuickResumeStore.getLastGame(this)
            val intent = if (lastGame != null) {
                QuickResumeStore.createLaunchIntent(this, lastGame)
            } else {
                Intent(this, MainActivity::class.java).apply {
                    addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_CLEAR_TOP)
                }
            }

            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                val pendingIntent = PendingIntent.getActivity(
                    this,
                    0,
                    intent,
                    PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
                )
                startActivityAndCollapse(pendingIntent)
            } else {
                startLegacyActivityAndCollapse(intent)
            }
        }

        if (isLocked) {
            unlockAndRun(launchRunnable)
        } else {
            launchRunnable.run()
        }
    }

    @android.annotation.SuppressLint("StartActivityAndCollapseDeprecated")
    @Suppress("DEPRECATION")
    private fun startLegacyActivityAndCollapse(intent: Intent) {
        startActivityAndCollapse(intent)
    }

    private fun updateTileState() {
        val tile = qsTile ?: return
        val locCtx = YuzuApplication.getLocalizedContext()
        val lastGame = QuickResumeStore.getLastGame(this)
        val tileLabel = getTileLabel(locCtx)

        if (lastGame != null && lastGame.title.isNotEmpty()) {
            tile.state = Tile.STATE_ACTIVE
            tile.label = tileLabel
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                tile.subtitle = lastGame.title
            }
        } else {
            tile.state = Tile.STATE_INACTIVE
            tile.label = tileLabel
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                tile.subtitle = locCtx.getString(R.string.quick_resume_launch_last)
            }
        }
        tile.updateTile()
    }
}
