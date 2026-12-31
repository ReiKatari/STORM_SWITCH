// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.features.input

import android.content.Context
import android.view.InputDevice
import java.util.Locale

/**
 * NG-23 / NG-24: Physical gamepad auto-detection, 1-click preset specs
 * (Xbox, DualSense, DualShock 4, Switch Pro, 8BitDo, Flydigi, Bebocool MC500),
 * and per-game Quick Input Layout switcher (strictly API 27 compatible).
 */
object GamepadPresetEngine {
    enum class GamepadFamily(val displayName: String, val swapAbXy: Boolean, val enableGyro: Boolean, val deadzonePercent: Int) {
        UNKNOWN("Generic HID", false, false, 12),
        XBOX("Xbox Series / One", true, false, 12),
        DUALSENSE("DualSense (PS5)", true, true, 8),
        DUALSHOCK4("DualShock 4 (PS4)", true, true, 10),
        SWITCH_PRO("Nintendo Switch Pro", false, true, 10),
        EIGHT_BIT_DO("8BitDo Pro / Ultimate", false, true, 8),
        FLYDIGI("Flydigi Vader / Apex", true, true, 6),
        BEBOCOOL("Bebocool MC500 / BSP", true, false, 15),
        GENERIC_HID("Generic HID Gamepad", false, false, 12),
    }

    enum class QuickInputLayout(val label: String) {
        GAMEPAD("Gamepad"),
        KEYBOARD_MOUSE_FPS("Keyboard + Mouse FPS"),
        TOUCH("Touch Overlay"),
    }

    private const val PREFS_NAME = "storm_input_presets"
    private const val KEY_AUTO_SWITCH = "auto_switch_gamepad_on_connect"
    private const val KEY_LAYOUT_PREFIX = "layout_"

    fun detectFamily(device: InputDevice): GamepadFamily {
        val vid = device.vendorId
        val pid = device.productId
        when (vid) {
            0x057E -> return GamepadFamily.SWITCH_PRO
            0x045E -> return GamepadFamily.XBOX
            0x054C -> return if (pid == 0x0CE6 || pid == 0x0DF2) {
                GamepadFamily.DUALSENSE
            } else {
                GamepadFamily.DUALSHOCK4
            }
            0x2DC8 -> return GamepadFamily.EIGHT_BIT_DO
            0x04B4, 0x2F24, 0x37D7 -> return GamepadFamily.FLYDIGI
        }
        val lower = (device.name ?: "").lowercase(Locale.ROOT)
        return when {
            lower.contains("bebocool") || lower.contains("mc500") || lower.contains("bsp-") ->
                GamepadFamily.BEBOCOOL
            lower.contains("flydigi") || lower.contains("vader") || lower.contains("apex") ->
                GamepadFamily.FLYDIGI
            lower.contains("8bitdo") -> GamepadFamily.EIGHT_BIT_DO
            lower.contains("dualsense") -> GamepadFamily.DUALSENSE
            lower.contains("dualshock") -> GamepadFamily.DUALSHOCK4
            lower.contains("xbox") || lower.contains("xinput") -> GamepadFamily.XBOX
            lower.contains("pro controller") || lower.contains("joy-con") -> GamepadFamily.SWITCH_PRO
            lower.isEmpty() -> GamepadFamily.UNKNOWN
            else -> GamepadFamily.GENERIC_HID
        }
    }

    fun detectConnectedFamily(): GamepadFamily {
        for (id in InputDevice.getDeviceIds()) {
            val dev = InputDevice.getDevice(id) ?: continue
            val isPad = (dev.sources and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
                (dev.sources and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
            if (isPad) {
                return detectFamily(dev)
            }
        }
        return GamepadFamily.UNKNOWN
    }

    fun isAutoSwitchEnabled(context: Context): Boolean =
        context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .getBoolean(KEY_AUTO_SWITCH, true)

    fun setAutoSwitchEnabled(context: Context, enabled: Boolean) {
        context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .edit().putBoolean(KEY_AUTO_SWITCH, enabled).apply()
    }

    fun getPerGameLayout(context: Context, programId: Long): QuickInputLayout {
        val ordinal = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .getInt(KEY_LAYOUT_PREFIX + programId.toString(16), 0)
        return QuickInputLayout.values().getOrElse(ordinal) { QuickInputLayout.GAMEPAD }
    }

    fun setPerGameLayout(context: Context, programId: Long, layout: QuickInputLayout) {
        context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .edit().putInt(KEY_LAYOUT_PREFIX + programId.toString(16), layout.ordinal).apply()
    }

    fun cycleQuickLayout(context: Context, programId: Long): QuickInputLayout {
        val nextOrd = (getPerGameLayout(context, programId).ordinal + 1) % QuickInputLayout.values().size
        val next = QuickInputLayout.values()[nextOrd]
        setPerGameLayout(context, programId, next)
        return next
    }
}
