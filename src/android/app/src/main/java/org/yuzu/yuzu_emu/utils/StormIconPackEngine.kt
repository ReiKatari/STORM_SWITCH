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
 * 5 restored STORM MONOLITH UI icon packs (agreed with STORM TEAM, DEF-043):
 * 0 = minimal     (1. Simple Minimal)
 * 1 = studio_3d   (2. Color 3D Volume - DEFAULT)
 * 2 = neo_enamel  (3. Color Enamel Badge - Glass)
 * 3 = vector_ink  (4. Color Vector Ink - Outline)
 * 4 = duotone_pro (5. Architectural Duotone)
 */
object StormIconPackEngine {
    const val PACK_MINIMAL = 0
    const val PACK_STUDIO_3D = 1
    const val PACK_NEO_ENAMEL = 2
    const val PACK_VECTOR_INK = 3
    const val PACK_DUOTONE_PRO = 4
    const val DEFAULT_PACK = PACK_STUDIO_3D

    // Legacy compatibility aliases
    const val PACK_HYPERION = PACK_STUDIO_3D
    const val PACK_PRISM_CRYSTAL = PACK_STUDIO_3D

    private data class IconTriad(val c1: Int, val c2: Int, val c3: Int)

    fun normalizePack(raw: Int): Int = if (raw in 0..4) raw else DEFAULT_PACK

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
        return when (pack) {
            PACK_MINIMAL -> {
                val p = intArrayOf(
                    0xFF3B82F6.toInt(), 0xFFF59E0B.toInt(), 0xFF8B5CF6.toInt(),
                    0xFF06B6D4.toInt(), 0xFF10B981.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(p[roleIndex.mod(p.size)], isLight)
            }
            PACK_NEO_ENAMEL -> 0xFFFFFFFF.toInt()
            PACK_VECTOR_INK -> {
                val p = intArrayOf(
                    0xFF4F46E5.toInt(), 0xFF0284C7.toInt(), 0xFF059669.toInt(),
                    0xFFD97706.toInt(), 0xFFDB2777.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(p[roleIndex.mod(p.size)], isLight)
            }
            PACK_DUOTONE_PRO -> {
                val p = intArrayOf(
                    0xFF94A3B8.toInt(), accentColor, 0xFF64748B.toInt(),
                    accentColor, 0xFF94A3B8.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(p[roleIndex.mod(p.size)], isLight)
            }
            else -> { // PACK_STUDIO_3D (default)
                val p = intArrayOf(
                    accentColor, 0xFF22D3EE.toInt(), 0xFF34D399.toInt(),
                    0xFFFBBF24.toInt(), 0xFFFB7185.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(p[roleIndex.mod(p.size)], isLight)
            }
        }
    }

    private class EnamelGlassBadgeDrawable(
        private val inner: Drawable,
        private val triad: IconTriad,
        private val innerTint: Int
    ) : Drawable() {
        private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG)
        private val lensPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0x3EFFFFFF }
        private val ringPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            color = 0xAAFFFFFF.toInt()
        }
        private val rect = RectF()

        override fun draw(canvas: Canvas) {
            val b = bounds
            if (b.isEmpty) return
            rect.set(b.left.toFloat(), b.top.toFloat(), b.right.toFloat(), b.bottom.toFloat())
            val inset = rect.width() * 0.04f
            rect.inset(inset, inset)
            val r = rect.width() * 0.24f
            bgPaint.shader = LinearGradient(
                rect.centerX(), rect.top, rect.centerX(), rect.bottom,
                triad.c1, triad.c2, Shader.TileMode.CLAMP
            )
            canvas.drawRoundRect(rect, r, r, bgPaint)
            canvas.drawOval(
                rect.left + rect.width() * 0.14f,
                rect.top + rect.height() * 0.06f,
                rect.right - rect.width() * 0.14f,
                rect.top + rect.height() * 0.34f,
                lensPaint
            )
            ringPaint.strokeWidth = (rect.width() * 0.03f).coerceAtLeast(1f)
            canvas.drawRoundRect(rect, r, r, ringPaint)

            val pad = (b.width() * 0.22f).toInt()
            inner.setBounds(b.left + pad, b.top + pad, b.right - pad, b.bottom - pad)
            inner.setTint(innerTint)
            inner.draw(canvas)
        }

        override fun setAlpha(alpha: Int) {
            bgPaint.alpha = alpha
            inner.alpha = alpha
        }

        override fun setColorFilter(colorFilter: ColorFilter?) {
            inner.colorFilter = colorFilter
        }

        @Deprecated("Deprecated in Java")
        override fun getOpacity(): Int = PixelFormat.TRANSLUCENT

        override fun getIntrinsicWidth(): Int = inner.intrinsicWidth
        override fun getIntrinsicHeight(): Int = inner.intrinsicHeight
    }

    private fun wrapWithPackStyle(
        drawable: Drawable,
        roleIndex: Int,
        packIndex: Int,
        isLight: Boolean,
        accentColor: Int,
        idName: String
    ): Drawable {
        val pack = normalizePack(packIndex)
        val mutated = drawable.mutate()
        val tint = resolveIconTint(roleIndex, pack, isLight, accentColor)
        if (pack == PACK_NEO_ENAMEL && !isChromeOnlyKey(idName)) {
            return EnamelGlassBadgeDrawable(mutated, resolveTriad(roleIndex, accentColor), tint)
        }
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
        if (src != null) {
            if (view.id > 0 && view.getTag(view.id) == null) {
                view.setTag(view.id, src.constantState?.newDrawable() ?: src)
            }
            if (pack == PACK_NEO_ENAMEL && !isChromeOnlyKey(idName)) {
                view.imageTintList = null
                view.setImageDrawable(wrapWithPackStyle(src, role, pack, isLight, accentColor, idName))
            } else {
                val base = (if (view.id > 0) view.getTag(view.id) as? Drawable else null) ?: src
                view.setImageDrawable(base)
                view.imageTintList = ColorStateList.valueOf(resolveIconTint(role, pack, isLight, accentColor))
            }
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
