// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import android.app.Dialog
import android.content.Context
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.os.Bundle
import android.util.TypedValue
import android.view.Gravity
import android.view.ViewGroup
import android.widget.CheckBox
import android.widget.LinearLayout
import android.widget.TextView
import androidx.appcompat.view.ContextThemeWrapper
import androidx.fragment.app.DialogFragment
import com.google.android.material.button.MaterialButton
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.utils.EdenMaterialDialog
import org.yuzu.yuzu_emu.utils.StormDesignEngine
import org.yuzu.yuzu_emu.utils.SwitchPlatformDetector
import org.yuzu.yuzu_emu.utils.ThemeHelper

/**
 * STORM MONOLITH styled console version picker shown when a game file is outside
 * an explicit Nintendo Switch or Nintendo Switch 2 folder.
 */
class SwitchVersionPickerDialogFragment : DialogFragment() {
    var onVersionChosen: ((isSwitch2: Boolean) -> Unit)? = null

    private fun Int.dp(ctx: Context): Int =
        TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_DIP,
            this.toFloat(),
            ctx.resources.displayMetrics
        ).toInt()

    override fun onCreateDialog(savedInstanceState: Bundle?): Dialog {
        val ctx = ContextThemeWrapper(requireContext(), ThemeHelper.getSelectedStaticThemeColor())
        val title = arguments?.getString(ARG_TITLE).orEmpty()
        val path = arguments?.getString(ARG_PATH).orEmpty()
        val recommendedS2 = arguments?.getBoolean(ARG_RECOMMENDED_S2, false) ?: false
        val isLight = ThemeHelper.isLightTheme()
        val palette = ThemeHelper.getLivePalette()
        val accent = ThemeHelper.getReadableAccentForSurface(ThemeHelper.getAccentColor(), isLight)

        val root = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(16.dp(ctx), 14.dp(ctx), 16.dp(ctx), 10.dp(ctx))
            background = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = 8.dp(ctx).toFloat()
                setColor(palette.surface)
                setStroke(1.dp(ctx), palette.outline)
            }
        }

        root.addView(TextView(ctx).apply {
            text = "STORM MONOLITH"
            setTextColor(accent)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 10f)
            paint.isFakeBoldText = true
            letterSpacing = 0.08f
        })

        root.addView(TextView(ctx).apply {
            text = getString(R.string.switch_picker_heading)
            setTextColor(palette.onSurface)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f)
            paint.isFakeBoldText = true
            setPadding(0, 4.dp(ctx), 0, 6.dp(ctx))
        })

        root.addView(TextView(ctx).apply {
            text = getString(R.string.switch_picker_description_fmt, title)
            setTextColor(palette.onSurfaceVariant)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            setPadding(0, 0, 0, 10.dp(ctx))
        })

        val rememberCheck = CheckBox(ctx).apply {
            text = getString(R.string.switch_picker_remember)
            setTextColor(palette.onSurface)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            isChecked = true
        }

        fun makeChoiceButton(label: String, recommended: Boolean, isSwitch2: Boolean): MaterialButton {
            return MaterialButton(ctx).apply {
                text = if (recommended) {
                    getString(R.string.switch_picker_rec_fmt, label, getString(R.string.switch_picker_recommended))
                } else {
                    label
                }
                isAllCaps = false
                gravity = Gravity.START or Gravity.CENTER_VERTICAL
                minHeight = 46.dp(ctx)
                cornerRadius = 6.dp(ctx)
                strokeWidth = (if (recommended) 2 else 1).dp(ctx)
                strokeColor = ColorStateList.valueOf(if (recommended) accent else palette.outline)
                backgroundTintList = ColorStateList.valueOf(palette.card)
                setTextColor(palette.onSurface)
                setOnClickListener {
                    if (rememberCheck.isChecked) {
                        SwitchPlatformDetector.saveOverride(ctx, path, isSwitch2)
                    }
                    onVersionChosen?.invoke(isSwitch2)
                    dismissAllowingStateLoss()
                }
            }
        }

        root.addView(
            makeChoiceButton("Nintendo Switch", !recommendedS2, isSwitch2 = false),
            LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                bottomMargin = 8.dp(ctx)
            }
        )
        root.addView(
            makeChoiceButton("Nintendo Switch 2", recommendedS2, isSwitch2 = true),
            LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                bottomMargin = 8.dp(ctx)
            }
        )
        root.addView(rememberCheck)

        val dialog = EdenMaterialDialog.builder(ctx)
            .setView(root)
            .setNegativeButton(android.R.string.cancel, null)
            .create()
        dialog.setOnShowListener {
            dialog.window?.setBackgroundDrawable(android.graphics.drawable.ColorDrawable(Color.TRANSPARENT))
            StormDesignEngine.applyToDialog(dialog, ctx)
        }
        return dialog
    }

    companion object {
        const val TAG = "SwitchVersionPickerDialog"
        private const val ARG_TITLE = "title"
        private const val ARG_PATH = "path"
        private const val ARG_RECOMMENDED_S2 = "recommended_s2"

        fun newInstance(title: String, path: String, recommendedSwitch2: Boolean): SwitchVersionPickerDialogFragment {
            return SwitchVersionPickerDialogFragment().apply {
                arguments = Bundle().apply {
                    putString(ARG_TITLE, title)
                    putString(ARG_PATH, path)
                    putBoolean(ARG_RECOMMENDED_S2, recommendedSwitch2)
                }
            }
        }
    }
}
