// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import android.view.KeyEvent
import android.content.res.Configuration

import android.app.Dialog
import android.graphics.BitmapFactory
import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.LinearLayout
import android.widget.Toast
import androidx.core.view.isVisible
import androidx.fragment.app.DialogFragment
import androidx.lifecycle.lifecycleScope
import androidx.recyclerview.widget.LinearLayoutManager
import androidx.recyclerview.widget.RecyclerView
import com.google.android.material.chip.Chip
import com.google.android.material.color.MaterialColors
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import org.yuzu.yuzu_emu.utils.EdenMaterialDialog
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import kotlinx.coroutines.withContext
import okhttp3.OkHttpClient
import okhttp3.Request
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.databinding.DialogAmiiboBrowserBinding
import org.yuzu.yuzu_emu.databinding.ListItemAmiiboBinding
import org.yuzu.yuzu_emu.databinding.ListItemInstalledAmiiboBinding
import org.yuzu.yuzu_emu.utils.AmiiboEntry
import org.yuzu.yuzu_emu.utils.AmiiboHelper
import org.yuzu.yuzu_emu.utils.DirectoryInitialization
import org.yuzu.yuzu_emu.utils.ThemeHelper
import java.io.File
import java.io.InputStream

data class InstalledAmiibo(
    val file: File,
    val name: String,
    val sizeBytes: Long
)

class AmiiboDialogFragment : DialogFragment() {

    private var _binding: DialogAmiiboBrowserBinding? = null
    private val binding get() = _binding!!

    private var allAmiibos = listOf<AmiiboEntry>()
    private var filteredAmiibos = listOf<AmiiboEntry>()
    private var displayedAmiibos = mutableListOf<AmiiboEntry>()
    private val installedAmiiboList = mutableListOf<InstalledAmiibo>()
    private var isInstalledView: Boolean = false
    private var selectedSeries: String = ""
    private var isEmulating: Boolean = false
    private var gameTitle: String = ""
    private var titleId: String = ""
    private var currentPage: Int = 1
    private val pageSize: Int = 40
    private var totalPages: Int = 1

    companion object {
        const val TAG = "AmiiboDialogFragment"
        private const val ARG_IS_EMULATING = "arg_is_emulating"
        private const val ARG_GAME_TITLE = "arg_game_title"
        private const val ARG_TITLE_ID = "arg_title_id"

        fun newInstance(
            isEmulating: Boolean = false,
            gameTitle: String = "",
            titleId: String = ""
        ): AmiiboDialogFragment {
            return AmiiboDialogFragment().apply {
                arguments = Bundle().apply {
                    putBoolean(ARG_IS_EMULATING, isEmulating)
                    putString(ARG_GAME_TITLE, gameTitle)
                    putString(ARG_TITLE_ID, titleId)
                }
                this.isEmulating = isEmulating
                this.gameTitle = gameTitle
                this.titleId = titleId
            }
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setStyle(STYLE_NORMAL, ThemeHelper.getSelectedStaticThemeColor())
        isEmulating = arguments?.getBoolean(ARG_IS_EMULATING, false) ?: false
        gameTitle = arguments?.getString(ARG_GAME_TITLE, "") ?: ""
        titleId = arguments?.getString(ARG_TITLE_ID, "") ?: ""
    }

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        _binding = DialogAmiiboBrowserBinding.inflate(inflater, container, false)
        return binding.root
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        super.onViewCreated(view, savedInstanceState)
        androidx.core.view.ViewCompat.setOnApplyWindowInsetsListener(binding.root) { v, insets ->
            val systemBars = insets.getInsets(
                androidx.core.view.WindowInsetsCompat.Type.systemBars() or
                androidx.core.view.WindowInsetsCompat.Type.displayCutout()
            )
            val density = resources.displayMetrics.density
            val topInset = maxOf(systemBars.top, (24 * density).toInt())
            v.setPadding(systemBars.left, topInset, systemBars.right, systemBars.bottom)
            insets
        }
        binding.root.requestApplyInsets()
        setupUI()
        loadDatabase(false)
    }

