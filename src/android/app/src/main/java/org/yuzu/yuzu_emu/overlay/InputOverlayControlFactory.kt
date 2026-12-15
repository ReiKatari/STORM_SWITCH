// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.overlay

import android.app.Activity
import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Point
import android.graphics.RadialGradient
import android.graphics.Rect
import android.graphics.Shader
import android.graphics.drawable.VectorDrawable
import android.os.Build
import androidx.core.content.ContextCompat
import androidx.window.layout.WindowMetricsCalculator
import kotlin.math.max
import kotlin.math.min
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.features.input.model.NativeAnalog
import org.yuzu.yuzu_emu.features.input.model.NativeButton
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.overlay.model.OverlayControl
import org.yuzu.yuzu_emu.overlay.model.OverlayControlData
import org.yuzu.yuzu_emu.overlay.model.OverlayLayout
import org.yuzu.yuzu_emu.overlay.model.OverlayRenderStyle
import org.yuzu.yuzu_emu.overlay.model.OverlayTheme
import org.yuzu.yuzu_emu.utils.NativeConfig

internal object InputOverlayControlFactory {

    private data class ButtonOverlaySpec(
        val defaultResId: Int,
        val pressedResId: Int,
        val button: NativeButton
    )

    private val buttonSpecs: Map<String, ButtonOverlaySpec> = mapOf(
        OverlayControl.BUTTON_A.id to ButtonOverlaySpec(R.drawable.facebutton_a, R.drawable.facebutton_a_depressed, NativeButton.A),
        OverlayControl.BUTTON_B.id to ButtonOverlaySpec(R.drawable.facebutton_b, R.drawable.facebutton_b_depressed, NativeButton.B),
        OverlayControl.BUTTON_X.id to ButtonOverlaySpec(R.drawable.facebutton_x, R.drawable.facebutton_x_depressed, NativeButton.X),
        OverlayControl.BUTTON_Y.id to ButtonOverlaySpec(R.drawable.facebutton_y, R.drawable.facebutton_y_depressed, NativeButton.Y),
        OverlayControl.BUTTON_PLUS.id to ButtonOverlaySpec(R.drawable.facebutton_plus, R.drawable.facebutton_plus_depressed, NativeButton.Plus),
        OverlayControl.BUTTON_MINUS.id to ButtonOverlaySpec(R.drawable.facebutton_minus, R.drawable.facebutton_minus_depressed, NativeButton.Minus),
        OverlayControl.BUTTON_HOME.id to ButtonOverlaySpec(R.drawable.facebutton_home, R.drawable.facebutton_home_depressed, NativeButton.Home),
        OverlayControl.BUTTON_CAPTURE.id to ButtonOverlaySpec(R.drawable.facebutton_screenshot, R.drawable.facebutton_screenshot_depressed, NativeButton.Capture),
        OverlayControl.BUTTON_L.id to ButtonOverlaySpec(R.drawable.l_shoulder, R.drawable.l_shoulder_depressed, NativeButton.L),
        OverlayControl.BUTTON_R.id to ButtonOverlaySpec(R.drawable.r_shoulder, R.drawable.r_shoulder_depressed, NativeButton.R),
        OverlayControl.BUTTON_ZL.id to ButtonOverlaySpec(R.drawable.zl_trigger, R.drawable.zl_trigger_depressed, NativeButton.ZL),
        OverlayControl.BUTTON_ZR.id to ButtonOverlaySpec(R.drawable.zr_trigger, R.drawable.zr_trigger_depressed, NativeButton.ZR),
        OverlayControl.BUTTON_STICK_L.id to ButtonOverlaySpec(R.drawable.button_l3, R.drawable.button_l3_depressed, NativeButton.LStick),
        OverlayControl.BUTTON_STICK_R.id to ButtonOverlaySpec(R.drawable.button_r3, R.drawable.button_r3_depressed, NativeButton.RStick),
        OverlayControl.BUTTON_GL.id to ButtonOverlaySpec(R.drawable.l_shoulder, R.drawable.l_shoulder_depressed, NativeButton.L),
        OverlayControl.BUTTON_GR.id to ButtonOverlaySpec(R.drawable.r_shoulder, R.drawable.r_shoulder_depressed, NativeButton.R),
        OverlayControl.BUTTON_SL.id to ButtonOverlaySpec(R.drawable.facebutton_plus, R.drawable.facebutton_plus_depressed, NativeButton.SLLeft),
        OverlayControl.BUTTON_SR.id to ButtonOverlaySpec(R.drawable.facebutton_plus, R.drawable.facebutton_plus_depressed, NativeButton.SRLeft),
        OverlayControl.BUTTON_REWIND.id to ButtonOverlaySpec(R.drawable.facebutton_minus, R.drawable.facebutton_minus_depressed, NativeButton.Minus),
        OverlayControl.BUTTON_FAST_FORWARD.id to ButtonOverlaySpec(R.drawable.ic_storm_hud_fps, R.drawable.ic_storm_hud_fps, NativeButton.Plus),
        OverlayControl.BUTTON_FRAME_STEP.id to ButtonOverlaySpec(R.drawable.facebutton_screenshot, R.drawable.facebutton_screenshot_depressed, NativeButton.Capture),
        OverlayControl.BUTTON_QUICK_SAVE.id to ButtonOverlaySpec(R.drawable.ic_storm_hud_quicksave, R.drawable.ic_storm_hud_quicksave, NativeButton.A),
        OverlayControl.BUTTON_QUICK_LOAD.id to ButtonOverlaySpec(R.drawable.ic_storm_hud_quickload, R.drawable.ic_storm_hud_quickload, NativeButton.B),
        OverlayControl.BUTTON_AI_TRANSLATOR.id to ButtonOverlaySpec(R.drawable.ic_storm_hud_translate, R.drawable.ic_storm_hud_translate, NativeButton.X),
        OverlayControl.BUTTON_AUTO_FIX.id to ButtonOverlaySpec(R.drawable.ic_build, R.drawable.ic_build, NativeButton.Y),
        OverlayControl.BUTTON_TURBO_HOLD.id to ButtonOverlaySpec(R.drawable.facebutton_plus, R.drawable.facebutton_plus_depressed, NativeButton.Plus),
        OverlayControl.BUTTON_PAUSE_COOLING.id to ButtonOverlaySpec(R.drawable.ic_storm_hud_temp, R.drawable.ic_storm_hud_temp, NativeButton.Capture),
        OverlayControl.BUTTON_GAME_CHAT.id to ButtonOverlaySpec(R.drawable.ic_chat, R.drawable.ic_chat, NativeButton.Minus),
        OverlayControl.BUTTON_GYRO_TOGGLE.id to ButtonOverlaySpec(R.drawable.ic_controller, R.drawable.ic_controller, NativeButton.Home),
        OverlayControl.BUTTON_MOUSE_MODE.id to ButtonOverlaySpec(R.drawable.ic_options, R.drawable.ic_options, NativeButton.Capture),
        OverlayControl.BUTTON_MACRO_M1.id to ButtonOverlaySpec(R.drawable.ic_code, R.drawable.ic_code, NativeButton.Minus),
        OverlayControl.BUTTON_HIDE_HUD.id to ButtonOverlaySpec(R.drawable.ic_options, R.drawable.ic_options, NativeButton.Capture)
    )

