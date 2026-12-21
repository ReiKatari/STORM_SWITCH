// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import android.os.Build
import android.os.Bundle
import android.text.Editable
import android.text.TextWatcher
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.isVisible
import androidx.core.view.updatePadding
import androidx.fragment.app.Fragment
import androidx.fragment.app.activityViewModels
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import androidx.recyclerview.widget.LinearLayoutManager
import com.google.android.material.tabs.TabLayout
import com.google.android.material.transition.MaterialSharedAxis
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import kotlinx.coroutines.withContext
import okhttp3.Request
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.databinding.FragmentDriverFetcherBinding
import org.yuzu.yuzu_emu.features.fetcher.DriverGroupAdapter
import org.yuzu.yuzu_emu.features.settings.model.StringSetting
import org.yuzu.yuzu_emu.model.DriverViewModel
import org.yuzu.yuzu_emu.model.HomeViewModel
import org.yuzu.yuzu_emu.utils.DriverRepositoryCatalog
import org.yuzu.yuzu_emu.utils.DriverRepositoryCatalog.DriverCategory
import org.yuzu.yuzu_emu.utils.DriverRepositoryCatalog.DriverGroup
import org.yuzu.yuzu_emu.utils.DriverRepositoryCatalog.Release
import org.yuzu.yuzu_emu.utils.GpuDriverHelper
import org.yuzu.yuzu_emu.utils.GpuDriverMetadata
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.StormNetwork
import org.yuzu.yuzu_emu.utils.ViewUtils.updateMargins
import java.io.File
import java.util.concurrent.atomic.AtomicLong

class DriverFetcherFragment : Fragment() {
    private var _binding: FragmentDriverFetcherBinding? = null
    private val binding get() = _binding!!

    private val gpuModel: String? by lazy {
        GpuDriverHelper.getGpuModel()
    }

    private val adrenoModel: Int by lazy {
        parseAdrenoModel()
    }

    private val isMaliOrNonAdrenoGpu: Boolean by lazy {
        val model = (gpuModel ?: "").lowercase()
        model.contains("mali") || model.contains("immortalis") || model.contains("xclipse")
    }

    private val isArmMaliGpu: Boolean by lazy {
        val model = (gpuModel ?: "").lowercase()
        model.contains("mali") || model.contains("immortalis")
    }

    private val recommendedDriver: String
        get() {
            if (isArmMaliGpu && Build.VERSION.SDK_INT >= 29) {
                return "malisx2 / PanVK / " + getString(R.string.system_gpu_driver)
            }
            if (isMaliOrNonAdrenoGpu) {
                return getString(R.string.system_gpu_driver)
            }
            val stormVer = DriverRepositoryCatalog.CURRENT_STORM_DRIVER_VERSION
            val driverMap = listOf(
                IntRange(Int.MIN_VALUE, 9) to getString(R.string.unsupported_gpu),
                IntRange(10, 99) to "STORM DRIVER $stormVer / KIMCHI Turnip",
                IntRange(100, 599) to getString(R.string.unsupported_gpu),
                IntRange(600, 639) to "STORM DRIVER $stormVer / Mr. Purple Turnip / AK-Turnip",
                IntRange(640, 699) to "STORM DRIVER $stormVer / KIMCHI Turnip / AK-Turnip",
                IntRange(710, 725) to "STORM DRIVER $stormVer / Vauzi-17 (A710/A720) / AK-Turnip",
                IntRange(726, 750) to "STORM DRIVER $stormVer / Amaral Turnip 27.0.0 / Balemuni Apex",
                IntRange(751, 799) to "STORM DRIVER $stormVer / Amaral Turnip / AK-Turnip",
                IntRange(800, 829) to "STORM DRIVER $stormVer / Amaral A8xx / AK-Turnip",
                IntRange(830, 840) to "STORM DRIVER $stormVer / Amaral Turnip 27.0.0 (8Elite) / AK-Turnip",
                IntRange(841, 899) to "STORM DRIVER $stormVer / Amaral A8xx / Whitebelyash",
                IntRange(900, Int.MAX_VALUE) to "STORM DRIVER $stormVer / Mesa Unified"
            )
            return driverMap.firstOrNull { adrenoModel in it.first }?.second
                ?: getString(R.string.unsupported_gpu)
        }

