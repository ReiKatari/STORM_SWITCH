// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.content.SharedPreferences
import android.content.res.Configuration
import android.graphics.Color
import android.os.Build
import androidx.annotation.ColorInt
import androidx.appcompat.app.AppCompatActivity
import androidx.appcompat.app.AppCompatDelegate
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsControllerCompat
import kotlin.math.roundToInt
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.ui.main.ThemeProvider
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.preference.PreferenceManager
import java.lang.ref.WeakReference
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.features.settings.model.Settings

object ThemeHelper {
    const val SYSTEM_BAR_ALPHA = 0.9f

    // Listener that detects if the theme keys are being changed from the setting menu and recreates the activity
    private var listener: SharedPreferences.OnSharedPreferenceChangeListener? = null
    private var recreateScheduled = false
    private val preferences = PreferenceManager.getDefaultSharedPreferences(
        YuzuApplication.appContext
    )

    fun setTheme(activity: AppCompatActivity) {
        setThemeMode(activity)
        activity.setTheme(getSelectedStaticThemeColor())
    }

    val ACCENT_COLORS = intArrayOf(
        0xFF8B5CF6.toInt(), // 0: Violet (Default)
        0xFF06B6D4.toInt(), // 1: Cyan
        0xFF3B82F6.toInt(), // 2: Electric Blue
        0xFF6366F1.toInt(), // 3: Royal Indigo
        0xFF14B8A6.toInt(), // 4: Teal Mint
        0xFF10B981.toInt(), // 5: Emerald Green
        0xFF84CC16.toInt(), // 6: Neon Lime
        0xFFF59E0B.toInt(), // 7: Amber Gold
        0xFFF97316.toInt(), // 8: Solar Orange
        0xFFEF4444.toInt(), // 9: Crimson Red
        0xFFF43F5E.toInt(), // 10: Rose Pink
        0xFFEC4899.toInt(), // 11: Magenta Fuchsia
        0xFFE2E8F0.toInt()  // 12: Platinum Silver
    )

    // Canonical STORM HYPER VELVET 2.0.0 harmonized deep jewel gradients (WCAG AA >= 4.5:1, #FFFFFF fg)
    val JEWEL_TOP_COLORS = intArrayOf(
        0xFF7C3AED.toInt(), // 0: Violet
        0xFF0E7490.toInt(), // 1: Cyan
        0xFF2563EB.toInt(), // 2: Blue
        0xFF4F46E5.toInt(), // 3: Indigo
        0xFF0F766E.toInt(), // 4: Teal
        0xFF047857.toInt(), // 5: Emerald
        0xFF4D7C0F.toInt(), // 6: Lime
        0xFFB45309.toInt(), // 7: Amber
        0xFFC2410C.toInt(), // 8: Orange
        0xFFDC2626.toInt(), // 9: Crimson
        0xFFE11D48.toInt(), // 10: Rose
        0xFFDB2777.toInt(), // 11: Pink
        0xFF475569.toInt()  // 12: Platinum
    )

    val JEWEL_BOT_COLORS = intArrayOf(
        0xFF6D28D9.toInt(), // 0: Violet
        0xFF155E75.toInt(), // 1: Cyan
        0xFF1D4ED8.toInt(), // 2: Blue
        0xFF4338CA.toInt(), // 3: Indigo
        0xFF115E59.toInt(), // 4: Teal
        0xFF065F46.toInt(), // 5: Emerald
        0xFF3F6212.toInt(), // 6: Lime
        0xFF92400E.toInt(), // 7: Amber
        0xFF9A3412.toInt(), // 8: Orange
        0xFFB91C1C.toInt(), // 9: Crimson
        0xFFBE123C.toInt(), // 10: Rose
        0xFFBE185D.toInt(), // 11: Pink
        0xFF334155.toInt()  // 12: Platinum
    )

