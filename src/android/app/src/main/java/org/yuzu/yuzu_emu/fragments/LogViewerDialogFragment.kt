// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import android.app.Dialog
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.graphics.drawable.ColorDrawable
import android.net.Uri
import android.os.Bundle
import android.text.SpannableStringBuilder
import android.text.style.ForegroundColorSpan
import android.view.KeyEvent
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.view.Window
import android.widget.Toast
import androidx.core.content.FileProvider
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.widget.doOnTextChanged
import androidx.fragment.app.DialogFragment
import androidx.lifecycle.lifecycleScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.databinding.DialogLogViewerBinding
import org.yuzu.yuzu_emu.model.Game
import org.yuzu.yuzu_emu.utils.DirectoryInitialization
import org.yuzu.yuzu_emu.utils.EdenMaterialDialog
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.StormIconPackEngine
import org.yuzu.yuzu_emu.utils.ThemeHelper
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

class LogViewerDialogFragment : DialogFragment() {

    private var _binding: DialogLogViewerBinding? = null
    private val binding get() = _binding!!

    private var game: Game? = null
    private var rawLogLines = listOf<String>()
    private var filteredLogLines = listOf<String>()
    private var availableComponents = listOf<String>()
    private var selectedComponent: String = ""
    private var currentFilterType = FILTER_ALL
    private var lastFileSize: Long = -1L
    private var liveTailJob: Job? = null

    companion object {
        const val TAG = "LogViewerDialogFragment"
        private const val ARG_GAME = "game"

        const val FILTER_ALL = 0
        const val FILTER_ERRORS = 1
        const val FILTER_WARNINGS = 2
        const val FILTER_INFO = 3

        fun newInstance(game: Game?): LogViewerDialogFragment {
            val fragment = LogViewerDialogFragment()
            val args = Bundle().apply {
                if (game != null) putParcelable(ARG_GAME, game)
            }
            fragment.arguments = args
            return fragment
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        @Suppress("DEPRECATION")
        game = arguments?.getParcelable(ARG_GAME)
        setStyle(STYLE_NORMAL, ThemeHelper.getSelectedStaticThemeColor())
    }

    override fun onCreateDialog(savedInstanceState: Bundle?): Dialog {
        val dialog = super.onCreateDialog(savedInstanceState)
        dialog.requestWindowFeature(Window.FEATURE_NO_TITLE)
        dialog.window?.setBackgroundDrawable(ColorDrawable(Color.TRANSPARENT))
        return dialog
    }

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        _binding = DialogLogViewerBinding.inflate(inflater, container, false)
        return binding.root
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        super.onViewCreated(view, savedInstanceState)
        ViewCompat.setOnApplyWindowInsetsListener(binding.root) { v, insets ->
            val systemBars = insets.getInsets(
                WindowInsetsCompat.Type.systemBars() or WindowInsetsCompat.Type.displayCutout()
            )
            val density = resources.displayMetrics.density
            val topInset = maxOf(systemBars.top, (14 * density).toInt())
            v.setPadding(systemBars.left, topInset, systemBars.right, systemBars.bottom)
            insets
        }
        binding.root.requestApplyInsets()

        applyIconPack()

        val isRunning = NativeLibrary.isRunning()
        val gameName = game?.title?.ifBlank { null } ?: game?.programIdHex ?: "STORM SWITCH"
        val progId = game?.programIdHex.orEmpty()
        val progSuffix = if (progId.isNotEmpty()) " [$progId]" else ""
        val statusLabel = getString(
            if (isRunning) R.string.log_viewer_status_ingame else R.string.log_viewer_status_offline
        )
        binding.textLogSubtitle.text = getString(R.string.log_viewer_subtitle_fmt, gameName, progSuffix, statusLabel)

        binding.btnClose.setOnClickListener { dismissAllowingStateLoss() }
        binding.btnRefreshLog.setOnClickListener {
            Toast.makeText(requireContext(), getString(R.string.log_viewer_toast_refreshing), Toast.LENGTH_SHORT).show()
            loadLogFile(true)
        }
        binding.btnCopyLog.setOnClickListener { copyLogToClipboard() }
        binding.btnSaveLog.setOnClickListener { saveLogToFile() }
        binding.btnShareLog.setOnClickListener { shareLogFile(false) }
        binding.btnShareMessenger.setOnClickListener { shareLogFile(true) }
        binding.btnJumpTop.setOnClickListener { binding.scrollLog.fullScroll(View.FOCUS_UP) }
        binding.btnJumpBottom.setOnClickListener { binding.scrollLog.fullScroll(View.FOCUS_DOWN) }

        binding.chipFilterAll.setOnClickListener { setFilter(FILTER_ALL) }
        binding.chipFilterErrors.setOnClickListener { setFilter(FILTER_ERRORS) }
        binding.chipFilterWarnings.setOnClickListener { setFilter(FILTER_WARNINGS) }
        binding.chipFilterInfo.setOnClickListener { setFilter(FILTER_INFO) }

        binding.btnComponentFilter.setOnClickListener { showComponentPicker() }

        binding.chipToggleWrap.setOnCheckedChangeListener { _, isChecked ->
            binding.hscrollLog.isFillViewport = isChecked
            binding.textLogContent.setHorizontallyScrolling(!isChecked)
            binding.textLogContent.requestLayout()
        }

        binding.chipToggleLive.setOnCheckedChangeListener { _, isChecked ->
            setLiveTailEnabled(isChecked)
        }

        binding.editSearchLog.doOnTextChanged { text, _, _, _ ->
            val query = text?.toString()?.trim().orEmpty()
            binding.btnClearSearch.visibility = if (query.isNotEmpty()) View.VISIBLE else View.GONE
            applyFilter()
        }
        binding.btnClearSearch.setOnClickListener { binding.editSearchLog.text?.clear() }

        loadLogFile(false)
    }

