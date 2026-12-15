// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.overlay

import android.view.MotionEvent
import kotlin.math.sqrt
import org.yuzu.yuzu_emu.overlay.model.OverlayControl
import org.yuzu.yuzu_emu.overlay.model.OverlayControlData
import org.yuzu.yuzu_emu.overlay.model.OverlayLayout
import org.yuzu.yuzu_emu.utils.NativeConfig

internal fun InputOverlay.onTouchWhileEditing(event: MotionEvent): Boolean {
    val pointerIndex = event.actionIndex
    val fingerPositionX = event.getX(pointerIndex).toInt()
    val fingerPositionY = event.getY(pointerIndex).toInt()

    for (button in overlayButtons) {
        when (event.action and MotionEvent.ACTION_MASK) {
            MotionEvent.ACTION_DOWN,
            MotionEvent.ACTION_POINTER_DOWN ->
                if (buttonBeingConfigured == null &&
                    button.bounds.contains(fingerPositionX, fingerPositionY)
                ) {
                    buttonBeingConfigured = button
                    buttonBeingConfigured!!.onConfigureTouch(event)
                    touchStartX = event.getX(pointerIndex)
                    touchStartY = event.getY(pointerIndex)
                    hasMoved = false
                }

            MotionEvent.ACTION_MOVE -> if (buttonBeingConfigured != null) {
                val moveDistance = sqrt(
                    (event.getX(pointerIndex) - touchStartX).let { it * it } +
                        (event.getY(pointerIndex) - touchStartY).let { it * it }
                )

                if (moveDistance > moveThreshold) {
                    hasMoved = true
                    buttonBeingConfigured!!.onConfigureTouch(event)
                    invalidate(buttonBeingConfigured!!.bounds)
                    return true
                }
            }

            MotionEvent.ACTION_UP,
            MotionEvent.ACTION_POINTER_UP -> if (buttonBeingConfigured === button) {
                if (!hasMoved) {
                    showScaleDialog(
                        buttonBeingConfigured,
                        null,
                        null,
                        fingerPositionX,
                        fingerPositionY
                    )
                } else {
                    saveControlPosition(
                        buttonBeingConfigured!!.overlayControlData.id,
                        buttonBeingConfigured!!.bounds.centerX(),
                        buttonBeingConfigured!!.bounds.centerY(),
                        individuaScale = buttonBeingConfigured!!.overlayControlData.individualScale,
                        layout
                    )
                }
                buttonBeingConfigured = null
            }
        }
    }

    for (dpad in overlayDpads) {
        when (event.action and MotionEvent.ACTION_MASK) {
            MotionEvent.ACTION_DOWN,
            MotionEvent.ACTION_POINTER_DOWN ->
                if (buttonBeingConfigured == null &&
                    dpad.bounds.contains(fingerPositionX, fingerPositionY)
                ) {
                    dpadBeingConfigured = dpad
                    dpadBeingConfigured!!.onConfigureTouch(event)
                    touchStartX = event.getX(pointerIndex)
                    touchStartY = event.getY(pointerIndex)
                    hasMoved = false
                }

            MotionEvent.ACTION_MOVE -> if (dpadBeingConfigured != null) {
                val moveDistance = sqrt(
                    (event.getX(pointerIndex) - touchStartX).let { it * it } +
                        (event.getY(pointerIndex) - touchStartY).let { it * it }
                )

                if (moveDistance > moveThreshold) {
                    hasMoved = true
                    dpadBeingConfigured!!.onConfigureTouch(event)
                    invalidate(dpadBeingConfigured!!.bounds)
                    return true
                }
            }

            MotionEvent.ACTION_UP,
            MotionEvent.ACTION_POINTER_UP -> if (dpadBeingConfigured === dpad) {
                if (!hasMoved) {
                    showScaleDialog(
                        null,
                        dpadBeingConfigured,
                        null,
                        fingerPositionX,
                        fingerPositionY
                    )
                } else {
                    saveControlPosition(
                        OverlayControl.COMBINED_DPAD.id,
                        dpadBeingConfigured!!.bounds.centerX(),
                        dpadBeingConfigured!!.bounds.centerY(),
                        individuaScale = dpadBeingConfigured!!.individualScale,
                        layout
                    )
                }
                dpadBeingConfigured = null
            }
        }
    }

    for (joystick in overlayJoysticks) {
        when (event.action) {
            MotionEvent.ACTION_DOWN,
            MotionEvent.ACTION_POINTER_DOWN -> if (joystickBeingConfigured == null &&
                joystick.bounds.contains(fingerPositionX, fingerPositionY)
            ) {
                joystickBeingConfigured = joystick
                joystickBeingConfigured!!.onConfigureTouch(event)
                touchStartX = event.getX(pointerIndex)
                touchStartY = event.getY(pointerIndex)
                hasMoved = false
            }

            MotionEvent.ACTION_MOVE -> if (joystickBeingConfigured != null) {
                val moveDistance = sqrt(
                    (event.getX(pointerIndex) - touchStartX).let { it * it } +
                        (event.getY(pointerIndex) - touchStartY).let { it * it }
                )

                if (moveDistance > moveThreshold) {
                    hasMoved = true
                    joystickBeingConfigured!!.onConfigureTouch(event)
                    invalidate(joystickBeingConfigured!!.bounds)
                }
            }

            MotionEvent.ACTION_UP,
            MotionEvent.ACTION_POINTER_UP -> if (joystickBeingConfigured != null) {
                if (!hasMoved) {
                    showScaleDialog(
                        null,
                        null,
                        joystickBeingConfigured,
                        fingerPositionX,
                        fingerPositionY
                    )
                } else {
                    saveControlPosition(
                        joystickBeingConfigured!!.prefId,
                        joystickBeingConfigured!!.bounds.centerX(),
                        joystickBeingConfigured!!.bounds.centerY(),
                        individuaScale = joystickBeingConfigured!!.individualScale,
                        layout
                    )
                }
                joystickBeingConfigured = null
            }
        }
    }

    return true
}