    fun addOverlayControls(overlay: InputOverlay, layout: OverlayLayout) {
        val context = overlay.context
        val prefs = androidx.preference.PreferenceManager.getDefaultSharedPreferences(context)
        if (prefs.getInt(InputOverlay.OVERLAY_SHOULDER_FIX_KEY, 0) < InputOverlay.OVERLAY_LAYOUT_VERSION ||
            !prefs.getBoolean("storm_overlay_shoulder_y_v20_5", false)
        ) {
            overlay.migrateShoulderAndStickControls()
            prefs.edit()
                .putInt(InputOverlay.OVERLAY_SHOULDER_FIX_KEY, InputOverlay.OVERLAY_LAYOUT_VERSION)
                .putBoolean("storm_overlay_shoulder_y_v20_5", true)
                .apply()
        }
        val windowSize = getSafeScreenSize(context, Pair(overlay.measuredWidth, overlay.measuredHeight))
        val overlayControlData = NativeConfig.getOverlayControlData()
        for (data in overlayControlData) {
            if (!data.enabled) {
                continue
            }

            val position = data.positionFromLayout(layout)
            when (data.id) {
                OverlayControl.STICK_L.id -> {
                    overlay.overlayJoysticks.add(
                        initializeOverlayJoystick(
                            context,
                            windowSize,
                            R.drawable.joystick_range,
                            R.drawable.joystick,
                            R.drawable.joystick_depressed,
                            NativeAnalog.LStick,
                            NativeButton.LStick,
                            data,
                            position
                        )
                    )
                }

                OverlayControl.STICK_R.id -> {
                    overlay.overlayJoysticks.add(
                        initializeOverlayJoystick(
                            context,
                            windowSize,
                            R.drawable.joystick_range,
                            R.drawable.joystick,
                            R.drawable.joystick_depressed,
                            NativeAnalog.RStick,
                            NativeButton.RStick,
                            data,
                            position
                        )
                    )
                }

                OverlayControl.COMBINED_DPAD.id -> {
                    overlay.overlayDpads.add(
                        initializeOverlayDpad(
                            context,
                            windowSize,
                            R.drawable.dpad_standard,
                            R.drawable.dpad_standard_cardinal_depressed,
                            R.drawable.dpad_standard_diagonal_depressed,
                            position
                        )
                    )
                }

                else -> {
                    val spec = buttonSpecs[data.id] ?: continue
                    overlay.overlayButtons.add(
                        initializeOverlayButton(
                            context,
                            windowSize,
                            spec.defaultResId,
                            spec.pressedResId,
                            spec.button,
                            data,
                            position
                        )
                    )
                }
            }
        }
    }

