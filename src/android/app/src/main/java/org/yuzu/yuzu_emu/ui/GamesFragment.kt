// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.ui

import android.annotation.SuppressLint
import android.content.Context
import android.content.Intent
import android.content.res.Configuration
import android.net.Uri
import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.view.inputmethod.InputMethodManager
import android.widget.PopupMenu
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.updatePadding
import androidx.core.widget.doOnTextChanged
import androidx.fragment.app.Fragment
import androidx.lifecycle.lifecycleScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import androidx.fragment.app.activityViewModels
import androidx.navigation.fragment.findNavController
import androidx.preference.PreferenceManager
import androidx.recyclerview.widget.RecyclerView
import androidx.recyclerview.widget.GridLayoutManager
import androidx.recyclerview.widget.LinearLayoutManager
import androidx.swiperefreshlayout.widget.SwipeRefreshLayout
import org.yuzu.yuzu_emu.HomeNavigationDirections
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.adapters.GameAdapter
import org.yuzu.yuzu_emu.databinding.FragmentGamesBinding
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.model.AppletInfo
import org.yuzu.yuzu_emu.model.Game
import org.yuzu.yuzu_emu.model.GamesViewModel
import org.yuzu.yuzu_emu.model.HomeViewModel
import org.yuzu.yuzu_emu.ui.main.MainActivity
import org.yuzu.yuzu_emu.utils.ViewUtils.setVisible
import org.yuzu.yuzu_emu.utils.collect
import info.debatty.java.stringsimilarity.Jaccard
import info.debatty.java.stringsimilarity.JaroWinkler
import java.util.Locale
import androidx.core.content.edit
import androidx.core.view.doOnNextLayout

class GamesFragment : Fragment() {
    private var _binding: FragmentGamesBinding? = null
    private val binding get() = _binding!!

    private var originalHeaderTopMargin: Int? = null
    private var originalHeaderBottomMargin: Int? = null
    private var originalHeaderRightMargin: Int? = null
    private var originalHeaderLeftMargin: Int? = null

    private var lastViewType: Int = GameAdapter.VIEW_TYPE_GRID
    private var fallbackBottomInset: Int = 0

    companion object {
        private const val SEARCH_TEXT = "SearchText"
        private const val PREF_SORT_TYPE = "GamesSortType"
        private const val PREF_PLATFORM_FILTER = "PlatformFilter"
        const val PREF_GLOBAL_GAME_VIEW_TYPE = "game_view_type_global"
        private const val FILTER_SWITCH2_PRIORITY = -402
    }

    private val gamesViewModel: GamesViewModel by activityViewModels()
    private val homeViewModel: HomeViewModel by activityViewModels()
    private lateinit var gameAdapter: GameAdapter

    private val preferences =
        PreferenceManager.getDefaultSharedPreferences(YuzuApplication.appContext)

    private lateinit var mainActivity: MainActivity
    private val getGamesDirectory =
        registerForActivityResult(org.yuzu.yuzu_emu.utils.FileUtil.StormOpenDocumentTree()) { result ->
            if (result != null) {
                mainActivity.processGamesDir(result, true)
            }
        }

    private fun getCurrentViewType(): Int {
        val isLandscape = resources.configuration.orientation == Configuration.ORIENTATION_LANDSCAPE
        val viewType = preferences.getInt(PREF_GLOBAL_GAME_VIEW_TYPE, GameAdapter.VIEW_TYPE_GRID)
        if (!isLandscape && viewType == GameAdapter.VIEW_TYPE_CAROUSEL) {
            return GameAdapter.VIEW_TYPE_GRID
        }
        return viewType
    }