    private val activeDriverInfo: String
        get() {
            val customData = driverViewModel.activeCustomMetadata
            val path = StringSetting.DRIVER_PATH.getString()
            return if (path.isEmpty() || customData == GpuDriverMetadata()) {
                val sys = GpuDriverHelper.getSystemDriverInfo()
                val sysVer = NativeLibrary.getVulkanDriverVersion().takeIf { !it.isNullOrEmpty() }
                    ?: sys?.getOrNull(0) ?: getString(R.string.system_gpu_driver)
                "${getString(R.string.system_gpu_driver)} ($sysVer)"
            } else {
                val vendor = customData.vendor?.takeIf { it.isNotBlank() } ?: getString(R.string.custom)
                val name = customData.name?.takeIf { it.isNotBlank() } ?: File(path).name
                val version = (customData.version?.takeIf { it.isNotBlank() } ?: "")
                    .replace(Regex("^[vV](?=\\d)"), "")
                if (version.isNotBlank()) "$name $version [$vendor]" else "$name [$vendor]"
            }
        }

    private lateinit var driverGroupAdapter: DriverGroupAdapter
    private val driverViewModel: DriverViewModel by activityViewModels()
    private val homeViewModel: HomeViewModel by activityViewModels()

    private var currentCategoryFilter = DriverCategory.All
    private var currentSearchQuery = ""
    private val loadedDriverGroups = arrayListOf<DriverGroup>()
    private var fetchJob: Job? = null

    private fun parseAdrenoModel(): Int {
        val modelStr = gpuModel ?: return 0
        val modelList = modelStr.split(" ")

        // format: Adreno (TM) <ModelNumber>
        if (modelList.size < 3 || modelList[0] != "Adreno") {
            return 0
        }

        val model = modelList[2]
        return try {
            if (model.startsWith("A")) {
                model.substring(1).toInt()
            } else {
                model.toInt()
            }
        } catch (_: Exception) {
            0
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enterTransition = MaterialSharedAxis(MaterialSharedAxis.X, true)
        returnTransition = MaterialSharedAxis(MaterialSharedAxis.X, false)
        reenterTransition = MaterialSharedAxis(MaterialSharedAxis.X, false)
    }

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        _binding = FragmentDriverFetcherBinding.inflate(inflater, container, false)
        binding.badgeRecommendedDriver.text = recommendedDriver
        binding.badgeGpuModel.text = gpuModel?.takeIf { it.isNotBlank() }
            ?: getString(R.string.unknown)
        binding.badgeActiveDriver.text = activeDriverInfo
        if (isMaliOrNonAdrenoGpu) {
            binding.textMaliDriverInfo.visibility = View.VISIBLE
        }

        return binding.root
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        super.onViewCreated(view, savedInstanceState)
        homeViewModel.setStatusBarShadeVisibility(visible = false)
        binding.toolbarDrivers.setNavigationOnClickListener {
            requireActivity().onBackPressedDispatcher.onBackPressed()
        }

        binding.listDrivers.layoutManager = LinearLayoutManager(context)
        driverGroupAdapter = DriverGroupAdapter(
            requireActivity(),
            viewLifecycleOwner,
            driverViewModel
        )
        binding.listDrivers.adapter = driverGroupAdapter

        binding.swipeRefreshDrivers.setOnRefreshListener {
            fetchDrivers(forceRefresh = true)
        }
        binding.buttonRefreshDrivers.setOnClickListener {
            fetchDrivers(forceRefresh = true)
        }

        setupSearchBar()
        setupCategoryTabs()
        setInsets()

        viewLifecycleOwner.lifecycleScope.launch {
            viewLifecycleOwner.repeatOnLifecycle(Lifecycle.State.STARTED) {
                driverViewModel.driverList.collect {
                    if (_binding != null) {
                        binding.badgeActiveDriver.text = activeDriverInfo
                        driverGroupAdapter.notifyInstalledStateChanged()
                    }
                }
            }
        }

        fetchDrivers(forceRefresh = false)
    }

    override fun onResume() {
        super.onResume()
        if (_binding != null) {
            binding.badgeActiveDriver.text = activeDriverInfo
        }
    }