    /**
     * Generates a volumetric 3D styled bitmap with theme-specific coloring.
     */
    fun getBitmap(
        context: Context,
        drawableId: Int,
        scale: Float,
        isPressed: Boolean = false,
        isRightSide: Boolean = false
    ): Bitmap {
        val rawDrawable = ContextCompat.getDrawable(context, drawableId)
            ?: return Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888)
        val vectorDrawable = (rawDrawable.constantState?.newDrawable()?.mutate() ?: rawDrawable) as VectorDrawable

        val currentTheme = OverlayTheme.fromId(IntSetting.OVERLAY_SKIN_THEME.getInt())
        val targetColor = if (currentTheme == OverlayTheme.CLASSIC_SWITCH ||
            currentTheme == OverlayTheme.SWITCH_2_PRO_MAGNETIC
        ) {
            if (isPressed) {
                if (isRightSide) 0xFFFF6B5B.toInt() else 0xFF4DE8FF.toInt()
            } else if (isRightSide) {
                0xFFFF4B3A.toInt()
            } else {
                0xFF00C3E3.toInt()
            }
        } else {
            if (isPressed) currentTheme.colorPressed else currentTheme.colorDefault
        }
        vectorDrawable.setTint(targetColor)

        val bitmap = Bitmap.createBitmap(
            (vectorDrawable.intrinsicWidth * scale).toInt().coerceAtLeast(1),
            (vectorDrawable.intrinsicHeight * scale).toInt().coerceAtLeast(1),
            Bitmap.Config.ARGB_8888
        )

        val dm = context.resources.displayMetrics
        val minScreenDimension = min(dm.widthPixels, dm.heightPixels)

        val maxBitmapDimension = max(bitmap.width, bitmap.height)
        val bitmapScale = scale * minScreenDimension / maxBitmapDimension

        val scaledBitmap = Bitmap.createScaledBitmap(
            bitmap,
            (bitmap.width * bitmapScale).toInt().coerceAtLeast(1),
            (bitmap.height * bitmapScale).toInt().coerceAtLeast(1),
            true
        )

        val canvas = Canvas(scaledBitmap)
        val w = canvas.width.toFloat()
        val h = canvas.height.toFloat()
        val radius = min(w, h) / 2f
        val cx = w / 2f
        val cy = h / 2f

        val paint = Paint(Paint.ANTI_ALIAS_FLAG)

        if (w > h * 1.3f) {
            vectorDrawable.setBounds(0, 0, canvas.width, canvas.height)
            vectorDrawable.alpha = if (isPressed) 255 else 225
            vectorDrawable.draw(canvas)
            return scaledBitmap
        }

        drawThemeButtonBody(canvas, paint, currentTheme, targetColor, isPressed, cx, cy, radius)

        // Center icon / letter with high-contrast emboss
        val iconInset = (radius * 0.17f).toInt()
        vectorDrawable.setBounds(iconInset, iconInset, (w - iconInset).toInt(), (h - iconInset).toInt())
        vectorDrawable.alpha = if (isPressed) 255 else 215
        vectorDrawable.draw(canvas)

