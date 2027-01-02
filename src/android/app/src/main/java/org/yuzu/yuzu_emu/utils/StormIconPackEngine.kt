// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.content.res.ColorStateList
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ColorFilter
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.PixelFormat
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.drawable.Drawable
import android.widget.ImageView
import com.google.android.material.button.MaterialButton

/**
 * 10 canonical crisp unboxed STORM PRISM 5.0.0 UI icon packs (DEF-049):
 * 0 = sculpted_toy_hd          (DEFAULT)
 * 1 = ultra_gloss_3d
 * 2 = jewel_enamel_chrome
 * 3 = hyper_vector_25d
 * 4 = studio_cel_vivid
 * 5 = anodized_neon_precision
 * 6 = crisp_optical_glass
 * 7 = vivid_porcelain_3d
 * 8 = premium_ink_vivid
 * 9 = luxe_electro_3d
 */
object StormIconPackEngine {
    const val PACK_SCULPTED_TOY_HD = 0
    const val PACK_ULTRA_GLOSS_3D = 1
    const val PACK_JEWEL_ENAMEL_CHROME = 2
    const val PACK_HYPER_VECTOR_25D = 3
    const val PACK_STUDIO_CEL_VIVID = 4
    const val PACK_ANODIZED_NEON_PRECISION = 5
    const val PACK_CRISP_OPTICAL_GLASS = 6
    const val PACK_VIVID_PORCELAIN_3D = 7
    const val PACK_PREMIUM_INK_VIVID = 8
    const val PACK_LUXE_ELECTRO_3D = 9
    const val DEFAULT_PACK = PACK_SCULPTED_TOY_HD

    // Legacy compatibility aliases migrated to sculpted_toy_hd
    const val PACK_MINIMAL = PACK_SCULPTED_TOY_HD
    const val PACK_STUDIO_3D = PACK_SCULPTED_TOY_HD
    const val PACK_NEO_ENAMEL = PACK_JEWEL_ENAMEL_CHROME
    const val PACK_VECTOR_INK = PACK_HYPER_VECTOR_25D
    const val PACK_DUOTONE_PRO = PACK_ANODIZED_NEON_PRECISION
    const val PACK_HYPERION = PACK_SCULPTED_TOY_HD
    const val PACK_PRISM_CRYSTAL = PACK_SCULPTED_TOY_HD

    private data class IconTriad(val c1: Int, val c2: Int, val c3: Int)

    fun normalizePack(raw: Int): Int = if (raw in 0..9) raw else DEFAULT_PACK

    private fun resolveTriad(roleIndex: Int, accentColor: Int): IconTriad {
        return when (roleIndex.mod(5)) {
            1 -> IconTriad(0xFF06B6D4.toInt(), 0xFF1D4ED8.toInt(), 0xFFFBBF24.toInt())
            2 -> IconTriad(0xFF10B981.toInt(), 0xFF047857.toInt(), 0xFFFDE047.toInt())
            3 -> IconTriad(0xFF38BDF8.toInt(), 0xFF6D28D9.toInt(), 0xFF34D399.toInt())
            4 -> IconTriad(0xFFFB7185.toInt(), 0xFF475569.toInt(), 0xFFDC2626.toInt())
            else -> IconTriad(accentColor, 0xFF4F46E5.toInt(), 0xFFFBBF24.toInt())
        }
    }

    private fun isChromeOnlyKey(idName: String): Boolean {
        val lower = idName.lowercase()
        return lower.contains("arrow") ||
            lower.contains("chevron") ||
            lower.contains("caret") ||
            lower.contains("dropdown") ||
            lower.contains("back") ||
            lower.contains("close") ||
            lower.contains("clear") ||
            lower.contains("refresh") ||
            lower.contains("reset") ||
            lower.contains("indicator") ||
            lower.contains("check") ||
            lower.contains("radio") ||
            lower.contains("switch") ||
            lower.contains("thumb") ||
            lower.contains("divider") ||
            lower.contains("handle")
    }

