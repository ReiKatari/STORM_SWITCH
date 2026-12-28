// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.content.Context
import android.os.Build
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.features.input.NativeInput
import org.yuzu.yuzu_emu.features.input.YuzuInputOverlayDevice
import org.yuzu.yuzu_emu.features.input.YuzuPhysicalDevice
import org.yuzu.yuzu_emu.features.input.model.NativeAnalog
import org.yuzu.yuzu_emu.features.input.model.NativeButton
import java.util.Locale
import kotlin.math.hypot
import kotlin.math.roundToInt

object InputHandler {
    var androidControllers = mapOf<Int, YuzuPhysicalDevice>()
    var registeredControllers = mutableListOf<ParamPackage>()

    private const val PREFS_CONTROLLER_SLOTS = "storm_controller_slots"
    private const val STICK_TO_DPAD_THRESHOLD = 0.5f

    private val swapLock = Any()
    private val keyboardLock = Any()
    private val pressedKeyboardButtons = mutableMapOf<Int, NativeButton>()
    private var keyWPressed = false
    private var keyAPressed = false
    private var keySPressed = false
    private var keyDPressed = false

    @Volatile
    private var cachedPlayer1KeyboardBindings: Map<Int, NativeButton> = emptyMap()

    @Volatile
    private var keyboardBindingsLoaded = false

    @Volatile
    var isStickDpadSwapped: Boolean = false
        private set

    @Volatile
    private var cachedButtonLayout: Int = 0

    fun refreshButtonLayout() {
        cachedButtonLayout = try {
            org.yuzu.yuzu_emu.features.settings.model.IntSetting.BUTTON_LAYOUT.getInt()
        } catch (_: Exception) {
            0
        }
    }

    private fun withButtonLayout(buttonId: Int): Int {
        if (cachedButtonLayout != 2) return buttonId // 2 = Nintendo (swap A/B and X/Y)
        return when (buttonId) {
            KeyEvent.KEYCODE_BUTTON_A -> KeyEvent.KEYCODE_BUTTON_B
            KeyEvent.KEYCODE_BUTTON_B -> KeyEvent.KEYCODE_BUTTON_A
            KeyEvent.KEYCODE_BUTTON_X -> KeyEvent.KEYCODE_BUTTON_Y
            KeyEvent.KEYCODE_BUTTON_Y -> KeyEvent.KEYCODE_BUTTON_X
            else -> buttonId
        }
    }

    private data class DpadKeyState(
        var up: Boolean = false,
        var down: Boolean = false,
        var left: Boolean = false,
        var right: Boolean = false
    )

    private data class AxisPairState(
        var x: Float = 0f,
        var y: Float = 0f
    )

    private data class StickDpadDigitalState(
        var up: Boolean = false,
        var down: Boolean = false,
        var left: Boolean = false,
        var right: Boolean = false,
        var hatX: Float = 0f,
        var hatY: Float = 0f
    )

    private val portDpadKeyStates = mutableMapOf<Int, DpadKeyState>()
    private val portHatAxisStates = mutableMapOf<Int, AxisPairState>()
    private val portStickDpadDigitalStates = mutableMapOf<Int, StickDpadDigitalState>()

    private var lastMouseX = Float.NaN
    private var lastMouseY = Float.NaN
    private var pendingRelDx = 0f
    private var pendingRelDy = 0f

    private val controllerButtons = intArrayOf(
        KeyEvent.KEYCODE_BUTTON_A,
        KeyEvent.KEYCODE_BUTTON_B,
        KeyEvent.KEYCODE_BUTTON_X,
        KeyEvent.KEYCODE_BUTTON_Y,
        KeyEvent.KEYCODE_BUTTON_L1,
        KeyEvent.KEYCODE_BUTTON_R1,
        KeyEvent.KEYCODE_BUTTON_L2,
        KeyEvent.KEYCODE_BUTTON_R2,
        KeyEvent.KEYCODE_BUTTON_THUMBL,
        KeyEvent.KEYCODE_BUTTON_THUMBR,
        KeyEvent.KEYCODE_BUTTON_START,
        KeyEvent.KEYCODE_BUTTON_SELECT,
        KeyEvent.KEYCODE_DPAD_UP,
        KeyEvent.KEYCODE_DPAD_DOWN,
        KeyEvent.KEYCODE_DPAD_LEFT,
        KeyEvent.KEYCODE_DPAD_RIGHT
    )

    private val controllerAxes = intArrayOf(
        MotionEvent.AXIS_X,
        MotionEvent.AXIS_Y,
        MotionEvent.AXIS_Z,
        MotionEvent.AXIS_RX,
        MotionEvent.AXIS_RY,
        MotionEvent.AXIS_RZ,
        MotionEvent.AXIS_HAT_X,
        MotionEvent.AXIS_HAT_Y,
        MotionEvent.AXIS_LTRIGGER,
        MotionEvent.AXIS_RTRIGGER
    )

