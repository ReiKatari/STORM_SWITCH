// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.app.Activity
import android.app.Application
import android.app.Dialog
import android.content.Context
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.os.Bundle
import android.util.TypedValue
import android.view.Gravity
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.view.ViewTreeObserver
import android.view.Window
import android.view.animation.DecelerateInterpolator
import android.view.animation.LinearInterpolator
import android.view.animation.OvershootInterpolator
import android.widget.CheckBox
import android.widget.EditText
import android.widget.RadioButton
import android.widget.Switch
import androidx.annotation.AttrRes
import androidx.annotation.ColorInt
import androidx.appcompat.widget.SwitchCompat
import androidx.appcompat.widget.Toolbar
import androidx.preference.PreferenceManager
import com.google.android.material.appbar.MaterialToolbar
import com.google.android.material.button.MaterialButton
import com.google.android.material.card.MaterialCardView
import com.google.android.material.chip.Chip
import com.google.android.material.materialswitch.MaterialSwitch
import com.google.android.material.slider.Slider
import com.google.android.material.textfield.TextInputEditText
import com.google.android.material.textfield.TextInputLayout
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.features.settings.model.Settings
import java.util.Collections
import java.util.WeakHashMap
import kotlin.math.roundToInt

/**
 * Clean 17.1.0 Design Engine for STORM SWITCH with zero border-stroke glow.
 */
object StormDesignEngine {

    const val DESIGN_HYPERION_GLASS_3D = 0
    const val DESIGN_CYBER_DECK_TACTILE = 1
    const val DESIGN_AURORA_QUANTUM = 2
    const val DESIGN_ORBITAL_SPATIAL_UI = 3
    const val DESIGN_CHRONO_NEXUS_COMMANDER = 4

    private var isInstalled = false
    private val hookedRecyclerViews = Collections.newSetFromMap(WeakHashMap<View, Boolean>())

    @JvmStatic
    fun install(application: Application) {
        if (isInstalled) return
        isInstalled = true

        application.registerActivityLifecycleCallbacks(object : Application.ActivityLifecycleCallbacks {
            override fun onActivityCreated(activity: Activity, savedInstanceState: Bundle?) {
                applyToActivity(activity)
            }

            override fun onActivityStarted(activity: Activity) {}

            override fun onActivityResumed(activity: Activity) {
                applyToActivity(activity)
            }

            override fun onActivityPaused(activity: Activity) {}
            override fun onActivityStopped(activity: Activity) {}
            override fun onActivitySaveInstanceState(activity: Activity, outState: Bundle) {}

            override fun onActivityDestroyed(activity: Activity) {
                cleanup(activity)
            }
        })
    }

    @JvmStatic
    fun applyToActivity(activity: Activity) {
        runCatching {
            val design = getDesignStyle()
            val themeIndex = runCatching { ThemeHelper.getThemeModeSafe() }.getOrDefault(ThemeHelper.DEFAULT_THEME_MODE)
            val window = activity.window ?: return

            if (!activity.javaClass.name.contains("EmulationActivity", ignoreCase = true)) {
                applyWindowDecorBackground(activity, window, design)
            }

            val decor = window.decorView
            styleViewHierarchy(decor, design, themeIndex)

            if (!activity.javaClass.name.contains("EmulationActivity", ignoreCase = true)) {
                decor.post {
                    runCatching {
                        styleViewHierarchy(
                            decor,
                            getDesignStyle(),
                            runCatching { ThemeHelper.getThemeModeSafe() }.getOrDefault(ThemeHelper.DEFAULT_THEME_MODE)
                        )
                    }
                }
            }
        }
    }

    @JvmStatic
    @JvmOverloads
    fun applyToDialog(dialog: Dialog, context: Context? = null) {
        runCatching {
            val window = dialog.window ?: return
            val decor = window.decorView
            val design = getDesignStyle()
            val themeIndex = runCatching { ThemeHelper.getThemeModeSafe() }.getOrDefault(ThemeHelper.DEFAULT_THEME_MODE)
            styleViewHierarchy(decor, design, themeIndex)
            decor.post {
                runCatching {
                    styleViewHierarchy(decor, design, themeIndex)
                }
            }
        }
    }

