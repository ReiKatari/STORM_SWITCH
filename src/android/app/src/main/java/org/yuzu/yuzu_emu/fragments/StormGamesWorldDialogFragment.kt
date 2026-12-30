// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import org.yuzu.yuzu_emu.utils.EdenMaterialDialog
import org.yuzu.yuzu_emu.YuzuApplication

import android.app.Dialog
import android.content.Context
import android.content.DialogInterface
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.os.Environment
import android.text.Editable
import android.text.TextWatcher
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.core.view.isVisible
import androidx.documentfile.provider.DocumentFile
import androidx.fragment.app.DialogFragment
import androidx.fragment.app.activityViewModels
import androidx.fragment.app.viewModels
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import androidx.preference.PreferenceManager
import androidx.recyclerview.widget.DiffUtil
import androidx.recyclerview.widget.LinearLayoutManager
import androidx.recyclerview.widget.ListAdapter
import androidx.recyclerview.widget.RecyclerView
import coil.load
import org.yuzu.yuzu_emu.model.GameDir
import kotlinx.coroutines.flow.collectLatest
import org.yuzu.yuzu_emu.services.StormDownloadManager
import org.yuzu.yuzu_emu.services.StormDownloadProgress
import org.yuzu.yuzu_emu.services.StormDownloadStatus
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import okhttp3.Call
import okhttp3.ConnectionPool
import okhttp3.Dispatcher
import okhttp3.OkHttpClient
import okhttp3.Protocol
import okhttp3.Request
import org.json.JSONArray
import org.json.JSONObject
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.databinding.DialogStormGamesWorldBinding
import org.yuzu.yuzu_emu.databinding.DialogStormWorldDlcListBinding
import org.yuzu.yuzu_emu.databinding.ListItemStormWorldDlcBinding
import org.yuzu.yuzu_emu.databinding.ListItemStormWorldGameBinding
import org.yuzu.yuzu_emu.model.GamesViewModel
import org.yuzu.yuzu_emu.utils.FileUtil
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.NativeConfig
import org.yuzu.yuzu_emu.utils.StormDesignEngine
import org.yuzu.yuzu_emu.utils.ThemeHelper
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.File
import java.io.FileOutputStream
import java.io.InputStream
import java.io.OutputStream
import java.util.Locale
import java.util.concurrent.TimeUnit

class StormGamesWorldDialogFragment : DialogFragment() {

    private var _binding: DialogStormGamesWorldBinding? = null
    private val binding get() = _binding!!

    private val gamesViewModel: GamesViewModel by activityViewModels()

    private val selectDownloadDirLauncher =
        registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
            if (uri == null) return@registerForActivityResult
            val ctx = context ?: return@registerForActivityResult
            try {
                val takeFlags = Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                ctx.contentResolver.takePersistableUriPermission(uri, takeFlags)
            } catch (e: Exception) {
                Log.error("[StormGamesWorld] takePersistableUriPermission error: ${e.message}")
            }

            val prefs = PreferenceManager.getDefaultSharedPreferences(ctx)
            prefs.edit().putString(StormDownloadManager.PREF_CUSTOM_DOWNLOAD_DIR, uri.toString()).apply()

            val uriStr = uri.toString()
            val existing = NativeConfig.getGameDirs()
            if (existing.none { it.uriString == uriStr }) {
                NativeConfig.addGameDir(GameDir(uriStr, true))
            }

