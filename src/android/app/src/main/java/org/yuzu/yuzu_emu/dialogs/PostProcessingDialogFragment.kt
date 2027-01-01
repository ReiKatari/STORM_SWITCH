// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.dialogs

import android.app.Dialog
import android.content.Context
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.StateListDrawable
import android.os.Bundle
import android.util.TypedValue
import android.view.Gravity
import android.view.KeyEvent
import android.view.View
import android.view.ViewGroup
import android.view.Window
import android.widget.HorizontalScrollView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import androidx.annotation.StringRes
import androidx.appcompat.view.ContextThemeWrapper
import androidx.fragment.app.DialogFragment
import com.google.android.material.button.MaterialButton
import com.google.android.material.color.MaterialColors
import com.google.android.material.materialswitch.MaterialSwitch
import com.google.android.material.slider.Slider
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.NativeConfig
import org.yuzu.yuzu_emu.utils.ThemeHelper
import java.util.Locale

class PostProcessingDialogFragment : DialogFragment() {

    private enum class ValueFormat {
        PERCENT,
        SIGNED_PERCENT,
        SIGNED_INT,
        GAMMA
    }

    private data class EffectSpec(
        val setting: IntSetting,
        @StringRes val titleRes: Int,
        @StringRes val descRes: Int,
        val minVal: Int,
        val maxVal: Int,
        val neutralVal: Int,
        val defaultEnableVal: Int,
        val format: ValueFormat
    )

    private data class PresetSpec(
        val key: String,
        @StringRes val titleRes: Int,
        val enablesMaster: Boolean,
        val values: IntArray
    )

    private class EffectRow(
        val spec: EffectSpec,
        val toggle: MaterialSwitch,
        val slider: Slider,
        val minusBtn: MaterialButton,
        val plusBtn: MaterialButton,
        val valueBadge: TextView,
        val descView: TextView,
        var lastActiveValue: Int
    )

    private var updatingUi = false
    private var isExpandedWidth = false
    private lateinit var masterSwitch: MaterialSwitch
    private lateinit var summaryBadge: TextView
    private val presetButtons = mutableListOf<Pair<PresetSpec, MaterialButton>>()
    private val effectRows = mutableListOf<EffectRow>()
    var onSettingsChanged: (() -> Unit)? = null

    private fun applyDialogWindowSize(ctx: Context, win: Window) {
        val dm = ctx.resources.displayMetrics
        val isLandscape = ctx.resources.configuration.orientation ==
            android.content.res.Configuration.ORIENTATION_LANDSCAPE
        if (isLandscape) {
            win.setGravity(Gravity.START or Gravity.CENTER_VERTICAL)
            win.setDimAmount(0.08f)
            val targetW = if (isExpandedWidth) {
                500.dp(ctx).coerceAtMost((dm.widthPixels * 0.66f).toInt())
            } else {
                380.dp(ctx).coerceAtMost((dm.widthPixels * 0.52f).toInt())
            }
            val targetH = (dm.heightPixels * 0.94f).toInt()
            win.setLayout(targetW, targetH)
        } else {
            win.setGravity(Gravity.CENTER)
            win.setDimAmount(0.15f)
            val targetW = (dm.widthPixels * 0.92f).toInt().coerceAtMost(460.dp(ctx))
            val targetH = (dm.heightPixels * 0.78f).toInt()
            win.setLayout(targetW, targetH)
        }
    }