internal fun InputOverlay.saveControlPosition(
    id: String,
    x: Int,
    y: Int,
    individuaScale: Float,
    layout: OverlayLayout,
    individualOpacity: Float? = null
) {
    val windowSize = InputOverlayControlFactory.getSafeScreenSize(context, Pair(measuredWidth, measuredHeight))
    val min = windowSize.first
    val max = windowSize.second
    val overlayControlData = NativeConfig.getOverlayControlData()
    val data = overlayControlData.firstOrNull { it.id == id }
    val newPosition = Pair((x - min.x).toDouble() / max.x, (y - min.y).toDouble() / max.y)

    when (layout) {
        OverlayLayout.Landscape -> data?.landscapePosition = newPosition
        OverlayLayout.Portrait -> data?.portraitPosition = newPosition
        OverlayLayout.Foldable -> data?.foldablePosition = newPosition
    }

    data?.individualScale = individuaScale
    if (individualOpacity != null) {
        data?.individualOpacity = individualOpacity
    }

    NativeConfig.setOverlayControlData(overlayControlData)
}

internal fun InputOverlay.showScaleDialog(
    button: InputOverlayDrawableButton?,
    dpad: InputOverlayDrawableDpad?,
    joystick: InputOverlayDrawableJoystick?,
    x: Int,
    y: Int
) {
    val overlayControlData = NativeConfig.getOverlayControlData()
    scaleDialog?.dismiss()

    when {
        button != null -> {
            val buttonData =
                overlayControlData.firstOrNull { it.id == button.overlayControlData.id }
            if (buttonData != null) {
                scaleDialog =
                    OverlayScaleDialog(context, button.overlayControlData) { newScale, newOpacity ->
                        saveControlPosition(
                            button.overlayControlData.id,
                            button.bounds.centerX(),
                            button.bounds.centerY(),
                            individuaScale = newScale,
                            layout = layout,
                            individualOpacity = newOpacity
                        )
                        refreshControls()
                    }
                scaleDialog?.showDialog(x, y, button.bounds.width(), button.bounds.height())
            }
        }

        dpad != null -> {
            val dpadData =
                overlayControlData.firstOrNull { it.id == OverlayControl.COMBINED_DPAD.id }
            if (dpadData != null) {
                scaleDialog = OverlayScaleDialog(context, dpadData) { newScale, newOpacity ->
                    saveControlPosition(
                        OverlayControl.COMBINED_DPAD.id,
                        dpad.bounds.centerX(),
                        dpad.bounds.centerY(),
                        individuaScale = newScale,
                        layout = layout,
                        individualOpacity = newOpacity
                    )
                    refreshControls()
                }
                scaleDialog?.showDialog(x, y, dpad.bounds.width(), dpad.bounds.height())
            }
        }

        joystick != null -> {
            val joystickData = overlayControlData.firstOrNull { it.id == joystick.prefId }
            if (joystickData != null) {
                scaleDialog = OverlayScaleDialog(context, joystickData) { newScale, newOpacity ->
                    saveControlPosition(
                        joystick.prefId,
                        joystick.bounds.centerX(),
                        joystick.bounds.centerY(),
                        individuaScale = newScale,
                        layout = layout,
                        individualOpacity = newOpacity
                    )
                    refreshControls()
                }
                scaleDialog?.showDialog(x, y, joystick.bounds.width(), joystick.bounds.height())
            }
        }
    }
}