    @JvmStatic
    @JvmOverloads
    fun applyToViewTree(root: View, context: Context? = null) {
        runCatching {
            val design = getDesignStyle()
            val themeIndex = runCatching { ThemeHelper.getThemeModeSafe() }.getOrDefault(ThemeHelper.DEFAULT_THEME_MODE)
            styleViewHierarchy(root, design, themeIndex)
        }
    }

    @JvmStatic
    fun reapply(activity: Activity) {
        applyLiveTheme(activity)
    }

    @JvmStatic
    fun applyLiveTheme(activity: Activity) {
        runCatching {
            val themeIndex = runCatching { ThemeHelper.getThemeModeSafe() }.getOrDefault(ThemeHelper.DEFAULT_THEME_MODE)
            val design = getDesignStyle()
            val window = activity.window ?: return
            if (!activity.javaClass.name.contains("EmulationActivity", ignoreCase = true)) {
                applyWindowDecorBackground(activity, window, design)
            }
            val decor = window.decorView
            clearStyleTags(decor)
            styleViewHierarchy(decor, design, themeIndex)
            decor.invalidate()
        }
    }

    private fun cleanup(activity: Activity) {}

    private fun getDesignStyle(): Int {
        return runCatching {
            val prefs = PreferenceManager.getDefaultSharedPreferences(YuzuApplication.appContext)
            val saved = prefs.getInt(Settings.PREF_UI_DESIGN_STYLE, DESIGN_HYPERION_GLASS_3D)
            saved.coerceIn(DESIGN_HYPERION_GLASS_3D, DESIGN_CHRONO_NEXUS_COMMANDER)
        }.getOrDefault(DESIGN_HYPERION_GLASS_3D)
    }

    private fun clearStyleTags(view: View) {
        view.setTag(R.id.tag_storm_design_applied, null)
        if (view is ViewGroup) {
            for (i in 0 until view.childCount) {
                clearStyleTags(view.getChildAt(i))
            }
        }
    }

    private fun styleViewHierarchy(root: View, design: Int, themeIndex: Int) {
        val accentIdx = ThemeHelper.getSelectedAccentIndex()
        val fontIdx = ThemeHelper.getSelectedUiFontIndex()
        val packIdx = ThemeHelper.getSelectedIconPackIndex()
        val signature = (design shl 20) or ((themeIndex and 0xFF) shl 12) or ((accentIdx and 0x0F) shl 8) or ((fontIdx and 0x0F) shl 4) or (packIdx and 0x0F)
        val isNewlyChanged = root.getTag(R.id.tag_storm_design_applied) != signature
        if (isNewlyChanged) {
            root.setTag(R.id.tag_storm_design_applied, signature)
            styleSingleView(root, design)
        }

        if (root is androidx.recyclerview.widget.RecyclerView) {
            if (hookedRecyclerViews.add(root)) {
                root.addOnChildAttachStateChangeListener(object : androidx.recyclerview.widget.RecyclerView.OnChildAttachStateChangeListener {
                    override fun onChildViewAttachedToWindow(view: View) {
                        val curTheme = runCatching { ThemeHelper.getThemeModeSafe() }.getOrDefault(ThemeHelper.DEFAULT_THEME_MODE)
                        styleViewHierarchy(view, getDesignStyle(), curTheme)
                    }
                    override fun onChildViewDetachedFromWindow(view: View) {}
                })
            }
            if (isNewlyChanged) {
                root.recycledViewPool.clear()
            }
        }

        if (root is ViewGroup) {
            for (i in 0 until root.childCount) {
                val child = root.getChildAt(i) ?: continue
                styleViewHierarchy(child, design, themeIndex)
            }
        }
    }

