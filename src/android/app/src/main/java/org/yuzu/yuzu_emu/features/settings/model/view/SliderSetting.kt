// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package org.yuzu.yuzu_emu.features.settings.model.view

import androidx.annotation.StringRes
import org.yuzu.yuzu_emu.features.settings.model.AbstractByteSetting
import org.yuzu.yuzu_emu.features.settings.model.AbstractFloatSetting
import org.yuzu.yuzu_emu.features.settings.model.AbstractIntSetting
import org.yuzu.yuzu_emu.features.settings.model.AbstractSetting
import org.yuzu.yuzu_emu.features.settings.model.AbstractShortSetting
import kotlin.math.roundToInt

class SliderSetting(
    setting: AbstractSetting,
    @StringRes titleId: Int = 0,
    titleString: String = "",
    @StringRes descriptionId: Int = 0,
    descriptionString: String = "",
    val min: Int = 0,
    val max: Int = 100,
    val units: String = ""
) : SettingsItem(setting, titleId, titleString, descriptionId, descriptionString) {
    override val type = TYPE_SLIDER

    fun getSelectedValue(needsGlobal: Boolean = false): Int {
        val raw = when (setting) {
            is AbstractByteSetting -> setting.getByte(needsGlobal).toUByte().toInt()
            is AbstractShortSetting -> setting.getShort(needsGlobal).toInt()
            is AbstractIntSetting -> setting.getInt(needsGlobal)
            is AbstractFloatSetting -> setting.getFloat(needsGlobal).roundToInt()
            else -> return -1
        }
        return raw.coerceIn(min, max)
    }

    fun setSelectedValue(value: Int) {
        val clamped = value.coerceIn(min, max)
        when (setting) {
            is AbstractByteSetting -> setting.setByte(clamped.toByte())
            is AbstractShortSetting -> setting.setShort(clamped.toShort())
            is AbstractFloatSetting -> setting.setFloat(clamped.toFloat())
            else -> (setting as AbstractIntSetting).setInt(clamped)
        }
    }
}