    private fun applyIconPack() {
        val isLight = ThemeHelper.isLightTheme()
        val accent = ThemeHelper.getAccentColor()
        val pack = ThemeHelper.getSelectedIconPackIndex()
        StormIconPackEngine.applyToImageView(binding.iconLogHeader, "log_header", pack, isLight, accent)
        StormIconPackEngine.applyToImageView(binding.iconSearchLog, "search", pack, isLight, accent)
        StormIconPackEngine.applyToButton(binding.btnRefreshLog, "refresh", pack, isLight, accent)
        StormIconPackEngine.applyToButton(binding.btnCopyLog, "copy", pack, isLight, accent)
        StormIconPackEngine.applyToButton(binding.btnSaveLog, "save", pack, isLight, accent)
        StormIconPackEngine.applyToButton(binding.btnShareLog, "share", pack, isLight, accent)
        StormIconPackEngine.applyToButton(binding.btnClose, "close", pack, isLight, accent)
        StormIconPackEngine.applyToButton(binding.btnShareMessenger, "share", pack, isLight, accent)
    }

    private fun setLiveTailEnabled(enabled: Boolean) {
        liveTailJob?.cancel()
        liveTailJob = null
        if (!enabled) return
        liveTailJob = viewLifecycleOwner.lifecycleScope.launch(Dispatchers.IO) {
            while (isActive) {
                delay(1500L)
                val logFile = getActiveLogFile()
                val size = if (logFile != null && logFile.exists()) logFile.length() else 0L
                if (size != lastFileSize) {
                    withContext(Dispatchers.Main) {
                        if (_binding != null) loadLogFile(true)
                    }
                }
            }
        }
    }

    private fun extractComponent(line: String): String {
        val close = line.indexOf(']')
        if (close == -1 || close + 2 >= line.length) return ""
        val start = close + 2
        val space = line.indexOf(' ', start)
        val angle = line.indexOf('<', start)
        val end = when {
            space != -1 && (angle == -1 || space < angle) -> space
            else -> angle
        }
        if (end <= start) return ""
        val comp = line.substring(start, end).trim()
        return if (comp.length <= 40 && !comp.contains(':')) comp else ""
    }

    private fun showComponentPicker() {
        val ctx = context ?: return
        val labels = ArrayList<String>(availableComponents.size + 1)
        labels.add(getString(R.string.log_viewer_comp_all))
        labels.addAll(availableComponents)
        val currentIdx = if (selectedComponent.isEmpty()) 0 else (availableComponents.indexOf(selectedComponent) + 1).coerceAtLeast(0)
        EdenMaterialDialog.builder(ctx)
            .setTitle(R.string.log_viewer_comp_all)
            .setSingleChoiceItems(labels.toTypedArray(), currentIdx) { dlg, which ->
                selectedComponent = if (which == 0) "" else availableComponents[which - 1]
                binding.btnComponentFilter.text = if (selectedComponent.isEmpty()) getString(R.string.log_viewer_comp_all) else selectedComponent
                applyFilter()
                dlg.dismiss()
            }
            .setNegativeButton(R.string.storm_sync_close, null)
            .show()
    }

    private fun setFilter(filterType: Int) {
        currentFilterType = filterType
        applyFilter()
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
        dialog?.window?.apply {
            setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
            setBackgroundDrawable(ColorDrawable(Color.TRANSPARENT))
        }
    }

    private fun getActiveLogFile(): File? {
        val rootDir = DirectoryInitialization.userDirectory ?: requireContext().filesDir.absolutePath
        val logDir = File(rootDir, "log")
        return listOf(
            File(logDir, "storm_switch.txt"),
            File(logDir, "storm_switch_log.txt"),
            File(logDir, "storm_eden_log.txt"),
            File(logDir, "eden_log.txt"),
            File(logDir, "yuzu_log.txt")
        ).firstOrNull { it.exists() && it.length() > 0 } ?: File(logDir, "storm_switch.txt")
    }