            val friendlyName = (if (uri.scheme == "content") runCatching { DocumentFile.fromTreeUri(ctx, uri)?.name }.getOrNull() else uri.path) ?: uri.lastPathSegment ?: ctx.getString(R.string.storm_world_folder_default_name)
            binding.detailSaveFolder.text = ctx.getString(R.string.storm_world_folder_label_fmt, friendlyName)
            Toast.makeText(ctx, ctx.getString(R.string.storm_world_toast_download_folder_fmt, friendlyName), Toast.LENGTH_SHORT).show()
        }

    enum class PlatformFilter {
        ALL,
        SWITCH_1,
        SWITCH_2
    }

    enum class SortMode(val titleRes: Int, val shortLabelRes: Int) {
        TITLE_ASC(R.string.sort_by_title_asc, R.string.storm_world_sort_az_short),
        TITLE_DESC(R.string.sort_by_title_desc, R.string.storm_world_sort_za_short),
        SWITCH2_FIRST(R.string.storm_world_sort_by_sw2, R.string.storm_world_sort_sw2_short),
        SIZE_DESC(R.string.sort_by_size_desc, R.string.storm_world_sort_size_desc_short),
        SIZE_ASC(R.string.sort_by_size_asc, R.string.storm_world_sort_size_asc_short),
        RECOMMENDED(R.string.sort_by_addons_mods, R.string.storm_world_sort_dlc_mods_short);

        fun getLabel(context: Context): String {
            return context.getString(shortLabelRes)
        }
    }

    enum class LanguageFilter {
        ALL,
        RUS,
        ENG,
        MULTI,
        INSTALLED,
        DLC_OR_MODS
    }

    enum class FormatFilter {
        ALL,
        NSP,
        NSZ,
        XCI,
        XCZ
    }

    private val viewModel: StormGamesWorldViewModel by viewModels()
    private var coverLoader: StormWorldCoverLoader? = null
    private var gamesAdapter: GamesAdapter? = null

    private fun refreshGamesAdapter() {
        val adapter = gamesAdapter ?: return
        val activeDlGame = StormDownloadManager.getCurrentGame()
        val isActiveDownloading = StormDownloadManager.isDownloading()
        val sel = selectedGame
        val rows = pagedGames.map { item ->
            val isDownloadingThis = isActiveDownloading &&
                activeDlGame?.id == item.id &&
                activeDlGame.extensionClean == item.extensionClean
            val qPos = StormDownloadManager.queuePosition(item)
            val isSelected = sel?.id == item.id && sel.realExtension == item.realExtension
            GameRowUiModel(
                item = item,
                isDownloaded = item.isDownloaded,
                isDownloading = isDownloadingThis,
                queuePos = qPos,
                isSelected = isSelected,
                extension = item.extensionClean
            )
        }
        adapter.submitList(rows)
    }

    private val allGames get() = viewModel.allGames
    private val filteredAndSortedGames get() = viewModel.filteredAndSortedGames
    private val pagedGames get() = viewModel.pagedGames
    private var currentSortMode: SortMode
        get() = viewModel.currentSortMode
        set(value) { viewModel.currentSortMode = value }
    private var selectedPlatformFilter: PlatformFilter
        get() = viewModel.selectedPlatformFilter
        set(value) { viewModel.selectedPlatformFilter = value }
    private var selectedLanguageFilter: LanguageFilter
        get() = viewModel.selectedLanguageFilter
        set(value) { viewModel.selectedLanguageFilter = value }
    private var selectedFormatFilter: FormatFilter
        get() = viewModel.selectedFormatFilter
        set(value) { viewModel.selectedFormatFilter = value }
    private var currentPage: Int
        get() = viewModel.currentPage
        set(value) { viewModel.currentPage = value }
    private val pageSize get() = viewModel.pageSize
    private var selectedGame: StormWorldGameItem?
        get() = viewModel.selectedGame
        set(value) { viewModel.selectedGame = value }

    private val httpClient get() = StormWorldCatalogRepository.sharedHttpClient

    private fun loadCoverForGame(item: StormWorldGameItem, imageView: android.widget.ImageView) {
        coverLoader?.loadCoverForGame(item, imageView)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setStyle(STYLE_NORMAL, ThemeHelper.getSelectedStaticThemeColor())
    }

    override fun onStart() {
        super.onStart()
        dialog?.let { dlg ->
            dlg.window?.let { window ->
                window.setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
                window.setBackgroundDrawableResource(android.R.color.transparent)
                ThemeHelper.applySystemBarsTheme(window, requireContext())
            }
            StormDesignEngine.applyToDialog(dlg, requireContext())
        }
        dialog?.setOnKeyListener { _, keyCode, event ->
            if (keyCode == android.view.KeyEvent.KEYCODE_ESCAPE && event.action == android.view.KeyEvent.ACTION_UP) {
                dismissAllowingStateLoss()
                true
            } else {
                false
            }
        }
    }

    override fun onConfigurationChanged(newConfig: android.content.res.Configuration) {
        super.onConfigurationChanged(newConfig)
        dialog?.let { dlg ->
            dlg.window?.let { window ->
                window.setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
                window.setBackgroundDrawableResource(android.R.color.transparent)
                ThemeHelper.applySystemBarsTheme(window, requireContext())
            }
            StormDesignEngine.applyToDialog(dlg, requireContext())
        }
        updateLandscapeLayout(newConfig.orientation == android.content.res.Configuration.ORIENTATION_LANDSCAPE)
    }

    override fun onDismiss(dialog: DialogInterface) {
        super.onDismiss(dialog)
        activity?.let { ThemeHelper.applySystemBarsTheme(it.window, it) }
    }

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        _binding = DialogStormGamesWorldBinding.inflate(inflater, container, false)
        return binding.root
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        super.onViewCreated(view, savedInstanceState)
        coverLoader?.cancelAll()
        coverLoader = StormWorldCoverLoader(viewLifecycleOwner.lifecycleScope) { gamesViewModel.games.value }
        StormDesignEngine.applyToViewTree(view, requireContext())
        updateLandscapeLayout(resources.configuration.orientation == android.content.res.Configuration.ORIENTATION_LANDSCAPE)

        androidx.core.view.ViewCompat.setOnApplyWindowInsetsListener(binding.root) { _, insets ->
            val currentBinding = _binding ?: return@setOnApplyWindowInsetsListener insets
            val systemBars = insets.getInsets(
                androidx.core.view.WindowInsetsCompat.Type.systemBars() or
                androidx.core.view.WindowInsetsCompat.Type.displayCutout()
            )
            currentBinding.topBar.setPadding(
                currentBinding.topBar.paddingLeft,
                systemBars.top,
                currentBinding.topBar.paddingRight,
                currentBinding.topBar.paddingBottom
            )
            val isLandscape = isAdded && resources.configuration.orientation == android.content.res.Configuration.ORIENTATION_LANDSCAPE
            if (isLandscape) {
                currentBinding.root.setPadding(systemBars.left, 0, systemBars.right, systemBars.bottom)
            } else {
                currentBinding.root.setPadding(0, 0, 0, systemBars.bottom)
            }
            insets
        }
        binding.root.requestApplyInsets()

        binding.recyclerGames.layoutManager = LinearLayoutManager(requireContext())
        gamesAdapter = GamesAdapter().also { binding.recyclerGames.adapter = it }

        binding.btnClose.setOnClickListener {
            if (StormDownloadManager.isDownloading()) {
                Toast.makeText(requireContext(), getString(R.string.storm_world_toast_bg_download), Toast.LENGTH_SHORT).show()
            }
            dismiss()
        }

        binding.btnRefresh.setOnClickListener {
            fetchCatalog(forceRefresh = true)
        }

        viewLifecycleOwner.lifecycleScope.launch {
            viewLifecycleOwner.repeatOnLifecycle(androidx.lifecycle.Lifecycle.State.STARTED) {
                gamesViewModel.games.collectLatest {
                    if (allGames.isNotEmpty()) {
                        context?.let { ctx -> scheduleDownloadedStatusCheck(ctx) }
                    }
                }
            }
        }

        binding.editSearch.addTextChangedListener(object : TextWatcher {
            override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) {}
            override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) {
                filterGames(s?.toString().orEmpty())
            }
            override fun afterTextChanged(s: Editable?) {}
        })

        val platMappings = listOfNotNull(
            binding.btnPlatformAll?.let { it to PlatformFilter.ALL },
            binding.btnPlatformSw1?.let { it to PlatformFilter.SWITCH_1 },
            binding.btnPlatformSw2?.let { it to PlatformFilter.SWITCH_2 }
        )
        for ((btn, pFilter) in platMappings) {
            btn.setOnClickListener {
                if (selectedPlatformFilter != pFilter) {
                    selectedPlatformFilter = pFilter
                    updatePlatformTabsUi()
                    filterGames(binding.editSearch.text?.toString().orEmpty())
                    binding.recyclerGames.scrollToPosition(0)
                }
            }
        }
        updatePlatformTabsUi()

        viewLifecycleOwner.lifecycleScope.launch {
            viewLifecycleOwner.repeatOnLifecycle(androidx.lifecycle.Lifecycle.State.STARTED) {
                StormDownloadManager.queueVersion.collect {
                    if (_binding != null) {
                        refreshGamesAdapter()
                        updateDownloadUi(StormDownloadManager.state.value)
                    }
                }
            }
        }

        val chipMappings = listOfNotNull(
            binding.chipLangAll?.let { it to LanguageFilter.ALL },
            binding.chipLangRus?.let { it to LanguageFilter.RUS },
            binding.chipLangEng?.let { it to LanguageFilter.ENG },
            binding.chipLangMulti?.let { it to LanguageFilter.MULTI },
            binding.chipLangInstalled?.let { it to LanguageFilter.INSTALLED },
            binding.chipWithDlc?.let { it to LanguageFilter.DLC_OR_MODS }
        )
        for ((chip, filter) in chipMappings) {
            chip.setOnClickListener {
                if (selectedLanguageFilter != filter) {
                    selectedLanguageFilter = filter
                    updateLanguageChipsUi()
                    filterGames(binding.editSearch.text?.toString().orEmpty())
                    binding.recyclerGames.scrollToPosition(0)
                }
            }
        }
        updateLanguageChipsUi()

        val formatChipMappings = listOfNotNull(
            binding.chipExtAll?.let { it to FormatFilter.ALL },
            binding.chipExtNsp?.let { it to FormatFilter.NSP },
            binding.chipExtNsz?.let { it to FormatFilter.NSZ },
            binding.chipExtXci?.let { it to FormatFilter.XCI },
            binding.chipExtXcz?.let { it to FormatFilter.XCZ }
        )
        for ((chip, filter) in formatChipMappings) {
            chip.setOnClickListener {
                if (selectedFormatFilter != filter) {
                    selectedFormatFilter = filter
                } else if (filter != FormatFilter.ALL) {
                    selectedFormatFilter = FormatFilter.ALL
                }
                updateFormatChipsUi()
                filterGames(binding.editSearch.text?.toString().orEmpty())
                binding.recyclerGames.scrollToPosition(0)
            }
        }
        updateFormatChipsUi()

        binding.btnStartDownload.setOnClickListener {
            val game = selectedGame ?: return@setOnClickListener
            StormDownloadManager.startDownload(requireContext(), game)
        }

        binding.btnPauseDownload.setOnClickListener {
            StormDownloadManager.togglePause(requireContext())
        }

        binding.btnCancelDownload.setOnClickListener {
            StormDownloadManager.cancelDownload(requireContext())
        }

        binding.btnPagePrev.setOnClickListener {
            if (currentPage > 1) {
                currentPage--
                applySortAndPagination(resetPage = false)
                binding.recyclerGames.scrollToPosition(0)
            }
        }

        binding.btnPageNext.setOnClickListener {
            val totalItems = filteredAndSortedGames.size
            val totalPages = if (totalItems > 0) ((totalItems - 1) / pageSize) + 1 else 1
            if (currentPage < totalPages) {
                currentPage++
                applySortAndPagination(resetPage = false)
                binding.recyclerGames.scrollToPosition(0)
            }
        }

        binding.btnSortCatalog.setOnClickListener {
            val sortOptions = arrayOf(
                getString(R.string.sort_by_title_asc),
                getString(R.string.sort_by_title_desc),
                getString(R.string.storm_world_sort_by_sw2),
                getString(R.string.sort_by_size_desc),
                getString(R.string.sort_by_size_asc),
                getString(R.string.sort_by_addons_mods)
            )
            val selectedIndex = when (currentSortMode) {
                SortMode.TITLE_ASC -> 0
                SortMode.TITLE_DESC -> 1
                SortMode.SWITCH2_FIRST -> 2
                SortMode.SIZE_DESC -> 3
                SortMode.SIZE_ASC -> 4
                SortMode.RECOMMENDED -> 5
            }
            val themeContext = androidx.appcompat.view.ContextThemeWrapper(
                requireContext(),
                ThemeHelper.getSelectedStaticThemeColor()
            )
            EdenMaterialDialog.builder(themeContext)
                .setTitle(R.string.sort_games_title)
                .setSingleChoiceItems(sortOptions, selectedIndex) { dialog: android.content.DialogInterface, which: Int ->
                    currentSortMode = when (which) {
                        0 -> SortMode.TITLE_ASC
                        1 -> SortMode.TITLE_DESC
                        2 -> SortMode.SWITCH2_FIRST
                        3 -> SortMode.SIZE_DESC
                        4 -> SortMode.SIZE_ASC
                        5 -> SortMode.RECOMMENDED
                        else -> SortMode.TITLE_ASC
                    }
                    applySortAndPagination(resetPage = true)
                    binding.recyclerGames.scrollToPosition(0)
                    binding.btnSortCatalog.text = currentSortMode.getLabel(requireContext())
                    dialog.dismiss()
                }
                .setNegativeButton(R.string.close, null)
                .show()
        }

        viewLifecycleOwner.lifecycleScope.launch {
            StormDownloadManager.state.collectLatest { progress ->
                updateDownloadUi(progress)
            }
        }

        val appCtx = context?.applicationContext
        viewLifecycleOwner.lifecycleScope.launch(Dispatchers.IO) {
            val cached = if (appCtx != null) getCachedCatalog(appCtx) else emptyList()
            if (cached.isNotEmpty() && appCtx != null) {
                // Synchronous 0 ms downloaded status prefill from warm memory/disk index
                val warmIndex = cachedInstalledLibraryIndex ?: loadDiskInstalledLibraryIndex(appCtx)
                if (warmIndex != null && warmIndex.allFiles.isNotEmpty()) {
                    applyDownloadedStatus(cached, warmIndex)
                }
            }
            withContext(Dispatchers.Main) {
                if (_binding != null && cached.isNotEmpty()) {
                    synchronized(allGames) {
                        allGames.clear()
                        allGames.addAll(cached)
                    }
                    filterGames(binding.editSearch.text?.toString().orEmpty())
                    binding.textCatalogStatus.text = getString(R.string.storm_world_status_available_fmt, allGames.size)
                    binding.progressLoading.isVisible = false

                    if (appCtx != null) {
                        scheduleDownloadedStatusCheck(appCtx)
                    }
                }
            }
        }

        fetchCatalog()
    }

    private var downloadCheckJob: kotlinx.coroutines.Job? = null

    private fun scheduleDownloadedStatusCheck(ctx: Context) {
        downloadCheckJob?.cancel()
        val snapshot = synchronized(allGames) { allGames.toList() }
        downloadCheckJob = viewLifecycleOwner.lifecycleScope.launch(Dispatchers.IO) {
            val freshIndex = buildInstalledLibraryIndex(ctx)
            cachedInstalledLibraryIndex = freshIndex
            saveDiskInstalledLibraryIndex(ctx, freshIndex)
            applyDownloadedStatus(snapshot, freshIndex)
            withContext(Dispatchers.Main) {
                if (_binding != null) {
                    refreshGamesAdapter()
                }
            }
        }
    }

    private fun fetchCatalog(forceRefresh: Boolean = false) {
        val appCtx = context?.applicationContext ?: return
        if (allGames.isEmpty() || forceRefresh) {
            binding.progressLoading.isVisible = true
            binding.textCatalogStatus.text = getString(R.string.storm_world_status_syncing)
        }
        binding.textEmpty.isVisible = false
        binding.btnRefresh.isEnabled = false

        lifecycleScope.launch(Dispatchers.IO) {
            try {
                val freshGames = syncCatalogInBackground(appCtx, forceRefresh)

                withContext(Dispatchers.Main) {
                    if (_binding == null) return@withContext
                    synchronized(allGames) {
                        allGames.clear()
                        allGames.addAll(freshGames)
                    }
                    updatePlatformTabsUi()
                    filterGames(binding.editSearch.text?.toString().orEmpty())
                    binding.progressLoading.isVisible = false
                    binding.btnRefresh.isEnabled = true
                    val sw2Cnt = allGames.count { it.isSwitch2 }
                    val sw1Cnt = allGames.size - sw2Cnt
                    binding.textCatalogStatus.text = getString(
                        R.string.storm_world_status_platforms_fmt,
                        getString(R.string.storm_world_status_available_fmt, allGames.size),
                        sw1Cnt,
                        sw2Cnt
                    )
                    if (allGames.isEmpty()) {
                        binding.textEmpty.isVisible = true
                        binding.textEmpty.text = getString(R.string.storm_world_empty_cloud)
                    }
                }

                scheduleDownloadedStatusCheck(appCtx)
            } catch (e: kotlinx.coroutines.CancellationException) {
                throw e
            } catch (e: Exception) {
                Log.warning("[StormGamesWorld] Catalog fetch error: ${e.message}")
                withContext(Dispatchers.Main) {
                    if (_binding == null) return@withContext
                    binding.progressLoading.isVisible = false
                    binding.btnRefresh.isEnabled = true
                    if (allGames.isEmpty()) {
                        binding.textEmpty.isVisible = true
                        binding.textEmpty.text = getString(R.string.storm_world_error_connection_fmt, e.localizedMessage ?: getString(R.string.storm_world_error_network_default))
                        context?.let { c ->
                            Toast.makeText(c, c.getString(R.string.storm_world_toast_catalog_failed), Toast.LENGTH_SHORT).show()
                        }
                    }
                }
            }
        }
    }

    private fun checkDownloadedStatus(games: List<StormWorldGameItem>, ctx: Context) {
        val index = cachedInstalledLibraryIndex ?: loadDiskInstalledLibraryIndex(ctx) ?: buildInstalledLibraryIndex(ctx)
        applyDownloadedStatus(games, index)
    }

    private fun matchesLanguage(g: StormWorldGameItem, filter: LanguageFilter): Boolean =
        viewModel.matchesLanguage(g, filter)

    private fun updateLanguageChipsUi() {
        val binding = _binding ?: return
        val ctx = context ?: return

        val primaryColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorPrimary)
        val onPrimaryColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorOnPrimary)
        val surfaceVariantColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorSurfaceVariant)
        val onSurfaceColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorOnSurface)
        val outlineColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorOutline)

        val chips = listOfNotNull(
            binding.chipLangAll?.let { it to LanguageFilter.ALL },
            binding.chipLangRus?.let { it to LanguageFilter.RUS },
            binding.chipLangEng?.let { it to LanguageFilter.ENG },
            binding.chipLangMulti?.let { it to LanguageFilter.MULTI },
            binding.chipLangInstalled?.let { it to LanguageFilter.INSTALLED },
            binding.chipWithDlc?.let { it to LanguageFilter.DLC_OR_MODS }
        )

        val density = resources.displayMetrics.density
        for ((chip, filter) in chips) {
            val isSelected = (filter == selectedLanguageFilter)
            if (isSelected) {
                chip.backgroundTintList = android.content.res.ColorStateList.valueOf(primaryColor)
                chip.setTextColor(onPrimaryColor)
                chip.strokeColor = android.content.res.ColorStateList.valueOf(primaryColor)
                chip.strokeWidth = (1.5f * density).toInt()
            } else {
                chip.backgroundTintList = android.content.res.ColorStateList.valueOf(surfaceVariantColor)
                chip.setTextColor(onSurfaceColor)
                chip.strokeColor = android.content.res.ColorStateList.valueOf(outlineColor)
                chip.strokeWidth = (1f * density).toInt()
            }
        }
    }

    private fun updatePlatformTabsUi() {
        val binding = _binding ?: return
        val ctx = context ?: return
        val totalCnt = allGames.size
        val sw2Cnt = allGames.count { it.isSwitch2 }
        val sw1Cnt = totalCnt - sw2Cnt

        binding.btnPlatformAll?.text = ctx.getString(R.string.storm_world_platform_all_fmt, totalCnt)
        binding.btnPlatformSw1?.text = ctx.getString(R.string.storm_world_platform_sw1_fmt, sw1Cnt)
        binding.btnPlatformSw2?.text = ctx.getString(R.string.storm_world_platform_sw2_fmt, sw2Cnt)

        val primaryColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorPrimary)
        val onPrimaryColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorOnPrimary)
        val surfaceVariantColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorSurfaceVariant)
        val onSurfaceColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorOnSurface)
        val outlineColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorOutline)
        val sw2Red = 0xFFE60012.toInt()
        val sw2RedTint = 0x33E60012
        val sw2RedText = 0xFFFF4D5E.toInt()
        val density = resources.displayMetrics.density

        val btns = listOfNotNull(
            binding.btnPlatformAll?.let { it to PlatformFilter.ALL },
            binding.btnPlatformSw1?.let { it to PlatformFilter.SWITCH_1 },
            binding.btnPlatformSw2?.let { it to PlatformFilter.SWITCH_2 }
        )
        for ((btn, pFilter) in btns) {
            val isSel = (pFilter == selectedPlatformFilter)
            if (pFilter == PlatformFilter.SWITCH_2) {
                if (isSel) {
                    btn.backgroundTintList = android.content.res.ColorStateList.valueOf(sw2RedTint)
                    btn.setTextColor(sw2RedText)
                    btn.strokeColor = android.content.res.ColorStateList.valueOf(sw2Red)
                    btn.strokeWidth = (1.5f * density).toInt()
                } else {
                    btn.backgroundTintList = android.content.res.ColorStateList.valueOf(surfaceVariantColor)
                    btn.setTextColor(sw2RedText)
                    btn.strokeColor = android.content.res.ColorStateList.valueOf(0x66E60012)
                    btn.strokeWidth = (1f * density).toInt()
                }
            } else if (isSel) {
                btn.backgroundTintList = android.content.res.ColorStateList.valueOf(primaryColor)
                btn.setTextColor(onPrimaryColor)
                btn.strokeColor = android.content.res.ColorStateList.valueOf(primaryColor)
                btn.strokeWidth = (1.5f * density).toInt()
            } else {
                btn.backgroundTintList = android.content.res.ColorStateList.valueOf(surfaceVariantColor)
                btn.setTextColor(onSurfaceColor)
                btn.strokeColor = android.content.res.ColorStateList.valueOf(outlineColor)
                btn.strokeWidth = (1f * density).toInt()
            }
        }
    }

    private fun updateFormatChipsUi() {
        val binding = _binding ?: return
        val ctx = context ?: return

        val primaryColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorPrimary)
        val onPrimaryColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorOnPrimary)
        val surfaceVariantColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorSurfaceVariant)
        val onSurfaceColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorOnSurface)
        val outlineColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorOutline)

        val chips = listOfNotNull(
            binding.chipExtAll?.let { it to FormatFilter.ALL },
            binding.chipExtNsp?.let { it to FormatFilter.NSP },
            binding.chipExtNsz?.let { it to FormatFilter.NSZ },
            binding.chipExtXci?.let { it to FormatFilter.XCI },
            binding.chipExtXcz?.let { it to FormatFilter.XCZ }
        )

        val density = resources.displayMetrics.density
        for ((chip, filter) in chips) {
            val isSelected = (filter == selectedFormatFilter)
            if (isSelected) {
                chip.backgroundTintList = android.content.res.ColorStateList.valueOf(primaryColor)
                chip.setTextColor(onPrimaryColor)
                chip.strokeColor = android.content.res.ColorStateList.valueOf(primaryColor)
                chip.strokeWidth = (1.5f * density).toInt()
            } else {
                chip.backgroundTintList = android.content.res.ColorStateList.valueOf(surfaceVariantColor)
                chip.setTextColor(onSurfaceColor)
                chip.strokeColor = android.content.res.ColorStateList.valueOf(outlineColor)
                chip.strokeWidth = (1f * density).toInt()
            }
        }
    }

    private fun matchesFormat(game: StormWorldGameItem, filter: FormatFilter): Boolean =
        viewModel.matchesFormat(game, filter)

    private fun filterGames(query: String) {
        updatePlatformTabsUi()
        viewModel.filterGames(query)
        applySortAndPagination(resetPage = true)
    }

    private fun applySortAndPagination(resetPage: Boolean = false) {
        val (totalPages, totalItems) = viewModel.applySortAndPagination(resetPage)
        val currentBinding = _binding ?: return
        refreshGamesAdapter()
        currentBinding.textEmpty.isVisible = totalItems == 0
        updatePaginationUI(totalPages, totalItems)
    }

    private fun updatePaginationUI(totalPages: Int, totalItems: Int) {
        val binding = _binding ?: return
        binding.btnSortCatalog.text = currentSortMode.getLabel(binding.root.context)
        binding.textPaginationInfo.text = getString(R.string.storm_world_pagination_fmt, currentPage, totalPages, totalItems)

        binding.btnPagePrev.isEnabled = currentPage > 1
        binding.btnPagePrev.alpha = if (currentPage > 1) 1.0f else 0.4f

        binding.btnPageNext.isEnabled = currentPage < totalPages
        binding.btnPageNext.alpha = if (currentPage < totalPages) 1.0f else 0.4f

        binding.layoutPageButtons.removeAllViews()
        if (totalPages <= 1) {
            binding.scrollPageNumbers.isVisible = false
            return
        }
        binding.scrollPageNumbers.isVisible = true

        val density = resources.displayMetrics.density
        val btnSize = (30 * density).toInt()
        val margin = (2 * density).toInt()

        val pagesToShow = linkedSetOf<Int>()
        pagesToShow.add(1)
        pagesToShow.add(totalPages)
        for (i in (currentPage - 2)..(currentPage + 2)) {
            if (i in 1..totalPages) {
                pagesToShow.add(i)
            }
        }
        val sortedPages = pagesToShow.sorted()

        val ctx = context ?: return
        val primaryColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorPrimary)
        val onPrimaryColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorOnPrimary)
        val surfaceVariantColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorSurfaceVariant)
        val onSurfaceColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorOnSurface)
        val onSurfaceVariantColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorOnSurfaceVariant)
        val outlineColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorOutline)

        var prev = 0
        for (p in sortedPages) {
            if (prev != 0 && p > prev + 1) {
                val ellipsis = android.widget.TextView(ctx).apply {
                    text = "..."
                    setTextColor(onSurfaceVariantColor)
                    textSize = 11f
                    setPadding(margin * 2, 0, margin * 2, 0)
                }
                binding.layoutPageButtons.addView(ellipsis)
            }
            prev = p

            val btn = com.google.android.material.button.MaterialButton(
                ctx,
                null,
                com.google.android.material.R.attr.materialButtonOutlinedStyle
            ).apply {
                layoutParams = android.widget.LinearLayout.LayoutParams(btnSize, btnSize).apply {
                    setMargins(margin, 0, margin, 0)
                }
                insetTop = 0
                insetBottom = 0
                setPadding(0, 0, 0, 0)
                text = p.toString()
                textSize = 11f
                cornerRadius = (6 * density).toInt()

                if (p == currentPage) {
                    backgroundTintList = android.content.res.ColorStateList.valueOf(primaryColor)
                    setTextColor(onPrimaryColor)
                    strokeColor = android.content.res.ColorStateList.valueOf(primaryColor)
                    strokeWidth = (1.5 * density).toInt()
                    typeface = android.graphics.Typeface.DEFAULT_BOLD
                } else {
                    backgroundTintList = android.content.res.ColorStateList.valueOf(surfaceVariantColor)
                    setTextColor(onSurfaceColor)
                    strokeColor = android.content.res.ColorStateList.valueOf(outlineColor)
                    strokeWidth = (1 * density).toInt()
                    setOnClickListener {
                        currentPage = p
                        applySortAndPagination(resetPage = false)
                        binding.recyclerGames.scrollToPosition(0)
                    }
                }
            }
            binding.layoutPageButtons.addView(btn)
        }
    }

    private fun onGameSelected(game: StormWorldGameItem) {
        val isLandscape = resources.configuration.orientation == android.content.res.Configuration.ORIENTATION_LANDSCAPE
        if (!isLandscape && selectedGame?.id == game.id && binding.cardDetailsPanel.isVisible) {
            binding.cardDetailsPanel.isVisible = false
            selectedGame = null
            return
        }
        selectedGame = game
        binding.cardDetailsPanel.isVisible = true
        if (!isLandscape) {
            val maxPortraitDetailH = (resources.displayMetrics.heightPixels * 0.34f).toInt()
            (binding.cardDetailsPanel.layoutParams as? android.widget.LinearLayout.LayoutParams)?.let { lp ->
                lp.height = maxPortraitDetailH
                binding.cardDetailsPanel.layoutParams = lp
            }
        }

        val dispTitle = if (game.title.isNotBlank()) game.title else game.finalTitle
        binding.detailGameTitle.text = dispTitle
        binding.detailBadgeExtension.text = game.extensionClean
        binding.detailGameVersion.text = game.version.trim().removePrefix("v").removePrefix("V").trim()
        if (game.internalVersion.isNotEmpty()) {
            binding.detailInternalVersion.isVisible = true
            binding.detailInternalVersion.text = game.internalVersion
        } else {
            binding.detailInternalVersion.isVisible = false
        }
        binding.detailGameSize.text = localizeSizeString(game.size)
        val normalizedLangs = StormWorldGameItem.normalizeTextLangs(game.textLangs, game.title, game.finalTitle)
        val langsStr = if (normalizedLangs.isNotEmpty()) normalizedLangs.joinToString(", ") else getString(R.string.lang_multi_short)
        binding.detailGameLangs.text = langsStr
        binding.detailGameId.text = if (game.serialId.isNotEmpty()) getString(R.string.id_value_fmt, game.serialId) else ""
        binding.detailBadgePlatform?.let { badge ->
            if (game.isSwitch2) {
                badge.setText(R.string.platform_nintendo_switch_2)
                badge.backgroundTintList = android.content.res.ColorStateList.valueOf(0x33E60012)
                badge.setTextColor(0xFFFF4D5E.toInt())
            } else {
                badge.setText(R.string.platform_nintendo_switch)
                val pColor = ThemeHelper.getColor(requireContext(), com.google.android.material.R.attr.colorPrimary)
                badge.backgroundTintList = android.content.res.ColorStateList.valueOf(0x2200D2FF)
                badge.setTextColor(pColor)
            }
        }

        if (game.dlcCount > 0) {
            binding.detailGameDlc.isVisible = true
            binding.detailGameDlc.text = getString(R.string.game_badge_dlc_count_fmt, game.dlcCount)
            binding.detailGameDlc.setOnClickListener {
                showDlcDialog(game)
            }
        } else {
            binding.detailGameDlc.isVisible = false
            binding.detailGameDlc.setOnClickListener(null)
        }

        if (game.modCount > 0) {
            binding.detailGameMod.isVisible = true
            binding.detailGameMod.text = getString(R.string.game_badge_mods_catalog_fmt, game.modCount)
        } else {
            binding.detailGameMod.isVisible = false
        }

        binding.detailGameDescription.text = if (game.description.isNotBlank() && game.description != "null") {
            game.description
        } else {
            getString(R.string.storm_world_loading_info)
        }

        loadCoverForGame(game, binding.detailGameCover)

        val targetDir = getTargetDownloadDirectoryDescription()
        binding.detailSaveFolder.text = getString(R.string.storm_world_folder_label_fmt, targetDir)
        binding.detailSaveFolder.setOnClickListener {
            showDownloadDirectoryPicker()
        }

        updateDownloadUi(StormDownloadManager.state.value)

        fetchGameDetails(game)
    }

    private fun fetchGameDetails(game: StormWorldGameItem) {
        lifecycleScope.launch(Dispatchers.IO) {
            try {
                val req = Request.Builder()
                    .url("https://stormgamesworld.ru/api/games?id=${game.rawGameId}")
                    .header("User-Agent", org.yuzu.yuzu_emu.utils.StormNetwork.USER_AGENT)
                    .build()
                val resp = httpClient.newCall(req).execute()
                val body = resp.body?.string().orEmpty()
                val trimmed = body.trim()
                val obj: JSONObject? = if (trimmed.startsWith("[")) {
                    val arr = JSONArray(trimmed)
                    if (arr.length() > 0) arr.optJSONObject(0) else null
                } else if (trimmed.startsWith("{")) {
                    JSONObject(trimmed)
                } else null

                if (obj != null) {
                    val rawDesc = obj.optString("description", "")
                    val safeDesc = if (rawDesc == "null" || rawDesc.isBlank()) "" else rawDesc
                    val bytes = obj.optLong("fileSizeBytes", 0L)

                    game.description = StormWorldGameItem.sanitizeEncoding(safeDesc)
                    if (game.fileSizeBytes == 0L) {
                        game.fileSizeBytes = bytes
                    }

                    val dlcsArr = obj.optJSONArray("dlcs")
                    if (dlcsArr != null) {
                        game.dlcs.clear()
                        for (d in 0 until dlcsArr.length()) {
                            val dObj = dlcsArr.optJSONObject(d) ?: continue
                            val dlcId = dObj.optString("id", "")
                            val rawName = dObj.optString("name", "").trim()
                            val dlcName = StormWorldGameItem.sanitizeEncoding(if (rawName.isNotEmpty()) rawName else getString(R.string.storm_world_dlc_fallback_fmt, d + 1))
                            val dlcDesc = StormWorldGameItem.sanitizeEncoding(dObj.optString("description", ""))
                            game.dlcs.add(StormWorldDlcItem(id = dlcId, name = dlcName, description = dlcDesc))
                        }
                        if (game.dlcs.isNotEmpty()) {
                            game.dlcCount = game.dlcs.size
                        }
                    }

                    val modsArr = obj.optJSONArray("mods")
                    if (modsArr != null && modsArr.length() > 0) {
                        game.modCount = maxOf(game.modCount, modsArr.length())
                    }
                }

                // Check HEAD X-Format & Content-Disposition when extension is not yet verified by server
                var extChanged = false
                if (!game.extensionVerified || game.realExtension.isEmpty()) {
                    try {
                        val fmtParam = if (game.extensionVerified && game.extensionClean.isNotEmpty()) "?format=${game.extensionClean.lowercase(Locale.ROOT)}" else ""
                        val headReq = Request.Builder()
                            .url("https://stormgamesworld.ru/api/games/${game.rawGameId}/download$fmtParam")
                            .head()
                            .header("User-Agent", org.yuzu.yuzu_emu.utils.StormNetwork.USER_AGENT)
                            .build()
                        val headResp = httpClient.newCall(headReq).execute()
                        val xFmt = headResp.header("X-Format").orEmpty().trim().removePrefix(".").lowercase(Locale.ROOT)
                        val disp = headResp.header("Content-Disposition").orEmpty().lowercase(Locale.ROOT)
                        val contentLen = headResp.header("Content-Length")?.toLongOrNull() ?: 0L
                        headResp.close()
                        val resolvedExt = when {
                            xFmt == "nsz" || disp.contains(".nsz") -> ".nsz"
                            xFmt == "xcz" || disp.contains(".xcz") -> ".xcz"
                            xFmt == "xci" || disp.contains(".xci") -> ".xci"
                            xFmt == "nsp" || disp.contains(".nsp") -> ".nsp"
                            else -> ""
                        }
                        if (resolvedExt.isNotEmpty()) {
                            if (!game.realExtension.equals(resolvedExt, ignoreCase = true) || !game.extensionVerified) {
                                game.realExtension = resolvedExt
                                game.extensionVerified = true
                                extChanged = true
                            }
                            if (contentLen > 512L && game.fileSizeBytes <= 0L) {
                                game.fileSizeBytes = contentLen
                            }
                        }
                    } catch (e: Exception) {
                        Log.error("[StormGamesWorld] HEAD request error: ${e.message}")
                    }
                }

                withContext(Dispatchers.Main) {
                    if (_binding == null || selectedGame?.id != game.id) return@withContext
                    binding.detailBadgeExtension.text = game.extensionClean
                    if (extChanged) {
                        refreshGamesAdapter()
                        context?.applicationContext?.let { appCtx ->
                            saveCatalogCache(appCtx, allGames)
                        }
                    }
                    binding.detailGameDescription.text = if (game.description.isNotBlank() && game.description != "null") {
                        game.description
                    } else {
                        getString(R.string.storm_world_no_description)
                    }
                    if (game.dlcCount > 0) {
                        binding.detailGameDlc.isVisible = true
                        binding.detailGameDlc.text = getString(R.string.game_badge_dlc_count_fmt, game.dlcCount)
                        binding.detailGameDlc.setOnClickListener {
                            showDlcDialog(game)
                        }
                    }
                    if (game.modCount > 0) {
                        binding.detailGameMod.isVisible = true
                        binding.detailGameMod.text = getString(R.string.game_badge_mods_catalog_fmt, game.modCount)
                    }
                }
            } catch (_: Exception) {
                withContext(Dispatchers.Main) {
                    if (_binding == null || selectedGame?.id != game.id) return@withContext
                    binding.detailGameDescription.text = getString(R.string.storm_world_no_description)
                }
            }
        }
    }

    private fun showDownloadDirectoryPicker() {
        val ctx = context ?: return
        val gameDirs = NativeConfig.getGameDirs().filter { it.uriString.isNotBlank() }
        val options = mutableListOf<String>()
        val actions = mutableListOf<() -> Unit>()

        options.add(ctx.getString(R.string.storm_world_pick_new_folder))
        actions.add { StormFolderPickerDialog.show(
                childFragmentManager,
                onSystemPickerRequested = { selectDownloadDirLauncher.launch(null) }
            ) { uri ->
                val ctx = context ?: return@show
                val prefs = PreferenceManager.getDefaultSharedPreferences(ctx)
                prefs.edit().putString(StormDownloadManager.PREF_CUSTOM_DOWNLOAD_DIR, uri.toString()).apply()
                val uriStr = uri.toString()
                val existing = NativeConfig.getGameDirs()
                if (existing.none { it.uriString == uriStr }) {
                    NativeConfig.addGameDir(GameDir(uriStr, true))
                    NativeConfig.saveGlobalConfig()
                }
                val friendlyName = uri.path ?: uri.lastPathSegment ?: ctx.getString(R.string.storm_world_folder_default_name)
                binding.detailSaveFolder.text = ctx.getString(R.string.storm_world_folder_label_fmt, friendlyName)
                Toast.makeText(ctx, ctx.getString(R.string.storm_world_toast_download_folder_fmt, friendlyName), Toast.LENGTH_SHORT).show()
            } }

        for (dir in gameDirs) {
            val uri = Uri.parse(dir.uriString)
            val name = (if (uri.scheme == "content") runCatching { DocumentFile.fromTreeUri(ctx, uri)?.name }.getOrNull() else uri.path) ?: uri.lastPathSegment ?: dir.uriString
            options.add(ctx.getString(R.string.storm_world_game_folder_item_fmt, name))
            actions.add {
                val prefs = PreferenceManager.getDefaultSharedPreferences(ctx)
                prefs.edit().putString(StormDownloadManager.PREF_CUSTOM_DOWNLOAD_DIR, dir.uriString).apply()
                binding.detailSaveFolder.text = ctx.getString(R.string.storm_world_folder_label_fmt, name)
                Toast.makeText(ctx, ctx.getString(R.string.storm_world_toast_download_folder_fmt, name), Toast.LENGTH_SHORT).show()
            }
        }

        options.add(ctx.getString(R.string.storm_world_default_folder_option))
        actions.add {
            val prefs = PreferenceManager.getDefaultSharedPreferences(ctx)
            prefs.edit().remove(StormDownloadManager.PREF_CUSTOM_DOWNLOAD_DIR).apply()
            val defName = getTargetDownloadDirectoryDescription()
            binding.detailSaveFolder.text = ctx.getString(R.string.storm_world_folder_label_fmt, defName)
            Toast.makeText(ctx, ctx.getString(R.string.storm_world_toast_folder_reset), Toast.LENGTH_SHORT).show()
        }

        EdenMaterialDialog.builder(ctx)
            .setTitle(ctx.getString(R.string.storm_world_dialog_folder_title))
            .setItems(options.toTypedArray()) { _, which ->
                if (which in actions.indices) {
                    actions[which].invoke()
                }
            }
            .setNegativeButton(android.R.string.cancel, null)
            .show()
    }

    private fun getTargetDownloadDirectoryDescription(): String {
        val ctx = context ?: return YuzuApplication.appContext.getString(R.string.storm_world_default_folder_short)
        val prefs = PreferenceManager.getDefaultSharedPreferences(ctx)
        val customUriStr = prefs.getString(StormDownloadManager.PREF_CUSTOM_DOWNLOAD_DIR, null)
        if (!customUriStr.isNullOrBlank()) {
            val uri = Uri.parse(customUriStr)
            val name = (if (uri.scheme == "content") runCatching { DocumentFile.fromTreeUri(ctx, uri)?.name }.getOrNull() else uri.path) ?: uri.lastPathSegment
            if (!name.isNullOrBlank()) return name
        }

        val gameDirs = NativeConfig.getGameDirs().filter { it.uriString.isNotBlank() }
        val preferredDir = gameDirs.firstOrNull { dir ->
            val s = dir.uriString.lowercase(Locale.ROOT)
            !s.contains("mod") && !s.contains("cheat") && !s.contains("60fps") && !s.contains("patch")
        } ?: gameDirs.firstOrNull()

        if (preferredDir != null) {
            val uri = Uri.parse(preferredDir.uriString)
            val name = (if (uri.scheme == "content") runCatching { DocumentFile.fromTreeUri(ctx, uri)?.name }.getOrNull() else uri.path) ?: uri.lastPathSegment
            if (!name.isNullOrBlank()) return name
        }

        return ctx.getString(R.string.storm_world_default_download_folder)
    }

    private fun updateDownloadUi(progress: StormDownloadProgress?) {
        if (_binding == null) return
        val game = selectedGame

        if (progress == null || progress.status == StormDownloadStatus.IDLE || progress.status == StormDownloadStatus.CANCELLED) {
            binding.layoutDownloadProgress.isVisible = false
            if (game != null) {
                val ctx = requireContext()
                val primaryColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorPrimary)
                if (game.isDownloaded) {
                    binding.btnStartDownload.text = getString(R.string.storm_world_btn_downloaded)
                    binding.btnStartDownload.setIconResource(R.drawable.ic_check)
                    binding.btnStartDownload.isEnabled = false
                    binding.btnStartDownload.backgroundTintList = android.content.res.ColorStateList.valueOf(0xFF10B981.toInt())
                    binding.btnStartDownload.strokeColor = android.content.res.ColorStateList.valueOf(0xFF10B981.toInt())
                    binding.btnStartDownload.setTextColor(0xFFFFFFFF.toInt())
                    binding.btnStartDownload.iconTint = android.content.res.ColorStateList.valueOf(0xFFFFFFFF.toInt())
                } else {
                    binding.btnStartDownload.text = getString(R.string.storm_world_btn_download_game)
                    binding.btnStartDownload.setIconResource(R.drawable.ic_install)
                    binding.btnStartDownload.isEnabled = true
                    binding.btnStartDownload.backgroundTintList = android.content.res.ColorStateList.valueOf(0x00000000)
                    binding.btnStartDownload.strokeColor = android.content.res.ColorStateList.valueOf(primaryColor)
                    binding.btnStartDownload.setTextColor(primaryColor)
                    binding.btnStartDownload.iconTint = android.content.res.ColorStateList.valueOf(primaryColor)
                }
            }
            return
        }

        if (game != null && game.id != progress.game.id && StormDownloadManager.isDownloading()) {
            binding.layoutDownloadProgress.isVisible = true
            binding.progressDownload.isIndeterminate = (progress.status == StormDownloadStatus.CONNECTING)
            if (progress.status != StormDownloadStatus.CONNECTING) {
                binding.progressDownload.progress = progress.progressPercent
            }
            binding.textDownloadStats.text = "${progress.game.title}: ${progress.statsText}"
            val ctx = requireContext()
            val primaryColor = ThemeHelper.getColor(ctx, com.google.android.material.R.attr.colorPrimary)
            if (game.isDownloaded) {
                binding.btnStartDownload.text = getString(R.string.storm_world_btn_downloaded)
                binding.btnStartDownload.setIconResource(R.drawable.ic_check)
                binding.btnStartDownload.isEnabled = false
                binding.btnStartDownload.backgroundTintList = android.content.res.ColorStateList.valueOf(0xFF10B981.toInt())
                binding.btnStartDownload.strokeColor = android.content.res.ColorStateList.valueOf(0xFF10B981.toInt())
                binding.btnStartDownload.setTextColor(0xFFFFFFFF.toInt())
                binding.btnStartDownload.iconTint = android.content.res.ColorStateList.valueOf(0xFFFFFFFF.toInt())
            } else if (StormDownloadManager.isQueued(game)) {
                val qPos = StormDownloadManager.queuePosition(game)
                binding.btnStartDownload.text = getString(R.string.storm_world_btn_queue_remove_fmt, qPos)
                binding.btnStartDownload.setIconResource(R.drawable.ic_clear)
                binding.btnStartDownload.isEnabled = true
                binding.btnStartDownload.backgroundTintList = android.content.res.ColorStateList.valueOf(0x2238BDF8)
                binding.btnStartDownload.strokeColor = android.content.res.ColorStateList.valueOf(0xFF38BDF8.toInt())
                binding.btnStartDownload.setTextColor(0xFF38BDF8.toInt())
                binding.btnStartDownload.iconTint = android.content.res.ColorStateList.valueOf(0xFF38BDF8.toInt())
            } else {
                binding.btnStartDownload.text = getString(R.string.storm_world_btn_queue_add)
                binding.btnStartDownload.setIconResource(R.drawable.ic_install)
                binding.btnStartDownload.isEnabled = true
                binding.btnStartDownload.backgroundTintList = android.content.res.ColorStateList.valueOf(0x00000000)
                binding.btnStartDownload.strokeColor = android.content.res.ColorStateList.valueOf(primaryColor)
                binding.btnStartDownload.setTextColor(primaryColor)
                binding.btnStartDownload.iconTint = android.content.res.ColorStateList.valueOf(primaryColor)
            }
            return
        }

        if (game?.id == progress.game.id) {
            when (progress.status) {
                StormDownloadStatus.CONNECTING -> {
                    binding.layoutDownloadProgress.isVisible = true
                    binding.progressDownload.isIndeterminate = true
                    binding.textDownloadStats.text = progress.statsText
                    binding.btnStartDownload.isEnabled = false
                    binding.btnStartDownload.text = getString(R.string.storm_world_btn_connecting)
                    binding.btnPauseDownload.text = getString(R.string.storm_world_btn_pause)
                }

                StormDownloadStatus.DOWNLOADING -> {
                    binding.layoutDownloadProgress.isVisible = true
                    binding.progressDownload.isIndeterminate = false
                    binding.progressDownload.progress = progress.progressPercent
                    binding.textDownloadStats.text = progress.statsText
                    binding.btnStartDownload.isEnabled = false
                    binding.btnStartDownload.text = getString(R.string.storm_world_btn_downloading)
                    binding.btnPauseDownload.text = getString(R.string.storm_world_btn_pause)
                }

                StormDownloadStatus.PAUSED -> {
                    binding.layoutDownloadProgress.isVisible = true
                    binding.progressDownload.isIndeterminate = false
                    binding.progressDownload.progress = progress.progressPercent
                    binding.textDownloadStats.text = progress.statsText
                    binding.btnStartDownload.isEnabled = true
                    binding.btnStartDownload.text = getString(R.string.storm_world_btn_unpause)
                    binding.btnPauseDownload.text = getString(R.string.storm_world_btn_resume)
                }

                StormDownloadStatus.COMPLETED -> {
                    binding.layoutDownloadProgress.isVisible = false
                    binding.btnStartDownload.text = getString(R.string.storm_world_btn_downloaded)
                    binding.btnStartDownload.setIconResource(R.drawable.ic_check)
                    binding.btnStartDownload.isEnabled = false
                    binding.btnStartDownload.backgroundTintList = android.content.res.ColorStateList.valueOf(0xFF10B981.toInt())
                    binding.btnStartDownload.strokeColor = android.content.res.ColorStateList.valueOf(0xFF10B981.toInt())
                    binding.btnStartDownload.setTextColor(0xFFFFFFFF.toInt())
                    binding.btnStartDownload.iconTint = android.content.res.ColorStateList.valueOf(0xFFFFFFFF.toInt())
                    game.isDownloaded = true
                    refreshGamesAdapter()
                    gamesViewModel.reloadGames(directoriesChanged = true)
                }

                StormDownloadStatus.ERROR -> {
                    binding.layoutDownloadProgress.isVisible = true
                    binding.textDownloadStats.text = progress.statsText
                    binding.btnStartDownload.isEnabled = true
                    binding.btnStartDownload.text = getString(R.string.storm_world_btn_retry)
                    binding.btnPauseDownload.text = getString(R.string.storm_world_btn_retry)
                }

                else -> {}
            }
        } else {
            if (progress.status == StormDownloadStatus.DOWNLOADING || progress.status == StormDownloadStatus.CONNECTING) {
                binding.textCatalogStatus.text = getString(R.string.storm_world_bg_download_status_fmt, progress.game.finalTitle.ifEmpty { progress.game.title }, progress.progressPercent)
            }
        }
    }


    private fun updateLandscapeLayout(isLandscape: Boolean) {
        val b = _binding ?: return
        val density = resources.displayMetrics.density
        b.textCatalogStatus.isVisible = !isLandscape

        val topPadding = if (isLandscape) (2 * density).toInt() else (12 * density).toInt()
        val bottomPadding = if (isLandscape) (2 * density).toInt() else (12 * density).toInt()
        b.topBar.setPadding(
            b.topBar.paddingLeft,
            topPadding,
            b.topBar.paddingRight,
            bottomPadding
        )

        val searchContainer = b.editSearch.parent?.parent as? ViewGroup
        searchContainer?.setPadding(
            searchContainer.paddingLeft,
            if (isLandscape) (2 * density).toInt() else (8 * density).toInt(),
            searchContainer.paddingRight,
            if (isLandscape) (2 * density).toInt() else (8 * density).toInt()
        )

        b.scrollLanguageFilters.setPadding(
            b.scrollLanguageFilters.paddingLeft,
            if (isLandscape) 0 else (2 * density).toInt(),
            b.scrollLanguageFilters.paddingRight,
            if (isLandscape) 0 else (4 * density).toInt()
        )

        b.layoutPaginationBar.setPadding(
            b.layoutPaginationBar.paddingLeft,
            if (isLandscape) (2 * density).toInt() else (8 * density).toInt(),
            b.layoutPaginationBar.paddingRight,
            if (isLandscape) (2 * density).toInt() else (10 * density).toInt()
        )
        ((b.btnPagePrev.parent as? ViewGroup)?.layoutParams as? ViewGroup.MarginLayoutParams)?.let { lp ->
            lp.topMargin = if (isLandscape) (2 * density).toInt() else (8 * density).toInt()
        }

        val splitContainer = b.layoutContentSplit
        val gamesContainer = b.layoutGamesContainer
        if (splitContainer != null && gamesContainer != null) {
            splitContainer.orientation = if (isLandscape) {
                android.widget.LinearLayout.HORIZONTAL
            } else {
                android.widget.LinearLayout.VERTICAL
            }
            (b.cardDetailsPanel.layoutParams as? android.widget.LinearLayout.LayoutParams)?.let { lp ->
                if (isLandscape) {
                    lp.width = 0
                    lp.height = ViewGroup.LayoutParams.MATCH_PARENT
                    lp.weight = 0.85f
                    lp.marginStart = (12 * density).toInt()
                    lp.marginEnd = (4 * density).toInt()
                    lp.bottomMargin = (4 * density).toInt()
                } else {
                    lp.width = ViewGroup.LayoutParams.MATCH_PARENT
                    lp.height = if (b.cardDetailsPanel.isVisible) {
                        (resources.displayMetrics.heightPixels * 0.34f).toInt()
                    } else {
                        ViewGroup.LayoutParams.WRAP_CONTENT
                    }
                    lp.weight = 0f
                    lp.marginStart = (12 * density).toInt()
                    lp.marginEnd = (12 * density).toInt()
                    lp.bottomMargin = (6 * density).toInt()
                }
                b.cardDetailsPanel.layoutParams = lp
                if (!isLandscape && selectedGame == null) {
                    b.cardDetailsPanel.isVisible = false
                }
            }
            (gamesContainer.layoutParams as? android.widget.LinearLayout.LayoutParams)?.let { lp ->
                if (isLandscape) {
                    lp.width = 0
                    lp.height = ViewGroup.LayoutParams.MATCH_PARENT
                    lp.weight = 1.15f
                } else {
                    lp.width = ViewGroup.LayoutParams.MATCH_PARENT
                    lp.height = 0
                    lp.weight = 1f
                }
                gamesContainer.layoutParams = lp
            }
        }
    }

    override fun onDestroyView() {
        coverLoader?.cancelAll()
        coverLoader = null
        gamesAdapter = null
        _binding?.let { b ->
            androidx.core.view.ViewCompat.setOnApplyWindowInsetsListener(b.root, null)
            b.recyclerGames.adapter = null
        }
        super.onDestroyView()
        _binding = null
    }

    private data class GameRowUiModel(
        val item: StormWorldGameItem,
        val isDownloaded: Boolean,
        val isDownloading: Boolean,
        val queuePos: Int,
        val isSelected: Boolean,
        val extension: String
    )

    private inner class GamesAdapter : ListAdapter<GameRowUiModel, GamesAdapter.ViewHolder>(GAME_DIFF_CALLBACK) {

        inner class ViewHolder(val b: ListItemStormWorldGameBinding) : RecyclerView.ViewHolder(b.root)

        override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): ViewHolder {
            val b = ListItemStormWorldGameBinding.inflate(layoutInflater, parent, false)
            StormDesignEngine.applyToViewTree(b.root, parent.context)
            return ViewHolder(b)
        }

        override fun onBindViewHolder(holder: ViewHolder, position: Int) {
            val row = getItem(position)
            val item = row.item
            val dispTitle = if (item.title.isNotBlank()) item.title else item.finalTitle
            val context = holder.itemView.context
            val primaryColor = ThemeHelper.getColor(context, com.google.android.material.R.attr.colorPrimary)
            val outlineColor = ThemeHelper.getColor(context, com.google.android.material.R.attr.colorOutline)

            holder.b.textGameTitle.text = dispTitle
            holder.b.badgePlatform.isVisible = true
            holder.b.badgePlatform.backgroundTintList = null
            holder.b.badgePlatform.setTextColor(0xFFFFFFFF.toInt())
            if (item.isSwitch2) {
                holder.b.badgePlatform.setText(R.string.platform_nintendo_switch_2)
                holder.b.badgePlatform.setBackgroundResource(R.drawable.badge_platform_switch2)
            } else {
                holder.b.badgePlatform.setText(R.string.platform_nintendo_switch)
                holder.b.badgePlatform.setBackgroundResource(R.drawable.badge_platform_switch1)
            }
            holder.b.badgeGameExtension.text = row.extension
            holder.b.textGameVersion.text = item.version.trim().removePrefix("v").removePrefix("V").trim()
            holder.b.textGameVersion.setTextColor(primaryColor)
            if (item.internalVersion.isNotEmpty()) {
                holder.b.textInternalVersion.isVisible = true
                holder.b.textInternalVersion.text = item.internalVersion
            } else {
                holder.b.textInternalVersion.isVisible = false
            }
            holder.b.textGameSize.text = localizeSizeString(item.size)
            val dispLangs = StormWorldGameItem.normalizeTextLangs(item.textLangs, item.title, item.finalTitle)
            val catalogModLabel = dispLangs
                .firstOrNull { StormWorldGameItem.isModLanguageTag(it) }
                ?: StormWorldGameItem.cleanModLangTag(
                    org.yuzu.yuzu_emu.model.Game.extractModTag(item.finalTitle)
                )
            holder.b.textGameLangs.isVisible = true
            if (dispLangs.isNotEmpty()) {
                holder.b.textGameLangs.text = dispLangs.joinToString(", ")
            } else {
                holder.b.textGameLangs.setText(R.string.lang_multi_short)
            }
            holder.b.textGameSerial.text = item.serialId

            if (item.dlcCount > 0) {
                holder.b.textGameDlc.isVisible = true
                holder.b.textGameDlc.text = holder.b.root.context.getString(R.string.game_badge_dlc_count_fmt, item.dlcCount)
                holder.b.textGameDlc.setOnClickListener {
                    showDlcDialog(item)
                }
            } else {
                holder.b.textGameDlc.isVisible = false
                holder.b.textGameDlc.setOnClickListener(null)
            }

            if (catalogModLabel.isNotEmpty()) {
                holder.b.badgeMod.isVisible = true
                holder.b.badgeMod.text = catalogModLabel
                holder.b.badgeMod.setBackgroundResource(R.drawable.badge_mod_catalog)
                holder.b.badgeMod.setTextColor(0xFFF5F3FF.toInt())
            } else if (item.modCount > 0) {
                holder.b.badgeMod.isVisible = true
                holder.b.badgeMod.text = holder.b.root.context.getString(R.string.game_badge_mods_catalog_fmt, item.modCount)
                holder.b.badgeMod.setBackgroundResource(R.drawable.badge_mod_catalog)
                holder.b.badgeMod.setTextColor(0xFFF5F3FF.toInt())
            } else {
                holder.b.badgeMod.isVisible = false
            }

            holder.b.badgeRecommended.isVisible = item.isRecommended

            loadCoverForGame(item, holder.b.imageGameCover)

            val isDownloadingThis = row.isDownloading
            val qPos = row.queuePos

            when {
                row.isDownloaded -> {
                    holder.b.btnGameAction.text = context.getString(R.string.storm_world_btn_downloaded)
                    holder.b.btnGameAction.setIconResource(R.drawable.ic_check)
                    holder.b.btnGameAction.isEnabled = false
                    holder.b.btnGameAction.backgroundTintList = android.content.res.ColorStateList.valueOf(0xFF10B981.toInt())
                    holder.b.btnGameAction.strokeColor = android.content.res.ColorStateList.valueOf(0xFF10B981.toInt())
                    holder.b.btnGameAction.setTextColor(0xFFFFFFFF.toInt())
                    holder.b.btnGameAction.iconTint = android.content.res.ColorStateList.valueOf(0xFFFFFFFF.toInt())
                }
                isDownloadingThis -> {
                    holder.b.btnGameAction.text = context.getString(R.string.storm_world_btn_downloading)
                    holder.b.btnGameAction.setIconResource(R.drawable.ic_install)
                    holder.b.btnGameAction.isEnabled = false
                    holder.b.btnGameAction.backgroundTintList = android.content.res.ColorStateList.valueOf(0x22F59E0B)
                    holder.b.btnGameAction.strokeColor = android.content.res.ColorStateList.valueOf(0xFFF59E0B.toInt())
                    holder.b.btnGameAction.setTextColor(0xFFF59E0B.toInt())
                    holder.b.btnGameAction.iconTint = android.content.res.ColorStateList.valueOf(0xFFF59E0B.toInt())
                }
                qPos > 0 -> {
                    holder.b.btnGameAction.text = context.getString(R.string.storm_world_btn_queue_remove_fmt, qPos)
                    holder.b.btnGameAction.setIconResource(R.drawable.ic_clear)
                    holder.b.btnGameAction.isEnabled = true
                    holder.b.btnGameAction.backgroundTintList = android.content.res.ColorStateList.valueOf(0x2238BDF8)
                    holder.b.btnGameAction.strokeColor = android.content.res.ColorStateList.valueOf(0xFF38BDF8.toInt())
                    holder.b.btnGameAction.setTextColor(0xFF38BDF8.toInt())
                    holder.b.btnGameAction.iconTint = android.content.res.ColorStateList.valueOf(0xFF38BDF8.toInt())
                }
                StormDownloadManager.isDownloading() -> {
                    holder.b.btnGameAction.text = context.getString(R.string.storm_world_btn_queue_add)
                    holder.b.btnGameAction.setIconResource(R.drawable.ic_install)
                    holder.b.btnGameAction.isEnabled = true
                    holder.b.btnGameAction.backgroundTintList = android.content.res.ColorStateList.valueOf(0x00000000)
                    holder.b.btnGameAction.strokeColor = android.content.res.ColorStateList.valueOf(primaryColor)
                    holder.b.btnGameAction.setTextColor(primaryColor)
                    holder.b.btnGameAction.iconTint = android.content.res.ColorStateList.valueOf(primaryColor)
                }
                else -> {
                    holder.b.btnGameAction.text = context.getString(R.string.storm_world_btn_download_short)
                    holder.b.btnGameAction.setIconResource(R.drawable.ic_install)
                    holder.b.btnGameAction.isEnabled = true
                    holder.b.btnGameAction.backgroundTintList = android.content.res.ColorStateList.valueOf(0x00000000)
                    holder.b.btnGameAction.strokeColor = android.content.res.ColorStateList.valueOf(primaryColor)
                    holder.b.btnGameAction.setTextColor(primaryColor)
                    holder.b.btnGameAction.iconTint = android.content.res.ColorStateList.valueOf(primaryColor)
                }
            }

            holder.b.btnGameAction.setOnClickListener {
                onGameSelected(item)
                if (!item.isDownloaded) {
                    StormDownloadManager.startDownload(holder.itemView.context, item)
                }
                refreshGamesAdapter()
            }

            val isSelected = row.isSelected
            holder.b.root.strokeColor = if (isSelected) primaryColor else outlineColor
            holder.b.root.strokeWidth = if (isSelected) 2 else 1

            holder.b.root.setOnClickListener {
                onGameSelected(item)
                refreshGamesAdapter()
            }
        }
    }

    private fun showDlcDialog(game: StormWorldGameItem) {
        val dialog = Dialog(requireContext())
        val dialogBinding = DialogStormWorldDlcListBinding.inflate(layoutInflater)
        dialog.setContentView(dialogBinding.root)
        dialog.window?.setBackgroundDrawableResource(android.R.color.transparent)
        dialog.window?.setLayout(
            ViewGroup.LayoutParams.MATCH_PARENT,
            ViewGroup.LayoutParams.WRAP_CONTENT
        )
        StormDesignEngine.applyToDialog(dialog, requireContext())
        StormDesignEngine.applyToViewTree(dialogBinding.root, requireContext())

        val dispTitle = if (game.title.isNotBlank()) game.title else game.finalTitle
        dialogBinding.textDlcDialogGameTitle.text = dispTitle
        dialogBinding.textDlcDialogBadge.text = getString(R.string.game_dlc_count_badge_fmt, game.dlcCount)

        val dlcList = mutableListOf<StormWorldDlcItem>()
        dlcList.addAll(game.dlcs)

        val adapter = DlcAdapter()
        adapter.submitList(dlcList.toList())
        dialogBinding.recyclerDlcItems.layoutManager = LinearLayoutManager(requireContext())
        dialogBinding.recyclerDlcItems.adapter = adapter

        if (dlcList.isEmpty() && game.dlcCount > 0) {
            dialogBinding.progressDlcLoading.isVisible = true
            dialogBinding.textDlcEmpty.isVisible = false

            lifecycleScope.launch(Dispatchers.IO) {
                try {
                    val req = Request.Builder()
                        .url("https://stormgamesworld.ru/api/games?id=${game.rawGameId}")
                        .header("User-Agent", org.yuzu.yuzu_emu.utils.StormNetwork.USER_AGENT)
                        .build()
                    val resp = httpClient.newCall(req).execute()
                    val body = resp.body?.string().orEmpty()
                    val trimmed = body.trim()
                    val obj: JSONObject? = if (trimmed.startsWith("[")) {
                        val arr = JSONArray(trimmed)
                        if (arr.length() > 0) arr.optJSONObject(0) else null
                    } else if (trimmed.startsWith("{")) {
                        JSONObject(trimmed)
                    } else null
                    val dlcsArr = obj?.optJSONArray("dlcs")

                    val fetchedDlcs = mutableListOf<StormWorldDlcItem>()
                    if (dlcsArr != null && dlcsArr.length() > 0) {
                        for (d in 0 until dlcsArr.length()) {
                            val dObj = dlcsArr.optJSONObject(d) ?: continue
                            val dlcId = dObj.optString("id", "")
                            val rawName = dObj.optString("name", "").trim()
                            val dlcName = StormWorldGameItem.sanitizeEncoding(if (rawName.isNotEmpty()) rawName else getString(R.string.storm_world_dlc_official_fallback_fmt, d + 1))
                            val dlcDesc = StormWorldGameItem.sanitizeEncoding(dObj.optString("description", ""))
                            fetchedDlcs.add(StormWorldDlcItem(id = dlcId, name = dlcName, description = dlcDesc))
                        }
                    }

                    withContext(Dispatchers.Main) {
                        if (!dialog.isShowing) return@withContext
                        game.dlcs.clear()
                        game.dlcs.addAll(fetchedDlcs)
                        if (game.dlcs.isNotEmpty()) {
                            game.dlcCount = game.dlcs.size
                            dialogBinding.textDlcDialogBadge.text = getString(R.string.game_dlc_count_badge_fmt, game.dlcCount)
                        }
                        dlcList.clear()
                        dlcList.addAll(game.dlcs)
                        adapter.submitList(dlcList.toList())
                        dialogBinding.progressDlcLoading.isVisible = false
                        dialogBinding.textDlcEmpty.isVisible = dlcList.isEmpty()
                    }
                } catch (e: Exception) {
                    Log.error("[StormGamesWorld] DLC fetch error: ${e.message}")
                    withContext(Dispatchers.Main) {
                        if (!dialog.isShowing) return@withContext
                        dialogBinding.progressDlcLoading.isVisible = false
                        dialogBinding.textDlcEmpty.isVisible = dlcList.isEmpty()
                    }
                }
            }
        } else {
            dialogBinding.progressDlcLoading.isVisible = false
            dialogBinding.textDlcEmpty.isVisible = dlcList.isEmpty()
        }

        dialogBinding.btnCloseDlcDialog.setOnClickListener { dialog.dismiss() }
        dialogBinding.btnOkDlcDialog.setOnClickListener { dialog.dismiss() }

        dialog.show()
    }

    private inner class DlcAdapter : ListAdapter<StormWorldDlcItem, DlcAdapter.ViewHolder>(DLC_DIFF_CALLBACK) {

        inner class ViewHolder(val b: ListItemStormWorldDlcBinding) : RecyclerView.ViewHolder(b.root)

        override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): ViewHolder {
            val b = ListItemStormWorldDlcBinding.inflate(layoutInflater, parent, false)
            return ViewHolder(b)
        }

        override fun onBindViewHolder(holder: ViewHolder, position: Int) {
            val item = getItem(position)
            holder.b.textDlcIndex.text = "#${position + 1}"
            holder.b.textDlcName.text = item.name

            if (item.description.isNotBlank()) {
                holder.b.textDlcDescription.isVisible = true
                holder.b.textDlcDescription.text = item.description
            } else {
                holder.b.textDlcDescription.isVisible = false
            }

            if (item.id.isNotBlank()) {
                holder.b.textDlcId.isVisible = true
                holder.b.textDlcId.text = holder.b.root.context.getString(R.string.id_value_fmt, item.id)
            } else {
                holder.b.textDlcId.isVisible = false
            }
        }
    }

    companion object {
        const val TAG = "StormGamesWorldDialogFragment"

        private val GAME_DIFF_CALLBACK = object : DiffUtil.ItemCallback<GameRowUiModel>() {
            override fun areItemsTheSame(oldItem: GameRowUiModel, newItem: GameRowUiModel): Boolean =
                oldItem.item.id == newItem.item.id && oldItem.extension == newItem.extension

            override fun areContentsTheSame(oldItem: GameRowUiModel, newItem: GameRowUiModel): Boolean =
                oldItem.isDownloaded == newItem.isDownloaded &&
                    oldItem.isDownloading == newItem.isDownloading &&
                    oldItem.queuePos == newItem.queuePos &&
                    oldItem.isSelected == newItem.isSelected &&
                    oldItem.extension == newItem.extension &&
                    oldItem.item.title == newItem.item.title &&
                    oldItem.item.version == newItem.item.version &&
                    oldItem.item.size == newItem.item.size &&
                    oldItem.item.dlcCount == newItem.item.dlcCount &&
                    oldItem.item.modCount == newItem.item.modCount
        }

        private val DLC_DIFF_CALLBACK = object : DiffUtil.ItemCallback<StormWorldDlcItem>() {
            override fun areItemsTheSame(oldItem: StormWorldDlcItem, newItem: StormWorldDlcItem): Boolean =
                oldItem.id == newItem.id && oldItem.name == newItem.name

            override fun areContentsTheSame(oldItem: StormWorldDlcItem, newItem: StormWorldDlcItem): Boolean =
                oldItem == newItem
        }

        var cachedInstalledLibraryIndex: StormWorldCatalogRepository.InstalledLibraryIndex?
            get() = StormWorldCatalogRepository.cachedInstalledLibraryIndex
            set(value) { StormWorldCatalogRepository.cachedInstalledLibraryIndex = value }

        val dynamicCoverCache get() = StormWorldCatalogRepository.dynamicCoverCache
        val EMOJI_CLEAN_REGEX get() = StormWorldCatalogRepository.EMOJI_CLEAN_REGEX
        val KNOWN_CLOUD_FORMAT_VARIANTS get() = StormWorldCatalogRepository.KNOWN_CLOUD_FORMAT_VARIANTS
        val SWITCH_CDN_ICONS get() = StormWorldCatalogRepository.SWITCH_CDN_ICONS
        val sharedHttpClient get() = StormWorldCatalogRepository.sharedHttpClient

        fun loadDiskInstalledLibraryIndex(context: Context) = StormWorldCatalogRepository.loadDiskInstalledLibraryIndex(context)
        fun saveDiskInstalledLibraryIndex(context: Context, index: StormWorldCatalogRepository.InstalledLibraryIndex) = StormWorldCatalogRepository.saveDiskInstalledLibraryIndex(context, index)
        fun buildInstalledLibraryIndex(ctx: Context) = StormWorldCatalogRepository.buildInstalledLibraryIndex(ctx)
        fun prewarmInstalledLibraryIndex(context: Context) = StormWorldCatalogRepository.prewarmInstalledLibraryIndex(context)
        fun applyDownloadedStatus(games: List<StormWorldGameItem>, index: StormWorldCatalogRepository.InstalledLibraryIndex, installedGamesList: List<org.yuzu.yuzu_emu.model.Game> = emptyList()) = StormWorldCatalogRepository.applyDownloadedStatus(games, index, installedGamesList)
        fun cleanEmoji(text: String): String = StormWorldCatalogRepository.cleanEmoji(text)
        fun formatSizeBytes(bytes: Long, context: Context? = null): String = StormWorldCatalogRepository.formatSizeBytes(bytes, context)
        fun parseSizeToBytes(sizeStr: String): Long = StormWorldCatalogRepository.parseSizeToBytes(sizeStr)
        fun localizeSizeString(sizeStr: String): String = StormWorldCatalogRepository.localizeSizeString(sizeStr)
        fun compareVersions(v1: String, v2: String): Int = StormWorldCatalogRepository.compareVersions(v1, v2)
        fun prewarmCatalogCache(context: Context, onReady: (() -> Unit)? = null) = StormWorldCatalogRepository.prewarmCatalogCache(context, onReady)
        fun getCachedCatalogItem(context: Context, serialIdHex: String): StormWorldGameItem? = StormWorldCatalogRepository.getCachedCatalogItem(context, serialIdHex)
        fun getCachedCatalog(context: Context): List<StormWorldGameItem> = StormWorldCatalogRepository.getCachedCatalog(context)
        fun saveCatalogCache(context: Context, games: List<StormWorldGameItem>) = StormWorldCatalogRepository.saveCatalogCache(context, games)
        suspend fun syncCatalogInBackground(context: Context, forceRefresh: Boolean = false): List<StormWorldGameItem> = StormWorldCatalogRepository.syncCatalogInBackground(context, forceRefresh)
        fun newInstance(): StormGamesWorldDialogFragment = StormGamesWorldDialogFragment()
    }
}
