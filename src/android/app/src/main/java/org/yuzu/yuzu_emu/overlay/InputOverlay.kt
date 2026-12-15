// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.overlay

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.text.Editable
import android.text.InputType
import android.util.AttributeSet
import android.view.HapticFeedbackConstants
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.view.View.OnTouchListener
import android.view.WindowInsets
import android.view.inputmethod.BaseInputConnection
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputConnection
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.features.input.NativeInput
import org.yuzu.yuzu_emu.features.input.model.NpadStyleIndex
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.overlay.model.OverlayLayout
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.NativeConfig

/**
 * Draws the interactive input overlay on top of the
 * emulation rendering surface.
 */
class InputOverlay(context: Context, attrs: AttributeSet?) :
    View(context, attrs),
    OnTouchListener {
    internal val overlayButtons: ArrayList<InputOverlayDrawableButton> = ArrayList()
    internal val overlayDpads: ArrayList<InputOverlayDrawableDpad> = ArrayList()
    internal val overlayJoysticks: ArrayList<InputOverlayDrawableJoystick> = ArrayList()
    private val imeEditable = Editable.Factory.getInstance().newEditable("")

    private var inEditMode = false
    private var gamelessMode = false
    internal var buttonBeingConfigured: InputOverlayDrawableButton? = null
    internal var dpadBeingConfigured: InputOverlayDrawableDpad? = null
    internal var joystickBeingConfigured: InputOverlayDrawableJoystick? = null

    internal var scaleDialog: OverlayScaleDialog? = null
    internal var touchStartX = 0f
    internal var touchStartY = 0f
    internal var hasMoved = false
    internal val moveThreshold = 20f

    private val gridPaint = Paint().apply {
        color = Color.argb(60, 255, 255, 255)
        strokeWidth = 1f
        style = Paint.Style.STROKE
    }

    private lateinit var windowInsets: WindowInsets

    var layout = OverlayLayout.Landscape

    // External listener for EmulationFragment joypad overlay auto-hide
    var touchEventListener: ((MotionEvent) -> Unit)? = null
    var onCustomAction: ((String) -> Unit)? = null

    override fun onCheckIsTextEditor(): Boolean = true

    override fun onCreateInputConnection(outAttrs: EditorInfo): InputConnection {
        imeEditable.clear()
        outAttrs.inputType =
            InputType.TYPE_CLASS_TEXT or
                InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS or
                InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD
        outAttrs.imeOptions = EditorInfo.IME_FLAG_NO_EXTRACT_UI or EditorInfo.IME_ACTION_DONE
        outAttrs.initialSelStart = 0
        outAttrs.initialSelEnd = 0

        return object : BaseInputConnection(this, true) {
            override fun getEditable(): Editable = imeEditable

            override fun commitText(text: CharSequence?, newCursorPosition: Int): Boolean {
                if (!text.isNullOrEmpty()) {
                    forwardCommittedText(text)
                }
                return super.commitText(text, newCursorPosition)
            }

            override fun deleteSurroundingText(beforeLength: Int, afterLength: Int): Boolean {
                repeat(beforeLength.coerceAtLeast(0)) {
                    NativeLibrary.submitInlineKeyboardInput(KeyEvent.KEYCODE_DEL)
                }
                return super.deleteSurroundingText(beforeLength, afterLength)
            }

            override fun sendKeyEvent(event: KeyEvent): Boolean {
                if (event.action != KeyEvent.ACTION_DOWN) {
                    return true
                }

                when (event.keyCode) {
                    KeyEvent.KEYCODE_BACK,
                    KeyEvent.KEYCODE_DEL,
                    KeyEvent.KEYCODE_ENTER -> {
                        NativeLibrary.submitInlineKeyboardInput(event.keyCode)
                    }
                    else -> {
                        val textChar = event.unicodeChar
                        if (textChar != 0) {
                            NativeLibrary.submitInlineKeyboardText(textChar.toChar().toString())
                        }
                    }
                }
                return true
            }

            override fun performEditorAction(actionCode: Int): Boolean {
                NativeLibrary.submitInlineKeyboardInput(KeyEvent.KEYCODE_ENTER)
                return true
            }
        }
    }

    override fun onLayout(changed: Boolean, left: Int, top: Int, right: Int, bottom: Int) {
        super.onLayout(changed, left, top, right, bottom)

        windowInsets = rootWindowInsets

        val overlayControlData = NativeConfig.getOverlayControlData()
        if (overlayControlData.isEmpty()) {
            populateDefaultConfig()
        } else {
            checkForNewControls(overlayControlData)
        }

        // Migrate shoulder/trigger and stick click buttons for existing users
        val prefs = androidx.preference.PreferenceManager.getDefaultSharedPreferences(context)
        val migrationVersion = prefs.getInt(OVERLAY_SHOULDER_FIX_KEY, 0)
        if (migrationVersion < OVERLAY_LAYOUT_VERSION || !prefs.getBoolean("storm_overlay_shoulder_y_v20_6", false)) {
            migrateShoulderAndStickControls()
            prefs.edit()
                .putInt(OVERLAY_SHOULDER_FIX_KEY, OVERLAY_LAYOUT_VERSION)
                .putBoolean("storm_overlay_shoulder_y_v20_6", true)
                .apply()
        }

        // Load the controls.
        refreshControls()

        // Set the on touch listener.
        setOnTouchListener(this)

        // Force draw
        setWillNotDraw(false)

        // Request focus for the overlay so it has priority on presses.
        requestFocus()
    }

    override fun draw(canvas: Canvas) {
        super.draw(canvas)

        // Draw grid when in edit mode and snap-to-grid is enabled
        if (inEditMode && BooleanSetting.OVERLAY_SNAP_TO_GRID.getBoolean()) {
            drawGrid(canvas)
        }

        val buttonCount = overlayButtons.size
        for (i in 0 until buttonCount) {
            overlayButtons[i].draw(canvas)
        }
        val dpadCount = overlayDpads.size
        for (i in 0 until dpadCount) {
            overlayDpads[i].draw(canvas)
        }
        val joystickCount = overlayJoysticks.size
        for (i in 0 until joystickCount) {
            overlayJoysticks[i].draw(canvas)
        }
    }

    private fun forwardCommittedText(text: CharSequence) {
        val builder = StringBuilder()
        text.forEach { character ->
            when (character) {
                '\n' -> {
                    if (builder.isNotEmpty()) {
                        NativeLibrary.submitInlineKeyboardText(builder.toString())
                        builder.clear()
                    }
                    NativeLibrary.submitInlineKeyboardInput(KeyEvent.KEYCODE_ENTER)
                }
                else -> builder.append(character)
            }
        }
        if (builder.isNotEmpty()) {
            NativeLibrary.submitInlineKeyboardText(builder.toString())
        }
    }

    private fun drawGrid(canvas: Canvas) {
        val gridSize = IntSetting.OVERLAY_GRID_SIZE.getInt()
        val width = canvas.width
        val height = canvas.height

        var x = 0
        while (x <= width) {
            canvas.drawLine(x.toFloat(), 0f, x.toFloat(), height.toFloat(), gridPaint)
            x += gridSize
        }

        var y = 0
        while (y <= height) {
            canvas.drawLine(0f, y.toFloat(), width.toFloat(), y.toFloat(), gridPaint)
            y += gridSize
        }
    }

    override fun onTouch(v: View, event: MotionEvent): Boolean {
        if (!inEditMode && event.actionMasked == MotionEvent.ACTION_CANCEL) {
            if (BooleanSetting.TOUCHSCREEN.getBoolean()) {
                for (i in 0 until event.pointerCount) {
                    val fingerId = event.getPointerId(i)
                    if (!isTouchInputConsumed(fingerId)) {
                        NativeInput.onTouchReleased(fingerId)
                    }
                }
            }
            releaseHeldControls()
            invalidate()
            return true
        }

        if (event.actionMasked == MotionEvent.ACTION_DOWN) {
            v.requestUnbufferedDispatch(event)
        }
        try {
            touchEventListener?.invoke(event)
        } catch (e: Exception) {
            Log.warning("[InputOverlay] touchEventListener failed: ${e.message}")
        }

        if (inEditMode) {
            return onTouchWhileEditing(event)
        }

        var shouldUpdateView = false
        val playerIndex = when (NativeInput.getStyleIndex(0)) {
            NpadStyleIndex.Handheld -> 8
            else -> 0
        }

        // Sanitize stale trackIds only on pointer transitions (never on high-frequency ACTION_MOVE)
        val actionMasked = event.actionMasked
        if (actionMasked == MotionEvent.ACTION_DOWN ||
            actionMasked == MotionEvent.ACTION_POINTER_DOWN ||
            actionMasked == MotionEvent.ACTION_UP ||
            actionMasked == MotionEvent.ACTION_POINTER_UP
        ) {
            val count = event.pointerCount
            for (b in overlayButtons) {
                if (b.trackId != -1) {
                    var found = false
                    for (p in 0 until count) {
                        if (event.getPointerId(p) == b.trackId) { found = true; break }
                    }
                    if (!found) {
                        b.trackId = -1
                        NativeInput.onOverlayButtonEvent(playerIndex, b.button, NativeInput.ButtonState.RELEASED)
                        shouldUpdateView = true
                    }
                }
            }
            for (d in overlayDpads) {
                if (d.trackId != -1) {
                    var found = false
                    for (p in 0 until count) {
                        if (event.getPointerId(p) == d.trackId) { found = true; break }
                    }
                    if (!found) {
                        d.trackId = -1
                        shouldUpdateView = true
                    }
                }
            }
            for (j in overlayJoysticks) {
                if (j.trackId != -1) {
                    var found = false
                    for (p in 0 until count) {
                        if (event.getPointerId(p) == j.trackId) { found = true; break }
                    }
                    if (!found) {
                        j.trackId = -1
                        NativeInput.onOverlayJoystickEvent(playerIndex, j.joystick, 0f, 0f)
                        invalidate(j.bounds)
                    }
                }
            }
        }

        val buttonCount = overlayButtons.size
        for (i in 0 until buttonCount) {
            val button = overlayButtons[i]
            if (!button.updateStatus(event)) {
                continue
            }
            NativeInput.onOverlayButtonEvent(
                playerIndex,
                button.button,
                button.status
            )
            if (button.status == NativeInput.ButtonState.PRESSED) {
                onCustomAction?.invoke(button.overlayControlData.id)
            }
            playHaptics(event)
            invalidate(button.bounds)
        }

        if (event.actionMasked == MotionEvent.ACTION_MOVE &&
            BooleanSetting.BUTTON_SLIDE.getBoolean() &&
            slideFingersBetweenButtons(event, playerIndex)
        ) {
            shouldUpdateView = true
        }

        val dpadCount = overlayDpads.size
        for (i in 0 until dpadCount) {
            val dpad = overlayDpads[i]
            if (!dpad.updateStatus(event, BooleanSetting.DPAD_SLIDE.getBoolean())) {
                continue
            }
            NativeInput.onOverlayButtonEvent(
                playerIndex,
                dpad.up,
                dpad.upStatus
            )
            NativeInput.onOverlayButtonEvent(
                playerIndex,
                dpad.down,
                dpad.downStatus
            )
            NativeInput.onOverlayButtonEvent(
                playerIndex,
                dpad.left,
                dpad.leftStatus
            )
            NativeInput.onOverlayButtonEvent(
                playerIndex,
                dpad.right,
                dpad.rightStatus
            )
            playHaptics(event)
            invalidate(dpad.bounds)
        }

        val pointerIndex = event.actionIndex
        val pointerId = event.getPointerId(pointerIndex)

        val joystickCount = overlayJoysticks.size
        for (i in 0 until joystickCount) {
            val joystick = overlayJoysticks[i]
            // If this touch was already claimed by a button or dpad, do not pass ACTION_DOWN to an untracked joystick
            if (joystick.trackId == -1 && isButtonOrDpadTracking(pointerId)) {
                continue
            }
            if (!joystick.updateStatus(event)) {
                continue
            }
            NativeInput.onOverlayJoystickEvent(
                playerIndex,
                joystick.joystick,
                joystick.xAxis,
                joystick.realYAxis
            )
            NativeInput.onOverlayButtonEvent(
                playerIndex,
                joystick.button,
                joystick.buttonStatus
            )
            playHaptics(event)
            invalidate(joystick.bounds)
        }

        if (!BooleanSetting.TOUCHSCREEN.getBoolean()) {
            return true
        }

        val xPosition = event.getX(pointerIndex).toInt()
        val yPosition = event.getY(pointerIndex).toInt()
        val motionEvent = event.action and MotionEvent.ACTION_MASK
        val isActionDown =
            motionEvent == MotionEvent.ACTION_DOWN || motionEvent == MotionEvent.ACTION_POINTER_DOWN
        val isActionMove = motionEvent == MotionEvent.ACTION_MOVE
        val isActionUp =
            motionEvent == MotionEvent.ACTION_UP || motionEvent == MotionEvent.ACTION_POINTER_UP

        if (isActionDown && !isTouchInputConsumed(pointerId)) {
            NativeInput.onTouchPressed(pointerId, xPosition.toFloat(), yPosition.toFloat())
        }

        if (isActionMove) {
            for (i in 0 until event.pointerCount) {
                val fingerId = event.getPointerId(i)
                if (isTouchInputConsumed(fingerId)) {
                    continue
                }
                NativeInput.onTouchMoved(fingerId, event.getX(i), event.getY(i))
            }
        }

        if (isActionUp && !isTouchInputConsumed(pointerId)) {
            NativeInput.onTouchReleased(pointerId)
        }

        return true
    }

    /** Tells the game that every control a finger is on has been let go of. */
    fun releaseHeldControls() {
        val playerIndex = when (NativeInput.getStyleIndex(0)) {
            NpadStyleIndex.Handheld -> 8
            else -> 0
        }
        for (button in overlayButtons) {
            if (button.cancelTouch()) {
                NativeInput.onOverlayButtonEvent(playerIndex, button.button, button.status)
            }
        }
        for (dpad in overlayDpads) {
            if (dpad.cancelTouch()) {
                NativeInput.onOverlayButtonEvent(playerIndex, dpad.up, dpad.upStatus)
                NativeInput.onOverlayButtonEvent(playerIndex, dpad.down, dpad.downStatus)
                NativeInput.onOverlayButtonEvent(playerIndex, dpad.left, dpad.leftStatus)
                NativeInput.onOverlayButtonEvent(playerIndex, dpad.right, dpad.rightStatus)
            }
        }
        for (joystick in overlayJoysticks) {
            if (joystick.cancelTouch()) {
                NativeInput.onOverlayJoystickEvent(
                    playerIndex,
                    joystick.joystick,
                    joystick.xAxis,
                    joystick.realYAxis
                )
                NativeInput.onOverlayButtonEvent(playerIndex, joystick.button, joystick.buttonStatus)
            }
        }
    }

    /**
     * A finger that started on a button moves to another one when it reaches it.
     */
    private fun slideFingersBetweenButtons(event: MotionEvent, playerIndex: Int): Boolean {
        var changed = false
        for (i in 0 until event.pointerCount) {
            val fingerId = event.getPointerId(i)
            val from = overlayButtons.firstOrNull { it.trackId == fingerId && it.canSlide }
                ?: continue
            val x = event.getX(i).toInt()
            val y = event.getY(i).toInt()
            if (from.bounds.contains(x, y)) {
                continue
            }
            val to = overlayButtons.firstOrNull {
                it.trackId == -1 && it.canSlide && it.bounds.contains(x, y)
            } ?: continue

            from.cancelTouch()
            NativeInput.onOverlayButtonEvent(playerIndex, from.button, from.status)
            to.pressWith(fingerId)
            NativeInput.onOverlayButtonEvent(playerIndex, to.button, to.status)
            playHaptics(event)
            invalidate(from.bounds)
            invalidate(to.bounds)
            changed = true
        }
        return changed
    }

    private fun playHaptics(event: MotionEvent) {
        if (BooleanSetting.HAPTIC_FEEDBACK.getBoolean()) {
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN,
                MotionEvent.ACTION_POINTER_DOWN ->
                    performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY)

                MotionEvent.ACTION_UP,
                MotionEvent.ACTION_POINTER_UP ->
                    performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY_RELEASE)
            }
        }
    }

    private fun isButtonOrDpadTracking(track_id: Int): Boolean {
        val buttonCount = overlayButtons.size
        for (i in 0 until buttonCount) {
            if (overlayButtons[i].trackId == track_id) {
                return true
            }
        }
        val dpadCount = overlayDpads.size
        for (i in 0 until dpadCount) {
            if (overlayDpads[i].trackId == track_id) {
                return true
            }
        }
        return false
    }

    private fun isTouchInputConsumed(track_id: Int): Boolean {
        val buttonCount = overlayButtons.size
        for (i in 0 until buttonCount) {
            if (overlayButtons[i].trackId == track_id) {
                return true
            }
        }
        val dpadCount = overlayDpads.size
        for (i in 0 until dpadCount) {
            if (overlayDpads[i].trackId == track_id) {
                return true
            }
        }
        val joystickCount = overlayJoysticks.size
        for (i in 0 until joystickCount) {
            if (overlayJoysticks[i].trackId == track_id) {
                return true
            }
        }
        return false
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (event.actionMasked == MotionEvent.ACTION_DOWN) {
            requestUnbufferedDispatch(event)
        }
        return super.onTouchEvent(event)
    }

    fun refreshControls(gameless: Boolean = false) {
        if (gameless) {
            gamelessMode = true
        }

        releaseHeldControls()

        overlayButtons.clear()
        overlayDpads.clear()
        overlayJoysticks.clear()

        if (gamelessMode || BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean()) {
            InputOverlayControlFactory.addOverlayControls(this, layout)
        }
        postInvalidate()
    }

    fun setLiveOpacity(opacityPercent: Int) {
        val baseOpacity = opacityPercent * 255f / 100f
        val buttonCount = overlayButtons.size
        for (i in 0 until buttonCount) {
            val button = overlayButtons[i]
            val indOpacity = button.overlayControlData.individualOpacity.coerceIn(0f, 1f)
            button.setOpacity((baseOpacity * indOpacity).toInt().coerceIn(0, 255))
        }
        val dpadCount = overlayDpads.size
        for (i in 0 until dpadCount) {
            overlayDpads[i].setOpacity(baseOpacity.toInt().coerceIn(0, 255))
        }
        val joystickCount = overlayJoysticks.size
        for (i in 0 until joystickCount) {
            val joystick = overlayJoysticks[i]
            val indOpacity = joystick.individualOpacity.coerceIn(0f, 1f)
            joystick.setOpacity((baseOpacity * indOpacity).toInt().coerceIn(0, 255))
        }
        postInvalidate()
    }

    fun setIsInEditMode(editMode: Boolean) {
        inEditMode = editMode
        for (joystick in overlayJoysticks) {
            joystick.inEditMode = editMode
        }
        if (!editMode) {
            scaleDialog?.dismiss()
            scaleDialog = null
            gamelessMode = false
        }

        invalidate()
    }

    fun isGamelessMode(): Boolean = gamelessMode

    fun resetLayoutVisibilityAndPlacement() {
        resetLayoutVisibilityAndPlacementImpl()
    }

    fun resetIndividualControlScale() {
        resetIndividualControlScaleImpl()
    }

    override fun isInEditMode(): Boolean {
        return inEditMode
    }

    companion object {
        const val OVERLAY_LAYOUT_VERSION = 6
        internal const val OVERLAY_SHOULDER_FIX_KEY = "overlay_shoulder_fix_version"

        // Increase this number every time there is a breaking change to every overlay layout
        const val OVERLAY_VERSION = 2

        // Increase the corresponding layout version number whenever that layout has a breaking change
        private const val LANDSCAPE_OVERLAY_VERSION = 1
        private const val PORTRAIT_OVERLAY_VERSION = 1
        private const val FOLDABLE_OVERLAY_VERSION = 1
        val overlayLayoutVersions = listOf(
            LANDSCAPE_OVERLAY_VERSION,
            PORTRAIT_OVERLAY_VERSION,
            FOLDABLE_OVERLAY_VERSION
        )
    }
}