    override fun onStart() {
        super.onStart()
        dialog?.let { org.yuzu.yuzu_emu.utils.StormDesignEngine.applyToDialog(it, requireContext()) }
        dialog?.setOnKeyListener { _, keyCode, event ->
            if (keyCode == KeyEvent.KEYCODE_ESCAPE && event.action == KeyEvent.ACTION_UP) {
                dismissAllowingStateLoss()
                true
            } else {
                false
            }
        }
        applyWindowDimensions()
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        applyWindowDimensions()
    }

    private fun applyWindowDimensions() {
        dialog?.window?.let { window ->
            window.setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
            window.setBackgroundDrawableResource(android.R.color.transparent)
            androidx.core.view.WindowCompat.setDecorFitsSystemWindows(window, false)
            ThemeHelper.applySystemBarsTheme(window, requireContext())
        }

        if (_binding != null) {
            val isLandscape = resources.configuration.orientation == Configuration.ORIENTATION_LANDSCAPE
            val spanCount = if (isLandscape) 2 else 1
            (binding.listAmiibo.layoutManager as? androidx.recyclerview.widget.GridLayoutManager)?.spanCount = spanCount
            (binding.listInstalledAmiibo.layoutManager as? androidx.recyclerview.widget.GridLayoutManager)?.spanCount = spanCount

            val density = resources.displayMetrics.density
            binding.layoutHeader.setPadding(0, 0, 0, if (isLandscape) (2 * density).toInt() else (4 * density).toInt())
            (binding.cardTabSwitcher.layoutParams as? ViewGroup.MarginLayoutParams)?.let { lp ->
                lp.bottomMargin = if (isLandscape) (2 * density).toInt() else (6 * density).toInt()
                binding.cardTabSwitcher.layoutParams = lp
            }
        }
    }

    override fun onDismiss(dialog: android.content.DialogInterface) {
        super.onDismiss(dialog)
        activity?.let { ThemeHelper.applySystemBarsTheme(it.window, it) }
    }

