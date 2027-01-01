// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.content.res.ColorStateList
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ColorFilter
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PixelFormat
import android.graphics.RadialGradient
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.drawable.Drawable
import android.widget.ImageView
import com.google.android.material.button.MaterialButton
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.sin

/**
 * 8 approved STORM PRISM 5.0.0 volumetric 3D StormPrismIcons packs applied dynamically
 * across Home toolbar, Settings rows, in-game sidebar, and Log Viewer with zero restart.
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

    private data class IconTriad(val c1: Int, val c2: Int, val c3: Int)

    private fun resolveTriad(roleIndex: Int, accentColor: Int): IconTriad {
        return when (roleIndex.mod(5)) {
            1 -> IconTriad(0xFF06B6D4.toInt(), 0xFF1D4ED8.toInt(), 0xFFFBBF24.toInt())
            2 -> IconTriad(0xFF10B981.toInt(), 0xFF047857.toInt(), 0xFFFDE047.toInt())
            3 -> IconTriad(0xFF38BDF8.toInt(), 0xFF6D28D9.toInt(), 0xFF34D399.toInt())
            4 -> IconTriad(0xFFFB7185.toInt(), 0xFF475569.toInt(), 0xFFDC2626.toInt())
            else -> IconTriad(accentColor, 0xFF4F46E5.toInt(), 0xFFFBBF24.toInt())
        }
    }

    private fun withAlpha(color: Int, alpha01: Float): Int {
        val a = (alpha01.coerceIn(0f, 1f) * 255f).toInt()
        return (color and 0x00FFFFFF) or (a shl 24)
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
        return when (packIndex.coerceIn(0, 7)) {
            PACK_ISOMETRIC_DIORAMA -> {
                val p = intArrayOf(
                    0xFF4F46E5.toInt(), 0xFF0EA5E9.toInt(), 0xFF10B981.toInt(),
                    0xFFF59E0B.toInt(), 0xFFEF4444.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(p[roleIndex.mod(p.size)], isLight)
            }
            PACK_CANDY_LACQUER -> {
                val p = intArrayOf(
                    0xFFE879F9.toInt(), 0xFF38BDF8.toInt(), 0xFF4ADE80.toInt(),
                    0xFFFACC15.toInt(), 0xFFFB7185.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(p[roleIndex.mod(p.size)], isLight)
            }
            PACK_STAINED_GLASS -> {
                val p = intArrayOf(
                    0xFF6366F1.toInt(), 0xFF2DD4BF.toInt(), 0xFF0D9488.toInt(),
                    0xFFC084FC.toInt(), 0xFFEC4899.toInt()
                )
                val readable = ThemeHelper.getReadableAccentForSurface(p[roleIndex.mod(p.size)], isLight)
                withAlpha(readable, if (isLight) 0.90f else 0.92f)
            }
            PACK_CYBER_HOLOGRAM -> {
                val p = intArrayOf(
                    0xFF00F0FF.toInt(), 0xFFFF2A85.toInt(), 0xFF39FF14.toInt(),
                    0xFFFCEE0A.toInt(), 0xFFA855F7.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(p[roleIndex.mod(p.size)], isLight)
            }
            PACK_TACTILE_CLAY -> {
                val p = intArrayOf(
                    0xFFC4B5FD.toInt(), 0xFF7DD3FC.toInt(), 0xFF86EFAC.toInt(),
                    0xFFFCD34D.toInt(), 0xFFF9A8D4.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(p[roleIndex.mod(p.size)], isLight)
            }
            PACK_HOROLOGY_MICROGEAR -> {
                val p = intArrayOf(
                    0xFFF59E0B.toInt(), 0xFFD4AF37.toInt(), 0xFFB45309.toInt(),
                    0xFFFBBF24.toInt(), 0xFFD97706.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(p[roleIndex.mod(p.size)], isLight)
            }
            PACK_OBSIDIAN_PLASMA -> {
                val p = intArrayOf(
                    0xFF9333EA.toInt(), 0xFF06B6D4.toInt(), 0xFF10B981.toInt(),
                    0xFFEC4899.toInt(), 0xFFE11D48.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(p[roleIndex.mod(p.size)], isLight)
            }
            else -> {
                val p = intArrayOf(
                    accentColor, 0xFF06B6D4.toInt(), 0xFF10B981.toInt(),
                    0xFFF59E0B.toInt(), 0xFFEC4899.toInt()
                )
                ThemeHelper.getReadableAccentForSurface(p[roleIndex.mod(p.size)], isLight)
            }
        }
    }

    /**
     * Strictly square, centered volumetric 3D STORM PRISM 5.0.0 shell drawable.
     * Prevents aspect stretching and renders identical optical framing across all 8 packs.
     */
    class StormPrismIconDrawable(
        val baseDrawable: Drawable,
        val roleIndex: Int,
        val packIndex: Int,
        val isLight: Boolean,
        val accentColor: Int
    ) : Drawable() {
        private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeCap = Paint.Cap.ROUND
            strokeJoin = Paint.Join.ROUND
        }
        private val tmpRect = RectF()
        private val tmpPath = Path()
        private val innerRect = Rect()
        private val triad = resolveTriad(roleIndex, accentColor)
        private val glyphDrawable: Drawable = baseDrawable.constantState?.newDrawable()?.mutate()
            ?: baseDrawable.mutate()
        private var drawAlpha = 255

        override fun draw(canvas: Canvas) {
            val b = bounds
            if (b.isEmpty) return
            val side = min(b.width(), b.height()).toFloat()
            if (side < 2f) return
            val left = b.left + (b.width() - side) * 0.5f
            val top = b.top + (b.height() - side) * 0.5f
            val s = side / 24f

            canvas.save()
            canvas.translate(left, top)
            canvas.scale(s, s)

            val c1 = triad.c1
            val c2 = triad.c2
            val c3 = triad.c3
            val pk = packIndex.coerceIn(0, 7)
            var glyphScale = 0.62f
            var glyphOffsetY = 0f

            when (pk) {
                PACK_ISOMETRIC_DIORAMA -> {
                    glyphScale = 0.54f
                    glyphOffsetY = -2.4f
                    drawPoly(canvas, floatArrayOf(12f, 17.2f, 22.4f, 20.2f, 12f, 23.2f, 1.6f, 20.2f), withAlpha(0xFF020617.toInt(), 0.55f))
                    fillPaint.shader = LinearGradient(1.6f, 10.8f, 22.4f, 20.4f, 0xFF334155.toInt(), 0xFF172033.toInt(), Shader.TileMode.CLAMP)
                    drawPolyPath(canvas, floatArrayOf(12f, 10.8f, 22.4f, 15.6f, 12f, 20.4f, 1.6f, 15.6f))
                    canvas.drawPath(tmpPath, fillPaint)
                    fillPaint.shader = null
                    strokePaint.color = c1
                    strokePaint.strokeWidth = 0.6f
                    canvas.drawPath(tmpPath, strokePaint)
                    fillPaint.shader = LinearGradient(1.6f, 15.6f, 12f, 22.8f, c1, c2, Shader.TileMode.CLAMP)
                    drawPolyPath(canvas, floatArrayOf(1.6f, 15.6f, 12f, 20.4f, 12f, 22.8f, 1.6f, 18f))
                    canvas.drawPath(tmpPath, fillPaint)
                    fillPaint.shader = LinearGradient(12f, 15.6f, 22.4f, 22.8f, c2, 0xFF090D16.toInt(), Shader.TileMode.CLAMP)
                    drawPolyPath(canvas, floatArrayOf(22.4f, 15.6f, 12f, 20.4f, 12f, 22.8f, 22.4f, 18f))
                    canvas.drawPath(tmpPath, fillPaint)
                    fillPaint.shader = null
                    tmpRect.set(5.8f, 13.4f, 18.2f, 18.2f)
                    fillPaint.color = withAlpha(0xFF020617.toInt(), 0.44f)
                    canvas.drawOval(tmpRect, fillPaint)
                    fillPaint.color = withAlpha(0xFF090D1C.toInt(), 0.72f)
                    canvas.drawCircle(12f, 9.8f, 6.8f, fillPaint)
                    strokePaint.color = withAlpha(c1, 0.55f)
                    strokePaint.strokeWidth = 0.45f
                    canvas.drawCircle(12f, 9.8f, 6.8f, strokePaint)
                }
                PACK_CANDY_LACQUER -> {
                    glyphScale = 0.58f
                    glyphOffsetY = -0.8f
                    tmpRect.set(1.5f, 2.8f, 22.5f, 22.8f)
                    fillPaint.color = withAlpha(0xFF020617.toInt(), 0.56f)
                    canvas.drawRoundRect(tmpRect, 4.8f, 4.8f, fillPaint)
                    tmpRect.set(1.5f, 2.2f, 22.5f, 22.2f)
                    fillPaint.color = c2
                    canvas.drawRoundRect(tmpRect, 4.8f, 4.8f, fillPaint)
                    tmpRect.set(1.5f, 1.2f, 22.5f, 21.2f)
                    tmpPath.reset()
                    tmpPath.addRoundRect(tmpRect, 4.8f, 4.8f, Path.Direction.CW)
                    canvas.save()
                    canvas.clipPath(tmpPath)
                    fillPaint.shader = LinearGradient(12f, 1.2f, 12f, 21.2f, c1, c2, Shader.TileMode.CLAMP)
                    canvas.drawRect(tmpRect, fillPaint)
                    fillPaint.shader = null
                    fillPaint.color = withAlpha(0xFF020617.toInt(), 0.28f)
                    canvas.drawRect(tmpRect, fillPaint)
                    fillPaint.color = withAlpha(Color.WHITE, 0.30f)
                    canvas.drawOval(1.5f, -2.0f, 22.5f, 7.6f, fillPaint)
                    fillPaint.color = withAlpha(0xFF020617.toInt(), 0.42f)
                    canvas.drawCircle(12f, 11.2f, 7.4f, fillPaint)
                    canvas.restore()
                    strokePaint.color = withAlpha(Color.WHITE, 0.66f)
                    strokePaint.strokeWidth = 0.72f
                    tmpRect.set(1.7f, 1.4f, 22.3f, 21.0f)
                    canvas.drawRoundRect(tmpRect, 4.6f, 4.6f, strokePaint)
                }
                PACK_STAINED_GLASS -> {
                    glyphScale = 0.56f
                    tmpRect.set(1.25f, 1.25f, 22.75f, 22.75f)
                    fillPaint.color = 0xFF0B101E.toInt()
                    canvas.drawRoundRect(tmpRect, 4.2f, 4.2f, fillPaint)
                    strokePaint.color = 0xFF64748B.toInt()
                    strokePaint.strokeWidth = 0.8f
                    canvas.drawRoundRect(tmpRect, 4.2f, 4.2f, strokePaint)
                    tmpRect.set(2.2f, 2.2f, 21.8f, 21.8f)
                    tmpPath.reset()
                    tmpPath.addRoundRect(tmpRect, 3.4f, 3.4f, Path.Direction.CW)
                    canvas.save()
                    canvas.clipPath(tmpPath)
                    drawPoly(canvas, floatArrayOf(2f, 2f, 12f, 2f, 12f, 12f, 2f, 12f), c1)
                    drawPoly(canvas, floatArrayOf(12f, 2f, 22f, 2f, 22f, 12f, 12f, 12f), c2)
                    drawPoly(canvas, floatArrayOf(2f, 12f, 12f, 12f, 12f, 22f, 2f, 22f), c2)
                    drawPoly(canvas, floatArrayOf(12f, 12f, 22f, 12f, 22f, 22f, 12f, 22f), c1)
                    drawPoly(canvas, floatArrayOf(12f, 2f, 22f, 12f, 12f, 22f, 2f, 12f), withAlpha(c3, 0.88f))
                    drawPoly(canvas, floatArrayOf(12f, 2f, 22f, 12f, 12f, 12f, 2f, 12f), withAlpha(Color.WHITE, 0.11f))
                    strokePaint.color = withAlpha(0xFF090D16.toInt(), 0.58f)
                    strokePaint.strokeWidth = 0.65f
                    canvas.drawLine(12f, 2f, 12f, 22f, strokePaint)
                    canvas.drawLine(2f, 12f, 22f, 12f, strokePaint)
                    fillPaint.color = withAlpha(0xFF050814.toInt(), 0.54f)
                    canvas.drawCircle(12f, 12f, 7.5f, fillPaint)
                    canvas.restore()
                    strokePaint.color = withAlpha(Color.WHITE, 0.50f)
                    strokePaint.strokeWidth = 0.6f
                    canvas.drawRoundRect(tmpRect, 3.4f, 3.4f, strokePaint)
                }
                PACK_CYBER_HOLOGRAM -> {
                    glyphScale = 0.60f
                    tmpRect.set(1.3f, 1.3f, 22.7f, 22.7f)
                    fillPaint.shader = LinearGradient(1.3f, 1.3f, 22.7f, 22.7f, 0xFF0B1122.toInt(), 0xFF03050C.toInt(), Shader.TileMode.CLAMP)
                    canvas.drawRoundRect(tmpRect, 3.4f, 3.4f, fillPaint)
                    fillPaint.shader = RadialGradient(12f, 12f, 8.4f, withAlpha(c1, 0.34f), Color.TRANSPARENT, Shader.TileMode.CLAMP)
                    canvas.drawCircle(12f, 12f, 8.4f, fillPaint)
                    fillPaint.shader = null
                    strokePaint.color = withAlpha(c1, 0.74f)
                    strokePaint.strokeWidth = 0.8f
                    canvas.drawRoundRect(tmpRect, 3.4f, 3.4f, strokePaint)
                    strokePaint.color = c3
                    strokePaint.strokeWidth = 1.05f
                    canvas.drawLine(3.1f, 6f, 3.1f, 3.1f, strokePaint)
                    canvas.drawLine(3.1f, 3.1f, 6f, 3.1f, strokePaint)
                    canvas.drawLine(18f, 3.1f, 20.9f, 3.1f, strokePaint)
                    canvas.drawLine(20.9f, 3.1f, 20.9f, 6f, strokePaint)
                    canvas.drawLine(20.9f, 18f, 20.9f, 20.9f, strokePaint)
                    canvas.drawLine(20.9f, 20.9f, 18f, 20.9f, strokePaint)
                    canvas.drawLine(6f, 20.9f, 3.1f, 20.9f, strokePaint)
                    canvas.drawLine(3.1f, 20.9f, 3.1f, 18f, strokePaint)
                }
                PACK_TACTILE_CLAY -> {
                    glyphScale = 0.58f
                    tmpRect.set(1.5f, 2.5f, 22.5f, 23.1f)
                    fillPaint.color = withAlpha(0xFF020617.toInt(), 0.42f)
                    canvas.drawRoundRect(tmpRect, 6.0f, 6.0f, fillPaint)
                    tmpRect.set(1.5f, 1.5f, 22.5f, 22.5f)
                    fillPaint.shader = RadialGradient(12f, 8f, 16f, intArrayOf(0xFFEFF6FF.toInt(), c1, c2), floatArrayOf(0f, 0.32f, 1f), Shader.TileMode.CLAMP)
                    canvas.drawRoundRect(tmpRect, 6.0f, 6.0f, fillPaint)
                    fillPaint.shader = null
                    fillPaint.color = withAlpha(0xFF020617.toInt(), 0.42f)
                    canvas.drawCircle(12f, 12f, 7.5f, fillPaint)
                    strokePaint.color = withAlpha(Color.WHITE, 0.38f)
                    strokePaint.strokeWidth = 0.85f
                    tmpRect.set(2.1f, 2.1f, 21.9f, 21.9f)
                    canvas.drawRoundRect(tmpRect, 5.3f, 5.3f, strokePaint)
                }
                PACK_HOROLOGY_MICROGEAR -> {
                    glyphScale = 0.54f
                    fillPaint.color = withAlpha(0xFF020617.toInt(), 0.60f)
                    canvas.drawCircle(12f, 12.7f, 10.6f, fillPaint)
                    fillPaint.shader = LinearGradient(1.4f, 1.4f, 22.6f, 22.6f, 0xFFFDE6C4.toInt(), 0xFF7C3F21.toInt(), Shader.TileMode.CLAMP)
                    canvas.drawCircle(12f, 12f, 10.6f, fillPaint)
                    fillPaint.shader = RadialGradient(12f, 9.6f, 11.0f, intArrayOf(c2, 0xFF0D1426.toInt(), 0xFF04070F.toInt()), floatArrayOf(0f, 0.68f, 1f), Shader.TileMode.CLAMP)
                    canvas.drawCircle(12f, 12f, 9.2f, fillPaint)
                    fillPaint.shader = null
                    strokePaint.color = 0xFFFEF08A.toInt()
                    strokePaint.strokeWidth = 0.38f
                    canvas.drawCircle(12f, 12f, 9.2f, strokePaint)
                    for (i in 0 until 12) {
                        val rad = Math.toRadians(i * 30.0)
                        val sx = 12f + sin(rad).toFloat() * 9.0f
                        val sy = 12f - cos(rad).toFloat() * 9.0f
                        val len = if (i % 3 == 0) 1.7f else 0.95f
                        val ex = 12f + sin(rad).toFloat() * (9.0f - len)
                        val ey = 12f - cos(rad).toFloat() * (9.0f - len)
                        strokePaint.color = if (i % 3 == 0) 0xFFFDE68A.toInt() else 0xFF94A3B8.toInt()
                        strokePaint.strokeWidth = if (i % 3 == 0) 0.85f else 0.45f
                        canvas.drawLine(sx, sy, ex, ey, strokePaint)
                    }
                    fillPaint.color = 0xFFFB7185.toInt()
                    canvas.drawCircle(12f, 5.4f, 0.62f, fillPaint)
                    canvas.drawCircle(12f, 18.6f, 0.62f, fillPaint)
                }
                PACK_OBSIDIAN_PLASMA -> {
                    glyphScale = 0.58f
                    fillPaint.shader = LinearGradient(1.4f, 1.4f, 22.6f, 22.6f, 0xFF272E40.toInt(), 0xFF05070C.toInt(), Shader.TileMode.CLAMP)
                    drawPolyPath(canvas, floatArrayOf(5.6f, 1.4f, 18.4f, 1.4f, 22.6f, 5.6f, 22.6f, 18.4f, 18.4f, 22.6f, 5.6f, 22.6f, 1.4f, 18.4f, 1.4f, 5.6f))
                    canvas.drawPath(tmpPath, fillPaint)
                    fillPaint.shader = null
                    strokePaint.color = c1
                    strokePaint.strokeWidth = 0.85f
                    canvas.drawPath(tmpPath, strokePaint)
                    fillPaint.color = 0xFF070A12.toInt()
                    drawPolyPath(canvas, floatArrayOf(6.8f, 3.4f, 17.2f, 3.4f, 20.6f, 6.8f, 20.6f, 17.2f, 17.2f, 20.6f, 6.8f, 20.6f, 3.4f, 17.2f, 3.4f, 6.8f))
                    canvas.drawPath(tmpPath, fillPaint)
                    fillPaint.shader = RadialGradient(12f, 12f, 8.2f, intArrayOf(withAlpha(Color.WHITE, 0.45f), withAlpha(c1, 0.72f), withAlpha(c3, 0.52f), Color.TRANSPARENT), floatArrayOf(0f, 0.28f, 0.62f, 1f), Shader.TileMode.CLAMP)
                    canvas.drawCircle(12f, 12f, 8.2f, fillPaint)
                    fillPaint.shader = null
                    fillPaint.color = withAlpha(0xFF050814.toInt(), 0.40f)
                    canvas.drawCircle(12f, 12f, 6.8f, fillPaint)
                }
                else -> { // PACK_PRISM_CRYSTAL (default, strictly symmetric)
                    glyphScale = 0.58f
                    tmpRect.set(1.0f, 1.0f, 23.0f, 23.0f)
                    tmpPath.reset()
                    tmpPath.addRoundRect(tmpRect, 4.5f, 4.5f, Path.Direction.CW)
                    canvas.save()
                    canvas.clipPath(tmpPath)
                    val topCol = Color.rgb((Color.red(c1) + 0x1E) / 2, (Color.green(c1) + 0x29) / 2, (Color.blue(c1) + 0x3B) / 2)
                    fillPaint.shader = LinearGradient(12f, 1.0f, 12f, 23.0f, topCol, 0xFF090F20.toInt(), Shader.TileMode.CLAMP)
                    canvas.drawRect(tmpRect, fillPaint)
                    fillPaint.shader = RadialGradient(12f, 12f, 9.6f, intArrayOf(withAlpha(c1, 0.34f), withAlpha(c3, 0.14f), Color.TRANSPARENT), floatArrayOf(0f, 0.65f, 1f), Shader.TileMode.CLAMP)
                    canvas.drawCircle(12f, 12f, 9.6f, fillPaint)
                    fillPaint.shader = null
                    fillPaint.color = withAlpha(Color.WHITE, 0.095f)
                    canvas.drawRect(1.0f, 1.0f, 23.0f, 12.0f, fillPaint)
                    fillPaint.color = withAlpha(0xFF050814.toInt(), 0.41f)
                    canvas.drawCircle(12f, 12f, 7.8f, fillPaint)
                    canvas.restore()
                    strokePaint.shader = LinearGradient(12f, 1.25f, 12f, 22.75f, withAlpha(Color.WHITE, 0.88f), c3, Shader.TileMode.CLAMP)
                    strokePaint.strokeWidth = 0.95f
                    tmpRect.set(1.25f, 1.25f, 22.75f, 22.75f)
                    canvas.drawRoundRect(tmpRect, 4.3f, 4.3f, strokePaint)
                    strokePaint.shader = null
                    strokePaint.color = withAlpha(Color.WHITE, 0.82f)
                    strokePaint.strokeWidth = 0.65f
                    canvas.drawLine(6.5f, 2.0f, 17.5f, 2.0f, strokePaint)
                }
            }

            // Draw inner vector glyph centered strictly inside the 24x24 square shell (aspect-preserving)
            canvas.restore()
            val gMax = (side * glyphScale).coerceAtLeast(1f)
            val iw = glyphDrawable.intrinsicWidth
            val ih = glyphDrawable.intrinsicHeight
            val gw: Int
            val gh: Int
            if (iw > 0 && ih > 0) {
                val sc = gMax / maxOf(iw, ih).toFloat()
                gw = kotlin.math.round(iw * sc).toInt().coerceAtLeast(1)
                gh = kotlin.math.round(ih * sc).toInt().coerceAtLeast(1)
            } else {
                gw = kotlin.math.round(gMax).toInt().coerceAtLeast(1)
                gh = kotlin.math.round(gMax).toInt().coerceAtLeast(1)
            }
            val gx = kotlin.math.round(left + (side - gw) * 0.5f).toInt()
            val gy = kotlin.math.round(top + (side - gh) * 0.5f + glyphOffsetY * s).toInt()
            innerRect.set(gx, gy, gx + gw, gy + gh)
            glyphDrawable.bounds = innerRect
            glyphDrawable.setTint(Color.WHITE)
            glyphDrawable.alpha = drawAlpha
            glyphDrawable.draw(canvas)
        }

        private fun drawPolyPath(canvas: Canvas, pts: FloatArray) {
            tmpPath.reset()
            tmpPath.moveTo(pts[0], pts[1])
            var i = 2
            while (i < pts.size) {
                tmpPath.lineTo(pts[i], pts[i + 1])
                i += 2
            }
            tmpPath.close()
        }

        private fun drawPoly(canvas: Canvas, pts: FloatArray, color: Int) {
            drawPolyPath(canvas, pts)
            fillPaint.shader = null
            fillPaint.color = color
            canvas.drawPath(tmpPath, fillPaint)
        }

        override fun setAlpha(alpha: Int) {
            drawAlpha = alpha
            invalidateSelf()
        }

        override fun setColorFilter(colorFilter: ColorFilter?) {
            glyphDrawable.colorFilter = colorFilter
            invalidateSelf()
        }

        @Deprecated("Deprecated in Java")
        override fun getOpacity(): Int = PixelFormat.TRANSLUCENT

        override fun getIntrinsicWidth(): Int = baseDrawable.intrinsicWidth.coerceAtLeast(24)
        override fun getIntrinsicHeight(): Int = baseDrawable.intrinsicHeight.coerceAtLeast(24)
    }

    fun applyToImageView(iv: ImageView, idName: String, packIndex: Int, isLight: Boolean, accent: Int) {
        val current = iv.drawable ?: return
        val base = (current as? StormPrismIconDrawable)?.baseDrawable ?: current
        if (isChromeOnlyKey(idName)) {
            if (current is StormPrismIconDrawable) {
                iv.setImageDrawable(base)
            }
            val tint = resolveIconTint(resolveRole(idName), packIndex, isLight, accent)
            iv.imageTintList = ColorStateList.valueOf(tint)
            iv.alpha = 1.0f
            return
        }
        val role = resolveRole(idName)
        iv.scaleType = ImageView.ScaleType.FIT_CENTER
        iv.imageTintList = null
        iv.alpha = 1.0f
        iv.setImageDrawable(StormPrismIconDrawable(base, role, packIndex.coerceIn(0, 7), isLight, accent))
    }

    fun applyToButton(btn: MaterialButton, idName: String, packIndex: Int, isLight: Boolean, accent: Int) {
        val current = btn.icon ?: return
        val base = (current as? StormPrismIconDrawable)?.baseDrawable ?: current
        if (isChromeOnlyKey(idName)) {
            if (current is StormPrismIconDrawable) {
                btn.icon = base
            }
            val bgTint = btn.backgroundTintList?.defaultColor ?: Color.TRANSPARENT
            if (bgTint != Color.TRANSPARENT && Color.alpha(bgTint) > 180) {
                val luma = 0.299 * Color.red(bgTint) + 0.587 * Color.green(bgTint) + 0.114 * Color.blue(bgTint)
                if (luma < 140.0) {
                    btn.iconTint = ColorStateList.valueOf(Color.WHITE)
                    return
                }
            }
            btn.iconTint = ColorStateList.valueOf(resolveIconTint(resolveRole(idName), packIndex, isLight, accent))
            return
        }
        val role = resolveRole(idName)
        btn.iconTint = null
        btn.icon = StormPrismIconDrawable(base, role, packIndex.coerceIn(0, 7), isLight, accent)
    }
}
