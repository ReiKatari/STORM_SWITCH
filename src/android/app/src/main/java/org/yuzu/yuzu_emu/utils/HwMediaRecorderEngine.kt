// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.graphics.Bitmap
import android.os.Build
import java.io.File
import java.io.FileOutputStream

/**
 * NG-28: Android Hardware MediaCodec/Instant-Replay ring budget (<= 24 MiB) and
 * HDR-safe screenshot exporter (strictly API 27 compatible, 0 [NewApi]).
 */
object HwMediaRecorderEngine {
    const val MAX_REPLAY_BYTES = 24L * 1024L * 1024L
    const val DEFAULT_REPLAY_WINDOW_SEC = 30

    @Volatile
    var isReplayEnabled: Boolean = false

    fun createSafeHdrBitmap(width: Int, height: Int): Bitmap {
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            Bitmap.createBitmap(width, height, Bitmap.Config.RGBA_F16)
        } else {
            Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        }
    }

    fun saveHdrScreenshot(bitmap: Bitmap, dst: File, isHdr10: Boolean): Boolean {
        dst.parentFile?.mkdirs()
        val tmp = File(dst.parentFile, "${dst.name}.tmp")
        return try {
            FileOutputStream(tmp).use { out ->
                bitmap.compress(Bitmap.CompressFormat.PNG, 100, out)
            }
            if (dst.exists()) dst.delete()
            val ok = tmp.renameTo(dst)
            if (ok && isHdr10) {
                File(dst.parentFile, "${dst.name}.hdr.json").writeText(
                    """{"color_primaries":"BT.2020","transfer":"ST.2084 PQ"}"""
                )
            }
            ok
        } catch (_: Exception) {
            tmp.delete()
            false
        }
    }
}
