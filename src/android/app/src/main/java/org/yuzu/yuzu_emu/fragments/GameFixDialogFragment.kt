// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import android.view.KeyEvent

import android.app.Dialog
import android.content.DialogInterface
import android.content.res.Configuration
import android.graphics.Color
import android.graphics.drawable.ColorDrawable
import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.Toast
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.fragment.app.DialogFragment
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.databinding.DialogGameFixBinding
import org.yuzu.yuzu_emu.model.Game
import org.yuzu.yuzu_emu.model.GameFixDatabase
import org.yuzu.yuzu_emu.utils.GameIconUtils
import org.yuzu.yuzu_emu.utils.ThemeHelper
import java.util.Locale

class GameFixDialogFragment : DialogFragment() {

    private var _binding: DialogGameFixBinding? = null
    private val binding get() = _binding!!

    private var game: Game? = null
    private var onLaunchCallback: ((GameFixDatabase.LaunchMode) -> Unit)? = null

    companion object {
        const val TAG = "GameFixDialogFragment"

        fun newInstance(game: Game, onLaunch: (GameFixDatabase.LaunchMode) -> Unit): GameFixDialogFragment {
            val fragment = GameFixDialogFragment()
            fragment.game = game
            fragment.onLaunchCallback = onLaunch
            return fragment
        }
    }

    private fun sanitizeText(str: String): String {
        if (str.isEmpty()) return str
        if (str.contains("вЂ") || str.contains("вњ") || str.contains("Р") || str.contains("С")) {
            return try {
                val bytes = str.toByteArray(Charsets.ISO_8859_1)
                val decoded = String(bytes, Charsets.UTF_8)
                if (decoded.contains("•") || decoded.contains("✓") || decoded.any { it in 'а'..'я' || it in 'А'..'Я' }) {
                    decoded
                } else {
                    str
                }
            } catch (_: Exception) {
                str
            }
        }
        return str
    }