    private fun Int.dp(ctx: Context): Int =
        TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_DIP,
            this.toFloat(),
            ctx.resources.displayMetrics
        ).toInt()

    private fun colorAttr(ctx: Context, attr: Int, fallback: Int): Int =
        MaterialColors.getColor(ctx, attr, fallback)

    private fun makeCardDrawable(ctx: Context, bgColor: Int, strokeColor: Int, primaryColor: Int): StateListDrawable {
        val radius = 8.dp(ctx).toFloat()
        val focused = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = radius
            setColor(bgColor)
            setStroke(2.dp(ctx), primaryColor)
        }
        val normal = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = radius
            setColor(bgColor)
            setStroke(1.dp(ctx), strokeColor)
        }
        return StateListDrawable().apply {
            addState(intArrayOf(android.R.attr.state_focused), focused)
            addState(intArrayOf(), normal)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setStyle(STYLE_NORMAL, ThemeHelper.getSelectedStaticThemeColor())
    }

    override fun onCreateDialog(savedInstanceState: Bundle?): Dialog {
        val ctx = ContextThemeWrapper(requireContext(), ThemeHelper.getSelectedStaticThemeColor())
        val surface = colorAttr(ctx, com.google.android.material.R.attr.colorSurface, Color.TRANSPARENT)
        val surfaceCard = colorAttr(ctx, com.google.android.material.R.attr.colorSurfaceVariant, surface)
        val onSurface = colorAttr(ctx, com.google.android.material.R.attr.colorOnSurface, surface)
        val onSurfaceVariant = colorAttr(ctx, com.google.android.material.R.attr.colorOnSurfaceVariant, onSurface)
        val primary = colorAttr(ctx, com.google.android.material.R.attr.colorPrimary, onSurface)
        val onPrimary = colorAttr(ctx, com.google.android.material.R.attr.colorOnPrimary, surface)
        val outline = colorAttr(ctx, com.google.android.material.R.attr.colorOutline, onSurfaceVariant)
        val error = colorAttr(ctx, androidx.appcompat.R.attr.colorError, primary)
        val onError = colorAttr(ctx, com.google.android.material.R.attr.colorOnError, onPrimary)

        val root = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(10.dp(ctx), 10.dp(ctx), 10.dp(ctx), 8.dp(ctx))
            background = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = 8.dp(ctx).toFloat()
                setColor(surface)
                setStroke(1.dp(ctx), outline)
            }
        }

        // Header card
        val headerCard = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(10.dp(ctx), 8.dp(ctx), 10.dp(ctx), 6.dp(ctx))
            background = makeCardDrawable(ctx, surfaceCard, outline, primary)
        }
        val titleRow = LinearLayout(ctx).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val isLandscapeNow = ctx.resources.configuration.orientation ==
            android.content.res.Configuration.ORIENTATION_LANDSCAPE
        val titleView = TextView(ctx).apply {
            text = getString(if (isLandscapeNow) R.string.post_proc_short_title else R.string.post_proc_dialog_title)
            setTextColor(onSurface)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
            paint.isFakeBoldText = true
            maxLines = 2
            ellipsize = android.text.TextUtils.TruncateAt.END
            layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
        }
        summaryBadge = TextView(ctx).apply {
            setTextColor(primary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            paint.isFakeBoldText = true
            setPadding(8.dp(ctx), 3.dp(ctx), 8.dp(ctx), 3.dp(ctx))
        }
        val widthToggleBtn = MaterialButton(
            ctx,
            null,
            com.google.android.material.R.attr.materialButtonOutlinedStyle
        ).apply {
            text = getString(R.string.post_proc_width_expand)
            isAllCaps = false
            isFocusable = true
            minWidth = 0
            minimumWidth = 0
            minHeight = 32.dp(ctx)
            insetTop = 0
            insetBottom = 0
            setPadding(8.dp(ctx), 2.dp(ctx), 8.dp(ctx), 2.dp(ctx))
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
            cornerRadius = 8.dp(ctx)
            strokeColor = ColorStateList.valueOf(outline)
            strokeWidth = 1.dp(ctx)
            setTextColor(onSurface)
            visibility = if (isLandscapeNow) View.VISIBLE else View.GONE
            setOnClickListener {
                isExpandedWidth = !isExpandedWidth
                text = getString(
                    if (isExpandedWidth) R.string.post_proc_width_compact
                    else R.string.post_proc_width_expand
                )
                dialog?.window?.let { win -> applyDialogWindowSize(ctx, win) }
            }
        }
        titleRow.addView(titleView)
        titleRow.addView(summaryBadge)
        titleRow.addView(widthToggleBtn)
        headerCard.addView(titleRow)

        val subtitleView = TextView(ctx).apply {
            text = getString(R.string.post_proc_dialog_subtitle)
            setTextColor(onSurfaceVariant)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11f)
            setPadding(0, 2.dp(ctx), 0, 4.dp(ctx))
            visibility = if (isLandscapeNow) View.GONE else View.VISIBLE
        }
        headerCard.addView(subtitleView)

        masterSwitch = MaterialSwitch(ctx).apply {
            text = getString(R.string.post_proc_enabled_title)
            setTextColor(onSurface)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, if (isLandscapeNow) 12.5f else 13.5f)
            paint.isFakeBoldText = true
            isFocusable = true
            setOnCheckedChangeListener { _, checked ->
                if (updatingUi) return@setOnCheckedChangeListener
                BooleanSetting.POST_PROC_ENABLED.setBoolean(checked)
                persistAndApplyLive()
                updateEffectEnabledState()
                updateSummary()
            }
        }
        headerCard.addView(masterSwitch)
        root.addView(
            headerCard,
            LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                bottomMargin = if (isLandscapeNow) 6.dp(ctx) else 8.dp(ctx)
            }
        )

        // Presets 2-column responsive grid (zero right-edge clipping on any screen size)
        val presetsLabel = TextView(ctx).apply {
            text = getString(R.string.post_proc_presets_label)
            setTextColor(onSurface)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
            paint.isFakeBoldText = true
            setPadding(2.dp(ctx), 0, 0, 4.dp(ctx))
        }
        root.addView(presetsLabel)

        val presetsContainer = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
        }
        presetButtons.clear()
        val presetPairs = PRESETS.chunked(2)
        for (pair in presetPairs) {
            val rowLine = LinearLayout(ctx).apply {
                orientation = LinearLayout.HORIZONTAL
            }
            for ((colIdx, preset) in pair.withIndex()) {
                val btn = MaterialButton(
                    ctx,
                    null,
                    com.google.android.material.R.attr.materialButtonOutlinedStyle
                ).apply {
                    text = getString(preset.titleRes)
                    isAllCaps = false
                    isFocusable = true
                    minWidth = 0
                    minimumWidth = 0
                    minHeight = 32.dp(ctx)
                    insetTop = 0
                    insetBottom = 0
                    maxLines = 1
                    ellipsize = android.text.TextUtils.TruncateAt.END
                    setTextSize(TypedValue.COMPLEX_UNIT_SP, 11f)
                    setPadding(6.dp(ctx), 2.dp(ctx), 6.dp(ctx), 2.dp(ctx))
                    cornerRadius = 6.dp(ctx)
                    strokeColor = ColorStateList.valueOf(outline)
                    strokeWidth = 1.dp(ctx)
                    setTextColor(onSurface)
                    setOnClickListener { applyPreset(preset) }
                    setOnFocusChangeListener { v, hasFocus ->
                        (v as MaterialButton).strokeWidth = if (hasFocus) 2.dp(ctx) else 1.dp(ctx)
                        v.strokeColor = ColorStateList.valueOf(if (hasFocus) primary else outline)
                    }
                }
                rowLine.addView(
                    btn,
                    LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                        if (colIdx == 0 && pair.size > 1) marginEnd = 6.dp(ctx)
                    }
                )
                presetButtons.add(preset to btn)
            }
            if (pair.size == 1) {
                rowLine.addView(View(ctx), LinearLayout.LayoutParams(0, 1, 1f))
            }
            presetsContainer.addView(
                rowLine,
                LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                    bottomMargin = 5.dp(ctx)
                }
            )
        }
        root.addView(
            presetsContainer,
            LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                bottomMargin = if (isLandscapeNow) 6.dp(ctx) else 8.dp(ctx)
            }
        )

        // Scrollable 12 effects list (presets inside scroll in landscape for >65% viewport height)
        val effectsScroll = ScrollView(ctx).apply {
            isVerticalScrollBarEnabled = true
            isFillViewport = false
        }
        val effectsList = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
        }
        if (isLandscapeNow) {
            root.removeView(presetsLabel)
            root.removeView(presetsContainer)
            effectsList.addView(presetsLabel)
            effectsList.addView(
                presetsContainer,
                LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                    bottomMargin = 6.dp(ctx)
                }
            )
        }
        effectRows.clear()

        for (spec in EFFECTS) {
            val card = LinearLayout(ctx).apply {
                orientation = LinearLayout.VERTICAL
                setPadding(8.dp(ctx), 6.dp(ctx), 8.dp(ctx), 4.dp(ctx))
                background = makeCardDrawable(ctx, surfaceCard, outline, primary)
                isFocusable = false
            }

            val topLine = LinearLayout(ctx).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
            }

            val toggle = MaterialSwitch(ctx).apply {
                text = getString(spec.titleRes)
                setTextColor(onSurface)
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
                paint.isFakeBoldText = true
                isFocusable = true
                layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
            }

            val valueBadge = TextView(ctx).apply {
                setTextColor(primary)
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 13f)
                paint.isFakeBoldText = true
                gravity = Gravity.END
                minWidth = 54.dp(ctx)
                setPadding(8.dp(ctx), 0, 0, 0)
            }

            topLine.addView(toggle)
            topLine.addView(valueBadge)
            card.addView(topLine)

            val descView = TextView(ctx).apply {
                text = getString(spec.descRes)
                setTextColor(onSurfaceVariant)
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
                setPadding(0, 2.dp(ctx), 0, 2.dp(ctx))
                maxLines = 1
                ellipsize = android.text.TextUtils.TruncateAt.END
                setOnClickListener {
                    if (maxLines == 1) {
                        maxLines = 4
                        ellipsize = null
                    } else {
                        maxLines = 1
                        ellipsize = android.text.TextUtils.TruncateAt.END
                    }
                }
            }
            card.addView(descView)

            val slider = Slider(ctx).apply {
                valueFrom = spec.minVal.toFloat()
                valueTo = spec.maxVal.toFloat()
                stepSize = 1f
                isFocusable = true
                minimumHeight = 40.dp(ctx)
                trackHeight = 6.dp(ctx)
                thumbRadius = 11.dp(ctx)
                haloRadius = 16.dp(ctx)
                trackActiveTintList = ColorStateList.valueOf(primary)
                trackInactiveTintList = ColorStateList.valueOf(outline)
                thumbTintList = ColorStateList.valueOf(primary)
                haloTintList = ColorStateList.valueOf(primary)
                setLabelFormatter { v -> formatValue(spec, v.toInt()) }
            }
            val sliderRow = LinearLayout(ctx).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
            }
            fun makeStepBtn(label: String): MaterialButton = MaterialButton(
                ctx,
                null,
                com.google.android.material.R.attr.materialButtonOutlinedStyle
            ).apply {
                text = label
                isAllCaps = false
                minWidth = 0
                minimumWidth = 0
                minHeight = 34.dp(ctx)
                insetTop = 0
                insetBottom = 0
                setPadding(0, 0, 0, 0)
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f)
                paint.isFakeBoldText = true
                cornerRadius = 6.dp(ctx)
                strokeColor = ColorStateList.valueOf(outline)
                strokeWidth = 1.dp(ctx)
                setTextColor(onSurface)
                layoutParams = LinearLayout.LayoutParams(34.dp(ctx), 34.dp(ctx))
            }
            val minusBtn = makeStepBtn("-")
            val plusBtn = makeStepBtn("+")
            sliderRow.addView(minusBtn)
            sliderRow.addView(
                slider,
                LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                    marginStart = 4.dp(ctx)
                    marginEnd = 4.dp(ctx)
                }
            )
            sliderRow.addView(plusBtn)
            card.addView(sliderRow)

            fun applyStep(delta: Int) {
                val cur = slider.value.toInt()
                val next = (cur + delta).coerceIn(spec.minVal, spec.maxVal)
                if (next == cur) return
                slider.value = next.toFloat()
                updatingUi = true
                toggle.isChecked = next != spec.neutralVal
                valueBadge.text = formatValue(spec, next)
                updatingUi = false
                writeEffectValue(spec, next)
                persistAndApplyLive()
                updatePresetButtons(primary, onPrimary, onSurface, outline)
                updateSummary()
            }
            minusBtn.setOnClickListener { applyStep(-1) }
            plusBtn.setOnClickListener { applyStep(1) }

            val row = EffectRow(
                spec = spec,
                toggle = toggle,
                slider = slider,
                minusBtn = minusBtn,
                plusBtn = plusBtn,
                valueBadge = valueBadge,
                descView = descView,
                lastActiveValue = spec.defaultEnableVal
            )

            toggle.setOnCheckedChangeListener { _, checked ->
                if (updatingUi) return@setOnCheckedChangeListener
                val nextVal = if (checked) {
                    if (row.lastActiveValue != spec.neutralVal) row.lastActiveValue else spec.defaultEnableVal
                } else {
                    val cur = readEffectValue(spec)
                    if (cur != spec.neutralVal) row.lastActiveValue = cur
                    spec.neutralVal
                }
                updatingUi = true
                slider.value = nextVal.toFloat().coerceIn(spec.minVal.toFloat(), spec.maxVal.toFloat())
                valueBadge.text = formatValue(spec, nextVal)
                updatingUi = false
                writeEffectValue(spec, nextVal)
                persistAndApplyLive()
                updatePresetButtons(primary, onPrimary, onSurface, outline)
                updateSummary()
            }

            slider.addOnChangeListener { _, rawVal, fromUser ->
                if (updatingUi || !fromUser) return@addOnChangeListener
                val intVal = rawVal.toInt().coerceIn(spec.minVal, spec.maxVal)
                if (intVal != spec.neutralVal) row.lastActiveValue = intVal
                updatingUi = true
                toggle.isChecked = intVal != spec.neutralVal
                valueBadge.text = formatValue(spec, intVal)
                updatingUi = false
                writeEffectValue(spec, intVal)
                persistAndApplyLive()
                updatePresetButtons(primary, onPrimary, onSurface, outline)
                updateSummary()
            }

            effectRows.add(row)
            effectsList.addView(
                card,
                LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                    bottomMargin = 6.dp(ctx)
                }
            )
        }

        effectsScroll.addView(effectsList)
        root.addView(
            effectsScroll,
            LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f)
        )

        // Footer row: Reset + Close
        val footer = LinearLayout(ctx).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, 10.dp(ctx), 0, 0)
        }

        val resetBtn = MaterialButton(ctx).apply {
            text = getString(R.string.post_proc_reset_all)
            isAllCaps = false
            isFocusable = true
            minHeight = 36.dp(ctx)
            maxLines = 1
            ellipsize = android.text.TextUtils.TruncateAt.END
            cornerRadius = 6.dp(ctx)
            backgroundTintList = ColorStateList.valueOf(error)
            setTextColor(onError)
            setOnClickListener { resetAll(primary, onPrimary, onSurface, outline) }
        }

        val spacer = View(ctx).apply {
            layoutParams = LinearLayout.LayoutParams(8.dp(ctx), 1, 1f)
        }

        val closeBtn = MaterialButton(ctx).apply {
            text = getString(R.string.close)
            isAllCaps = false
            isFocusable = true
            minHeight = 36.dp(ctx)
            maxLines = 1
            ellipsize = android.text.TextUtils.TruncateAt.END
            cornerRadius = 6.dp(ctx)
            backgroundTintList = ColorStateList.valueOf(primary)
            setTextColor(onPrimary)
            setOnClickListener { dismissAllowingStateLoss() }
        }

        footer.addView(resetBtn)
        footer.addView(spacer)
        footer.addView(closeBtn)
        root.addView(footer)

        syncFromSettings(primary, onPrimary, onSurface, outline)

        return Dialog(ctx).apply {
            requestWindowFeature(Window.FEATURE_NO_TITLE)
            setContentView(root)
            window?.let { win ->
                win.setBackgroundDrawable(android.graphics.drawable.ColorDrawable(Color.TRANSPARENT))
                applyDialogWindowSize(ctx, win)
            }
            setOnKeyListener { _, keyCode, event ->
                if (keyCode == KeyEvent.KEYCODE_ESCAPE && event.action == KeyEvent.ACTION_UP) {
                    dismissAllowingStateLoss()
                    true
                } else {
                    false
                }
            }
        }
    }

    private fun readEffectValue(spec: EffectSpec): Int =
        try {
            spec.setting.getInt().coerceIn(spec.minVal, spec.maxVal)
        } catch (_: Exception) {
            spec.neutralVal
        }

    private fun writeEffectValue(spec: EffectSpec, value: Int) {
        try {
            spec.setting.setInt(value.coerceIn(spec.minVal, spec.maxVal))
        } catch (e: Exception) {
            Log.warning("[PostProcessingDialog] Failed to write ${spec.setting.key}: ${e.message}")
        }
    }

    private fun persistAndApplyLive() {
        try {
            if (NativeConfig.isPerGameConfigLoaded()) {
                NativeConfig.savePerGameConfig()
            }
            NativeConfig.saveGlobalConfig()
            if (NativeLibrary.isRunning()) {
                NativeLibrary.applySettings()
            }
            onSettingsChanged?.invoke()
        } catch (e: Exception) {
            Log.warning("[PostProcessingDialog] Failed to apply live settings: ${e.message}")
        }
    }

    private fun syncFromSettings(primary: Int, onPrimary: Int, onSurface: Int, outline: Int) {
        updatingUi = true
        masterSwitch.isChecked = try {
            BooleanSetting.POST_PROC_ENABLED.getBoolean()
        } catch (_: Exception) {
            false
        }
        for (row in effectRows) {
            val value = readEffectValue(row.spec)
            if (value != row.spec.neutralVal) row.lastActiveValue = value
            row.toggle.isChecked = value != row.spec.neutralVal
            row.slider.value = value.toFloat().coerceIn(row.spec.minVal.toFloat(), row.spec.maxVal.toFloat())
            row.valueBadge.text = formatValue(row.spec, value)
        }
        updatingUi = false
        updateEffectEnabledState()
        updatePresetButtons(primary, onPrimary, onSurface, outline)
        updateSummary()
    }

    private fun updateEffectEnabledState() {
        val enabled = masterSwitch.isChecked
        val alphaVal = if (enabled) 1f else 0.5f
        for (row in effectRows) {
            row.toggle.isEnabled = enabled
            row.slider.isEnabled = enabled
            row.minusBtn.isEnabled = enabled
            row.plusBtn.isEnabled = enabled
            row.valueBadge.alpha = alphaVal
            row.descView.alpha = alphaVal
        }
    }

    private fun updatePresetButtons(primary: Int, onPrimary: Int, onSurface: Int, outline: Int) {
        val currentValues = IntArray(EFFECTS.size) { idx -> readEffectValue(EFFECTS[idx]) }
        for ((preset, btn) in presetButtons) {
            val matches = preset.values.contentEquals(currentValues)
            if (matches) {
                btn.backgroundTintList = ColorStateList.valueOf(primary)
                btn.setTextColor(onPrimary)
                btn.strokeColor = ColorStateList.valueOf(primary)
            } else {
                btn.backgroundTintList = ColorStateList.valueOf(Color.TRANSPARENT)
                btn.setTextColor(onSurface)
                btn.strokeColor = ColorStateList.valueOf(outline)
            }
        }
    }

    private fun updateSummary() {
        val master = masterSwitch.isChecked
        val active = effectRows.count { readEffectValue(it.spec) != it.spec.neutralVal }
        summaryBadge.text = if (!master) {
            getString(R.string.post_proc_status_disabled)
        } else {
            getString(R.string.post_proc_status_active_fmt, active)
        }
    }

    private fun applyPreset(preset: PresetSpec) {
        BooleanSetting.POST_PROC_ENABLED.setBoolean(preset.enablesMaster)
        for (i in EFFECTS.indices) {
            writeEffectValue(EFFECTS[i], preset.values[i])
        }
        persistAndApplyLive()
        val ctx = ContextThemeWrapper(requireContext(), ThemeHelper.getSelectedStaticThemeColor())
        val surface = colorAttr(ctx, com.google.android.material.R.attr.colorSurface, Color.TRANSPARENT)
        val onSurface = colorAttr(ctx, com.google.android.material.R.attr.colorOnSurface, surface)
        val onSurfaceVariant = colorAttr(ctx, com.google.android.material.R.attr.colorOnSurfaceVariant, onSurface)
        val primary = colorAttr(ctx, com.google.android.material.R.attr.colorPrimary, onSurface)
        val onPrimary = colorAttr(ctx, com.google.android.material.R.attr.colorOnPrimary, surface)
        val outline = colorAttr(ctx, com.google.android.material.R.attr.colorOutline, onSurfaceVariant)
        syncFromSettings(primary, onPrimary, onSurface, outline)
    }

    private fun resetAll(primary: Int, onPrimary: Int, onSurface: Int, outline: Int) {
        BooleanSetting.POST_PROC_ENABLED.setBoolean(false)
        for (spec in EFFECTS) {
            writeEffectValue(spec, spec.neutralVal)
        }
        persistAndApplyLive()
        syncFromSettings(primary, onPrimary, onSurface, outline)
    }

    private fun formatValue(spec: EffectSpec, value: Int): String = when (spec.format) {
        ValueFormat.PERCENT -> "$value%"
        ValueFormat.SIGNED_PERCENT -> if (value > 0) "+$value%" else "$value%"
        ValueFormat.SIGNED_INT -> if (value > 0) "+$value" else "$value"
        ValueFormat.GAMMA -> String.format(Locale.US, "%.2f", value / 100.0)
    }

    companion object {
        const val TAG = "PostProcessingDialogFragment"

        fun newInstance(): PostProcessingDialogFragment = PostProcessingDialogFragment()

        private val EFFECTS = listOf(
            EffectSpec(
                IntSetting.POST_PROC_SHARPENING,
                R.string.post_proc_sharpening,
                R.string.post_proc_sharpening_description,
                0, 100, 0, 35, ValueFormat.PERCENT
            ),
            EffectSpec(
                IntSetting.POST_PROC_VIBRANCE,
                R.string.post_proc_vibrance,
                R.string.post_proc_vibrance_description,
                -50, 100, 0, 30, ValueFormat.SIGNED_PERCENT
            ),
            EffectSpec(
                IntSetting.POST_PROC_SATURATION,
                R.string.post_proc_saturation,
                R.string.post_proc_saturation_description,
                0, 200, 100, 125, ValueFormat.PERCENT
            ),
            EffectSpec(
                IntSetting.POST_PROC_CONTRAST,
                R.string.post_proc_contrast,
                R.string.post_proc_contrast_description,
                50, 150, 100, 110, ValueFormat.PERCENT
            ),
            EffectSpec(
                IntSetting.POST_PROC_BRIGHTNESS,
                R.string.post_proc_brightness,
                R.string.post_proc_brightness_description,
                -50, 50, 0, 10, ValueFormat.SIGNED_PERCENT
            ),
            EffectSpec(
                IntSetting.POST_PROC_GAMMA,
                R.string.post_proc_gamma,
                R.string.post_proc_gamma_description,
                50, 200, 100, 90, ValueFormat.GAMMA
            ),
            EffectSpec(
                IntSetting.POST_PROC_BLOOM,
                R.string.post_proc_bloom,
                R.string.post_proc_bloom_description,
                0, 100, 0, 25, ValueFormat.PERCENT
            ),
            EffectSpec(
                IntSetting.POST_PROC_HDR_TONEMAP,
                R.string.post_proc_hdr_tonemap,
                R.string.post_proc_hdr_tonemap_description,
                0, 100, 0, 50, ValueFormat.PERCENT
            ),
            EffectSpec(
                IntSetting.POST_PROC_TEMPERATURE,
                R.string.post_proc_temperature,
                R.string.post_proc_temperature_description,
                -50, 50, 0, 15, ValueFormat.SIGNED_INT
            ),
            EffectSpec(
                IntSetting.POST_PROC_VIGNETTE,
                R.string.post_proc_vignette,
                R.string.post_proc_vignette_description,
                0, 100, 0, 25, ValueFormat.PERCENT
            ),
            EffectSpec(
                IntSetting.POST_PROC_DEBAND,
                R.string.post_proc_deband,
                R.string.post_proc_deband_description,
                0, 100, 0, 30, ValueFormat.PERCENT
            ),
            EffectSpec(
                IntSetting.POST_PROC_SCANLINES,
                R.string.post_proc_scanlines,
                R.string.post_proc_scanlines_description,
                0, 100, 0, 35, ValueFormat.PERCENT
            )
        )

        // Order: sharp, vibrance, saturation, contrast, brightness, gamma, bloom, hdr, temp, vignette, deband, scanlines
        private val PRESETS = listOf(
            PresetSpec("default", R.string.post_proc_preset_default, false, intArrayOf(0, 0, 100, 100, 0, 100, 0, 0, 0, 0, 0, 0)),
            PresetSpec("vivid", R.string.post_proc_preset_vivid, true, intArrayOf(15, 45, 130, 108, 4, 96, 15, 20, 5, 0, 10, 0)),
            PresetSpec("crisp_hd", R.string.post_proc_preset_crisp_hd, true, intArrayOf(60, 15, 108, 106, 2, 98, 0, 15, 0, 0, 25, 0)),
            PresetSpec("cinematic_hdr", R.string.post_proc_preset_cinematic_hdr, true, intArrayOf(25, 20, 105, 114, -4, 94, 30, 75, 10, 25, 20, 0)),
            PresetSpec("retro_crt", R.string.post_proc_preset_retro_crt, true, intArrayOf(10, 10, 112, 110, 0, 106, 20, 10, 12, 35, 0, 55))
        )

        fun countActiveEffects(): Int =
            EFFECTS.count { spec ->
                try {
                    spec.setting.getInt() != spec.neutralVal
                } catch (_: Exception) {
                    false
                }
            }
    }
}
