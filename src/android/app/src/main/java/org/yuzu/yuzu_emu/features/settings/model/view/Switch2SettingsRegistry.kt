// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.features.settings.model.view

import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.IntSetting

object Switch2SettingsRegistry {
    fun registerAll(put: (SettingsItem) -> Unit) {
        put(
            SingleChoiceSetting(
                IntSetting.CONSOLE_HARDWARE_MODE,
                titleId = R.string.console_hardware_mode,
                descriptionId = R.string.console_hardware_mode_description,
                choicesId = R.array.consoleHardwareModeNames,
                valuesId = R.array.consoleHardwareModeValues
            )
        )
        put(
            SingleChoiceSetting(
                IntSetting.NX2_DLSS_MODE,
                titleId = R.string.nx2_dlss_mode,
                descriptionId = R.string.nx2_dlss_mode_description,
                choicesId = R.array.nx2DlssModeNames,
                valuesId = R.array.nx2DlssModeValues
            )
        )
        put(
            SingleChoiceSetting(
                IntSetting.NX2_REFRESH_RATE,
                titleId = R.string.nx2_refresh_rate,
                descriptionId = R.string.nx2_refresh_rate_description,
                choicesId = R.array.nx2RefreshRateNames,
                valuesId = R.array.nx2RefreshRateValues
            )
        )
        put(
            SingleChoiceSetting(
                IntSetting.NX2_SPARSE_TEXTURE_MODE,
                titleId = R.string.nx2_sparse_texture_mode,
                descriptionId = R.string.nx2_sparse_texture_mode_description,
                choicesId = R.array.nx2SparseTextureModeNames,
                valuesId = R.array.nx2SparseTextureModeValues
            )
        )
        put(
            SingleChoiceSetting(
                IntSetting.NX2_CPU_TOPOLOGY,
                titleId = R.string.nx2_cpu_topology,
                descriptionId = R.string.nx2_cpu_topology_description,
                choicesId = R.array.nx2CpuTopologyNames,
                valuesId = R.array.nx2CpuTopologyValues
            )
        )
        put(
            SingleChoiceSetting(
                IntSetting.MOUSE_MODE,
                titleId = R.string.mouse_mode,
                descriptionId = R.string.mouse_mode_description,
                choicesId = R.array.mouseModeNames,
                valuesId = R.array.mouseModeValues
            )
        )
        put(
            SwitchSetting(
                BooleanSetting.ENABLE_VRR,
                titleId = R.string.enable_vrr,
                descriptionId = R.string.enable_vrr_description
            )
        )
        put(
            SwitchSetting(
                BooleanSetting.ENABLE_HDR10,
                titleId = R.string.enable_hdr10,
                descriptionId = R.string.enable_hdr10_description
            )
        )
        put(
            SwitchSetting(
                BooleanSetting.MIC_ENABLED,
                titleId = R.string.mic_enabled,
                descriptionId = R.string.mic_enabled_description
            )
        )
    }

    fun systemKeys(): List<String> = listOf(
        IntSetting.CONSOLE_HARDWARE_MODE.key,
        IntSetting.NX2_CPU_TOPOLOGY.key
    )

    fun graphicsSwitch2Keys(): List<String> = listOf(
        IntSetting.NX2_DLSS_MODE.key,
        IntSetting.NX2_REFRESH_RATE.key,
        BooleanSetting.ENABLE_VRR.key,
        BooleanSetting.ENABLE_HDR10.key,
        IntSetting.NX2_SPARSE_TEXTURE_MODE.key
    )

    fun audioSwitch2Keys(): List<String> = listOf(
        BooleanSetting.MIC_ENABLED.key
    )

    fun controlsSwitch2Keys(): List<String> = listOf(
        IntSetting.MOUSE_MODE.key
    )
}