    // Currently, Android doesn't support Joy-Con D-pad buttons. We fall back to the scan code
    private const val LINUX_BUTTON_DPAD_UP = 0x220
    private const val LINUX_BUTTON_DPAD_DOWN = 0x221
    private const val LINUX_BUTTON_DPAD_LEFT = 0x222
    private const val LINUX_BUTTON_DPAD_RIGHT = 0x223

    fun isPhysicalGameController(device: InputDevice?): Boolean {
        device ?: return false

        if (device.isVirtual) {
            return false
        }

        val sources = device.sources
        val hasControllerSource =
            sources and InputDevice.SOURCE_GAMEPAD == InputDevice.SOURCE_GAMEPAD ||
                sources and InputDevice.SOURCE_JOYSTICK == InputDevice.SOURCE_JOYSTICK
        if (!hasControllerSource) {
            return false
        }

        val hasControllerButtons = device.hasKeys(*controllerButtons).any { it }
        val hasControllerAxes = device.motionRanges.any { range ->
            controllerAxes.contains(range.axis)
        }
        return hasControllerButtons || hasControllerAxes
    }

    fun isPhysicalKeyboard(device: InputDevice?): Boolean {
        device ?: return false
        if (device.isVirtual) {
            return false
        }
        if (isPhysicalGameController(device)) {
            return false
        }
        return (device.sources and InputDevice.SOURCE_KEYBOARD) == InputDevice.SOURCE_KEYBOARD
    }

    fun isPhysicalKeyboardEvent(event: KeyEvent): Boolean {
        if ((event.source and InputDevice.SOURCE_KEYBOARD) != InputDevice.SOURCE_KEYBOARD) {
            return false
        }
        val device = event.device
        return device != null && !device.isVirtual && !isPhysicalGameController(device)
    }

    fun resetPhysicalKeyboardState() {
        val buttonsToRelease: List<NativeButton>
        val needStickReset: Boolean
        synchronized(keyboardLock) {
            buttonsToRelease = pressedKeyboardButtons.values.distinct()
            pressedKeyboardButtons.clear()
            needStickReset = keyWPressed || keyAPressed || keySPressed || keyDPressed
            keyWPressed = false
            keyAPressed = false
            keySPressed = false
            keyDPressed = false
        }
        buttonsToRelease.forEach { button ->
            NativeInput.onOverlayButtonEvent(
                NativeInput.Player1Device,
                button,
                NativeInput.ButtonState.RELEASED
            )
        }
        if (needStickReset) {
            NativeInput.onOverlayJoystickEvent(
                NativeInput.Player1Device,
                NativeAnalog.LStick,
                0f,
                0f
            )
        }
    }

    private fun refreshKeyboardBindings() {
        if (!NativeLibrary.isNativeLoaded) {
            return
        }
        val inputSettings = runCatching {
            NativeConfig.getInputSettings(!NativeConfig.isPerGameConfigLoaded())
        }.getOrNull() ?: return
        val player1 = inputSettings.getOrNull(0) ?: return
        val parsed = mutableMapOf<Int, NativeButton>()
        val nativeButtons = NativeButton.entries
        player1.buttons.forEachIndexed { index, raw ->
            if (index >= nativeButtons.size || raw.isEmpty() || raw == "[empty]") {
                return@forEachIndexed
            }
            val pkg = ParamPackage(raw)
            val engine = pkg.get("engine", "")
            if (engine == "android" || engine == "keyboard") {
                val keyCode = pkg.get("button", -1).takeIf { it > 0 }
                    ?: pkg.get("code", -1).takeIf { it > 0 }
                    ?: -1
                if (keyCode > 0) {
                    parsed[keyCode] = nativeButtons[index]
                }
            }
        }
        cachedPlayer1KeyboardBindings = parsed
        keyboardBindingsLoaded = true
    }

    private fun isSystemPassThroughKey(keyCode: Int): Boolean {
        return when (keyCode) {
            KeyEvent.KEYCODE_BACK,
            KeyEvent.KEYCODE_VOLUME_UP,
            KeyEvent.KEYCODE_VOLUME_DOWN,
            KeyEvent.KEYCODE_VOLUME_MUTE,
            KeyEvent.KEYCODE_HOME,
            KeyEvent.KEYCODE_APP_SWITCH,
            KeyEvent.KEYCODE_MENU,
            KeyEvent.KEYCODE_POWER,
            KeyEvent.KEYCODE_CAMERA,
            KeyEvent.KEYCODE_SEARCH,
            KeyEvent.KEYCODE_ESCAPE,
            KeyEvent.KEYCODE_F5,
            KeyEvent.KEYCODE_F7,
            KeyEvent.KEYCODE_HEADSETHOOK,
            KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE,
            KeyEvent.KEYCODE_MEDIA_PLAY,
            KeyEvent.KEYCODE_MEDIA_PAUSE,
            KeyEvent.KEYCODE_MEDIA_STOP,
            KeyEvent.KEYCODE_MEDIA_NEXT,
            KeyEvent.KEYCODE_MEDIA_PREVIOUS -> true
            else -> false
        }
    }