    private fun setupUI() {
        val isLandscape = resources.configuration.orientation == android.content.res.Configuration.ORIENTATION_LANDSCAPE
        val spanCount = if (isLandscape) 2 else 1
        binding.listAmiibo.layoutManager = androidx.recyclerview.widget.GridLayoutManager(requireContext(), spanCount)
        binding.listAmiibo.adapter = AmiiboAdapter()

        binding.buttonCloseTop.setOnClickListener {
            dismiss()
        }
        binding.textGameTitle.text = if (gameTitle.isNotBlank()) gameTitle else getString(R.string.amiibo)

        binding.buttonClose.setOnClickListener {
            dismiss()
        }

        binding.buttonRefresh.setOnClickListener {
            loadDatabase(true)
        }

        binding.buttonDisconnectAmiibo.setOnClickListener {
            NativeLibrary.closeAmiibo()
            AmiiboHelper.activeAmiiboName = null
            Toast.makeText(
                requireContext(),
                R.string.amiibo_removed_toast,
                Toast.LENGTH_SHORT
            ).show()
            updateActiveAmiiboStatus()
        }

        updateActiveAmiiboStatus()

        binding.inputSearch.setOnEditorActionListener { _, _, _ ->
            applyFilters()
            true
        }

        binding.inputSearch.addTextChangedListener(object : android.text.TextWatcher {
            override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) {}
            override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) {
                applyFilters()
            }
            override fun afterTextChanged(s: android.text.Editable?) {}
        })

        binding.buttonFirstPage.setOnClickListener {
            if (currentPage > 1) {
                currentPage = 1
                updatePage()
            }
        }
        binding.buttonPrevPage.setOnClickListener {
            if (currentPage > 1) {
                currentPage--
                updatePage()
            }
        }
        binding.buttonNextPage.setOnClickListener {
            if (currentPage < totalPages) {
                currentPage++
                updatePage()
            }
        }

        binding.buttonTabCatalog.setOnClickListener {
            switchToCatalogTab()
        }

        binding.buttonTabInstalled.setOnClickListener {
            switchToInstalledTab()
        }

        binding.buttonRefreshInstalled.setOnClickListener {
            loadInstalledAmiibos()
        }

        binding.buttonCloseInstalled.setOnClickListener {
            dismiss()
        }

        val installedSpanCount = if (isLandscape) 2 else 1
        binding.listInstalledAmiibo.layoutManager = androidx.recyclerview.widget.GridLayoutManager(requireContext(), installedSpanCount)
        binding.listInstalledAmiibo.adapter = InstalledAmiiboAdapter()
    }

    private fun updateActiveAmiiboStatus() {
        if (!isEmulating) {
            binding.cardActiveAmiibo.isVisible = false
            return
        }
        val state = NativeLibrary.getVirtualAmiiboState()
        // InputCommon::VirtualAmiibo::State: 0=Disabled, 1=Initialized, 2=WaitingForAmiibo, 3=TagNearby
        val hasActiveAmiibo = (state == 3) && AmiiboHelper.activeAmiiboName != null
        if (hasActiveAmiibo) {
            binding.cardActiveAmiibo.isVisible = true
            val name = AmiiboHelper.activeAmiiboName ?: getString(R.string.amiibo_nfc_tag)
            val cleanName = name.replace(Regex("[\\uD83C-\\uDBFF\\uDC00-\\uDFFF]+|[\\u2600-\\u27BF]|[\\u2300-\\u23FF]|[\\u2B50]|[\\u2705]|[\\u2702]|[\\u26A1]|[\\uFE0F]"), "").trim()
            binding.textActiveAmiiboStatus.text = getString(R.string.amiibo_active_status_fmt, cleanName)
        } else {
            binding.cardActiveAmiibo.isVisible = false
        }
    }

    private fun loadDatabase(forceRefresh: Boolean) {
        binding.textEmptyAmiibo.isVisible = false
        binding.progressLoading.isVisible = allAmiibos.isEmpty()

        lifecycleScope.launch {
            val localList = AmiiboHelper.getCachedOrBundledAmiiboDatabase()
            if (!isAdded || _binding == null) return@launch

            if (localList.isNotEmpty()) {
                allAmiibos = if (gameTitle.isNotBlank()) {
                    AmiiboHelper.getAmiibosForGame(localList, titleId, gameTitle)
                } else {
                    localList
                }
                binding.progressLoading.isVisible = false
                populateSeriesChips()
                applyFilters()
            }

            if (!forceRefresh && localList.isNotEmpty() && !AmiiboHelper.isDatabaseCacheStale()) {
                return@launch
            }

            val result = AmiiboHelper.revalidateAmiiboDatabase(forceRefresh)
            if (!isAdded || _binding == null) return@launch

            binding.progressLoading.isVisible = false
            result.onSuccess { freshList ->
                if (freshList.isNotEmpty()) {
                    allAmiibos = if (gameTitle.isNotBlank()) {
                        AmiiboHelper.getAmiibosForGame(freshList, titleId, gameTitle)
                    } else {
                        freshList
                    }
                    populateSeriesChips()
                    applyFilters()
                }
            }.onFailure {
                if (allAmiibos.isEmpty()) {
                    binding.textEmptyAmiibo.isVisible = true
                }
                if (forceRefresh) {
                    Toast.makeText(
                        requireContext(),
                        getString(R.string.error),
                        Toast.LENGTH_SHORT
                    ).show()
                }
            }
        }
    }

    private fun populateSeriesChips() {
        binding.chipGroupSeries.removeAllViews()

        val seriesSet = allAmiibos.map { it.amiiboSeries }.filter { it.isNotBlank() }.distinct().sorted()
        if (seriesSet.isEmpty()) return

        val allChip = Chip(requireContext()).apply {
            text = getString(R.string.all_series)
            isCheckable = true
            isChecked = selectedSeries.isEmpty()
            setOnClickListener {
                selectedSeries = ""
                applyFilters()
            }
        }
        binding.chipGroupSeries.addView(allChip)

        for (s in seriesSet) {
            val chip = Chip(requireContext()).apply {
                text = s
                isCheckable = true
                isChecked = (selectedSeries == s)
                setOnClickListener {
                    selectedSeries = s
                    applyFilters()
                }
            }
            binding.chipGroupSeries.addView(chip)
        }
    }

    private fun applyFilters() {
        val query = binding.inputSearch.text?.toString()?.trim()?.lowercase() ?: ""
        filteredAmiibos = allAmiibos.filter { entry ->
            val matchesQuery = query.isEmpty() ||
                entry.name.lowercase().contains(query) ||
                entry.character.lowercase().contains(query) ||
                entry.gameSeries.lowercase().contains(query) ||
                entry.fullId.lowercase().contains(query)

            val matchesSeries = selectedSeries.isEmpty() || entry.amiiboSeries == selectedSeries
            matchesQuery && matchesSeries
        }

        totalPages = maxOf(1, Math.ceil(filteredAmiibos.size.toDouble() / pageSize).toInt())
        currentPage = 1
        updatePage()
    }

    private fun updatePage() {
        if (currentPage > totalPages) currentPage = totalPages
        if (currentPage < 1) currentPage = 1

        val startIndex = (currentPage - 1) * pageSize
        val endIndex = minOf(startIndex + pageSize, filteredAmiibos.size)

        displayedAmiibos.clear()
        if (startIndex < filteredAmiibos.size) {
            displayedAmiibos.addAll(filteredAmiibos.subList(startIndex, endIndex))
        }

        binding.textEmptyAmiibo.isVisible = displayedAmiibos.isEmpty()
        val pagePrefix = getString(R.string.page_format, currentPage)
        binding.textStatus.text = "$pagePrefix / $totalPages"
        binding.textPageIndicator.text = "$currentPage"

        binding.buttonFirstPage.isEnabled = currentPage > 1
        binding.buttonPrevPage.isEnabled = currentPage > 1
        binding.buttonNextPage.isEnabled = currentPage < totalPages

        binding.listAmiibo.adapter?.notifyDataSetChanged()
        binding.listAmiibo.scrollToPosition(0)
    }

    override fun onDestroyView() {
        super.onDestroyView()
        _binding = null
    }

    private inner class AmiiboAdapter : RecyclerView.Adapter<AmiiboAdapter.ViewHolder>() {
        private val imageSemaphore = Semaphore(4)

        inner class ViewHolder(val itemBinding: ListItemAmiiboBinding) :
            RecyclerView.ViewHolder(itemBinding.root) {
            var imageJob: Job? = null
        }

        override fun onViewRecycled(holder: ViewHolder) {
            super.onViewRecycled(holder)
            holder.imageJob?.cancel()
            holder.imageJob = null
            holder.itemBinding.imageAmiibo.tag = null
        }

        override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): ViewHolder {
            val itemBinding = ListItemAmiiboBinding.inflate(
                LayoutInflater.from(parent.context),
                parent,
                false
            )
            return ViewHolder(itemBinding)
        }

        override fun onBindViewHolder(holder: ViewHolder, position: Int) {
            val entry = displayedAmiibos[position]
            val b = holder.itemBinding

            b.textAmiiboName.text = entry.name
            b.textAmiiboSeries.text = "${entry.gameSeries} • ${entry.amiiboSeries} (${entry.type})"
            b.textAmiiboId.text = b.root.context.getString(R.string.id_value_fmt, entry.fullId)

            val rewardInfo = AmiiboHelper.getRewardForGame(entry, gameTitle)
            val emojiRegex = Regex("[\\uD83C-\\uDBFF\\uDC00-\\uDFFF]+|[\\u2600-\\u27BF]|[\\u2300-\\u23FF]|[\\u2B50]|[\\u2705]|[\\u2702]|[\\u26A1]|[\\uFE0F]")
            val cleanCategory = rewardInfo.category.replace(emojiRegex, "").trim()
            val cleanTitle = rewardInfo.title.replace(emojiRegex, "").trim()
            b.textAmiiboReward.text = if (cleanCategory.isNotEmpty()) "[$cleanCategory] $cleanTitle" else cleanTitle
            b.textAmiiboReward.isVisible = true

            holder.imageJob?.cancel()
            holder.imageJob = null
            b.imageAmiibo.setImageResource(R.drawable.ic_amiibo)
            if (entry.imageUrl.isNotEmpty()) {
                val imgUrl = entry.imageUrl
                b.imageAmiibo.tag = imgUrl
                holder.imageJob = lifecycleScope.launch {
                    val bitmap = imageSemaphore.withPermit {
                        AmiiboHelper.getAmiiboImage(imgUrl)
                    }
                    if (bitmap != null && b.imageAmiibo.tag == imgUrl) {
                        b.imageAmiibo.setImageBitmap(bitmap)
                    }
                }
            } else {
                b.imageAmiibo.tag = null
            }

            b.buttonSaveBin.setOnClickListener {
                lifecycleScope.launch(Dispatchers.IO) {
                    try {
                        val file = AmiiboHelper.saveAmiiboToStorage(entry)
                        withContext(Dispatchers.Main) {
                            Toast.makeText(
                                requireContext(),
                                getString(R.string.amiibo_saved_format, file.name),
                                Toast.LENGTH_SHORT
                            ).show()
                        }
                    } catch (e: Exception) {
                        withContext(Dispatchers.Main) {
                            Toast.makeText(
                                requireContext(),
                                getString(R.string.storm_error_fmt, e.message ?: ""),
                                Toast.LENGTH_SHORT
                            ).show()
                        }
                    }
                }
            }

            b.buttonInjectAmiibo.setOnClickListener {
                lifecycleScope.launch(Dispatchers.IO) {
                    val success = AmiiboHelper.loadAmiiboDirectly(entry)
                    withContext(Dispatchers.Main) {
                        if (success) {
                            AmiiboHelper.activeAmiiboName = entry.name
                            Toast.makeText(
                                requireContext(),
                                getString(R.string.amiibo_injected_success, entry.name),
                                Toast.LENGTH_SHORT
                            ).show()
                            if (isEmulating) {
                                dismiss()
                            }
                        } else {
                            Toast.makeText(
                                requireContext(),
                                getString(R.string.amiibo_injected_fail),
                                Toast.LENGTH_SHORT
                            ).show()
                        }
                    }
                }
            }

            holder.itemView.setOnClickListener {
                if (entry.switchGames.isNotEmpty()) {
                    EdenMaterialDialog.builder(requireContext())
                        .setTitle(entry.name)
                        .setMessage(entry.switchGames.joinToString("\n\n"))
                        .setPositiveButton(android.R.string.ok, null)
                        .show()
                }
            }
        }

        override fun getItemCount(): Int = displayedAmiibos.size
    }

    private fun switchToCatalogTab() {
        isInstalledView = false
        binding.layoutCatalogContainer.isVisible = true
        binding.layoutInstalledContainer.isVisible = false

        val primaryColor = MaterialColors.getColor(binding.buttonTabCatalog, com.google.android.material.R.attr.colorPrimary)
        val onPrimaryColor = MaterialColors.getColor(binding.buttonTabCatalog, com.google.android.material.R.attr.colorOnPrimary)
        val onSurfaceVariant = MaterialColors.getColor(binding.buttonTabCatalog, com.google.android.material.R.attr.colorOnSurfaceVariant)
        val outlineColor = MaterialColors.getColor(binding.buttonTabCatalog, com.google.android.material.R.attr.colorOutline)

        binding.buttonTabCatalog.setBackgroundColor(primaryColor)
        binding.buttonTabCatalog.setTextColor(onPrimaryColor)
        binding.buttonTabCatalog.strokeColor = android.content.res.ColorStateList.valueOf(primaryColor)

        binding.buttonTabInstalled.setBackgroundColor(android.graphics.Color.TRANSPARENT)
        binding.buttonTabInstalled.setTextColor(onSurfaceVariant)
        binding.buttonTabInstalled.strokeColor = android.content.res.ColorStateList.valueOf(outlineColor)
    }

    private fun switchToInstalledTab() {
        isInstalledView = true
        binding.layoutCatalogContainer.isVisible = false
        binding.layoutInstalledContainer.isVisible = true

        val primaryColor = MaterialColors.getColor(binding.buttonTabInstalled, com.google.android.material.R.attr.colorPrimary)
        val onPrimaryColor = MaterialColors.getColor(binding.buttonTabInstalled, com.google.android.material.R.attr.colorOnPrimary)
        val onSurfaceVariant = MaterialColors.getColor(binding.buttonTabInstalled, com.google.android.material.R.attr.colorOnSurfaceVariant)
        val outlineColor = MaterialColors.getColor(binding.buttonTabInstalled, com.google.android.material.R.attr.colorOutline)

        binding.buttonTabInstalled.setBackgroundColor(primaryColor)
        binding.buttonTabInstalled.setTextColor(onPrimaryColor)
        binding.buttonTabInstalled.strokeColor = android.content.res.ColorStateList.valueOf(primaryColor)

        binding.buttonTabCatalog.setBackgroundColor(android.graphics.Color.TRANSPARENT)
        binding.buttonTabCatalog.setTextColor(onSurfaceVariant)
        binding.buttonTabCatalog.strokeColor = android.content.res.ColorStateList.valueOf(outlineColor)

        loadInstalledAmiibos()
    }

    private fun loadInstalledAmiibos() {
        lifecycleScope.launch {
            val list = withContext(Dispatchers.IO) {
                val amiiboDir = File(DirectoryInitialization.userDirectory, "amiibo")
                if (!amiiboDir.exists() || !amiiboDir.isDirectory) {
                    emptyList()
                } else {
                    val files = amiiboDir.listFiles { file ->
                        file.isFile && file.name.endsWith(".bin", ignoreCase = true)
                    } ?: emptyArray()
                    files.sortedBy { it.name.lowercase() }.map { file ->
                        InstalledAmiibo(
                            file = file,
                            name = file.nameWithoutExtension,
                            sizeBytes = file.length()
                        )
                    }
                }
            }

            installedAmiiboList.clear()
            installedAmiiboList.addAll(list)

            binding.listInstalledAmiibo.adapter?.notifyDataSetChanged()
            binding.textEmptyInstalled.isVisible = installedAmiiboList.isEmpty()
            val count = installedAmiiboList.size
            binding.textInstalledStatus.text = getString(R.string.amiibo_installed_count_fmt, count)
        }
    }

    private inner class InstalledAmiiboAdapter : RecyclerView.Adapter<InstalledAmiiboAdapter.ViewHolder>() {

        inner class ViewHolder(val itemBinding: ListItemInstalledAmiiboBinding) :
            RecyclerView.ViewHolder(itemBinding.root)

        override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): ViewHolder {
            val itemBinding = ListItemInstalledAmiiboBinding.inflate(
                LayoutInflater.from(parent.context),
                parent,
                false
            )
            return ViewHolder(itemBinding)
        }

        override fun onBindViewHolder(holder: ViewHolder, position: Int) {
            val item = installedAmiiboList[position]
            val b = holder.itemBinding

            b.textInstalledAmiiboName.text = item.name
            b.textInstalledAmiiboInfo.text = b.root.context.getString(
                R.string.amiibo_ntag215_size_fmt,
                item.sizeBytes,
                b.root.context.getString(R.string.unit_b)
            )

            b.buttonInjectInstalled.setOnClickListener {
                lifecycleScope.launch(Dispatchers.IO) {
                    val success = try {
                        val bytes = item.file.readBytes()
                        NativeLibrary.loadAmiibo(bytes) == 0
                    } catch (_: Exception) {
                        false
                    }
                    withContext(Dispatchers.Main) {
                        if (success) {
                            AmiiboHelper.activeAmiiboName = item.name
                            Toast.makeText(
                                requireContext(),
                                getString(R.string.amiibo_injected_success, item.name),
                                Toast.LENGTH_SHORT
                            ).show()
                            if (isEmulating) {
                                dismiss()
                            } else {
                                updateActiveAmiiboStatus()
                            }
                        } else {
                            Toast.makeText(
                                requireContext(),
                                getString(R.string.amiibo_injected_fail),
                                Toast.LENGTH_SHORT
                            ).show()
                        }
                    }
                }
            }

            b.buttonDeleteInstalled.setOnClickListener {
                EdenMaterialDialog.builder(requireContext())
                    .setTitle(R.string.delete)
                    .setMessage(item.file.name)
                    .setPositiveButton(R.string.delete) { _, _ ->
                        try {
                            item.file.delete()
                        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[AmiiboDialogFragment] ${err.message ?: "error"}") }
                        loadInstalledAmiibos()
                    }
                    .setNegativeButton(android.R.string.cancel, null)
                    .show()
            }

            holder.itemView.setOnClickListener {
                b.buttonInjectInstalled.performClick()
            }
        }

        override fun getItemCount(): Int = installedAmiiboList.size
    }
}