    private fun loadLogFile(scrollToBottom: Boolean) {
        lifecycleScope.launch(Dispatchers.IO) {
            val logFile = getActiveLogFile()
            val lines = if (logFile != null && logFile.exists()) {
                lastFileSize = logFile.length()
                try {
                    logFile.readLines(Charsets.UTF_8).takeLast(2500)
                } catch (err: Exception) {
                    Log.warning("[LogViewer] readLines failed: ${err.message}")
                    emptyList()
                }
            } else {
                lastFileSize = 0L
                emptyList()
            }
            val comps = lines.mapNotNull { extractComponent(it).ifEmpty { null } }.toSortedSet(String.CASE_INSENSITIVE_ORDER).toList()
            rawLogLines = lines
            availableComponents = comps
            val sizeKb = if (logFile != null && logFile.exists()) logFile.length() / 1024 else 0

            withContext(Dispatchers.Main) {
                if (_binding == null) return@withContext
                binding.textLogStats.text = getString(R.string.log_viewer_stats_total_fmt, lines.size, sizeKb)
                applyFilter()
                if (scrollToBottom) {
                    binding.scrollLog.post { binding.scrollLog.fullScroll(View.FOCUS_DOWN) }
                }
            }
        }
    }

    private fun applyFilter() {
        val searchQuery = binding.editSearchLog.text?.toString()?.trim().orEmpty()
        var errCount = 0
        var warnCount = 0
        var infoCount = 0

        filteredLogLines = rawLogLines.filter { line ->
            val isErr = line.contains("<Error>", ignoreCase = true) || line.contains("<Critical>", ignoreCase = true)
            val isWarn = line.contains("<Warning>", ignoreCase = true)
            val isInfo = line.contains("<Info>", ignoreCase = true)
            if (isErr) errCount++
            if (isWarn) warnCount++
            if (isInfo) infoCount++

            val matchesCategory = when (currentFilterType) {
                FILTER_ERRORS -> isErr
                FILTER_WARNINGS -> isWarn
                FILTER_INFO -> isInfo
                else -> true
            }
            val matchesComp = selectedComponent.isEmpty() || extractComponent(line) == selectedComponent
            val matchesSearch = searchQuery.isEmpty() || line.contains(searchQuery, ignoreCase = true)
            matchesCategory && matchesComp && matchesSearch
        }

        binding.chipFilterAll.text = getString(R.string.log_viewer_chip_count_fmt, getString(R.string.log_viewer_chip_all), rawLogLines.size)
        binding.chipFilterErrors.text = getString(R.string.log_viewer_chip_count_fmt, getString(R.string.log_viewer_chip_errors), errCount)
        binding.chipFilterWarnings.text = getString(R.string.log_viewer_chip_count_fmt, getString(R.string.log_viewer_chip_warnings), warnCount)
        binding.chipFilterInfo.text = getString(R.string.log_viewer_chip_count_fmt, getString(R.string.log_viewer_chip_info), infoCount)

        val isLight = ThemeHelper.isLightTheme()
        val ssb = SpannableStringBuilder()
        for (line in filteredLogLines) {
            val start = ssb.length
            ssb.append(line).append("\n")
            val end = ssb.length
            val color = when {
                line.contains("<Error>", ignoreCase = true) || line.contains("<Critical>", ignoreCase = true) ->
                    if (isLight) 0xFFB91C1C.toInt() else 0xFFFF6B6B.toInt()
                line.contains("<Warning>", ignoreCase = true) ->
                    if (isLight) 0xFFB45309.toInt() else 0xFFFFD166.toInt()
                line.contains("<Info>", ignoreCase = true) ->
                    if (isLight) 0xFF0E7490.toInt() else 0xFF22D3EE.toInt()
                line.contains("<Debug>", ignoreCase = true) ->
                    if (isLight) 0xFF475569.toInt() else 0xFFA0AEC0.toInt()
                else -> if (isLight) 0xFF0F172A.toInt() else 0xFFC9D1D9.toInt()
            }
            ssb.setSpan(ForegroundColorSpan(color), start, end, SpannableStringBuilder.SPAN_EXCLUSIVE_EXCLUSIVE)
        }

        val filterLabel = when (currentFilterType) {
            FILTER_ERRORS -> getString(R.string.log_viewer_filter_errors_label)
            FILTER_WARNINGS -> getString(R.string.log_viewer_filter_warnings_label)
            FILTER_INFO -> getString(R.string.log_viewer_filter_info_label)
            else -> getString(R.string.log_viewer_filter_all_label)
        }
        binding.textLogStats.text = getString(R.string.log_viewer_stats_filtered_fmt, filterLabel, filteredLogLines.size, rawLogLines.size)
        binding.textLogContent.text = if (filteredLogLines.isEmpty()) getString(R.string.log_viewer_empty_filtered) else ssb
    }