    private fun defaultPhysicalKeyboardButton(keyCode: Int): NativeButton? {
        return when (keyCode) {
            KeyEvent.KEYCODE_DPAD_UP -> NativeButton.DUp
            KeyEvent.KEYCODE_DPAD_DOWN -> NativeButton.DDown
            KeyEvent.KEYCODE_DPAD_LEFT -> NativeButton.DLeft
            KeyEvent.KEYCODE_DPAD_RIGHT -> NativeButton.DRight
            KeyEvent.KEYCODE_L, KeyEvent.KEYCODE_SPACE -> NativeButton.A
            KeyEvent.KEYCODE_K -> NativeButton.B
            KeyEvent.KEYCODE_I -> NativeButton.X
            KeyEvent.KEYCODE_J -> NativeButton.Y
            KeyEvent.KEYCODE_Q -> NativeButton.L
            KeyEvent.KEYCODE_E -> NativeButton.R
            KeyEvent.KEYCODE_Z -> NativeButton.ZL
            KeyEvent.KEYCODE_X -> NativeButton.ZR
            KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> NativeButton.Plus
            KeyEvent.KEYCODE_TAB, KeyEvent.KEYCODE_SHIFT_RIGHT, KeyEvent.KEYCODE_BACKSLASH -> NativeButton.Minus
            else -> null
        }
    }

    private fun isLeftStickKey(keyCode: Int): Boolean {
        return keyCode == KeyEvent.KEYCODE_W ||
            keyCode == KeyEvent.KEYCODE_A ||
            keyCode == KeyEvent.KEYCODE_S ||
            keyCode == KeyEvent.KEYCODE_D
    }

    private fun dispatchPhysicalKeyboardKeyEvent(event: KeyEvent): Boolean {
        val action = when (event.action) {
            KeyEvent.ACTION_DOWN -> NativeInput.ButtonState.PRESSED
            KeyEvent.ACTION_UP -> NativeInput.ButtonState.RELEASED
            else -> return false
        }

        val keyCode = event.keyCode
        if (keyCode == KeyEvent.KEYCODE_UNKNOWN || isSystemPassThroughKey(keyCode)) {
            return false
        }

        if (!keyboardBindingsLoaded) {
            refreshKeyboardBindings()
        }

        val boundButton = cachedPlayer1KeyboardBindings[keyCode]
        if (boundButton != null) {
            if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount > 0) {
                return true
            }
            val shouldSend = synchronized(keyboardLock) {
                if (action == NativeInput.ButtonState.PRESSED) {
                    pressedKeyboardButtons[keyCode] = boundButton
                    true
                } else {
                    pressedKeyboardButtons.remove(keyCode)
                    pressedKeyboardButtons.values.none { it == boundButton }
                }
            }
            if (shouldSend) {
                NativeInput.onOverlayButtonEvent(NativeInput.Player1Device, boundButton, action)
            }
            return true
        }