    private fun styleSingleView(view: View, design: Int) {
        val idName = runCatching {
            if (view.id != View.NO_ID) view.resources.getResourceEntryName(view.id) else ""
        }.getOrDefault("")

        if (idName.contains("surface_emulation", ignoreCase = true) ||
            idName.contains("overlay", ignoreCase = true) ||
            view.javaClass.name.contains("Overlay", ignoreCase = true)
        ) {
            return
        }

        when (view) {
            is MaterialCardView -> styleCard(view, design, idName)
            is MaterialSwitch -> styleSwitch(view)
            is SwitchCompat -> styleSwitchCompat(view)
            is CheckBox -> styleCheckBox(view)
            is RadioButton -> styleRadioButton(view)
            is Slider -> styleSlider(view)
            is MaterialButton -> styleButton(view, design, idName)
            is android.widget.ImageView -> styleImageView(view, idName)
            is TextInputLayout -> styleTextInputLayout(view, design)
            is Chip -> styleChip(view, design)
            is EditText -> styleEditText(view, design)
            is android.widget.TextView -> styleTextViewFontAndColor(view, idName)
        }
    }

    private fun styleTextViewFontAndColor(tv: android.widget.TextView, idName: String) {
        val baseTf = ThemeHelper.getUiTypeface(tv.context)
        if (baseTf != null) {
            val style = tv.typeface?.style ?: android.graphics.Typeface.NORMAL
            tv.setTypeface(baseTf, style)
        }
        val palette = ThemeHelper.getLivePalette()
        val readableAccent = activeAccentColor(tv.context)
        when {
            idName == "text_setting_value" || idName == "text_header" ||
                idName == "text_dialog_title" || idName == "text_log_subtitle" -> {
                tv.setTextColor(readableAccent)
            }
            idName == "text_setting_name" || idName == "title" || idName == "text_game_title" -> {
                tv.setTextColor(palette.onSurface)
            }
            idName == "text_setting_description" -> {
                tv.setTextColor(palette.onSurfaceVariant)
            }
        }
        val txt = tv.text?.toString()?.trim() ?: ""
        if (txt.endsWith(":") && txt.length in 2..42) {
            val boldBase = tv.typeface ?: android.graphics.Typeface.DEFAULT
            tv.setTypeface(boldBase, android.graphics.Typeface.BOLD)
        }
    }

    private fun styleImageView(iv: android.widget.ImageView, idName: String) {
        if (idName.contains("game_screen", ignoreCase = true) ||
            idName.contains("avatar", ignoreCase = true) ||
            idName.contains("cover", ignoreCase = true) ||
            idName.contains("banner", ignoreCase = true) ||
            idName.contains("logo", ignoreCase = true)
        ) {
            return
        }
        if (idName == "icon" || idName.contains("button_") || idName.contains("btn_") ||
            idName.contains("ic_") || idName.contains("search_icon")
        ) {
            StormIconPackEngine.applyToImageView(
                iv,
                idName,
                ThemeHelper.getSelectedIconPackIndex(),
                ThemeHelper.isLightTheme(),
                ThemeHelper.getAccentColor()
            )
        }
    }

    private fun activeAccentColor(context: Context): Int {
        // Always apply user-selected accent (including index 0 Violet #8B5CF6) with WCAG readability.
        val raw = ThemeHelper.getAccentColor(ThemeHelper.getSelectedAccentIndex())
        return ThemeHelper.getReadableAccentForSurface(raw, ThemeHelper.isLightTheme())
    }

    private fun activeJewelTopColor(context: Context): Int {
        val idx = ThemeHelper.getSelectedAccentIndex()
        return ThemeHelper.getJewelTopColor(idx)
    }

    private fun buildAccentStateList(context: Context): android.content.res.ColorStateList {
        val primary = activeAccentColor(context)
        val palette = ThemeHelper.getLivePalette()
        val unchecked = setAlpha(palette.onSurfaceVariant, 0xCC)
        return android.content.res.ColorStateList(
            arrayOf(intArrayOf(android.R.attr.state_checked), intArrayOf(-android.R.attr.state_checked)),
            intArrayOf(primary, unchecked)
        )
    }