    override fun onDestroyView() {
        fetchJob?.cancel()
        fetchJob = null
        _binding = null
        super.onDestroyView()
    }

    private fun setupSearchBar() {
        binding.editSearchDrivers.addTextChangedListener(object : TextWatcher {
            override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) {}
            override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) {
                currentSearchQuery = s?.toString()?.trim().orEmpty()
                binding.buttonClearSearch.isVisible = currentSearchQuery.isNotEmpty()
                applyCurrentFilters()
            }

            override fun afterTextChanged(s: Editable?) {}
        })

        binding.buttonClearSearch.setOnClickListener {
            binding.editSearchDrivers.text?.clear()
        }
    }

    private fun setupCategoryTabs() {
        val tabLayout = binding.tabLayoutDriverCategories
        tabLayout.removeAllTabs()
        val tabs = listOf(
            getString(R.string.tab_driver_all),
            getString(R.string.tab_driver_storm),
            getString(R.string.tab_driver_turnip),
            getString(R.string.tab_driver_panvk),
            getString(R.string.tab_driver_qualcomm)
        )
        tabs.forEach { title ->
            tabLayout.addTab(tabLayout.newTab().setText(title))
        }
        tabLayout.addOnTabSelectedListener(object : TabLayout.OnTabSelectedListener {
            override fun onTabSelected(tab: TabLayout.Tab?) {
                currentCategoryFilter = when (tab?.position) {
                    1 -> DriverCategory.Storm
                    2 -> DriverCategory.Turnip
                    3 -> DriverCategory.PanVK
                    4 -> DriverCategory.Qualcomm
                    else -> DriverCategory.All
                }
                applyCurrentFilters()
            }

            override fun onTabUnselected(tab: TabLayout.Tab?) {}
            override fun onTabReselected(tab: TabLayout.Tab?) {
                onTabSelected(tab)
            }
        })
        if (isArmMaliGpu) {
            currentCategoryFilter = DriverCategory.PanVK
            tabLayout.getTabAt(3)?.select()
        }
    }

    private fun applyCurrentFilters() {
        val snapshot = synchronized(loadedDriverGroups) { ArrayList(loadedDriverGroups) }
        filterAndApplyDriverGroups(snapshot, updateCache = false)
    }

    private fun filterAndApplyDriverGroups(
        sourceList: List<DriverGroup>,
        updateCache: Boolean = true
    ) {
        val snapshot = ArrayList(sourceList)
        if (updateCache) {
            synchronized(loadedDriverGroups) {
                loadedDriverGroups.clear()
                loadedDriverGroups.addAll(snapshot)
            }
        }

        val categoryFiltered = when (currentCategoryFilter) {
            DriverCategory.All -> snapshot
            DriverCategory.Storm -> snapshot.filter { it.category == DriverCategory.Storm }
            DriverCategory.Turnip -> snapshot.filter { it.category == DriverCategory.Turnip }
            DriverCategory.PanVK -> snapshot.filter { it.category == DriverCategory.PanVK }
            DriverCategory.Qualcomm -> snapshot.filter { group ->
                group.category == DriverCategory.Qualcomm ||
                    group.name.contains("Qualcomm", ignoreCase = true) ||
                    group.releases.any { r ->
                        r.title.contains("Qualcomm", ignoreCase = true) ||
                            r.title.contains("v@", ignoreCase = true) ||
                            r.artifacts.any { a ->
                                a.name.contains("qualcomm", ignoreCase = true) ||
                                    a.name.contains("8elite", ignoreCase = true) ||
                                    a.name.startsWith("v8", ignoreCase = true)
                            }
                    }
            }
        }

        val query = currentSearchQuery
        val searchFiltered = if (query.isBlank()) {
            categoryFiltered
        } else {
            categoryFiltered.mapNotNull { group ->
                val groupMatches = group.name.contains(query, ignoreCase = true) ||
                    group.repoPath.contains(query, ignoreCase = true)
                if (groupMatches) {
                    group
                } else {
                    val matchingReleases = group.releases.filter { release ->
                        release.title.contains(query, ignoreCase = true) ||
                            release.tagName.contains(query, ignoreCase = true) ||
                            release.body.contains(query, ignoreCase = true) ||
                            release.artifacts.any { it.name.contains(query, ignoreCase = true) }
                    }
                    if (matchingReleases.isNotEmpty()) {
                        group.copy(releases = matchingReleases)
                    } else {
                        null
                    }
                }
            }
        }

        val prioritizePanVk = isArmMaliGpu
        val sorted = searchFiltered.sortedBy {
            if (prioritizePanVk && it.category == DriverCategory.PanVK) {
                it.sort - 100
            } else {
                it.sort
            }
        }
        driverGroupAdapter.updateDriverGroups(sorted)
    }

    private fun fetchDrivers(forceRefresh: Boolean) {
        fetchJob?.cancel()
        if (_binding == null) return

        if (!binding.swipeRefreshDrivers.isRefreshing) {
            binding.loadingIndicator.isVisible = true
        }

        val appCacheDir = context?.cacheDir
        val repos = DriverRepositoryCatalog.repositories
        val driverGroups = arrayListOf<DriverGroup>()
        val lastFlushMs = AtomicLong(0L)

        fetchJob = viewLifecycleOwner.lifecycleScope.launch(Dispatchers.IO) {
            val semaphore = Semaphore(6)
            try {
                coroutineScope {
                    repos.map { repo ->
                        async {
                            semaphore.withPermit {
                                val group = fetchSingleRepository(repo, appCacheDir, forceRefresh)
                                val snapshot = synchronized(driverGroups) {
                                    driverGroups.add(group)
                                    driverGroups.sortBy { it.sort }
                                    ArrayList(driverGroups)
                                }
                                val now = System.currentTimeMillis()
                                val prev = lastFlushMs.get()
                                if (snapshot.size >= repos.size || now - prev >= 180L) {
                                    if (lastFlushMs.compareAndSet(prev, now) || snapshot.size >= repos.size) {
                                        withContext(Dispatchers.Main) {
                                            if (_binding != null) {
                                                filterAndApplyDriverGroups(snapshot)
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }.awaitAll()
                }
            } finally {
                val finalSnapshot = synchronized(driverGroups) {
                    driverGroups.sortBy { it.sort }
                    ArrayList(driverGroups)
                }
                withContext(Dispatchers.Main) {
                    if (_binding != null) {
                        filterAndApplyDriverGroups(finalSnapshot)
                        binding.loadingIndicator.isVisible = false
                        binding.swipeRefreshDrivers.isRefreshing = false
                    }
                }
            }
        }
    }

    private fun fetchSingleRepository(
        repo: DriverRepositoryCatalog.RepoEntry,
        appCacheDir: File?,
        forceRefresh: Boolean
    ): DriverGroup {
        var releases = ArrayList<Release>()
        val safeKey = repo.path.replace('/', '_')
        val cacheFile = appCacheDir?.let { File(it, "driver_repo_$safeKey.json") }
        val etagFile = appCacheDir?.let { File(it, "driver_repo_$safeKey.etag") }
        val cacheTtlMs = 30 * 60 * 1000L

        // 1. Check fresh 30-minute disk cache unless forced refresh
        if (!forceRefresh &&
            cacheFile != null &&
            cacheFile.exists() &&
            (System.currentTimeMillis() - cacheFile.lastModified() < cacheTtlMs)
        ) {
            try {
                val cached = cacheFile.readText()
                if (cached.isNotBlank()) {
                    val parsed = DriverRepositoryCatalog.parseReleasesJson(
                        jsonString = cached,
                        useTagName = repo.useTagName,
                        sortMode = repo.sortMode,
                        repoPath = repo.path
                    )
                    if (parsed.isNotEmpty()) {
                        releases = parsed
                    }
                }
            } catch (err: Exception) {
                Log.warning("[DriverFetcherFragment] Cache read failed for ${repo.path}: ${err.message}")
            }
        }

        // 2. Network fetch with ?per_page=10 and ETag / If-None-Match conditional request
        if (releases.isEmpty()) {
            val savedEtag = if (etagFile != null && etagFile.exists() && cacheFile != null && cacheFile.exists()) {
                runCatching { etagFile.readText().trim() }.getOrNull()?.takeIf { it.isNotEmpty() }
            } else {
                null
            }

            try {
                val reqBuilder = Request.Builder()
                    .url(DriverRepositoryCatalog.releasesApiUrl(repo.path))
                    .header("User-Agent", StormNetwork.USER_AGENT)
                    .header("Accept", "application/vnd.github.v3+json, application/json")
                if (savedEtag != null) {
                    reqBuilder.header("If-None-Match", savedEtag)
                }

                StormNetwork.sharedClient.newCall(reqBuilder.build()).execute().use { response ->
                    when {
                        response.code == 304 && cacheFile != null && cacheFile.exists() -> {
                            runCatching { cacheFile.setLastModified(System.currentTimeMillis()) }
                            val cached = runCatching { cacheFile.readText() }.getOrDefault("")
                            if (cached.isNotBlank()) {
                                val parsed = DriverRepositoryCatalog.parseReleasesJson(
                                    jsonString = cached,
                                    useTagName = repo.useTagName,
                                    sortMode = repo.sortMode,
                                    repoPath = repo.path
                                )
                                if (parsed.isNotEmpty()) {
                                    releases = parsed
                                }
                            }
                        }

                        response.isSuccessful -> {
                            val body = response.body?.string()
                            if (!body.isNullOrBlank()) {
                                val parsed = DriverRepositoryCatalog.parseReleasesJson(
                                    jsonString = body,
                                    useTagName = repo.useTagName,
                                    sortMode = repo.sortMode,
                                    repoPath = repo.path
                                )
                                if (parsed.isNotEmpty()) {
                                    releases = parsed
                                    runCatching { cacheFile?.writeText(body) }
                                    response.header("ETag")?.takeIf { it.isNotBlank() }?.let { etag ->
                                        runCatching { etagFile?.writeText(etag) }
                                    }
                                }
                            }
                        }
                    }
                }
            } catch (err: Exception) {
                Log.warning("[DriverFetcherFragment] Network fetch failed for ${repo.path}: ${err.message}")
            }
        }

        // 3. Fallback to stale cache if network failed or rate-limited
        if (releases.isEmpty() && cacheFile != null && cacheFile.exists()) {
            try {
                val stale = cacheFile.readText()
                if (stale.isNotBlank()) {
                    val parsed = DriverRepositoryCatalog.parseReleasesJson(
                        jsonString = stale,
                        useTagName = repo.useTagName,
                        sortMode = repo.sortMode,
                        repoPath = repo.path
                    )
                    if (parsed.isNotEmpty()) {
                        releases = parsed
                    }
                }
            } catch (err: Exception) {
                Log.warning("[DriverFetcherFragment] Stale cache read failed for ${repo.path}: ${err.message}")
            }
        }

        // 4. Curated offline fallback catalog
        if (releases.isEmpty()) {
            releases = DriverRepositoryCatalog.curatedFallbackReleases(repo)
        }

        return DriverGroup(
            repoPath = repo.path,
            name = repo.name,
            releases = releases,
            sort = repo.sort,
            category = repo.category
        )
    }

    private fun setInsets() = ViewCompat.setOnApplyWindowInsetsListener(
        binding.root
    ) { _: View, windowInsets: WindowInsetsCompat ->
        val barInsets = windowInsets.getInsets(WindowInsetsCompat.Type.systemBars())
        val cutoutInsets = windowInsets.getInsets(WindowInsetsCompat.Type.displayCutout())

        val topInsets = maxOf(barInsets.top, cutoutInsets.top)
        val leftInsets = barInsets.left + cutoutInsets.left
        val rightInsets = barInsets.right + cutoutInsets.right

        binding.appbarDrivers.updatePadding(top = topInsets)
        binding.toolbarDrivers.updateMargins(left = leftInsets, right = rightInsets)
        val density = resources.displayMetrics.density
        val hMargin = (12 * density).toInt()
        binding.cardDriverInfo.updateMargins(
            left = leftInsets + hMargin,
            right = rightInsets + hMargin
        )
        binding.cardSearchDrivers.updateMargins(
            left = leftInsets + hMargin,
            right = rightInsets + hMargin
        )
        binding.swipeRefreshDrivers.updateMargins(left = leftInsets, right = rightInsets)

        binding.listDrivers.updatePadding(
            bottom = barInsets.bottom + resources.getDimensionPixelSize(
                R.dimen.spacing_bottom_list_fab
            )
        )

        windowInsets
    }
}