    fun getAccentColor(index: Int = getSelectedAccentIndex()): Int {
        return if (index in ACCENT_COLORS.indices) ACCENT_COLORS[index] else ACCENT_COLORS[0]
    }

    fun getJewelTopColor(index: Int = getSelectedAccentIndex()): Int {
        return if (index in JEWEL_TOP_COLORS.indices) JEWEL_TOP_COLORS[index] else JEWEL_TOP_COLORS[0]
    }

    fun getJewelBotColor(index: Int = getSelectedAccentIndex()): Int {
        return if (index in JEWEL_BOT_COLORS.indices) JEWEL_BOT_COLORS[index] else JEWEL_BOT_COLORS[0]
    }

    fun getSelectedAccentIndex(): Int {
        return runCatching {
            preferences.getInt(Settings.PREF_ACCENT_COLOR, 0).coerceIn(0, ACCENT_COLORS.lastIndex)
        }.getOrDefault(0)
    }

    fun setSelectedAccentIndex(index: Int) {
        val clamped = index.coerceIn(0, ACCENT_COLORS.lastIndex)
        runCatching { preferences.edit().putInt(Settings.PREF_ACCENT_COLOR, clamped).apply() }
    }

    fun getSelectedUiFontIndex(): Int {
        return runCatching {
            preferences.getInt(Settings.PREF_UI_FONT, 0).coerceIn(0, 10)
        }.getOrDefault(0)
    }

    fun setSelectedUiFontIndex(index: Int) {
        val clamped = index.coerceIn(0, 10)
        runCatching { preferences.edit().putInt(Settings.PREF_UI_FONT, clamped).apply() }
    }

    @Volatile
    private var cachedFontIndex: Int = -1
    @Volatile
    private var cachedTypeface: android.graphics.Typeface? = null

    private fun tryLoadAssetFont(context: android.content.Context, assetName: String): android.graphics.Typeface? {
        return runCatching {
            android.graphics.Typeface.createFromAsset(context.assets, "fonts/$assetName")
        }.getOrNull()
    }

    fun getUiTypeface(context: android.content.Context): android.graphics.Typeface? {
        val idx = getSelectedUiFontIndex()
        if (idx == cachedFontIndex && cachedTypeface != null) {
            return cachedTypeface
        }
        val tf = runCatching {
            when (idx) {
                0 -> tryLoadAssetFont(context, "CenturyGothic.ttf")
                    ?: androidx.core.content.res.ResourcesCompat.getFont(context, R.font.storm_montserrat_regular)
                1 -> tryLoadAssetFont(context, "Inter_Regular.ttf")
                    ?: androidx.core.content.res.ResourcesCompat.getFont(context, R.font.storm_inter_regular)
                2 -> tryLoadAssetFont(context, "PlusJakartaSans.ttf")
                    ?: androidx.core.content.res.ResourcesCompat.getFont(context, R.font.storm_manrope_regular)
                3 -> tryLoadAssetFont(context, "Geist_Regular.ttf")
                    ?: androidx.core.content.res.ResourcesCompat.getFont(context, R.font.storm_geist_regular)
                4 -> tryLoadAssetFont(context, "Manrope_Regular.ttf")
                    ?: androidx.core.content.res.ResourcesCompat.getFont(context, R.font.storm_manrope_regular)
                5 -> tryLoadAssetFont(context, "Outfit.ttf")
                    ?: androidx.core.content.res.ResourcesCompat.getFont(context, R.font.storm_rubik_regular)
                6 -> tryLoadAssetFont(context, "Montserrat_Regular.ttf")
                    ?: androidx.core.content.res.ResourcesCompat.getFont(context, R.font.storm_montserrat_regular)
                7 -> tryLoadAssetFont(context, "Rubik_Regular.ttf")
                    ?: androidx.core.content.res.ResourcesCompat.getFont(context, R.font.storm_rubik_regular)
                8 -> tryLoadAssetFont(context, "Orbitron.ttf")
                    ?: androidx.core.content.res.ResourcesCompat.getFont(context, R.font.storm_geist_regular)?.let {
                        android.graphics.Typeface.create(it, android.graphics.Typeface.BOLD)
                    }
                9 -> tryLoadAssetFont(context, "JetBrainsMono_Regular.ttf")
                    ?: androidx.core.content.res.ResourcesCompat.getFont(context, R.font.storm_jetbrains_mono_regular)
                10 -> tryLoadAssetFont(context, "FiraCode.ttf")
                    ?: androidx.core.content.res.ResourcesCompat.getFont(context, R.font.storm_jetbrains_mono_regular)
                else -> androidx.core.content.res.ResourcesCompat.getFont(context, R.font.storm_montserrat_regular)
            }
        }.getOrNull() ?: android.graphics.Typeface.SANS_SERIF
        cachedFontIndex = idx
        cachedTypeface = tf
        return tf
    }