        return scaledBitmap
    }

    private fun drawThemeButtonBody(
        canvas: Canvas,
        paint: Paint,
        currentTheme: OverlayTheme,
        targetColor: Int,
        isPressed: Boolean,
        cx: Float,
        cy: Float,
        radius: Float
    ) {
        when (currentTheme.renderStyle) {
            OverlayRenderStyle.ARCADE_CANDY_3D -> {
                paint.style = Paint.Style.FILL
                paint.color = 0x55000000.toInt()
                canvas.drawCircle(cx, cy + radius * 0.12f, radius * 0.95f, paint)

                val candyTop = if (isPressed) ((0xEE shl 24) or (targetColor and 0x00FFFFFF)) else ((0xCC shl 24) or (targetColor and 0x00FFFFFF))
                val candyBottom = if (isPressed) 0xFF180A10.toInt() else 0xDD200814.toInt()
                paint.shader = RadialGradient(
                    cx - radius * 0.25f, cy - radius * 0.35f, radius * 1.1f,
                    intArrayOf(0xFFFFFFFF.toInt(), candyTop, candyBottom),
                    floatArrayOf(0.0f, 0.35f, 1.0f),
                    Shader.TileMode.CLAMP
                )
                canvas.drawCircle(cx, cy, radius * 0.90f, paint)
                paint.shader = null

                paint.style = Paint.Style.STROKE
                paint.strokeWidth = max(2.5f, radius * 0.08f)
                paint.color = if (isPressed) 0xFFFFFFFF.toInt() else ((0xAA shl 24) or (targetColor and 0x00FFFFFF))
                canvas.drawCircle(cx, cy, radius * 0.88f, paint)

                paint.style = Paint.Style.FILL
                paint.color = 0x66FFFFFF
                canvas.drawOval(cx - radius * 0.55f, cy - radius * 0.65f, cx + radius * 0.15f, cy - radius * 0.35f, paint)
            }

            OverlayRenderStyle.AURORA_GLASS_3D,
            OverlayRenderStyle.FROST_GLASS_3D -> {
                paint.style = Paint.Style.FILL
                paint.color = 0x30000000.toInt()
                canvas.drawCircle(cx, cy + radius * 0.05f, radius * 0.94f, paint)

                val glassTop = if (isPressed) 0x60FFFFFF else 0x35FFFFFF
                val glassBottom = if (isPressed) 0x900B101E.toInt() else 0x550B101E.toInt()
                paint.shader = RadialGradient(
                    cx, cy - radius * 0.30f, radius * 1.15f,
                    intArrayOf(glassTop, ((0x40 shl 24) or (targetColor and 0x00FFFFFF)), glassBottom),
                    floatArrayOf(0.0f, 0.55f, 1.0f),
                    Shader.TileMode.CLAMP
                )
                canvas.drawCircle(cx, cy, radius * 0.90f, paint)
                paint.shader = null

                paint.style = Paint.Style.STROKE
                paint.strokeWidth = max(2.0f, radius * 0.055f)
                paint.color = if (isPressed) targetColor else ((0x80 shl 24) or (targetColor and 0x00FFFFFF))
                canvas.drawCircle(cx, cy, radius * 0.89f, paint)
            }

            OverlayRenderStyle.TITANIUM_TACTICAL,
            OverlayRenderStyle.TITANIUM_MECHA -> {
                paint.style = Paint.Style.FILL
                paint.color = 0x45000000.toInt()
                canvas.drawCircle(cx, cy + radius * 0.08f, radius * 0.94f, paint)

                val metalTop = if (isPressed) 0xE0334155.toInt() else 0xC01E293B.toInt()
                val metalBottom = if (isPressed) 0xF00F172A.toInt() else 0xD00B0F19.toInt()
                paint.shader = RadialGradient(
                    cx - radius * 0.2f, cy - radius * 0.3f, radius * 1.2f,
                    intArrayOf(metalTop, 0xD01E293B.toInt(), metalBottom),
                    floatArrayOf(0.0f, 0.6f, 1.0f),
                    Shader.TileMode.CLAMP
                )
                canvas.drawCircle(cx, cy, radius * 0.91f, paint)
                paint.shader = null

                paint.style = Paint.Style.STROKE
                paint.strokeWidth = max(2.8f, radius * 0.075f)
                paint.color = if (isPressed) targetColor else ((0x99 shl 24) or (targetColor and 0x00FFFFFF))
                canvas.drawCircle(cx, cy, radius * 0.88f, paint)
            }

            OverlayRenderStyle.OLED_GHOST,
            OverlayRenderStyle.FLAT_MINIMAL -> {
                paint.style = Paint.Style.FILL
                paint.color = if (isPressed) 0x60000000.toInt() else 0x30000000.toInt()
                canvas.drawCircle(cx, cy, radius * 0.88f, paint)

                paint.style = Paint.Style.STROKE
                paint.strokeWidth = max(1.8f, radius * 0.045f)
                paint.color = if (isPressed) targetColor else ((0x66 shl 24) or (targetColor and 0x00FFFFFF))
                canvas.drawCircle(cx, cy, radius * 0.88f, paint)
            }

            OverlayRenderStyle.HYRULE_RELIC,
            OverlayRenderStyle.GOLDEN_ORNATE -> {
                paint.style = Paint.Style.FILL
                paint.color = 0x40000000.toInt()
                canvas.drawCircle(cx, cy + radius * 0.08f, radius * 0.94f, paint)

                val goldTop = if (isPressed) 0xF0D97706.toInt() else 0xD0B45309.toInt()
                val goldBottom = if (isPressed) 0xF0451A03.toInt() else 0xD0291000.toInt()
                paint.shader = RadialGradient(
                    cx, cy - radius * 0.35f, radius * 1.15f,
                    intArrayOf(0xFFFDE68A.toInt(), goldTop, goldBottom),
                    floatArrayOf(0.0f, 0.45f, 1.0f),
                    Shader.TileMode.CLAMP
                )
                canvas.drawCircle(cx, cy, radius * 0.90f, paint)
                paint.shader = null

                paint.style = Paint.Style.STROKE
                paint.strokeWidth = max(2.5f, radius * 0.07f)
                paint.color = if (isPressed) 0xFFFCD34D.toInt() else 0xCCF59E0B.toInt()
                canvas.drawCircle(cx, cy, radius * 0.88f, paint)
            }

            OverlayRenderStyle.SANCTUARY_BLOOD -> {
                paint.style = Paint.Style.FILL
                paint.color = 0x55000000.toInt()
                canvas.drawCircle(cx, cy + radius * 0.08f, radius * 0.94f, paint)

                val ironTop = if (isPressed) 0xF0450A0A.toInt() else 0xE02E0808.toInt()
                val ironBottom = if (isPressed) 0xF0180202.toInt() else 0xD0100101.toInt()
                paint.shader = RadialGradient(
                    cx, cy - radius * 0.3f, radius * 1.15f,
                    intArrayOf(0xFF991B1B.toInt(), ironTop, ironBottom),
                    floatArrayOf(0.0f, 0.45f, 1.0f),
                    Shader.TileMode.CLAMP
                )
                canvas.drawCircle(cx, cy, radius * 0.90f, paint)
                paint.shader = null

                paint.style = Paint.Style.STROKE
                paint.strokeWidth = max(2.6f, radius * 0.075f)
                paint.color = 0xFFDC2626.toInt()
                canvas.drawCircle(cx, cy, radius * 0.88f, paint)
            }

            OverlayRenderStyle.LIQUID_QUARTZ -> {
                paint.style = Paint.Style.FILL
                paint.color = 0x25000000.toInt()
                canvas.drawCircle(cx, cy + radius * 0.06f, radius * 0.94f, paint)

                paint.shader = RadialGradient(
                    cx, cy - radius * 0.3f, radius * 1.15f,
                    intArrayOf(0xC0FFFFFF.toInt(), 0x90F1F5F9.toInt(), 0x80CBD5E1.toInt()),
                    floatArrayOf(0.0f, 0.5f, 1.0f),
                    Shader.TileMode.CLAMP
                )
                canvas.drawCircle(cx, cy, radius * 0.90f, paint)
                paint.shader = null

                paint.style = Paint.Style.STROKE
                paint.strokeWidth = max(2.0f, radius * 0.055f)
                paint.color = if (isPressed) 0xFF1E3A8A.toInt() else 0x991E3A8A.toInt()
                canvas.drawCircle(cx, cy, radius * 0.89f, paint)
            }

            OverlayRenderStyle.RETRO_PIXEL,
            OverlayRenderStyle.RETRO_CLASSIC -> {
                paint.style = Paint.Style.FILL
                paint.color = 0x35000000.toInt()
                canvas.drawCircle(cx, cy + radius * 0.08f, radius * 0.94f, paint)

                val retroTop = if (isPressed) 0xE0881337.toInt() else 0xD06B1028.toInt()
                val retroBottom = if (isPressed) 0xF04C0519.toInt() else 0xD0380312.toInt()
                paint.shader = RadialGradient(
                    cx, cy - radius * 0.35f, radius * 1.15f,
                    intArrayOf(retroTop, retroBottom, 0xE01F020A.toInt()),
                    floatArrayOf(0.0f, 0.7f, 1.0f),
                    Shader.TileMode.CLAMP
                )
                canvas.drawCircle(cx, cy, radius * 0.90f, paint)
                paint.shader = null

                paint.style = Paint.Style.STROKE
                paint.strokeWidth = max(2.2f, radius * 0.06f)
                paint.color = if (isPressed) 0xFFE11D48.toInt() else 0x88BE123C.toInt()
                canvas.drawCircle(cx, cy, radius * 0.88f, paint)
            }

            else -> {
                paint.style = Paint.Style.FILL
                paint.color = 0x30000000.toInt()
                canvas.drawCircle(cx, cy + radius * 0.08f, radius * 0.94f, paint)

                val discTop = if (isPressed) 0xD0252D3D.toInt() else 0x901E2638.toInt()
                val discBottom = if (isPressed) 0xF0101520.toInt() else 0xB00D121C.toInt()
                paint.shader = RadialGradient(
                    cx, cy - radius * 0.35f, radius * 1.15f,
                    intArrayOf(discTop, discBottom, 0xE0080B10.toInt()),
                    floatArrayOf(0.0f, 0.65f, 1.0f),
                    Shader.TileMode.CLAMP
                )
                canvas.drawCircle(cx, cy, radius * 0.90f, paint)
                paint.shader = null

                paint.style = Paint.Style.STROKE
                paint.strokeWidth = max(2.5f, radius * 0.065f)
                paint.color = if (isPressed) targetColor else ((0x99 shl 24) or (targetColor and 0x00FFFFFF))
                canvas.drawCircle(cx, cy, radius * 0.88f, paint)
            }
        }
    }

    /**
     * Gets the safe screen size for drawing the overlay.
     */
    fun getSafeScreenSize(
        context: Context,
        screenSize: Pair<Int, Int>
    ): Pair<Point, Point> {
        val windowMetrics = WindowMetricsCalculator.getOrCreate()
            .computeCurrentWindowMetrics(context as Activity)
        var maxX = screenSize.first.toFloat()
        var maxY = screenSize.second.toFloat()
        var minX = 0
        var minY = 0

        var cutoutLeft = 0
        var cutoutBottom = 0
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            val insets = context.windowManager.currentWindowMetrics.windowInsets.displayCutout
            if (insets != null) {
                if (insets.boundingRectTop.bottom != 0 &&
                    insets.boundingRectTop.bottom > maxY / 2
                ) {
                    maxY = insets.boundingRectTop.bottom.toFloat()
                }
                if (insets.boundingRectRight.left != 0 &&
                    insets.boundingRectRight.left > maxX / 2
                ) {
                    maxX = insets.boundingRectRight.left.toFloat()
                }

                minX = insets.boundingRectLeft.right - insets.boundingRectLeft.left
                minY = insets.boundingRectBottom.top - insets.boundingRectBottom.bottom

                cutoutLeft = insets.boundingRectRight.right - insets.boundingRectRight.left
                cutoutBottom = insets.boundingRectTop.top - insets.boundingRectTop.bottom
            }
        }

        if (maxX.toInt() != windowMetrics.bounds.width()) minX += cutoutLeft
        if (maxY.toInt() != windowMetrics.bounds.height()) minY += cutoutBottom
        if (minX > 0 && maxX.toInt() == windowMetrics.bounds.width()) {
            maxX -= (minX * 2)
        } else if (minX > 0) {
            maxX -= minX
        }
        if (minY > 0 && maxY.toInt() == windowMetrics.bounds.height()) {
            maxY -= (minY * 2)
        } else if (minY > 0) {
            maxY -= minY
        }

        return Pair(Point(minX, minY), Point(maxX.toInt(), maxY.toInt()))
    }

    private fun initializeOverlayButton(
        context: Context,
        windowSize: Pair<Point, Point>,
        defaultResId: Int,
        pressedResId: Int,
        button: NativeButton,
        overlayControlData: OverlayControlData,
        position: Pair<Double, Double>
    ): InputOverlayDrawableButton {
        val res = context.resources

        var scale: Float = when (overlayControlData.id) {
            OverlayControl.BUTTON_HOME.id,
            OverlayControl.BUTTON_CAPTURE.id,
            OverlayControl.BUTTON_PLUS.id,
            OverlayControl.BUTTON_MINUS.id,
            OverlayControl.BUTTON_SL.id,
            OverlayControl.BUTTON_SR.id,
            OverlayControl.BUTTON_GAME_CHAT.id,
            OverlayControl.BUTTON_GYRO_TOGGLE.id,
            OverlayControl.BUTTON_MOUSE_MODE.id,
            OverlayControl.BUTTON_MACRO_M1.id,
            OverlayControl.BUTTON_HIDE_HUD.id,
            OverlayControl.BUTTON_REWIND.id,
            OverlayControl.BUTTON_FAST_FORWARD.id,
            OverlayControl.BUTTON_FRAME_STEP.id,
            OverlayControl.BUTTON_QUICK_SAVE.id,
            OverlayControl.BUTTON_QUICK_LOAD.id,
            OverlayControl.BUTTON_AI_TRANSLATOR.id,
            OverlayControl.BUTTON_AUTO_FIX.id,
            OverlayControl.BUTTON_TURBO_HOLD.id,
            OverlayControl.BUTTON_PAUSE_COOLING.id -> 0.08f

            OverlayControl.BUTTON_GL.id,
            OverlayControl.BUTTON_GR.id -> 0.125f

            OverlayControl.BUTTON_L.id,
            OverlayControl.BUTTON_R.id,
            OverlayControl.BUTTON_ZL.id,
            OverlayControl.BUTTON_ZR.id -> 0.235f

            OverlayControl.BUTTON_STICK_L.id,
            OverlayControl.BUTTON_STICK_R.id -> 0.160f

            else -> 0.11f
        }
        scale *= (IntSetting.OVERLAY_SCALE.getInt() + 50).toFloat()
        scale /= 100f
        scale *= overlayControlData.individualScale.let { if (it > 0f) it else 1f }

        val isRightSide = when (overlayControlData.id) {
            OverlayControl.BUTTON_A.id,
            OverlayControl.BUTTON_B.id,
            OverlayControl.BUTTON_X.id,
            OverlayControl.BUTTON_Y.id,
            OverlayControl.BUTTON_R.id,
            OverlayControl.BUTTON_ZR.id,
            OverlayControl.BUTTON_GR.id,
            OverlayControl.BUTTON_SR.id,
            OverlayControl.BUTTON_PLUS.id,
            OverlayControl.BUTTON_HOME.id,
            OverlayControl.BUTTON_STICK_R.id,
            OverlayControl.BUTTON_GAME_CHAT.id,
            OverlayControl.BUTTON_QUICK_LOAD.id,
            OverlayControl.BUTTON_AI_TRANSLATOR.id,
            OverlayControl.BUTTON_AUTO_FIX.id,
            OverlayControl.BUTTON_HIDE_HUD.id -> true
            else -> false
        }

        val currentTheme = OverlayTheme.fromId(IntSetting.OVERLAY_SKIN_THEME.getInt())
        val isShoulderOrTrigger = when (overlayControlData.id) {
            OverlayControl.BUTTON_ZL.id,
            OverlayControl.BUTTON_ZR.id,
            OverlayControl.BUTTON_L.id,
            OverlayControl.BUTTON_R.id -> true
            else -> false
        }
        val dm = context.resources.displayMetrics
        val minScreenDimension = min(dm.widthPixels, dm.heightPixels)
        val (defaultStateBitmap, pressedStateBitmap) = if (isShoulderOrTrigger) {
            val trigWidth = (scale * minScreenDimension).toInt().coerceIn(84, 640)
            val trigHeight = (trigWidth * 0.41f).toInt().coerceIn(36, 280)
            Pair(
                OverlayControlIconRenderer.createShoulderOrTriggerBitmap(
                    overlayControlData.id,
                    trigWidth,
                    trigHeight,
                    currentTheme,
                    isPressed = false,
                    isRightSide = isRightSide
                ),
                OverlayControlIconRenderer.createShoulderOrTriggerBitmap(
                    overlayControlData.id,
                    trigWidth,
                    trigHeight,
                    currentTheme,
                    isPressed = true,
                    isRightSide = isRightSide
                )
            )
        } else if (currentTheme.isProceduralV20) {
            val btnPixelSize = (scale * minScreenDimension).toInt().coerceIn(48, 512)
            Pair(
                OverlayControlIconRenderer.createBitmapForControl(
                    overlayControlData.id,
                    btnPixelSize,
                    currentTheme,
                    isPressed = false,
                    isRightSide = isRightSide
                ),
                OverlayControlIconRenderer.createBitmapForControl(
                    overlayControlData.id,
                    btnPixelSize,
                    currentTheme,
                    isPressed = true,
                    isRightSide = isRightSide
                )
            )
        } else {
            Pair(
                getBitmap(context, defaultResId, scale, isPressed = false, isRightSide = isRightSide),
                getBitmap(context, pressedResId, scale, isPressed = true, isRightSide = isRightSide)
            )
        }
        val overlayDrawable = InputOverlayDrawableButton(
            res,
            defaultStateBitmap,
            pressedStateBitmap,
            button,
            overlayControlData
        )

        val min = windowSize.first
        val max = windowSize.second

        val drawableX = (position.first * max.x + min.x).toInt()
        val drawableY = (position.second * max.y + min.y).toInt()
        val width = overlayDrawable.width
        val height = overlayDrawable.height
        val halfW = width / 2
        val halfH = height / 2

        val density = res.displayMetrics.density
        val safeTopMargin = (10 * density).toInt()
        val safeTop = min.y + halfH + safeTopMargin
        val safeBottom = max.y - halfH
        val clampedY = drawableY.coerceIn(safeTop, maxOf(safeTop, safeBottom))

        val safeLeft = min.x + halfW
        val safeRight = max.x - halfW
        val clampedX = drawableX.coerceIn(safeLeft, maxOf(safeLeft, safeRight))

        overlayDrawable.setBounds(
            clampedX - halfW,
            clampedY - halfH,
            clampedX + halfW,
            clampedY + halfH
        )
        overlayDrawable.setPosition(
            clampedX - halfW,
            clampedY - halfH
        )
        val baseOpacity = IntSetting.OVERLAY_OPACITY.getInt() * 255 / 100
        val indOpacity = overlayControlData.individualOpacity.coerceIn(0f, 1f)
        overlayDrawable.setOpacity((baseOpacity * indOpacity).toInt().coerceIn(0, 255))
        return overlayDrawable
    }

    private fun initializeOverlayDpad(
        context: Context,
        windowSize: Pair<Point, Point>,
        defaultResId: Int,
        pressedOneDirectionResId: Int,
        pressedTwoDirectionsResId: Int,
        position: Pair<Double, Double>
    ): InputOverlayDrawableDpad {
        val res = context.resources

        val overlayControlData = NativeConfig.getOverlayControlData()
        val dpadData = overlayControlData.firstOrNull { it.id == OverlayControl.COMBINED_DPAD.id }

        var scale = 0.25f
        scale *= (IntSetting.OVERLAY_SCALE.getInt() + 50).toFloat()
        scale /= 100f

        if (dpadData != null) {
            scale *= dpadData.individualScale.let { if (it > 0f) it else 1f }
        }

        val defaultStateBitmap =
            getBitmap(context, defaultResId, scale, isPressed = false, isRightSide = false)
        val pressedOneDirectionStateBitmap =
            getBitmap(context, pressedOneDirectionResId, scale, isPressed = true, isRightSide = false)
        val pressedTwoDirectionsStateBitmap =
            getBitmap(context, pressedTwoDirectionsResId, scale, isPressed = true, isRightSide = false)

        val overlayDrawable = InputOverlayDrawableDpad(
            res,
            defaultStateBitmap,
            pressedOneDirectionStateBitmap,
            pressedTwoDirectionsStateBitmap
        )

        val min = windowSize.first
        val max = windowSize.second

        val drawableX = (position.first * max.x + min.x).toInt()
        val drawableY = (position.second * max.y + min.y).toInt()
        val width = overlayDrawable.width
        val height = overlayDrawable.height

        overlayDrawable.setBounds(
            drawableX - (width / 2),
            drawableY - (height / 2),
            drawableX + (width / 2),
            drawableY + (height / 2)
        )
        overlayDrawable.setPosition(drawableX - (width / 2), drawableY - (height / 2))
        val baseOpacity = IntSetting.OVERLAY_OPACITY.getInt() * 255 / 100
        val indOpacity = (dpadData?.individualOpacity ?: 1f).coerceIn(0f, 1f)
        overlayDrawable.setOpacity((baseOpacity * indOpacity).toInt().coerceIn(0, 255))
        return overlayDrawable
    }

    private fun initializeOverlayJoystick(
        context: Context,
        windowSize: Pair<Point, Point>,
        resOuter: Int,
        defaultResInner: Int,
        pressedResInner: Int,
        joystick: NativeAnalog,
        button: NativeButton,
        overlayControlData: OverlayControlData,
        position: Pair<Double, Double>
    ): InputOverlayDrawableJoystick {
        val res = context.resources

        var scale = 0.3f
        scale *= (IntSetting.OVERLAY_SCALE.getInt() + 50).toFloat()
        scale /= 100f
        scale *= overlayControlData.individualScale.let { if (it > 0f) it else 1f }

        val isRightSide = (joystick == NativeAnalog.RStick || overlayControlData.id == OverlayControl.STICK_R.id)

        val bitmapOuter = getBitmap(context, resOuter, scale, isPressed = false, isRightSide = isRightSide)
        val bitmapInnerDefault = getBitmap(context, defaultResInner, 1.0f, isPressed = false, isRightSide = isRightSide)
        val bitmapInnerPressed = getBitmap(context, pressedResInner, 1.0f, isPressed = true, isRightSide = isRightSide)

        val min = windowSize.first
        val max = windowSize.second

        val drawableX = (position.first * max.x + min.x).toInt()
        val drawableY = (position.second * max.y + min.y).toInt()
        val outerScale = 1.66f

        val outerSize = bitmapOuter.width
        val outerRect = Rect(
            drawableX - (outerSize / 2),
            drawableY - (outerSize / 2),
            drawableX + (outerSize / 2),
            drawableY + (outerSize / 2)
        )
        val innerRect =
            Rect(0, 0, (outerSize / outerScale).toInt(), (outerSize / outerScale).toInt())

        val overlayDrawable = InputOverlayDrawableJoystick(
            res,
            bitmapOuter,
            bitmapInnerDefault,
            bitmapInnerPressed,
            outerRect,
            innerRect,
            joystick,
            button,
            overlayControlData.id
        )

        overlayDrawable.setPosition(drawableX, drawableY)
        val baseOpacity = IntSetting.OVERLAY_OPACITY.getInt() * 255 / 100
        val indOpacity = overlayControlData.individualOpacity.coerceIn(0f, 1f)
        overlayDrawable.individualOpacity = indOpacity
        overlayDrawable.setOpacity((baseOpacity * indOpacity).toInt().coerceIn(0, 255))
        return overlayDrawable
    }
}