    private fun styleRadioButton(rb: RadioButton) {
        val csl = buildAccentStateList(rb.context)
        androidx.core.widget.CompoundButtonCompat.setButtonTintList(rb, csl)
        rb.buttonTintList = csl
        rb.setTextColor(ThemeHelper.getLivePalette().onSurface)
    }

    private fun styleSwitch(sw: MaterialSwitch) {
        val ctx = sw.context
        val primary = activeAccentColor(ctx)
        val palette = ThemeHelper.getLivePalette()
        val states = arrayOf(intArrayOf(android.R.attr.state_checked), intArrayOf(-android.R.attr.state_checked))
        sw.trackTintList = android.content.res.ColorStateList(states, intArrayOf(setAlpha(primary, 0xE6), setAlpha(palette.surface, 0xFF)))
        sw.trackDecorationTintList = android.content.res.ColorStateList(states, intArrayOf(primary, palette.outline))
        sw.thumbTintList = android.content.res.ColorStateList(states, intArrayOf(Color.WHITE, palette.onSurfaceVariant))
    }

    private fun styleSwitchCompat(sw: SwitchCompat) {
        val ctx = sw.context
        val primary = activeAccentColor(ctx)
        val palette = ThemeHelper.getLivePalette()
        val states = arrayOf(intArrayOf(android.R.attr.state_checked), intArrayOf(-android.R.attr.state_checked))
        sw.trackTintList = android.content.res.ColorStateList(states, intArrayOf(setAlpha(primary, 0xD8), palette.surface))
        sw.thumbTintList = android.content.res.ColorStateList(states, intArrayOf(Color.WHITE, palette.onSurfaceVariant))
    }

    private fun styleCheckBox(checkBox: CheckBox) {
        // Law 72: Keep crisp #FFFFFF checkmark vector in res/drawable/btn_storm_checkbox.xml untinted.
        androidx.core.widget.CompoundButtonCompat.setButtonTintList(checkBox, null)
        checkBox.buttonTintList = null
        if (checkBox is com.google.android.material.checkbox.MaterialCheckBox) {
            checkBox.isUseMaterialThemeColors = false
            checkBox.buttonIconTintList = null
        }
    }

    private fun styleCompoundTint(btn: android.widget.CompoundButton) {
        if (btn is CheckBox) {
            styleCheckBox(btn)
            return
        }
        btn.buttonTintList = buildAccentStateList(btn.context)
    }

    private fun styleSlider(slider: Slider) {
        val ctx = slider.context
        val primary = activeAccentColor(ctx)
        val surfaceVar = resolveColor(ctx, com.google.android.material.R.attr.colorSurfaceVariant, 0xFF334155.toInt())
        val cslPrimary = android.content.res.ColorStateList.valueOf(primary)
        slider.trackActiveTintList = cslPrimary
        slider.thumbTintList = cslPrimary
        slider.trackInactiveTintList = android.content.res.ColorStateList.valueOf(surfaceVar)
    }

    private fun styleCard(card: MaterialCardView, design: Int, idName: String) {
        val context = card.context
        val density = context.resources.displayMetrics.density

        val isCarouselOnly = idName == "card_game_carousel"
        if (isCarouselOnly) {
            card.strokeWidth = 0
            return
        }

        val palette = ThemeHelper.getLivePalette()
        val surfaceContainer = palette.card
        val isDay = palette.isLight
        card.strokeWidth = (1f * density).roundToInt().coerceAtLeast(1)
        card.strokeColor = if (isDay) setAlpha(palette.outline, 0x99) else setAlpha(palette.outline, 0xCC)

        when (design) {
            DESIGN_HYPERION_GLASS_3D -> {
                card.radius = 8f * density
                card.cardElevation = 3f * density
                card.setCardBackgroundColor(setAlpha(surfaceContainer, 0xF5))
            }
            DESIGN_CYBER_DECK_TACTILE -> {
                card.radius = 6f * density
                card.cardElevation = 2f * density
                card.setCardBackgroundColor(surfaceContainer)
            }
            DESIGN_AURORA_QUANTUM -> {
                card.radius = 8f * density
                card.cardElevation = 4f * density
                card.setCardBackgroundColor(setAlpha(surfaceContainer, 0xF2))
            }
            DESIGN_ORBITAL_SPATIAL_UI -> {
                card.radius = 8f * density
                card.cardElevation = 5f * density
                card.setCardBackgroundColor(setAlpha(surfaceContainer, 0xF0))
            }
            DESIGN_CHRONO_NEXUS_COMMANDER -> {
                card.radius = 8f * density
                card.cardElevation = 3f * density
                card.setCardBackgroundColor(surfaceContainer)
            }
        }

        val isExpandableContainer =
            card.findViewById<View>(R.id.radio_group) != null ||
                card.findViewById<View>(R.id.slider_container) != null ||
                card.findViewById<View>(R.id.switch_container) != null
        if (!isExpandableContainer && (card.isClickable || card.isFocusable)) {
            applyTouchFeedback(card, design, density)
        }
    }