    private fun setCurrentViewType(type: Int) {
        preferences.edit { putInt(PREF_GLOBAL_GAME_VIEW_TYPE, type) }
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        val isLandscape = newConfig.orientation == Configuration.ORIENTATION_LANDSCAPE
        if (!isLandscape && lastViewType == GameAdapter.VIEW_TYPE_CAROUSEL) {
            setCurrentViewType(GameAdapter.VIEW_TYPE_GRID)
            applyGridGamesBinding()
        }
    }
    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        _binding = FragmentGamesBinding.inflate(inflater)
        return binding.root
    }

    @SuppressLint("NotifyDataSetChanged")
    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        super.onViewCreated(view, savedInstanceState)
        homeViewModel.setStatusBarShadeVisibility(true)
        mainActivity = requireActivity() as MainActivity

        if (savedInstanceState != null) {
            binding.searchText.setText(savedInstanceState.getString(SEARCH_TEXT))
        }

        gameAdapter = GameAdapter(
            requireActivity() as AppCompatActivity
        )

        applyGridGamesBinding()

        binding.swipeRefresh.apply {
            (binding.swipeRefresh as? SwipeRefreshLayout)?.setOnRefreshListener {
                gamesViewModel.reloadGames(true)
            }
            (binding.swipeRefresh as? SwipeRefreshLayout)?.setProgressBackgroundColorSchemeColor(
                com.google.android.material.color.MaterialColors.getColor(
                    binding.swipeRefresh,
                    com.google.android.material.R.attr.colorPrimary
                )
            )
            (binding.swipeRefresh as? SwipeRefreshLayout)?.setColorSchemeColors(
                com.google.android.material.color.MaterialColors.getColor(
                    binding.swipeRefresh,
                    com.google.android.material.R.attr.colorOnPrimary
                )
            )
            post {
                if (_binding == null) {
                    return@post
                }
                (binding.swipeRefresh as? SwipeRefreshLayout)?.isRefreshing = gamesViewModel.isReloading.value
            }
        }

        gamesViewModel.isReloading.collect(viewLifecycleOwner) {
            (binding.swipeRefresh as? SwipeRefreshLayout)?.isRefreshing = it
            updateEmptyState(
                isListEmpty = gamesViewModel.games.value.isEmpty(),
                isReloading = it
            )
        }
        gamesViewModel.scanDiagnostics.collect(viewLifecycleOwner) {
            updateEmptyState(
                isListEmpty = gamesViewModel.games.value.isEmpty(),
                isReloading = gamesViewModel.isReloading.value
            )
        }
        gamesViewModel.refreshFinished.collect(viewLifecycleOwner) {
            (binding.swipeRefresh as? SwipeRefreshLayout)?.isRefreshing = false
        }
        gamesViewModel.games.collect(viewLifecycleOwner) {
            setAdapter(it)
        }
        gamesViewModel.shouldSwapData.collect(
            viewLifecycleOwner,
            resetState = { gamesViewModel.setShouldSwapData(false) }
        ) {
            if (it) {
                setAdapter(gamesViewModel.games.value)
            }
        }
        gamesViewModel.shouldScrollToTop.collect(
            viewLifecycleOwner,
            resetState = { gamesViewModel.setShouldScrollToTop(false) }
        ) { if (it) scrollToTop() }

        gamesViewModel.shouldScrollAfterReload.collect(viewLifecycleOwner) { shouldScroll ->
            if (shouldScroll) {
                binding.gridGames.post {
                    (binding.gridGames as? CarouselRecyclerView)?.pendingScrollAfterReload = true
                    gameAdapter.notifyDataSetChanged()
                }
                gamesViewModel.setShouldScrollAfterReload(false)
            }
        }

        setupTopView()

        updateButtonsVisibility()

        viewLifecycleOwner.lifecycleScope.launch(Dispatchers.IO) {
            try {
                val cached = org.yuzu.yuzu_emu.fragments.StormGamesWorldDialogFragment.getCachedCatalog(requireContext().applicationContext)
                if (cached.isNotEmpty()) {
                    withContext(Dispatchers.Main) {
                        if (_binding != null) {
                            gameAdapter.notifyDataSetChanged()
                        }
                    }
                }
                val fresh = org.yuzu.yuzu_emu.fragments.StormGamesWorldDialogFragment.syncCatalogInBackground(requireContext().applicationContext)
                if (fresh.isNotEmpty()) {
                    withContext(Dispatchers.Main) {
                        if (_binding != null) {
                            gameAdapter.notifyDataSetChanged()
                        }
                    }
                }
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GamesFragment] ${err.message ?: "error"}") }
        }

        binding.addDirectory.setOnClickListener {
            org.yuzu.yuzu_emu.fragments.StormFolderPickerDialog.showMulti(
                childFragmentManager,
                title = getString(R.string.games),
                existingUris = gamesViewModel.folders.value
                    .filter { it.type == org.yuzu.yuzu_emu.model.DirectoryType.GAME && it.uriString.isNotBlank() }
                    .map { it.uriString },
                onRemoveExistingUri = { uriToRemove ->
                    gamesViewModel.folders.value.firstOrNull { it.uriString == uriToRemove }?.let {
                        gamesViewModel.removeFolder(it)
                    }
                },
                onSystemPickerRequested = { getGamesDirectory.launch(null) }
            ) { pickedUris, deepScan ->
                mainActivity.processMultipleGamesDirs(pickedUris, deepScan, true)
            }
        }

        binding.launchQlaunch?.setOnClickListener {
            launchQLaunch()
        }

        setInsets()
    }

    val applyGridGamesBinding = {
        (binding.gridGames as? RecyclerView)?.apply {
            val currentViewType = getCurrentViewType()
            val savedViewType = currentViewType

            //This prevents Grid/List views from reusing scaled or otherwise modified ViewHolders left over from the carousel.
            adapter = null
            recycledViewPool.clear()
            setHasFixedSize(true)
            setItemViewCacheSize(24)

            gameAdapter.setViewType(savedViewType)
            currentFilter = preferences.getInt(PREF_SORT_TYPE, View.NO_ID)

            // Set the correct layout manager
            layoutManager = when (savedViewType) {
                GameAdapter.VIEW_TYPE_GRID -> {
                    val columns = resources.getInteger(R.integer.game_columns_grid)
                    GridLayoutManager(context, columns)
                }
                GameAdapter.VIEW_TYPE_GRID_COMPACT -> {
                    val columns = resources.getInteger(R.integer.game_columns_grid_compact)
                    GridLayoutManager(context, columns)
                }
                GameAdapter.VIEW_TYPE_LIST -> {
                    val columns = resources.getInteger(R.integer.game_columns_list)
                    GridLayoutManager(context, columns)
                }
                GameAdapter.VIEW_TYPE_CAROUSEL -> {
                    LinearLayoutManager(context, RecyclerView.HORIZONTAL, false)
                }
                else -> throw IllegalArgumentException("Invalid view type: $savedViewType")
            }
            if (savedViewType == GameAdapter.VIEW_TYPE_CAROUSEL) {
                (binding.gridGames as? View)?.let { it -> ViewCompat.requestApplyInsets(it)}
                doOnNextLayout { //Carousel: important to avoid overlap issues
                    (this as? CarouselRecyclerView)?.notifyLaidOut(fallbackBottomInset)
                }
            } else {
                (this as? CarouselRecyclerView)?.setupCarousel(false)
            }
            adapter = gameAdapter
            lastViewType = savedViewType
        }
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        if (_binding != null) {
            outState.putString(SEARCH_TEXT, binding.searchText.text.toString())
        }
    }

    override fun onPause() {
        super.onPause()
        if (getCurrentViewType() == GameAdapter.VIEW_TYPE_CAROUSEL) {
            gamesViewModel.lastScrollPosition = (binding.gridGames as? CarouselRecyclerView)?.getClosestChildPosition() ?: 0
        }
    }

    override fun onResume() {
        super.onResume()
        (binding.swipeRefresh as? SwipeRefreshLayout)?.isRefreshing = gamesViewModel.isReloading.value
        val currentGames = gamesViewModel.games.value
        setAdapter(currentGames)
        if (getCurrentViewType() == GameAdapter.VIEW_TYPE_CAROUSEL) {
            (binding.gridGames as? CarouselRecyclerView)?.setupCarousel(true)
            (binding.gridGames as? CarouselRecyclerView)?.restoreScrollState(gamesViewModel.lastScrollPosition)
        } else {
            if (lastViewType != getCurrentViewType()) {
                applyGridGamesBinding()
            }
        }
    }

    private var lastSearchText: String = ""
    private var lastFilter: Int = preferences.getInt(PREF_SORT_TYPE, View.NO_ID)
    private var lastPlatformFilter: Int = -1

    private fun setAdapter(games: List<Game>) {
        val currentSearchText = binding.searchText.text.toString()

        val searchChanged = currentSearchText != lastSearchText
        val filterChanged = currentFilter != lastFilter
        val platformChanged = currentPlatformFilter != lastPlatformFilter

        if (searchChanged || filterChanged || platformChanged ||
            currentPlatformFilter != 0 || currentSearchText.isNotEmpty() || currentFilter != View.NO_ID
        ) {
            filterAndSearch(games)
            lastSearchText = currentSearchText
            lastFilter = currentFilter
            lastPlatformFilter = currentPlatformFilter
        } else {
            val adapter = ((binding.gridGames as? RecyclerView)?.adapter as? GameAdapter) ?: gameAdapter
            adapter.submitList(ArrayList(games)) {
                if (_binding != null) {
                    updateEmptyState(
                        isListEmpty = games.isEmpty(),
                        isReloading = gamesViewModel.isReloading.value
                    )
                }
            }
            gamesViewModel.setFilteredGames(games)
        }
    }

    private fun setupTopView() {
        currentPlatformFilter = preferences.getInt(PREF_PLATFORM_FILTER, 0)
        val initialChipId = when (currentPlatformFilter) {
            1 -> R.id.chip_platform_switch1
            2 -> R.id.chip_platform_switch2
            else -> R.id.chip_platform_all
        }
        binding.platformFilterGroup.check(initialChipId)
        binding.platformFilterGroup.setOnCheckedStateChangeListener { _, checkedIds ->
            val checkedId = checkedIds.firstOrNull() ?: R.id.chip_platform_all
            val newPlatformFilter = when (checkedId) {
                R.id.chip_platform_switch1 -> 1
                R.id.chip_platform_switch2 -> 2
                else -> 0
            }
            if (currentPlatformFilter != newPlatformFilter) {
                currentPlatformFilter = newPlatformFilter
                preferences.edit { putInt(PREF_PLATFORM_FILTER, currentPlatformFilter) }
                filterAndSearch()
            }
        }

        binding.searchText.doOnTextChanged() { text: CharSequence?, _: Int, _: Int, _: Int ->
            if (text.toString().isNotEmpty()) {
                binding.clearButton.visibility = View.VISIBLE
            } else {
                binding.clearButton.visibility = View.INVISIBLE
            }
            filterAndSearch()
        }

        binding.clearButton.setOnClickListener { binding.searchText.setText("") }
        binding.searchBackground.setOnClickListener { focusSearch() }

        // Setup view button
        binding.viewButton.setOnClickListener { showViewMenu(it) }

        // Setup filter button
        binding.filterButton.setOnClickListener { view ->
            showFilterMenu(view)
        }

        // Setup STORM GAMES WORLD button
        binding.stormWorldButton?.setOnClickListener {
            try {
                val dialog = org.yuzu.yuzu_emu.fragments.StormGamesWorldDialogFragment.newInstance()
                dialog.show(parentFragmentManager, org.yuzu.yuzu_emu.fragments.StormGamesWorldDialogFragment.TAG)
            } catch (e: Exception) {
                Toast.makeText(requireContext(), R.string.storm_games_world, Toast.LENGTH_SHORT).show()
            }
        }

        // Setup settings button
        binding.settingsButton.setOnClickListener { navigateToSettings() }
    }

    private fun navigateToSettings() {
        val navController = findNavController()
        navController.navigate(R.id.action_gamesFragment_to_homeSettingsFragment)
    }

    private fun showViewMenu(anchor: View) {
        val popup = PopupMenu(requireContext(), anchor)
        popup.menuInflater.inflate(R.menu.menu_game_views, popup.menu)
        val isLandscape = resources.configuration.orientation == Configuration.ORIENTATION_LANDSCAPE
        if (!isLandscape) {
            popup.menu.findItem(R.id.view_carousel)?.isVisible = false
        }

        val currentViewType = getCurrentViewType()
        when (currentViewType) {
            GameAdapter.VIEW_TYPE_LIST -> popup.menu.findItem(R.id.view_list).isChecked = true
            GameAdapter.VIEW_TYPE_GRID_COMPACT -> popup.menu.findItem(R.id.view_grid_compact).isChecked = true
            GameAdapter.VIEW_TYPE_GRID -> popup.menu.findItem(R.id.view_grid).isChecked = true
            GameAdapter.VIEW_TYPE_CAROUSEL -> popup.menu.findItem(R.id.view_carousel).isChecked = true
        }

        popup.setOnMenuItemClickListener { item ->
            when (item.itemId) {
                R.id.view_grid -> {
                    if (getCurrentViewType() == GameAdapter.VIEW_TYPE_CAROUSEL) onPause()
                    setCurrentViewType(GameAdapter.VIEW_TYPE_GRID)
                    applyGridGamesBinding()
                    item.isChecked = true
                    true
                }

                R.id.view_grid_compact -> {
                    if (getCurrentViewType() == GameAdapter.VIEW_TYPE_CAROUSEL) onPause()
                    setCurrentViewType(GameAdapter.VIEW_TYPE_GRID_COMPACT)
                    applyGridGamesBinding()
                    item.isChecked = true
                    true
                }

                R.id.view_list -> {
                    if (getCurrentViewType() == GameAdapter.VIEW_TYPE_CAROUSEL) onPause()
                    setCurrentViewType(GameAdapter.VIEW_TYPE_LIST)
                    applyGridGamesBinding()
                    item.isChecked = true
                    true
                }

                R.id.view_carousel -> {
                    if (!item.isChecked || getCurrentViewType() != GameAdapter.VIEW_TYPE_CAROUSEL) {
                        setCurrentViewType(GameAdapter.VIEW_TYPE_CAROUSEL)
                        applyGridGamesBinding()
                        item.isChecked = true
                        onResume()
                    }
                    true
                }

                else -> false
            }
        }

        popup.show()
    }

    private fun showFilterMenu(anchor: View) {
        val popup = PopupMenu(requireContext(), anchor)
        popup.menuInflater.inflate(R.menu.menu_game_filters, popup.menu)
        val groupId = popup.menu.findItem(R.id.alphabetical)?.groupId ?: android.view.Menu.NONE
        val sw2Item = popup.menu.add(groupId, FILTER_SWITCH2_PRIORITY, 100, R.string.sort_switch2_priority)
        sw2Item.isCheckable = true

        // Set checked state based on current filter
        when (currentFilter) {
            R.id.alphabetical -> popup.menu.findItem(R.id.alphabetical).isChecked = true
            R.id.filter_recently_played -> popup.menu.findItem(R.id.filter_recently_played).isChecked =
                true

            R.id.filter_recently_added -> popup.menu.findItem(R.id.filter_recently_added).isChecked =
                true
            FILTER_SWITCH2_PRIORITY -> sw2Item.isChecked = true
        }

        popup.setOnMenuItemClickListener { item ->
            currentFilter = item.itemId
            preferences.edit { putInt(PREF_SORT_TYPE, currentFilter) }
            filterAndSearch()
            true
        }

        popup.show()
    }

    // Track current filter
    private var currentFilter = View.NO_ID
    private var currentPlatformFilter = 0

    private fun filterAndSearch(baseList: List<Game> = gamesViewModel.games.value) {
        val platformFilteredList: List<Game> = when (currentPlatformFilter) {
            1 -> baseList.filter { !it.isSwitch2 }
            2 -> baseList.filter { it.isSwitch2 }
            else -> baseList
        }

        val filteredList: List<Game> = when (currentFilter) {
            R.id.alphabetical -> platformFilteredList.sortedBy { it.title }
            R.id.filter_recently_played -> {
                platformFilteredList.filter {
                    val lastPlayedTime = preferences.getLong(it.keyLastPlayedTime, 0L)
                    lastPlayedTime > (System.currentTimeMillis() - 24 * 60 * 60 * 1000)
                }.sortedByDescending { preferences.getLong(it.keyLastPlayedTime, 0L) }
            }
            R.id.filter_recently_added -> {
                platformFilteredList.filter {
                    val addedTime = preferences.getLong(it.keyAddedToLibraryTime, 0L)
                    addedTime > (System.currentTimeMillis() - 24 * 60 * 60 * 1000)
                }.sortedByDescending { preferences.getLong(it.keyAddedToLibraryTime, 0L) }
            }
            FILTER_SWITCH2_PRIORITY -> {
                platformFilteredList.sortedWith(
                    compareByDescending<Game> { it.isSwitch2 }
                        .thenBy { it.title.lowercase(Locale.getDefault()) }
                )
            }
            else -> platformFilteredList
        }

        val searchTerm = binding.searchText.text.toString().lowercase(Locale.getDefault())
        val finalList: List<Game> = if (searchTerm.isEmpty()) {
            filteredList
        } else {
            val searchAlgorithm = if (searchTerm.length > 1) Jaccard(2) else JaroWinkler()
            filteredList.mapNotNull { game ->
                val title = game.title.lowercase(Locale.getDefault())
                val pid = game.programIdHex.lowercase(Locale.getDefault())
                val pidMatch = pid.length == 16 && pid.contains(searchTerm)
                val score = if (pidMatch) 1.0 else searchAlgorithm.similarity(searchTerm, title)
                if (score > 0.03) {
                    ScoredGame(score, game)
                } else {
                    null
                }
            }.sortedByDescending { it.score }.map { it.item }
        }

        ((binding.gridGames as? RecyclerView)?.adapter as? GameAdapter)?.submitList(finalList) {
            if (_binding != null) {
                updateEmptyState(
                    isListEmpty = finalList.isEmpty(),
                    isReloading = gamesViewModel.isReloading.value
                )
            }
        }
        gamesViewModel.setFilteredGames(finalList)
    }

    private fun updateEmptyState(isListEmpty: Boolean, isReloading: Boolean) {
        val b = _binding ?: return
        val shouldShow = isListEmpty && !isReloading
        if (shouldShow) {
            b.supportedFormatsHint.text = getString(R.string.supported_game_formats_hint)
            val diag = gamesViewModel.scanDiagnostics.value
            val showDiagnostics = gamesViewModel.games.value.isEmpty() && diag.configuredDirs > 0
            b.noticeText.text = if (!showDiagnostics) {
                getString(R.string.empty_gamelist)
            } else {
                when {
                    diag.unreadableSafDirs > 0 ->
                        getString(R.string.gamelist_diag_unreadable_saf, diag.unreadableSafDirs)
                    diag.missingKeysFilesCount > 0 && !diag.hasProdKeys ->
                        getString(R.string.gamelist_diag_missing_keys, diag.missingKeysFilesCount)
                    diag.missingKeysFilesCount > 0 ->
                        getString(R.string.gamelist_diag_invalid_switch_files, diag.missingKeysFilesCount)
                    diag.archiveFilesCount > 0 ->
                        getString(R.string.gamelist_diag_archives_found, diag.archiveFilesCount)
                    diag.updateDlcOnlyCount > 0 ->
                        getString(R.string.gamelist_diag_updates_dlc_only, diag.updateDlcOnlyCount)
                    diag.unsupportedFilesCount > 0 && diag.unsupportedExtensions.isNotEmpty() ->
                        getString(
                            R.string.gamelist_diag_unsupported_ext,
                            diag.unsupportedFilesCount,
                            diag.unsupportedExtensions.joinToString(", ")
                        )
                    else ->
                        getString(R.string.gamelist_diag_folder_empty)
                }
            }
        }
        b.emptyStateContainer.setVisible(visible = shouldShow, gone = true)
    }

    private inner class ScoredGame(val score: Double, val item: Game)

    private fun focusSearch() {
        binding.searchText.requestFocus()
        val imm = requireActivity()
            .getSystemService(Context.INPUT_METHOD_SERVICE) as InputMethodManager?
        imm?.showSoftInput(binding.searchText, InputMethodManager.SHOW_IMPLICIT)
    }

    override fun onDestroyView() {
        super.onDestroyView()
        _binding = null
    }

    private fun scrollToTop() {
        if (_binding != null) {
            (binding.gridGames as? CarouselRecyclerView)?.smoothScrollToPosition(0)
        }
    }

    private fun launchQLaunch() {
        try {
            val appletPath = NativeLibrary.getAppletLaunchPath(AppletInfo.QLaunch.entryId)
            if (appletPath.isEmpty()) {
                Toast.makeText(
                    requireContext(),
                    R.string.applets_error_applet,
                    Toast.LENGTH_SHORT
                ).show()
                return
            }

            NativeLibrary.setCurrentAppletId(AppletInfo.QLaunch.appletId)

            val qlaunchGame = Game(
                title = getString(R.string.qlaunch_applet),
                path = appletPath
            )

            val action = HomeNavigationDirections.actionGlobalEmulationActivity(qlaunchGame)
            findNavController().navigate(action)
        } catch (e: Exception) {
            Toast.makeText(
                requireContext(),
                getString(R.string.storm_qlaunch_failed_fmt, e.message ?: ""),
                Toast.LENGTH_SHORT
            ).show()
        }
    }

    private fun updateButtonsVisibility() {
        val showQLaunch = BooleanSetting.ENABLE_QLAUNCH_BUTTON.getBoolean()
        val showFolder = BooleanSetting.ENABLE_FOLDER_BUTTON.getBoolean()
        val isFirmwareAvailable = NativeLibrary.isFirmwareAvailable()

        val shouldShowQLaunch = showQLaunch && isFirmwareAvailable
        binding.launchQlaunch.visibility = if (shouldShowQLaunch) View.VISIBLE else View.GONE

        binding.addDirectory.visibility = if (showFolder) View.VISIBLE else View.GONE
    }

    private fun setInsets() =
        ViewCompat.setOnApplyWindowInsetsListener(
            binding.root
        ) { _: View, windowInsets: WindowInsetsCompat ->
            val barInsets = windowInsets.getInsets(WindowInsetsCompat.Type.systemBars())
            val cutoutInsets = windowInsets.getInsets(WindowInsetsCompat.Type.displayCutout())
            val spacingNavigation = resources.getDimensionPixelSize(R.dimen.spacing_navigation)
            resources.getDimensionPixelSize(R.dimen.spacing_navigation_rail)

            (binding.swipeRefresh as? SwipeRefreshLayout)?.setProgressViewEndTarget(
                false,
                barInsets.top + resources.getDimensionPixelSize(R.dimen.spacing_refresh_end)
            )

            val leftInset = barInsets.left + cutoutInsets.left
            val rightInset = barInsets.right + cutoutInsets.right
            val topInset = maxOf(barInsets.top, cutoutInsets.top)

            val mlpSwipe = binding.swipeRefresh.layoutParams as ViewGroup.MarginLayoutParams
            mlpSwipe.leftMargin = leftInset
            mlpSwipe.rightMargin = rightInset
            binding.swipeRefresh.layoutParams = mlpSwipe

            val mlpHeader = binding.header.layoutParams as ViewGroup.MarginLayoutParams

            // Store original margins only once
            if (originalHeaderTopMargin == null) {
                originalHeaderTopMargin = mlpHeader.topMargin
                originalHeaderRightMargin = mlpHeader.rightMargin
                originalHeaderLeftMargin = mlpHeader.leftMargin
            }

            // Always set margin as original + insets
            mlpHeader.leftMargin = (originalHeaderLeftMargin ?: 0) + leftInset
            mlpHeader.rightMargin = (originalHeaderRightMargin ?: 0) + rightInset
            mlpHeader.topMargin = (originalHeaderTopMargin ?: 0) + topInset + resources.getDimensionPixelSize(
                R.dimen.spacing_med
            )
            binding.header.layoutParams = mlpHeader

            val navInsets = windowInsets.getInsets(WindowInsetsCompat.Type.navigationBars())
            val gestureInsets = windowInsets.getInsets(WindowInsetsCompat.Type.systemGestures())
            val bottomInset = maxOf(barInsets.bottom, navInsets.bottom, gestureInsets.bottom, cutoutInsets.bottom)
            fallbackBottomInset = bottomInset
            (binding.gridGames as? CarouselRecyclerView)?.notifyInsetsReady(bottomInset)

            val isLandscape = resources.configuration.orientation == android.content.res.Configuration.ORIENTATION_LANDSCAPE
            val fabPadding = resources.getDimensionPixelSize(R.dimen.spacing_large)
            val totalBottomPadding = if (isLandscape) {
                bottomInset + fabPadding
            } else {
                bottomInset + resources.getDimensionPixelSize(R.dimen.spacing_bottom_list_fab) + fabPadding
            }

            binding.gridGames.updatePadding(
                top = resources.getDimensionPixelSize(R.dimen.spacing_med),
                bottom = totalBottomPadding
            )

            val mlpFab = binding.addDirectory.layoutParams as ViewGroup.MarginLayoutParams
            mlpFab.bottomMargin = maxOf(barInsets.bottom, 0) + fabPadding
            mlpFab.rightMargin = minOf(rightInset, fabPadding) + fabPadding
            binding.addDirectory.layoutParams = mlpFab

            binding.launchQlaunch?.let { qlaunchButton ->
                val mlpQLaunch = qlaunchButton.layoutParams as ViewGroup.MarginLayoutParams
                mlpQLaunch.leftMargin = minOf(leftInset, fabPadding) + fabPadding
                mlpQLaunch.bottomMargin = maxOf(barInsets.bottom, 0) + fabPadding
                qlaunchButton.layoutParams = mlpQLaunch
            }

            windowInsets
        }
}