    private fun resolveRole(idName: String): Int {
        val lower = idName.lowercase()
        return when {
            lower.contains("eye") || lower.contains("view") || lower.contains("wrap") ||
                lower.contains("copy") || lower.contains("save") || lower.contains("search") -> 1
            lower.contains("filter") || lower.contains("sort") || lower.contains("refresh") -> 2
            lower.contains("world") || lower.contains("globe") || lower.contains("share") -> 3
            lower.contains("close") || lower.contains("clear") || lower.contains("error") ||
                lower.contains("reset") || lower.contains("delete") || lower.contains("trash") -> 4
            else -> 0
        }
    }

    fun resolveIconTint(
        roleIndex: Int,
        packIndex: Int = ThemeHelper.getSelectedIconPackIndex(),
        isLight: Boolean = ThemeHelper.isLightTheme(),
        accentColor: Int = ThemeHelper.getAccentColor()
    ): Int {
        val pack = normalizePack(packIndex)
        val p = when (pack) {
            PACK_ULTRA_GLOSS_3D -> intArrayOf(0xFFA855F7.toInt(), 0xFF00E5FF.toInt(), 0xFF00E676.toInt(), 0xFFFFD600.toInt(), 0xFFFF1744.toInt())
            PACK_JEWEL_ENAMEL_CHROME -> intArrayOf(0xFF7C3AED.toInt(), 0xFF2563EB.toInt(), 0xFF059669.toInt(), 0xFFEAB308.toInt(), 0xFFE11D48.toInt())
            PACK_HYPER_VECTOR_25D -> intArrayOf(0xFF818CF8.toInt(), 0xFF38BDF8.toInt(), 0xFF2DD4BF.toInt(), 0xFFF59E0B.toInt(), 0xFFFB7185.toInt())
            PACK_STUDIO_CEL_VIVID -> intArrayOf(0xFFD946EF.toInt(), 0xFF06B6D4.toInt(), 0xFF10B981.toInt(), 0xFFFACC15.toInt(), 0xFFF43F5E.toInt())
            PACK_ANODIZED_NEON_PRECISION -> intArrayOf(0xFF00F0FF.toInt(), 0xFF39FF14.toInt(), 0xFFFCEE0A.toInt(), 0xFFFF2A85.toInt(), accentColor)
            PACK_CRISP_OPTICAL_GLASS -> intArrayOf(0xFFA5B4FC.toInt(), 0xFF67E8F9.toInt(), 0xFF5EEAD4.toInt(), 0xFFF0ABFC.toInt(), accentColor)
            PACK_VIVID_PORCELAIN_3D -> intArrayOf(0xFF7C3AED.toInt(), 0xFF38BDF8.toInt(), 0xFF4ADE80.toInt(), 0xFFFDE047.toInt(), 0xFFF472B6.toInt())
            PACK_PREMIUM_INK_VIVID -> intArrayOf(0xFF9333EA.toInt(), 0xFF0284C7.toInt(), 0xFF059669.toInt(), 0xFFD97706.toInt(), 0xFFDB2777.toInt())
            PACK_LUXE_ELECTRO_3D -> intArrayOf(0xFFD4AF37.toInt(), 0xFF00F0FF.toInt(), 0xFFEC4899.toInt(), 0xFFF59E0B.toInt(), 0xFF22D3EE.toInt())
            else -> intArrayOf(accentColor, 0xFF22D3EE.toInt(), 0xFF34D399.toInt(), 0xFFFBBF24.toInt(), 0xFFFB7185.toInt())
        }
        return ThemeHelper.getReadableAccentForSurface(p[roleIndex.mod(p.size)], isLight)
    }

    private fun wrapWithPackStyle(
        drawable: Drawable,
        roleIndex: Int,
        packIndex: Int,
        isLight: Boolean,
        accentColor: Int,
        idName: String
    ): Drawable {
        // STORM PRISM 5.0.0: all 10 packs are strictly unboxed (0 medallion box, 0 blur).
        val pack = normalizePack(packIndex)
        val mutated = drawable.mutate()
        val tint = resolveIconTint(roleIndex, pack, isLight, accentColor)
        mutated.setTint(tint)
        return mutated
    }