    private fun styleButton(button: MaterialButton, design: Int, idName: String) {
        if (button is MaterialSwitch || button is Switch) return
        var parentView = button.parent
        while (parentView != null) {
            if (parentView is Toolbar || parentView is MaterialToolbar) {
                return
            }
            parentView = parentView.parent
        }

        val context = button.context
        val density = context.resources.displayMetrics.density

        // STORM MONOLITH (4.0.0) / DEF-010: Button radius strictly <= 6dp, thin 1dp subtle bevel
        val outlineCol = resolveColor(context, com.google.android.material.R.attr.colorOutline, 0xFF392F63.toInt())
        val isDay = ThemeHelper.isLightTheme()
        button.strokeWidth = (1f * density).roundToInt().coerceAtLeast(1)
        button.strokeColor = android.content.res.ColorStateList.valueOf(
            if (isDay) setAlpha(outlineCol, 0x80) else setAlpha(Color.WHITE, 0x38)
        )
        button.insetTop = 0
        button.insetBottom = 0
        ThemeHelper.getUiTypeface(context)?.let { tf ->
            button.setTypeface(tf, button.typeface?.style ?: android.graphics.Typeface.BOLD)
        }
        val bgTint = button.backgroundTintList?.defaultColor ?: Color.TRANSPARENT
        if (bgTint != Color.TRANSPARENT && Color.alpha(bgTint) > 200) {
            val luma = 0.299 * Color.red(bgTint) + 0.587 * Color.green(bgTint) + 0.114 * Color.blue(bgTint)
            if (luma > 155.0 && !isDay) {
                button.backgroundTintList = android.content.res.ColorStateList.valueOf(activeJewelTopColor(context))
                button.setTextColor(Color.WHITE)
            }
        }

        val btnRadiusPx = (6f * density).roundToInt()
        when (design) {
            DESIGN_HYPERION_GLASS_3D -> {
                button.cornerRadius = btnRadiusPx
                button.elevation = 2f * density
            }
            DESIGN_CYBER_DECK_TACTILE -> {
                button.cornerRadius = btnRadiusPx
                button.elevation = 2f * density
            }
            DESIGN_AURORA_QUANTUM -> {
                button.cornerRadius = btnRadiusPx
                button.elevation = 2f * density
            }
            DESIGN_ORBITAL_SPATIAL_UI -> {
                button.cornerRadius = btnRadiusPx
                button.elevation = 3f * density
            }
            DESIGN_CHRONO_NEXUS_COMMANDER -> {
                button.cornerRadius = btnRadiusPx
                button.elevation = 2f * density
            }
        }

        applyTouchFeedback(button, design, density)
        StormIconPackEngine.applyToButton(
            button,
            idName,
            ThemeHelper.getSelectedIconPackIndex(),
            isDay,
            ThemeHelper.getAccentColor()
        )
    }

