// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.features.settings.ui

import android.content.Context
import androidx.appcompat.app.AppCompatActivity
import androidx.fragment.app.FragmentActivity
import androidx.preference.PreferenceManager
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.features.settings.model.AbstractBooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.AbstractIntSetting
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.features.settings.model.Settings
import org.yuzu.yuzu_emu.features.settings.model.view.HeaderSetting
import org.yuzu.yuzu_emu.features.settings.model.view.SettingsItem
import org.yuzu.yuzu_emu.features.settings.model.view.SingleChoiceSetting
import org.yuzu.yuzu_emu.features.settings.model.view.SwitchSetting
import org.yuzu.yuzu_emu.utils.FullscreenHelper
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.NativeConfig
import org.yuzu.yuzu_emu.utils.StormDesignEngine
import org.yuzu.yuzu_emu.utils.ThemeHelper

internal object SettingsAppearanceHelper {
    private fun applyLive(activity: FragmentActivity?, adapter: SettingsAdapter, updateThemeMode: Boolean) {
        activity?.let { act ->
            if (updateThemeMode) {
                (act as? AppCompatActivity)?.let { ThemeHelper.setThemeMode(it) }
            }
            StormDesignEngine.applyLiveTheme(act)
        }
        adapter.notifyDataSetChanged()
    }

    private fun saveThemePrefs(context: Context, mode: Int) {
        try {
            NativeConfig.saveGlobalConfig()
        } catch (err: Exception) {
            Log.warning("[SettingsAppearanceHelper] ${err.message ?: "error"}")
        }
        try {
            PreferenceManager.getDefaultSharedPreferences(context).edit()
                .putInt(Settings.PREF_THEME_MODE, mode)
                .putInt(Settings.PREF_STATIC_THEME_COLOR, mode)
                .apply()
        } catch (err: Exception) {
            Log.warning("[SettingsAppearanceHelper] ${err.message ?: "error"}")
        }
    }

    fun addAppearanceSettings(
        sl: ArrayList<SettingsItem>,
        context: Context,
        activityProvider: () -> FragmentActivity?,
        adapter: SettingsAdapter
    ) {
        sl.add(HeaderSetting(R.string.theme_and_color))

        val themeMode: AbstractIntSetting = object : AbstractIntSetting {
            override fun getInt(needsGlobal: Boolean): Int =
                ThemeHelper.normalizeThemeMode(IntSetting.THEME_MODE.getInt())

            override fun setInt(value: Int) {
                val normalized = ThemeHelper.normalizeThemeMode(value)
                IntSetting.THEME_MODE.setInt(normalized)
                IntSetting.STATIC_THEME_COLOR.setInt(normalized)
                IntSetting.THEME.setInt(0)
                saveThemePrefs(context, normalized)
                applyLive(activityProvider(), adapter, updateThemeMode = true)
            }

            override val key: String = IntSetting.THEME_MODE.key
            override val isRuntimeModifiable: Boolean = true
            override fun getValueAsString(needsGlobal: Boolean): String = getInt(needsGlobal).toString()
            override val defaultValue: Int = ThemeHelper.DEFAULT_THEME_MODE
            override fun reset() = setInt(defaultValue)
        }
        sl.add(
            SingleChoiceSetting(
                themeMode,
                titleId = R.string.change_theme_mode,
                choicesId = R.array.staticThemeNames,
                valuesId = R.array.staticThemeValues
            )
        )

        val accentColorSetting: AbstractIntSetting = object : AbstractIntSetting {
            override fun getInt(needsGlobal: Boolean): Int = ThemeHelper.getSelectedAccentIndex()
            override fun setInt(value: Int) {
                ThemeHelper.setSelectedAccentIndex(value)
                applyLive(activityProvider(), adapter, updateThemeMode = true)
            }

            override val key: String = Settings.PREF_ACCENT_COLOR
            override val isRuntimeModifiable: Boolean = true
            override val defaultValue: Int = 0
            override fun getValueAsString(needsGlobal: Boolean): String = getInt(needsGlobal).toString()
            override fun reset() = setInt(defaultValue)
        }
        sl.add(
            SingleChoiceSetting(
                accentColorSetting,
                titleId = R.string.accent_color_title,
                choicesId = R.array.accentColorNames,
                valuesId = R.array.accentColorValues
            )
        )

        val uiFontSetting: AbstractIntSetting = object : AbstractIntSetting {
            override fun getInt(needsGlobal: Boolean): Int = ThemeHelper.getSelectedUiFontIndex()
            override fun setInt(value: Int) {
                ThemeHelper.setSelectedUiFontIndex(value)
                applyLive(activityProvider(), adapter, updateThemeMode = true)
            }

            override val key: String = Settings.PREF_UI_FONT
            override val isRuntimeModifiable: Boolean = true
            override val defaultValue: Int = 0
            override fun getValueAsString(needsGlobal: Boolean): String = getInt(needsGlobal).toString()
            override fun reset() = setInt(defaultValue)
        }
        sl.add(
            SingleChoiceSetting(
                uiFontSetting,
                titleId = R.string.ui_font_title,
                choicesId = R.array.uiFontNames,
                valuesId = R.array.uiFontValues
            )
        )

        val iconPackSetting: AbstractIntSetting = object : AbstractIntSetting {
            override fun getInt(needsGlobal: Boolean): Int = ThemeHelper.getSelectedIconPackIndex()
            override fun setInt(value: Int) {
                ThemeHelper.setSelectedIconPackIndex(value)
                applyLive(activityProvider(), adapter, updateThemeMode = false)
            }

            override val key: String = Settings.PREF_ICON_PACK
            override val isRuntimeModifiable: Boolean = true
            override val defaultValue: Int = 0
            override fun getValueAsString(needsGlobal: Boolean): String = getInt(needsGlobal).toString()
            override fun reset() = setInt(defaultValue)
        }
        sl.add(
            SingleChoiceSetting(
                iconPackSetting,
                titleId = R.string.icon_pack_title,
                choicesId = R.array.iconPackNames,
                valuesId = R.array.iconPackValues
            )
        )

        val fullscreenSetting: AbstractBooleanSetting = object : AbstractBooleanSetting {
            override fun getBoolean(needsGlobal: Boolean): Boolean =
                FullscreenHelper.isFullscreenEnabled(context)

            override fun setBoolean(value: Boolean) {
                FullscreenHelper.setFullscreenEnabled(context, value)
                applyLive(activityProvider(), adapter, updateThemeMode = true)
            }

            override val key: String = Settings.PREF_APP_FULLSCREEN
            override val isRuntimeModifiable: Boolean = true
            override val pairedSettingKey: String = ""
            override val isSwitchable: Boolean = false
            override var global: Boolean = true
            override val isSaveable: Boolean = true
            override val defaultValue: Boolean = Settings.APP_FULLSCREEN_DEFAULT
            override fun getValueAsString(needsGlobal: Boolean): String =
                getBoolean(needsGlobal).toString()
            override fun reset() = setBoolean(defaultValue)
        }
        sl.add(
            SwitchSetting(
                fullscreenSetting,
                titleId = R.string.fullscreen_mode,
                descriptionId = R.string.fullscreen_mode_description
            )
        )
    }
}