internal fun InputOverlay.populateDefaultConfig() {
    val newConfig = OverlayControl.entries.map { it.toOverlayControlData() }
    NativeConfig.setOverlayControlData(newConfig.toTypedArray())
    NativeConfig.saveGlobalConfig()
}

internal fun InputOverlay.checkForNewControls(overlayControlData: Array<OverlayControlData>) {
    val missingControls = mutableListOf<OverlayControlData>()
    OverlayControl.entries.forEach { defaultControl ->
        val controlData = overlayControlData.firstOrNull { it.id == defaultControl.id }
        if (controlData == null) {
            missingControls.add(defaultControl.toOverlayControlData())
        }
    }

    if (missingControls.isNotEmpty()) {
        NativeConfig.setOverlayControlData(
            arrayOf(*overlayControlData, *(missingControls.toTypedArray()))
        )
        NativeConfig.saveGlobalConfig()
    }
}

internal fun InputOverlay.resetLayoutVisibilityAndPlacementImpl() {
    defaultOverlayPositionByLayout(layout)

    val overlayControlData = NativeConfig.getOverlayControlData()
    overlayControlData.forEach {
        it.enabled = OverlayControl.from(it.id)?.defaultVisibility == true
        it.individualScale = OverlayControl.from(it.id)?.defaultIndividualScaleResource!!
    }
    NativeConfig.setOverlayControlData(overlayControlData)

    refreshControls()
}

internal fun InputOverlay.resetIndividualControlScaleImpl() {
    val overlayControlData = NativeConfig.getOverlayControlData()
    overlayControlData.forEach { data ->
        val defaultControlData = OverlayControl.from(data.id) ?: return@forEach
        data.individualScale = defaultControlData.defaultIndividualScaleResource
    }
    NativeConfig.setOverlayControlData(overlayControlData)
    NativeConfig.saveGlobalConfig()
    refreshControls()
}

internal fun InputOverlay.defaultOverlayPositionByLayout(layout: OverlayLayout) {
    val overlayControlData = NativeConfig.getOverlayControlData()
    for (data in overlayControlData) {
        val defaultControlData = OverlayControl.from(data.id) ?: continue
        val position = defaultControlData.getDefaultPositionForLayout(layout)
        when (layout) {
            OverlayLayout.Landscape -> data.landscapePosition = position
            OverlayLayout.Portrait -> data.portraitPosition = position
            OverlayLayout.Foldable -> data.foldablePosition = position
        }
    }
    NativeConfig.setOverlayControlData(overlayControlData)
}

internal fun InputOverlay.migrateShoulderAndStickControls() {
    val overlayControlData = NativeConfig.getOverlayControlData()
    if (overlayControlData.isEmpty()) return
    val targetIds = setOf(
        OverlayControl.BUTTON_L.id,
        OverlayControl.BUTTON_ZL.id,
        OverlayControl.BUTTON_R.id,
        OverlayControl.BUTTON_ZR.id,
        OverlayControl.BUTTON_STICK_L.id,
        OverlayControl.BUTTON_STICK_R.id
    )
    for (data in overlayControlData) {
        if (data.id in targetIds) {
            val defaultControl = OverlayControl.from(data.id) ?: continue
            data.landscapePosition = defaultControl.getDefaultPositionForLayout(OverlayLayout.Landscape)
            data.portraitPosition = defaultControl.getDefaultPositionForLayout(OverlayLayout.Portrait)
            data.foldablePosition = defaultControl.getDefaultPositionForLayout(OverlayLayout.Foldable)
            data.individualScale = defaultControl.defaultIndividualScaleResource
        }
    }
    NativeConfig.setOverlayControlData(overlayControlData)
    NativeConfig.saveGlobalConfig()
}