    private fun styleTextInputLayout(layout: TextInputLayout, design: Int) {
        val context = layout.context
        val density = context.resources.displayMetrics.density

        val radius = 6f * density
        val strokePx = (1f * density).roundToInt().coerceAtLeast(1)
        layout.boxBackgroundMode = TextInputLayout.BOX_BACKGROUND_OUTLINE
        layout.setBoxCornerRadii(radius, radius, radius, radius)
        layout.boxStrokeWidth = strokePx
        layout.boxStrokeWidthFocused = (1.5f * density).roundToInt().coerceAtLeast(strokePx)

        var insideCard = false
        var p = layout.parent
        var depth = 0
        while (p is View && depth < 5) {
            val pv = p as View
            if (pv is MaterialCardView) {
                insideCard = true
                break
            }
            p = pv.parent
            depth++
        }

        val wellColor = if (insideCard) {
            resolveColor(context, com.google.android.material.R.attr.colorSurface, 0xFF0E131D.toInt())
        } else {
            resolveColor(context, com.google.android.material.R.attr.colorSurfaceVariant, 0xFF1B2436.toInt())
        }
        layout.boxBackgroundColor = wellColor
    }

    private fun styleChip(chip: Chip, design: Int) {
        val context = chip.context
        val density = context.resources.displayMetrics.density

        chip.chipStrokeWidth = 1f * density
        chip.chipCornerRadius = 6f * density

        applyTouchFeedback(chip, design, density)
    }

    private fun isEmbeddedOrSearchEditText(editText: EditText): Boolean {
        if (editText is TextInputEditText) {
            return true
        }
        val idName = runCatching {
            if (editText.id != View.NO_ID) editText.resources.getResourceEntryName(editText.id) else ""
        }.getOrDefault("")
        if (idName.contains("search", ignoreCase = true)) {
            return true
        }

        var parent = editText.parent
        var depth = 0
        while (parent is View && depth < 4) {
            val parentView = parent as View
            if (parentView is TextInputLayout ||
                parentView.javaClass.name.contains("SearchView") ||
                parentView is androidx.appcompat.widget.SearchView ||
                parentView is android.widget.SearchView
            ) {
                return true
            }
            val parentIdName = runCatching {
                if (parentView.id != View.NO_ID) parentView.resources.getResourceEntryName(parentView.id) else ""
            }.getOrDefault("")
            if (parentIdName.contains("search", ignoreCase = true)) {
                return true
            }
            parent = parentView.parent
            depth++
        }
        return false
    }