    override fun onCreateDialog(savedInstanceState: Bundle?): Dialog {
        val dialog = super.onCreateDialog(savedInstanceState)
        dialog.requestWindowFeature(android.view.Window.FEATURE_NO_TITLE)
        dialog.window?.let { window ->
            window.setBackgroundDrawable(ColorDrawable(Color.TRANSPARENT))
            WindowCompat.setDecorFitsSystemWindows(window, false)
        }
        return dialog
    }

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        _binding = DialogGameFixBinding.inflate(inflater, container, false)
        return binding.root
    }


    private fun localizeFixesText(rawText: String): String {
        var text = rawText
        val keyResMap = mapOf(
            "Airplane mode" to R.string.game_fix_key_airplane_mode,
            "airplane_mode" to R.string.game_fix_key_airplane_mode,
            "Vram garbage collection" to R.string.game_fix_key_vram_gc,
            "vram_garbage_collection" to R.string.game_fix_key_vram_gc,
            "Vram budget governor" to R.string.game_fix_key_vram_budget_governor,
            "vram_budget_governor" to R.string.game_fix_key_vram_budget_governor,
            "Vram usage mode" to R.string.game_fix_key_vram_usage_mode,
            "vram_usage_mode" to R.string.game_fix_key_vram_usage_mode,
            "Cpu clock" to R.string.game_fix_key_cpu_clock,
            "Gpu clock" to R.string.game_fix_key_gpu_clock,
            "Anisotropy" to R.string.game_fix_key_max_anisotropy,
            "Backend" to R.string.game_fix_key_backend,
            "Dyna state" to R.string.game_fix_key_dyna_state,
            "Vertex input dynamic state" to R.string.game_fix_key_vertex_input_ds,
            "Drs resolution lock" to R.string.game_fix_key_drs_lock,
            "Dynamic performance scaler" to R.string.game_fix_key_dyn_perf_scaler,
            "Emulate bgr565" to R.string.game_fix_key_emulate_bgr565,
            "Enable frame skipping" to R.string.game_fix_key_frame_skipping,
            "Fix bloom effects" to R.string.game_fix_key_fix_bloom,
            "Force max clock" to R.string.game_fix_key_force_max_clocks,
            "Frame pacing mode" to R.string.game_fix_key_frame_pacing_mode,
            "Fsr sharpening slider" to R.string.game_fix_key_fsr_sharpening,
            "Rescale hack" to R.string.game_fix_key_rescale_hack,
            "Smart shader throttle" to R.string.game_fix_key_smart_shader_throttle,
            "Sync core speed" to R.string.game_fix_key_sync_core_speed,
            "Use auto stub" to R.string.game_fix_key_auto_stub,
            "Use storm tier2 compiler" to R.string.game_fix_key_storm_tier2,
            "Use video framerate" to R.string.game_fix_key_video_framerate,
            "Cpuopt recompile exclusives" to R.string.game_fix_key_recompile_exclusives,
            "Cpuopt unsafe host mmu" to R.string.game_fix_key_unsafe_host_mmu,
            "Cpuopt unsafe ignore standard fpcr" to R.string.game_fix_key_unsafe_fpcr,
            "Cpuopt unsafe reduce fp error" to R.string.game_fix_key_unsafe_fp_error,
            "Cpuopt unsafe unfuse fma" to R.string.game_fix_key_unsafe_unfuse_fma,
            "Disable macro hle" to R.string.game_fix_key_disable_macro_hle,
            "Disable macro jit" to R.string.game_fix_key_disable_macro_jit,
            "Disable web applet" to R.string.game_fix_key_disable_web_applet,
            "Language index" to R.string.game_fix_key_language_index,
            "Region index" to R.string.game_fix_key_region_index,
            "Custom" to R.string.game_fix_val_custom,
            "Default" to R.string.game_fix_val_default,
            "Use global" to R.string.game_fix_val_use_global,
            "Driver path" to R.string.game_fix_key_driver_path
        )
        for ((k, resId) in keyResMap) {
            val localized = getString(resId)
            if (localized != k) {
                text = text.replace("<b>$k</b>", "<b>$localized</b>")
            }
        }
        val valResMap = mapOf(
            "Disabled" to R.string.game_fix_val_disabled,
            "Enabled" to R.string.game_fix_val_enabled,
            "disabled" to R.string.game_fix_val_disabled,
            "enabled" to R.string.game_fix_val_enabled
        )
        for ((k, resId) in valResMap) {
            val localized = getString(resId)
            text = text.replace("<b>$k</b>", "<b>$localized</b>")
            text = text.replace("→ $k", "→ $localized")
        }
        return text
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        super.onViewCreated(view, savedInstanceState)

        ViewCompat.setOnApplyWindowInsetsListener(binding.root) { v, insets ->
            val systemBars = insets.getInsets(
                WindowInsetsCompat.Type.systemBars() or WindowInsetsCompat.Type.displayCutout()
            )
            v.setPadding(systemBars.left, systemBars.top, systemBars.right, systemBars.bottom)
            insets
        }
        binding.root.requestApplyInsets()

        val currentGame = game ?: run {
            dismissAllowingStateLoss()
            return
        }

        val profile = GameFixDatabase.getFix(currentGame)
        val hexId = GameFixDatabase.getProgramIdHex(currentGame)

        binding.checkboxDontAskAgain.isChecked = GameFixDatabase.isDontAskAgain(requireContext(), currentGame)
        binding.checkboxDontAskAgain.setOnCheckedChangeListener { _, isChecked ->
            context?.let { ctx ->
                GameFixDatabase.setDontAskAgain(ctx, currentGame, isChecked)
            }
        }

        binding.textGameFixTitle.text = currentGame.title
        val idString = getString(R.string.id_value_fmt, hexId)
        binding.textGameFixId.text = idString
        binding.textGameFixTitleId.text = idString
        val activeLang = org.yuzu.yuzu_emu.YuzuApplication.getActiveAppLanguageCode(requireContext())
        binding.textGameFixStatusBadge.text = getString(R.string.game_fix_status_badge)

        val cleanVer = currentGame.version.trim().removePrefix("v").removePrefix("V").trim()
        try {
            binding.textGameFixVersion.visibility = if (cleanVer.isNotEmpty()) View.VISIBLE else View.GONE
            binding.textGameFixVersion.text = cleanVer
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameFixDialogFragment] ${err.message ?: "error"}") }

        GameIconUtils.loadGameIcon(currentGame, binding.imageGameFixIcon)

        if (profile != null) {
            val issues = profile.localizedIssues(activeLang)
            val fixes = GameFixDatabase.getFormattedFixes(profile, activeLang)
            val localizedFixes = localizeFixesText(fixes)
            val issuesClean = sanitizeText(issues)
            val fixesHtml = androidx.core.text.HtmlCompat.fromHtml(
                sanitizeText(localizedFixes).replace("\n", "<br>"),
                androidx.core.text.HtmlCompat.FROM_HTML_MODE_LEGACY
            )
            binding.textGameFixIssues.text = issuesClean
            binding.textGameFixRecommendations.text = fixesHtml
            binding.textGameFixRecommended.text = fixesHtml
        }

        context?.let { ctx ->
            binding.checkboxDontAskAgain.isChecked = GameFixDatabase.isDontAskAgain(ctx, currentGame)
        }

        val hasUserCustom = GameFixDatabase.isUserCustomConfig(currentGame)
        if (hasUserCustom) {
            binding.cardLaunchCustom.strokeWidth = (2.2f * resources.displayMetrics.density).toInt()
            binding.cardLaunchCustom.strokeColor = org.yuzu.yuzu_emu.utils.ThemeHelper.getColorFromAttr(requireContext(), com.google.android.material.R.attr.colorPrimary)
        }

        binding.cardLaunchAutoFix.setOnClickListener {
            val ctx = context
            handleLaunch(GameFixDatabase.LaunchMode.AUTO_FIX) {
                GameFixDatabase.selectedLaunchMode = GameFixDatabase.LaunchMode.AUTO_FIX
                GameFixDatabase.applyCleanFix(currentGame)
                if (ctx != null) {
                    val msg = ctx.getString(R.string.game_fix_toast_autofix_clean)
                    Toast.makeText(ctx, msg, Toast.LENGTH_SHORT).show()
                }
            }
        }

        binding.cardLaunchAutoFixCustom.setOnClickListener {
            val ctx = context
            handleLaunch(GameFixDatabase.LaunchMode.AUTO_FIX_WITH_CUSTOM) {
                GameFixDatabase.selectedLaunchMode = GameFixDatabase.LaunchMode.AUTO_FIX_WITH_CUSTOM
                GameFixDatabase.applyFixWithCustomOverrides(currentGame)
                if (ctx != null) {
                    val msg = ctx.getString(R.string.game_fix_toast_custom_saved)
                    Toast.makeText(ctx, msg, Toast.LENGTH_SHORT).show()
                }
            }
        }

        binding.cardLaunchCustom.setOnClickListener {
            val ctx = context
            handleLaunch(GameFixDatabase.LaunchMode.CUSTOM) {
                GameFixDatabase.selectedLaunchMode = GameFixDatabase.LaunchMode.CUSTOM
                GameFixDatabase.prepareCustomLaunch(currentGame)
                if (ctx != null) {
                    val msg = ctx.getString(R.string.game_fix_toast_launch_custom)
                    Toast.makeText(ctx, msg, Toast.LENGTH_SHORT).show()
                }
            }
        }

        binding.cardLaunchGlobal.setOnClickListener {
            val ctx = context
            handleLaunch(GameFixDatabase.LaunchMode.GLOBAL) {
                GameFixDatabase.selectedLaunchMode = GameFixDatabase.LaunchMode.GLOBAL
                GameFixDatabase.prepareGlobalLaunch(currentGame)
                if (ctx != null) {
                    val msg = ctx.getString(R.string.game_fix_toast_launch_global)
                    Toast.makeText(ctx, msg, Toast.LENGTH_SHORT).show()
                }
            }
        }

        val cancelAction = {
            val currentG = game
            val ctx = context
            if (currentG != null && ctx != null && binding.checkboxDontAskAgain.isChecked) {
                GameFixDatabase.setDontAskAgain(ctx, currentG, true)
            }
            GameFixDatabase.selectedLaunchMode = GameFixDatabase.LaunchMode.CANCEL
            val cb = onLaunchCallback
            dismissAllowingStateLoss()
            cb?.invoke(GameFixDatabase.LaunchMode.CANCEL)
        }

        binding.buttonCancel.setOnClickListener { cancelAction() }
        binding.btnCancelLaunch.setOnClickListener { cancelAction() }
    }

    private fun handleLaunch(mode: GameFixDatabase.LaunchMode, action: () -> Unit) {
        val currentGame = game
        val ctx = context
        if (currentGame != null && ctx != null && binding.checkboxDontAskAgain.isChecked) {
            GameFixDatabase.setDontAskAgain(ctx, currentGame, true)
            val prefMode = when (mode) {
                GameFixDatabase.LaunchMode.GLOBAL -> "standard"
                GameFixDatabase.LaunchMode.CUSTOM -> "custom"
                else -> "autofix"
            }
            GameFixDatabase.setPreferredLaunchMode(ctx, currentGame, prefMode)
        }
        try {
            action()
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameFixDialogFragment] ${err.message ?: "error"}") }
        val cb = onLaunchCallback
        dismissAllowingStateLoss()
        cb?.invoke(mode)
    }

    override fun onStart() {
        super.onStart()
        dialog?.setOnKeyListener { _, keyCode, event ->
            if (keyCode == KeyEvent.KEYCODE_ESCAPE && event.action == KeyEvent.ACTION_UP) {
                dismissAllowingStateLoss()
                true
            } else {
                false
            }
        }
        dialog?.window?.let { window ->
            window.setLayout(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
            window.setBackgroundDrawable(ColorDrawable(Color.TRANSPARENT))
            WindowCompat.setDecorFitsSystemWindows(window, false)
            ThemeHelper.applySystemBarsTheme(window, requireContext())
        }
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        dialog?.window?.let { window ->
            window.setLayout(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
            window.setBackgroundDrawable(ColorDrawable(Color.TRANSPARENT))
            WindowCompat.setDecorFitsSystemWindows(window, false)
            ThemeHelper.applySystemBarsTheme(window, requireContext())
        }
    }

    override fun onCancel(dialog: DialogInterface) {
        super.onCancel(dialog)
        val currentG = game
        val ctx = context
        if (currentG != null && ctx != null && _binding != null && binding.checkboxDontAskAgain.isChecked) {
            GameFixDatabase.setDontAskAgain(ctx, currentG, true)
        }
        GameFixDatabase.selectedLaunchMode = GameFixDatabase.LaunchMode.CANCEL
        onLaunchCallback?.invoke(GameFixDatabase.LaunchMode.CANCEL)
    }

    override fun onDestroyView() {
        super.onDestroyView()
        _binding = null
    }
}