    private fun copyLogToClipboard() {
        val text = (if (filteredLogLines.isNotEmpty()) filteredLogLines else rawLogLines).joinToString("\n")
        if (text.isBlank()) {
            Toast.makeText(requireContext(), getString(R.string.log_viewer_toast_empty), Toast.LENGTH_SHORT).show()
            return
        }
        val clipboard = requireContext().getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
        clipboard.setPrimaryClip(ClipData.newPlainText("STORM SWITCH Log", text))
        Toast.makeText(requireContext(), getString(R.string.log_viewer_toast_copied_fmt, filteredLogLines.size), Toast.LENGTH_SHORT).show()
    }

    private fun saveLogToFile() {
        val textToSave = (if (filteredLogLines.isNotEmpty()) filteredLogLines else rawLogLines).joinToString("\n")
        if (textToSave.isBlank()) {
            Toast.makeText(requireContext(), getString(R.string.log_viewer_toast_empty_save), Toast.LENGTH_SHORT).show()
            return
        }
        lifecycleScope.launch(Dispatchers.IO) {
            try {
                val timeStamp = SimpleDateFormat("yyyyMMdd_HHmmss", Locale.getDefault()).format(Date())
                val targetDir = File(requireContext().getExternalFilesDir(null), "logs").apply { mkdirs() }
                val targetFile = File(targetDir, "STORM_SWITCH_log_$timeStamp.txt")
                targetFile.writeText(textToSave, Charsets.UTF_8)
                withContext(Dispatchers.Main) {
                    if (_binding != null) {
                        Toast.makeText(requireContext(), getString(R.string.log_viewer_toast_saved_fmt, targetFile.name), Toast.LENGTH_LONG).show()
                    }
                }
            } catch (e: Exception) {
                Log.warning("[LogViewer] save failed: ${e.message}")
                withContext(Dispatchers.Main) {
                    if (_binding != null) {
                        Toast.makeText(requireContext(), getString(R.string.log_viewer_toast_save_err_fmt, e.message ?: ""), Toast.LENGTH_SHORT).show()
                    }
                }
            }
        }
    }

    private fun shareLogFile(toMessenger: Boolean) {
        val textToShare = (if (filteredLogLines.isNotEmpty()) filteredLogLines else rawLogLines).joinToString("\n")
        if (textToShare.isBlank()) {
            Toast.makeText(requireContext(), getString(R.string.log_viewer_toast_empty), Toast.LENGTH_SHORT).show()
            return
        }
        lifecycleScope.launch(Dispatchers.IO) {
            try {
                val shareFile = File(requireContext().cacheDir, "storm_switch.txt")
                shareFile.writeText(textToShare, Charsets.UTF_8)
                val uri: Uri = FileProvider.getUriForFile(
                    requireContext(),
                    "${requireContext().packageName}.provider",
                    shareFile
                )
                withContext(Dispatchers.Main) {
                    if (!isAdded || context == null) return@withContext
                    val filterSuffix = when (currentFilterType) {
                        FILTER_ERRORS -> getString(R.string.log_viewer_suffix_errors)
                        FILTER_WARNINGS -> getString(R.string.log_viewer_suffix_warnings)
                        else -> ""
                    }
                    val body = if (toMessenger) {
                        getString(R.string.log_viewer_share_header_fmt, game?.title ?: "Switch") + textToShare.take(3000)
                    } else {
                        textToShare.take(4000)
                    }
                    val intent = Intent(Intent.ACTION_SEND).apply {
                        type = "text/plain"
                        putExtra(Intent.EXTRA_STREAM, uri)
                        putExtra(Intent.EXTRA_SUBJECT, "STORM SWITCH Log - ${game?.title ?: "Switch"}$filterSuffix")
                        putExtra(Intent.EXTRA_TEXT, body)
                        addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                    }
                    val titleRes = if (toMessenger) R.string.log_viewer_share_tg_title else R.string.log_viewer_share_title
                    startActivity(Intent.createChooser(intent, getString(titleRes)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
                }
            } catch (e: Exception) {
                Log.error("[LogViewer] share failed: ${e.message}")
                withContext(Dispatchers.Main) {
                    if (!isAdded || context == null) return@withContext
                    Toast.makeText(
                        requireContext(),
                        getString(R.string.log_viewer_toast_share_err_fmt, e.localizedMessage ?: getString(R.string.storm_dl_error_default)),
                        Toast.LENGTH_SHORT
                    ).show()
                }
            }
        }
    }

    override fun onDestroyView() {
        liveTailJob?.cancel()
        liveTailJob = null
        super.onDestroyView()
        _binding = null
    }
}