    private fun styleEditText(editText: EditText, design: Int) {
        val context = editText.context
        val density = context.resources.displayMetrics.density

        if (isEmbeddedOrSearchEditText(editText)) {
            var isInsideSearchContainer = false
            var p = editText.parent
            var d = 0
            while (p is View && d < 4) {
                val pv = p as View
                val pid = runCatching {
                    if (pv.id != View.NO_ID) pv.resources.getResourceEntryName(pv.id) else ""
                }.getOrDefault("")
                if (pid.contains("search_container", ignoreCase = true) ||
                    pid.contains("search_background", ignoreCase = true)
                ) {
                    isInsideSearchContainer = true
                    break
                }
                p = pv.parent
                d++
            }
            if (isInsideSearchContainer) {
                editText.background = null
                editText.gravity = Gravity.CENTER_VERTICAL or Gravity.START
                editText.includeFontPadding = false
                editText.setPadding(0, 0, 0, 0)
            }

            val onSurfaceColor = resolveColor(context, com.google.android.material.R.attr.colorOnSurface, Color.WHITE)
            val onSurfaceVariantColor = resolveColor(context, com.google.android.material.R.attr.colorOnSurfaceVariant, 0xFF94A3B8.toInt())
            editText.setTextColor(onSurfaceColor)
            editText.setHintTextColor(onSurfaceVariantColor)
            return
        }

        val surfaceColor = resolveColor(
            context,
            com.google.android.material.R.attr.colorSurfaceVariant,
            resolveColor(context, com.google.android.material.R.attr.colorSurface, 0xFF182234.toInt())
        )
        val r = 6f * density

        runCatching {
            val padH = (12f * density).roundToInt()
            val padV = (8f * density).roundToInt()
            val bg = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = r
                setColor(setAlpha(surfaceColor, 0xF2))
            }
            editText.background = bg
            if (editText.paddingLeft == 0 && editText.paddingRight == 0) {
                editText.setPadding(padH, padV, padH, padV)
            }
        }
    }

    private fun applyWindowDecorBackground(context: Context, window: Window, design: Int) {
        val palette = ThemeHelper.getLivePalette()
        val surfaceColor = palette.bg
        val primaryColor = ThemeHelper.getAccentColor()

        val gradient = when (design) {
            DESIGN_HYPERION_GLASS_3D -> GradientDrawable(
                GradientDrawable.Orientation.TOP_BOTTOM,
                intArrayOf(
                    blend(surfaceColor, Color.WHITE, 0.03f),
                    surfaceColor,
                    blend(surfaceColor, Color.BLACK, 0.12f)
                )
            )
            DESIGN_CYBER_DECK_TACTILE -> GradientDrawable(
                GradientDrawable.Orientation.TL_BR,
                intArrayOf(
                    surfaceColor,
                    blend(surfaceColor, primaryColor, 0.04f),
                    blend(surfaceColor, Color.BLACK, 0.18f)
                )
            )
            DESIGN_AURORA_QUANTUM -> GradientDrawable(
                GradientDrawable.Orientation.BL_TR,
                intArrayOf(
                    surfaceColor,
                    blend(surfaceColor, primaryColor, 0.08f),
                    blend(surfaceColor, Color.BLACK, 0.08f)
                )
            )
            DESIGN_ORBITAL_SPATIAL_UI -> GradientDrawable(
                GradientDrawable.Orientation.TOP_BOTTOM,
                intArrayOf(
                    blend(surfaceColor, Color.WHITE, 0.04f),
                    surfaceColor,
                    blend(surfaceColor, primaryColor, 0.04f)
                )
            )
            DESIGN_CHRONO_NEXUS_COMMANDER -> GradientDrawable(
                GradientDrawable.Orientation.LEFT_RIGHT,
                intArrayOf(
                    blend(surfaceColor, Color.BLACK, 0.08f),
                    surfaceColor,
                    blend(surfaceColor, Color.BLACK, 0.14f)
                )
            )
            else -> null
        }

        val gridKey = (surfaceColor shl 1) xor (primaryColor * 31) xor (if (palette.isLight) 1 else 0)
        val dotGrid = cachedDotGridDrawables[gridKey] ?: run {
            val stepPx = (22f * context.resources.displayMetrics.density).roundToInt().coerceAtLeast(16)
            val cells = 8
            val sz = stepPx * cells
            val bmp = android.graphics.Bitmap.createBitmap(sz, sz, android.graphics.Bitmap.Config.ARGB_8888)
            val c = android.graphics.Canvas(bmp)
            val p = android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG)
            val dotCol = if (palette.isLight) Color.argb(26, 15, 23, 42) else Color.argb(24, 226, 232, 240)
            val accCol = setAlpha(primaryColor, if (palette.isLight) 64 else 84)
            val rPx = (1.0f * context.resources.displayMetrics.density).coerceAtLeast(1.0f)
            for (r in 0 until cells) {
                for (col in 0 until cells) {
                    p.color = if (((r + col) and 7) == 0) accCol else dotCol
                    c.drawCircle(col * stepPx + stepPx * 0.5f, r * stepPx + stepPx * 0.5f, rPx, p)
                }
            }
            android.graphics.drawable.BitmapDrawable(context.resources, bmp).apply {
                setTileModeXY(android.graphics.Shader.TileMode.REPEAT, android.graphics.Shader.TileMode.REPEAT)
            }.also {
                if (cachedDotGridDrawables.size > 16) cachedDotGridDrawables.clear()
                cachedDotGridDrawables[gridKey] = it
            }
        }
        val bgLayer = if (gradient != null) {
            android.graphics.drawable.LayerDrawable(arrayOf(gradient, dotGrid))
        } else {
            android.graphics.drawable.LayerDrawable(arrayOf(android.graphics.drawable.ColorDrawable(surfaceColor), dotGrid))
        }
        window.setBackgroundDrawable(bgLayer)
    }

    private val cachedDotGridDrawables = HashMap<Int, android.graphics.drawable.BitmapDrawable>()

    private fun applyTouchFeedback(view: View, design: Int, density: Float) {
        if (!view.isClickable && !view.isFocusable) return
        val originalTranslationZ = view.translationZ
        val originalTranslationY = view.translationY

        view.setOnTouchListener { v, event ->
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    when (design) {
                        DESIGN_HYPERION_GLASS_3D -> {
                            v.animate().scaleX(0.97f).scaleY(0.97f).setDuration(100)
                                .setInterpolator(DecelerateInterpolator()).withLayer().start()
                        }
                        DESIGN_CYBER_DECK_TACTILE -> {
                            v.animate().scaleX(0.96f).scaleY(0.96f).setDuration(80)
                                .setInterpolator(LinearInterpolator()).withLayer().start()
                            runCatching {
                                v.performHapticFeedback(
                                    HapticFeedbackConstants.KEYBOARD_TAP,
                                    HapticFeedbackConstants.FLAG_IGNORE_GLOBAL_SETTING
                                )
                            }
                        }
                        DESIGN_AURORA_QUANTUM -> {
                            v.animate().scaleX(0.97f).scaleY(0.97f)
                                .translationZ(originalTranslationZ + 2f * density)
                                .setDuration(110).setInterpolator(DecelerateInterpolator()).withLayer().start()
                        }
                        DESIGN_ORBITAL_SPATIAL_UI -> {
                            v.animate().scaleX(0.97f).scaleY(0.97f)
                                .translationZ(originalTranslationZ + 3f * density)
                                .setDuration(120).setInterpolator(DecelerateInterpolator()).withLayer().start()
                        }
                        DESIGN_CHRONO_NEXUS_COMMANDER -> {
                            v.animate().translationY(originalTranslationY + 1.5f * density)
                                .setDuration(70).setInterpolator(LinearInterpolator()).withLayer().start()
                        }
                    }
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                    v.animate()
                        .scaleX(1.0f)
                        .scaleY(1.0f)
                        .translationZ(originalTranslationZ)
                        .translationY(originalTranslationY)
                        .setDuration(160)
                        .setInterpolator(OvershootInterpolator(1.1f))
                        .withLayer()
                        .start()
                }
            }
            false
        }
    }

    @ColorInt
    private fun resolveColor(context: Context, @AttrRes attrRes: Int, fallback: Int): Int {
        val tv = TypedValue()
        return if (context.theme.resolveAttribute(attrRes, tv, true)) {
            if (tv.type >= TypedValue.TYPE_FIRST_COLOR_INT && tv.type <= TypedValue.TYPE_LAST_COLOR_INT) {
                tv.data
            } else {
                androidx.core.content.ContextCompat.getColor(context, tv.resourceId)
            }
        } else {
            fallback
        }
    }

    @ColorInt
    private fun setAlpha(@ColorInt color: Int, alpha: Int): Int {
        return (color and 0x00FFFFFF) or ((alpha.coerceIn(0, 255)) shl 24)
    }

    @ColorInt
    private fun blend(@ColorInt c1: Int, @ColorInt c2: Int, ratio: Float): Int {
        val clampedRatio = ratio.coerceIn(0f, 1f)
        val inverse = 1f - clampedRatio
        val a = (Color.alpha(c1) * inverse + Color.alpha(c2) * clampedRatio).roundToInt()
        val r = (Color.red(c1) * inverse + Color.red(c2) * clampedRatio).roundToInt()
        val g = (Color.green(c1) * inverse + Color.green(c2) * clampedRatio).roundToInt()
        val b = (Color.blue(c1) * inverse + Color.blue(c2) * clampedRatio).roundToInt()
        return Color.argb(a, r, g, b)
    }
}
