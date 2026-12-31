// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.content.res.ColorStateList
import android.graphics.Color
import android.widget.ImageView
import com.google.android.material.button.MaterialButton

/**
 * 8 approved STORM PRISM 5.0.0 StormPrismIcons packs applied dynamically across
 * Home toolbar, Settings rows, in-game sidebar, and Log Viewer with zero activity restart.
 */
object StormIconPackEngine {
    const val PACK_PRISM_CRYSTAL = 0
    const val PACK_ISOMETRIC_DIORAMA = 1
    const val PACK_CANDY_LACQUER = 2
    const val PACK_STAINED_GLASS = 3
    const val PACK_CYBER_HOLOGRAM = 4
    const val PACK_TACTILE_CLAY = 5
    const val PACK_HOROLOGY_MICROGEAR = 6
    const val PACK_OBSIDIAN_PLASMA = 7

    // Backward-compatible aliases
    const val PACK_HYPERION = PACK_PRISM_CRYSTAL
    const val PACK_MINIMAL = PACK_ISOMETRIC_DIORAMA
    const val PACK_NEON_CYBER = PACK_CYBER_HOLOGRAM
    const val PACK_CRYSTAL_GLASS = PACK_STAINED_GLASS
    const val PACK_IMPERIAL_GOLD = PACK_HOROLOGY_MICROGEAR

    fun resolveIconTint(
        roleIndex: Int,
        packIndex: Int = ThemeHelper.getSelectedIconPackIndex(),
        isLight: Boolean = ThemeHelper.isLightTheme(),
        accentColor: Int = ThemeHelper.getAccentColor()
    ): Int {
        return when (packIndex.coerceIn(0, 7)) {
            PACK_ISOMETRIC_DIORAMA -> {
                val diorama = intArrayOf(
                    0xFF4F46E5.toInt(), 0xFF0EA5E9.toInt(), 0xFF10B981.toInt(),
                    0xFFF59E0B.toInt(), 0xFFEF4444.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(diorama[roleIndex.mod(diorama.size)], isLight)
            }
            PACK_CANDY_LACQUER -> {
                val candy = intArrayOf(
                    0xFFE879F9.toInt(), 0xFF38BDF8.toInt(), 0xFF4ADE80.toInt(),
                    0xFFFACC15.toInt(), 0xFFFB7185.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(candy[roleIndex.mod(candy.size)], isLight)
            }
            PACK_STAINED_GLASS -> {
                val glass = intArrayOf(
                    0xFF6366F1.toInt(), 0xFF2DD4BF.toInt(), 0xFF0D9488.toInt(),
                    0xFFC084FC.toInt(), 0xFFEC4899.toInt()
                )
                val base = glass[roleIndex.mod(glass.size)]
                val alpha = if (isLight) 0xE6 else 0xEB
                val readable = ThemeHelper.getReadableAccentForSurface(base, isLight)
                (readable and 0x00FFFFFF) or (alpha shl 24)
            }
            PACK_CYBER_HOLOGRAM -> {
                val neon = intArrayOf(
                    0xFF00F0FF.toInt(), 0xFFFF2A85.toInt(), 0xFF39FF14.toInt(),
                    0xFFFCEE0A.toInt(), 0xFFA855F7.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(neon[roleIndex.mod(neon.size)], isLight)
            }
            PACK_TACTILE_CLAY -> {
                val clay = intArrayOf(
                    0xFFC4B5FD.toInt(), 0xFF7DD3FC.toInt(), 0xFF86EFAC.toInt(),
                    0xFFFCD34D.toInt(), 0xFFF9A8D4.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(clay[roleIndex.mod(clay.size)], isLight)
            }
            PACK_HOROLOGY_MICROGEAR -> {
                val gold = intArrayOf(
                    0xFFF59E0B.toInt(), 0xFFD4AF37.toInt(), 0xFFB45309.toInt(),
                    0xFFFBBF24.toInt(), 0xFFD97706.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(gold[roleIndex.mod(gold.size)], isLight)
            }
            PACK_OBSIDIAN_PLASMA -> {
                val plasma = intArrayOf(
                    0xFF9333EA.toInt(), 0xFF06B6D4.toInt(), 0xFF10B981.toInt(),
                    0xFFEC4899.toInt(), 0xFFE11D48.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(plasma[roleIndex.mod(plasma.size)], isLight)
            }
            else -> { // PACK_PRISM_CRYSTAL (default multicolor semantic --ico-* tokens)
                val prism = intArrayOf(
                    accentColor, 0xFF06B6D4.toInt(), 0xFF10B981.toInt(),
                    0xFFF59E0B.toInt(), 0xFFEC4899.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(prism[roleIndex.mod(prism.size)], isLight)
            }
        }
    }

    fun applyToImageView(iv: ImageView, idName: String, packIndex: Int, isLight: Boolean, accent: Int) {
        val lower = idName.lowercase()
        val role = when {
            lower.contains("eye") || lower.contains("view") || lower.contains("wrap") -> 1
            lower.contains("filter") || lower.contains("sort") || lower.contains("refresh") -> 2
            lower.contains("world") || lower.contains("globe") || lower.contains("share") -> 3
            lower.contains("setting") || lower.contains("gear") || lower.contains("tune") -> 0
            lower.contains("close") || lower.contains("clear") || lower.contains("error") -> 4
            else -> 0
        }
        val tint = resolveIconTint(role, packIndex, isLight, accent)
        iv.imageTintList = ColorStateList.valueOf(tint)
        iv.alpha = if (packIndex == PACK_CRYSTAL_GLASS) 0.92f else 1.0f
    }

    fun applyToButton(btn: MaterialButton, idName: String, packIndex: Int, isLight: Boolean, accent: Int) {
        if (btn.icon == null) return
        val bgTint = btn.backgroundTintList?.defaultColor ?: Color.TRANSPARENT
        if (bgTint != Color.TRANSPARENT && Color.alpha(bgTint) > 180) {
            val luma = 0.299 * Color.red(bgTint) + 0.587 * Color.green(bgTint) + 0.114 * Color.blue(bgTint)
            if (luma < 140.0) {
                btn.iconTint = ColorStateList.valueOf(Color.WHITE)
                return
            }
        }
        val lower = idName.lowercase()
        val role = when {
            lower.contains("refresh") || lower.contains("filter") -> 2
            lower.contains("copy") || lower.contains("save") -> 1
            lower.contains("share") || lower.contains("world") -> 3
            lower.contains("close") || lower.contains("clear") || lower.contains("reset") -> 4
            else -> 0
        }
        btn.iconTint = ColorStateList.valueOf(resolveIconTint(role, packIndex, isLight, accent))
    }
}
