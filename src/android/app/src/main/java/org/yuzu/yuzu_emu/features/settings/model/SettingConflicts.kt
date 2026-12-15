// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.features.settings.model

import android.content.Context
import androidx.annotation.StringRes
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication

data class AndroidSettingConflict(
    val ruleId: String,
    @StringRes val titleResId: Int,
    @StringRes val messageResId: Int,
    val applyFix: () -> Unit
) {
    val title: String
        get() = localizedTitle()
    val message: String
        get() = localizedMessage()

    fun localizedTitle(context: Context = YuzuApplication.getLocalizedContext()): String =
        context.getString(titleResId)

    fun localizedMessage(context: Context = YuzuApplication.getLocalizedContext()): String =
        context.getString(messageResId)
}

object SettingConflicts {
    fun detectConflicts(isPerGame: Boolean = false): List<AndroidSettingConflict> {
        val list = mutableListOf<AndroidSettingConflict>()

        // 1. Async shaders without disk shader cache
        val asyncShaders = BooleanSetting.RENDERER_ASYNCHRONOUS_SHADERS.getBoolean()
        val diskCache = BooleanSetting.RENDERER_USE_DISK_SHADER_CACHE.getBoolean()
        if (asyncShaders && !diskCache) {
            list.add(
                AndroidSettingConflict(
                    "async_disk_cache",
                    R.string.conflict_async_disk_cache_title,
                    R.string.conflict_async_disk_cache_msg,
                    applyFix = {
                        BooleanSetting.RENDERER_USE_DISK_SHADER_CACHE.setBoolean(true)
                    }
                )
            )
        }

        // 2. Frame generation with unlocked FPS or immediate vsync
        val frameGen = BooleanSetting.RENDERER_FRAME_GEN.getBoolean()
        val vsync = IntSetting.RENDERER_VSYNC.getInt()
        val speedLimit = BooleanSetting.RENDERER_USE_SPEED_LIMIT.getBoolean()
        if (frameGen && (vsync == 0 || !speedLimit)) {
            list.add(
                AndroidSettingConflict(
                    "frame_gen_pacing",
                    R.string.conflict_frame_gen_pacing_title,
                    R.string.conflict_frame_gen_pacing_msg,
                    applyFix = {
                        IntSetting.RENDERER_VSYNC.setInt(2) // FIFO
                        BooleanSetting.RENDERER_USE_SPEED_LIMIT.setBoolean(true)
                    }
                )
            )
        }

        // 4. Resolution >= 3x on mobile device
        val resolution = IntSetting.RENDERER_RESOLUTION.getInt()
        if (resolution >= 7) { // 3x or higher
            list.add(
                AndroidSettingConflict(
                    "high_resolution_mobile",
                    R.string.conflict_high_resolution_mobile_title,
                    R.string.conflict_high_resolution_mobile_msg,
                    applyFix = {
                        IntSetting.RENDERER_RESOLUTION.setInt(3) // 1x
                    }
                )
            )
        }

        return list
    }
}
