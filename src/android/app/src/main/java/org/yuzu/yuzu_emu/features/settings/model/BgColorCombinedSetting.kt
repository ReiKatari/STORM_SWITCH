// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.features.settings.model

import org.yuzu.yuzu_emu.features.settings.model.view.SettingsItem

object BgColorCombinedSetting : AbstractIntSetting {
    private val presets = arrayOf(
        intArrayOf(0, 0, 0),       // Black
        intArrayOf(20, 20, 24),    // Charcoal
        intArrayOf(13, 11, 24),    // Midnight
        intArrayOf(10, 15, 30),    // Deep navy
        intArrayOf(30, 41, 59),    // Slate
        intArrayOf(255, 255, 255)  // White
    )

    override val key: String = SettingsItem.BG_COLOR_COMBINED
    override val isRuntimeModifiable: Boolean = true
    override val defaultValue: Int = 0
    override val isSwitchable: Boolean = true
    override val isSaveable: Boolean = true

    override var global: Boolean
        get() = ByteSetting.BG_RED.global && ByteSetting.BG_GREEN.global && ByteSetting.BG_BLUE.global
        set(value) {
            ByteSetting.BG_RED.global = value
            ByteSetting.BG_GREEN.global = value
            ByteSetting.BG_BLUE.global = value
        }

    override fun getInt(needsGlobal: Boolean): Int {
        val r = ByteSetting.BG_RED.getByte(needsGlobal).toUByte().toInt()
        val g = ByteSetting.BG_GREEN.getByte(needsGlobal).toUByte().toInt()
        val b = ByteSetting.BG_BLUE.getByte(needsGlobal).toUByte().toInt()
        var bestIdx = 0
        var bestDist = Int.MAX_VALUE
        presets.forEachIndexed { idx, rgb ->
            val dr = r - rgb[0]
            val dg = g - rgb[1]
            val db = b - rgb[2]
            val dist = dr * dr + dg * dg + db * db
            if (dist < bestDist) {
                bestDist = dist
                bestIdx = idx
            }
        }
        return bestIdx
    }

    override fun setInt(value: Int) {
        val rgb = presets[value.coerceIn(0, presets.lastIndex)]
        ByteSetting.BG_RED.setByte(rgb[0].toByte())
        ByteSetting.BG_GREEN.setByte(rgb[1].toByte())
        ByteSetting.BG_BLUE.setByte(rgb[2].toByte())
    }

    override fun getValueAsString(needsGlobal: Boolean): String = getInt(needsGlobal).toString()

    override fun reset() = setInt(defaultValue)
}