    const val DEFAULT_THEME_MODE = 2 // STORM DAY (canonical STORM HYPERION 2026 default)
    private const val PREF_CACHED_THEME_MODE = "storm_cached_theme_mode"

    fun normalizeThemeMode(themeMode: Int): Int {
        return when (themeMode) {
            1, 2, 3, 5, 6, 7, 8, 10, 11, 12, 13, 14, 15 -> themeMode
            0 -> DEFAULT_THEME_MODE // Unset C++ default / legacy slot -> STORM DAY
            4 -> 3 // Legacy Matrix -> STORM MIDNIGHT
            9 -> 1 // Legacy Flagship -> STORM NIGHT
            else -> DEFAULT_THEME_MODE
        }
    }

    fun cacheThemeMode(themeMode: Int) {
        val normalized = normalizeThemeMode(themeMode)
        try {
            if (preferences.getInt(PREF_CACHED_THEME_MODE, Int.MIN_VALUE) != normalized) {
                preferences.edit().putInt(PREF_CACHED_THEME_MODE, normalized).apply()
            }
        } catch (e: Exception) {
            android.util.Log.w("ThemeHelper", "Failed to cache theme mode: ${e.message}")
        }
    }

    fun getThemeModeSafe(): Int {
        if (DirectoryInitialization.areDirectoriesReady) {
            return try {
                val value = normalizeThemeMode(IntSetting.THEME_MODE.getInt())
                cacheThemeMode(value)
                value
            } catch (e: UnsatisfiedLinkError) {
                android.util.Log.w("ThemeHelper", "NativeConfig unavailable for theme mode: ${e.message}")
                normalizeThemeMode(preferences.getInt(PREF_CACHED_THEME_MODE, DEFAULT_THEME_MODE))
            } catch (e: Exception) {
                android.util.Log.w("ThemeHelper", "Failed to read theme mode: ${e.message}")
                normalizeThemeMode(preferences.getInt(PREF_CACHED_THEME_MODE, DEFAULT_THEME_MODE))
            }
        }
        val cached = preferences.getInt(PREF_CACHED_THEME_MODE, Int.MIN_VALUE)
        if (cached != Int.MIN_VALUE) {
            return normalizeThemeMode(cached)
        }
        return DEFAULT_THEME_MODE
    }

    fun isLightTheme(themeMode: Int = getThemeModeSafe()): Boolean {
        return when (normalizeThemeMode(themeMode)) {
            2, 8, 11, 15 -> true // STORM DAY, STORM ELEMENTS, STORM DREAM, STORM CITY
            else -> false
        }
    }

    fun getSelectedStaticThemeColor(): Int {
        return when (getThemeModeSafe()) {
            2 -> R.style.Theme_Storm_Day
            1 -> R.style.Theme_Storm_Night
            3 -> R.style.Theme_Storm_Midnight
            11 -> R.style.Theme_Storm_Dream
            8 -> R.style.Theme_Storm_Elemental
            12 -> R.style.Theme_Storm_Gothic
            13 -> R.style.Theme_Storm_Energy
            14 -> R.style.Theme_Storm_Blade
            10 -> R.style.Theme_Storm_Electro
            6 -> R.style.Theme_Storm_Fantasy
            5 -> R.style.Theme_Storm_Cyberpunk
            7 -> R.style.Theme_Storm_Warhammer40k
            15 -> R.style.Theme_Storm_City
            else -> R.style.Theme_Storm_Day
        }
    }