    fun applyToImageView(
        view: ImageView,
        roleIndex: Int? = null,
        packIndex: Int = ThemeHelper.getSelectedIconPackIndex(),
        isLight: Boolean = ThemeHelper.isLightTheme(),
        accentColor: Int = ThemeHelper.getAccentColor()
    ) {
        val idName = runCatching {
            if (view.id != android.view.View.NO_ID) view.resources.getResourceEntryName(view.id) else ""
        }.getOrDefault("")
        val role = roleIndex ?: resolveRole(idName)
        val pack = normalizePack(packIndex)
        val src = view.getTag(view.id.takeIf { it > 0 } ?: 0x7F000001) as? Drawable ?: view.drawable
        // Preserve multi-color ic_storm_* vectors without overwriting with monochrome tint
        val isMultiColor = view.tag == "multicolor" ||
            (view.drawable is android.graphics.drawable.VectorDrawable && idName == "icon")
        if (isMultiColor) {
            view.imageTintList = null
            return
        }
        if (src != null) {
            if (view.id > 0 && view.getTag(view.id) == null) {
                view.setTag(view.id, src.constantState?.newDrawable() ?: src)
            }
            val base = (if (view.id > 0) view.getTag(view.id) as? Drawable else null) ?: src
            view.setImageDrawable(base)
            view.imageTintList = ColorStateList.valueOf(resolveIconTint(role, pack, isLight, accentColor))
        } else {
            view.imageTintList = ColorStateList.valueOf(resolveIconTint(role, pack, isLight, accentColor))
        }
    }

    fun applyToImageView(
        view: ImageView,
        idName: String,
        packIndex: Int = ThemeHelper.getSelectedIconPackIndex(),
        isLight: Boolean = ThemeHelper.isLightTheme(),
        accentColor: Int = ThemeHelper.getAccentColor()
    ) {
        applyToImageView(view, resolveRole(idName), packIndex, isLight, accentColor)
    }

    fun applyToButton(
        button: MaterialButton,
        idName: String,
        packIndex: Int = ThemeHelper.getSelectedIconPackIndex(),
        isLight: Boolean = ThemeHelper.isLightTheme(),
        accentColor: Int = ThemeHelper.getAccentColor()
    ) {
        applyToMaterialButton(button, resolveRole(idName), packIndex, isLight, accentColor)
    }

    fun applyToMaterialButton(
        button: MaterialButton,
        roleIndex: Int? = null,
        packIndex: Int = ThemeHelper.getSelectedIconPackIndex(),
        isLight: Boolean = ThemeHelper.isLightTheme(),
        accentColor: Int = ThemeHelper.getAccentColor()
    ) {
        val idName = runCatching {
            if (button.id != android.view.View.NO_ID) button.resources.getResourceEntryName(button.id) else ""
        }.getOrDefault("")
        val role = roleIndex ?: resolveRole(idName)
        val pack = normalizePack(packIndex)
        val tint = resolveIconTint(role, pack, isLight, accentColor)
        button.iconTint = ColorStateList.valueOf(tint)
    }

    fun applyToDrawable(
        drawable: Drawable?,
        roleIndex: Int = 0,
        packIndex: Int = ThemeHelper.getSelectedIconPackIndex(),
        isLight: Boolean = ThemeHelper.isLightTheme(),
        accentColor: Int = ThemeHelper.getAccentColor(),
        idName: String = ""
    ): Drawable? {
        if (drawable == null) return null
        return wrapWithPackStyle(drawable, roleIndex, packIndex, isLight, accentColor, idName)
    }

    fun createStyledIcon(
        base: Drawable,
        roleIndex: Int = 0,
        packIndex: Int = ThemeHelper.getSelectedIconPackIndex(),
        isLight: Boolean = ThemeHelper.isLightTheme(),
        accentColor: Int = ThemeHelper.getAccentColor(),
        key: String = ""
    ): Drawable = wrapWithPackStyle(base, roleIndex, packIndex, isLight, accentColor, key)

    fun styleIcon(
        base: Drawable,
        roleIndex: Int = 0,
        packIndex: Int = ThemeHelper.getSelectedIconPackIndex(),
        isLight: Boolean = ThemeHelper.isLightTheme(),
        accentColor: Int = ThemeHelper.getAccentColor(),
        key: String = ""
    ): Drawable = wrapWithPackStyle(base, roleIndex, packIndex, isLight, accentColor, key)
}