        if (isLeftStickKey(keyCode)) {
            if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount > 0) {
                return true
            }
            val pressed = (action == NativeInput.ButtonState.PRESSED)
            val stickX: Float
            val stickY: Float
            synchronized(keyboardLock) {
                when (keyCode) {
                    KeyEvent.KEYCODE_W -> keyWPressed = pressed
                    KeyEvent.KEYCODE_A -> keyAPressed = pressed
                    KeyEvent.KEYCODE_S -> keySPressed = pressed
                    KeyEvent.KEYCODE_D -> keyDPressed = pressed
                }
                val rawX = (if (keyDPressed) 1f else 0f) - (if (keyAPressed) 1f else 0f)
                val rawY = (if (keyWPressed) 1f else 0f) - (if (keySPressed) 1f else 0f)
                val len = hypot(rawX.toDouble(), rawY.toDouble()).toFloat()
                if (len > 1f) {
                    stickX = rawX / len
                    stickY = rawY / len
                } else {
                    stickX = rawX
                    stickY = rawY
                }
            }
            NativeInput.onOverlayJoystickEvent(
                NativeInput.Player1Device,
                NativeAnalog.LStick,
                stickX,
                stickY
            )
            return true
        }

        val mappedButton = defaultPhysicalKeyboardButton(keyCode) ?: return false
        if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount > 0) {
            return true
        }
        val shouldSend = synchronized(keyboardLock) {
            if (action == NativeInput.ButtonState.PRESSED) {
                pressedKeyboardButtons[keyCode] = mappedButton
                true
            } else {
                pressedKeyboardButtons.remove(keyCode)
                pressedKeyboardButtons.values.none { it == mappedButton }
            }
        }
        if (shouldSend) {
            NativeInput.onOverlayButtonEvent(NativeInput.Player1Device, mappedButton, action)
        }
        return true
    }

    fun InputDevice.getPersistentDescriptor(): String {
        val desc = descriptor?.trim() ?: ""
        if (desc.isNotEmpty()) {
            return desc
        }
        return String.format(Locale.ROOT, "%04x:%04x:%s", vendorId, productId, name ?: "Gamepad")
    }

    fun getControllerForDevice(device: InputDevice?): YuzuPhysicalDevice? {
        device ?: return null
        return androidControllers[device.id]
            ?: androidControllers[device.controllerNumber]
    }

    fun toggleStickDpadSwap(): Boolean = synchronized(swapLock) {
        neutralizeStickAndDpadOnAllPlayersLocked()
        portDpadKeyStates.clear()
        portHatAxisStates.clear()
        portStickDpadDigitalStates.clear()
        val nextState = !isStickDpadSwapped
        isStickDpadSwapped = nextState
        nextState
    }

    private fun neutralizeStickAndDpadOnAllPlayersLocked() {
        val targets = LinkedHashSet<Pair<String, Int>>()
        androidControllers.values.distinctBy { it.getPort() }.forEach { device ->
            targets.add(device.getGUID() to device.getPort())
        }
        registeredControllers.forEach { pkg ->
            val guid = pkg.get("guid", "")
            val port = pkg.get("port", -1)
            if (guid.isNotEmpty() &&
                guid != "00000000000000000000000000000000" &&
                port in 0..7
            ) {
                targets.add(guid to port)
            }
        }
        for ((guid, port) in targets) {
            NativeInput.onGamePadAxisEvent(guid, port, MotionEvent.AXIS_X, 0f)
            NativeInput.onGamePadAxisEvent(guid, port, MotionEvent.AXIS_Y, 0f)
            NativeInput.onGamePadAxisEvent(guid, port, MotionEvent.AXIS_HAT_X, 0f)
            NativeInput.onGamePadAxisEvent(guid, port, MotionEvent.AXIS_HAT_Y, 0f)
            NativeInput.onGamePadButtonEvent(
                guid,
                port,
                KeyEvent.KEYCODE_DPAD_UP,
                NativeInput.ButtonState.RELEASED
            )
            NativeInput.onGamePadButtonEvent(
                guid,
                port,
                KeyEvent.KEYCODE_DPAD_DOWN,
                NativeInput.ButtonState.RELEASED
            )
            NativeInput.onGamePadButtonEvent(
                guid,
                port,
                KeyEvent.KEYCODE_DPAD_LEFT,
                NativeInput.ButtonState.RELEASED
            )
            NativeInput.onGamePadButtonEvent(
                guid,
                port,
                KeyEvent.KEYCODE_DPAD_RIGHT,
                NativeInput.ButtonState.RELEASED
            )
        }
    }

    private fun isDpadKeyCode(buttonId: Int): Boolean =
        buttonId == KeyEvent.KEYCODE_DPAD_UP ||
            buttonId == KeyEvent.KEYCODE_DPAD_DOWN ||
            buttonId == KeyEvent.KEYCODE_DPAD_LEFT ||
            buttonId == KeyEvent.KEYCODE_DPAD_RIGHT

    private fun handleSwappedDpadKeyLocked(
        guid: String,
        port: Int,
        buttonId: Int,
        pressed: Boolean
    ) {
        val keyState = portDpadKeyStates.getOrPut(port) { DpadKeyState() }
        val hatState = portHatAxisStates.getOrPut(port) { AxisPairState() }
        when (buttonId) {
            KeyEvent.KEYCODE_DPAD_UP -> {
                keyState.up = pressed
                val keyY = (if (keyState.down) 1f else 0f) - (if (keyState.up) 1f else 0f)
                val effectiveY = if (keyY != 0f) keyY else hatState.y
                NativeInput.onGamePadAxisEvent(guid, port, MotionEvent.AXIS_Y, effectiveY)
            }
            KeyEvent.KEYCODE_DPAD_DOWN -> {
                keyState.down = pressed
                val keyY = (if (keyState.down) 1f else 0f) - (if (keyState.up) 1f else 0f)
                val effectiveY = if (keyY != 0f) keyY else hatState.y
                NativeInput.onGamePadAxisEvent(guid, port, MotionEvent.AXIS_Y, effectiveY)
            }
            KeyEvent.KEYCODE_DPAD_LEFT -> {
                keyState.left = pressed
                val keyX = (if (keyState.right) 1f else 0f) - (if (keyState.left) 1f else 0f)
                val effectiveX = if (keyX != 0f) keyX else hatState.x
                NativeInput.onGamePadAxisEvent(guid, port, MotionEvent.AXIS_X, effectiveX)
            }
            KeyEvent.KEYCODE_DPAD_RIGHT -> {
                keyState.right = pressed
                val keyX = (if (keyState.right) 1f else 0f) - (if (keyState.left) 1f else 0f)
                val effectiveX = if (keyX != 0f) keyX else hatState.x
                NativeInput.onGamePadAxisEvent(guid, port, MotionEvent.AXIS_X, effectiveX)
            }
        }
    }

    private fun handleSwappedMotionAxisLocked(
        guid: String,
        port: Int,
        axis: Int,
        value: Float,
        hasHatAxes: Boolean
    ) {
        when (axis) {
            MotionEvent.AXIS_HAT_X -> {
                val hatState = portHatAxisStates.getOrPut(port) { AxisPairState() }
                hatState.x = value
                val keyState = portDpadKeyStates[port]
                val keyX = if (keyState != null) {
                    (if (keyState.right) 1f else 0f) - (if (keyState.left) 1f else 0f)
                } else {
                    0f
                }
                val effectiveX = if (keyX != 0f) keyX else value
                NativeInput.onGamePadAxisEvent(guid, port, MotionEvent.AXIS_X, effectiveX)
            }
            MotionEvent.AXIS_HAT_Y -> {
                val hatState = portHatAxisStates.getOrPut(port) { AxisPairState() }
                hatState.y = value
                val keyState = portDpadKeyStates[port]
                val keyY = if (keyState != null) {
                    (if (keyState.down) 1f else 0f) - (if (keyState.up) 1f else 0f)
                } else {
                    0f
                }
                val effectiveY = if (keyY != 0f) keyY else value
                NativeInput.onGamePadAxisEvent(guid, port, MotionEvent.AXIS_Y, effectiveY)
            }
            MotionEvent.AXIS_X -> {
                val digitalState = portStickDpadDigitalStates.getOrPut(port) {
                    StickDpadDigitalState()
                }
                val leftPressed = value <= -STICK_TO_DPAD_THRESHOLD
                val rightPressed = value >= STICK_TO_DPAD_THRESHOLD
                if (leftPressed != digitalState.left) {
                    digitalState.left = leftPressed
                    NativeInput.onGamePadButtonEvent(
                        guid,
                        port,
                        KeyEvent.KEYCODE_DPAD_LEFT,
                        if (leftPressed) {
                            NativeInput.ButtonState.PRESSED
                        } else {
                            NativeInput.ButtonState.RELEASED
                        }
                    )
                }
                if (rightPressed != digitalState.right) {
                    digitalState.right = rightPressed
                    NativeInput.onGamePadButtonEvent(
                        guid,
                        port,
                        KeyEvent.KEYCODE_DPAD_RIGHT,
                        if (rightPressed) {
                            NativeInput.ButtonState.PRESSED
                        } else {
                            NativeInput.ButtonState.RELEASED
                        }
                    )
                }
                if (hasHatAxes) {
                    val hatValX = if (rightPressed) 1f else if (leftPressed) -1f else 0f
                    if (hatValX != digitalState.hatX) {
                        digitalState.hatX = hatValX
                        NativeInput.onGamePadAxisEvent(guid, port, MotionEvent.AXIS_HAT_X, hatValX)
                    }
                }
            }
            MotionEvent.AXIS_Y -> {
                val digitalState = portStickDpadDigitalStates.getOrPut(port) {
                    StickDpadDigitalState()
                }
                val upPressed = value <= -STICK_TO_DPAD_THRESHOLD
                val downPressed = value >= STICK_TO_DPAD_THRESHOLD
                if (upPressed != digitalState.up) {
                    digitalState.up = upPressed
                    NativeInput.onGamePadButtonEvent(
                        guid,
                        port,
                        KeyEvent.KEYCODE_DPAD_UP,
                        if (upPressed) {
                            NativeInput.ButtonState.PRESSED
                        } else {
                            NativeInput.ButtonState.RELEASED
                        }
                    )
                }
                if (downPressed != digitalState.down) {
                    digitalState.down = downPressed
                    NativeInput.onGamePadButtonEvent(
                        guid,
                        port,
                        KeyEvent.KEYCODE_DPAD_DOWN,
                        if (downPressed) {
                            NativeInput.ButtonState.PRESSED
                        } else {
                            NativeInput.ButtonState.RELEASED
                        }
                    )
                }
                if (hasHatAxes) {
                    val hatValY = if (downPressed) 1f else if (upPressed) -1f else 0f
                    if (hatValY != digitalState.hatY) {
                        digitalState.hatY = hatValY
                        NativeInput.onGamePadAxisEvent(guid, port, MotionEvent.AXIS_HAT_Y, hatValY)
                    }
                }
            }
            else -> NativeInput.onGamePadAxisEvent(guid, port, axis, value)
        }
    }

    fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (isPhysicalKeyboardEvent(event)) {
            return dispatchPhysicalKeyboardKeyEvent(event)
        }

        if (event.device != null && !isPhysicalGameController(event.device)) {
            return false
        }

        val action = when (event.action) {
            KeyEvent.ACTION_DOWN -> NativeInput.ButtonState.PRESSED
            KeyEvent.ACTION_UP -> NativeInput.ButtonState.RELEASED
            else -> return false
        }

        var controllerData = getControllerForDevice(event.device)
        if (controllerData == null) {
            updateControllerData()
            controllerData = getControllerForDevice(event.device) ?: return false
        }

        val buttonId = withButtonLayout(getButtonIdFromEvent(event))
        synchronized(swapLock) {
            if (isStickDpadSwapped && isDpadKeyCode(buttonId)) {
                handleSwappedDpadKeyLocked(
                    controllerData.getGUID(),
                    controllerData.getPort(),
                    buttonId,
                    action == NativeInput.ButtonState.PRESSED
                )
                return true
            }
        }

        NativeInput.onGamePadButtonEvent(
            controllerData.getGUID(),
            controllerData.getPort(),
            buttonId,
            action
        )
        return true
    }

    fun getButtonIdFromEvent(event: KeyEvent): Int {
        if (event.keyCode == 0) {
            return when (event.scanCode) {
                LINUX_BUTTON_DPAD_UP -> KeyEvent.KEYCODE_DPAD_UP
                LINUX_BUTTON_DPAD_DOWN -> KeyEvent.KEYCODE_DPAD_DOWN
                LINUX_BUTTON_DPAD_LEFT -> KeyEvent.KEYCODE_DPAD_LEFT
                LINUX_BUTTON_DPAD_RIGHT -> KeyEvent.KEYCODE_DPAD_RIGHT
                else -> return 0
            }
        }
        return event.keyCode
    }

    fun isMouseEvent(event: MotionEvent): Boolean {
        if (event.isFromSource(InputDevice.SOURCE_MOUSE)) {
            return true
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O &&
            event.isFromSource(InputDevice.SOURCE_MOUSE_RELATIVE)
        ) {
            return true
        }
        val hasPointerClass =
            (event.source and InputDevice.SOURCE_CLASS_POINTER) == InputDevice.SOURCE_CLASS_POINTER
        val isMouseTool = event.pointerCount > 0 &&
            event.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE
        return hasPointerClass && isMouseTool
    }

    fun resetMouseTracking() {
        lastMouseX = Float.NaN
        lastMouseY = Float.NaN
        pendingRelDx = 0f
        pendingRelDy = 0f
    }

    private fun mapAndroidMouseButton(actionButton: Int): Int = when (actionButton) {
        MotionEvent.BUTTON_PRIMARY -> 0
        MotionEvent.BUTTON_SECONDARY -> 1
        MotionEvent.BUTTON_TERTIARY -> 2
        MotionEvent.BUTTON_BACK -> 3
        MotionEvent.BUTTON_FORWARD -> 4
        else -> -1
    }

    fun handleMouseEvent(event: MotionEvent, surfaceWidth: Int, surfaceHeight: Int): Boolean {
        if (!isMouseEvent(event)) {
            return false
        }

        val isRelative = Build.VERSION.SDK_INT >= Build.VERSION_CODES.O &&
            event.isFromSource(InputDevice.SOURCE_MOUSE_RELATIVE)

        when (event.actionMasked) {
            MotionEvent.ACTION_BUTTON_PRESS -> {
                val button = mapAndroidMouseButton(event.actionButton)
                if (button >= 0) {
                    NativeInput.onMouseButton(button, true)
                    return true
                }
                return false
            }

            MotionEvent.ACTION_BUTTON_RELEASE -> {
                val button = mapAndroidMouseButton(event.actionButton)
                if (button >= 0) {
                    NativeInput.onMouseButton(button, false)
                    return true
                }
                return false
            }

            MotionEvent.ACTION_SCROLL -> {
                val hScroll = event.getAxisValue(MotionEvent.AXIS_HSCROLL)
                val vScroll = event.getAxisValue(MotionEvent.AXIS_VSCROLL)
                val dx = if (hScroll != 0f && hScroll.roundToInt() == 0) {
                    if (hScroll > 0f) 1 else -1
                } else {
                    hScroll.roundToInt()
                }
                val dy = if (vScroll != 0f && vScroll.roundToInt() == 0) {
                    if (vScroll > 0f) 1 else -1
                } else {
                    vScroll.roundToInt()
                }
                if (dx != 0 || dy != 0) {
                    NativeInput.onMouseScroll(dx, dy)
                }
                return true
            }

            MotionEvent.ACTION_HOVER_ENTER -> {
                if (!isRelative) {
                    lastMouseX = event.x
                    lastMouseY = event.y
                    val nx = if (surfaceWidth > 0) (event.x / surfaceWidth.toFloat()).coerceIn(0f, 1f) else 0f
                    val ny = if (surfaceHeight > 0) (event.y / surfaceHeight.toFloat()).coerceIn(0f, 1f) else 0f
                    NativeInput.onMouseMove(nx, ny, 0, 0, false)
                }
                return true
            }

            MotionEvent.ACTION_MOVE,
            MotionEvent.ACTION_HOVER_MOVE,
            MotionEvent.ACTION_DOWN -> {
                if (isRelative) {
                    val relX = event.getAxisValue(MotionEvent.AXIS_RELATIVE_X)
                    val relY = event.getAxisValue(MotionEvent.AXIS_RELATIVE_Y)
                    val rawDx = if (relX != 0f || relY != 0f) relX else event.x
                    val rawDy = if (relX != 0f || relY != 0f) relY else event.y
                    pendingRelDx += rawDx
                    pendingRelDy += rawDy
                    val dx = pendingRelDx.roundToInt()
                    val dy = pendingRelDy.roundToInt()
                    pendingRelDx -= dx
                    pendingRelDy -= dy
                    if (dx != 0 || dy != 0) {
                        NativeInput.onMouseMove(0f, 0f, dx, dy, true)
                    }
                } else {
                    val nx = if (surfaceWidth > 0) (event.x / surfaceWidth.toFloat()).coerceIn(0f, 1f) else 0f
                    val ny = if (surfaceHeight > 0) (event.y / surfaceHeight.toFloat()).coerceIn(0f, 1f) else 0f
                    val dx: Int
                    val dy: Int
                    if (lastMouseX.isNaN() || lastMouseY.isNaN()) {
                        lastMouseX = event.x
                        lastMouseY = event.y
                        dx = 0
                        dy = 0
                    } else {
                        dx = (event.x - lastMouseX).roundToInt()
                        dy = (event.y - lastMouseY).roundToInt()
                        lastMouseX += dx
                        lastMouseY += dy
                    }
                    NativeInput.onMouseMove(nx, ny, dx, dy, false)
                }
                return true
            }

            MotionEvent.ACTION_HOVER_EXIT,
            MotionEvent.ACTION_CANCEL -> {
                resetMouseTracking()
                return true
            }

            MotionEvent.ACTION_UP -> return true

            else -> return false
        }
    }

    fun dispatchGenericMotionEvent(
        event: MotionEvent,
        surfaceWidth: Int = 0,
        surfaceHeight: Int = 0
    ): Boolean {
        if (isMouseEvent(event)) {
            return handleMouseEvent(event, surfaceWidth, surfaceHeight)
        }
        val device = event.device
        var controllerData = getControllerForDevice(device)
        if (controllerData == null) {
            updateControllerData()
            controllerData = getControllerForDevice(device) ?: return false
        }
        val guid = controllerData.getGUID()
        val port = controllerData.getPort()
        synchronized(swapLock) {
            val swapped = isStickDpadSwapped
            val hasHatAxes = device?.getMotionRange(MotionEvent.AXIS_HAT_X) != null &&
                device.getMotionRange(MotionEvent.AXIS_HAT_Y) != null
            device?.motionRanges?.forEach {
                val rawValue = event.getAxisValue(it.axis)
                val normalizedValue = if ((
                        it.axis == MotionEvent.AXIS_GAS ||
                            it.axis == MotionEvent.AXIS_BRAKE
                        ) && it.min < 0f
                ) {
                    (rawValue - it.min) / (it.max - it.min).coerceAtLeast(0.001f)
                } else {
                    rawValue
                }
                if (!swapped) {
                    NativeInput.onGamePadAxisEvent(guid, port, it.axis, normalizedValue)
                } else {
                    handleSwappedMotionAxisLocked(
                        guid,
                        port,
                        it.axis,
                        normalizedValue,
                        hasHatAxes
                    )
                }
            }
        }
        return true
    }

    fun getDevices(): Map<Int, YuzuPhysicalDevice> {
        val resultControllers = mutableMapOf<Int, YuzuPhysicalDevice>()
        val deviceIds = InputDevice.getDeviceIds()
        val physicalDevices = deviceIds.toList().mapNotNull { InputDevice.getDevice(it) }
            .filter { isPhysicalGameController(it) }
            .distinctBy { it.id }

        if (physicalDevices.isEmpty()) {
            return emptyMap()
        }

        val prefs = YuzuApplication.appContext.getSharedPreferences(PREFS_CONTROLLER_SLOTS, Context.MODE_PRIVATE)
        val inputSettings = NativeConfig.getInputSettings(true)

        // Track slots claimed in this session pass (0..7 for Player 1..8)
        val assignedSlots = mutableMapOf<InputDevice, Int>()
        val usedSlots = mutableSetOf<Int>()

        // 1. First pass: restore previously assigned slots for controllers that reconnect
        for (device in physicalDevices) {
            val key = device.getPersistentDescriptor()
            val savedSlot = prefs.getInt(key, -1)
            if (savedSlot in 0..7 && !usedSlots.contains(savedSlot)) {
                assignedSlots[device] = savedSlot
                usedSlots.add(savedSlot)
            }
        }

        // 2. Second pass: assign lowest available free slot for any new controllers
        val editor = prefs.edit()
        for (device in physicalDevices) {
            if (!assignedSlots.containsKey(device)) {
                var freeSlot = 0
                while (freeSlot < 8 && usedSlots.contains(freeSlot)) {
                    freeSlot++
                }
                if (freeSlot >= 8) {
                    freeSlot = 7 // Fallback cap at Player 8
                }
                assignedSlots[device] = freeSlot
                usedSlots.add(freeSlot)
                editor.putInt(device.getPersistentDescriptor(), freeSlot)
            }
        }
        editor.apply()

        // 3. Build physical devices and index by both device.id and controllerNumber
        for ((device, slot) in assignedSlots) {
            val useSystemVibrator = if (slot < inputSettings.size) inputSettings[slot].useSystemVibrator else false
            val physicalDevice = YuzuPhysicalDevice(device, slot, useSystemVibrator)
            // Index by runtime device ID (unique per hardware device at runtime)
            resultControllers[device.id] = physicalDevice
            // Also index by controllerNumber if not conflicting
            if (!resultControllers.containsKey(device.controllerNumber)) {
                resultControllers[device.controllerNumber] = physicalDevice
            }
        }

        return resultControllers
    }

    fun updateControllerData() {
        refreshButtonLayout()
        refreshKeyboardBindings()
        resetPhysicalKeyboardState()
        androidControllers = getDevices()

        // Register distinct physical devices by assigned port
        val uniqueControllers = androidControllers.values.distinctBy { it.getPort() }
        uniqueControllers.forEach {
            NativeInput.registerController(it)
        }

        // Register the input overlay on a dedicated port for all player 1 vibrations
        NativeInput.registerController(YuzuInputOverlayDevice(androidControllers.isEmpty(), 100))

        registeredControllers.clear()
        NativeInput.getInputDevices().forEach {
            registeredControllers.add(ParamPackage(it))
        }
        registeredControllers.sortBy { it.get("port", 0) }

        // Ensure connected state and default button mappings for all active controllers
        ensureControllersConnectedAndMapped(uniqueControllers)
    }

    private fun extractMappedAndroidGuids(
        playerInput: org.yuzu.yuzu_emu.features.input.model.PlayerInput
    ): Set<String> {
        val guids = HashSet<String>()
        val collectFrom = { entries: Array<String> ->
            for (raw in entries) {
                if (raw.isEmpty() || raw == "[empty]") continue
                val pkg = ParamPackage(raw)
                if (pkg.get("engine", "") == "android") {
                    val guid = pkg.get("guid", "")
                    if (guid.isNotEmpty() && guid != "00000000000000000000000000000000") {
                        guids.add(guid)
                    }
                }
            }
        }
        collectFrom(playerInput.buttons)
        collectFrom(playerInput.analogs)
        collectFrom(playerInput.motions)
        return guids
    }

    private fun rebindStalePlayerGuids(
        playerInput: org.yuzu.yuzu_emu.features.input.model.PlayerInput,
        newGuid: String,
        newPort: Int,
        displayName: String
    ): Boolean {
        var modified = false
        val rewriteArray = { entries: Array<String> ->
            for (i in entries.indices) {
                val raw = entries[i]
                if (raw.isEmpty() || raw == "[empty]") continue
                val pkg = ParamPackage(raw)
                if (pkg.get("engine", "") == "android") {
                    val oldGuid = pkg.get("guid", "")
                    if (oldGuid.isNotEmpty() && oldGuid != "00000000000000000000000000000000" && oldGuid != newGuid) {
                        pkg.set("guid", newGuid)
                        pkg.set("port", newPort)
                        pkg.set("display", displayName)
                        entries[i] = pkg.serialize()
                        modified = true
                    }
                }
            }
        }
        rewriteArray(playerInput.buttons)
        rewriteArray(playerInput.analogs)
        rewriteArray(playerInput.motions)
        return modified
    }

    private fun ensureControllersConnectedAndMapped(activeControllers: List<YuzuPhysicalDevice>) {
        if (activeControllers.isEmpty()) return

        var needSave = false
        var needInputSettingsSave = false
        val inputSettings = NativeConfig.getInputSettings(true)
        val activeGuids = activeControllers.map { it.getGUID() }.toSet()

        for (controller in activeControllers) {
            val port = controller.getPort()
            if (port in 0..7) {
                // Ensure the slot is marked as connected in the emulator
                NativeInput.connectControllers(port, true)

                val playerInput = if (port < inputSettings.size) inputSettings[port] else null
                val hasMapping = playerInput?.hasMapping() == true
                val matchingParam = registeredControllers.firstOrNull { it.get("port", -1) == port }
                val displayName = matchingParam?.get("display", controller.getName()) ?: controller.getName()

                if (!hasMapping) {
                    if (matchingParam != null) {
                        NativeInput.updateMappingsWithDefault(port, matchingParam, displayName)
                        needSave = true
                    }
                } else if (playerInput != null) {
                    val controllerGuid = controller.getGUID()
                    val mappedGuids = extractMappedAndroidGuids(playerInput)
                    if (mappedGuids.isNotEmpty() &&
                        controllerGuid !in mappedGuids &&
                        mappedGuids.none { it in activeGuids }
                    ) {
                        if (playerInput.profileName.isBlank() && matchingParam != null) {
                            NativeInput.updateMappingsWithDefault(port, matchingParam, displayName)
                            needSave = true
                        } else if (rebindStalePlayerGuids(playerInput, controllerGuid, port, displayName)) {
                            needInputSettingsSave = true
                            needSave = true
                        }
                    }
                }
            }
        }

        if (needInputSettingsSave) {
            NativeConfig.setInputSettings(inputSettings, true)
        }
        if (needSave) {
            NativeConfig.saveGlobalConfig()
        }

        try {
            NativeInput.reloadInputDevices()
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[InputHandler] ${err.message ?: "error"}") }
    }

    fun InputDevice.getGUID(): String = String.format("%016x%016x", productId, vendorId)
}