    fun getCurrentTheme(): Int = getSelectedStaticThemeColor()

    @ColorInt
    fun getColorWithOpacity(@ColorInt color: Int, alphaFactor: Float): Int {
        return Color.argb(
            (alphaFactor * Color.alpha(color)).roundToInt(),
            Color.red(color),
            Color.green(color),
            Color.blue(color)
        )
    }

    @ColorInt
    fun getColor(context: android.content.Context, @androidx.annotation.AttrRes attrRes: Int): Int {
        return getColorFromAttr(context, attrRes)
    }

    @ColorInt
    fun getColorFromAttr(context: android.content.Context, @androidx.annotation.AttrRes attrRes: Int): Int {
        val typedValue = android.util.TypedValue()
        context.theme.resolveAttribute(attrRes, typedValue, true)
        return typedValue.data
    }

    fun setCorrectTheme(activity: AppCompatActivity) {
        val currentTheme = (activity as ThemeProvider).themeId
        setTheme(activity)
        if (currentTheme != (activity as ThemeProvider).themeId) {
            activity.recreate()
        }
    }

    fun applySystemBarsTheme(window: android.view.Window?, context: android.content.Context? = null) {
        if (window == null) return
        try {
            WindowCompat.setDecorFitsSystemWindows(window, false)
            val windowController = WindowCompat.getInsetsController(window, window.decorView)
            val isLight = isLightTheme(getThemeModeSafe())
            windowController.isAppearanceLightStatusBars = isLight
            windowController.isAppearanceLightNavigationBars = isLight
            window.statusBarColor = Color.TRANSPARENT
            window.navigationBarColor = Color.TRANSPARENT
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                window.isNavigationBarContrastEnforced = false
                window.isStatusBarContrastEnforced = false
            }
            val ctx = context ?: window.context
            if (FullscreenHelper.isFullscreenEnabled(ctx)) {
                FullscreenHelper.applyToWindow(window, true)
            }
        } catch (e: Exception) {
            android.util.Log.w("ThemeHelper", "Failed to apply system bars theme: ${e.message}")
        }
    }

    fun setThemeMode(activity: AppCompatActivity) {
        val isLight = isLightTheme(getThemeModeSafe())
        val targetNightMode = if (isLight) AppCompatDelegate.MODE_NIGHT_NO else AppCompatDelegate.MODE_NIGHT_YES
        if (AppCompatDelegate.getDefaultNightMode() != targetNightMode) {
            AppCompatDelegate.setDefaultNightMode(targetNightMode)
        }
        if (activity.delegate.localNightMode != targetNightMode) {
            activity.delegate.localNightMode = targetNightMode
        }
        applySystemBarsTheme(activity.window, activity)
    }

    private fun isNightMode(activity: AppCompatActivity): Boolean {
        return when (activity.resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK) {
            Configuration.UI_MODE_NIGHT_NO -> false
            Configuration.UI_MODE_NIGHT_YES -> true
            else -> false
        }
    }

    private fun setLightModeSystemBars(windowController: WindowInsetsControllerCompat) {
        windowController.isAppearanceLightStatusBars = true
        windowController.isAppearanceLightNavigationBars = true
    }

    private fun setDarkModeSystemBars(windowController: WindowInsetsControllerCompat) {
        windowController.isAppearanceLightStatusBars = false
        windowController.isAppearanceLightNavigationBars = false
    }

    fun showThemedSnackbar(
        view: android.view.View,
        message: CharSequence,
        duration: Int = com.google.android.material.snackbar.Snackbar.LENGTH_SHORT,
        actionText: CharSequence? = null,
        onActionClick: android.view.View.OnClickListener? = null
    ): com.google.android.material.snackbar.Snackbar {
        val context = view.context
        val snackbar = com.google.android.material.snackbar.Snackbar.make(view, message, duration)
        val snackbarView = snackbar.view
        val density = context.resources.displayMetrics.density
        val surfaceColor = getColor(context, com.google.android.material.R.attr.colorSurfaceVariant)
        val strokeColor = getColor(context, com.google.android.material.R.attr.colorOutline)
        val textColor = getColor(context, com.google.android.material.R.attr.colorOnSurface)
        val primaryColor = getColor(context, com.google.android.material.R.attr.colorPrimary)

        val shape = com.google.android.material.shape.MaterialShapeDrawable().apply {
            shapeAppearanceModel = com.google.android.material.shape.ShapeAppearanceModel.builder()
                .setAllCornerSizes(8f * density)
                .build()
            fillColor = android.content.res.ColorStateList.valueOf(surfaceColor)
            setStroke(1.5f * density, strokeColor)
            elevation = 6f * density
        }
        snackbarView.background = shape
        snackbar.setTextColor(textColor)
        snackbar.setActionTextColor(primaryColor)

        (snackbarView.layoutParams as? android.view.ViewGroup.MarginLayoutParams)?.let { params ->
            val marginH = (16f * density).toInt()
            val marginB = (16f * density).toInt()
            params.setMargins(marginH, params.topMargin, marginH, marginB)
            snackbarView.layoutParams = params
        }

        if (actionText != null && onActionClick != null) {
            snackbar.setAction(actionText, onActionClick)
        }
        snackbar.show()
        return snackbar
    }

    fun ThemeChangeListener(activity: AppCompatActivity) {
        listener?.let { preferences.unregisterOnSharedPreferenceChangeListener(it) }
        val activityRef = WeakReference(activity)
        val relevantKeys = setOf(
            Settings.PREF_STATIC_THEME_COLOR,
            Settings.PREF_THEME_MODE,
            Settings.PREF_BLACK_BACKGROUNDS,
            Settings.PREF_UI_DESIGN_STYLE,
            Settings.PREF_ACCENT_COLOR,
            Settings.PREF_UI_FONT
        )
        val newListener = SharedPreferences.OnSharedPreferenceChangeListener { _, key ->
            if (key in relevantKeys) {
                val act = activityRef.get()
                if (act != null && !act.isFinishing && !act.isDestroyed && !recreateScheduled) {
                    recreateScheduled = true
                    act.window?.decorView?.post {
                        recreateScheduled = false
                        val current = activityRef.get()
                        if (current != null && !current.isFinishing && !current.isDestroyed) {
                            current.recreate()
                        }
                    }
                }
            }
        }
        listener = newListener
        preferences.registerOnSharedPreferenceChangeListener(newListener)
        activity.lifecycle.addObserver(LifecycleEventObserver { _, event ->
            if (event == Lifecycle.Event.ON_DESTROY) {
                if (listener === newListener) {
                    preferences.unregisterOnSharedPreferenceChangeListener(newListener)
                    listener = null
                }
            }
        })
    }

    fun styleCancelButton(button: android.widget.Button?) {
        if (button == null) return
        val context = button.context
        val density = context.resources.displayMetrics.density
        button.setBackgroundResource(R.drawable.bg_cancel_button)
        button.setTextColor(Color.WHITE)
        button.setTypeface(button.typeface, android.graphics.Typeface.BOLD)
        val padH = (16f * density).toInt()
        val padV = (8f * density).toInt()
        button.setPadding(padH, padV, padH, padV)
    }
}

enum class Theme(val int: Int) {
    Default(0),
    MaterialYou(1);

    companion object {
        fun from(int: Int): Theme = entries.firstOrNull { it.int == int } ?: Default
    }
}
