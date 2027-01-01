// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.dialogs

import android.app.Dialog
import android.content.Context
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.util.TypedValue
import android.view.Gravity
import android.view.ViewGroup
import android.view.Window
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.view.ContextThemeWrapper
import androidx.fragment.app.DialogFragment
import com.google.android.material.button.MaterialButton
import com.google.android.material.color.MaterialColors
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.translator.OfflineAiTranslatorEngine
import org.yuzu.yuzu_emu.utils.ThemeHelper
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * In-game Frame Profiler, Clean Diagnostic Bundle exporter, Recording & Instant Replay
 * controls, and Offline AI Translator model status dialog (STORM PRISM 5.0.0 styling).
 */
class BottleneckProfilerDialogFragment : DialogFragment() {
    private val handler = Handler(Looper.getMainLooper())
    private var telemetryView: TextView? = null

    private val ticker = object : Runnable {
        override fun run() {
            updateTelemetry()
            handler.postDelayed(this, 500L)
        }
    }

    private fun Int.dp(ctx: Context): Int =
        TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_DIP,
            this.toFloat(),
            ctx.resources.displayMetrics
        ).toInt()

    override fun onCreateDialog(savedInstanceState: Bundle?): Dialog {
        val ctx = ContextThemeWrapper(requireContext(), ThemeHelper.getSelectedStaticThemeColor())
        val surface = MaterialColors.getColor(ctx, com.google.android.material.R.attr.colorSurface, Color.TRANSPARENT)
        val onSurface = MaterialColors.getColor(ctx, com.google.android.material.R.attr.colorOnSurface, Color.WHITE)
        val primary = MaterialColors.getColor(ctx, com.google.android.material.R.attr.colorPrimary, onSurface)
        val onPrimary = MaterialColors.getColor(ctx, com.google.android.material.R.attr.colorOnPrimary, surface)
        val outline = MaterialColors.getColor(ctx, com.google.android.material.R.attr.colorOutline, onSurface)

        val root = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(14.dp(ctx), 12.dp(ctx), 14.dp(ctx), 12.dp(ctx))
            background = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = 8.dp(ctx).toFloat()
                setColor(surface)
                setStroke(1.dp(ctx), outline)
            }
        }

        val title = TextView(ctx).apply {
            text = getString(R.string.storm_diag_title)
            setTextColor(onSurface)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f)
            paint.isFakeBoldText = true
        }
        root.addView(title)

        val scroll = ScrollView(ctx)
        val body = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(0, 8.dp(ctx), 0, 8.dp(ctx))
        }

        telemetryView = TextView(ctx).apply {
            setTextColor(onSurface)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            setPadding(10.dp(ctx), 8.dp(ctx), 10.dp(ctx), 8.dp(ctx))
            background = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = 6.dp(ctx).toFloat()
                setStroke(1.dp(ctx), outline)
            }
        }
        body.addView(telemetryView)

        val aiStatus = OfflineAiTranslatorEngine.probeModels(ctx)
        val aiLabel = TextView(ctx).apply {
            text = "Offline AI: OCR Det=${aiStatus.hasPaddleOcrDet}, Rec=${aiStatus.hasPaddleOcrRec}, LocalMT=${aiStatus.hasLocalNllbOrLlm}"
            setTextColor(onSurface)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            setPadding(0, 8.dp(ctx), 0, 8.dp(ctx))
        }
        body.addView(aiLabel)

        fun makeBtn(label: String, onClick: () -> Unit): MaterialButton = MaterialButton(
            ctx,
            null,
            com.google.android.material.R.attr.materialButtonOutlinedStyle
        ).apply {
            text = label
            isAllCaps = false
            cornerRadius = 6.dp(ctx)
            strokeColor = ColorStateList.valueOf(outline)
            strokeWidth = 1.dp(ctx)
            setTextColor(onSurface)
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply {
                bottomMargin = 6.dp(ctx)
            }
            setOnClickListener { onClick() }
        }

        val clipsDir = File(ctx.getExternalFilesDir(null), "clips").apply { mkdirs() }
        val ts = { SimpleDateFormat("yyyyMMdd_HHmmss", Locale.US).format(Date()) }

        body.addView(makeBtn(getString(R.string.storm_diag_export_bundle)) {
            val out = File(clipsDir, "diagnostics_${ts()}.json")
            val ok = runCatching {
                NativeLibrary.exportCleanBugBundle(0L, "", out.absolutePath)
            }.getOrDefault(false)
            Toast.makeText(
                ctx,
                if (ok) getString(R.string.storm_diag_saved_fmt, out.name) else getString(R.string.storm_diag_export_failed),
                Toast.LENGTH_SHORT
            ).show()
        })

        body.addView(makeBtn(getString(R.string.storm_diag_toggle_recording)) {
            val active = runCatching { NativeLibrary.isGameplayRecording() }.getOrDefault(false)
            if (active) {
                runCatching { NativeLibrary.stopGameplayRecording() }
                Toast.makeText(ctx, getString(R.string.storm_diag_recording_saved), Toast.LENGTH_SHORT).show()
            } else {
                val out = File(clipsDir, "rec_${ts()}.h264")
                val ok = runCatching { NativeLibrary.startGameplayRecording(out.absolutePath) }.getOrDefault(false)
                Toast.makeText(
                    ctx,
                    if (ok) getString(R.string.storm_diag_recording_started) else getString(R.string.storm_diag_recording_unavailable),
                    Toast.LENGTH_SHORT
                ).show()
            }
        })

        body.addView(makeBtn(getString(R.string.storm_diag_toggle_replay)) {
            val next = !runCatching { NativeLibrary.isInstantReplayEnabled() }.getOrDefault(false)
            runCatching { NativeLibrary.setInstantReplayEnabled(next, 30) }
            Toast.makeText(
                ctx,
                if (next) getString(R.string.storm_diag_replay_enabled) else getString(R.string.storm_diag_replay_disabled),
                Toast.LENGTH_SHORT
            ).show()
        })

        body.addView(makeBtn(getString(R.string.storm_diag_save_replay)) {
            val out = File(clipsDir, "replay_${ts()}.h264")
            val ok = runCatching { NativeLibrary.saveInstantReplayClip(out.absolutePath) }.getOrDefault(false)
            Toast.makeText(
                ctx,
                if (ok) getString(R.string.storm_diag_saved_fmt, out.name) else getString(R.string.storm_diag_replay_empty),
                Toast.LENGTH_SHORT
            ).show()
        })

        scroll.addView(body)
        root.addView(scroll, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f))

        val closeBtn = MaterialButton(ctx).apply {
            text = getString(R.string.close)
            isAllCaps = false
            cornerRadius = 6.dp(ctx)
            backgroundTintList = ColorStateList.valueOf(primary)
            setTextColor(onPrimary)
            setOnClickListener { dismissAllowingStateLoss() }
        }
        val footer = LinearLayout(ctx).apply {
            gravity = Gravity.END
            setPadding(0, 6.dp(ctx), 0, 0)
            addView(closeBtn)
        }
        root.addView(footer)

        updateTelemetry()
        handler.postDelayed(ticker, 500L)

        return Dialog(ctx).apply {
            requestWindowFeature(Window.FEATURE_NO_TITLE)
            setContentView(root)
            window?.let { win ->
                val dm = ctx.resources.displayMetrics
                win.setBackgroundDrawable(android.graphics.drawable.ColorDrawable(Color.TRANSPARENT))
                win.setLayout(
                    (dm.widthPixels * 0.86f).toInt().coerceAtMost(460.dp(ctx)),
                    (dm.heightPixels * 0.78f).toInt().coerceAtMost(520.dp(ctx))
                )
            }
        }
    }

    private fun updateTelemetry() {
        val tv = telemetryView ?: return
        val bn = runCatching { NativeLibrary.getBottleneckTelemetry() }.getOrNull()
        if (bn != null && bn.size >= 7) {
            val cpuMs = bn[0] / 1000.0
            val gpuMs = bn[1] / 1000.0
            val shdMs = bn[2] / 1000.0
            val ioMs = bn[3] / 1000.0
            val vramUsed = bn[4]
            val vramBudget = bn[5]
            tv.text = String.format(
                Locale.US,
                "CPU: %.1f ms | GPU: %.1f ms\nShaders: %.1f ms | IO: %.1f ms\nVRAM: %d / %d MB",
                cpuMs, gpuMs, shdMs, ioMs, vramUsed, vramBudget
            )
        } else {
            tv.text = getString(R.string.storm_diag_waiting_telemetry)
        }
    }

    override fun onDestroyView() {
        handler.removeCallbacks(ticker)
        super.onDestroyView()
    }

    companion object {
        const val TAG = "BottleneckProfilerDialogFragment"

        fun newInstance(): BottleneckProfilerDialogFragment = BottleneckProfilerDialogFragment()
    }
}
