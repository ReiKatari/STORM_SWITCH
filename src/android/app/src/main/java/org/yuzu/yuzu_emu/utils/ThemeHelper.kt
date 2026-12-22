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

    fun getAccentColor(index: Int = 0): Int {
        return if (index in ACCENT_COLORS.indices) ACCENT_COLORS[index] else ACCENT_COLORS[0]
    }

    private const val PREF_CACHED_THEME_MODE = "storm_cached_theme_mode"
    fun cacheThemeMode(themeMode: Int) {
        try {
            if (preferences.getInt(PREF_CACHED_THEME_MODE, Int.MIN_VALUE) != themeMode) {
                preferences.edit().putInt(PREF_CACHED_THEME_MODE, themeMode).apply()
            }
        } catch (e: Exception) {
            android.util.Log.w("ThemeHelper", "Failed to cache theme mode: ${e.message}")
        }
    }

    fun getThemeModeSafe(): Int {
        if (DirectoryInitialization.areDirectoriesReady) {
            return try {
                val value = IntSetting.THEME_MODE.getInt()
                cacheThemeMode(value)
                value
            } catch (e: UnsatisfiedLinkError) {
                android.util.Log.w("ThemeHelper", "NativeConfig unavailable for theme mode: ${e.message}")
                preferences.getInt(PREF_CACHED_THEME_MODE, 0)
            } catch (e: Exception) {
                android.util.Log.w("ThemeHelper", "Failed to read theme mode: ${e.message}")
                preferences.getInt(PREF_CACHED_THEME_MODE, 0)
            }
        }
        val cached = preferences.getInt(PREF_CACHED_THEME_MODE, Int.MIN_VALUE)
        if (cached != Int.MIN_VALUE) {
            return cached
        }
        return 0
    }

    fun getSelectedStaticThemeColor(): Int {
        val themeIndex = getThemeModeSafe()
        return when (themeIndex) {
            0 -> R.style.Theme_Storm_Dark
            1 -> R.style.Theme_Storm_Night
            2 -> R.style.Theme_Storm_Day
            3 -> R.style.Theme_Storm_Midnight
            4 -> R.style.Theme_Storm_Matrix
            5 -> R.style.Theme_Storm_Cyberpunk
            6 -> R.style.Theme_Storm_Fantasy
            7 -> R.style.Theme_Storm_Warhammer40k
            8 -> R.style.Theme_Storm_Elemental
            9 -> R.style.Theme_Storm_Flagship
            10 -> R.style.Theme_Storm_Gothic
            else -> R.style.Theme_Storm_Midnight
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
            val themeMode = getThemeModeSafe()
            val isLight = themeMode == 2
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
        val themeMode = getThemeModeSafe()
        val targetNightMode = if (themeMode == 2) AppCompatDelegate.MODE_NIGHT_NO else AppCompatDelegate.MODE_NIGHT_YES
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
                .setAllCornerSizes(12f * density)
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
            Settings.PREF_UI_DESIGN_STYLE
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
